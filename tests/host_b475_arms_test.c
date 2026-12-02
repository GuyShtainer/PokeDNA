/* P470-FFLEAK B475: lost-cluster sweep over every create_chain arm. One refused write at every sector k of the act, heal, a healthy
 * retry on the SAME mount, remount, xcheck. Asserted: 0 lost clusters for every arm except the named residue below; 0 xcheck errors for
 * every arm except FAT renfull. Each arm's control (k = -1) is 0 lost, 0 errors.
 * Known residue, printed as INFO and NOT asserted (backlog, not B475): exFAT grow (bitmap set with no f_sync, upstream semantics);
 * FAT16/FAT32 renfull xcheck errors at 1 point (torn rename, P8 4330); newdata/expand (the dir entry never lands).
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_b475_arms_test.c source/journal.c source/journal_undo.c source/journal_fs.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hb475arms && /tmp/hb475arms
 */
#include "jrn_harness.h"
#include "xcheck.h"

#define D "/PokeDNA/K"
static unsigned g_np;

static void knobs_off(void) {
  rd_fail_at = -1; rd_cut_sectors = -1; rd_cut_fired = 0; rd_cut_torn = 0;
  rd_fail_reads_after = -1; rd_fail_read_at = -1; rd_fail_all_writes = 0; rd_lie_writes = 0; rd_lie_after = -1; rd_protect = 0;
}
static unsigned fill_full(void) {        /* plant files in D until the next create stretches it; returns count */
  char p[64]; unsigned i; FIL f; DWORD before;
  for (i = 0; i < 4096; i++) {
    before = s_fs.free_clst;
    snprintf(p, sizeof p, D "/Z%05u.DAT", i);
    if (f_open(&f, p, FA_WRITE | FA_CREATE_NEW) != FR_OK) return 0;
    f_close(&f);
    if (s_fs.free_clst != before) return i;
  }
  return 0;
}
static void setup_full(BYTE fmt) {
  char p[64]; unsigned i; FIL f;
  card_fresh(fmt); f_mkdir(D);
  { DWORD nf; FATFS* pf; f_getfree("", &nf, &pf); }
  for (i = 0; i < g_np; i++) { snprintf(p, sizeof p, D "/Z%05u.DAT", i); if (f_open(&f, p, FA_WRITE | FA_CREATE_NEW) == FR_OK) f_close(&f); }
  card_remount();
}
static void setup_plain(BYTE fmt) { card_fresh(fmt); f_mkdir(D); card_remount(); }
static void setup_grow(BYTE fmt) {
  FIL f; UINT bw; static BYTE b[512];
  card_fresh(fmt); f_mkdir(D);
  memset(b, 0x5A, sizeof b);
  f_open(&f, D "/G.DAT", FA_WRITE | FA_CREATE_NEW); f_write(&f, b, sizeof b, &bw); f_close(&f);
  card_remount();
}
static FRESULT act_create(void) { FIL f; FRESULT r = f_open(&f, D "/NEWFILE.DAT", FA_WRITE | FA_CREATE_ALWAYS); if (r == FR_OK) r = f_close(&f); return r; }
static FRESULT act_mkdir(void) { return f_mkdir(D "/NEWDIR"); }
static FRESULT act_grow(void) {
  FIL f; UINT bw; static BYTE b[4096]; FRESULT r;
  memset(b, 0x3C, sizeof b);
  r = f_open(&f, D "/G.DAT", FA_WRITE | FA_OPEN_APPEND);
  if (r != FR_OK) return r;
  r = f_write(&f, b, sizeof b, &bw);
  { FRESULT r2 = f_close(&f); if (r == FR_OK) r = r2; }
  return r;
}
static FRESULT act_newdata(void) {
  FIL f; UINT bw; static BYTE b[3000]; FRESULT r;
  memset(b, 0x7E, sizeof b);
  r = f_open(&f, D "/N.DAT", FA_WRITE | FA_CREATE_ALWAYS);
  if (r != FR_OK) return r;
  r = f_write(&f, b, sizeof b, &bw);
  { FRESULT r2 = f_close(&f); if (r == FR_OK) r = r2; }
  return r;
}
static FRESULT act_expand(void) {
  FIL f; FRESULT r = f_open(&f, D "/E.DAT", FA_WRITE | FA_CREATE_ALWAYS);
  if (r != FR_OK) return r;
  r = f_lseek(&f, 6000);
  { FRESULT r2 = f_close(&f); if (r == FR_OK) r = r2; }
  return r;
}

static void setup_ren(BYTE fmt) {
  FIL f; UINT bw; static BYTE b[1500];
  card_fresh(fmt); f_mkdir(D);
  memset(b, 0x11, sizeof b);
  f_open(&f, D "/OLD.TMP", FA_WRITE | FA_CREATE_NEW); f_write(&f, b, sizeof b, &bw); f_close(&f);
  card_remount();
}
static FRESULT act_ren(void) { FILINFO fi; if (f_stat(D "/OLD.TMP", &fi) != FR_OK) return FR_OK; return f_rename(D "/OLD.TMP", D "/NEWNAME.SAV"); }
static void setup_renfull(BYTE fmt) {
  FIL f; UINT bw; static BYTE b[1500];
  setup_full(fmt);
  memset(b, 0x11, sizeof b);
  f_unlink(D "/Z00000.DAT");
  f_open(&f, D "/OLD.TMP", FA_WRITE | FA_CREATE_NEW); f_write(&f, b, sizeof b, &bw); f_close(&f);
  card_remount();
}
static unsigned g_nc;
static void plant_chain(unsigned n) {   /* a blocker makes D's 1st stretch fragment it (FAT-chained on the card), then n files */
  char p[64]; unsigned i; FIL f; UINT bw; static BYTE b[512];
  card_fresh(FM_EXFAT); f_mkdir(D);
  { DWORD nf; FATFS* pf; f_getfree("", &nf, &pf); }
  memset(b, 0x42, sizeof b);
  f_open(&f, "/BLOCK.BIN", FA_WRITE | FA_CREATE_NEW); f_write(&f, b, sizeof b, &bw); f_close(&f);
  for (i = 0; i < n; i++) { snprintf(p, sizeof p, D "/Z%05u.DAT", i); if (f_open(&f, p, FA_WRITE | FA_CREATE_NEW) == FR_OK) f_close(&f); }
}
static unsigned probe_chain(void) {     /* files until the SECOND stretch of D */
  char p[64]; unsigned i, st = 0; FIL f; DWORD before;
  plant_chain(0);
  for (i = 0; i < 8192; i++) {
    before = s_fs.free_clst;
    snprintf(p, sizeof p, D "/Z%05u.DAT", i);
    if (f_open(&f, p, FA_WRITE | FA_CREATE_NEW) != FR_OK) return 0;
    f_close(&f);
    if (s_fs.free_clst != before && ++st == 2) return i;
  }
  return 0;
}
static void setup_chain(BYTE fmt) { (void)fmt; plant_chain(g_nc); card_remount(); }
typedef struct { const char* nm; void (*setup)(BYTE); FRESULT (*act)(void); } Arm;

/* want_lost / want_err: 1 = assert zero, 0 = INFO only */
static void sweep(const Arm* a, BYTE fmt, const char* fn, int want_lost, int want_err) {
  unsigned long w0, win; long k, lost = 0, first = -1, errs = 0; XcheckReport r;
  a->setup(fmt); knobs_off(); w0 = rd_writes; a->act(); win = rd_writes - w0;
  { FIL ff; if (f_open(&ff, "/FLUSH.TMP", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) f_close(&ff); f_unlink("/FLUSH.TMP"); }
  card_remount(); xcheck_fs(&s_fs, &r, NULL);
  CHECK(r.lost == 0 && r.errors == 0, "CONTROL %s %s: lost %ld err %ld", a->nm, fn, r.lost, r.errors);
  for (k = 0; k < (long)win + 2; k++) {
    FRESULT rc;
    a->setup(fmt); rd_fail_at = k; rc = a->act(); knobs_off();
    (void)rc; a->act();                         /* healthy retry on the same mount */
    { FIL ff; if (f_open(&ff, "/FLUSH.TMP", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) f_close(&ff); f_unlink("/FLUSH.TMP"); }
    card_remount(); xcheck_fs(&s_fs, &r, NULL);
    if (r.errors) { errs++; if (errs < 3) printf("  ERR %s %s k=%ld: %s\n", a->nm, fn, k, r.first); }
    if (r.lost) { lost++; if (first < 0) first = k;
#ifdef VERB
      printf("  lost %s %s k=%ld rc=%d lost=%ld\n", a->nm, fn, k, (int)rc, r.lost);
#endif
    }
  }
  printf("%s%-8s %-6s window %3lu: lost at %ld points (first k=%ld), xcheck errors at %ld\n", (want_lost || want_err) ? "" : "INFO ", a->nm, fn, win, lost, first, errs);
  if (want_lost) CHECK(lost == 0, "%s %s: a refused write lost a cluster at %ld points (first k=%ld)", a->nm, fn, lost, first);
  if (want_err) CHECK(errs == 0, "%s %s: xcheck errors at %ld points", a->nm, fn, errs);
  CHECK(win > 0, "%s %s: empty write window", a->nm, fn);
}

int main(void) {
  static const BYTE fm[3] = { FM_FAT, FM_FAT32, FM_EXFAT };
  static const char* const nm[3] = { "FAT16", "FAT32", "exFAT" };
  static const Arm arms[] = {
    { "stretch", setup_full, act_create }, { "mkdirful", setup_full, act_mkdir }, { "mkdir", setup_plain, act_mkdir },
    { "grow", setup_grow, act_grow }, { "newdata", setup_plain, act_newdata }, { "expand", setup_plain, act_expand }, { "rename", setup_ren, act_ren }, { "renfull", setup_renfull, act_ren },
  };
  unsigned fi, ai; setvbuf(stdout, NULL, _IONBF, 0);
  { static const Arm ca[2] = { { "chainstr", setup_chain, act_create }, { "chainmkd", setup_chain, act_mkdir } };
    DIR d; g_nc = probe_chain(); CHECK(g_nc > 0, "chained probe found no second stretch");
    plant_chain(g_nc); card_remount(); CHECK(f_opendir(&d, D) == FR_OK && d.obj.stat == 0, "chained D is not FAT-chained (stat %u)", d.obj.stat); f_closedir(&d);
    sweep(&ca[0], FM_EXFAT, "exFAT", 1, 1); sweep(&ca[1], FM_EXFAT, "exFAT", 1, 1); }
  for (fi = 0; fi < 3; fi++) {
    card_fresh(fm[fi]); f_mkdir(D); { DWORD nf; FATFS* pf; f_getfree("", &nf, &pf); } g_np = fill_full();
    for (ai = 0; ai < sizeof arms / sizeof arms[0]; ai++) {
      const char* an = arms[ai].nm; int ex = (fm[fi] == FM_EXFAT);
      int wl = strcmp(an, "newdata") && strcmp(an, "expand") && !(ex && !strcmp(an, "grow"));   /* lost==0 everywhere but the named residue */
      int we = ex || strcmp(an, "renfull");                                                         /* errs==0 everywhere but FAT renfull (P8 4330) */
      sweep(&arms[ai], fm[fi], nm[fi], wl, we);
    }
  }
  printf("host_b475_arms: %lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

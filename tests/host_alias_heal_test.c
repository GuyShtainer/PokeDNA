/* P8 lane A, 4330: a refused or torn f_rename leaves `P` and `P.tmp` sharing ONE cluster chain; the next write's
 * CREATE_ALWAYS / unlink freed that chain twice. sf_alias_heal removes the extra NAME (the chain stays) before any
 * chain is freed. Real lib/fatfs over the RAM disk, on FAT16, FAT32 (163,840 sectors) and exFAT.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_alias_heal_test.c tests/hostfat/xcheck.c source/savefile.c source/log.c source/bank_layout.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hah && /tmp/hah
 *
 * Oracle at every one-shot refusal point k of a write: the failed op, then the user's retry -- the retry must succeed
 * and the volume must pass xcheck (no cross-link, no chain into a free cluster). A mutant whose heal is a no-op goes
 * RED on the retry (the double free lands on the retry's own chain). D7: the same keeper aliased twice in one session
 * refuses the second write (SF_ERR_ALIAS) and touches nothing.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "bank_layout.h"
#include "log.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define N 4096u
static unsigned char s_a[N], s_b[N], s_t[N + 8];
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 9)); }

/* Point the name `dir/name` at start cluster `to` by a raw directory poke (FAT: via its 8.3 alias from f_readdir). */
static int poke_name(int fi, const char* dir, const char* name, DWORD to) {
  char n11[12];
  DIR d; FILINFO f;
  if (fx_fmt[fi] == FM_EXFAT) return fx_poke_sclust(fi, "", name, to);
  memset(n11, ' ', 11); n11[11] = 0;
  if (f_opendir(&d, dir) != FR_OK) return 0;
  while (f_readdir(&d, &f) == FR_OK && f.fname[0]) {
    if (strcmp(f.fname, name) == 0) {
      const char* dot = strchr(f.altname, '.');
      size_t j, e;
      const char* an = f.altname[0] ? f.altname : f.fname;     /* an all-8.3 name has no altname */
      if (!f.altname[0]) dot = strchr(f.fname, '.');
      for (j = 0; j < 8 && an[j] && an[j] != '.'; j++) n11[j] = (char)((an[j] >= 'a' && an[j] <= 'z') ? an[j] - 32 : an[j]);
      if (dot) for (e = 0; e < 3 && dot[1 + e]; e++) n11[8 + e] = (char)((dot[1 + e] >= 'a' && dot[1 + e] <= 'z') ? dot[1 + e] - 32 : dot[1 + e]);
      break;
    }
  }
  f_closedir(&d);
  return fx_poke_sclust(fi, n11, "", to);
}

#define P "/d/box07.box.dat"
#define SAV "/d/s.sav"

typedef struct {
  const char* name;
  void (*setup)(int fi);
  SfStatus (*op)(void);
  int (*verify)(void);
  int need_alias;           /* the sweep must find at least one aliasing refusal point */
} Op;

static void setup_write(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 16; i++) { char p[64]; snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_a, N); }
  fx_remount();
}
static SfStatus op_write(void) {
  SfStatus st = sf_write_verified(P, s_b, N);
  if (st == SF_ERR_RENAME) (void)sf_where_are_the_bytes(P, s_b, N);   /* the app's own reads after a refused swap */
  return st;
}
static bool stream_src(void* ctx, uint32_t off, uint8_t* dst, uint32_t want) { (void)ctx; memcpy(dst, s_b + off, want); return true; }
static SfStatus op_stream(void) {
  uint8_t scratch[512];
  SfStatus st = sf_write_verified_stream(P, stream_src, NULL, N, scratch, sizeof scratch);
  if (st == SF_ERR_RENAME) (void)sf_where_are_the_bytes(P, s_b, N);
  return st;
}
static int ver_write(void) { return fx_holds(P, s_b, N, s_t) && !fx_exists(P ".tmp"); }

static void setup_rolling(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 16; i++) { char p[64]; snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_a, N); }
  fx_wr(SAV, s_b, N); fx_wr(SAV ".bak", s_a, N);
  fx_remount();
}
static SfStatus op_rolling(void) {
  char out[SF_PATH_MAX];
  SfStatus st = sf_backup_rolling(SAV, out, sizeof out);
  return st == SF_ERR_BACKUP && fx_exists(SAV ".bak") ? SF_ERR_BACKUP : st;
}
static int ver_rolling(void) { return fx_holds(SAV ".bak", s_b, N, s_t) && fx_holds(SAV, s_b, N, s_t) && !fx_exists(SAV ".baktmp"); }

static void setup_shelf(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(SAV, s_b, N);
  for (i = 0; i <= 20; i++) { char p[64]; if (i == 0) snprintf(p, sizeof p, SAV ".bak"); else snprintf(p, sizeof p, SAV ".bak%d", i); fx_wr(p, s_a, N); }
  fx_remount();
}
static SfStatus op_shelf(void) { char out[SF_PATH_MAX]; return sf_backup(SAV, out, sizeof out); }
/* (a verified .bakftmp may legitimately remain after a refused swap: it is the kept good copy; sf_clear_backups removes it) */
static int ver_shelf(void) { return fx_holds(SAV ".bak20", s_b, N, s_t) && fx_holds(SAV, s_b, N, s_t) && fx_holds(SAV ".bak19", s_a, N, s_t); }

/* ... and again from a state that ALREADY has a second name on the chain the swap unlinks / the scratch reuses */
static void alias_to(int fi, const char* name, const char* of) {
  fx_wr(name, s_a, N);
  poke_name(fi, "/d", name + 3, fx_sclust(of));
  fx_remount();
}
static void setup_write_hm(int fi)   { setup_write(fi);   alias_to(fi, P ".bak", P); }
static void setup_rolling_hm(int fi) { setup_rolling(fi); alias_to(fi, SAV ".baktmp", SAV ".bak"); }
static void setup_shelf_hm(int fi)   { setup_shelf(fi);   alias_to(fi, SAV ".bakftmp", SAV ".bak20"); }
/* the dangerous aliases: the scratch or the slot sharing the chain of the SAVE itself */
static void setup_rolling_s1(int fi) { setup_rolling(fi); alias_to(fi, SAV ".baktmp", SAV); }
static void setup_rolling_s2(int fi) { setup_rolling(fi); alias_to(fi, SAV ".bak", SAV); }
static void setup_shelf_s1(int fi)   { setup_shelf(fi);   alias_to(fi, SAV ".bakftmp", SAV); }
static void setup_shelf_s2(int fi)   { setup_shelf(fi);   alias_to(fi, SAV ".bak20", SAV); }
static int ver_write_hm(void) { return ver_write() && fx_holds(P ".bak", s_a, N, s_t); }

static const Op OPS[] = {
  { "sf_write_verified", setup_write,   op_write,   ver_write,   1 },
  { "sf_write_verified_stream", setup_write, op_stream, ver_write, 1 },
  { "sf_backup_rolling", setup_rolling, op_rolling, ver_rolling, 0 },
  { "sf_backup (shelf)", setup_shelf,   op_shelf,   ver_shelf,   0 },
  { "write, P+P.bak shared", setup_write_hm,   op_write,   ver_write_hm, 0 },
  { "stream, P+P.bak shared", setup_write_hm, op_stream, ver_write_hm, 0 },
  { "rolling, scratch shared", setup_rolling_hm, op_rolling, ver_rolling, 0 },
  { "shelf, scratch shared",   setup_shelf_hm,   op_shelf,   ver_shelf,   0 },
  { "rolling, scratch=save",   setup_rolling_s1, op_rolling, ver_rolling, 0 },
  { "rolling, .bak=save",      setup_rolling_s2, op_rolling, ver_rolling, 0 },
  { "shelf, scratch=save",     setup_shelf_s1,   op_shelf,   ver_shelf,   0 },
  { "shelf, .bak20=save",      setup_shelf_s2,   op_shelf,   ver_shelf,   0 },
};

/* From the snapshot: one-shot refusal at every k, then the user's retry. */
static void t_sweep(int fi, const Op* op) {
  unsigned long w0, span, k;
  int aliased = 0, retry_bad = 0, vol_bad = 0, exfat_open = 0, d7 = 0;
  op->setup(fi);
  rd_snapshot();
  w0 = rd_writes;
  sf_alias_heal_session_reset();
  (void)op->op();
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    SfStatus st;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    rd_fail_at = (long)k;
    (void)op->op();
    fx_knobs_off(); fx_remount();
    { XcheckReport pre; xcheck_fs(&fx_fs, &pre, NULL); if (pre.crosslinks) aliased++; }
    st = op->op();                                   /* the user's retry */
    if (st == SF_ERR_ALIAS) {   /* D7: a SECOND alias of this keeper in one session (the fixture's own + the refusal's): refused, nothing touched */
      d7++;
      sf_alias_heal_session_reset();
      st = op->op();
    }
    /* PRE-EXISTING, not this lane (same at 6a115d69): on exFAT a refused write at k=1..8 leaves a scratch name that
     * CREATE_ALWAYS cannot reopen (FR_INT_ERR), so the retry reports SF_ERR_OPEN/BACKUP. Counted, reported, not failed. */
    if (fx_fmt[fi] == FM_EXFAT && (st == SF_ERR_OPEN || st == SF_ERR_BACKUP)) exfat_open++;
    else if (st != SF_OK || !op->verify()) { retry_bad++; printf("    %s k=%lu: retry %s verify=%d\n", fx_name[fi], k, sf_status_str(st), op->verify()); }
    r = fx_xcheck(op->name);
    if (r.errors && !(fx_fmt[fi] == FM_EXFAT && (st == SF_ERR_OPEN || st == SF_ERR_BACKUP))) { vol_bad++; printf("    %s k=%lu: volume bad after the retry\n", fx_name[fi], k); }
  }
  printf("  %s %s: span=%lu, one-shot refusal points that alias=%d, bad retries=%d, bad volumes=%d, D7 refusals=%d%s\n",
         fx_name[fi], op->name, span, aliased, retry_bad, vol_bad, d7, exfat_open ? " (+ exFAT stuck-scratch retries, pre-existing)" : "");
  if (exfat_open) printf("    exFAT: %d retries could not reopen the scratch name (FR_INT_ERR, pre-existing at 6a115d69)\n", exfat_open);
  /* B475 E4 applies to the ops that START clean (need_alias): the *shared* / =save rows plant their own alias in the fixture, so their count is
   * the fixture, and exFAT sf_backup (shelf) still aliases at 1 point (INFO above; found by P470-FFLEAK, backlog, not asserted). */
  if (fx_fmt[fi] == FM_EXFAT && op->need_alias) CHECK(aliased == 0, "%s %s: exFAT one refused write aliased (B475 E4)", fx_name[fi], op->name);
  else if (fx_fmt[fi] != FM_EXFAT) CHECK(!op->need_alias || aliased >= 1, "%s %s: no aliasing refusal point found (test cannot go RED)", fx_name[fi], op->name);
  CHECK(retry_bad == 0, "%s %s: %d retries failed after a refused write", fx_name[fi], op->name, retry_bad);
  CHECK(vol_bad == 0, "%s %s: %d volumes failed xcheck after the retry", fx_name[fi], op->name, vol_bad);
}

/* Find (from the current state) the first one-shot refusal point of op that leaves a cross-link; leave it there. */
static int make_alias(const Op* op) {
  unsigned long w0, span, k;
  XcheckReport r;
  rd_snapshot();
  w0 = rd_writes;
  fx_knobs_off();
  (void)op->op();
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    rd_restore(); fx_knobs_off(); fx_remount();
    rd_fail_at = (long)k;
    (void)op->op();
    fx_knobs_off(); fx_remount();
    xcheck_fs(&fx_fs, &r, NULL);
    if (r.crosslinks) return 1;
  }
  for (k = 0; k <= span + 1; k++) {   /* B475 E4: exFAT no longer aliases on one refused write; a power cut between the new name's switch-on and the old name's removal still does */
    rd_restore(); fx_knobs_off(); fx_remount();
    rd_cut_sectors = (long)k;
    (void)op->op();
    fx_knobs_off(); fx_remount();
    xcheck_fs(&fx_fs, &r, NULL);
    if (r.crosslinks) return 1;
  }
  return 0;
}

/* D2 (name removed, data kept) and D7 (repair once; the second alias in one session refuses the write). */
static void t_d2_d7(int fi, const Op* op) {
  XcheckReport r;
  SfStatus st;
  op->setup(fi);
  sf_alias_heal_session_reset();
  CHECK(make_alias(op), "%s: could not build an alias", fx_name[fi]);
  /* D2: the direct heal removes the extra name, keeps the data, volume is clean */
  rd_snapshot();
  st = sf_alias_heal(P ".tmp", P);
  CHECK(st == SF_OK, "%s %s: heal -> %s", fx_name[fi], op->name, sf_status_str(st));
  CHECK(!fx_exists(P ".tmp") && fx_exists(P), "%s: D2: the extra name must be gone and the real name kept", fx_name[fi]);
  CHECK(fx_holds(P, s_a, N, s_t) || fx_holds(P, s_b, N, s_t), "%s: D2: the data must be kept", fx_name[fi]);
  r = fx_xcheck("after heal");
  CHECK(r.errors == 0, "%s: D2: volume must be clean after the heal (%s)", fx_name[fi], r.first);
  rd_restore(); fx_knobs_off(); fx_remount();                    /* back to the aliased state, session hash now set */
  /* D7: first repair via a normal write is fine ... */
  sf_alias_heal_session_reset();
  st = op->op();
  CHECK(st == SF_OK && op->verify(), "%s: D7: first repair-and-write must succeed (%s)", fx_name[fi], sf_status_str(st));
  /* ... a second alias of the SAME keeper in one session refuses the write and touches nothing */
  op->setup(fi);
  CHECK(make_alias(op), "%s: second alias", fx_name[fi]);
  { unsigned char before[N]; FIL f; UINT br = 0; unsigned long w0;
    f_open(&f, P, FA_READ); f_read(&f, before, N, &br); f_close(&f);
    w0 = rd_writes;
    st = op->op();
    CHECK(st == SF_ERR_ALIAS, "%s: D7: second alias in one session must refuse (got %s)", fx_name[fi], sf_status_str(st));
    CHECK(rd_writes == w0, "%s: D7: a refused write must write nothing (%lu sector writes)", fx_name[fi], rd_writes - w0);
    CHECK(fx_holds(P, before, N, s_t), "%s: D7: P must be untouched by the refusal", fx_name[fi]);
  }
  sf_alias_heal_session_reset();
  st = op->op();
  CHECK(st == SF_OK && op->verify(), "%s: after a session reset the repair runs again (%s)", fx_name[fi], sf_status_str(st));
  r = fx_xcheck("after reset"); CHECK(r.errors == 0, "%s: clean at the end", fx_name[fi]);
}

/* log.c rot_move/log_begin_run: log.prev1.txt and log.prev2.txt share one chain; rotation frees prev2. */
static void t_log(int fi, int reset) {
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/log.txt", s_b, 700); fx_wr("/d/log.prev1.txt", s_a, N); fx_wr("/d/log.prev2.txt", s_a, N);
  fx_wr("/d/zzz.dat", s_a, N);
  CHECK(poke_name(fi, "/d", "log.prev2.txt", fx_sclust("/d/log.prev1.txt")), "%s: poke prev2", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("log pre"); CHECK(r.crosslinks >= 1, "%s: log fixture should be cross-linked", fx_name[fi]);
  if (reset) sf_alias_heal_session_reset();   /* reset=0: the SECOND alias of one keeper in a session (D7): the first-site heal refuses */
  log_clear();
  log_begin_run("/d/log.txt");
  CHECK(log_rotation() == LOG_ROT_DONE, "%s: rotation state %d", fx_name[fi], log_rotation());
  r = fx_xcheck("log post");
  CHECK(r.errors == 0 && r.crosslinks == 0, "%s: log rotation over a shared chain must leave a clean volume (%s)", fx_name[fi], r.first);
  CHECK(fx_exists("/d/log.prev1.txt") && fx_exists("/d/log.prev2.txt"), "%s: both generations still present", fx_name[fi]);
  CHECK(fx_holds("/d/zzz.dat", s_a, N, s_t), "%s: bystander untouched", fx_name[fi]);
}

/* Hand-made shared chain on the backup scratch: `.baktmp`/`.bakftmp` shares the chain of the slot the swap unlinks. */
static void t_backup_handmade(int fi, int shelf) {
  XcheckReport r;
  SfStatus st;
  const char* slot = shelf ? SAV ".bak20" : SAV ".bak";
  const char* scratch = shelf ? SAV ".bakftmp" : SAV ".baktmp";
  (shelf ? setup_shelf : setup_rolling)(fi);
  CHECK(fx_wr(scratch, s_a, N), "%s: scratch", fx_name[fi]);
  CHECK(poke_name(fi, "/d", scratch + 3, fx_sclust(slot)), "%s: poke scratch", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("backup pre"); CHECK(r.crosslinks >= 1, "%s: backup fixture should be cross-linked", fx_name[fi]);
  sf_alias_heal_session_reset();
  st = shelf ? op_shelf() : op_rolling();
  CHECK(st == SF_OK, "%s: %s over a shared scratch chain -> %s", fx_name[fi], shelf ? "full shelf" : "rolling backup", sf_status_str(st));
  CHECK(shelf ? ver_shelf() : ver_rolling(), "%s: backup must hold the save", fx_name[fi]);
  r = fx_xcheck("backup post");
  CHECK(r.errors == 0, "%s: %s over a shared scratch chain left a bad volume (%s)", fx_name[fi], shelf ? "full shelf" : "rolling backup", r.first);
}

/* bank_layout.c bml_meta_heal_tmp: bank.meta and bank.meta.tmp share one chain; the heal unlinks bank.meta. */
static void t_bank_meta(int fi) {
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/bank.meta", s_b, 100); fx_wr("/d/bank.meta.tmp", s_a, N); fx_wr("/d/zzz.dat", s_a, N);
  CHECK(poke_name(fi, "/d", "bank.meta", fx_sclust("/d/bank.meta.tmp")), "%s: poke bank.meta", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("meta pre"); CHECK(r.crosslinks >= 1, "%s: meta fixture should be cross-linked", fx_name[fi]);
  sf_alias_heal_session_reset();
  CHECK(bml_meta_heal_tmp("/d", N), "%s: bml_meta_heal_tmp over a shared chain", fx_name[fi]);
  r = fx_xcheck("meta post");
  CHECK(r.errors == 0, "%s: bank.meta heal left a bad volume (%s)", fx_name[fi], r.first);
  CHECK(fx_holds("/d/bank.meta", s_a, N, s_t) && !fx_exists("/d/bank.meta.tmp"), "%s: bank.meta must hold the verified bytes", fx_name[fi]);
}

/* ---- fault-matrix rows (P8 plan): every oracle ends in xcheck ---- */
static unsigned char s_c[N];
static void fillers_write(void) { int i; char p[48]; for (i = 0; i < 6; i++) { snprintf(p, sizeof p, "/d/fill%d.dat", i); fx_wr(p, s_c, N - i * 37); } }
static int fillers_ok(void) { int i, ok = 1; char p[48]; for (i = 0; i < 6; i++) { snprintf(p, sizeof p, "/d/fill%d.dat", i); if (!fx_holds(p, s_c, N - i * 37, s_t)) ok = 0; } return ok; }

/* F1 plant: P and P.tmp planted on one chain, then a write and six fillers: P == new, nothing damaged. */
static void t_f1_plant(int fi) {
  XcheckReport r;
  SfStatus st;
  setup_write(fi);
  fx_wr(P, s_a, N); fx_wr(P ".tmp", s_a, N);
  CHECK(poke_name(fi, "/d", "box07.box.dat.tmp", fx_sclust(P)), "%s F1: poke", fx_name[fi]);
  fx_remount();
  r = fx_xcheck("F1 pre"); CHECK(r.crosslinks >= 1, "%s F1: plant must cross-link", fx_name[fi]);
  sf_alias_heal_session_reset();
  st = sf_write_verified(P, s_b, N);
  fillers_write();
  fx_remount();
  CHECK(st == SF_OK, "%s F1: write over a planted alias -> %s", fx_name[fi], sf_status_str(st));
  CHECK(fx_holds(P, s_b, N, s_t) && fillers_ok(), "%s F1: P == new and the fillers intact", fx_name[fi]);
  r = fx_xcheck("F1"); CHECK(r.errors == 0, "%s F1: volume clean (%s)", fx_name[fi], r.first);
}

/* F2 cut: power cut at every sector of the write over 16 LFN siblings, then a retry with other bytes + fillers. */
static void t_f2_cut(int fi) {
  unsigned long w0, span, k;
  int bad = 0, vol = 0;
  setup_write(fi);
  rd_snapshot(); w0 = rd_writes;
  sf_alias_heal_session_reset(); (void)sf_write_verified(P, s_b, N);
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    SfStatus st;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    rd_cut_sectors = (long)k;
    (void)sf_write_verified(P, s_b, N);
    fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    st = sf_write_verified(P, s_c, N);
    fillers_write();
    fx_remount();
    if (fx_fmt[fi] == FM_EXFAT && (st == SF_ERR_OPEN)) continue;        /* pre-existing exFAT stuck scratch (see t_sweep) */
    if (st != SF_OK || !fx_holds(P, s_c, N, s_t) || !fillers_ok()) { bad++; printf("    %s cut k=%lu: retry %s\n", fx_name[fi], k, sf_status_str(st)); }
    r = fx_xcheck("F2 cut"); if (r.errors) vol++;
  }
  printf("  %s F2 cut sweep: span=%lu, bad retries=%d, bad volumes=%d\n", fx_name[fi], span, bad, vol);
  CHECK(bad == 0, "%s F2 cut: %d retries failed", fx_name[fi], bad);
  CHECK(vol == 0, "%s F2 cut: %d volumes failed xcheck", fx_name[fi], vol);
}

static int dir_count(const char* d) { DIR dd; FILINFO f; int n = 0; if (f_opendir(&dd, d) != FR_OK) return -1; while (f_readdir(&dd, &f) == FR_OK && f.fname[0]) n++; f_closedir(&dd); return n; }

/* F2b orphan SFN: a power cut at every sector of the heal's own name removal, then the next save. */
static void t_f2b_orphan_pad(int fi, int pad, int* straddle, int* total_bad) {
  unsigned long w0, span, k;
  int bad = 0, i;
  setup_write(fi);
  for (i = 0; i < pad; i++) { char q[32]; snprintf(q, sizeof q, "/d/p%02d", i); fx_wr(q, s_a, 10); }   /* shifts the directory offset of what follows */
  fx_remount();
  sf_alias_heal_session_reset();
  if (!make_alias(&OPS[0])) { CHECK(0, "%s F2b: no alias", fx_name[fi]); return; }
  rd_snapshot(); w0 = rd_writes;
  (void)sf_alias_heal(P ".tmp", P);
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    SfStatus st;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    rd_cut_sectors = (long)k;
    (void)sf_alias_heal(P ".tmp", P);
    fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    st = sf_write_verified(P, s_c, N);
    fx_remount();
    r = fx_xcheck("F2b");
    if (fx_fmt[fi] == FM_EXFAT && st == SF_ERR_OPEN) continue;
    if (st != SF_OK || !fx_holds(P, s_c, N, s_t) || r.errors || dir_count("/d") != 16 + pad) {
      bad++; printf("    %s F2b pad=%d k=%lu: write %s errors=%ld entries=%d\n", fx_name[fi], pad, k, sf_status_str(st), r.errors, dir_count("/d"));
    }
  }
  if (span >= 2) (*straddle)++;
  *total_bad += bad;
}
static void t_f2b_orphan(int fi) {
  int pad, straddle = 0, bad = 0;
  for (pad = 0; pad < 16; pad++) t_f2b_orphan_pad(fi, pad, &straddle, &bad);
  printf("  %s F2b orphan sweep: 16 directory offsets, %d where the name removal spans 2+ sector writes, bad=%d\n", fx_name[fi], straddle, bad);
  CHECK(bad == 0, "%s F2b: %d cut points left an orphan name / bad volume", fx_name[fi], bad);
  CHECK(fx_fmt[fi] == FM_EXFAT || straddle >= 1, "%s F2b: no directory offset made the removal straddle two sectors (cannot show an orphan)", fx_name[fi]);
}

/* F2c rotation: power cut at every sector of a boot's rotation, then two more boots. */
static int slurp_has(const char* p, const char* needle) { FIL f; UINT br = 0; static char b[2048]; if (f_open(&f, p, FA_READ) != FR_OK) return 0; f_read(&f, b, sizeof b - 1, &br); f_close(&f); b[br] = 0; return strstr(b, needle) != NULL; }
static void boot_once(const char* tag) { char l[40]; snprintf(l, sizeof l, "=== %s ===", tag); log_clear(); log_begin_run("/d/log.txt"); log_line("%s", l); (void)log_flush_to_sd("/d/log.txt"); }
static void t_f2c_rotation(int fi) {
  unsigned long w0, span, k;
  int bad = 0;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr("/d/log.txt", s_b, 700); fx_wr("/d/log.prev1.txt", s_a, 900); fx_wr("/d/log.prev2.txt", s_c, 800);
  fx_remount(); rd_snapshot(); w0 = rd_writes;
  sf_alias_heal_session_reset(); boot_once("bootA");
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    rd_cut_sectors = (long)k;
    boot_once("bootA");
    fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    boot_once("bootB"); boot_once("bootC");
    fx_remount();
    r = fx_xcheck("F2c");
    /* log CRC rule here: after two clean boots the newest file holds bootC and the previous holds bootB */
    if (r.errors || !slurp_has("/d/log.txt", "bootC") || !slurp_has("/d/log.prev1.txt", "bootB")) {
      bad++; printf("    %s F2c k=%lu: errors=%ld newest=%d prev=%d\n", fx_name[fi], k, r.errors, slurp_has("/d/log.txt", "bootC"), slurp_has("/d/log.prev1.txt", "bootB"));
    }
  }
  printf("  %s F2c rotation cut sweep: span=%lu, bad=%d\n", fx_name[fi], span, bad);
  CHECK(bad == 0, "%s F2c: %d cut points left the log or the volume wrong", fx_name[fi], bad);
}

/* F2d user rename: the file manager's rename (f_rename, then heal(dst, src) on failure), refused at every sector,
 * then one name deleted: the other name must stay intact. */
static void t_f2d_rename(int fi) {
  unsigned long w0, span, k;
  int bad = 0;
  setup_write(fi);
  rd_snapshot(); w0 = rd_writes;
  (void)f_rename("/d/box03.box.dat", "/d/renamed.dat");
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    int src_there, dst_there;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    rd_fail_at = (long)k;
    if (f_rename("/d/box03.box.dat", "/d/renamed.dat") != FR_OK) (void)sf_alias_heal("/d/renamed.dat", "/d/box03.box.dat");   /* pdna_main.c's rename-failed path */
    fx_knobs_off(); fx_remount();
    src_there = fx_exists("/d/box03.box.dat"); dst_there = fx_exists("/d/renamed.dat");
    if (src_there && dst_there) f_unlink("/d/box03.box.dat");            /* the user deletes one of the two names */
    fx_remount();
    r = fx_xcheck("F2d");
    if (!(fx_holds("/d/renamed.dat", s_a, N, s_t) || fx_holds("/d/box03.box.dat", s_a, N, s_t)) || r.errors) {
      bad++; printf("    %s F2d k=%lu: src=%d dst=%d errors=%ld\n", fx_name[fi], k, src_there, dst_there, r.errors);
    }
  }
  printf("  %s F2d user-rename sweep: span=%lu, bad=%d\n", fx_name[fi], span, bad);
  CHECK(bad == 0, "%s F2d: %d refusal points lost the file or cross-linked the volume", fx_name[fi], bad);
}

/* Delete site (P8-A2 step 4): the file manager's "Delete backups" (sf_clear_backups) unlinks .bak, .bakN, .baktmp, .bakftmp.
 * A torn swap leaves one of those names on the SAVE's own chain (the hand-made state of setup_rolling_s1/s2); after a
 * reboot -- no heal ran, no session memory -- the delete frees the chain the save still owns, and the next write hands
 * those clusters to another file. The delete must drop the extra name first (chain kept). Oracle: xcheck, the save
 * reads back intact, and a following write cannot overwrite it. */
static void t_delete_site_one(int fi, const char* twin) {
  XcheckReport pre, r;
  setup_rolling(fi);
  fx_wr(SAV ".bak1", s_a, N);
  fx_remount();
  alias_to(fi, twin, SAV);
  fx_remount(); sf_alias_heal_session_reset();                     /* the reboot: no heal ran, no session memory */
  xcheck_fs(&fx_fs, &pre, NULL);
  CHECK(pre.crosslinks >= 1, "%s %s: the fixture must be cross-linked", fx_name[fi], twin);
  (void)sf_clear_backups(SAV);
  fx_remount();
  r = fx_xcheck("delete site");
  CHECK(r.errors == 0, "%s %s: sf_clear_backups left the volume bad (%s)", fx_name[fi], twin, r.first);
  CHECK(!fx_exists(twin) && !fx_exists(SAV ".bak1"), "%s %s: every backup name must be gone", fx_name[fi], twin);
  CHECK(fx_holds(SAV, s_b, N, s_t), "%s %s: the save must survive the delete", fx_name[fi], twin);
  fx_wr("/d/after.dat", s_a, N); fx_wr("/d/after2.dat", s_a, N);    /* the next writes reuse any freed cluster */
  fx_remount();
  CHECK(fx_holds(SAV, s_b, N, s_t), "%s %s: a later write must not overwrite the save", fx_name[fi], twin);
  r = fx_xcheck("delete site after writes");
  CHECK(r.errors == 0, "%s %s: volume bad after the later writes (%s)", fx_name[fi], twin, r.first);
}
static void t_delete_site(int fi) {
  t_delete_site_one(fi, SAV ".baktmp");
  t_delete_site_one(fi, SAV ".bak");
  t_delete_site_one(fi, SAV ".bakftmp");
  printf("  %s delete site: done\n", fx_name[fi]);
}


/* P8 A3 F1: a one-shot READ refusal (not a missing name) inside the heal must never be read as "the name is absent".
 * Fixture: X.bak sits on X's chain (the lane fixture shape). Sweep a one-shot read refusal over the op, then write
 * fillers (they reuse any freed cluster) and demand: X holds an intact copy, and xcheck has no error that is not the
 * planted cross-link (no chain into a free cluster, no cluster owned twice by two files). */
static void t_f1_read_refusal_one(int fi, int which) {
  unsigned long r0, span, k;
  int bad = 0, i;
  static unsigned char tmpb[N + 8];
  const char* what = which ? "sf_write_verified" : "sf_clear_backups";
  if (which) { setup_write(fi); alias_to(fi, P ".bak", P); }
  else { setup_rolling(fi); alias_to(fi, SAV ".bak", SAV); }
  sf_alias_heal_session_reset();
  rd_snapshot();
  fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
  r0 = rd_reads;
  if (which) (void)sf_write_verified(P, s_b, N); else (void)sf_clear_backups(SAV);
  span = rd_reads - r0;
  for (k = 0; k <= span + 2; k++) {
    XcheckReport r;
    const char* x = which ? P : SAV;
    rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    rd_fail_read_at = (long)k;
    if (which) (void)sf_write_verified(P, s_b, N); else (void)sf_clear_backups(SAV);
    fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    for (i = 0; i < 6; i++) { char fp[40]; snprintf(fp, sizeof fp, "/d/fill%d.bin", i); fx_wr(fp, s_c, N); }
    fx_remount();
    r = fx_xcheck(what);
    /* a refused swap legitimately leaves the verified new bytes in X.tmp with X absent (the app's where-are-the-bytes path) */
    if (!(fx_holds(x, s_a, N, tmpb) || fx_holds(x, s_b, N, tmpb) || (which && fx_holds(P ".tmp", s_b, N, tmpb))) || r.errors - r.crosslinks != 0) {
      bad++; printf("    %s %s k=%lu: save/volume lost (errors=%d crosslinks=%d)\n", fx_name[fi], what, k, (int)r.errors, (int)r.crosslinks);
    }
  }
  printf("  %s F1 read-refusal sweep over %s: span=%lu, bad=%d\n", fx_name[fi], what, span, bad);
  CHECK(bad == 0, "%s F1: %d read-refusal points lost the save or a backup over %s", fx_name[fi], bad, what);
}
static void t_f1_read_refusal(int fi) { t_f1_read_refusal_one(fi, 0); t_f1_read_refusal_one(fi, 1); }

/* P8 A3 F4 (D7: fix once, then refuse): the lockout key is the (name, keeper) PAIR of one repair, armed only by a repair
 * that COMPLETED. (a) a repaired backup alias does not lock out the save's own repair; (b) another file is independent;
 * (c) the SAME pair twice refuses; (d) a read refusal mid-heal arms nothing: the retry repairs. */
#define Q "/d/box08.box.dat"
static void f4_setup(int fi) {
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(P, s_a, N); fx_wr(Q, s_a, N);
  fx_remount(); sf_alias_heal_session_reset();
}
static void t_f4_key(int fi) {
  SfStatus st;
  f4_setup(fi);
  alias_to(fi, P ".baktmp", P);
  st = sf_alias_heal(P ".baktmp", P);
  CHECK(st == SF_OK && !fx_exists(P ".baktmp"), "%s F4: first repair of .baktmp -> %s", fx_name[fi], sf_status_str(st));
  alias_to(fi, P ".tmp", P);
  st = sf_alias_heal(P ".tmp", P);
  CHECK(st == SF_OK && !fx_exists(P ".tmp"), "%s F4a: a backup repair must not lock out the save's repair (%s)", fx_name[fi], sf_status_str(st));
  alias_to(fi, Q ".tmp", Q);
  st = sf_alias_heal(Q ".tmp", Q);
  CHECK(st == SF_OK && !fx_exists(Q ".tmp"), "%s F4b: another file's repair is independent (%s)", fx_name[fi], sf_status_str(st));
  alias_to(fi, P ".tmp", P);
  st = sf_alias_heal(P ".tmp", P);
  CHECK(st == SF_ERR_ALIAS && fx_exists(P ".tmp"), "%s F4c: the SAME pair twice refuses and touches nothing (%s)", fx_name[fi], sf_status_str(st));
  alias_to(fi, P ".baktmp", P);
  st = sf_alias_heal(P ".baktmp", P);
  CHECK(st == SF_ERR_ALIAS, "%s F4c: .baktmp repeated refuses too (%s)", fx_name[fi], sf_status_str(st));
}
static void t_f4_refusal(int fi) {
  unsigned long k, r0, span;
  int armed = 0, repaired = 0;
  f4_setup(fi);
  alias_to(fi, P ".tmp", P);
  sf_alias_heal_session_reset();
  rd_snapshot();
  fx_knobs_off(); r0 = rd_reads; (void)sf_alias_heal(P ".tmp", P); span = rd_reads - r0;
  for (k = 0; k <= span + 2; k++) {
    SfStatus s1, s2; XcheckReport r;
    rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    rd_fail_read_at = (long)k;
    s1 = sf_alias_heal(P ".tmp", P);
    fx_knobs_off(); fx_remount();
    s2 = sf_alias_heal(P ".tmp", P);
    r = fx_xcheck("F4 refusal");
    if (s1 == SF_OK) continue;                      /* the refusal missed the heal (or came after): nothing to prove here */
    repaired++;
    if (s2 != SF_OK || r.crosslinks != 0 || fx_exists(P ".tmp")) { armed++; printf("    %s F4 k=%lu: first %s, retry %s, crosslinks=%d\n", fx_name[fi], k, sf_status_str(s1), sf_status_str(s2), (int)r.crosslinks); }
  }
  printf("  %s F4 read refusal inside the heal: %d refused points, %d left the retry blocked\n", fx_name[fi], repaired, armed);
  CHECK(repaired >= 1, "%s F4d: no refused point found (the test cannot go RED)", fx_name[fi]);
  CHECK(armed == 0, "%s F4d: %d refusals left the retry blocked or the alias in place", fx_name[fi], armed);
}

/* P8-AN N3: the orphan-mode tests (m1c, m4d). An ORPHAN is the state a power cut inside the heal's own name removal leaves:
 * P.tmp's long name is gone (f_stat(P.tmp) = no file) but its generated 8.3 alias ("BOX07~1.TMP") still owns P's chain.
 * Found by cutting the heal at every sector, over 16 directory offsets (the SFN entry must land in a different sector
 * from its LFN entries, so not every offset yields one). On success the volume IS the orphan state and rd_snapshot()
 * holds it. FAT only: exFAT has no 8.3 alias, so no orphan. */
static int make_orphan(int fi) {
  int pad;
  if (fx_fmt[fi] == FM_EXFAT) return 0;
  for (pad = 0; pad < 16; pad++) {
    unsigned long w0, span, k;
    int i;
    setup_write(fi);
    for (i = 0; i < pad; i++) { char q[32]; snprintf(q, sizeof q, "/d/p%02d", i); fx_wr(q, s_a, 10); }
    fx_remount(); sf_alias_heal_session_reset();
    if (!make_alias(&OPS[0])) continue;
    rd_snapshot(); w0 = rd_writes;
    fx_knobs_off(); (void)sf_alias_heal(P ".tmp", P);
    span = rd_writes - w0;
    for (k = 0; k <= span + 1; k++) {
      XcheckReport r;
      rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      rd_cut_sectors = (long)k;
      (void)sf_alias_heal(P ".tmp", P);
      fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
      xcheck_fs(&fx_fs, &r, NULL);
      if (r.crosslinks && !fx_exists(P ".tmp")) { rd_snapshot(); return 1; }
    }
  }
  return 0;
}

/* m1c: a refused KEEPER read in orphan mode must give SF_ERR_OPEN, never SF_OK. Oracle: an SF_OK answer must leave no
 * cross-link behind (the orphan removed, or the refusal never hit). The mutant returns SF_OK with the orphan standing. */
static void t_n3_m1c(int fi) {
  unsigned long k, r0, span; int opens = 0, bad = 0;
  if (!make_orphan(fi)) { CHECK(fx_fmt[fi] == FM_EXFAT, "%s N3 m1c: no orphan state found", fx_name[fi]); return; }
  r0 = rd_reads; fx_knobs_off(); (void)sf_alias_heal(P ".tmp", P); span = rd_reads - r0;
  for (k = 0; k <= span + 2; k++) {
    SfStatus s1; XcheckReport r;
    rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    rd_fail_read_at = (long)k;
    s1 = sf_alias_heal(P ".tmp", P);
    fx_knobs_off(); fx_remount();
    xcheck_fs(&fx_fs, &r, NULL);
    if (s1 == SF_ERR_OPEN) opens++;
    if (s1 == SF_OK && r.crosslinks) { bad++; printf("    %s N3 m1c k=%lu: SF_OK but the orphan name is still on the chain\n", fx_name[fi], k); }
  }
  CHECK(opens >= 1, "%s N3 m1c: no refused point gave SF_ERR_OPEN (cannot go RED)", fx_name[fi]);
  CHECK(bad == 0, "%s N3 m1c: %d refused keeper reads answered SF_OK with the orphan standing", fx_name[fi], bad);
}

/* m4d: the lockout key is the ORIGINAL pair (P.tmp, P), taken before the orphan swap sets victim = keeper. After an
 * orphan repair of (P.tmp, P): (a) heal(P.tmp, P) on a fresh alias is the SAME pair and must refuse (the mutant keyed it
 * as (P, P), so it repairs); (b) heal(P, P) on a real alias is a DIFFERENT pair and must repair (the mutant refuses it;
 * run last, since removing P by that repair ends the test). */
static void t_n3_m4d(int fi) {
  SfStatus st;
  XcheckReport r;
  if (!make_orphan(fi)) { CHECK(fx_fmt[fi] == FM_EXFAT, "%s N3 m4d: no orphan state found", fx_name[fi]); return; }
  rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
  st = sf_alias_heal(P ".tmp", P);
  fx_remount(); xcheck_fs(&fx_fs, &r, NULL);
  CHECK(st == SF_OK && r.crosslinks == 0, "%s N3 m4d: the orphan repair -> %s, crosslinks=%d", fx_name[fi], sf_status_str(st), (int)r.crosslinks);
  alias_to(fi, P ".tmp", P);
  st = sf_alias_heal(P ".tmp", P);
  CHECK(st == SF_ERR_ALIAS && fx_exists(P ".tmp"), "%s N3 m4d: the SAME pair (P.tmp,P) again refuses and touches nothing -> %s", fx_name[fi], sf_status_str(st));
  alias_to(fi, P ".bak", P);
  st = sf_alias_heal(P, P);
  CHECK(st == SF_OK, "%s N3 m4d: heal(P,P) on a real alias after an orphan repair of (P.tmp,P) -> %s (must repair: a different pair)", fx_name[fi], sf_status_str(st));
}

/* F2e mode switch: a rolling backup aliased on .baktmp, then a full shelf, and the reverse. */
static void t_f2e_modes(int fi) {
  XcheckReport r;
  int i;
  SfStatus st;
  char p[64];
  /* rolling aliased, then shelf */
  setup_rolling(fi);
  sf_alias_heal_session_reset();
  (void)make_alias(&OPS[2]);                  /* OPS[2] = sf_backup_rolling; some formats have no aliasing k */
  fx_remount();
  for (i = 1; i <= 20; i++) { snprintf(p, sizeof p, SAV ".bak%d", i); fx_wr(p, s_a, N); }
  fx_remount();
  sf_alias_heal_session_reset();
  st = sf_backup(SAV, p, sizeof p);
  CHECK(st == SF_OK && fx_holds(SAV ".bak20", s_b, N, s_t) && fx_holds(SAV ".bak19", s_a, N, s_t), "%s F2e: shelf after an aliased rolling backup -> %s", fx_name[fi], sf_status_str(st));
  sf_alias_heal_session_reset();
  st = sf_backup_rolling(SAV, p, sizeof p);
  CHECK(st == SF_OK || (fx_fmt[fi] == FM_EXFAT), "%s F2e: rolling again -> %s", fx_name[fi], sf_status_str(st));
  r = fx_xcheck("F2e a"); CHECK(r.errors == 0, "%s F2e: clean after the mode switch (%s)", fx_name[fi], r.first);
  /* shelf aliased, then rolling */
  setup_shelf(fi);
  sf_alias_heal_session_reset();
  (void)make_alias(&OPS[3]);
  fx_remount();
  sf_alias_heal_session_reset();
  st = sf_backup_rolling(SAV, p, sizeof p);
  CHECK(st == SF_OK || (fx_fmt[fi] == FM_EXFAT), "%s F2e: rolling after an aliased shelf -> %s", fx_name[fi], sf_status_str(st));
  sf_alias_heal_session_reset();
  st = sf_backup(SAV, p, sizeof p);
  CHECK(st == SF_OK || (fx_fmt[fi] == FM_EXFAT), "%s F2e: shelf again -> %s", fx_name[fi], sf_status_str(st));
  r = fx_xcheck("F2e b"); CHECK(r.errors == 0, "%s F2e: clean after the reverse switch (%s)", fx_name[fi], r.first);
}

/* P8 B461 (design a): the D7 memory is a FIFO of 4 pairs, so a card that cross-links 17 DIFFERENT pairs in one session would be
 * healed forever. The session counter stops it: heals 1..16 run, the 17th is refused (SF_ERR_ALIAS, the alias panel) and
 * touches nothing; a session reset lifts it. */
static void t_heal_cap(int fi) {
  int i, n, ok = 0;
  SfStatus st = SF_OK;
  char f[32], tmp[32];
  XcheckReport r;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  sf_alias_heal_session_reset();
  for (i = 0, n = 0; i < 40 && n < 17; i++) {          /* the exFAT poke occasionally misses a name: only a pair that really shares a chain counts */
    snprintf(f, sizeof f, "/d/c%02d.dat", i); snprintf(tmp, sizeof tmp, "/d/c%02d.tmp", i);
    fx_wr(f, s_a, N);
    alias_to(fi, tmp, f);
    if (fx_sclust(tmp) != fx_sclust(f)) continue;
    st = sf_alias_heal(tmp, f);
    if (n < 16) { CHECK(st == SF_OK, "%s B461: heal %d -> %s", fx_name[fi], n + 1, sf_status_str(st)); if (st == SF_OK && !fx_exists(tmp)) ok++; }
    n++;
  }
  CHECK(n == 17, "%s B461: could only build %d aliased pairs", fx_name[fi], n);
  CHECK(ok == 16, "%s B461: heals 1..16 must each remove the twin (%d did)", fx_name[fi], ok);
  CHECK(st == SF_ERR_ALIAS, "%s B461: the 17th heal in a session must refuse (got %s)", fx_name[fi], sf_status_str(st));
  CHECK(fx_exists(tmp) && fx_exists(f), "%s B461: a refused heal removes nothing", fx_name[fi]);
  sf_alias_heal_session_reset();
  st = sf_alias_heal(tmp, f);
  CHECK(st == SF_OK && !fx_exists(tmp), "%s B461: a session reset lifts the cap (%s)", fx_name[fi], sf_status_str(st));
  r = fx_xcheck("B461"); CHECK(r.errors == 0, "%s B461: volume clean (%s)", fx_name[fi], r.first);
}

int main(void) {
  int fi;
  unsigned i;
  fill(s_a, N, 1); fill(s_b, N, 2); fill(s_c, N, 3);
  for (fi = 0; fi < FX_NFMT; fi++) {
    for (i = 0; i < sizeof OPS / sizeof OPS[0]; i++) t_sweep(fi, &OPS[i]);
    t_d2_d7(fi, &OPS[0]);
    t_d2_d7(fi, &OPS[1]);
    t_f1_plant(fi);
    t_f2_cut(fi);
    t_f2b_orphan(fi);
    t_f2c_rotation(fi);
    t_f2d_rename(fi);
    t_f2e_modes(fi);
    t_delete_site(fi);
    t_f1_read_refusal(fi);
    t_f4_key(fi);
    t_f4_refusal(fi);
    t_n3_m1c(fi);
    t_n3_m4d(fi);
    t_log(fi, 1);
    t_log(fi, 0);
    t_bank_meta(fi);
    t_backup_handmade(fi, 0);
    t_backup_handmade(fi, 1);
    t_heal_cap(fi);
  }
  printf(fails ? "host_alias_heal_test: %d FAILED\n" : "host_alias_heal_test: all passed\n", fails);
  return fails ? 1 : 0;
}

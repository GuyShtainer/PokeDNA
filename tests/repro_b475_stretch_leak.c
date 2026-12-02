/* REPRODUCTION, RED on purpose, NOT in the host suite (name has no host_ prefix): the leak is in vendored lib/fatfs/ff.c create_chain
 * (B475 stops there, main loop decides). B475: a card write fault during the journal-folder stretch must not leave a lost (allocated, unowned) cluster.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/repro_b475_stretch_leak.c source/journal.c source/journal_undo.c source/journal_fs.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hjst && /tmp/hjst
 *
 * The journal folder /PokeDNA/journal/<key>/ is planted with empty files until its directory cluster is exactly full
 * (the next create must stretch it). jrn_prepare (the first fill: the ring of slot files + the first segment) then runs with
 * ONE refused write at every sector k of its window (rd_fail_at = k, healthy after), on FAT16 / FAT32 / exFAT. After each run
 * the volume is re-mounted and xcheck must report 0 errors and 0 lost clusters; the journal must still prepare on a retry.
 * Control: k = -1 (no fault) must itself be 0 lost, and the sweep must have reached the stretch (stretched > 0). */
#include "jrn_harness.h"
#include "xcheck.h"

#ifndef STRIDE
#define STRIDE 1
#endif
#define KEY 0x1122334455667788ull

static long g_lost2, g_l2count, g_lost, g_lfirst, g_llast, g_lcount;
static void knobs_off(void) {
  rd_fail_at = -1; rd_cut_sectors = -1; rd_cut_fired = 0; rd_cut_torn = 0;
  rd_fail_reads_after = -1; rd_fail_read_at = -1; rd_fail_all_writes = 0; rd_lie_writes = 0; rd_lie_after = -1; rd_protect = 0;
}

static void keydir(char* o, size_t n) { char hex[17]; jrn_key_hex(KEY, hex); snprintf(o, n, ROOT "/%s", hex); }

/* plant empty files in the key folder until `cap` more would stretch it; returns the count planted (0 = failure) */
static unsigned plant(BYTE fmt, unsigned cap) {
  char d[96], p[128]; unsigned i; FIL f; DWORD before;
  card_fresh(fmt);
  CHECK(f_mkdir(ROOT) == FR_OK, "mkdir root");
  keydir(d, sizeof d);
  CHECK(f_mkdir(d) == FR_OK, "mkdir key");
  { DWORD nf; FATFS* pf; f_getfree("", &nf, &pf); }
  for (i = 0; i < cap; i++) {
    before = s_fs.free_clst;
    snprintf(p, sizeof p, "%s/Z%05u.DAT", d, i);
    if (f_open(&f, p, FA_WRITE | FA_CREATE_NEW) != FR_OK) return 0;
    f_close(&f);
    if (s_fs.free_clst != before) return i;   /* this create stretched the folder: i files fill it exactly */
  }
  return 0;
}

static XcheckReport judge(void) {
  XcheckReport r;
  knobs_off();
  card_remount();
  xcheck_fs(&s_fs, &r, NULL);
  return r;
}

static int one(BYTE fmt, unsigned nplant, long k, unsigned long* win) {
  Jrn j; int rc; XcheckReport r; unsigned got; unsigned long w0;
  got = plant(fmt, 4096);
  if (got != nplant) { CHECK(0, "replant %u != %u", got, nplant); return -1; }
  /* the plant above stretched on its last create; rebuild exactly full instead */
  card_fresh(fmt); f_mkdir(ROOT);
  { char d[96], p[128]; unsigned i; FIL f; keydir(d, sizeof d); f_mkdir(d);
    for (i = 0; i < nplant; i++) { snprintf(p, sizeof p, "%s/Z%05u.DAT", d, i); if (f_open(&f, p, FA_WRITE | FA_CREATE_NEW) == FR_OK) f_close(&f); } }
  card_remount();
  g_jopen_segs = 2;
  CHECK(jopen(&j, KEY) == JRN_OK, "open");
  rd_fail_at = k; w0 = rd_writes;
  rc = jrn_prepare(&j);
  if (win) *win = rd_writes - w0;
  knobs_off();                          /* the card heals; the app keeps running on the SAME mount (a dirty FatFs window is NOT dropped) */
  { Jrn j2; int rc2 = jopen(&j2, KEY); if (rc2 == JRN_OK) rc2 = jrn_prepare(&j2);
    CHECK(rc2 == JRN_OK, "fmt %d k=%ld: retry prepare rc %d", (int)fmt, k, rc2);
    r = judge();                        /* the card as the NEXT boot sees it */
    CHECK(r.errors == 0, "fmt %d k=%ld rc=%d: xcheck errors %ld (%s)", (int)fmt, k, rc, r.errors, r.first);
#ifdef VERB
    printf("k=%ld rc=%d lost=%ld\n", k, rc, r.lost);
#endif
    g_lost = r.lost;
    if (r.lost) { if (g_lfirst < 0) g_lfirst = k; g_llast = k; g_lcount++; } }
  return rc;
}

int main(void) {
  static const BYTE fm[3] = { FM_FAT, FM_FAT32, FM_EXFAT };
  static const char* const nm[3] = { "FAT16", "FAT32", "exFAT" };
  unsigned fi;
  for (fi = 0; fi < 3; fi++) {
    unsigned np = plant(fm[fi], 4096); unsigned long win = 0; long k; int faulted = 0;
    CHECK(np > 4, "%s: plant count %u", nm[fi], np);
    one(fm[fi], np, -1, &win);
    CHECK(win > 10, "%s: control window %lu sectors", nm[fi], win);
    CHECK(g_lost == 0, "%s: control run leaves %ld lost", nm[fi], g_lost);
    g_lfirst = -1; g_llast = -1; g_lcount = 0; g_l2count = 0;
    for (k = 0; k < (long)win; k += STRIDE) { if (one(fm[fi], np, k, 0) != 0) faulted++; }
    printf("%s: planted %u, window %lu sectors, %d faults surfaced as a prepare failure; lost-cluster faults: %ld (first k=%ld, last k=%ld)\n", nm[fi], np, win, faulted, g_lcount, g_lfirst, g_llast);
    CHECK(g_lcount == 0, "%s: %ld fault points leave a lost cluster", nm[fi], g_lcount);
    CHECK(faulted > 0, "%s: no fault reached the prepare (the sweep proves nothing)", nm[fi]);
  }
  printf("host_jrn_stretch: %lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

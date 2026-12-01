/* P8 lane A, 4460 + D3: sf_where_are_the_bytes gives a THREE-way answer and a bounded re-mount.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_where_test.c tests/hostfat/xcheck.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hwhere && /tmp/hwhere
 *
 * Real lib/fatfs over the RAM disk on FAT16, FAT32 (163,840 sectors) and exFAT. A PERSISTENT failure (rd_cut_sectors:
 * a power cut at one sector, then every write refused; NOT rd_fail_at, which FatFs heals by itself) leaves FatFs'
 * dirty window unflushable, so reads fail and the old two-way answer said "Card kept neither copy".
 *   t_where_unknown  reads dead for good (also the re-mount): UNKNOWN, never NEITHER; the re-mount is tried ONCE.
 *   t_where_stat     one read refused at every point of a TMP_AND_OLD check: never TMP_ONLY / NEITHER.
 *   t_where_remount  the cut sweep: with the volume registered the answer is the truth a fresh mount sees.
 *   t_remount_cap    3 per session; no volume registered: none; a call that fails twice mounts exactly once.
 *   t_d2_log         the extra name removed quietly leaves its log line.
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"

static char s_log[8192];
void log_line(const char* fmt, ...) {
  va_list ap; size_t n = strlen(s_log);
  va_start(ap, fmt);
  if (n + 300 < sizeof s_log) { vsnprintf(s_log + n, 300, fmt, ap); strcat(s_log, "\n"); }
  va_end(ap);
}

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define N 4096u
#define P "/d/box07.box.dat"
static unsigned char s_a[N], s_b[N], s_t[N + 8];
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 9)); }
static const char* WN[] = { "NEITHER", "TMP_ONLY", "TMP_AND_OLD", "TARGET", "UNKNOWN" };

static void setup(int fi) {
  int i;
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 16; i++) { char p[64]; snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_a, N); }
  fx_remount();
  sf_set_volume(&fx_fs); sf_remount_session_reset();
}
static SfWhere truth_now(void) {   /* what a FRESH mount of the quiet card holds */
  int tn, pn, pe;
  fx_knobs_off(); fx_remount();
  tn = fx_holds(P ".tmp", s_b, N, s_t); pn = fx_holds(P, s_b, N, s_t); pe = fx_exists(P);
  return tn ? (pe ? SF_WHERE_TMP_AND_OLD : SF_WHERE_TMP_ONLY) : (pn ? SF_WHERE_TARGET : SF_WHERE_NEITHER);
}

/* sweep the cut over sf_write_verified; fn(k) runs at every point where the write ends in SF_ERR_RENAME with the cut live */
typedef void (*CutFn)(int fi, unsigned long k, int* hits);
static int cut_sweep(int fi, CutFn fn) {
  unsigned long w0, span, k; int hits = 0;
  setup(fi);
  rd_snapshot();
  w0 = rd_writes; (void)sf_write_verified(P, s_b, N); span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    SfStatus st;
    rd_restore(); fx_knobs_off(); fx_remount(); sf_remount_session_reset();
    rd_cut_sectors = (long)k; rd_cut_torn = 0;
    st = sf_write_verified(P, s_b, N);
    if (st != SF_ERR_RENAME) continue;
    fn(fi, k, &hits);
  }
  fx_knobs_off(); fx_remount();
  return hits;
}

static void at_unknown(int fi, unsigned long k, int* hits) {
  SfWhere w;
  unsigned c0 = sf_remount_count();
  rd_fail_reads_after = 0;                          /* reads are dead from here on, for good (so is the re-mount) */
  w = sf_where_are_the_bytes(P, s_b, N);
  (*hits)++;
  CHECK(w == SF_WHERE_UNKNOWN, "%s k=%lu: reads dead: expected UNKNOWN, got %s", fx_name[fi], k, WN[w]);
  CHECK(sf_remount_count() == c0 + 1, "%s k=%lu: the re-mount must be tried exactly once per call (%u -> %u)", fx_name[fi], k, c0, sf_remount_count());
}
static void t_where_unknown(int fi) {
  int hits = cut_sweep(fi, at_unknown);
  CHECK(hits >= 1, "%s: no refused-rename point found (test cannot go RED)", fx_name[fi]);
  printf("  %s where_unknown: %d persistent-failure points -> UNKNOWN\n", fx_name[fi], hits);
}

static void at_remount(int fi, unsigned long k, int* hits) {
  SfWhere w = sf_where_are_the_bytes(P, s_b, N);    /* the cut is STILL live: writes refused, reads work */
  unsigned used = sf_remount_count();
  SfWhere t = truth_now();
  (*hits)++;
  CHECK(w == t, "%s k=%lu: answered %s, a fresh mount sees %s", fx_name[fi], k, WN[w], WN[t]);
  CHECK(w != SF_WHERE_UNKNOWN, "%s k=%lu: reads work, so UNKNOWN is a wrong answer", fx_name[fi], k);
  if (used) (*hits) += 1000;                        /* count the points where the re-mount did the work */
}
static void t_where_remount(int fi) {
  int hits = cut_sweep(fi, at_remount);
  CHECK(hits >= 1, "%s: no refused-rename point found (test cannot go RED)", fx_name[fi]);
  CHECK(hits >= 1000, "%s: the re-mount never fired in the sweep: the test does not exercise it", fx_name[fi]);
  printf("  %s where_remount: %d points, re-mount fired at %d\n", fx_name[fi], hits % 1000, hits / 1000);
}

/* P.tmp = the new bytes, P = the old ones: the truth is TMP_AND_OLD. One read refused at every point: the
 * existence check of P must never turn a refused stat into "P is gone" (TMP_ONLY), nor a refused read into NEITHER. */
static void t_where_stat(int fi) {
  unsigned long r0, span, j; int bad = 0, unk = 0, ok = 0;
  setup(fi);
  fx_wr(P, s_a, N); fx_wr(P ".tmp", s_b, N);
  sf_set_volume(NULL);                              /* pass one is final: no re-mount to hide the first answer */
  fx_remount();
  rd_snapshot();
  r0 = rd_reads; (void)sf_where_are_the_bytes(P, s_b, N); span = rd_reads - r0;
  for (j = 0; j <= span + 1; j++) {
    SfWhere w;
    rd_restore(); fx_knobs_off(); fx_remount();
    rd_fail_read_at = (long)j;
    w = sf_where_are_the_bytes(P, s_b, N);
    fx_knobs_off();
    if (w == SF_WHERE_TMP_AND_OLD) ok++;
    else if (w == SF_WHERE_UNKNOWN) unk++;
    else { bad++; printf("    %s j=%lu: truth TMP_AND_OLD, answered %s\n", fx_name[fi], j, WN[w]); }
  }
  CHECK(bad == 0, "%s: %d one-shot read refusals gave a false answer", fx_name[fi], bad);
  CHECK(unk >= 1, "%s: no read refusal reached the check (test cannot go RED)", fx_name[fi]);
  printf("  %s where_stat: span=%lu sectors, true answer=%d, UNKNOWN=%d, false=%d\n", fx_name[fi], span, ok, unk, bad);
  sf_set_volume(&fx_fs);
}

static void t_remount_cap(int fi) {
  int i; SfWhere w;
  setup(fi);
  fx_wr(P, s_a, N); fx_wr(P ".tmp", s_b, N); fx_remount();
  rd_fail_reads_after = 0;
  for (i = 1; i <= 3; i++) {
    w = sf_where_are_the_bytes(P, s_b, N);
    CHECK(w == SF_WHERE_UNKNOWN, "%s call %d: UNKNOWN expected, got %s", fx_name[fi], i, WN[w]);
    CHECK(sf_remount_count() == (unsigned)i, "%s call %d: %u re-mounts, expected %d", fx_name[fi], i, sf_remount_count(), i);
  }
  s_log[0] = 0;
  w = sf_where_are_the_bytes(P, s_b, N);            /* the 4th: refused, no second pass at all */
  CHECK(w == SF_WHERE_UNKNOWN, "%s call 4: UNKNOWN expected", fx_name[fi]);
  CHECK(sf_remount_count() == 3, "%s call 4: cap exceeded (%u re-mounts)", fx_name[fi], sf_remount_count());
  CHECK(strstr(s_log, "cap reached") != NULL, "%s: the cap is logged once", fx_name[fi]);
  s_log[0] = 0;
  (void)sf_where_are_the_bytes(P, s_b, N);
  CHECK(strstr(s_log, "cap reached") == NULL, "%s: the cap is logged ONCE, not on every call", fx_name[fi]);
  /* no volume registered: no re-mount, same UNKNOWN */
  sf_remount_session_reset(); sf_set_volume(NULL);
  w = sf_where_are_the_bytes(P, s_b, N);
  CHECK(w == SF_WHERE_UNKNOWN && sf_remount_count() == 0, "%s: no volume registered must never re-mount (%s, %u)", fx_name[fi], WN[w], sf_remount_count());
  sf_set_volume(&fx_fs); sf_remount_session_reset();
  /* the re-mount's own log line */
  s_log[0] = 0; rd_fail_reads_after = 0;
  (void)sf_where_are_the_bytes(P, s_b, N);
  CHECK(strstr(s_log, "re-mount for the post-save check") != NULL, "%s: the re-mount must be logged", fx_name[fi]);
  fx_knobs_off();
  printf("  %s remount_cap: 3 allowed, 4th refused, logged once\n", fx_name[fi]);
}

/* D2: find a one-shot refusal that leaves a second name on the chain, then retry the write and read the log. */
static void t_d2_log(int fi) {
  unsigned long w0, span, k; int found = 0;
  setup(fi);
  rd_snapshot();
  w0 = rd_writes; (void)sf_write_verified(P, s_b, N); span = rd_writes - w0;
  for (k = 0; k <= span + 1 && !found; k++) {
    XcheckReport r;
    rd_restore(); fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    rd_fail_at = (long)k;
    (void)sf_write_verified(P, s_b, N);
    fx_knobs_off(); fx_remount();
    xcheck_fs(&fx_fs, &r, NULL);
    if (!r.crosslinks) continue;
    found = 1;
    s_log[0] = 0;
    CHECK(sf_write_verified(P, s_b, N) == SF_OK, "%s k=%lu: the retry must succeed", fx_name[fi], k);
    CHECK(strstr(s_log, "was a second name for") && strstr(s_log, "name removed, data kept"),
          "%s k=%lu: D2 log line missing: [%s]", fx_name[fi], k, s_log);
  }
  CHECK(found, "%s: no aliasing refusal point found (test cannot go RED)", fx_name[fi]);
  printf("  %s d2_log: found at k=%lu\n", fx_name[fi], k - 1);
}

/* F5 box-save sweep: sf_save_rolling_ok (box_save's call) with the cut at every sector of the backup + write. Whenever the
 * write ends in SF_ERR_RENAME the where-result must be the truth a fresh mount sees (never UNKNOWN: reads work, never a
 * false NEITHER = "BOX LOST"); then a reboot, the user's retry must succeed and xcheck must be clean. */
static void t_f5_box_sweep(int fi) {
  unsigned long w0, span, k;
  int renames = 0, bad = 0, lost = 0;
  setup(fi);
  rd_snapshot();
  w0 = rd_writes; { SfWhere w = (SfWhere)-1; (void)sf_save_rolling_ok(P, s_b, N, &w); } span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    SfWhere w = (SfWhere)-1, t;
    bool ok;
    XcheckReport r;
    rd_restore(); fx_knobs_off(); fx_remount(); sf_remount_session_reset(); sf_alias_heal_session_reset();
    rd_cut_sectors = (long)k; rd_cut_torn = 0;
    ok = sf_save_rolling_ok(P, s_b, N, &w);
    if (w != (SfWhere)-1) {
      renames++;
      t = truth_now();                              /* quiet card, fresh mount (this clears the cut) */
      if (w != t || (!ok && w == SF_WHERE_NEITHER && t != SF_WHERE_NEITHER)) { bad++; printf("    %s k=%lu: where=%s truth=%s\n", fx_name[fi], k, WN[w], WN[t]); }
      if (w == SF_WHERE_NEITHER) lost++;
    }
    fx_knobs_off(); fx_remount(); sf_alias_heal_session_reset();
    if (!sf_save_rolling_ok(P, s_b, N, &w) || !fx_holds(P, s_b, N, s_t)) { bad++; printf("    %s k=%lu: retry after the reboot failed\n", fx_name[fi], k); }
    r = fx_xcheck("F5 box sweep");
    if (r.errors) { bad++; printf("    %s k=%lu: volume bad after the retry\n", fx_name[fi], k); }
    (void)ok;
  }
  CHECK(renames >= 1, "%s: no refused-rename point (F5 sweep cannot go RED)", fx_name[fi]);
  CHECK(bad == 0, "%s F5: %d sweep points gave a wrong answer or a bad volume", fx_name[fi], bad);
  printf("  %s F5 box sweep: span=%lu, rename-unconfirmed points=%d, LOST answers=%d (true neither), bad=%d\n", fx_name[fi], span, renames, lost, bad);
}

/* P8 A3 F3: a FIL opened before a re-mount is dead after it (FR_INVALID_OBJECT); sf_fil_revive re-opens it once and
 * leaves a healthy FIL (and its position) alone. This is the read-only GB session's arena FIL across a Bank visit. */
static void t_fil_revive(int fi) {
  FIL f; UINT br = 0; static unsigned char rb[N + 8];
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  fx_wr(P, s_a, N); fx_remount();
  CHECK(f_open(&f, P, FA_READ) == FR_OK, "%s revive: open", fx_name[fi]);
  CHECK(f_lseek(&f, 10) == FR_OK && f.fptr == 10, "%s revive: seek before the call", fx_name[fi]);   /* P8-AN N2: seek BEFORE, so a re-open (position 0) is visible */
  { unsigned id0 = (unsigned)f.obj.id;
    CHECK(sf_fil_revive(&f, P) && f.fptr == 10 && (unsigned)f.obj.id == id0, "%s revive: a healthy FIL is left alone (position 10 and id survive the call)", fx_name[fi]); }
  fx_remount();                                              /* the re-mount that sf_where's second pass does */
  CHECK(f_lseek(&f, 0) == FR_INVALID_OBJECT, "%s revive: the held FIL must be dead after a re-mount (the defect)", fx_name[fi]);
  CHECK(sf_fil_revive(&f, P), "%s revive: a stale FIL re-opens", fx_name[fi]);
  CHECK(f_lseek(&f, 0) == FR_OK && f_read(&f, rb, N, &br) == FR_OK && br == N && memcmp(rb, s_a, N) == 0, "%s revive: the re-opened FIL reads the file", fx_name[fi]);
  (void)f_close(&f);
  CHECK(!sf_fil_revive(&f, "/d/nope.bin"), "%s revive: a missing file reports false", fx_name[fi]);
}

int main(void) {
  int fi;
  fill(s_a, N, 1); fill(s_b, N, 2);
  for (fi = 0; fi < FX_NFMT; fi++) {
    t_where_unknown(fi);
    t_where_stat(fi);
    t_where_remount(fi);
    t_remount_cap(fi);
    t_d2_log(fi);
    t_f5_box_sweep(fi);
    t_fil_revive(fi);
  }
  printf("host_where_test: %s (%d failed)\n", fails ? "FAIL" : "ok", fails);
  return fails ? 1 : 0;
}

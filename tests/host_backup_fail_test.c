/* P8 lane A, 4430: a failed backup must never truncate or wipe a good .bakN, a read glitch must not look like a
 * free slot, and a 0-byte backup is a free slot (D5). Real lib/fatfs on the RAM disk: FAT16, FAT32 (163,840 sectors),
 * exFAT; every one-shot end state passes xcheck.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_backup_fail_test.c tests/hostfat/xcheck.c source/savefile.c source/log.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hbf && /tmp/hbf
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "log.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

#define N 4096u
#define SAV "/d/s.sav"
static unsigned char s_old[N], s_new[N], s_t[N + 8];
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 9)); }
static void slot_name(char* out, int n) { if (n == 0) strcpy(out, SAV ".bak"); else sprintf(out, SAV ".bak%d", n); }

/* nslots backups s_old (0..nslots-1), plus the save (s_new) and some bystanders */
static void setup(int fi, int nslots) {
  int i; char p[64];
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d");
  for (i = 0; i < 8; i++) { snprintf(p, sizeof p, "/d/box%02d.box.dat", i); fx_wr(p, s_old, N); }
  fx_wr(SAV, s_new, N);
  for (i = 0; i < nslots; i++) { slot_name(p, i); fx_wr(p, s_old, N); }
  fx_remount();
}
static int old_slots_intact(int nslots) {
  int i, ok = 1; char p[64];
  for (i = 0; i < nslots; i++) { slot_name(p, i); if (!fx_holds(p, s_old, N, s_t)) { ok = 0; printf("    slot %s damaged\n", p); } }
  return ok;
}
/* a slot is either absent or an exact copy of the save: never a truncated or partial file */
static int slot_absent_or_exact(const char* p) {
  FILINFO fno;
  if (!fx_exists(p)) return 1;
  if (f_stat(p, &fno) == FR_OK && fno.fsize == 0) return 1;   /* an empty slot is free (D5): the next backup reuses it */
  return fx_holds(p, s_new, N, s_t);
}

static void t_normal_sweep(int fi) {
  unsigned long w0, span, k;
  int bad = 0, vol = 0;
  char out[SF_PATH_MAX];
  setup(fi, 3);
  rd_snapshot(); w0 = rd_writes;
  CHECK(sf_backup(SAV, out, sizeof out) == SF_OK, "%s: baseline backup", fx_name[fi]);
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    rd_restore(); fx_knobs_off(); fx_remount();
    rd_fail_at = (long)k;
    (void)sf_backup(SAV, out, sizeof out);
    fx_knobs_off(); fx_remount();
    if (!old_slots_intact(3) || !slot_absent_or_exact(SAV ".bak3") || !fx_holds(SAV, s_new, N, s_t)) { bad++; printf("    %s k=%lu: a backup slot was truncated or the save changed\n", fx_name[fi], k); }
    sf_alias_heal_session_reset();
    if (sf_backup(SAV, out, sizeof out) != SF_OK && !(fx_fmt[fi] == FM_EXFAT)) vol++;   /* the user's retry (exFAT: pre-existing stuck scratch, see host_alias_heal_test) */
    r = fx_xcheck("normal"); if (r.errors) vol++;
  }
  printf("  %s normal slot: span=%lu, damaged=%d, bad volumes=%d\n", fx_name[fi], span, bad, vol);
  CHECK(bad == 0, "%s: %d one-shot points left a truncated/damaged backup", fx_name[fi], bad);
  CHECK(vol == 0, "%s: %d bad volumes", fx_name[fi], vol);
}

/* all 21 slots taken: .bak20 keeps its exact bytes unless a verified copy replaced it */
static void t_shelf_sweep(int fi, int cut) {
  unsigned long w0, span, k;
  int bad = 0, vol = 0;
  char out[SF_PATH_MAX];
  setup(fi, 21);
  { char p[64]; slot_name(p, 20); fx_wr(p, s_old, N - 100); fx_remount(); }   /* .bak20 distinct: shorter than the save */
  rd_snapshot(); w0 = rd_writes;
  CHECK(sf_backup(SAV, out, sizeof out) == SF_OK, "%s: baseline shelf backup", fx_name[fi]);
  span = rd_writes - w0;
  for (k = 0; k <= span + 1; k++) {
    XcheckReport r;
    int ok20, ok;
    rd_restore(); fx_knobs_off(); fx_remount();
    if (cut) rd_cut_sectors = (long)k; else rd_fail_at = (long)k;
    (void)sf_backup(SAV, out, sizeof out);
    fx_knobs_off(); fx_remount();
    ok20 = fx_holds(SAV ".bak20", s_old, N - 100, s_t) || fx_holds(SAV ".bak20", s_new, N, s_t)
        || (!fx_exists(SAV ".bak20") && fx_holds(SAV ".bakftmp", s_new, N, s_t));   /* old, new, or swap in flight with the verified copy kept */
    ok = old_slots_intact(20) && ok20 && fx_holds(SAV, s_new, N, s_t);
    if (!ok) { bad++; printf("    %s %s k=%lu: .bak20 lost or damaged (bak20 old=%d new=%d tmp=%d)\n", fx_name[fi], cut ? "cut" : "fail", k,
                             fx_holds(SAV ".bak20", s_old, N - 100, s_t), fx_holds(SAV ".bak20", s_new, N, s_t), fx_exists(SAV ".bakftmp")); }
    sf_alias_heal_session_reset();
    { SfStatus rs = sf_backup(SAV, out, sizeof out);            /* the user's retry: it must heal whatever the refusal left */
      if (rs != SF_OK && fx_fmt[fi] != FM_EXFAT) { vol++; printf("    %s k=%lu: retry %s\n", fx_name[fi], k, sf_status_str(rs)); } }
    r = fx_xcheck("shelf"); if (r.errors && !(cut && r.lost && !r.crosslinks)) vol++;   /* a cut may orphan clusters (lost), never cross-link */
  }
  printf("  %s full shelf (%s): span=%lu, damaged=%d, bad volumes=%d\n", fx_name[fi], cut ? "power cut" : "one-shot", span, bad, vol);
  CHECK(bad == 0, "%s %s: %d points lost or damaged the good .bak20", fx_name[fi], cut ? "cut" : "fail", bad);
  CHECK(vol == 0, "%s %s: %d bad volumes", fx_name[fi], cut ? "cut" : "fail", vol);
}

/* one read of the slot's directory sector fails: the occupied .bak must not be taken for free and truncated */
static void t_stat_glitch(int fi) {
  unsigned long k;
  int fired = 0, refused = 0, bad = 0;
  char out[SF_PATH_MAX];
  setup(fi, 1);
  rd_snapshot();
  for (k = 0; k < 400; k++) {
    unsigned long c0;
    SfStatus st;
    rd_restore(); fx_knobs_off(); fx_remount();          /* remount: the slot's directory sector is not in fs->win */
    c0 = rd_read_fails;
    rd_fail_read_at = (long)k;
    st = sf_backup(SAV, out, sizeof out);
    if (rd_read_fails == c0) break;                      /* the glitch never fired: past the end of the call */
    fired++;
    fx_knobs_off();
    if (st == SF_ERR_BACKUP) refused++;
    fx_remount();
    if (!fx_holds(SAV ".bak", s_old, N, s_t)) { bad++; printf("    %s k=%lu: .bak was truncated by a read glitch\n", fx_name[fi], k); }
    if (!fx_holds(SAV, s_new, N, s_t)) bad++;
  }
  printf("  %s stat glitch: %d glitch points fired, %d refused the backup, %d damaged\n", fx_name[fi], fired, refused, bad);
  CHECK(fired >= 3, "%s: the glitch sweep barely fired (%d)", fx_name[fi], fired);
  CHECK(refused >= 1, "%s: no glitch point reached slot_state (nothing refused)", fx_name[fi]);
  CHECK(bad == 0, "%s: %d glitch points damaged the good .bak", fx_name[fi], bad);
}

/* D5: a 0-byte backup is a free slot (the batch-41 write-protected leftover) */
static void t_empty_slot(int fi) {
  char out[SF_PATH_MAX] = "";
  SfStatus st;
  setup(fi, 0);
  fx_wr(SAV ".bak", s_old, 0); fx_wr(SAV ".bak1", s_old, N); fx_remount();
  st = sf_backup(SAV, out, sizeof out);
  CHECK(st == SF_OK, "%s: backup with a 0-byte .bak -> %s", fx_name[fi], sf_status_str(st));
  CHECK(strcmp(out, SAV ".bak") == 0, "%s: D5: the 0-byte .bak is reused (got '%s')", fx_name[fi], out);
  CHECK(fx_holds(SAV ".bak", s_new, N, s_t) && fx_holds(SAV ".bak1", s_old, N, s_t), "%s: D5: .bak holds the save, .bak1 untouched", fx_name[fi]);
}

int main(void) {
  int fi;
  fill(s_old, N, 1); fill(s_new, N, 2);
  for (fi = 0; fi < FX_NFMT; fi++) {
    t_normal_sweep(fi);
    t_shelf_sweep(fi, 0);
    t_shelf_sweep(fi, 1);
    t_stat_glitch(fi);
    t_empty_slot(fi);
  }
  printf(fails ? "host_backup_fail_test: %d FAILED\n" : "host_backup_fail_test: all passed\n", fails);
  return fails ? 1 : 0;
}

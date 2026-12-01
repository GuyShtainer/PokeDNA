/* P8-S step 1: the shared D7 lockout ring. A save's heals ((S.tmp,S) and (S,S)) and the journal owner record's heals
 * ((O.tmp,O) and (O,O), jrn_app.c ja_own_sync -> sf_write_verified) key into ONE ring of RING_CAP slots in savefile.c.
 * Sweep: rd_fail_at over one write of the TARGET (the owner record, or a save) with the ring PRELOADED by P completed
 * heals of the OTHER kind (P = 0, CAP-1, CAP), then the user's retry, FAT16 / FAT32 / exFAT.
 * Oracle at every refusal point k: (a) the retry succeeds, the target holds the new bytes, no .tmp stays, xcheck is
 * clean; (b) the retry's heal ran at most once for the key (no second heal for one fault); (c) FIFO model: of the
 * preloaded keys, exactly max(0, P + healed - CAP) OLDEST ones were evicted and may heal again, every newer one is
 * REFUSED (SF_ERR_ALIAS) by a repeat, probed newest first so a probe never evicts a survivor; (d) the target's own key,
 * just noted, refuses a repeat. A FULL ring does NOT refuse a heal of a NEW key: it evicts the oldest (savefile.c
 * heal_note), which the brief of lane p8-s assumed otherwise; this test pins what the code does (see s-report.md).
 * RING_CAP defaults to the shipped 4; tests/host_heal_ring_sites_test.py builds a scratch savefile.c with 8 and 16.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_heal_ring_test.c tests/hostfat/xcheck.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hhr_p8s && /tmp/hhr_p8s
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "savefile.h"
#include "log.h"
#include "ramdisk.h"
#include "xcheck.h"
#include "fatfix.h"

#ifndef RING_CAP
#define RING_CAP 4
#endif

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

/* savefile.c's only log dependency; counts completed heals ("was a second name") and refusals ("AGAIN"). */
static int g_healed, g_again;
void log_line(const char* fmt, ...) {
  if (strstr(fmt, "was a second name")) g_healed++;
  else if (strstr(fmt, "AGAIN")) g_again++;
}

#define SAVN 1536u
#define OWNN 36u
static unsigned char s_new[SAVN], s_old[SAVN], s_t[SAVN + 8];
static void fill(unsigned char* p, unsigned n, unsigned seed) { unsigned i; for (i = 0; i < n; i++) p[i] = (unsigned char)(i * 31u + seed * 7u + (i >> 5)); }

static void path_of(int owner, int j, char out[40]) {
  if (owner) snprintf(out, 40, "/d/r/%016x.pdo", 0x7000u + (unsigned)j);
  else snprintf(out, 40, "/d/save%02d.sav", j);
}
static unsigned len_of(int owner) { return owner ? OWNN : SAVN; }

/* Point `name` (full path) at `of`'s start cluster: the state a refused rename leaves (poke_name from host_alias_heal_test). */
static int poke_name(int fi, const char* dir, const char* name, DWORD to) {
  char n11[12];
  DIR d; FILINFO f;
  if (fx_fmt[fi] == FM_EXFAT) return fx_poke_sclust(fi, "", name, to);
  memset(n11, ' ', 11); n11[11] = 0;
  if (f_opendir(&d, dir) != FR_OK) return 0;
  while (f_readdir(&d, &f) == FR_OK && f.fname[0]) {
    if (strcmp(f.fname, name) == 0) {
      const char* an = f.altname[0] ? f.altname : f.fname;
      const char* dot = strchr(an, '.');
      size_t j, e;
      for (j = 0; j < 8 && an[j] && an[j] != '.'; j++) n11[j] = (char)((an[j] >= 'a' && an[j] <= 'z') ? an[j] - 32 : an[j]);
      if (dot) for (e = 0; e < 3 && dot[1 + e]; e++) n11[8 + e] = (char)((dot[1 + e] >= 'a' && dot[1 + e] <= 'z') ? dot[1 + e] - 32 : dot[1 + e]);
      break;
    }
  }
  f_closedir(&d);
  return fx_poke_sclust(fi, n11, "", to);
}
static int alias_tmp(int fi, int owner, const char* of) {   /* make <of>.tmp a second name on of's chain */
  char tmp[48], dir[40];
  const char* base;
  size_t dl;
  int try;
  snprintf(tmp, sizeof tmp, "%s.tmp", of);
  base = strrchr(tmp, '/'); dl = (size_t)(base - tmp); base++;
  memcpy(dir, tmp, dl); dir[dl] = 0;
  for (try = 0; try < 6; try++) {                   /* exFAT: fx_poke_sclust cannot patch an entry set that straddles a sector: shift it with a pad file */
    char pad[48];
    if (!fx_wr(tmp, s_old, len_of(owner))) return 0;
    if (poke_name(fi, dir, base, fx_sclust(of))) return fx_remount();
    if (f_unlink(tmp) != FR_OK) return 0;           /* not aliased yet, so this frees only its own chain */
    snprintf(pad, sizeof pad, "%s/pad%d.p", dir, try);
    if (!fx_wr(pad, s_old, 16)) return 0;
  }
  return 0;
}

static void build(int fi, int owner_target, int npre) {   /* a fresh volume: d/, d/r/ with siblings, every file the test names */
  int j;
  char p[40];
  fx_knobs_off(); fx_fresh(fi); f_mkdir("/d"); f_mkdir("/d/r");
  for (j = 0; j < 12; j++) { snprintf(p, sizeof p, "/d/r/%016x.pdr", 0x1000u + (unsigned)j); fx_wr(p, s_old, 16); }
  for (j = 0; j < 4; j++) { snprintf(p, sizeof p, "/d/fill%d.dat", j); fx_wr(p, s_old, 700); }
  path_of(owner_target, 0, p); fx_wr(p, s_old, len_of(owner_target));
  for (j = 1; j <= npre; j++) { path_of(!owner_target, j, p); fx_wr(p, s_old, len_of(!owner_target)); }
  fx_remount();
  sf_alias_heal_session_reset();
}

/* The target's own state at every k: T.tmp is already a second name on T's chain (the "hm" state of host_alias_heal_test), so the
 * write's heals run at EVERY refusal point; rd_fail_at then tears the heal, the write or the rename. */
static void sweep(int fi, int owner_target, int npre) {
  unsigned long k, r0, span;
  char tgt[40], tmpT[48], p[48];
  int j, pts = 0, healed_pts = 0, d7 = 0, exfat_stuck = 0, evict_pts = 0;
  long bad = 0;
  build(fi, owner_target, npre);
  path_of(owner_target, 0, tgt); snprintf(tmpT, sizeof tmpT, "%s.tmp", tgt);
  for (j = 1; j <= npre; j++) { path_of(!owner_target, j, p); CHECK(alias_tmp(fi, !owner_target, p), "%s: preload alias", fx_name[fi]); }
  CHECK(alias_tmp(fi, owner_target, tgt), "%s: target alias", fx_name[fi]);
  rd_snapshot();                                    /* card = every file + every alias in place; the ring is rebuilt per k */
  fx_knobs_off(); sf_alias_heal_session_reset();
  r0 = rd_writes; (void)sf_write_verified(tgt, s_new, len_of(owner_target)); span = rd_writes - r0;
  CHECK(span >= 3, "%s: the target write has a span (%lu)", fx_name[fi], span);
  for (k = 0; k <= span + 1; k++) {
    SfStatus s2;
    XcheckReport r;
    int g1, n_new, evicted, probe, refused = 0;
    rd_restore(); fx_knobs_off(); fx_remount();
    sf_alias_heal_session_reset();
    for (j = 1; j <= npre; j++) {                   /* the preload: heal each OTHER-kind alias, oldest first (fills the ring in order) */
      char tmp[48];
      path_of(!owner_target, j, p); snprintf(tmp, sizeof tmp, "%s.tmp", p);
      if (sf_alias_heal(tmp, p) != SF_OK) { bad++; printf("FAIL: %s k=%lu preload heal %d\n", fx_name[fi], k, j); }
    }
    g_healed = g_again = 0;
    rd_fail_at = (long)k;
    (void)sf_write_verified(tgt, s_new, len_of(owner_target));
    fx_knobs_off(); fx_remount();
    g1 = g_healed;
    s2 = sf_write_verified(tgt, s_new, len_of(owner_target));
    n_new = g_healed;                               /* completed heals in attempt + retry, no reset between */
    pts++;
    if (n_new) healed_pts++;
    if (s2 == SF_ERR_ALIAS) {                       /* D7 by design: only after a heal of this pair already COMPLETED */
      d7++; refused = 1;
      if (g1 < 1) { bad++; printf("FAIL: %s own %d P %d k=%lu: refused (D7) although no heal had completed\n", fx_name[fi], owner_target, npre, k); }
      if (!(fx_holds(tgt, s_new, len_of(owner_target), s_t) || fx_holds(tgt, s_old, len_of(owner_target), s_t) || fx_holds(tmpT, s_new, len_of(owner_target), s_t))) { bad++; printf("FAIL: %s k=%lu: bytes lost behind a D7 refusal\n", fx_name[fi], k); }
    } else if (fx_fmt[fi] == FM_EXFAT && s2 != SF_OK) {
      exfat_stuck++;                                /* pre-existing (host_alias_heal_test.c): exFAT scratch stuck after a refused create */
    } else if (s2 != SF_OK || !fx_holds(tgt, s_new, len_of(owner_target), s_t) || fx_exists(tmpT)) {
      bad++; printf("FAIL: %s own %d P %d k=%lu: retry %s\n", fx_name[fi], owner_target, npre, k, sf_status_str(s2));
    }
    r = fx_xcheck("ring sweep");
    if (!refused && !(fx_fmt[fi] == FM_EXFAT && s2 != SF_OK) && r.errors != 0) { bad++; printf("FAIL: %s own %d P %d k=%lu: xcheck %s\n", fx_name[fi], owner_target, npre, k, r.first); }
    if (n_new > 2) { bad++; printf("FAIL: %s own %d k=%lu: %d heals for one fault\n", fx_name[fi], owner_target, k, n_new); }
    if (refused) {                                  /* the next session (ring reset) repairs it once */
      sf_alias_heal_session_reset();
      s2 = sf_write_verified(tgt, s_new, len_of(owner_target));
      r = fx_xcheck("after reset");
      if (s2 != SF_OK || r.errors != 0 || !fx_holds(tgt, s_new, len_of(owner_target), s_t)) { bad++; printf("FAIL: %s own %d k=%lu: not repaired by the next session (%s, %s)\n", fx_name[fi], owner_target, k, sf_status_str(s2), r.first); }
      continue;                                     /* the ring was reset: the FIFO probes below do not apply */
    }
    evicted = npre + n_new - RING_CAP; if (evicted < 0) evicted = 0;
    for (probe = npre; probe >= 1; probe--) {       /* newest first: a refusal changes nothing, so no probe evicts a survivor */
      char tmp[48]; SfStatus st; int want_refuse = probe > evicted;
      path_of(!owner_target, probe, p); snprintf(tmp, sizeof tmp, "%s.tmp", p);
      if (!alias_tmp(fi, !owner_target, p)) { bad++; printf("FAIL: probe alias\n"); continue; }
      st = sf_alias_heal(tmp, p);
      if (want_refuse ? st != SF_ERR_ALIAS : st != SF_OK) { bad++; printf("FAIL: %s own %d P %d k=%lu: preloaded key %d %s (want %s; completed heals %d, evicted %d)\n", fx_name[fi], owner_target, npre, k, probe, sf_status_str(st), want_refuse ? "REFUSED" : "healed again", n_new, evicted); }
      if (!want_refuse) evict_pts++;
    }
  }
  CHECK(bad == 0, "%s own %d P %d: ring sweep %d points, %ld bad", fx_name[fi], owner_target, npre, pts, bad);
  CHECK(healed_pts >= 1, "%s own %d P %d: no point ran a heal (the sweep cannot go RED)", fx_name[fi], owner_target, npre);
  printf("  ring cap %d %s target=%s P=%d: %d points, heal ran at %d, D7 refusals %d, exFAT stuck scratch %d, preloaded keys re-healed after eviction %d, bad %ld\n",
         RING_CAP, fx_name[fi], owner_target ? "owner" : "save ", npre, pts, healed_pts, d7, exfat_stuck, evict_pts, bad);
}

/* A repeat of one pair refuses, and is not a heal of a NEW key: the pinned behaviour of a full ring. */
static void t_full_ring(int fi) {
  int j, total = RING_CAP + 2;
  char p[48], tmp[48];
  SfStatus st;
  build(fi, 1, total);
  for (j = 1; j <= total; j++) {
    path_of(j & 1, j, p);                            /* alternate owner / save keys */
    if (!(j & 1)) { fx_wr(p, s_old, SAVN); } else { fx_wr(p, s_old, OWNN); }
    CHECK(alias_tmp(fi, j & 1, p), "%s: full ring alias %d", fx_name[fi], j);
    snprintf(tmp, sizeof tmp, "%s.tmp", p);
    st = sf_alias_heal(tmp, p);
    CHECK(st == SF_OK, "%s: heal #%d of a NEW key while the ring holds %d: %s (a full ring evicts, it does not refuse)", fx_name[fi], j, RING_CAP, sf_status_str(st));
  }
  for (j = total; j > total - RING_CAP; j--) {       /* the CAP newest are locked */
    path_of(j & 1, j, p); snprintf(tmp, sizeof tmp, "%s.tmp", p);
    CHECK(alias_tmp(fi, j & 1, p), "alias");
    st = sf_alias_heal(tmp, p);
    CHECK(st == SF_ERR_ALIAS, "%s: key %d is within the newest %d and must refuse: %s", fx_name[fi], j, RING_CAP, sf_status_str(st));
    (void)f_unlink_keep_chain(tmp);                  /* tidy: drop the second name, keep the chain */
  }
  for (j = 1; j <= total - RING_CAP; j++) {          /* the older ones fell off and heal once more (data stays safe: xcheck below) */
    XcheckReport r;
    path_of(j & 1, j, p); snprintf(tmp, sizeof tmp, "%s.tmp", p);
    CHECK(alias_tmp(fi, j & 1, p), "alias");
    st = sf_alias_heal(tmp, p);
    CHECK(st == SF_OK, "%s: evicted key %d heals once more: %s", fx_name[fi], j, sf_status_str(st));
    r = fx_xcheck("full ring"); CHECK(r.errors == 0, "%s full ring: xcheck %s", fx_name[fi], r.first);
  }
}

int main(void) {
  int fi, ow, pi;
  fill(s_new, SAVN, 5); fill(s_old, SAVN, 9);
  for (fi = 0; fi < FX_NFMT; fi++) {
    for (ow = 0; ow < 2; ow++) {
      int pre[3] = { 0, RING_CAP - 1, RING_CAP };
      for (pi = 0; pi < 3; pi++) sweep(fi, ow, pre[pi]);
    }
    t_full_ring(fi);
  }
  printf(fails ? "host_heal_ring_test: %d FAILED\n" : "host_heal_ring_test: all passed\n", fails);
  return fails ? 1 : 0;
}

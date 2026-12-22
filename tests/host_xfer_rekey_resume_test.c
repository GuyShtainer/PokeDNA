/* Host test for the RE-KEY resume (B555): xr_chain_rekey picks up its own half-done move and refuses every other target.
 * The REAL code over the REAL lib/fatfs on a RAM disk; the fixtures and helpers are host_xfer_chain_test.c's (included).
 *   R1  power cut at every sector of a re-key (4 directory alignments, clean + torn sector): the retry finishes, 17 of 17
 *   R2  a second cut at every sector of that retry: the third run finishes, 17 of 17
 *   R3  one read fault / write fault / lying card at every index of a retry, from each half-done state
 *   R4  every target that is not our own half-done move is refused, all six files unchanged
 *   R5  a rename cut between its two names (main + .tmp): ours resumes, another record under main refuses
 *   R7  one fault at every point of a fresh move: never false when the move is complete (B558-F1)
 *   R8  a retried first migration keeps an xfer twin that holds newer records (B558-F3)
 *   R9  no marker + xfer/OLD and its frozen twin both stand: re-key refused, nothing written (B558-F5)
 *   R6  our bytes only as a .tmp, a main longer than its .tmp, a faulted lookup must not move the stale /sidecar twin
 *
 *   cc -std=c11 -Wall -Wextra -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source -I tests tests/host_xfer_rekey_resume_test.c source/xfer_chain.c source/xfer_io.c \
 *      source/xfer_reconcile.c source/gen3_clip.c source/gen12_convert.c \
 *      source/xfer_heal.c source/xfer_rec.c source/gb_sidecar.c source/bank_cell.c source/gb_edit.c source/gen1_save.c \
 *      source/gen1_write.c source/gen2_save.c source/gen2_write.c source/gen3_edit.c source/gen3_mon.c \
 *      source/gen3_box.c source/gen3_save.c source/gen3_daycare.c source/data_tables.c source/item_map_g2g3.c \
 *      source/savefile.c source/log.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c \
 *      -o /tmp/hxrr && /tmp/hxrr */
#define main chain_test_main
#include "host_xfer_chain_test.c"
#undef main
#define K2P0 XD "/" K2HEX ".pds"
#define K2P1 MD "/" K2HEX ".01.pds"
#define K2P2 MD "/" K2HEX ".02.pds"
static const char* const A6[6] = { P0, P1, P2, K2P0, K2P1, K2P2 };

static bool rk(void) { return xr_chain_rekey(KEY, KEY2, g_buf, GBSC_FILE_MAX); }
static bool moved(void) { return chain_is_17(KEY2, NULL) && !exists(P0) && !exists(P1) && !exists(P2); }
static int lost17(void) { int l = 0; for (uint32_t s = 1; s <= 17; s++) l += !prod_reach(KEY, s) && !prod_reach(KEY2, s); return l; }
/* power on again: every knob off, remount, the boot heal and the boot scratch sweep of the app */
static void recover(void) {
  static const char* const d[] = { XD, MD, SD };
  rd_cut_sectors = -1; rd_cut_fired = 0; rd_cut_torn = 0; rd_fail_read_at = -1; disarm();
  sf_alias_heal_session_reset();                       /* the repair limits are per power-on */
  cold_boot(); boot_heal(); (void)sf_scratch_sweep(d, 3); cold_boot();
}
/* whole-disk images, so one seed serves every cut point */
static unsigned char* s_img[2];
static void img_take(int i) { size_t n = (size_t)rd_sector_count() * FF_MAX_SS; free(s_img[i]); s_img[i] = malloc(n); memcpy(s_img[i], rd_sector(0), n); }
static void img_put(int i) { memcpy(rd_sector(0), s_img[i], (size_t)rd_sector_count() * FF_MAX_SS); cold_boot(); }
/* 17 entries in 3 files; `pad` extra files per folder move the new names across a directory sector boundary */
static void seed_pad(int pad) {
  char p[GBSC_PATH_MAX];
  fresh_card(); mk_sidecar(); mark_migrated(); CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  for (int i = 0; i < pad; i++) { snprintf(p, sizeof p, XD "/P%d", i); put(p, "x", 1); snprintf(p, sizeof p, MD "/P%d", i); put(p, "x", 1); }
  write_file(P0, 1, 8, false); write_file(P1, 9, 8, false); write_file(P2, 17, 1, false);
}

static void test_r1(void) {
  int pts = 0, part = 0, twin = 0;
  for (int pad = 0; pad < 4; pad++) {
    seed_pad(pad); img_take(0);
    for (int torn = 0; torn <= 448; torn += 448)
      for (long k = 0; k < 400; k++) {
        img_put(0); rd_cut_sectors = k; rd_cut_torn = torn;
        (void)rk();
        bool fired = rd_cut_fired; recover();
        if (!fired) break;
        pts++;
        CHECK(lost17() == 0, "R1 pad=%d torn=%d k=%ld: %d entries lost by the cut", pad, torn, k, lost17());
        if (exists(P0)) {
          part += exists(K2P0); twin += exists(K2P0 ".tmp") || exists(K2P1 ".tmp") || exists(K2P2 ".tmp");
          CHECK(rk(), "R1 pad=%d torn=%d k=%ld: the retry was refused", pad, torn, k);
        }
        CHECK(moved(), "R1 pad=%d torn=%d k=%ld: not whole under the new key", pad, torn, k);
        GbscEntry e; uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; mk_entry(&e, 500);
        CHECK(xr_chain_append(KEY2, &e, g_buf, sizeof g_buf, &len, path, &n) >= 0 && prod_reach(KEY2, 500) && lost17() == 0,
              "R1 pad=%d torn=%d k=%ld: the moved chain does not take a new entry", pad, torn, k);
      }
  }
  printf("  R1: %d cut points, %d retries met a half-done move, %d of them a main + .tmp pair\n", pts, part, twin);
  CHECK(part > 0 && twin > 0, "R1: the sweep must meet both a half-done move and a main + .tmp pair");
  verdict("R1");
}

static void test_r2(void) {
  int pts = 0;
  seed_pad(2); img_take(0);
  for (long j = 0; j < 400; j++) {
    img_put(0); rd_cut_sectors = j; (void)rk();
    bool f1 = rd_cut_fired; recover();
    if (!f1) break;
    if (!exists(P0)) continue;
    img_take(1);
    for (long k = 0; k < 400; k++) {
      img_put(1); rd_cut_sectors = k; (void)rk();
      bool f2 = rd_cut_fired; recover();
      if (!f2) break;
      pts++;
      CHECK(lost17() == 0, "R2 j=%ld k=%ld: %d entries lost", j, k, lost17());
      if (exists(P0)) CHECK(rk(), "R2 j=%ld k=%ld: the third run was refused", j, k);
      CHECK(moved(), "R2 j=%ld k=%ld: not whole under the new key", j, k);
    }
  }
  printf("  R2: %d double-cut points\n", pts);
  CHECK(pts > 500, "R2: only %d points", pts);
  verdict("R2");
}

/* seed19 cut short: new files 0..copied-1 as the re-key writes them, old files left..2 already unlinked */
static void half_done(int copied, int left) {
  seed19();
  for (int i = 0; i < copied; i++) {
    uint32_t l = 0;
    CHECK(sf_read_full(A6[i], g_buf, sizeof g_buf, &l) == SF_OK && gbsc_set_file_key(g_buf, l, KEY2) == 0 &&
          sf_write_verified(A6[3 + i], g_buf, l) == SF_OK, "half_done copy %d", i);
  }
  for (int i = left; i < 3; i++) CHECK(f_unlink(A6[i]) == FR_OK, "half_done unlink %d", i);
  cold_boot();
}
static void test_r3(void) {
  static const int st[5][2] = { {1, 3}, {2, 3}, {3, 3}, {3, 2}, {3, 1} };
  int pts = 0, fin = 0;
  for (int s = 0; s < 5; s++) {
    half_done(st[s][0], st[s][1]); img_take(0);
    for (int m = 0; m < 3; m++)
      for (long k = 0; k < 400; k++) {
        img_put(0);
        if (m == 0) rd_fail_read_at = k; else if (m == 1) rd_fail_at = k; else rd_lie_after = k;
        bool ok = rk();
        bool fired = m == 0 ? rd_fail_read_at < 0 : m == 1 ? rd_fail_at < 0 : rd_lie_writes != 0;
        recover();
        if (!fired) break;
        pts++; fin += ok;
        CHECK(lost_in(KEY, KEY2) == 0, "R3 state %d mode %d k=%ld: entries lost (ok=%d)", s, m, k, ok);
        CHECK(exists(K2P0), "R3 state %d mode %d k=%ld: a file of the earlier run was deleted", s, m, k);
        if (exists(P0)) CHECK(rk(), "R3 state %d mode %d k=%ld: the next run was refused", s, m, k);
        CHECK(lost_in(KEY2, 0) == 0 && !exists(P0), "R3 state %d mode %d k=%ld: not whole under the new key", s, m, k);
      }
  }
  /* a healthy resume writes only what is missing: the earlier run's file keeps its time stamp */
  FILINFO f0, f1;
  half_done(1, 3); CHECK(f_stat(K2P0, &f0) == FR_OK, "R3 stat");
  rd_fattime_now = ((uint32_t)(2030 - 1980) << 25) | (1u << 21) | (1u << 16);
  CHECK(rk() && f_stat(K2P0, &f1) == FR_OK && f0.fdate == f1.fdate && f0.ftime == f1.ftime, "R3: the resume rewrote a file that was already there");
  CHECK(f_stat(K2P1, &f1) == FR_OK && f0.fdate != f1.fdate, "R3: the clock knob must show on a file the resume did write");
  rd_fattime_now = 0;
  printf("  R3: %d fault points, %d finished in spite of the fault\n", pts, fin);
  CHECK(fin > 0 && fin < pts, "R3: the sweep must cover failing and finishing runs");
  verdict("R3");
}

static void refused(const char* what) {
  static uint8_t im[6][GBSC_FILE_MAX + 8]; long l[6];
  cold_boot();
  for (int i = 0; i < 6; i++) l[i] = slurp(A6[i], im[i], sizeof im[i]);
  CHECK(!xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX), "%s: xr_chain_rekey_ok said yes", what);
  CHECK(!rk(), "%s: the re-key reported success", what);
  for (int i = 0; i < 6; i++) CHECK(l[i] < 0 ? !exists(A6[i]) : same_bytes(A6[i], im[i], l[i]), "%s: file %d changed", what, i);
}
static void test_r4(void) {
  uint32_t l = 0; GbscEntry e;
  seed19(); write_file(K2P0, 201, 8, false); refused("R4a another record under the new key");
  half_done(1, 3); write_file(K2P1, 201, 8, false); refused("R4b our primary, another .01");
  half_done(1, 3); write_file(K2P2, 201, 8, false); refused("R4c our primary, no .01, another .02");
  half_done(3, 3); (void)sf_read_full(K2P2, g_buf, sizeof g_buf, &l); mk_entry(&e, 900);
  CHECK(gbsc_add(g_buf, &l, GBSC_FILE_MAX, &e) >= 0 && sf_write_verified(K2P2, g_buf, l) == SF_OK, "R4d seed"); refused("R4d the new key grew after the cut");
  fresh_card(); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 3, false); write_file(K2P0, 1, 8, false);
  CHECK(xr_chain_primary_ensure(KEY), "R4e seed"); refused("R4e older build: primary under the new key, .01 under the old one");
  half_done(1, 3); put(K2P1 ".tmp", "junk junk junk junk junk", 24); refused("R4f a junk draft where the next file goes");
  half_done(1, 3); CHECK(xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX), "R4: a half-done move must be accepted");
  verdict("R4");
}
static void test_r5(void) {
  static uint8_t ours[GBSC_FILE_MAX]; uint32_t l = 0;
  half_done(1, 3); CHECK(sf_read_full(K2P0, ours, sizeof ours, &l) == SF_OK, "R5 seed"); put(K2P0 ".tmp", ours, l);
  CHECK(xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX) && rk() && lost_in(KEY2, 0) == 0 && !exists(P0), "R5: our main + .tmp pair was not resumed");
  seed19(); write_file(K2P0, 201, 8, false); put(K2P0 ".tmp", ours, l); refused("R5 another record under main, our bytes in the .tmp");
  verdict("R5");
}

static void test_r6(void) {
  static uint8_t b[GBSC_FILE_MAX + 64]; uint32_t l = 0;
  half_done(1, 3); CHECK(f_rename(K2P0, K2P0 ".tmp") == FR_OK, "R6 seed"); refused("R6a our bytes only as a .tmp");
  half_done(1, 3); CHECK(sf_read_full(K2P0, b, sizeof b, &l) == SF_OK && l == GBSC_FILE_MAX, "R6b seed");
  put(K2P0 ".tmp", b, l); memset(b + l, 0xEE, 60); put(K2P0, b, l + 60); refused("R6b main longer than its .tmp");
  int pts = 0;
  for (long k = 0; k < 200; k++) {                    /* not migrated: xfer/K1 holds 1..8, the frozen /sidecar twin only 1..5 */
    fresh_card(); mk_sidecar(); write_file(P0, 1, 8, false); write_file(SD "/" KHEX ".pds", 1, 5, false);
    cold_boot(); rd_fail_read_at = k; (void)rk();
    bool fired = rd_fail_read_at < 0; recover();
    if (!fired) break;
    pts++; int lost = 0; for (uint32_t s = 1; s <= 8; s++) lost += !prod_reach(KEY, s) && !prod_reach(KEY2, s);
    CHECK(lost == 0, "R6c k=%ld: %d entries lost to the stale twin", k, lost);
  }
  CHECK(pts > 5, "R6c: only %d points", pts);   /* B558-F5 refuses this state at the first lookups: fewer points than before (was > 20) */
  verdict("R6");
}

/* R6d: unmigrated card, xfer/K1 = 1..8, frozen /sidecar twin = 1..5, one read fault at every point; the new key empty (seed 0) or
 * holding what a re-key of the STALE twin would write (seed 1). 1: no entry unreachable; 2: a re-key that said yes left no xfer/K1. */
static void test_r6d(void) {
  static uint8_t b[GBSC_FILE_MAX + 64]; uint32_t l = 0; FILINFO fi;
  fresh_card(); mk_sidecar(); write_file(P0, 1, 8, false); write_file(SD "/" KHEX ".pds", 1, 5, false);
  CHECK(sf_read_full(SD "/" KHEX ".pds", b, sizeof b, &l) == SF_OK && gbsc_set_file_key(b, l, KEY2) == 0 && sf_write_verified(K2P0, b, l) == SF_OK, "R6d seed");
  cold_boot(); CHECK(!xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX) && !rk() && f_stat(P0, &fi) == FR_OK, "R6d: the stale copy without a fault must be refused");
  for (int seed = 0; seed < 2; seed++) {
    int pts = 0;
    for (long k = 0; k < 300; k++) {
      fresh_card(); mk_sidecar(); write_file(P0, 1, 8, false); write_file(SD "/" KHEX ".pds", 1, 5, false);
      if (seed) {
        CHECK(sf_read_full(SD "/" KHEX ".pds", b, sizeof b, &l) == SF_OK && gbsc_set_file_key(b, l, KEY2) == 0 && sf_write_verified(K2P0, b, l) == SF_OK, "R6d seed copy");
      }
      cold_boot(); rd_fail_read_at = k; bool ok = rk();
      bool fired = rd_fail_read_at < 0; recover();
      if (!fired) break;
      pts++; int lost = 0; for (uint32_t sv = 1; sv <= 8; sv++) lost += !prod_reach(KEY, sv) && !prod_reach(KEY2, sv);
      CHECK(lost == 0, "R6d seed %d k=%ld: %d entries unreachable", seed, k, lost);
      CHECK(!ok || f_stat(P0, &fi) != FR_OK, "R6d seed %d k=%ld: re-key said yes but xfer/K1 still stands", seed, k);
    }
    CHECK(pts > 5, "R6d seed %d: only %d points", seed, pts);
  }
  verdict("R6d");
}

/* R7 (B558-F1): one fault at every point of a fresh move. "false" must never come back when every old file is gone and the new chain
 * is whole (the move finished; a false box would call it unfinished). Also nothing lost. */
static void test_r7(void) {
  int pts = 0, falsed = 0;
  for (int m = 0; m < 2; m++)
    for (long k = 0; k < 500; k++) {
      seed19(); cold_boot();
      if (m == 0) rd_fail_read_at = k; else rd_fail_at = k;
      bool ok = rk();
      bool fired = m == 0 ? rd_fail_read_at < 0 : rd_fail_at < 0;
      disarm(); rd_fail_read_at = -1; bool done = lost_in(KEY2, 0) == 0 && exists(K2P0) && !exists(P0) && !exists(P1) && !exists(P2);   /* the card as the fault left it, before any boot repair */
      recover();
      if (!fired) break;
      pts++; falsed += !ok;
      CHECK(ok || !done, "R7 mode %d k=%ld: false although every old file is gone and the new chain is whole", m, k);
      CHECK(lost_in(KEY, KEY2) == 0, "R7 mode %d k=%ld: entries lost", m, k);
    }
  printf("  R7: %d fault points, %d returned false\n", pts, falsed);
  CHECK(pts > 20 && falsed > 0, "R7: the sweep must cover failing runs");
  verdict("R7");
}

/* ---- R8 (B558-F3): a retried FIRST migration never replaces an xfer file that holds newer records ---------------------------------
 * The sidecar source is frozen once xfer/K exists, so an xfer twin that reads back whole, parses and carries its name's key is the
 * source plus whatever was filed later. sidecar/K = 1..5 (+ a second legacy key), xfer/K after the stop = 1..8 (3 filed later). */
#define KS2 SD "/" K2HEX ".pds"
static void mig_seed(void) {                            /* two legacy files, no marker, no xfer record */
  static uint8_t b[GBSC_FILE_MAX + 64]; uint32_t l;
  fresh_card(); mk_sidecar(); write_file(SD "/" KHEX ".pds", 1, 5, false);
  write_file(KS2, 201, 4, false);
  CHECK(sf_read_full(KS2, b, sizeof b, &l) == SF_OK && gbsc_set_file_key(b, l, KEY2) == 0 && sf_write_verified(KS2, b, l) == SF_OK, "R8 seed K2");
}
static int mig_lost(uint32_t upto) { int n = 0; for (uint32_t sv = 1; sv <= upto; sv++) n += !prod_reach(KEY, sv); return n; }
static void test_r8(void) {
  int pts = 0, kept = 0, lost_total = 0;
  /* (1) the first migration stopped on a write fault at every write point; entries 6..8 are filed to xfer/K if it was copied; load again */
  for (long k = 0; k < 500; k++) {
    mig_seed(); cold_boot(); rd_fail_at = k;
    int rc = xr_migrate_once(g_buf, GBSC_FILE_MAX);
    bool fired = rd_fail_at < 0; disarm(); cold_boot();
    if (!fired) break;
    pts++;
    bool had = exists(P0);
    CHECK(rc < 0 ? !exists(XD "/MIGRATED") : true, "R8-1 k=%ld: a failed migration wrote the marker", k);
    if (had) { write_file(P0, 1, 8, false); kept++; }
    cold_boot(); (void)xr_migrate_once(g_buf, GBSC_FILE_MAX);
    int lost = mig_lost(had ? 8 : 5); lost_total += lost > 0;
    CHECK(lost == 0, "R8-1 k=%ld: %d newer entries lost at the next load (xfer/K %s)", k, lost, had ? "was there" : "was absent");
    CHECK(exists(XD "/MIGRATED"), "R8-1 k=%ld: the retry did not finish", k);
  }
  printf("  R8-1: %d write-fault points, xfer/K already there at %d, %d of them lost entries\n", pts, kept, lost_total);
  CHECK(pts > 15 && kept > 5, "R8-1: the sweep covers too little (%d points, %d with xfer/K)", pts, kept);
  /* (2) xfer/K = 1..8 stands, no marker; one READ fault at every point: nothing of xfer/K changes, no marker after a failed run */
  int rf = 0;
  for (long k = 0; k < 500; k++) {
    mig_seed(); write_file(P0, 1, 8, false); cold_boot();
    static uint8_t before[GBSC_FILE_MAX + 8]; long bl = slurp(P0, before, sizeof before); cold_boot();
    rd_fail_read_at = k; int rc = xr_migrate_once(g_buf, GBSC_FILE_MAX);
    bool fired = rd_fail_read_at < 0; disarm(); rd_fail_read_at = -1; cold_boot();
    if (!fired) break;
    rf++;
    CHECK(file_is(P0, before, bl), "R8-2 k=%ld: xfer/K was changed (rc=%d)", k, rc);
    CHECK(rc >= 0 || !exists(XD "/MIGRATED"), "R8-2 k=%ld: a failed migration wrote the marker", k);
    CHECK(mig_lost(8) == 0, "R8-2 k=%ld: entries lost", k);
  }
  printf("  R8-2: %d read-fault points, xfer/K untouched at every one\n", rf);
  CHECK(rf > 15, "R8-2: only %d points", rf);
  /* (3) xfer/K absent: a read fault anywhere (the folder walk included) never ends in a marker without the record copied */
  int rm = 0, marked = 0;
  for (long k = 0; k < 500; k++) {
    mig_seed(); cold_boot(); rd_fail_read_at = k; int rc = xr_migrate_once(g_buf, GBSC_FILE_MAX);
    bool fired = rd_fail_read_at < 0; disarm(); rd_fail_read_at = -1; cold_boot();
    if (!fired) break;
    rm++; marked += exists(XD "/MIGRATED");
    CHECK(!exists(XD "/MIGRATED") || (exists(P0) && exists(XD "/" K2HEX ".pds")), "R8-3 k=%ld: marker written but not every sidecar file was copied (rc=%d)", k, rc);
  }
  printf("  R8-3: %d read-fault points, a marker at %d\n", rm, marked);
  CHECK(rm > 15, "R8-3: only %d points", rm);
  /* (4) xfer/K parses but carries ANOTHER key: it is not this record's twin, the source goes over it */
  { static uint8_t b[GBSC_FILE_MAX + 64]; uint32_t l;
    mig_seed(); write_file(P0, 1, 8, false);
    CHECK(sf_read_full(P0, b, sizeof b, &l) == SF_OK && gbsc_set_file_key(b, l, KEY2) == 0 && sf_write_verified(P0, b, l) == SF_OK, "R8-4 seed");
    cold_boot(); CHECK(xr_migrate_once(g_buf, GBSC_FILE_MAX) >= 0, "R8-4 migrate");
    CHECK(sf_read_full(P0, b, sizeof b, &l) == SF_OK && gbsc_file_key(b, l) == KEY && gbsc_count(b, l) == 5, "R8-4: a foreign-key twin was kept"); }
  /* (5) xfer/K is longer than the buffer (cannot be read whole): nothing is written, no marker */
  { static uint8_t big[GBSC_FILE_MAX + 100]; memset(big, 0x5A, sizeof big);
    mig_seed(); put(P0, big, sizeof big); cold_boot();
    int rc = xr_migrate_once(g_buf, GBSC_FILE_MAX);
    static uint8_t back[GBSC_FILE_MAX + 200]; long bn = slurp(P0, back, sizeof back);
    CHECK(rc == -1 && !exists(XD "/MIGRATED") && bn == (long)sizeof big && memcmp(back, big, sizeof big) == 0, "R8-5: an unreadable (too long) twin must stop the run untouched (rc=%d)", rc); }
  verdict("R8");
}

/* ---- R9 (B558-F5): on a card with no MIGRATED marker a re-key is refused while BOTH xfer/<OLD> and its frozen /sidecar twin stand ----
 * (the next migration would copy the twin back and the old record would exist under both keys). Refused = nothing written. */
#define R9_REF_TWIN 42
#define R9_REF_NONE 39
#define R9_REF_X 48
#define R9_REF_S 38
#define R9_EXTRA 3                              /* measured: the marker, xfer/OLD and sidecar/OLD lookups each add one fault point that refuses */
static bool moved19(void) { return lost_in(KEY2, 0) == 0 && !exists(P0) && !exists(P1) && !exists(P2); }
static unsigned long disk_sum(void) {                   /* a cheap fingerprint of every sector: "nothing written" */
  const unsigned char* d = rd_sector(0); unsigned long h = 1469598103UL, n = (unsigned long)rd_sector_count() * FF_MAX_SS;
  for (unsigned long i = 0; i < n; i++) h = (h ^ d[i]) * 16777619UL;
  return h;
}
static void r9_seed(bool xfer, bool twin) {
  fresh_card(); mk_sidecar();
  if (xfer) { seed19(); mk_sidecar(); }
  if (twin) write_file(SD "/" KHEX ".pds", 1, 5, false);
  cold_boot();
}
static void test_r9(void) {
  unsigned long h0;
  r9_seed(true, true); h0 = disk_sum();
  CHECK(!xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX), "R9a: rekey_ok must refuse (no marker, both files stand)");
  CHECK(!rk() && disk_sum() == h0, "R9a: rekey must refuse and write nothing");
  mark_migrated(); cold_boot();
  CHECK(xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX) && rk() && moved19(), "R9a: with the marker the same re-key works");
  r9_seed(false, true);                                  /* only in sidecar: moves as today */
  { static uint8_t b[GBSC_FILE_MAX + 8]; uint32_t l = 0;
    CHECK(xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX), "R9b: a sidecar-only record may be re-keyed");
    CHECK(rk() && sf_read_full(K2P0, b, sizeof b, &l) == SF_OK && gbsc_count(b, l) == 5 && gbsc_file_key(b, l) == KEY2, "R9b: sidecar-only record moved to xfer/K2"); }
  r9_seed(true, false);                                  /* only in xfer: moves as today */
  CHECK(rk() && moved19(), "R9c: an xfer-only record moves");
  /* a faulted marker lookup counts as "no marker": with the marker there and both files standing, one more refusal point per lookup */
  long ref_twin = 0, ref_none = 0;
  for (int twin = 0; twin < 2; twin++)
    for (long k = 0; k < 400; k++) {
      r9_seed(true, twin); mark_migrated(); cold_boot();
      rd_fail_read_at = k; bool ok = xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX);
      bool fired = rd_fail_read_at < 0; rd_fail_read_at = -1; disarm(); cold_boot();
      if (!fired) break;
      if (!ok) { if (twin) ref_twin++; else ref_none++; }
    }
  printf("  R9d: refusals over the read-fault sweep: %ld with the twin, %ld without\n", ref_twin, ref_none);
  /* the totals are pinned too: a faulted sidecar lookup refuses with or without a twin, so only the totals show it (measured on this
   * RAM disk; a change means a lookup was added or dropped: re-measure and say why) */
  CHECK(ref_twin == R9_REF_TWIN && ref_none == R9_REF_NONE, "R9d: refusal points %ld / %ld, expected %d / %d", ref_twin, ref_none, R9_REF_TWIN, R9_REF_NONE);
  CHECK(ref_twin - ref_none == R9_EXTRA, "R9d: expected %d extra refusal points with the twin (marker, xfer and sidecar lookups), got %ld", R9_EXTRA, ref_twin - ref_none);
  /* no marker, ONE of the two files standing: a faulted lookup of the other counts as "stands" and refuses (the total is pinned, see above) */
  long ref_x = 0, ref_s = 0;
  for (int only_x = 0; only_x < 2; only_x++)
    for (long k = 0; k < 400; k++) {
      r9_seed(only_x, !only_x); cold_boot();
      rd_fail_read_at = k; bool ok = xr_chain_rekey_ok(KEY, KEY2, g_buf, GBSC_FILE_MAX);
      bool fired = rd_fail_read_at < 0; rd_fail_read_at = -1; disarm(); cold_boot();
      if (!fired) break;
      if (!ok) { if (only_x) ref_x++; else ref_s++; }
    }
  printf("  R9e: no marker, refusals over the read-fault sweep: %ld xfer-only, %ld sidecar-only\n", ref_x, ref_s);
  CHECK(ref_x == R9_REF_X && ref_s == R9_REF_S, "R9e: refusal points %ld / %ld, expected %d / %d", ref_x, ref_s, R9_REF_X, R9_REF_S);
  verdict("R9");
}

int main(void) {
  test_r1(); test_r2(); test_r3(); test_r4(); test_r5(); test_r6(); test_r6d(); test_r7(); test_r8(); test_r9();
  printf(g_fail ? "host_xfer_rekey_resume_test: %d FAILED\n" : "host_xfer_rekey_resume_test: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}

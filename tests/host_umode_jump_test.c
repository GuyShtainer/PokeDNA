/* Host test for B540-proof: an UNDO MODE jump lands on exactly the step image. The REAL source/umode.c picks the target (umode_init / umode_key /
 * umode_target over rows from the real jrnapp_history_tree), the REAL jrnapp_jump (the engine call app_history_jump makes, pdna_main.c) walks
 * the journal over the RAM card, and the image is compared byte for byte with the snapshot taken after that step.
 *   Gen 3: S1, S2, then a box swap recorded as two rows ("Swap" 1/2, "Box move" 2/2): L / R through the pair, the pair is never split, a
 *          crossed (floor) step denies and a jump to the last allowed target never crosses; B (no jump) leaves the card untouched.
 *   Game Boy: 3 nickname edits on a Crystal image, mode back 2 -> the step-1 bytes (and the same with the real saves given by --gb).
 *   Undo jumps write one cursor marker per step (journal_undo.c, flushed by the next step, jrn_app.c): "one write" is NOT asserted for undo.
 *
 *   --emit <dir>        write the jumped Game Boy image to <dir>/umode_jump.sav (the retail gate boots it)
 *   --gb a0 a1 a2 a3    Game Boy only: a0 = the save, a1..a3 = the same save after 1, 2, 3 nickname edits (valid files); the 3 edits are
 *                       recorded and the mode goes back 2 steps; the jumped image must equal a1 byte for byte
 *   --off1              MUTANT: jump to rows[mark + 1].seq instead of umode_target (must go RED)
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source -I tests tests/host_umode_jump_test.c tests/gen12_fixture.c \
 *      source/umode.c source/img_stage.c source/gb_jkey.c source/gb_trainer.c source/gb_fields.c source/gb_session.c source/gb_edit.c \
 *      source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/data_tables.c \
 *      source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gen3_to_gb.c \
 *      source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c \
 *      source/gen3_daycare.c source/journal.c source/journal_undo.c source/journal_fs.c source/jrn_app.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/humj && /tmp/humj <saves...>
 *
 * tests/host_umode_jump_mutants_test.py recompiles this against copies of umode.c with one rule removed (and with --off1); each must fail. */
#include "jrn_harness.h"
#include "gen12_fixture.h"
#include "gb_jkey.h"
#include "gb_session.h"
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "umode.h"

void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

static int g_off1;                                        /* the --off1 mutant */
static const char* g_emit;                                /* --emit dir */

/* The ONE place the lane's jump target is chosen: the real core's answer (or, for the mutant, the row after the marker). */
static uint32_t pick_target(const UmState* st, const JaHist* rows) {
  if (g_off1) return (st->mark + 1 < st->n) ? rows[st->mark + 1].seq : 0u;
  return umode_target(st, rows);
}
/* The engine call app_history_jump makes (pdna_main.c). Returns jrnapp_jump's rc; *moved = steps applied. */
static int do_jump(uint32_t target, char stop[25], int* moved) { stop[0] = 0; *moved = 0; return jrnapp_jump(target, stop, moved); }

/* ====================================================================== Gen 3 */
#define MONB 80u
static uint8_t sv[G3_SAVE_FILE_SIZE], g3orig[G3_SAVE_FILE_SIZE];
static uint8_t snap[6][G3_SAVE_FILE_SIZE];                 /* snap[k] = the image after step k (0 = before the first step) */
static uint8_t pc[G3_PC_BYTES];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int slot;
static ImgRec RA;
static ImgFlags F;
static const char* const TP3 = "/PokeDNA/t.sav";

static uint8_t* sec_of(int region) {
  int s = gen3_find_section(sv, slot, region);
  return s < 0 ? 0 : sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static int read_pc(void) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const uint8_t* s = sec_of(id);
    if (!s) return 0;
    memcpy(pc + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, s, G3_SECTOR_DATA_SIZE);
  }
  return 1;
}
/* A fresh card + the save with an EMPTY mon area in sections 5 and 6 (every staged step then stays inside the 512-B record cap). */
static int world3(const uint8_t* file) {
  memcpy(sv, file, G3_SAVE_FILE_SIZE);
  if (!sec_of(5) || !sec_of(6) || !sec_of(0)) return 0;
  memset(sec_of(5), 0, G3_SECTOR_DATA_SIZE);
  memset(sec_of(6), 0, G3_SECTOR_DATA_SIZE);
  sec_of(5)[0xFF6] = sec_of(5)[0xFF7] = sec_of(6)[0xFF6] = sec_of(6)[0xFF7] = 0;   /* the checksum of an all-zero data area is 0 (undo re-derives it) */
  memcpy(g3orig, sv, sizeof sv);
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  memcpy(sb2, sec_of(0), sizeof sb2);
  if (jrnapp_open(&RA, sv, slot, sb2, false, true, TP3) != JA_OK) return 0;
  if (jrnapp_prepare(&RA, sb2, false) != JRN_OK) return 0;
  memcpy(snap[0], sv, sizeof sv);
  return read_pc();
}
static void poke(uint32_t off, uint32_t n, uint8_t x) { uint32_t i; for (i = 0; i < n; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ x ^ (uint8_t)i); }
static void mon_fill(uint8_t* m, unsigned seed) {
  unsigned i;
  for (i = 0; i < MONB; i++) m[i] = (uint8_t)(((seed * 131u + i * 29u + (seed >> 1) * 7u) % 251u) + 1u);
}
static uint8_t* slot_at(unsigned s) { return pc + 4u + s * MONB; }
static int stage_named(const char* name) {                 /* one plain step with a name */
  img_rec_name(&RA, name);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
}
static int stage_pc(const char* scope) {                   /* the swap's second half: drop_held's "Box move" scope */
  int ok;
  img_scope_open(&RA, scope);
  ok = img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
  return img_scope_close(&F, &RA, sv, slot) && ok;
}
static int stage_drop1(void) {                             /* the swap's first half: scope "Box move", renamed "Swap" (#314a) */
  int ok;
  img_scope_open(&RA, "Box move");
  img_rec_name(&RA, "Swap");
  ok = img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
  return img_scope_close(&F, &RA, sv, slot) && ok;
}

/* Fixture A: S1 "Edit one", S2 "Setup", then the swap. snap[1..4] = after S1, S2, the swap's 1st half, the swap's 2nd half.
 * Rows newest first: [Box move 2/2, Swap 1/2, Setup, Edit one] + the root (n = 4, has_root = 1). */
static int build_a(void) {
  uint8_t x[MONB], y[MONB];
  if (!world3(g3orig[0] ? g3orig : sv)) return 0;
  poke(300, 6, 0x11);
  if (!stage_named("Edit one")) return 0;
  memcpy(snap[1], sv, sizeof sv);
  mon_fill(x, 1); mon_fill(y, 2);
  memcpy(slot_at(10), x, MONB); memcpy(slot_at(11), y, MONB);
  if (!stage_named("Setup")) return 0;
  memcpy(snap[2], sv, sizeof sv);
  memcpy(slot_at(11), x, MONB); memset(slot_at(10), 0, MONB);               /* drop 1: X onto B, A cleared, Y in the hand */
  if (!stage_drop1()) return 0;
  memcpy(snap[3], sv, sizeof sv);
  memcpy(slot_at(12), y, MONB);                                             /* drop 2: Y into the empty slot C */
  if (!stage_pc("Box move")) return 0;
  memcpy(snap[4], sv, sizeof sv);
  return jrnapp_flush() == JRN_OK;
}
/* Fixture C: S1, S2 recorded CROSSED (a floor), S3. Rows [S3, S2x, S1] + root. snap[1..3] = after each. */
static int build_c(void) {
  if (!world3(g3orig[0] ? g3orig : sv)) return 0;
  poke(300, 6, 0x11);
  if (!stage_named("Edit one")) return 0;
  memcpy(snap[1], sv, sizeof sv);
  img_rec_cross(&RA);
  poke(900, 6, 0x22);
  if (!stage_named("Edit two")) return 0;
  memcpy(snap[2], sv, sizeof sv);
  poke(1500, 6, 0x33);
  if (!stage_named("Edit three")) return 0;
  memcpy(snap[3], sv, sizeof sv);
  return jrnapp_flush() == JRN_OK;
}

static JaHist rows[48];
static UmState st;
static int nrows, has_root;
/* Re-read the branch rows and open a fresh mode on them (what pdna_hist.c does when the screen opens). */
static int mode_open(void) {
  int more = 0, fl = 0;
  nrows = jrnapp_history_tree(rows, 48, &more, &fl, 0, 0);
  has_root = (!more && !fl) ? 1 : 0;
  umode_init(&st, rows, nrows, has_root, UM_PRE_NONE);
  return nrows;
}
static int is_half_row(int i) { return i >= 0 && i < nrows && strlen(rows[i].name) >= 4 && rows[i].name[strlen(rows[i].name) - 2] == '/' && rows[i].name[strlen(rows[i].name) - 3] == '1'; }
/* one key; the marker must never rest on a swap's older half */
static int key(int dir) {
  int rc = umode_key(&st, rows, dir);
  CHECK(!is_half_row(st.mark), "the marker never rests on a swap half (mark %d, '%s')", (int)st.mark, st.mark >= 0 && st.mark < nrows ? rows[st.mark].name : "root");
  return rc;
}
/* A: apply. The image must equal snap[want]; the cursor must sit on the target row. */
static void apply_expect(const char* what, int want) {
  char stop[25];
  int moved, rc;
  uint32_t tgt = pick_target(&st, rows);
  rc = do_jump(tgt, stop, &moved);
  CHECK(rc == 0, "%s: jump rc %d", what, rc);
  CHECK(jrnapp_cursor() == tgt, "%s: cursor %u == target %u", what, (unsigned)jrnapp_cursor(), (unsigned)tgt);
  CHECK(memcmp(sv, snap[want], sizeof sv) == 0, "%s: the image equals the step-%d snapshot byte for byte", what, want);
  if (memcmp(sv, snap[want], sizeof sv) != 0) { size_t q, c = 0; for (q = 0; q < sizeof sv; q++) if (sv[q] != snap[want][q]) { if (c++ < 4) printf("  diff @%zu %02x vs %02x\n", q, sv[q], snap[want][q]); } printf("  %zu bytes differ, rc %d moved %d cursor %u\n", c, rc, moved, (unsigned)jrnapp_cursor()); }
}

static void t_gen3(const uint8_t* file, const char* label) {
  int i, rc;
  unsigned long w0;
  uint32_t tip;
  memcpy(g3orig, file, sizeof g3orig);
  printf("== gen3 %s (slot %d)\n", label, slot);
  CHECK(build_a(), "%s: build fixture A", label);
  tip = jrnapp_tip();
  CHECK(mode_open() == 4 && has_root, "%s: 4 rows + root, got n %d root %d", label, nrows, has_root);
  CHECK(strcmp(rows[0].name, "Box move 2/2") == 0 && strcmp(rows[1].name, "Swap 1/2") == 0 && strcmp(rows[2].name, "Setup") == 0 && strcmp(rows[3].name, "Edit one") == 0,
        "%s: the swap reads 1/2 2/2: '%s' '%s' '%s' '%s'", label, rows[0].name, rows[1].name, rows[2].name, rows[3].name);

  /* L from the tip: the marker skips BOTH halves and rests on Setup (row 2) */
  CHECK(st.cur == 0 && key(-1) == UM_MOVED && st.mark == 2 && umode_net(&st) == -1, "%s: L x1 -> mark 2 (Setup), net -1 (the swap = one action) (mark %d net %d)", label, (int)st.mark, umode_net(&st));
  apply_expect("L x1 (over the pair)", 2);
  CHECK(memcmp(sv, snap[3], sizeof sv) != 0, "%s: the image is NOT the mid-swap state", label);
  rc = jrnapp_jump(tip, (char[25]){0}, &(int){0});
  CHECK(rc == 0 && memcmp(sv, snap[4], sizeof sv) == 0, "%s: jump back to the tip -> the step-4 image (rc %d)", label, rc);

  /* L x3 then R x2: marks 2, 3, root(4), then 3, 2; apply on Setup */
  mode_open();
  CHECK(key(-1) == UM_MOVED && st.mark == 2, "%s: L1 mark 2", label);
  CHECK(key(-1) == UM_MOVED && st.mark == 3, "%s: L2 mark 3 (Edit one)", label);
  CHECK(key(-1) == UM_MOVED && st.mark == 4, "%s: L3 mark 4 (the root)", label);
  CHECK(key(-1) == UM_DENY_END, "%s: L4 nothing older", label);
  CHECK(key(1) == UM_MOVED && st.mark == 3, "%s: R1 mark 3", label);
  CHECK(key(1) == UM_MOVED && st.mark == 2, "%s: R2 mark 2", label);
  apply_expect("L x3, R x2", 2);
  /* the root: jump to before the first step */
  mode_open();
  for (i = 0; i < 3; i++) (void)key(-1);
  CHECK(st.mark == 4 || st.mark == 3 || st.mark == 2, "%s: marks reachable", label);   /* cur is now Setup (row 2): the root is 2 presses older */
  mode_open();
  CHECK(st.cur == 2, "%s: the image sits on Setup (row %d)", label, (int)st.cur);
  CHECK(key(-1) == UM_MOVED && st.mark == 3 && key(-1) == UM_MOVED && st.mark == 4, "%s: Setup -> Edit one -> root", label);
  apply_expect("to the root", 0);
  /* redo mode from the root: R lands on Edit one, then Setup, then the WHOLE pair at once */
  mode_open();
  CHECK(st.cur == 4, "%s: the image sits before step 1 (root row %d)", label, (int)st.cur);
  CHECK(key(1) == UM_MOVED && st.mark == 3, "%s: R1 -> Edit one", label);
  apply_expect("redo one", 1);
  mode_open();
  CHECK(key(1) == UM_MOVED && st.mark == 2, "%s: R -> Setup", label);
  apply_expect("redo to Setup", 2);
  mode_open();
  CHECK(key(1) == UM_MOVED && st.mark == 0 && umode_net(&st) == 1, "%s: R into the pair lands on its newer half (row 0), net 1 (mark %d)", label, (int)st.mark);
  apply_expect("redo through the pair", 4);
  CHECK(jrnapp_cursor() == tip, "%s: the tip again", label);
  CHECK(jrnapp_flush() == JRN_OK, "%s: flush the cursor markers", label);

  /* B: no jump -> the card is untouched and the image is the same */
  mode_open();
  w0 = rd_writes;
  memcpy(snap[5], sv, sizeof sv);
  (void)key(-1); (void)key(-1); (void)key(1); (void)key(-1);
  CHECK(umode_target(&st, rows) != 0 || st.mark >= st.n, "%s: the marker moved", label);
  CHECK(rd_writes == w0 && jrnapp_flush() == JRN_OK && rd_writes == w0, "%s: B writes nothing to the card (%lu -> %lu)", label, w0, rd_writes);
  CHECK(memcmp(sv, snap[5], sizeof sv) == 0 && jrnapp_tip() == tip && jrnapp_cursor() == tip, "%s: B leaves the image and the journal as they were", label);

  /* the floor */
  CHECK(build_c(), "%s: build fixture C", label);
  CHECK(mode_open() == 3 && has_root && rows[1].crossed && !rows[0].crossed && !rows[2].crossed, "%s: C rows: 3, S2 crossed", label);
  CHECK(key(-1) == UM_MOVED && st.mark == 1, "%s: L1 -> S2's row (mark %d)", label, (int)st.mark);
  rc = key(-1);
  CHECK(rc == UM_DENY_FLOOR && st.mark == 1 && st.deny == 1, "%s: L2 crossed -> DENY_FLOOR, the marker stays on S2's row (rc %d mark %d deny %d)", label, rc, (int)st.mark, (int)st.deny);
  {
    char stop[25];
    int moved = 0;
    rc = do_jump(pick_target(&st, rows), stop, &moved);
    CHECK(rc == 0 && moved == 1 && stop[0] == 0 && memcmp(sv, snap[2], sizeof sv) == 0, "%s: the jump to the last allowed target gives the after-S2 image, one step, no floor hit (rc %d moved %d stop '%s')", label, rc, moved, stop);
    rc = do_jump(rows[2].seq, stop, &moved);     /* what the engine would do if asked past the floor: it must not cross */
    CHECK(memcmp(sv, snap[1], sizeof sv) != 0 && memcmp(sv, snap[0], sizeof sv) != 0, "%s: the engine never crosses the floor (rc %d, image not step 1 / 0)", label, rc);
    CHECK(memcmp(sv, snap[2], sizeof sv) == 0, "%s: ...the image stayed on the after-S2 snapshot", label);
  }
  /* B540-fix1 MINOR-3: the REDO floor. The engine cannot undo across the floor, so the cursor is moved onto S1's row (rows[2]) in the
   * real rows the engine returned, then the mode is opened there: R into the crossed S2 row is denied, the marker does not move. */
  CHECK(mode_open() == 3 && rows[1].crossed && rows[2].kind == JH_STEP, "%s: C rows again for the redo floor", label);
  { int i; for (i = 0; i < nrows; i++) rows[i].at_cursor = (i == 2) ? 1 : 0; }
  umode_init(&st, rows, nrows, has_root, UM_PRE_NONE);
  CHECK(st.cur == 2 && st.mark == 2, "%s: redo-floor fixture: cursor and marker on S1's row (cur %d mark %d)", label, (int)st.cur, (int)st.mark);
  rc = key(1);
  CHECK(rc == UM_DENY_FLOOR && st.mark == 2 && st.deny == 1, "%s: R into the crossed S2 row -> DENY_FLOOR, the marker stays on S1 (rc %d mark %d deny %d)", label, rc, (int)st.mark, (int)st.deny);
}

/* Fixture A for the mutants: S1, S2, then the swap. L x1 from the tip: the snap must put the marker on S2's row (2) and the image on after-S2. */
static void t_mutants_fixture(const uint8_t* file) {
  memcpy(g3orig, file, sizeof g3orig);
  CHECK(build_a() && mode_open() == 4, "mutant fixture A");
  CHECK(key(-1) == UM_MOVED, "M: L x1 moves");
  CHECK(st.mark == 2, "M-snap: the marker took both halves to S2's row (mark %d)", (int)st.mark);
  apply_expect("M-off1/snap: L x1", 2);
  CHECK(build_c() && mode_open() == 3, "mutant fixture C");
  CHECK(key(-1) == UM_MOVED && st.mark == 1, "M: L1 onto S2");
  CHECK(key(-1) == UM_DENY_FLOOR && st.mark == 1, "M-floor: the second L is denied with the marker still on S2's row (mark %d)", (int)st.mark);
}

/* ====================================================================== Game Boy */
#define GB_LEN 0x8000u
#define GB_MAX (GB_LEN + GBF_RTC_TAIL_64)
static uint8_t gimg[GB_MAX], gbase[GB_MAX], gsteps[4][GB_MAX], gscratch[GBS_SCRATCH_BYTES];
static uint32_t gimglen;
static GbSession GS;
static ImgRec GR;
static ImgFlags GF;
#define TPG "/PokeDNA/t.gb"

/* gsteps[0..3] are the images before / after each of 3 nickname edits; opens the journal on gsteps[0]. */
static int gb_world(void) {
  memset(gimg, 0, sizeof gimg);
  memcpy(gimg, gsteps[0], gimglen);
  memcpy(gbase, gimg, sizeof gbase);
  if (gbs_open(&GS, gimg, gimglen, gscratch, sizeof gscratch) != GBS_OK) return 0;
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&GF);
  if (jrnapp_open_gb(&GR, gimg, gb_journal_key(&GS), 0, true, TPG) != JA_OK) return 0;
  return jrnapp_prepare_key(&GR, gb_journal_key(&GS)) == JRN_OK;
}
static int gb_record(int k) {
  memcpy(gimg, gsteps[k], gimglen);
  if (!img_rec_flat(&GR, gbase, gimg, 8, 4096, "Nickname")) return 0;
  memcpy(gbase, gimg, sizeof gbase);
  return 1;
}
static int gb_run(const char* label) {
  unsigned long w0;
  uint32_t tip;
  int k, rc, moved;
  char stop[25];
  CHECK(gb_world(), "%s: world", label);
  for (k = 1; k <= 3; k++) CHECK(gb_record(k), "%s: record nickname edit %d", label, k);
  CHECK(jrnapp_flush() == JRN_OK, "%s: flush", label);
  tip = jrnapp_tip();
  CHECK(tip == 3u, "%s: three steps, tip %u", label, (unsigned)tip);
  CHECK(mode_open() == 3 && has_root, "%s: 3 rows + root (n %d)", label, nrows);
  CHECK(key(-1) == UM_MOVED && st.mark == 1 && key(-1) == UM_MOVED && st.mark == 2, "%s: L, L -> mark 2 = the step-1 row (mark %d)", label, (int)st.mark);
  /* B first on this journal: no jump, nothing written */
  w0 = rd_writes;
  CHECK(jrnapp_flush() == JRN_OK && rd_writes == w0 && jrnapp_cursor() == tip, "%s: B writes nothing and the cursor stays on the tip", label);
  rc = do_jump(pick_target(&st, rows), stop, &moved);
  CHECK(rc == 0 && moved == 2, "%s: the jump undid 2 steps (rc %d moved %d)", label, rc, moved);
  CHECK(memcmp(gimg, gsteps[1], GB_LEN) == 0, "%s: mode back 2 -> the step-1 bytes (SRAM span)", label);
  if (g_emit) {
    char p[512];
    FILE* fp;
    snprintf(p, sizeof p, "%s/umode_jump.sav", g_emit);
    fp = fopen(p, "wb");
    CHECK(fp && fwrite(gimg, 1, gimglen, fp) == gimglen, "%s: emit %s", label, p);
    if (fp) fclose(fp);
  }
  CHECK(memcmp(gimg, gsteps[1], gimglen) == 0, "%s: the whole file equals step 1 (footer too)", label);
  rc = do_jump(tip, stop, &moved);
  CHECK(rc == 0 && moved == 2 && memcmp(gimg, gsteps[3], GB_LEN) == 0, "%s: jump back to the tip -> the step-3 bytes", label);
  return 1;
}
static void t_gb_synth(void) {
  int k;
  printf("== game boy Crystal fixture\n");
  memset(gsteps, 0, sizeof gsteps);
  gimglen = gbf_build(GBF_CRYSTAL, gsteps[0], 0);
  CHECK(gimglen != 0, "Crystal fixture");
  if (!gimglen) return;
  for (k = 1; k <= 3; k++) {
    uint32_t i, off = 0x0100u + (uint32_t)k * 0x0800u;
    memcpy(gsteps[k], gsteps[k - 1], gimglen);
    for (i = 0; i < 10; i++) gsteps[k][off + i] = (uint8_t)(gsteps[k][off + i] ^ 0x5Au ^ (uint8_t)(i + k));   /* a nickname-sized change */
  }
  (void)gb_run("crystal fixture");
}
static int load_file(const char* p, uint8_t* b, uint32_t* n) {
  FILE* fp = fopen(p, "rb");
  size_t r;
  if (!fp) return 0;
  r = fread(b, 1, GB_MAX, fp);
  fclose(fp);
  *n = (uint32_t)r;
  return r >= GB_LEN;
}
static void t_gb_files(char** a) {
  int k;
  uint32_t n = 0, len0 = 0;
  printf("== game boy real save chain\n");
  memset(gsteps, 0, sizeof gsteps);
  for (k = 0; k < 4; k++) {
    CHECK(load_file(a[k], gsteps[k], &n), "read %s", a[k]);
    if (k == 0) len0 = n;
    CHECK(n == len0, "same length for step %d (%u vs %u)", k, (unsigned)n, (unsigned)len0);
  }
  gimglen = len0;
  CHECK(memcmp(gsteps[0], gsteps[1], gimglen) != 0 && memcmp(gsteps[1], gsteps[2], gimglen) != 0, "the chain is three real edits");
  (void)gb_run("real chain");
}

int main(int argc, char** argv) {
  int a, ngb = 0, ncorpus = 0;
  char** gbfiles = 0;
  static uint8_t file[G3_SAVE_FILE_SIZE];
  setvbuf(stdout, 0, _IONBF, 0);
  for (a = 1; a < argc; a++) {
    if (!strcmp(argv[a], "--off1")) g_off1 = 1;
    else if (!strcmp(argv[a], "--emit") && a + 1 < argc) g_emit = argv[++a];
    else if (!strcmp(argv[a], "--gb") && a + 4 < argc) { gbfiles = argv + a + 1; ngb = 1; a += 4; }
  }
  if (ngb) t_gb_files(gbfiles);
  else {
    for (a = 1; a < argc; a++) {
      FILE* fp;
      Gen3SaveInfo info;
      static uint8_t scratch[G3_SECTOR_DATA_SIZE * 4];
      if (argv[a][0] == '-') { if (!strcmp(argv[a], "--emit")) a++; continue; }
      fp = fopen(argv[a], "rb");
      if (!fp) continue;
      if (fread(file, 1, sizeof file, fp) != sizeof file) { fclose(fp); continue; }
      fclose(fp);
      if (!gen3_parse_into(file, sizeof file, &info, scratch)) continue;
      slot = info.slot;
      ncorpus++;
      t_gen3(file, argv[a]);
      if (ncorpus == 1) t_mutants_fixture(file);
    }
    CHECK(ncorpus > 0, "no Gen-3 saves given");
    t_gb_synth();
  }
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

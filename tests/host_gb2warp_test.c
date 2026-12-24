/* source/gb2_warp.c -- the Gen-2 in-map teleport writer's pure-C core -- under test
 * against Guy's real Gold/Crystal saves (P472 lane T1, item 910).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gb2warp_test.c source/gb2_warp.c source/gb_shapescan.c source/rom_gbmap2.c source/rom_gbmap.c source/gb_session.c source/gb_edit.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/data_tables.c source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_daycare.c -o /tmp/hgb2w && /tmp/hgb2w
 *
 * The expected values here are an INDEPENDENT witness: the file offsets are literals (the
 * generator's own cited numbers), the +4 rule is spelled out, not read back from gb2_warp.c.
 * A missing corpus SKIPS; a present one must pass. Needs the generated source/gb_fields.c.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb2_warp.h"
#include "gb_fields.h"

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0, g_ran = 0;
#define CHECK(c, msg) do { g_check++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

static uint8_t g_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_orig[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_scratch[GBS_SCRATCH_BYTES];

/* literal file offsets: {group, number, Y, X, structX, structY, lastX, lastY, objY, objX, spawn} */
typedef struct { const char* file; bool crystal; uint32_t off[11]; } Case;
static const Case k_cases[2] = {
  { "Gold.sav", false,
    { 0x2868, 0x2869, 0x286A, 0x286B, 0x2075, 0x2076, 0x2077, 0x2078, 0x22AF, 0x22B0, 0x2043 } },
  { "Crystal.sav", true,
    { 0x2843, 0x2844, 0x2845, 0x2846, 0x2074, 0x2075, 0x2076, 0x2077, 0x22AE, 0x22AF, 0x2043 } },
};

static uint32_t load(const char* file) {
  char p[512];
  snprintf(p, sizeof p, "%s/%s", ROMS, file);
  FILE* f = fopen(p, "rb");
  if (!f) return 0;
  uint32_t n = (uint32_t)fread(g_img, 1, sizeof g_img, f);
  fclose(f);
  memcpy(g_orig, g_img, n);
  return n;
}

static void test_pure(void) {
  CHECK(gb2warp_coord(0) == 0 && gb2warp_coord(6) == 12 && gb2warp_coord(7) == 14,
        "coord is block*2 (always even, never block*2+1)");
  CHECK(gb2warp_coord(-3) == 0 && gb2warp_coord(500) == 254, "coord clamps to 0..127 blocks");
  Gb2MapBounds b = { 3, 7, 20, 18, true };
  Gb2Warp w = { 3, 7, 5, 4 };
  CHECK(gb2warp_check(&b, &w, 3, 7, 0) == GB2W_OK, "in-bounds in-map destination is OK");
  Gb2Warp wl = { 3, 7, 19, 17 };
  CHECK(gb2warp_check(&b, &wl, 3, 7, 0) == GB2W_OK, "the last block (width-1,height-1) is OK");
  Gb2Warp w1 = { 3, 7, 20, 0 }, w2 = { 3, 7, 0, 18 }, w3 = { 3, 7, -1, 0 }, w4 = { 3, 7, 0, -1 };
  CHECK(gb2warp_check(&b, &w1, 3, 7, 0) == GB2W_OUT_OF_BOUNDS, "bx == width refused");
  CHECK(gb2warp_check(&b, &w2, 3, 7, 0) == GB2W_OUT_OF_BOUNDS, "by == height refused");
  CHECK(gb2warp_check(&b, &w3, 3, 7, 0) == GB2W_OUT_OF_BOUNDS, "negative bx refused");
  CHECK(gb2warp_check(&b, &w4, 3, 7, 0) == GB2W_OUT_OF_BOUNDS, "negative by refused");
  Gb2MapBounds big = { 3, 7, 200, 200, true };
  Gb2Warp wb = { 3, 7, 126, 0 };
  CHECK(gb2warp_check(&big, &wb, 3, 7, 0) == GB2W_OUT_OF_BOUNDS, "coord + 4 must fit a byte");
  Gb2MapBounds bu = { 3, 7, 20, 18, false }, bz = { 3, 7, 0, 18, true }, bm = { 3, 8, 20, 18, true };
  CHECK(gb2warp_check(&bu, &w, 3, 7, 0) == GB2W_BAD_MAP, "unknown bounds refused");
  CHECK(gb2warp_check(&bz, &w, 3, 7, 0) == GB2W_BAD_MAP, "zero width refused");
  CHECK(gb2warp_check(&bm, &w, 3, 7, 0) == GB2W_BAD_MAP, "bounds/target identity mismatch refused");
  CHECK(gb2warp_check(&b, &w, 3, 9, 0) == GB2W_CROSS_MAP, "target != current map refused (in-map only)");
  CHECK(gb2warp_check(&b, &w, 3, 7, 1) == GB2W_SPAWN_FLAG, "spawn flag 1 (Lance) refused");
  CHECK(gb2warp_check(&b, &w, 3, 7, 2) == GB2W_SPAWN_FLAG, "spawn flag 2 (Red) refused");
  CHECK(gb2warp_check(NULL, &w, 3, 7, 0) == GB2W_BAD_MAP && gb2warp_check(&b, NULL, 3, 7, 0) == GB2W_BAD_MAP,
        "NULL arguments refused");
}

static void test_fields(const Case* c) {
  GbGame g = c->crystal ? GBF_G_CRYSTAL : GBF_G_GS;
  static const GbField ids[11] = { GBF_MAP_GROUP, GBF_MAP_NUMBER, GBF_POS_Y, GBF_POS_X,
    GBF_PLAYER_MAP_X, GBF_PLAYER_MAP_Y, GBF_PLAYER_LAST_MAP_X, GBF_PLAYER_LAST_MAP_Y,
    GBF_PLAYER_OBJ_Y, GBF_PLAYER_OBJ_X, GBF_SPAWN_AFTER_CHAMPION };
  for (int i = 0; i < 11; i++)
    CHECK(gbf_off(g, ids[i]) == c->off[i], "generated field offset equals the independent literal");
  for (int i = 0; i < 11; i++)
    CHECK(gbf_off(GBF_G_RED, ids[i]) == 0 || i < 4, "Gen 1 has none of the new fields");
}

static uint8_t at(const Case* c, int i) { return g_img[c->off[i]]; }

static void test_apply(const Case* c) {
  uint32_t len = load(c->file);
  if (!len) { printf("  SKIP %s (not present)\n", c->file); return; }
  g_ran++;
  printf("  -- %s\n", c->file);
  GbSession s;
  CHECK(gbs_open(&s, g_img, len, g_scratch, sizeof g_scratch) == GBS_OK, "session opens");
  CHECK(gb_session_is_crystal(&s) == c->crystal, "session version matches the file");
  CHECK(at(c, 10) == 0, "corpus save has no spawn-after-champion flag");
  /* the measured RefreshPlayerCoords relation on the untouched save */
  CHECK(at(c, 4) == (uint8_t)(at(c, 3) + 4) && at(c, 5) == (uint8_t)(at(c, 2) + 4),
        "corpus: struct MAP_X/Y == X/Y + 4");
  CHECK(at(c, 6) == at(c, 4) && at(c, 7) == at(c, 5), "corpus: LAST_MAP == MAP");
  CHECK(at(c, 9) == (uint8_t)(at(c, 3) + 4) && at(c, 8) == (uint8_t)(at(c, 2) + 4),
        "corpus: map object X/Y == X/Y + 4");

  /* Force an ODD starting X (as the real corpus X is): a re-derived undo would differ.
   * Every written field is first bumped then set, so the primary/backup mirror of each is
   * normalised by a REAL write (a stale-mirror quirk of the corpus, not of this module);
   * the baseline below is taken after that. */
  uint8_t start[10];
  for (int i = 0; i < 10; i++) start[i] = g_img[c->off[i]];
  start[3] = 13; start[4] = 17; start[6] = 17; start[9] = 17;   /* odd X, struct/obj = X + 4 */
  for (int i = 0; i < 10; i++) {
    uint8_t bump = (uint8_t)(start[i] + 1);
    CHECK(gbs_write_field(&s, c->off[i], &bump, 1) == GBS_OK, "bump write");
    CHECK(gbs_write_field(&s, c->off[i], &start[i], 1) == GBS_OK, "set write");
  }
  CHECK(gbs_finish(&s) == GBS_OK, "normalising finish");
  memcpy(g_orig, g_img, len);

  Gb2MapBounds b = { at(c, 0), at(c, 1), 30, 30, true };
  Gb2Warp w = { at(c, 0), at(c, 1), 9, 11 };
  Gb2WarpSnap snap;
  GbsStatus st = GBS_OK;
  CHECK(gb2warp_apply(&s, &b, &w, 0, &snap, &st) == GB2W_OK, "apply in-map succeeds");
  CHECK(snap.valid, "snapshot is valid after apply");
  CHECK(snap.raw[3] == 13 && snap.raw[4] == 17, "snapshot holds the raw odd bytes");
  CHECK(at(c, 0) == b.group && at(c, 1) == b.number, "group/number unchanged (in-map)");
  CHECK(at(c, 3) == 18 && at(c, 2) == 22, "wXCoord/wYCoord = block*2 (9,11 -> 18,22)");
  CHECK(at(c, 4) == 22 && at(c, 5) == 26, "struct MAP_X/Y = coord + 4");
  CHECK(at(c, 6) == 22 && at(c, 7) == 26, "struct LAST_MAP_X/Y = coord + 4");
  CHECK(at(c, 8) == 26 && at(c, 9) == 22, "map object Y/X = coord + 4");
  GbSession s2;
  CHECK(gbs_open(&s2, g_img, len, g_scratch, sizeof g_scratch) == GBS_OK, "edited image re-parses");
  CHECK(gb2warp_restore(&s, &snap, &st) == GB2W_OK, "restore succeeds");
  CHECK(memcmp(g_img, g_orig, len) == 0, "restore returns the image bit-identical (raw bytes, odd X)");

  /* out of bounds / cross map: refused, nothing written */
  Gb2Warp wo = { b.group, b.number, 30, 0 }, wx = { b.group, (uint8_t)(b.number + 1), 1, 1 };
  Gb2MapBounds bx = { b.group, (uint8_t)(b.number + 1), 30, 30, true };
  CHECK(gb2warp_apply(&s, &b, &wo, 0, &snap, &st) == GB2W_OUT_OF_BOUNDS && !snap.valid &&
        memcmp(g_img, g_orig, len) == 0, "bx == width refused, nothing written");
  CHECK(gb2warp_apply(&s, &bx, &wx, 0, &snap, &st) == GB2W_CROSS_MAP &&
        memcmp(g_img, g_orig, len) == 0, "other map refused, nothing written");

  /* spawn flag 1 and 2: refused, nothing written (the write would be discarded by Continue) */
  for (uint8_t f = 1; f <= 2; f++) {
    CHECK(gbs_write_field(&s, c->off[10], &f, 1) == GBS_OK && gbs_finish(&s) == GBS_OK, "set spawn flag");
    uint8_t before[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
    memcpy(before, g_img, len);
    uint8_t rd = 99;
    CHECK(gb2warp_spawn_flag(&s, &rd) == GB2W_OK && rd == f, "gb2warp_spawn_flag reads the saved byte");
    CHECK(gb2warp_apply(&s, &b, &w, 0, &snap, &st) == GB2W_SPAWN_FLAG && !snap.valid &&
          memcmp(g_img, before, len) == 0, "spawn flag != 0, accept 0: refused, nothing written");
    CHECK(gb2warp_apply(&s, &b, &w, 0x02u, &snap, &st) == GB2W_SPAWN_FLAG && memcmp(g_img, before, len) == 0,
          "an unrelated accept bit does not accept the spawn warning");
    /* accepted: the position set is written, the flag byte is not */
    CHECK(gb2warp_apply(&s, &b, &w, GB2W_ACCEPT_SPAWN, &snap, &st) == GB2W_OK && snap.valid,
          "spawn flag != 0 with ACCEPT_SPAWN: written");
    CHECK(at(c, 3) == 18 && at(c, 2) == 22 && at(c, 4) == 22 && at(c, 5) == 26 &&
          at(c, 6) == 22 && at(c, 7) == 26 && at(c, 8) == 26 && at(c, 9) == 22,
          "accepted write: the whole position set landed");
    CHECK(at(c, 10) == f, "accepted write leaves the spawn flag byte unchanged");
    CHECK(gb2warp_restore(&s, &snap, &st) == GB2W_OK && at(c, 10) == f,
          "restore after an accepted write also leaves the flag byte");
    CHECK(memcmp(g_img, before, len) == 0, "restore returns the flagged image bit-identical");
  }
  {
    uint8_t rd = 0;
    CHECK(gb2warp_spawn_flag(NULL, &rd) == GB2W_BAD_MAP && gb2warp_spawn_flag(&s, NULL) == GB2W_BAD_MAP,
          "gb2warp_spawn_flag validates its arguments");
  }
}

int main(void) {
  printf("host_gb2warp_test\n");
  test_pure();
  for (int i = 0; i < 2; i++) { test_fields(&k_cases[i]); test_apply(&k_cases[i]); }
  printf("%s: %d checks, %d failed (%d saves ran)\n", g_fail ? "FAIL" : "PASS", g_check, g_fail, g_ran);
  return g_fail ? 1 : 0;
}

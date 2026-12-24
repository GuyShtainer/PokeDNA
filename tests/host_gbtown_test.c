/* Host test for P472-Z1-B step 2: the Game Boy Town Map data located by shape (source/rom_gbtown.c) on the corpus ROMs.
 * Oracle: file offsets computed from the decomps' own .sym files (bank * 0x4000 + address - 0x4000), pinned here as constants,
 * checked independently of the locator by reading the ROM bytes at them. Covers Red, Yellow (Gen 1) and Gold, Crystal (Gen 2):
 *   - every table is found at the oracle offset, exactly once;
 *   - Gen 1: map id -> cell (external rows, internal group rows, the first indoor id), the RLE map fills 360 cells with tiles
 *     0..15, the tile block equals the ROM bytes at the oracle offset, a name reads back as game text;
 *   - Gen 2: landmark rows (pixel bias removed), the Johto/Kanto split, both 360-cell maps, the TownMapGFX offset, a name;
 *   - fail-closed: a forged second anchor, a corrupted anchor and a short scratch each make rgt_open refuse.
 * Mutant (scratch copy): landmark row size 4 -> 5 must go RED.
 * P472-Z1-C adds the region view's pure half (source/pdna_gbregion.c): the zoom ladder stops at the region rung, Gen 1
 * nodes (cell -> map id, the unused row, indoor ids sharing their town's cell, cursor connectivity), Gen 2 nodes per region
 * (Johto/Kanto), landmark <-> map (New Bark = 24:4, Pallet = 13:1) and the round trip.
 * Mutants (scratch copies, each must go RED): ladder `<` -> `<=` past the top; a Gen 1 node key + 1; the Gen 2 region filter
 * inverted.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -DPDNA_GBREGION_HOST_TEST -I source tests/host_gbtown_test.c source/gb_shapescan.c source/rom_gbtown.c source/pdna_gbregion.c source/rom_gbmap2.c -o /tmp/hgbtown && /tmp/hgbtown */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_gbtown.h"
#include "rom_gbmap2.h"
#include "pdna_gbregion.h"

#define ROMS PDNA_ROMS "/gb/"
static int g_fail = 0, g_run = 0, g_skip = 0;
#define CHECK(c, ...) do { g_run++; if (!(c)) { g_fail++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { uint8_t* d; uint32_t n; } Rom;
static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Rom* r = ctx;
  if (off > r->n || len > r->n - off) return false;
  memcpy(dst, r->d + off, len);
  return true;
}
static bool load(const char* name, Rom* r) {
  char p[256]; snprintf(p, sizeof p, ROMS "%s", name);
  FILE* f = fopen(p, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  r->d = malloc((size_t)n); r->n = (uint32_t)n;
  if (!r->d || fread(r->d, 1, (size_t)n, f) != (size_t)n) { fclose(f); return false; }
  fclose(f);
  return true;
}

typedef struct { const char* rom; uint8_t gen; uint32_t a, b, c, d, e; } Want;   /* gen 1: ext, int, rle, tiles, name(Pallet); gen 2: lm, johto, kanto, gfx, name(NewBark) */
static const Want W[4] = {
  { "Red.gb",      1, 0x71313, 0x71382, 0x71100, 0x125a8, 0x71473 },
  { "Yellow.gb",   1, 0x7139c, 0x7140b, 0x7118a, 0x11138, 0x71500 },
  { "Gold.gbc",    2, 0x92382, 0x91f52, 0x920bb, 0xf8c92, 0x924fe },
  { "Crystal.gbc", 2, 0x1ca8c3, 0x91fff, 0x92168, 0xf8ba0, 0x1caa43 },
};

static void gen1(const Want* w, const Rom* r, const RomGbTown* t) {
  CHECK(t->ext_off == w->a && t->int_off == w->b && t->rle_off == w->c && t->tiles_off == w->d,
        "%s: tables at %x/%x/%x/%x, want %x/%x/%x/%x", w->rom, t->ext_off, t->int_off, t->rle_off, t->tiles_off, w->a, w->b, w->c, w->d);
  uint8_t x, y; uint16_t np;
  CHECK(rgt1_entry(t, 0, &x, &y, &np) && x == 2 && y == 11, "%s: Pallet Town cell (%u,%u)", w->rom, x, y);
  CHECK(rgt1_entry(t, 12, &x, &y, &np) && x == 2 && y == 10, "%s: Route 1 cell (%u,%u)", w->rom, x, y);
  CHECK(rgt1_entry(t, 36, &x, &y, &np) && x == 11 && y == 0, "%s: Route 25 cell (%u,%u)", w->rom, x, y);
  CHECK(rgt1_entry(t, 37, &x, &y, &np) && x == 2 && y == 11, "%s: first indoor id resolves to Pallet's cell (%u,%u)", w->rom, x, y);
  for (uint32_t i = 0; i + 1u < t->int_n; i++) {                              /* every group ceiling: id = ceiling-1 is this row, id = ceiling the next */
    const uint8_t* row = r->d + t->int_off + i * 4u;
    uint8_t c = row[0];
    if (c == 0xFFu || c == 0u) break;
    CHECK(rgt1_entry(t, (uint8_t)(c - 1u), &x, &y, &np) && x == (row[1] & 15u) && y == (row[1] >> 4), "%s: id below ceiling %u is its own row", w->rom, c);
    CHECK(rgt1_entry(t, c, &x, &y, &np) && x == (row[5] & 15u) && y == (row[5] >> 4), "%s: id equal to ceiling %u is the next row", w->rom, c);
  }
  uint32_t ok_ids = 0;
  for (uint32_t id = 0; id < 0xF0u; id++) if (rgt1_entry(t, (uint8_t)id, &x, &y, &np) && x < 16 && y < 16) ok_ids++;
  CHECK(ok_ids >= 0xE0u, "%s: %u of the first 240 map ids resolve to a cell", w->rom, ok_ids);
  uint8_t cells[RGT1_MAP_CELLS];
  CHECK(rgt1_map(t, cells), "%s: the RLE map decodes to 360 cells", w->rom);
  uint32_t mx = 0; for (uint32_t i = 0; i < RGT1_MAP_CELLS; i++) if (cells[i] > mx) mx = cells[i];
  CHECK(mx <= 15u && cells[0] == 7u && cells[14] == 7u, "%s: cells are tiles 0..15 (max %u, first %u)", w->rom, mx, cells[0]);
  CHECK(memcmp(r->d + w->d, r->d + t->tiles_off, RGT1_TILES_BYTES) == 0, "%s: tile block", w->rom);
  uint8_t nm[24]; uint8_t n = 0;
  CHECK(rgt1_entry(t, 0, &x, &y, &np) && (n = rgt_name_raw(t, np, nm, sizeof nm)) > 4u && nm[0] == 0x8Fu && nm[n] == 0x50u
        && memcmp(r->d + w->e, nm, n) == 0, "%s: Pallet Town's name reads back (len %u, first %02x)", w->rom, n, nm[0]);
}

static void gen2(const Want* w, const Rom* r, const RomGbTown* t) {
  CHECK(t->lm_off == w->a && t->map_off[0] == w->b && t->map_off[1] == w->c && t->gfx_off == w->d,
        "%s: tables at %x/%x/%x/%x, want %x/%x/%x/%x", w->rom, t->lm_off, t->map_off[0], t->map_off[1], t->gfx_off, w->a, w->b, w->c, w->d);
  int16_t px, py; uint16_t np;
  const uint8_t kf = (w->a == 0x92382u) ? 46u : 47u;   /* Gold/Silver have one Johto landmark fewer: Kanto starts a row lower */
  CHECK(rgt2_landmark(t, 0, &px, &py, &np) && px == -8 && py == -16, "%s: row 0 (%d,%d)", w->rom, px, py);
  CHECK(rgt2_landmark(t, 1, &px, &py, &np) && px == 140 && py == 100, "%s: New Bark Town (%d,%d)", w->rom, px, py);
  CHECK(rgt2_landmark(t, kf, &px, &py, &np) && px == 52 && py == 108, "%s: Pallet Town (%d,%d) at the located first Kanto row", w->rom, px, py);
  CHECK(!rgt2_landmark(t, 96, &px, &py, &np), "%s: row 96 refused", w->rom);
  CHECK(t->kanto_first == kf, "%s: Kanto's first row located by name = %u (got %u)", w->rom, kf, t->kanto_first);
  CHECK(rgt2_region_of(t, 0) == 0 && rgt2_region_of(t, 1) == 0 && rgt2_region_of(t, kf - 1u) == 0 && rgt2_region_of(t, kf) == 1 &&
        rgt2_region_of(t, kf + 47u) == 1 && rgt2_region_of(t, kf + 48u) == 0 && rgt2_region_of(NULL, kf) == 0, "%s: region split at %u", w->rom, kf);
  uint8_t m[RGT2_MAP_CELLS];
  CHECK(rgt2_map(t, 0, m) && memcmp(m, r->d + w->b, RGT2_MAP_CELLS) == 0 && r->d[w->b + RGT2_MAP_CELLS] == 0xFF, "%s: Johto map", w->rom);
  CHECK(rgt2_map(t, 1, m) && memcmp(m, r->d + w->c, RGT2_MAP_CELLS) == 0 && r->d[w->c + RGT2_MAP_CELLS] == 0xFF, "%s: Kanto map", w->rom);
  CHECK(!rgt2_map(t, 2, m), "%s: region 2 refused", w->rom);
  uint8_t nm[24]; uint8_t n = 0;
  CHECK(rgt2_landmark(t, 1, &px, &py, &np) && (n = rgt_name_raw(t, np, nm, sizeof nm)) > 4u && nm[0] == 0x8Du && nm[n] == 0x50u
        && memcmp(r->d + w->e, nm, n) == 0, "%s: New Bark Town's name reads back (len %u)", w->rom, n);
}

static void negatives(const Want* w, Rom* r) {
  uint8_t sc[RGT_SCRATCH_MIN]; RomGbTown t;
  uint32_t a = w->a;
  CHECK(!rgt_open(&t, rd, r, r->n, w->gen, sc, RGT_SCRATCH_MIN - 1u) && t.gen == 0 && t.ext_off == 0 && t.lm_off == 0, "%s: short scratch refused", w->rom);
  CHECK(!rgt_open(&t, rd, r, r->n, 3, sc, sizeof sc), "%s: gen 3 refused", w->rom);
  uint8_t save[8]; memcpy(save, r->d + a, 8);
  r->d[a + (w->gen == 1 ? 2 : 3)] = 0x10;                                   /* the first row's name pointer leaves the bank window */
  CHECK(!rgt_open(&t, rd, r, r->n, w->gen, sc, sizeof sc) && t.gen == 0, "%s: a corrupted anchor fails closed", w->rom);
  memcpy(r->d + a, save, 8);
  /* a forged second copy of the first table in the zeroed tail of the image */
  uint32_t span = w->gen == 1 ? 111u + 80u * 4u + 1u : 96u * 4u;
  uint32_t dst = r->n - span - 64u;
  uint8_t* backup = malloc(span);
  memcpy(backup, r->d + dst, span); memcpy(r->d + dst, r->d + a, span);
  CHECK(!rgt_open(&t, rd, r, r->n, w->gen, sc, sizeof sc) && t.gen == 0, "%s: a second anchor makes it ambiguous, so it refuses", w->rom);
  memcpy(r->d + dst, backup, span);
  if (w->gen == 1) {                                                         /* a look-alike whose names spread over more than 2 KB is no anchor */
    memcpy(r->d + dst, r->d + a, span);
    uint16_t p0 = (uint16_t)(r->d[dst + 1] | (r->d[dst + 2] << 8));
    p0 = (uint16_t)(p0 + 0x1800u < 0x8000u ? p0 + 0x1800u : p0 - 0x1800u);
    r->d[dst + 1] = (uint8_t)p0; r->d[dst + 2] = (uint8_t)(p0 >> 8);
    CHECK(rgt_open(&t, rd, r, r->n, 1, sc, sizeof sc) && t.ext_off == a, "%s: a wide-spread look-alike is not a second anchor", w->rom);
    memcpy(r->d + dst, backup, span);
  }
  free(backup);
  CHECK(rgt_open(&t, rd, r, r->n, w->gen, sc, sizeof sc), "%s: restored image opens again", w->rom);
}

/* ------------------------------------------------------------------ P472-Z1-C: the region view's pure half */
static void ladder(void) {
  CHECK(GBRGN_LEVEL_REGION == GBRGN_LEVEL_TILE_TOP + 1u, "the region rung sits directly above the 1/4 rung");
  CHECK(gbrgn_next_level(GBRGN_LEVEL_TILE_TOP, false) == GBRGN_LEVEL_REGION, "L at 1/4 reaches the region rung");
  CHECK(gbrgn_next_level(GBRGN_LEVEL_REGION, false) == GBRGN_LEVEL_REGION, "L at the region rung stays (no rung past the top)");
  CHECK(gbrgn_next_level(200u, false) == GBRGN_LEVEL_REGION, "an out-of-range level clamps to the top");
  CHECK(gbrgn_next_level(GBRGN_LEVEL_REGION, true) == GBRGN_LEVEL_TILE_TOP, "R at the region rung returns to 1/4");
  CHECK(gbrgn_next_level(0u, true) == 0u, "R at 1:1 stays");
}

static unsigned reach(const GbRgnNode* nd, uint8_t n) {
  uint8_t seen[GBRGN_NODES_MAX] = {0}, q[GBRGN_NODES_MAX]; unsigned h = 0, tl = 0, cnt = 0;
  if (!n) return 0;
  seen[0] = 1; q[tl++] = 0; cnt = 1;
  while (h < tl) {
    uint8_t c = q[h++];
    for (uint8_t d = 0; d < 4; d++) { uint8_t nx = gbrgn_step(nd, n, c, d); if (!seen[nx]) { seen[nx] = 1; q[tl++] = nx; cnt++; } }
  }
  return cnt;
}

static void region1(const Want* w, const RomGbTown* t) {
  GbRgnNode nd[GBRGN_NODES_MAX]; uint8_t n = gbrgn1_nodes(t, nd, GBRGN_NODES_MAX), i0 = 255, i37 = 255, i12 = 255;
  CHECK(n >= 30u && n <= 60u, "%s: %u Gen 1 places", w->rom, n);
  for (uint8_t a = 0; a < n; a++) {
    CHECK(nd[a].key != 11u, "%s: the unused row 11 is not a place", w->rom);
    for (uint8_t b = (uint8_t)(a + 1u); b < n; b++) CHECK(nd[a].cx != nd[b].cx || nd[a].cy != nd[b].cy, "%s: two places share cell (%u,%u)", w->rom, nd[a].cx, nd[a].cy);
    uint8_t idx = 255;
    CHECK(gbrgn1_node_of_map(t, nd, n, nd[a].key, &idx) && idx == a, "%s: place %u (map %u) maps back to itself (got %u)", w->rom, a, nd[a].key, idx);
  }
  CHECK(gbrgn1_node_of_map(t, nd, n, 0, &i0) && nd[i0].key == 0 && nd[i0].cx == 4 && nd[i0].cy == 12, "%s: Pallet Town = cell (4,12)", w->rom);
  CHECK(gbrgn1_node_of_map(t, nd, n, 37, &i37) && i37 == i0, "%s: the first indoor map (37) lands on Pallet's place", w->rom);
  CHECK(gbrgn1_node_of_map(t, nd, n, 12, &i12) && nd[i12].key == 12 && nd[i12].cx == 4 && nd[i12].cy == 11, "%s: Route 1 = cell (4,11), jump key 12", w->rom);
  uint8_t dummy;
  CHECK(!gbrgn1_node_of_map(t, nd, n, 11, &dummy) || nd[dummy].key != 11, "%s: map id 11 never yields a place keyed 11", w->rom);
  CHECK(reach(nd, n) == n, "%s: the cursor reaches %u of %u places by D-pad steps", w->rom, reach(nd, n), n);
  CHECK(nd[gbrgn_step(nd, n, i0, GBRGN_DIR_DOWN)].cy > nd[i0].cy, "%s: DOWN from Pallet goes south", w->rom);
  CHECK(nd[gbrgn_step(nd, n, i0, GBRGN_DIR_UP)].key == 12, "%s: UP from Pallet goes to Route 1", w->rom);
}

static void region2(const Want* w, const Rom* r, const RomGbTown* t) {
  static uint8_t scr[ROM_GBMAP2_SCRATCH_MIN]; RomGbMap2 g;
  GbRgnNode j[GBRGN_NODES_MAX], k[GBRGN_NODES_MAX];
  uint8_t nj = gbrgn2_nodes(t, 0, j, GBRGN_NODES_MAX), nk = gbrgn2_nodes(t, 1, k, GBRGN_NODES_MAX);
  CHECK(nj >= 30u && nk >= 20u, "%s: Johto %u places, Kanto %u places", w->rom, nj, nk);
  CHECK(gbrgn2_nodes(t, 2, j, GBRGN_NODES_MAX) == 0, "%s: region 2 has no places", w->rom);
  nj = gbrgn2_nodes(t, 0, j, GBRGN_NODES_MAX);
  const uint8_t pal = (w->a == 0x92382u) ? 46u : 47u;   /* Gold/Silver have one Johto landmark fewer: Kanto starts a row lower */
  int has_nb = 0, has_pal = 0;
  for (uint8_t a = 0; a < nj; a++) { CHECK(j[a].key >= 1 && j[a].key < pal, "%s: Johto place row %u is a Johto row", w->rom, j[a].key); if (j[a].key == 1) has_nb = 1; if (j[a].key == pal) has_pal = 1; }
  CHECK(has_nb && !has_pal, "%s: Johto lists New Bark Town, not Pallet Town", w->rom);
  has_nb = has_pal = 0;
  for (uint8_t a = 0; a < nk; a++) { CHECK(k[a].key >= pal, "%s: Kanto place row %u is a Kanto row", w->rom, k[a].key); if (k[a].key == 1) has_nb = 1; if (k[a].key == pal) has_pal = 1; }
  CHECK(has_pal && !has_nb, "%s: Kanto lists Pallet Town, not New Bark Town", w->rom);
  CHECK(gbrgn2_region_of(t, pal - 1u) == 0 && gbrgn2_region_of(t, pal) == 1, "%s: the Johto/Kanto split is at row %u", w->rom, pal);
  CHECK(reach(j, nj) == nj && reach(k, nk) == nk, "%s: the cursor reaches every place (%u/%u, %u/%u)", w->rom, reach(j, nj), nj, reach(k, nk), nk);
  if (!rgm2_open(&g, rd, (void*)r, r->n, scr, sizeof scr)) { CHECK(0, "%s: rgm2_open", w->rom); return; }
  uint8_t lm = 0, grp = 0, num = 0;
  CHECK(gbrgn2_map_of_landmark(&g, 1, &grp, &num) && grp == 24 && num == 4, "%s: New Bark Town opens map 24:4 (got %u:%u)", w->rom, grp, num);
  CHECK(gbrgn2_landmark_of_map(&g, 24, 4, &lm) && lm == 1, "%s: map 24:4 is landmark 1 (got %u)", w->rom, lm);
  CHECK(gbrgn2_map_of_landmark(&g, pal, &grp, &num) && grp == 13 && num == 2, "%s: Pallet Town opens map 13:2 (got %u:%u)", w->rom, grp, num);
  CHECK(gbrgn2_landmark_of_map(&g, 13, 2, &lm) && lm == pal, "%s: map 13:2 is landmark %u (got %u)", w->rom, pal, lm);
  CHECK(!gbrgn2_landmark_of_map(&g, 99, 99, &lm), "%s: a map that does not exist has no landmark", w->rom);
  unsigned bad = 0, total = 0;
  for (uint8_t reg = 0; reg < 2; reg++) {
    GbRgnNode* nd = reg ? k : j; uint8_t n = reg ? nk : nj;
    for (uint8_t a = 0; a < n; a++) {
      total++;
      if (!gbrgn2_map_of_landmark(&g, nd[a].key, &grp, &num) || !gbrgn2_landmark_of_map(&g, grp, num, &lm) || lm != nd[a].key) bad++;
    }
  }
  CHECK(bad <= 4u, "%s: %u of %u places fail the landmark -> map -> landmark round trip", w->rom, bad, total);
}

int main(void) {
  ladder();
  for (int i = 0; i < 4; i++) {
    Rom r;
    if (!load(W[i].rom, &r)) { printf("  [%s] not in the corpus: skipped\n", W[i].rom); g_skip++; continue; }
    uint8_t sc[RGT_SCRATCH_MIN]; RomGbTown t;
    CHECK(rgt_open(&t, rd, &r, r.n, W[i].gen, sc, sizeof sc), "%s: rgt_open", W[i].rom);
    if (t.gen == W[i].gen) { if (W[i].gen == 1) { gen1(&W[i], &r, &t); region1(&W[i], &t); } else { gen2(&W[i], &r, &t); region2(&W[i], &r, &t); } }
    negatives(&W[i], &r);
    printf("  [%s] located and checked\n", W[i].rom);
    free(r.d);
  }
  printf("host_gbtown_test: %d checks, %d failed, %d rom(s) skipped\n", g_run, g_fail, g_skip);
  return g_fail ? 1 : 0;
}

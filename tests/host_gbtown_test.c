/* Host test for P472-Z1-B step 2: the Game Boy Town Map data located by shape (source/rom_gbtown.c) on the corpus ROMs.
 * Oracle: file offsets computed from the decomps' own .sym files (bank * 0x4000 + address - 0x4000), pinned here as constants,
 * checked independently of the locator by reading the ROM bytes at them. Covers Red, Yellow (Gen 1) and Gold, Crystal (Gen 2):
 *   - every table is found at the oracle offset, exactly once;
 *   - Gen 1: map id -> cell (external rows, internal group rows, the first indoor id), the RLE map fills 360 cells with tiles
 *     0..15, the tile block equals the ROM bytes at the oracle offset, a name reads back as game text;
 *   - Gen 2: landmark rows (pixel bias removed), the Johto/Kanto split, both 360-cell maps, the TownMapGFX offset, a name;
 *   - fail-closed: a forged second anchor, a corrupted anchor and a short scratch each make rgt_open refuse.
 * Mutant (scratch copy): landmark row size 4 -> 5 must go RED.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbtown_test.c source/rom_gbtown.c -o /tmp/hgbtown && /tmp/hgbtown */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_gbtown.h"

#define ROMS "/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms/gb/"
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
  CHECK(rgt2_landmark(t, 0, &px, &py, &np) && px == -8 && py == -16, "%s: row 0 (%d,%d)", w->rom, px, py);
  CHECK(rgt2_landmark(t, 1, &px, &py, &np) && px == 140 && py == 100, "%s: New Bark Town (%d,%d)", w->rom, px, py);
  CHECK(rgt2_landmark(t, 47, &px, &py, &np) && px == 52 && py == (w->a == 0x92382u ? 92 : 108), "%s: Pallet Town (%d,%d)", w->rom, px, py);   /* Gold draws Kanto 16 px higher */
  CHECK(!rgt2_landmark(t, 96, &px, &py, &np), "%s: row 96 refused", w->rom);
  CHECK(rgt2_region_of(0) == 0 && rgt2_region_of(1) == 0 && rgt2_region_of(46) == 0 && rgt2_region_of(47) == 1 &&
        rgt2_region_of(94) == 1 && rgt2_region_of(95) == 0, "%s: region split", w->rom);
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

int main(void) {
  for (int i = 0; i < 4; i++) {
    Rom r;
    if (!load(W[i].rom, &r)) { printf("  [%s] not in the corpus: skipped\n", W[i].rom); g_skip++; continue; }
    uint8_t sc[RGT_SCRATCH_MIN]; RomGbTown t;
    CHECK(rgt_open(&t, rd, &r, r.n, W[i].gen, sc, sizeof sc), "%s: rgt_open", W[i].rom);
    if (t.gen == W[i].gen) { if (W[i].gen == 1) gen1(&W[i], &r, &t); else gen2(&W[i], &r, &t); }
    negatives(&W[i], &r);
    printf("  [%s] located and checked\n", W[i].rom);
    free(r.d);
  }
  printf("host_gbtown_test: %d checks, %d failed, %d rom(s) skipped\n", g_run, g_fail, g_skip);
  return g_fail ? 1 : 0;
}

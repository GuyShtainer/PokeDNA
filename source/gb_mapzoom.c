/* P472-Z1-A: see gb_mapzoom.h. Pure C (stdint/stdbool only). */
#include "gb_mapzoom.h"

#include <stddef.h>

uint8_t gbmz_per_block(uint8_t level) { return level == 1u ? 4u : (level == 2u ? 1u : 0u); }

uint16_t gbmz_tile_index(uint8_t level, uint16_t block, uint8_t q) {
  uint8_t n = gbmz_per_block(level);
  if (n == 0u || block >= GBMZ_MAX_BLOCKS || q >= n) return 0xFFFFu;
  return (uint16_t)(block * n + q);
}

/* The pinned pixel rule: most frequent colour index, a tie to the higher index. */
static uint8_t gbmz_pick_pixel(const uint8_t count[4]) {
  uint8_t best = 0u;
  for (uint8_t i = 1u; i < 4u; i++)
    if (count[i] >= count[best]) best = i;   /* >= : the later (higher) index wins a tie */
  return best;
}

/* The pinned palette rule: most frequent slot, a tie to the lower slot. */
static uint8_t gbmz_pick_slot(const uint8_t count[8]) {
  uint8_t best = 0u;
  for (uint8_t i = 1u; i < 8u; i++)
    if (count[i] > count[best]) best = i;    /* > : the earlier (lower) slot wins a tie */
  return best;
}

/* Add the colour indexes of the g pixels of row `row` (0..7) of tile `t`, starting at column `col0`, to count[]. */
static void gbmz_count_row(const uint8_t* t, int row, int col0, int g, uint8_t count[4]) {
  uint8_t lo = 0u, hi = 0u;
  if (t) { lo = t[row * 2]; hi = t[row * 2 + 1]; }
  for (int i = 0; i < g; i++) {
    int b = 7 - (col0 + i);
    uint8_t idx = (uint8_t)(((lo >> b) & 1u) | (((hi >> b) & 1u) << 1));
    count[idx]++;
  }
}

/* One output pixel: the g x g source pixels whose block-pixel origin is (x0, y0) (a block is 32 x 32 pixels). */
static uint8_t gbmz_pixel(const uint8_t* const src[16], int x0, int y0, int g) {
  uint8_t count[4] = { 0u, 0u, 0u, 0u };
  for (int dy = 0; dy < g; dy++) {
    int y = y0 + dy, x = x0;
    /* g divides 8, so the g pixels of a row never straddle two tiles. */
    gbmz_count_row(src[(y >> 3) * 4 + (x >> 3)], y & 7, x & 7, g, count);
  }
  return gbmz_pick_pixel(count);
}

bool gbmz_reduce(const uint8_t* const src[16], const uint8_t slot[16], uint8_t level,
                 uint8_t* out_tiles, uint8_t* out_slot) {
  uint8_t n = gbmz_per_block(level);
  if (!src || !slot || !out_tiles || !out_slot || n == 0u) return false;
  int g = (level == 1u) ? 2 : 4;             /* source pixels per output pixel, per axis */
  int side = (level == 1u) ? 2 : 1;          /* output tiles per block row */
  int span = 4 / side;                       /* source tiles an output tile covers, per axis */
  for (int q = 0; q < (int)n; q++) {
    int ox = q % side, oy = q / side;
    uint8_t* o = out_tiles + q * 16;
    for (int row = 0; row < 8; row++) {
      uint8_t lo = 0u, hi = 0u;
      for (int px = 0; px < 8; px++) {
        uint8_t v = gbmz_pixel(src, (ox * 8 + px) * g, (oy * 8 + row) * g, g);
        lo = (uint8_t)(lo | ((v & 1u) << (7 - px)));
        hi = (uint8_t)(hi | (((v >> 1) & 1u) << (7 - px)));
      }
      o[row * 2] = lo; o[row * 2 + 1] = hi;
    }
    uint8_t sc[8] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };
    for (int ty = 0; ty < span; ty++)
      for (int tx = 0; tx < span; tx++)
        sc[slot[(oy * span + ty) * 4 + (ox * span + tx)] & 7u]++;
    out_slot[q] = gbmz_pick_slot(sc);
  }
  return true;
}

void gbmz_cache_reset(GbMzCache* c, uint8_t* tiles, uint8_t* slot, uint8_t level) {
  if (!c) return;
  c->tiles = tiles; c->slot = slot; c->level = level;
  for (unsigned i = 0; i < sizeof c->built; i++) c->built[i] = 0u;
}

bool gbmz_cache_has(const GbMzCache* c, uint8_t level, uint16_t block) {
  if (!c || level != c->level || block >= GBMZ_MAX_BLOCKS) return false;
  return ((c->built[block >> 3] >> (block & 7u)) & 1u) != 0u;
}

bool gbmz_cache_build(GbMzCache* c, uint8_t level, uint16_t block, const uint8_t* const src[16], const uint8_t slot[16]) {
  if (!c || !c->tiles || !c->slot || level != c->level) return false;
  uint16_t first = gbmz_tile_index(level, block, 0u);
  if (first == 0xFFFFu) return false;
  if (!gbmz_reduce(src, slot, level, c->tiles + (uint32_t)first * 16u, c->slot + first)) return false;
  c->built[block >> 3] = (uint8_t)(c->built[block >> 3] | (1u << (block & 7u)));
  return true;
}

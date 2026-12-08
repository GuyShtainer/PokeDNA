/* Host test for P472-Z1-A: the pure downsample behind the GB map zoom-out levels (source/gb_mapzoom.c).
 * Pins the one rule (majority colour per pixel group, a tie to the higher index; palette = majority slot, a tie to
 * the lower), the 2 x 2 / 1 tile output shapes, NULL tiles, the (level, block) cache key, and a brute-force oracle
 * written independently of the shipped loops. Mutants (scratch copies): top-left pixel instead of the rule, tie to
 * the lower index, cache key ignoring the level -> each must go RED.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbmapzoom_test.c source/gb_mapzoom.c -o /tmp/hgbmz && /tmp/hgbmz
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "gb_mapzoom.h"

static int g_fail = 0, g_check = 0;
static void chk(const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL %s\n", what); g_fail++; }
}

static void put(uint8_t* t, int x, int y, uint8_t v) {   /* set pixel (x,y) of a 2bpp tile */
  uint8_t m = (uint8_t)(0x80u >> x);
  t[y * 2] = (uint8_t)((t[y * 2] & ~m) | ((v & 1u) ? m : 0));
  t[y * 2 + 1] = (uint8_t)((t[y * 2 + 1] & ~m) | ((v & 2u) ? m : 0));
}
static uint8_t get(const uint8_t* t, int x, int y) {
  int b = 7 - x;
  return (uint8_t)(((t[y * 2] >> b) & 1u) | (((t[y * 2 + 1] >> b) & 1u) << 1));
}
static void fill(uint8_t* t, uint8_t v) { for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) put(t, x, y, v); }

static uint32_t rng = 12345u;
static uint8_t rnd(void) { rng = rng * 1664525u + 1013904223u; return (uint8_t)(rng >> 24); }

/* The oracle: block-pixel (x,y) of the 32 x 32 block, straight from the 16 tiles. */
static uint8_t bpix(uint8_t tiles[16][16], int x, int y) { return get(tiles[(y >> 3) * 4 + (x >> 3)], x & 7, y & 7); }

static uint8_t oracle_pixel(uint8_t tiles[16][16], int x0, int y0, int g) {
  int n[4] = { 0, 0, 0, 0 };
  for (int dy = 0; dy < g; dy++) for (int dx = 0; dx < g; dx++) n[bpix(tiles, x0 + dx, y0 + dy)]++;
  int best = 3;                                   /* scan from the top: strictly greater replaces, so a tie keeps the higher */
  for (int i = 2; i >= 0; i--) if (n[i] > n[best]) best = i;
  return (uint8_t)best;
}

static bool run_reduce(uint8_t tiles[16][16], const uint8_t slot[16], uint8_t level, uint8_t* out, uint8_t* oslot) {
  const uint8_t* src[16];
  for (int i = 0; i < 16; i++) src[i] = tiles[i];
  return gbmz_reduce(src, slot, level, out, oslot);
}

int main(void) {
  uint8_t slot0[16] = { 0 };
  uint8_t out[64], os[4];

  /* shapes and index maths */
  chk("per_block L1=4 L2=1 other=0", gbmz_per_block(1) == 4 && gbmz_per_block(2) == 1 && gbmz_per_block(0) == 0 && gbmz_per_block(3) == 0);
  chk("tile_index L1 block 5 q 3 = 23", gbmz_tile_index(1, 5, 3) == 23);
  chk("tile_index L2 block 127 = 127", gbmz_tile_index(2, 127, 0) == 127);
  chk("tile_index max L1 = 511", gbmz_tile_index(1, 127, 3) == 511);
  chk("tile_index invalid refused", gbmz_tile_index(0, 0, 0) == 0xFFFF && gbmz_tile_index(1, 128, 0) == 0xFFFF && gbmz_tile_index(1, 0, 4) == 0xFFFF && gbmz_tile_index(2, 0, 1) == 0xFFFF);

  /* a solid block stays solid */
  uint8_t T[16][16];
  for (int i = 0; i < 16; i++) fill(T[i], 2);
  chk("solid L1 ok", run_reduce(T, slot0, 1, out, os));
  int solid = 1; for (int q = 0; q < 4; q++) for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) solid &= get(out + q * 16, x, y) == 2;
  chk("solid L1 stays idx 2 everywhere", solid);
  chk("solid L2 ok", run_reduce(T, slot0, 2, out, os));
  solid = 1; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) solid &= get(out, x, y) == 2;
  chk("solid L2 stays idx 2 everywhere", solid);

  /* quadrant placement: only source tile 0 (top-left) is idx 3 -> at L1 the TL output tile's top-left 4 x 4 pixels */
  memset(T, 0, sizeof T); fill(T[0], 3);
  run_reduce(T, slot0, 1, out, os);
  int ok = 1;
  for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) ok &= get(out, x, y) == ((x < 4 && y < 4) ? 3 : 0);
  chk("L1 TL tile: tile0 lands in its top-left 4x4", ok);
  ok = 1; for (int q = 1; q < 4; q++) for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) ok &= get(out + q * 16, x, y) == 0;
  chk("L1 other output tiles stay 0", ok);
  run_reduce(T, slot0, 2, out, os);
  ok = 1; for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) ok &= get(out, x, y) == ((x < 2 && y < 2) ? 3 : 0);
  chk("L2: tile0 lands in the 2x2 top-left pixels", ok);

  /* the rule: a 2x2 group (1,2 / 2,2) -> 2 (the top-left pixel says 1: the mutant answer) */
  memset(T, 0, sizeof T);
  put(T[0], 0, 0, 1); put(T[0], 1, 0, 2); put(T[0], 0, 1, 2); put(T[0], 1, 1, 2);
  run_reduce(T, slot0, 1, out, os);
  chk("L1 majority beats the top-left pixel", get(out, 0, 0) == 2);
  /* a tie 2x2 group (1,3 / 3,1) -> 3, the higher index (top-left says 1) */
  put(T[0], 2, 0, 1); put(T[0], 3, 0, 3); put(T[0], 2, 1, 3); put(T[0], 3, 1, 1);
  run_reduce(T, slot0, 1, out, os);
  chk("L1 tie goes to the higher index", get(out, 1, 0) == 3);
  /* tie with 0: (0,0 / 1,1) -> 1 */
  put(T[0], 4, 0, 0); put(T[0], 5, 0, 0); put(T[0], 4, 1, 1); put(T[0], 5, 1, 1);
  run_reduce(T, slot0, 1, out, os);
  chk("L1 0-vs-1 tie goes to 1", get(out, 2, 0) == 1);

  /* L2 4x4 group: 6 x idx1, 5 x idx2, 5 x idx0 in the top-left 4x4 pixels -> 1 (top-left pixel is idx 2) */
  memset(T, 0, sizeof T);
  { int k = 0; for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++, k++) put(T[0], x, y, (uint8_t)(k == 0 ? 2 : (k < 7 ? 1 : (k < 11 ? 2 : 0)))); }
  /* k=0 ->2 ; 1..6 ->1 (6) ; 7..10 ->2 (4) ; 11..15 ->0 (5): 1:6  2:5  0:5 -> 1 */
  run_reduce(T, slot0, 2, out, os);
  chk("L2 4x4 majority (6 of 16) wins over the top-left", get(out, 0, 0) == 1);

  /* NULL tile reads as 0 */
  { const uint8_t* src[16]; for (int i = 0; i < 16; i++) src[i] = 0;
    memset(out, 0xAA, sizeof out);
    chk("NULL tiles reduce", gbmz_reduce(src, slot0, 2, out, os));
    ok = 1; for (int i = 0; i < 16; i++) ok &= out[i] == 0;
    chk("NULL tiles read as colour 0", ok); }

  /* palette slot: majority, tie to the lower */
  memset(T, 0, sizeof T);
  { uint8_t sl[16] = { 5, 5, 3, 3,  5, 2, 3, 3,  1, 1, 7, 7,  1, 1, 7, 7 };
    run_reduce(T, sl, 1, out, os);
    chk("L1 slot TL majority 5 (5,5,5,2)", os[0] == 5);
    chk("L1 slot TR all 3", os[1] == 3);
    chk("L1 slot BL all 1", os[2] == 1);
    chk("L1 slot BR all 7", os[3] == 7);
    uint8_t tie[16] = { 4, 6, 3, 3,  6, 4, 3, 3,  1, 1, 7, 7,  1, 1, 7, 7 };
    run_reduce(T, tie, 1, out, os);
    chk("L1 slot tie (4,6,6,4) goes to the lower, 4", os[0] == 4);
    uint8_t mix[16] = { 2, 2, 2, 2,  2, 2, 2, 2,  6, 6, 6, 6,  6, 6, 6, 6 };
    run_reduce(T, mix, 2, out, os);
    chk("L2 slot tie 8 v 8 goes to the lower, 2", os[0] == 2);
    uint8_t maj[16] = { 6, 6, 6, 6,  6, 6, 6, 6,  6, 2, 2, 2,  2, 2, 2, 2 };
    run_reduce(T, maj, 2, out, os);
    chk("L2 slot majority 9 v 7 is 6", os[0] == 6); }

  /* refusals */
  { const uint8_t* src[16]; for (int i = 0; i < 16; i++) src[i] = T[i];
    chk("level 0 refused", !gbmz_reduce(src, slot0, 0, out, os));
    chk("level 3 refused", !gbmz_reduce(src, slot0, 3, out, os));
    chk("NULL out refused", !gbmz_reduce(src, slot0, 1, 0, os)); }

  /* brute force against the independent oracle: 200 random blocks, both levels, every output pixel */
  { int bad = 0;
    for (int n = 0; n < 200; n++) {
      uint8_t R[16][16]; for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) R[i][j] = rnd();
      uint8_t sl[16]; for (int i = 0; i < 16; i++) sl[i] = (uint8_t)(rnd() & 7u);
      for (uint8_t lv = 1; lv <= 2; lv++) {
        int g = lv == 1 ? 2 : 4, side = lv == 1 ? 2 : 1;
        run_reduce(R, sl, lv, out, os);
        for (int q = 0; q < gbmz_per_block(lv); q++)
          for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
            if (get(out + q * 16, x, y) != oracle_pixel(R, ((q % side) * 8 + x) * g, ((q / side) * 8 + y) * g, g)) bad++;
      }
    }
    chk("200 random blocks x 2 levels match the oracle pixel for pixel", bad == 0);
    if (bad) printf("     %d pixels differ\n", bad); }

  /* the cache key is (level, block) */
  { static uint8_t tb[GBMZ_TILES_BYTES], sb[GBMZ_SLOT_BYTES];
    GbMzCache c; gbmz_cache_reset(&c, tb, sb, 1);
    const uint8_t* src[16]; uint8_t sl[16] = { 0 };
    memset(T, 0, sizeof T); fill(T[0], 3);
    for (int i = 0; i < 16; i++) src[i] = T[i];
    chk("fresh cache has nothing", !gbmz_cache_has(&c, 1, 5));
    chk("build L1 block 5", gbmz_cache_build(&c, 1, 5, src, sl));
    chk("has (1,5)", gbmz_cache_has(&c, 1, 5));
    chk("does NOT have (2,5): another level never hits", !gbmz_cache_has(&c, 2, 5));
    chk("does not have (1,6)", !gbmz_cache_has(&c, 1, 6));
    chk("build at a level the cache is not at is refused", !gbmz_cache_build(&c, 2, 5, src, sl));
    chk("tile 5*4 holds the reduced TL tile", get(tb + 20 * 16, 0, 0) == 3 && get(tb + 20 * 16, 7, 7) == 0);
    gbmz_cache_reset(&c, tb, sb, 2);
    chk("a level change empties the cache", !gbmz_cache_has(&c, 2, 5) && !gbmz_cache_has(&c, 1, 5));
    chk("build L2 block 5 (tile 5)", gbmz_cache_build(&c, 2, 5, src, sl) && gbmz_cache_has(&c, 2, 5));
    chk("block 128 refused", !gbmz_cache_build(&c, 2, 128, src, sl) && !gbmz_cache_has(&c, 2, 128)); }

  printf("host_gbmapzoom_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

/* Host oracle test for B568: the one-pass locators against the FROZEN pre-B568 ones (tests/frozen_b568/, our own code at
 * 4fe3d8b0), on the corpus ROMs Red, Yellow, Gold, Crystal (Blue and Silver are not in the corpus: unproven).
 *   - every open of every locator, alone and joined (rom_gbjoin.c): same answer and every field of the result equal, at
 *     three scratch sizes;
 *   - the same after each anchor hit is (a) broken, (b) also copied elsewhere, (c) moved to the last bytes of the ROM.
 * Skips a ROM that is not there.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-variable -I source -I tests tests/host_gbshape_oracle_test.c tests/frozen_b568/old_gbui.c tests/frozen_b568/old_gbmap.c tests/frozen_b568/old_gbmap2.c tests/frozen_b568/old_gbtown.c source/rom_gbui.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/rom_gbjoin.c source/rom_gbplaces.c source/gb_shapescan.c source/gb_sprite_codec.c -o /tmp/hgboracle && /tmp/hgboracle */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_gbui.h"
#include "rom_gbmap.h"
#include "rom_gbmap2.h"
#include "rom_gbtown.h"
#include "rom_gbjoin.h"
#include "frozen_b568/hits.h"

extern __typeof__(rom_gbui_open) old_rom_gbui_open;
extern __typeof__(rgm1_open) old_rgm1_open;
extern __typeof__(rgm1x_open) old_rgm1x_open;
extern __typeof__(rgm2_open) old_rgm2_open;
extern __typeof__(rgm2_colour_open) old_rgm2_colour_open;
extern __typeof__(rgt_open) old_rgt_open;

#define ROMS PDNA_ROMS "/gb/"
static int g_fail = 0, g_run = 0;
#define CHECK(c, ...) do { g_run++; if (!(c)) { g_fail++; if (g_fail < 30) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } } while (0)

typedef struct { uint8_t* d; uint32_t n; } Rom;
static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Rom* r = ctx;
  if (off > r->n || len > r->n - off) return false;
  memcpy(dst, r->d + off, len);
  return true;
}
static bool load(const char* name, Rom* r) {
  char p[512]; snprintf(p, sizeof p, ROMS "%s", name);
  FILE* f = fopen(p, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  r->d = malloc((size_t)n); r->n = (uint32_t)n;
  if (!r->d || fread(r->d, 1, (size_t)n, f) != (size_t)n) { fclose(f); return false; }
  fclose(f);
  return true;
}

/* How often each open succeeded on the unchanged ROMs: a comparison of two refusals proves nothing on its own. */
static unsigned g_opened[8];
enum { M_UI = 0, M_MAP, M_MAPX, M_MAP2, M_COLOUR, M_TOWN, M_JOIN1, M_JOIN2 };

#define SAME(mod, what, a, ok_a, b, ok_b) do { \
    CHECK((ok_a) == (ok_b), "%s: " what " answers %d, the old one %d", tag, (int)(ok_b), (int)(ok_a)); \
    CHECK(memcmp(&(a), &(b), sizeof(a)) == 0, "%s: " what " fields differ", tag); \
    if (ok_a) g_opened[mod]++; } while (0)

static void cmp_ui(Rom* r, uint32_t sl, const char* tag) {
  static RomGbUi a, b;
  uint8_t* sc = malloc(sl);
  memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
  int oa = old_rom_gbui_open(&a, rd, r, r->n, sc, sl);
  int ob = rom_gbui_open(&b, rd, r, r->n, sc, sl);
  SAME(M_UI, "ui", a, oa, b, ob);
  free(sc);
}
static void cmp_map1(Rom* r, uint32_t sl, const char* tag) {
  static RomGbMap1 a, b;
  static RomGbMap1X xa, xb;
  uint8_t* sc = malloc(sl);
  memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
  bool oa = old_rgm1_open(&a, rd, r, r->n, sc, sl);
  bool ob = rgm1_open(&b, rd, r, r->n, sc, sl);
  SAME(M_MAP, "map1", a, oa, b, ob);
  if (oa && ob) {
    memset(&xa, 0, sizeof xa); memset(&xb, 0, sizeof xb);
    bool o1 = old_rgm1x_open(&xa, &b, sc, sl);
    bool o2 = rgm1x_open(&xb, &b, sc, sl);
    SAME(M_MAPX, "map1x", xa, o1, xb, o2);
  }
  free(sc);
}
static void cmp_map2(Rom* r, uint32_t sl, const char* tag) {
  static RomGbMap2 a, b;
  static RomGbMap2Colour ca, cb;
  uint8_t* sc = malloc(sl);
  memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
  bool oa = old_rgm2_open(&a, rd, r, r->n, sc, sl);
  bool ob = rgm2_open(&b, rd, r, r->n, sc, sl);
  SAME(M_MAP2, "map2", a, oa, b, ob);
  memset(&ca, 0, sizeof ca); memset(&cb, 0, sizeof cb);
  oa = old_rgm2_colour_open(&ca, rd, r, r->n, sc, sl);
  ob = rgm2_colour_open(&cb, rd, r, r->n, sc, sl);
  SAME(M_COLOUR, "colour", ca, oa, cb, ob);
  free(sc);
}
static void cmp_town(Rom* r, uint32_t sl, const char* tag) {
  static RomGbTown a, b;
  uint8_t* sc = malloc(sl);
  for (uint8_t gen = 1; gen <= 2; gen++) {
    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    bool oa = old_rgt_open(&a, rd, r, r->n, gen, sc, sl);
    bool ob = rgt_open(&b, rd, r, r->n, gen, sc, sl);
    SAME(M_TOWN, "town", a, oa, b, ob);
  }
  free(sc);
}

/* The joined opens against the frozen opens one by one: the optional tables as their own open gives them (the Gen-1
 * extras only behind a located map). */
static void cmp_joined(Rom* r, uint32_t sl, const char* tag) {
  static RomGbMap1 a, b;
  static RomGbMap1X xa, xb;
  static RomGbMap2 c, d;
  static RomGbMap2Colour ka, kb;
  static RomGbTown ta, tb;
  uint8_t* sc = malloc(sl);

  memset(&a, 0, sizeof a); memset(&xa, 0, sizeof xa); memset(&ta, 0, sizeof ta);
  bool oa = old_rgm1_open(&a, rd, r, r->n, sc, sl);
  bool oxa = oa && old_rgm1x_open(&xa, &a, sc, sl);
  bool ota = old_rgt_open(&ta, rd, r, r->n, 1, sc, sl);
  memset(&b, 0x5A, sizeof b); memset(&xb, 0x5A, sizeof xb); memset(&tb, 0x5A, sizeof tb);
  bool ob = gbj1_open(&b, &xb, &tb, rd, r, r->n, sc, sl, NULL, NULL);
  SAME(M_JOIN1, "joined map1", a, oa, b, ob);
  CHECK(oxa == (xb.ok != 0) && memcmp(&xa, &xb, sizeof xa) == 0, "%s: joined map1x differs (old %d)", tag, (int)oxa);
  CHECK(ota == (tb.gen != 0) && memcmp(&ta, &tb, sizeof ta) == 0, "%s: joined town 1 differs (old %d)", tag, (int)ota);

  memset(&c, 0, sizeof c); memset(&ka, 0, sizeof ka); memset(&ta, 0, sizeof ta);
  oa = old_rgm2_open(&c, rd, r, r->n, sc, sl);
  bool oka = old_rgm2_colour_open(&ka, rd, r, r->n, sc, sl);
  ota = old_rgt_open(&ta, rd, r, r->n, 2, sc, sl);
  memset(&d, 0x5A, sizeof d); memset(&kb, 0x5A, sizeof kb); memset(&tb, 0x5A, sizeof tb);
  ob = gbj2_open(&d, &kb, &tb, rd, r, r->n, sc, sl, NULL, NULL);
  SAME(M_JOIN2, "joined map2", c, oa, d, ob);
  CHECK(oka == (kb.ok != 0) && memcmp(&ka, &kb, sizeof ka) == 0, "%s: joined colour differs (old %d)", tag, (int)oka);
  CHECK(ota == (tb.gen != 0) && memcmp(&ta, &tb, sizeof ta) == 0, "%s: joined town 2 differs (old %d)", tag, (int)ota);
  free(sc);
}

typedef struct {
  const char* name;
  unsigned (*hits)(const uint8_t*, uint32_t, Hit*, unsigned, unsigned);
  void (*cmp)(Rom*, uint32_t, const char*);
} Module;
static const Module MODS[] = {
  { "ui", old_hits_gbui, cmp_ui }, { "map1", old_hits_gbmap, cmp_map1 },
  { "map2", old_hits_gbmap2, cmp_map2 }, { "town", old_hits_gbtown, cmp_town },
};

#define MAX_HITS 64u
#define MUT_LEN 800u   /* the longest pattern is 722 */

/* The ROM with one hit (a) broken, (b) doubled, (c) moved to the end: old and new must still agree. Restored after. */
static unsigned mutate(Rom* r, const Module* m, const char* rom_name) {
  Hit hits[MAX_HITS];
  const unsigned nh = m->hits(r->d, r->n, hits, MAX_HITS, 2u);
  uint8_t keep[MUT_LEN], keep2[MUT_LEN];
  char tag[128];
  for (unsigned h = 0; h < nh; h++) {
    const uint32_t at = hits[h].at, look = hits[h].look;
    /* (a) broken: the first byte, then the last */
    for (int end = 0; end < 2; end++) {
      const uint32_t o = end ? at + look - 1u : at;
      r->d[o] ^= 0xA5;
      snprintf(tag, sizeof tag, "%s %s hit %x broken at %x", rom_name, m->name, (unsigned)at, (unsigned)o);
      m->cmp(r, 2048u, tag);
      cmp_joined(r, 2048u, tag);
      r->d[o] ^= 0xA5;
    }
    /* (b) doubled: the same bytes again in the middle of the last bank */
    const uint32_t dst = r->n - 0x2000u;
    memcpy(keep, r->d + dst, look);
    memmove(r->d + dst, r->d + at, look);
    snprintf(tag, sizeof tag, "%s %s hit %x doubled", rom_name, m->name, (unsigned)at);
    m->cmp(r, 2048u, tag);
    cmp_joined(r, 2048u, tag);
    memcpy(r->d + dst, keep, look);
    /* (c) moved into the last bytes */
    const uint32_t last = r->n - look;
    memcpy(keep, r->d + last, look);
    memmove(r->d + last, r->d + at, look);
    memcpy(keep2, r->d + at, look);
    r->d[at] ^= 0xA5;
    snprintf(tag, sizeof tag, "%s %s hit %x moved to the end", rom_name, m->name, (unsigned)at);
    m->cmp(r, 2048u, tag);
    cmp_joined(r, 2048u, tag);
    memcpy(r->d + at, keep2, look);
    memcpy(r->d + last, keep, look);
  }
  return nh;
}

int main(void) {
  static const char* const NAMES[4] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
  unsigned roms = 0;
  for (unsigned i = 0; i < 4; i++) {
    Rom r;
    if (!load(NAMES[i], &r)) { printf("SKIP %s: corpus not present\n", NAMES[i]); continue; }
    roms++;
    static const uint32_t SCRATCH[3] = { 2048u, 5632u, 8192u };
    for (unsigned m = 0; m < sizeof MODS / sizeof MODS[0]; m++)
      for (unsigned k = 0; k < 3; k++) MODS[m].cmp(&r, SCRATCH[k], NAMES[i]);
    for (unsigned k = 0; k < 3; k++) cmp_joined(&r, SCRATCH[k], NAMES[i]);
    uint8_t* copy = malloc(r.n);
    memcpy(copy, r.d, r.n);
    unsigned total = 0;
    for (unsigned m = 0; m < sizeof MODS / sizeof MODS[0]; m++) total += mutate(&r, &MODS[m], NAMES[i]);
    CHECK(memcmp(copy, r.d, r.n) == 0, "%s: a mutation was not undone", NAMES[i]);
    CHECK(total >= 8u, "%s: only %u anchor hits found to mutate", NAMES[i], total);
    printf("%s: %u anchor hits mutated\n", NAMES[i], total);
    free(copy);
    free(r.d);
  }
  if (roms == 4u)
    for (unsigned m = 0; m < 8; m++) CHECK(g_opened[m] > 0u, "open %u never succeeded", m);
  printf("opened: ui %u map1 %u map1x %u map2 %u colour %u town %u joined1 %u joined2 %u\n", g_opened[0], g_opened[1],
         g_opened[2], g_opened[3], g_opened[4], g_opened[5], g_opened[6], g_opened[7]);
  printf("host_gbshape_oracle_test: %d checks, %d failed\n", g_run, g_fail);
  return g_fail != 0;
}

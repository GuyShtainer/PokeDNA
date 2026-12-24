/* Host test for the map opens' reads (B568), on the corpus ROMs Red, Yellow, Gold, Crystal (skips a ROM that is not there):
 *   - every open, alone and joined (rom_gbjoin.c), reads the file through ONCE (scan bytes plus a few small reads);
 *   - a reader that fails at the first, a middle, or ANY of the reads after the pass: the open refuses every table, and no
 *     read follows the failed one.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -O2 -Wall -Wextra -I source -I tests tests/host_gbshape_join_test.c source/rom_gbjoin.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/gb_shapescan.c source/gb_sprite_codec.c -o /tmp/hgbjoin && /tmp/hgbjoin */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_gbjoin.h"

static int g_fail = 0, g_run = 0;
#define CHECK(c, ...) do { g_run++; if (!(c)) { g_fail++; if (g_fail < 30) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } } while (0)

typedef struct {
  uint8_t* d;
  uint32_t n;
  uint32_t calls, fail_at;   /* fail_at: the 0-based call that fails (UINT32_MAX = none) */
  uint32_t after;            /* calls made after the failed one */
  uint32_t passes_end;       /* the call index right after the read that reaches the file's end first */
  uint64_t bytes;
} Rom;
static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Rom* r = ctx;
  const uint32_t call = r->calls++;
  if (call > r->fail_at) r->after++;
  if (call == r->fail_at) return false;
  if (off > r->n || len > r->n - off) return false;
  memcpy(dst, r->d + off, len);
  r->bytes += len;
  if (!r->passes_end && off + len == r->n) r->passes_end = r->calls;
  return true;
}
static bool load(const char* name, Rom* r) {
  char p[512]; snprintf(p, sizeof p, PDNA_ROMS "/gb/%s", name);
  FILE* f = fopen(p, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  memset(r, 0, sizeof *r);
  r->d = malloc((size_t)n); r->n = (uint32_t)n;
  const bool ok = r->d && fread(r->d, 1, (size_t)n, f) == (size_t)n;
  fclose(f);
  return ok;
}

#define SCRATCH 8192u
static uint8_t g_sc[SCRATCH];
static RomGbMap1 g1; static RomGbMap1X x1;
static RomGbMap2 g2; static RomGbMap2Colour c2;
static RomGbTown tn;

/* One open: true when it (or, joined, its map tables) succeeded. `clean` says every result is unlocated. */
typedef bool (*Open)(Rom* r);
typedef bool (*Clean)(void);
static bool o_map1(Rom* r) { return rgm1_open(&g1, rd, r, r->n, g_sc, SCRATCH); }
static bool c_map1(void) { return !g1.ok && !g1.banks_off && !g1.ptrs_off && !g1.tilesets_off; }
static RomGbMap1 g1_good;
static bool o_map1x(Rom* r) { g1_good.read = rd; g1_good.ctx = r; return rgm1x_open(&x1, &g1_good, g_sc, SCRATCH); }
static bool c_map1x(void) { return !x1.ok && !x1.hid_ok && !x1.song_off && !x1.hev_off; }
static bool o_map2(Rom* r) { return rgm2_open(&g2, rd, r, r->n, g_sc, SCRATCH); }
static bool c_map2(void) { return !g2.ok && !g2.groups_off && !g2.tilesets_off && !g2.scenes_off && !g2.sprmove_off; }
static bool o_col(Rom* r) { return rgm2_colour_open(&c2, rd, r, r->n, g_sc, SCRATCH); }
static bool c_col(void) { return !c2.ok && !c2.env_ptrs_off; }
static bool o_t1(Rom* r) { return rgt_open(&tn, rd, r, r->n, 1, g_sc, SCRATCH); }
static bool o_t2(Rom* r) { return rgt_open(&tn, rd, r, r->n, 2, g_sc, SCRATCH); }
static bool c_t(void) { return !tn.gen && !tn.bank_base && !tn.ext_off && !tn.lm_off; }
static bool o_j1(Rom* r) { return gbj1_open(&g1, &x1, &tn, rd, r, r->n, g_sc, SCRATCH); }
static bool c_j1(void) { return c_map1() && c_map1x() && c_t(); }
static bool o_j2(Rom* r) { return gbj2_open(&g2, &c2, &tn, rd, r, r->n, g_sc, SCRATCH); }
static bool c_j2(void) { return c_map2() && c_col() && c_t(); }

typedef struct { const char* name; int gen; Open open; Clean clean; } Case;
static const Case CASES[] = {
  { "map1", 1, o_map1, c_map1 }, { "map1x", 1, o_map1x, c_map1x }, { "town1", 1, o_t1, c_t }, { "joined1", 1, o_j1, c_j1 },
  { "map2", 2, o_map2, c_map2 }, { "colour", 2, o_col, c_col },    { "town2", 2, o_t2, c_t }, { "joined2", 2, o_j2, c_j2 },
};

static void reset(Rom* r, uint32_t fail_at) { r->calls = 0; r->after = 0; r->bytes = 0; r->passes_end = 0; r->fail_at = fail_at; }

int main(void) {
  static const char* const NAMES[4] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
  static const int GEN[4] = { 1, 1, 2, 2 };
  for (unsigned i = 0; i < 4; i++) {
    Rom r;
    if (!load(NAMES[i], &r)) { printf("SKIP %s: corpus not present\n", NAMES[i]); continue; }
    reset(&r, UINT32_MAX);
    if (GEN[i] == 1) CHECK(rgm1_open(&g1_good, rd, &r, r.n, g_sc, SCRATCH), "%s: map1 refused", NAMES[i]);
    for (unsigned k = 0; k < sizeof CASES / sizeof CASES[0]; k++) {
      const Case* c = &CASES[k];
      if (c->gen != GEN[i]) continue;
      reset(&r, UINT32_MAX);
      CHECK(c->open(&r), "%s %s: refused", NAMES[i], c->name);
      const uint32_t calls = r.calls, scan = r.passes_end;
      CHECK(r.bytes >= r.n && r.bytes < (uint64_t)r.n + r.n / 8u, "%s %s: %llu bytes read of a %u byte ROM", NAMES[i],
            c->name, (unsigned long long)r.bytes, r.n);
      printf("%s %s: %u reads (%u for the pass), %llu bytes\n", NAMES[i], c->name, calls, scan,
             (unsigned long long)r.bytes);
      uint32_t tried = 0;
      for (uint32_t f = 0; f < calls; f++) {
        if (f != 0 && f != scan / 2u && f + 1u < scan) continue;   /* the first, a middle, the pass's last and all later */
        reset(&r, f);
        const bool ok = c->open(&r);
        tried++;
        CHECK(!ok && c->clean(), "%s %s: read %u failed, open %d", NAMES[i], c->name, f, (int)ok);
        CHECK(r.after == 0u, "%s %s: read %u failed, %u reads followed", NAMES[i], c->name, f, r.after);
      }
      CHECK(tried >= 3u, "%s %s: only %u failing reads tried", NAMES[i], c->name, tried);
    }
    free(r.d);
  }
  printf("host_gbshape_join_test: %d checks, %d failed\n", g_run, g_fail);
  return g_fail != 0;
}

/* Host test for the locators' REAL gate tables (B568), on the corpus ROMs Red, Yellow, Gold, Crystal (skips a ROM that is
 * not there; no ROM byte is stored here):
 *   - every start a matcher accepts (a plain byte loop, no gate) passes that rule's own gate, checked by hand here;
 *   - gb_shapescan with the real rules finds exactly the plain loop's hits, at two scratch sizes;
 *   - each rule's gate lets at most 4 % of the positions through to its matcher;
 *   - every rule hits somewhere in the corpus (else its gate was never exercised).
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -O2 -Wall -Wextra -I source -I tests tests/host_gbshape_gates_test.c source/rom_gbui.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/gb_shapescan.c source/gb_sprite_codec.c -o /tmp/hgbgates && /tmp/hgbgates */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_gbui.h"
#include "rom_gbmap.h"
#include "rom_gbmap2.h"
#include "rom_gbtown.h"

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
  char p[512]; snprintf(p, sizeof p, PDNA_ROMS "/gb/%s", name);
  FILE* f = fopen(p, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  r->d = malloc((size_t)n); r->n = (uint32_t)n;
  const bool ok = r->d && fread(r->d, 1, (size_t)n, f) == (size_t)n;
  fclose(f);
  return ok;
}

typedef struct { const char* name; const GbShapeRule* rules; uint32_t n; } Set;
#define SET_MAX GB_SHAPE_JOBS
#define HITS 256u

/* The gate, written out again here: what gb_shapescan.h promises, not its code. */
static bool gate_passes(const GbShapeRule* r, const uint8_t* w) {
  if (r->rel) { if ((uint8_t)(w[2] - w[0]) != r->rel) return false; }
  else if (w[r->key] < r->k_lo || w[r->key] > r->k_hi) return false;
  for (int t = 0; t < 2; t++)
    if (w[r->r[t].off] < r->r[t].lo || w[r->r[t].off] > r->r[t].hi) return false;
  return true;
}

static void check_set(const Set* s, Rom* r, const char* rom, unsigned* seen) {
  static uint32_t got[SET_MAX][HITS], want[SET_MAX][HITS];
  static const uint32_t SCRATCH[2] = { 2048u, 8192u };
  uint32_t nw[SET_MAX];
  for (uint32_t j = 0; j < s->n; j++) {
    const GbShapeRule* rule = &s->rules[j];
    uint32_t through = 0;
    nw[j] = 0;
    for (uint32_t i = 0; i + rule->look <= r->n; i++) {
      const bool gate = gate_passes(rule, r->d + i);
      through += gate;
      if (!rule->cb(r->d + i)) continue;
      CHECK(gate, "%s %s rule %u: the hit at %x does not pass its gate", rom, s->name, j, (unsigned)i);
      if (nw[j] < HITS) want[j][nw[j]] = i;
      nw[j]++;
    }
    seen[j] += nw[j];
    CHECK((uint64_t)through * 100u <= (uint64_t)r->n * 4u, "%s %s rule %u: %u of %u positions reach the matcher", rom,
          s->name, j, through, r->n);
  }
  for (int k = 0; k < 2; k++) {
    GbShapeJob job[SET_MAX];
    for (uint32_t j = 0; j < s->n; j++) job[j] = (GbShapeJob){ &s->rules[j], got[j], HITS, 0 };
    uint8_t* scratch = malloc(SCRATCH[k]);
    CHECK(gb_shapescan(rd, r, r->n, scratch, SCRATCH[k], job, s->n), "%s %s: refused", rom, s->name);
    free(scratch);
    for (uint32_t j = 0; j < s->n; j++) {
      const uint32_t stored = nw[j] < HITS ? nw[j] : HITS;
      CHECK(job[j].n == nw[j] && memcmp(got[j], want[j], stored * 4u) == 0,
            "%s %s rule %u scratch %u: %u hits, the plain loop finds %u", rom, s->name, j, SCRATCH[k], job[j].n, nw[j]);
    }
  }
}

int main(void) {
  const Set SETS[] = {
    { "ui", rom_gbui_rules, ROM_GBUI_RULES },   { "map1", rgm1_rules, RGM1_JOBS },   { "map1x", rgm1x_rules, RGM1X_JOBS },
    { "map2", rgm2_rules, RGM2_JOBS },          { "colour", rgm2c_rules, RGM2C_JOBS },
    { "town1", rgt1_rules, RGT_JOBS },          { "town2", rgt2_rules, RGT_JOBS },
  };
  static const char* const NAMES[4] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
  static unsigned seen[sizeof SETS / sizeof SETS[0]][SET_MAX];
  unsigned roms = 0;
  for (unsigned i = 0; i < 4; i++) {
    Rom r;
    if (!load(NAMES[i], &r)) { printf("SKIP %s: corpus not present\n", NAMES[i]); continue; }
    roms++;
    for (unsigned s = 0; s < sizeof SETS / sizeof SETS[0]; s++) check_set(&SETS[s], &r, NAMES[i], seen[s]);
    free(r.d);
  }
  if (roms == 4u)
    for (unsigned s = 0; s < sizeof SETS / sizeof SETS[0]; s++)
      for (uint32_t j = 0; j < SETS[s].n; j++) CHECK(seen[s][j] > 0u, "%s rule %u never hit", SETS[s].name, j);
  printf("host_gbshape_gates_test: %d checks, %d failed\n", g_run, g_fail);
  return g_fail != 0;
}

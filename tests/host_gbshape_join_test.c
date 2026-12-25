/* Host test for the map opens' reads (B568), on the corpus ROMs Red, Yellow, Gold, Crystal (skips a ROM that is not there):
 *   - every open, alone and joined (rom_gbjoin.c), reads the file through ONCE (scan bytes plus a few small reads);
 *   - a reader that fails at the first, a middle, or ANY of the reads after the pass: the open refuses every table, and no
 *     read follows the failed one;
 *   - the visit cache (gbj1_visit_open / gbj2_visit_open): a second open of the same ROM reads only its header; another
 *     header, size or source (fused or card) scans again; a failed open is not kept; no reader is kept.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -O2 -Wall -Wextra -I source -I tests tests/host_gbshape_join_test.c source/rom_gbjoin.c source/rom_gbplaces.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/gb_shapescan.c source/gb_sprite_codec.c -o /tmp/hgbjoin && /tmp/hgbjoin */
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
static bool o_j1(Rom* r) { return gbj1_open(&g1, &x1, &tn, rd, r, r->n, g_sc, SCRATCH, NULL, NULL); }
static bool c_j1(void) { return c_map1() && c_map1x() && c_t(); }
static bool o_j2(Rom* r) { return gbj2_open(&g2, &c2, &tn, rd, r, r->n, g_sc, SCRATCH, NULL, NULL); }
static bool c_j2(void) { return c_map2() && c_col() && c_t(); }

typedef struct { const char* name; int gen; Open open; Clean clean; } Case;
static const Case CASES[] = {
  { "map1", 1, o_map1, c_map1 }, { "map1x", 1, o_map1x, c_map1x }, { "town1", 1, o_t1, c_t }, { "joined1", 1, o_j1, c_j1 },
  { "map2", 2, o_map2, c_map2 }, { "colour", 2, o_col, c_col },    { "town2", 2, o_t2, c_t }, { "joined2", 2, o_j2, c_j2 },
};

static void reset(Rom* r, uint32_t fail_at) { r->calls = 0; r->after = 0; r->bytes = 0; r->passes_end = 0; r->fail_at = fail_at; }

/* ---- the visit cache ---- */
static bool rd_other(void* ctx, uint32_t off, void* dst, uint32_t len) { return rd(ctx, off, dst, len); }
static Gbj1Visit v1; static Gbj2Visit v2;
/* One cached open of `gen`; the outputs are g1/x1/tn (gen 1) or g2/c2/tn (gen 2). */
static bool visit(int gen, bool fused, Rom* r, GbReadFn read, uint32_t size) {
  reset(r, r->fail_at);
  return gen == 1 ? gbj1_visit_open(&v1, fused, &g1, &x1, &tn, read, r, size, g_sc, SCRATCH)
                  : gbj2_visit_open(&v2, fused, &g2, &c2, &tn, read, r, size, g_sc, SCRATCH);
}
static bool cached(const Rom* r) { return r->calls == 1u && r->bytes == 0x50u; }
static bool unlocated(int gen) { return gen == 1 ? c_j1() : c_j2(); }
static bool readers_are(int gen, GbReadFn read, const Rom* r) {
  if (tn.read != read || tn.ctx != r) return false;
  return gen == 1 ? g1.read == read && g1.ctx == r && x1.read == read && x1.ctx == r : g2.read == read && g2.ctx == r;
}
static bool kept_no_reader(int gen) {
  return gen == 1 ? !v1.f.g.read && !v1.f.g.ctx && !v1.f.x.read && !v1.f.x.ctx && !v1.f.t.read && !v1.f.t.ctx
                  : !v2.f.g.read && !v2.f.g.ctx && !v2.f.t.read && !v2.f.t.ctx;
}

static void visit_cases(int gen, const char* name, Rom* a, const char* other) {
  memset(&v1, 0, sizeof v1); memset(&v2, 0, sizeof v2);
  a->fail_at = UINT32_MAX;
  CHECK(visit(gen, false, a, rd, a->n), "%s: first visit refused", name);
  CHECK(a->bytes >= a->n, "%s: the first visit did not read the ROM (%llu bytes)", name, (unsigned long long)a->bytes);
  CHECK(kept_no_reader(gen), "%s: the cache kept a reader", name);
  const uint32_t banks = gen == 1 ? g1.banks_off : g2.groups_off;

  Rom same = *a;   /* the ROM opened again: a new context and another read function */
  CHECK(visit(gen, false, &same, rd_other, same.n) && cached(&same), "%s: second visit: %u reads, %llu bytes", name,
        same.calls, (unsigned long long)same.bytes);
  CHECK(readers_are(gen, rd_other, &same), "%s: a second visit handed out an earlier reader", name);
  CHECK(banks && banks == (gen == 1 ? g1.banks_off : g2.groups_off) && tn.gen == gen, "%s: second visit lost a table", name);
  reset(a, UINT32_MAX);
  CHECK(gen == 1 ? gbj1_visit_open(&v1, false, &g1, 0, 0, rd, a, a->n, g_sc, SCRATCH)
                 : gbj2_visit_open(&v2, false, &g2, 0, 0, rd, a, a->n, g_sc, SCRATCH),
        "%s: a visit that wants only the map tables refused", name);
  CHECK(cached(a), "%s: that visit scanned", name);

  /* the header read fails: refused although the cache is full, and nothing is handed out */
  a->fail_at = 0;
  CHECK(!visit(gen, false, a, rd, a->n) && unlocated(gen), "%s: a failed header read did not refuse", name);
  a->fail_at = UINT32_MAX;
  CHECK(visit(gen, false, a, rd, a->n) && cached(a), "%s: the cache did not survive a failed header read", name);

  /* another source, then another size, then one changed header byte: each scans */
  CHECK(visit(gen, true, a, rd, a->n) && !cached(a) && a->bytes >= a->n, "%s: fused was served the card's places", name);
  CHECK(visit(gen, true, a, rd, a->n) && cached(a), "%s: fused, second visit", name);
  CHECK(visit(gen, false, a, rd, a->n) && !cached(a), "%s: the card was served the fused places", name);

  Rom big = *a;
  big.d = calloc(1, (size_t)a->n + 0x4000u); big.n = a->n + 0x4000u;
  memcpy(big.d, a->d, a->n);
  (void)visit(gen, false, &big, rd, big.n);
  CHECK(!cached(&big) && big.bytes > 0x50u, "%s: a ROM of another size was served the places", name);
  free(big.d);

  CHECK(visit(gen, false, a, rd, a->n), "%s: reopen refused", name);
  a->d[0x14Fu] ^= 1u;   /* the header's last checksum byte */
  CHECK(visit(gen, false, a, rd, a->n) && !cached(a), "%s: a ROM with another header was served the places", name);
  a->d[0x14Fu] ^= 1u;

  /* B569: one failed read inside the built-in places' attempt is not the visit's answer: the scan behind it answers */
  memset(&v1, 0, sizeof v1); memset(&v2, 0, sizeof v2);
  reset(a, 5u);
  CHECK(visit(gen, false, a, rd, a->n) && a->after && a->bytes >= a->n, "%s: no scan behind a failed built-in place", name);

  /* a failed open is not kept: fail in the middle of the pass, then the next visit scans. B569: a changed title byte
   * keeps the built-in places out, so that the failing read lands in the scan. */
  memset(&v1, 0, sizeof v1); memset(&v2, 0, sizeof v2);
  a->d[0x134u] ^= 1u;
  reset(a, 5u);
  CHECK(!visit(gen, false, a, rd, a->n) && unlocated(gen), "%s: a failed scan was not refused", name);
  CHECK(!v1.key.ok && !v2.key.ok, "%s: a failed open was kept", name);
  a->fail_at = UINT32_MAX;
  CHECK(visit(gen, false, a, rd, a->n) && !cached(a) && a->bytes >= a->n, "%s: the visit after a failure did not scan", name);
  a->d[0x134u] ^= 1u;

  /* the other ROM of the generation: its own places, never this one's */
  Rom b;
  if (!load(other, &b)) { printf("SKIP %s after %s: not present\n", other, name); return; }
  b.fail_at = UINT32_MAX;
  CHECK(visit(gen, false, &b, rd, b.n) && !cached(&b) && b.bytes >= b.n, "%s after %s: served from the cache", other, name);
  const uint32_t got = gen == 1 ? g1.banks_off : g2.groups_off;
  reset(&b, UINT32_MAX);
  CHECK(gen == 1 ? rgm1_open(&g1, rd, &b, b.n, g_sc, SCRATCH) : rgm2_open(&g2, rd, &b, b.n, g_sc, SCRATCH), "%s", other);
  CHECK(got == (gen == 1 ? g1.banks_off : g2.groups_off), "%s after %s: not this ROM's places", other, name);
  free(b.d);
}

/* A Gold ROM whose colour tables cannot be located: the answer "not there" is kept too, so it is not scanned again. */
static void visit_no_colour(const char* name, Rom* a) {
  memset(&v2, 0, sizeof v2);
  a->fail_at = UINT32_MAX;
  /* break one of the two "and 0x0F" reads of the palette map (21 ?? ?? 86 6F FA ?? ?? CE 00 67 7E E6 0F) */
  uint32_t at = 0;
  for (uint32_t o = 0; o + 14u <= a->n && !at; o++) {
    const uint8_t* w = a->d + o;
    if (w[0] == 0x21 && w[3] == 0x86 && w[4] == 0x6F && w[5] == 0xFA && w[8] == 0xCE && w[9] == 0x00 && w[10] == 0x67 &&
        w[11] == 0x7E && w[12] == 0xE6 && w[13] == 0x0F) at = o + 13u;
  }
  CHECK(at, "%s: no palette map read to break", name);
  if (!at) return;
  a->d[at] = 0x0Eu;
  CHECK(visit(2, false, a, rd, a->n) && !c2.ok, "%s: the damaged colour tables were located (%d)", name, (int)c2.ok);
  CHECK(visit(2, false, a, rd, a->n) && !c2.ok && cached(a), "%s without colour: scanned again (%u reads)", name, a->calls);
  a->d[at] = 0x0Fu;
}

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
    visit_cases(GEN[i], NAMES[i], &r, NAMES[i ^ 1u]);
    if (GEN[i] == 2) visit_no_colour(NAMES[i], &r);
    free(r.d);
  }
  printf("host_gbshape_join_test: %d checks, %d failed\n", g_run, g_fail);
  return g_fail != 0;
}

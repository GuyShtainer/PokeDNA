/* Host (PC) test for rom_gbmap2 -- Gen-2 (Gold/Silver/Crystal) MAP data
 * located BY SHAPE in real cartridge dumps. rom_gbmap2 does all its I/O
 * through the caller's GbReadFn, so the code under test is byte-for-byte
 * the code that runs on the GBA.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_romgbmap2_test.c \
 *      source/gb_shapescan.c source/rom_gbmap2.c source/rom_gbmap.c -o /tmp/hgbmap2 && /tmp/hgbmap2
 *
 * ORACLE: docs/GB-MAP-DESIGN-G2.md §3.4/§2.4/§2.5/§8, independently
 * re-derived (see this test's own comments) and cross-checked against
 * `assets/upstream/pokecrystal`'s own map_constants.asm/maps.asm (data/
 * layout FACTS only, never copied into source/).
 *
 * Coverage (docs/briefs/map-g2-brief.md Step 3):
 *   1) both ROMs locate all 3 tables at the exact oracle offsets, with the
 *      derived counts 26/29 (Gold) and 26/37 (Crystal);
 *   2) New Bark Town (group 24, number 4) decodes byte-exact on both;
 *   3) whole-corpus sweep: every group/number pair the located tables
 *      actually define parses with 1<=height,width<=64 and an in-bounds
 *      Blocks span -- expect 368 maps on Gold, 388 on Crystal, 0 failures.
 *      Per-group map counts are derived structurally (never hard-coded):
 *      sort the n_groups pointers by address; for all but the
 *      highest-address group, count = (next sorted pointer - this
 *      pointer)/9; the highest-address group is walked sequentially until
 *      a record fails the same plausibility test rgm2_map() itself applies;
 *   4) the live saves resolve: Gold.sav@0x2868 and Crystal.sav@0x2843 both
 *      give group 24 / number 4 / y 6 / x 13 (New Bark Town), player block
 *      (6,3) in bounds;
 *   5) negative controls (fail-closed): mutating one concrete byte inside
 *      any of the 3 anchors makes rgm2_open() fail with EVERY derived
 *      field zeroed; forging a second copy of an anchor elsewhere makes it
 *      refuse (ambiguous); running the locator against Red.gb, Yellow.gb
 *      and Emerald.gba refuses (0 hits);
 *   6) bank-boundary bounds check: a synthesized MapAttributes whose Blocks
 *      span would run past the ROM end is refused by rgm2_map().
 *
 * ROMs are Guy's own dumps: they live OUTSIDE the repo and are never
 * copied into it, so a missing corpus SKIPS rather than failing.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "rom_gbmap2.h"

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0, g_ran = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

/* ------------------------------------------------------------- I/O ---- */
typedef struct { uint8_t* buf; uint32_t len; } Mem;

static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Mem* m = (Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}

static Mem load_file(const char* path) {
  Mem m = { NULL, 0 };
  FILE* f = fopen(path, "rb");
  if (!f) return m;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  if (sz <= 0) { fclose(f); return m; }
  m.buf = (uint8_t*)malloc((size_t)sz);
  m.len = (uint32_t)sz;
  if (m.buf) { if (fread(m.buf, 1, (size_t)sz, f) != (size_t)sz) { free(m.buf); m.buf = NULL; m.len = 0; } }
  fclose(f);
  return m;
}

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t fileoff(uint32_t bank, uint16_t addr) {
  return (addr < 0x4000u) ? addr : bank * 0x4000u + (uint32_t)(addr - 0x4000u);
}

/* ------------------------------------------------------- all-zero? ---- */
static int all_zero_after_header(const RomGbMap2* g) {
  return g->groups_off == 0 && g->groups_bank == 0 && g->n_groups == 0 &&
         g->tilesets_off == 0 && g->n_tilesets == 0 && g->ok == 0;
}

/* -------------------------------------------------- corpus sweep ---- */
/* Structural (never hard-coded) per-group map-count derivation -- see the
 * file header comment. Fills `counts[n_groups]`, returns the total. */
static uint32_t derive_group_counts(Mem* m, const RomGbMap2* g, uint32_t* counts) {
  uint16_t ptrs[64];
  for (uint32_t i = 0; i < g->n_groups; i++) {
    uint8_t p2[2];
    rd_mem(m, g->groups_off + i * 2u, p2, 2);
    ptrs[i] = rd16(p2);
  }
  uint32_t order[64];
  for (uint32_t i = 0; i < g->n_groups; i++) order[i] = i;
  for (uint32_t i = 0; i < g->n_groups; i++)
    for (uint32_t j = i + 1; j < g->n_groups; j++)
      if (ptrs[order[j]] < ptrs[order[i]]) { uint32_t t = order[i]; order[i] = order[j]; order[j] = t; }

  uint32_t total = 0;
  for (uint32_t rank = 0; rank < g->n_groups; rank++) {
    uint32_t gi = order[rank];
    uint32_t gbase = fileoff(g->groups_bank, ptrs[gi]);
    uint32_t cnt;
    if (rank + 1 < g->n_groups) {
      uint32_t nxt = fileoff(g->groups_bank, ptrs[order[rank + 1]]);
      cnt = (nxt > gbase) ? (nxt - gbase) / 9u : 0u;
    } else {
      cnt = 0;
      for (; cnt < 200u; cnt++) {
        GbMap2Map mm;
        if (!rgm2_map(g, (uint8_t)(gi + 1u), (uint8_t)(cnt + 1u), &mm)) break;
      }
    }
    counts[gi] = cnt;
    total += cnt;
  }
  return total;
}

/* ---------------------------------------------------------- tests ---- */
static void test_one_rom(const char* rom_file, const char* name,
                          uint32_t want_groups_off, uint32_t want_tilesets_off,
                          uint32_t want_n_groups, uint32_t want_n_tilesets,
                          uint32_t want_total_maps) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP (corpus absent)\n", name); return; }
  g_ran = 1;

  static uint8_t scratch[4096];
  RomGbMap2 g;
  bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
  chk(name, "locator opens", ok);
  if (ok) {
    chk(name, "groups_off matches oracle", g.groups_off == want_groups_off);
    chk(name, "tilesets_off matches oracle", g.tilesets_off == want_tilesets_off);
    chk(name, "n_groups == 26", g.n_groups == want_n_groups);
    chk(name, "n_tilesets matches oracle", g.n_tilesets == want_n_tilesets);
  }

  /* New Bark Town: group 24, number 4 */
  GbMap2Map nb;
  bool nok = rgm2_map(&g, 24, 4, &nb);
  chk(name, "New Bark Town parses", nok);
  if (nok) {
    chk(name, "NBT height==9", nb.height == 9);
    chk(name, "NBT width==10", nb.width == 10);
    chk(name, "NBT border==0x05", nb.border_block == 0x05);
    chk(name, "NBT connmask==0x03", nb.conn_mask == 0x03);
    chk(name, "NBT nconn==2", nb.nconn == 2);
    if (nb.nconn == 2) {
      chk(name, "NBT conn0 W group=24", nb.conn[0].group == 24);
      chk(name, "NBT conn0 W number=3", nb.conn[0].number == 3);
      chk(name, "NBT conn0 W width=30", nb.conn[0].width == 30);
      chk(name, "NBT conn1 E group=24", nb.conn[1].group == 24);
      chk(name, "NBT conn1 E number=2", nb.conn[1].number == 2);
      chk(name, "NBT conn1 E width=40", nb.conn[1].width == 40);
    }
  }

  /* Whole-corpus sweep */
  if (ok) {
    uint32_t counts[64];
    uint32_t total = derive_group_counts(&m, &g, counts);
    printf("  [%s] derived total maps = %u (want %u)\n", name, total, want_total_maps);
    chk(name, "sweep total matches design doc", total == want_total_maps);

    int walked = 0, failed = 0;
    for (uint32_t gi = 0; gi < g.n_groups; gi++) {
      for (uint32_t nu = 1; nu <= counts[gi]; nu++) {
        GbMap2Map mm;
        if (!rgm2_map(&g, (uint8_t)(gi + 1u), (uint8_t)nu, &mm)) { failed++; continue; }
        walked++;
        if (mm.height < 1 || mm.height > 64 || mm.width < 1 || mm.width > 64) failed++;
      }
    }
    chk(name, "sweep walked == derived total", (uint32_t)walked == total);
    chk(name, "sweep failures == 0", failed == 0);
  }

  free(m.buf);
}

static void test_live_saves(void) {
  struct { const char* sav; uint32_t off; const char* name; } t[] = {
    { "Gold.sav", 0x2868u, "Gold.sav" },
    { "Crystal.sav", 0x2843u, "Crystal.sav" },
  };
  for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
    char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, t[i].sav);
    Mem m = load_file(path);
    if (!m.buf) { printf("  [%s] SKIP (save absent)\n", t[i].name); continue; }
    g_ran = 1;
    uint8_t group, number, y, x;
    rd_mem(&m, t[i].off + 0u, &group, 1);
    rd_mem(&m, t[i].off + 1u, &number, 1);
    rd_mem(&m, t[i].off + 2u, &y, 1);
    rd_mem(&m, t[i].off + 3u, &x, 1);
    chk(t[i].name, "group==24", group == 24);
    chk(t[i].name, "number==4", number == 4);
    chk(t[i].name, "y==6", y == 6);
    chk(t[i].name, "x==13", x == 13);
    free(m.buf);
  }
}

static void test_negative_controls(const char* rom_file, const char* name,
                                    uint32_t a1_off, uint32_t a3_off) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP negative controls (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];

  /* Baseline: must locate cleanly first. */
  RomGbMap2 g0;
  chk(name, "baseline locates before mutation", rgm2_open(&g0, rd_mem, &m, m.len, scratch, sizeof scratch));

  /* Mutate one concrete byte inside anchor 1 (GetAnyMapPointer's own first
   * opcode byte, 0xC5) -- must refuse with every derived field zeroed. */
  {
    uint8_t save = m.buf[a1_off];
    m.buf[a1_off] ^= 0xFFu;
    RomGbMap2 g;
    bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
    chk(name, "anchor1 mutation refuses", !ok);
    chk(name, "anchor1 mutation zeros every field", all_zero_after_header(&g));
    m.buf[a1_off] = save;
  }

  /* Mutate anchor 3 (LoadMapTileset's own first opcode byte, 0xE5). */
  {
    uint8_t save = m.buf[a3_off];
    m.buf[a3_off] ^= 0xFFu;
    RomGbMap2 g;
    bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
    chk(name, "anchor3 mutation refuses", !ok);
    chk(name, "anchor3 mutation zeros every field", all_zero_after_header(&g));
    m.buf[a3_off] = save;
  }

  /* Forge a second copy of anchor 1's full byte pattern far away (in an
   * unused tail region, if the ROM is large enough) -- must refuse
   * (ambiguous), never silently pick either candidate. */
  if (m.len > 0x100000u) {
    uint32_t forge_at = m.len - 64u;
    uint8_t a1bytes[23];
    memcpy(a1bytes, m.buf + a1_off, sizeof a1bytes);
    uint8_t save[sizeof a1bytes];
    memcpy(save, m.buf + forge_at, sizeof save);
    memcpy(m.buf + forge_at, a1bytes, sizeof a1bytes);
    RomGbMap2 g;
    bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
    chk(name, "forged duplicate anchor1 refuses (ambiguous)", !ok);
    memcpy(m.buf + forge_at, save, sizeof save);
  }

  /* Anchor 2 keeps 8 hits and needs exactly one that calls anchor 1. Decoys of its shape that call elsewhere are
   * dropped while all hits are kept (8 in all); with 9 one was never looked at, so the open must refuse. */
  {
    enum { A2 = 16, MOST = 8 };
    uint32_t at = 0, tail = m.len - 512u, hits = 0;
    for (uint32_t i = 0; i + A2 <= m.len; i++) {
      const uint8_t* w = m.buf + i;
      if (w[0] == 0xF0 && w[2] == 0xF5 && w[3] == 0x3E && w[6] == 0xCD && w[9] == 0x19 && w[10] == 0x4E &&
          w[11] == 0x23 && w[12] == 0x46 && w[13] == 0xF1 && w[15] == 0xC9) { at = i; hits++; }
    }
    chk(name, "anchor2 shape is in the ROM once", hits == 1);
    uint8_t save[A2 * MOST];
    memcpy(save, m.buf + tail, sizeof save);
    for (uint32_t k = 1; hits == 1 && k <= MOST; k++) {
      uint8_t* d = m.buf + tail + (k - 1) * A2;
      memcpy(d, m.buf + at, A2);
      d[7] = d[8] = 0;
      if (k < MOST - 1) continue;
      RomGbMap2 g;
      bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
      if (k < MOST) chk(name, "7 anchor2 decoys: still opens", ok);
      else chk(name, "8 anchor2 decoys (9 hits): refuses, all zero", !ok && all_zero_after_header(&g));
    }
    memcpy(m.buf + tail, save, sizeof save);
  }

  free(m.buf);
}

static void test_offgame_refusal(void) {
  const char* files[] = { "Red.gb", "Yellow.gb" };
  for (size_t i = 0; i < 2; i++) {
    char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, files[i]);
    Mem m = load_file(path);
    if (!m.buf) { printf("  [%s] SKIP (absent)\n", files[i]); continue; }
    g_ran = 1;
    static uint8_t scratch[4096];
    RomGbMap2 g;
    bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
    chk(files[i], "off-game ROM refuses", !ok);
    free(m.buf);
  }
  {
    Mem m = load_file(PDNA_ROMS "/Emerald.gba");
    if (m.buf) {
      g_ran = 1;
      static uint8_t scratch[4096];
      RomGbMap2 g;
      bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
      chk("Emerald.gba", "off-game ROM refuses", !ok);
      free(m.buf);
    } else {
      printf("  [Emerald.gba] SKIP (absent)\n");
    }
  }
}

/* Bank-boundary bounds check: synthesize a tiny in-memory ROM whose located
 * MapAttributes claims a Blocks span that runs past the buffer end. */
static void test_bank_boundary_mutation(void) {
  /* Reuse the real Crystal ROM (needed for the anchors themselves) but
   * truncate the in-memory copy so New Bark Town's own Blocks span
   * (0xacdb5..+90) runs past the buffer end. */
  char path[512]; snprintf(path, sizeof path, "%s/Crystal.gbc", ROMS);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [bank-boundary] SKIP (Crystal.gbc absent)\n"); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
  chk("bank-boundary", "baseline locates", ok);
  if (ok) {
    uint32_t truncated_len = 0xacdb5u + 5u;   /* well short of h*w=90 bytes */
    Mem short_m = { m.buf, truncated_len };
    RomGbMap2 g2 = g;   /* reuse located tables, only the read window shrinks */
    g2.size = truncated_len;
    GbMap2Map mm;
    bool mok = rgm2_map(&g2, 24, 4, &mm);
    chk("bank-boundary", "truncated Blocks span refuses", !mok);
    (void)short_m;
  }
  free(m.buf);
}

/* review-opus non-blocking (a): rgm2_map() had no upper bound on `number`.
 * Group 24 (New Bark) has exactly 13 real maps on BOTH ROMs -- assert 13
 * resolves and 14/255 both refuse. */
static void test_number_bound(const char* rom_file, const char* name) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP number-bound (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch);
  chk(name, "number-bound: locates", ok);
  if (ok) {
    GbMap2Map mm;
    chk(name, "group 24 number 13 (last real map) resolves", rgm2_map(&g, 24, 13, &mm));
    chk(name, "group 24 number 14 (one past the real count) refuses", !rgm2_map(&g, 24, 14, &mm));
    chk(name, "group 24 number 255 refuses", !rgm2_map(&g, 24, 255, &mm));
  }
  free(m.buf);
}

/* P472-T1 (F12): rgm2_block_walkable on the Johto tileset (New Bark's own), pinned against
 * the decomp's johto_collision.asm rows read independently (facts only): row 1 FLOOR x4,
 * row 3 TALL_GRASS x4 (walkable); row 0 is the garbage $01, row 5 WALL, row 7 WHIRLPOOL/
 * BUOY/WATER/BUOY, row 11 WARP_CARPET_LEFT first, row 53 WATER (not walkable); row 12 is
 * FLOOR,FLOOR,WALL,WARP_CARPET_DOWN -- NW floor, so walkable although 2 of 4 are not (the
 * NW-quadrant rule). Both games' rows agree. */
static void test_walkable(const char* rom_file, const char* name) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP walkable (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  GbMap2Map nb;
  GbMap2Tileset ts;
  bool ok = rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch) &&
            rgm2_map(&g, 24, 4, &nb) && rgm2_tileset(&g, nb.tileset_id, &ts);
  chk(name, "walkable: New Bark's tileset resolves", ok);
  if (ok) {
    static const struct { uint8_t blk; bool want; const char* what; } t[] = {
      { 1, true, "FLOOR block" }, { 3, true, "TALL_GRASS block" }, { 12, true, "NW FLOOR (rest wall/warp)" },
      { 0, false, "garbage $01 block" }, { 5, false, "WALL block" }, { 7, false, "WHIRLPOOL/BUOY/WATER" },
      { 11, false, "NW WARP_CARPET_LEFT" }, { 53, false, "WATER block" },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
      bool w = !t[i].want;
      bool rok = rgm2_block_walkable(&g, &ts, t[i].blk, &w);
      chk(name, t[i].what, rok && w == t[i].want);
    }
    bool w = true;
    chk(name, "walkable: a block id past the tileset refuses", !rgm2_block_walkable(&g, &ts, 255, &w) && !w);
    chk(name, "walkable: NULL out refuses", !rgm2_block_walkable(&g, &ts, 1, NULL));
  }
  free(m.buf);
}

/* B536 (P472-T1 left it open: "other tilesets unproven"): rgm2_block_walkable beyond the Johto tileset.
 * Oracle = the decomp's lab_collision.asm / pokecenter_collision.asm / mart_collision.asm rows read
 * independently (facts only); the verdict is the NW quadrant (first tilecoll field) alone. Tileset ids differ per game (constants: Gold LAB 9 / POKECENTER 6 / MART 0xb, Crystal 0xa / 7 / 0xc); only rows identical in both games are used. Each table has 64 rows
 * (meta_len 0x400), so block 64 refuses. The maps are Elm's Lab (24,5), tileset LAB 0x0a, and the first map
 * the structural sweep finds on tileset POKECENTER 0x07 / MART 0x0c (asserted, never hard-coded). */
typedef struct { uint8_t blk; bool want; const char* what; } WalkCase;
static void walk_cases(const char* name, const RomGbMap2* g, const GbMap2Tileset* ts, const char* tag,
                       const WalkCase* t, size_t n) {
  char buf[96];
  for (size_t i = 0; i < n; i++) {
    bool w = !t[i].want;
    bool rok = rgm2_block_walkable(g, ts, t[i].blk, &w);
    snprintf(buf, sizeof buf, "walkable %s: %s", tag, t[i].what);
    chk(name, buf, rok && w == t[i].want);
  }
  bool w = true;
  snprintf(buf, sizeof buf, "walkable %s: block 64 (past the 64-row table) refuses", tag);
  chk(name, buf, !rgm2_block_walkable(g, ts, 64, &w) && !w);
}
static bool find_tileset_map(const RomGbMap2* g, uint8_t want_ts, GbMap2Map* out) {
  for (int grp = 1; grp <= 40; grp++)
    for (int num = 1; num <= 60; num++)
      if (rgm2_map(g, (uint8_t)grp, (uint8_t)num, out) && out->tileset_id == want_ts) return true;
  return false;
}
static void test_walkable_other_tilesets(const char* rom_file, const char* name, uint8_t ts_lab, uint8_t ts_pc, uint8_t ts_mart) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP walkable-other (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  GbMap2Map mp;
  GbMap2Tileset ts;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "walkable-other: open", false); free(m.buf); return; }
  bool ok = rgm2_map(&g, 24, 5, &mp) && mp.tileset_id == ts_lab && rgm2_tileset(&g, mp.tileset_id, &ts);
  chk(name, "walkable lab: Elm's Lab is the LAB tileset and resolves", ok);
  if (ok) {
    static const WalkCase lab[] = {
      { 1, true, "FLOOR x4" }, { 2, true, "NW FLOOR (SE/SW warp carpet)" }, { 6, true, "NW FLOOR (bottom wall)" },
      { 0xe, true, "NW FLOOR (SE carpet)" }, { 0, false, "WALL x4" }, { 3, false, "WALL x4 (row 3)" },
      { 4, false, "NW WALL (bookshelf below)" }, { 5, false, "NW WALL (floor below)" }, { 9, false, "NW WINDOW" },
    };
    walk_cases(name, &g, &ts, "lab", lab, sizeof lab / sizeof lab[0]);
  }
  ok = find_tileset_map(&g, ts_pc, &mp) && rgm2_tileset(&g, mp.tileset_id, &ts);
  { char lbl[64]; snprintf(lbl, sizeof lbl, "walkable pokecenter: a tileset-%02x map is found and resolves", ts_pc); chk(name, lbl, ok); }
  if (ok) {
    static const WalkCase pc[] = {
      { 4, true, "FLOOR x4" }, { 0xc, true, "FLOOR x4 (row 0c)" }, { 0xd, true, "NW FLOOR (WALL in NE/SE)" },
      { 0x10, true, "NW FLOOR (LADDER SW)" }, { 0x24, true, "NW FLOOR (carpet S)" },
      { 0x23, true, "FLOOR x4 (0x23; row 0x03 is WALL: catches a block-id alias)" },
      { 0, false, "WALL x4" }, { 5, false, "NW COUNTER" }, { 6, false, "NW WALL (COUNTER NE)" },
      { 0xa, false, "NW WALL (DOOR NE)" }, { 0xe, false, "NW WALL (3 FLOOR)" },
    };
    walk_cases(name, &g, &ts, "pokecenter", pc, sizeof pc / sizeof pc[0]);
  }
  ok = find_tileset_map(&g, ts_mart, &mp) && rgm2_tileset(&g, mp.tileset_id, &ts);
  chk(name, "walkable mart: a tileset-0c map is found and resolves", ok);
  if (ok) {
    static const WalkCase mart[] = {
      { 4, true, "FLOOR x4" }, { 6, true, "NW FLOOR (carpet SE)" }, { 0xc, true, "NW FLOOR (COUNTER NE)" }, { 0, false, "WALL x4" }, { 1, false, "NW STAIRCASE" },
      { 0xd, false, "NW COUNTER" }, { 7, false, "NW WALL (FLOOR NE)" },
    };
    walk_cases(name, &g, &ts, "mart", mart, sizeof mart / sizeof mart[0]);
  }
  free(m.buf);
}

/* Step 7 (BACKLOG #91) colour: both anchors hit their expected counts on
 * both ROMs and recover the expected addresses; the PalMap bank comes out
 * $02 on Gold and $13 on Crystal; palette $00 decodes identically in both
 * ROMs; Olivine (group 1) roof day decodes to R7/G11/B15; a mutated anchor
 * byte falls back cleanly (ok=0, every field zeroed), never a guessed
 * address. */
static void test_colour(const char* rom_file, const char* name,
                         uint32_t want_env_ptrs, uint32_t want_bg_pal, uint8_t want_bank,
                         uint32_t palmap_anchor_off) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP colour (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];

  RomGbMap2Colour c;
  bool ok = rgm2_colour_open(&c, rd_mem, &m, m.len, scratch, sizeof scratch);
  chk(name, "colour anchors open", ok);
  if (ok) {
    chk(name, "env_ptrs_off matches oracle", c.env_ptrs_off == want_env_ptrs);
    chk(name, "bg_pal_off matches oracle", c.bg_pal_off == want_bg_pal);
    chk(name, "palmap_bank matches oracle", c.palmap_bank == want_bank);

    uint16_t out4[4]; uint8_t bg_idx;
    /* Force bg_idx=0 indirectly is not possible without walking the real
     * chain; instead cross-check TilesetBGPalette[0] directly (design §7.3's
     * own oracle: R28/G31/B16, R21/G21/B21, R13/G13/B13, R7/G7/B7,
     * byte-identical in both ROMs), bypassing rgm2_colour_palette()'s own
     * environment indirection so this assertion is independent of it. */
    uint8_t pal0[8];
    chk(name, "TilesetBGPalette[0] reads", rd_mem(&m, c.bg_pal_off, pal0, 8));
    uint16_t w0 = (uint16_t)(pal0[0] | (pal0[1] << 8));
    uint16_t w1 = (uint16_t)(pal0[2] | (pal0[3] << 8));
    uint16_t w2 = (uint16_t)(pal0[4] | (pal0[5] << 8));
    uint16_t w3 = (uint16_t)(pal0[6] | (pal0[7] << 8));
    chk(name, "palette $00 color0 R28 G31 B16", (w0 & 0x1F) == 28 && ((w0 >> 5) & 0x1F) == 31 && ((w0 >> 10) & 0x1F) == 16);
    chk(name, "palette $00 color1 R21 G21 B21", (w1 & 0x1F) == 21 && ((w1 >> 5) & 0x1F) == 21 && ((w1 >> 10) & 0x1F) == 21);
    chk(name, "palette $00 color2 R13 G13 B13", (w2 & 0x1F) == 13 && ((w2 >> 5) & 0x1F) == 13 && ((w2 >> 10) & 0x1F) == 13);
    chk(name, "palette $00 color3 R7 G7 B7", (w3 & 0x1F) == 7 && ((w3 >> 5) & 0x1F) == 7 && ((w3 >> 10) & 0x1F) == 7);
    (void)out4; (void)bg_idx;

    /* review-opus D2: LoadMapPals copies BOTH roof words (`ld bc, 4`) into
     * palette slot 6's colours 1 and 2 -- assert both, not just the one
     * this test used to check. Olivine (group 1): morn R14/G17/B31, day
     * R7/G11/B15 (design §7.4's own oracle). New Bark's own group (24):
     * word0 R20/G31/B14, word1 R11/G23/B5 -- an independent second data
     * point so a future regression that swaps/drops a word cannot hide
     * behind Olivine alone. */
    uint16_t roof1[2] = { 0, 0 };
    bool rok1 = rgm2_colour_roof(&c, rd_mem, &m, m.len, /*TOWN*/1, /*group 1 Olivine*/1, roof1);
    chk(name, "Olivine roof resolves", rok1);
    if (rok1) {
      chk(name, "Olivine roof word0 (morn) R14 G17 B31",
          (roof1[0] & 0x1F) == 14 && ((roof1[0] >> 5) & 0x1F) == 17 && ((roof1[0] >> 10) & 0x1F) == 31);
      chk(name, "Olivine roof word1 (day) R7 G11 B15",
          (roof1[1] & 0x1F) == 7 && ((roof1[1] >> 5) & 0x1F) == 11 && ((roof1[1] >> 10) & 0x1F) == 15);
    }

    uint16_t roof24[2] = { 0, 0 };
    bool rok24 = rgm2_colour_roof(&c, rd_mem, &m, m.len, /*TOWN*/1, /*group 24 New Bark*/24, roof24);
    chk(name, "New Bark roof resolves", rok24);
    if (rok24) {
      chk(name, "New Bark roof word0 R20 G31 B14",
          (roof24[0] & 0x1F) == 20 && ((roof24[0] >> 5) & 0x1F) == 31 && ((roof24[0] >> 10) & 0x1F) == 14);
      chk(name, "New Bark roof word1 R11 G23 B5",
          (roof24[1] & 0x1F) == 11 && ((roof24[1] >> 5) & 0x1F) == 23 && ((roof24[1] >> 10) & 0x1F) == 5);
    }

    chk(name, "roof refuses outside TOWN/ROUTE",
        !rgm2_colour_roof(&c, rd_mem, &m, m.len, /*INDOOR*/3, 1, roof1));

    /* review-opus D1 regression guard: the override must gate on the PalMap
     * NIBBLE (the loop index gbmap2_colour_setup() iterates, 0-7), never on
     * bg_idx (the outdoor DAY row is $08,$09,$0a,$28,$0c,$0d,$0e,$0f -- 6 is
     * never among them, so a bg_idx==6 gate is permanently dead on every
     * TOWN/ROUTE map). This test can't reach into pdna_gbmap2.c's own
     * static function, so it re-asserts the FACT the fix depends on: no
     * palette_index in 0-7 resolves to bg_idx 6 under New Bark's own TOWN
     * environment on either ROM -- confirming a bg_idx==6 gate really is
     * unreachable, and the fix's own p==6 gate is the only correct one. */
    {
      int any_bg_idx_6 = 0;
      for (uint8_t pidx = 0; pidx < 8; pidx++) {
        uint16_t tmp4[4]; uint8_t bg_idx = 0;
        if (rgm2_colour_palette(&c, rd_mem, &m, m.len, /*TOWN*/1, pidx, tmp4, &bg_idx) && bg_idx == 6u)
          any_bg_idx_6 = 1;
      }
      chk(name, "D1 regression guard: bg_idx==6 never occurs under TOWN (confirms the old gate was dead)",
          !any_bg_idx_6);
    }

    /* review-opus D3: the whole-PalMap bulk read must agree with the
     * existing per-nibble reader on every raw tile id New Bark's own
     * tileset actually defines, and must fail closed (zero-filled) on a
     * bad pal_off. */
    {
      RomGbMap2 g2; GbMap2Map map2; GbMap2Tileset ts2;
      bool g2ok = rgm2_open(&g2, rd_mem, &m, m.len, scratch, sizeof scratch) &&
                  rgm2_map(&g2, 24, 4, &map2) && rgm2_tileset(&g2, map2.tileset_id, &ts2);
      chk(name, "D3 setup: New Bark map+tileset resolve", g2ok);
      if (g2ok) {
        uint8_t bulk[128];
        bool bok = rgm2_colour_palmap(&c, rd_mem, &m, m.len, ts2.pal_off, bulk);
        chk(name, "D3 whole-PalMap bulk read succeeds", bok);
        if (bok) {
          int mismatch = 0;
          for (int raw = 0; raw < 32; raw++) {
            uint8_t nib_single = 0;
            rgm2_colour_nibble(&c, rd_mem, &m, m.len, ts2.pal_off, (uint8_t)raw, &nib_single);
            uint8_t b = bulk[raw >> 1];
            uint8_t nib_bulk = (raw & 1) ? (uint8_t)((b >> 4) & 0x0F) : (uint8_t)(b & 0x0F);
            if (nib_bulk != nib_single) mismatch = 1;
          }
          chk(name, "D3 bulk PalMap agrees with the per-nibble reader (raw ids 0-31)", !mismatch);
        }
        RomGbMap2Colour unopened;
        memset(&unopened, 0, sizeof unopened);
        uint8_t bad[128];
        chk(name, "D3 bulk PalMap fails closed on an unopened colour struct (ok=0)",
            !rgm2_colour_palmap(&unopened, rd_mem, &m, m.len, ts2.pal_off, bad));
        chk(name, "D3 bulk PalMap zero-fills its output on that failure",
            bad[0] == 0 && bad[64] == 0 && bad[127] == 0);
      }
    }
  }

  /* Mutate the PalMap-consumer anchor's own first concrete byte (its own
   * `21` opcode, at the oracle offset the caller passes -- independently
   * re-derived, same posture as test_negative_controls' hardcoded a1_off/
   * a3_off) -- must fall back cleanly, every field zeroed, never a guessed
   * address. This anchor's "exactly 2 hits, same bank" rule means mutating
   * ONE of the two copies drops the count to 1, which must ALSO refuse
   * (not silently accept the surviving one). */
  if (palmap_anchor_off < m.len) {
    static uint8_t scratch2[4096];
    uint8_t save = m.buf[palmap_anchor_off];
    m.buf[palmap_anchor_off] ^= 0xFFu;
    RomGbMap2Colour cm;
    bool mok = rgm2_colour_open(&cm, rd_mem, &m, m.len, scratch2, sizeof scratch2);
    chk(name, "mutated PalMap-consumer anchor (1 of 2) falls back cleanly", !mok);
    chk(name, "mutated PalMap-consumer anchor zeros every field",
        cm.env_ptrs_off == 0 && cm.bg_pal_off == 0 && cm.roof_pals_off == 0 &&
        cm.palmap_bank == 0 && cm.ok == 0);
    m.buf[palmap_anchor_off] = save;
  }

  free(m.buf);
}

/* ===================== P472-X2: events block + seams ===================== *
 * Per-map counts: the TR lane's table (warps, coord events, bg events, object
 * events of every map reachable by connections), hard-coded so the test needs
 * only the ROMs. The events block's position is pinned to the decomp symbol
 * <Map>_MapEvents (numbers only) when the .sym is present. */
static const struct { uint8_t group, number, warps, coords, bgs, objs; } X2_GOLD[] = {
  {1,12,2,0,2,6}, {1,13,2,0,4,9}, {1,14,11,2,6,4}, {2,5,5,0,5,8}, {2,6,1,0,3,10}, {2,7,5,2,4,4}, {4,9,15,0,8,6}, {5,8,1,0,2,12}, {5,9,3,0,1,6}, {5,10,8,0,7,9}, {6,5,1,0,2,6}, {6,6,1,0,1,3}, {6,7,0,0,0,3}, {6,8,1,0,4,1}, {7,12,1,0,2,4}, {7,13,1,0,2,6}, {7,14,2,0,2,0}, {7,15,0,0,0,1}, {7,16,1,2,2,11}, {7,17,6,0,9,6}, {8,6,1,0,1,2}, {8,7,8,2,9,11}, {9,5,5,0,3,8}, {9,6,2,0,5,12}, {10,1,4,2,6,14}, {10,2,3,0,2,11}, {10,3,4,0,4,7}, {10,4,0,0,2,7}, {10,5,9,0,7,8}, {11,1,5,0,5,12}, {11,2,15,0,11,14}, {12,1,2,0,1,1}, {12,2,0,0,2,5}, {12,3,10,0,8,6}, {13,1,0,0,1,3}, {13,2,3,0,4,2}, {14,1,1,0,1,4}, {14,2,5,0,7,5}, {17,1,0,0,4,5}, {17,2,0,0,0,4}, {17,3,2,0,1,7}, {17,4,2,0,1,2}, {17,5,11,0,8,4}, {18,1,2,0,2,6}, {18,2,1,0,3,6}, {18,3,1,0,1,2}, {18,4,7,0,6,4}, {19,1,2,0,2,0}, {19,2,2,0,3,0}, {21,1,2,0,2,0}, {21,2,5,0,1,0}, {21,3,2,0,2,4}, {21,4,9,0,8,9}, {22,1,0,0,2,9}, {22,2,4,0,1,10}, {22,3,6,0,7,10}, {23,1,5,0,6,8}, {23,2,1,0,1,0}, {23,3,5,0,6,4}, {24,1,3,0,1,8}, {24,2,3,2,1,9}, {24,3,1,2,2,8}, {24,4,4,2,4,3}, {25,1,4,0,2,1}, {25,2,15,0,8,8}, {26,1,2,0,5,10}, {26,2,3,0,2,7}, {26,3,5,2,4,5}
};
static const struct { uint8_t group, number, warps, coords, bgs, objs; } X2_CRYSTAL[] = {
  {1,12,2,0,2,7}, {1,13,2,0,4,10}, {1,14,11,2,7,4}, {2,5,5,1,5,9}, {2,6,1,0,3,11}, {2,7,5,2,4,4}, {4,9,15,0,8,7}, {5,8,1,0,2,13}, {5,9,3,0,1,6}, {5,10,8,0,7,9}, {6,5,1,0,2,6}, {6,6,1,0,1,3}, {6,7,0,0,0,3}, {6,8,1,0,4,1}, {7,12,1,0,2,4}, {7,13,1,0,2,6}, {7,14,2,0,2,0}, {7,15,0,0,0,1}, {7,16,1,2,2,11}, {7,17,6,0,9,6}, {8,6,1,0,1,3}, {8,7,8,3,9,12}, {9,5,5,0,3,8}, {9,6,2,0,5,12}, {10,1,4,2,6,14}, {10,2,3,0,2,11}, {10,3,4,2,4,9}, {10,4,0,0,2,7}, {10,5,9,0,7,8}, {11,1,5,0,5,13}, {11,2,15,0,12,15}, {12,1,2,0,1,3}, {12,2,0,0,2,5}, {12,3,10,0,8,6}, {13,1,0,0,1,3}, {13,2,3,0,4,2}, {14,1,1,0,1,4}, {14,2,5,0,7,5}, {17,1,0,0,4,5}, {17,2,0,0,0,4}, {17,3,2,0,1,7}, {17,4,2,0,1,2}, {17,5,11,0,8,4}, {18,1,2,0,2,6}, {18,2,1,0,3,6}, {18,3,1,0,1,2}, {18,4,7,0,6,4}, {19,1,2,0,2,0}, {19,2,2,0,3,0}, {21,1,2,0,2,0}, {21,2,5,0,1,0}, {21,3,2,0,2,4}, {21,4,9,0,8,9}, {22,1,1,0,2,12}, {22,2,4,0,1,10}, {22,3,7,1,8,12}, {23,1,5,0,6,8}, {23,2,1,0,1,0}, {23,3,5,0,6,4}, {24,1,3,0,1,8}, {24,2,3,2,1,9}, {24,3,1,2,2,8}, {24,4,4,2,4,3}, {25,1,4,0,2,1}, {25,2,15,0,8,8}, {26,1,2,0,5,11}, {26,2,3,0,2,7}, {26,3,5,2,4,5}
};

static bool sym_off(const char* sympath, const char* label, uint32_t* out) {
  FILE* f = fopen(sympath, "r");
  char line[256];
  if (!f) return false;
  size_t ll = strlen(label);
  while (fgets(line, sizeof line, f)) {
    unsigned bank, addr; char name[128];
    if (sscanf(line, "%x:%x %127s", &bank, &addr, name) != 3) continue;
    if (strlen(name) == ll && memcmp(name, label, ll) == 0) {
      *out = (addr < 0x4000u) ? addr : bank * 0x4000u + (addr - 0x4000u);
      fclose(f);
      return true;
    }
  }
  fclose(f);
  return false;
}

static void seam_pin(const char* who, const RomGbMap2* g, const GbMap2Map* src, uint8_t dir,
                     uint8_t sx, uint8_t sy, uint8_t want_group, uint8_t want_num, int wx, int wy) {
  static const uint8_t bit[4] = { 3, 2, 1, 0 };
  uint8_t idx = 0; int found = 0;
  for (uint8_t d = 0; d < 4; d++) {
    if (!(src->conn_mask & (1u << bit[d]))) continue;
    if (d == dir) {
      GbMap2Map tgt; uint8_t ox = 0, oy = 0;
      found = 1;
      chk(who, "target group/number", src->conn[idx].group == want_group && src->conn[idx].number == want_num);
      chk(who, "target parses", rgm2_map(g, want_group, want_num, &tgt));
      bool ok = gbmap_seam_land(dir, src->conn[idx].y, src->conn[idx].x, sx, sy, tgt.width, tgt.height, &ox, &oy);
      if (wx < 0) chk(who, "landing refused (outside target)", !ok);
      else chk(who, "landing", ok && ox == wx && oy == wy);
    }
    idx++;
  }
  chk(who, "connection exists", found);
}

static void test_x2_game(const char* rom_file, const char* name, const char* sympath,
                         const char* nbt_label, int gold) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "open", 0); free(m.buf); return; }
  printf("  [%s] sizeof(GbMap2Events)=%zu\n", name, sizeof(GbMap2Events));
  const int n = 68;
  for (int i = 0; i < n; i++) {
    uint8_t gr = gold ? X2_GOLD[i].group : X2_CRYSTAL[i].group, nu = gold ? X2_GOLD[i].number : X2_CRYSTAL[i].number;
    uint8_t ew = gold ? X2_GOLD[i].warps : X2_CRYSTAL[i].warps, ec = gold ? X2_GOLD[i].coords : X2_CRYSTAL[i].coords;
    uint8_t eb = gold ? X2_GOLD[i].bgs : X2_CRYSTAL[i].bgs, eo = gold ? X2_GOLD[i].objs : X2_CRYSTAL[i].objs;
    char who[48]; snprintf(who, sizeof who, "%s map %u:%u", name, gr, nu);
    GbMap2Events ev; uint8_t o13[13], b5[5];
    if (!rgm2_events(&g, gr, nu, &ev)) { chk(who, "events parse", 0); continue; }
    chk(who, "warps == tsv", ev.n_warps == ew);
    chk(who, "coord events == tsv", ev.n_coords == ec);
    chk(who, "bg events == tsv", ev.n_bgs == eb);
    chk(who, "objects == tsv", ev.n_objs == eo);
    chk(who, "objects <= 15", ev.n_objs <= ROM_GBMAP2_MAX_OBJECTS);
    chk(who, "lists are contiguous 2+1+5w+1+8c+1+5b+1",
        ev.objs_off == ev.events_off + 2u + 1u + 5u * ev.n_warps + 1u + 8u * ev.n_coords + 1u + 5u * ev.n_bgs + 1u);
    chk(who, "obj_ptr = 0x4000 + off % 0x4000", ev.obj_ptr == 0x4000u + (ev.objs_off % 0x4000u) && ev.obj_bank == ev.objs_off / 0x4000u);
    for (uint8_t k = 0; k < ev.n_objs; k++) {
      chk(who, "object event reads 13 B = ROM", rgm2_object_event(&g, &ev, k, o13) && memcmp(o13, m.buf + ev.objs_off + 13u * k, 13) == 0);
      chk(who, "object sprite id non-zero", o13[0] != 0);
    }
    for (uint8_t k = 0; k < ev.n_bgs; k++)
      chk(who, "bg event reads 5 B = ROM", rgm2_bg_event(&g, &ev, k, b5) && memcmp(b5, m.buf + ev.bgs_off + 5u * k, 5) == 0);
    chk(who, "object index past count refused", !rgm2_object_event(&g, &ev, ev.n_objs, o13));
    chk(who, "bg index past count refused", !rgm2_bg_event(&g, &ev, ev.n_bgs, b5));
  }
  /* New Bark Town (24:4): the events pointer against the decomp symbol */
  {
    GbMap2Events ev; uint32_t so; uint8_t o13[13];
    chk(name, "NBT events", rgm2_events(&g, 24, 4, &ev));
    if (sym_off(sympath, nbt_label, &so)) {
      chk(name, "NBT events block == sym <NewBarkTown_MapEvents>", ev.events_off == so);
      uint32_t want = so + 2u + (1u + 5u * m.buf[so + 2]);
      uint32_t nc = m.buf[want];  want += 1u + 8u * nc;
      uint32_t nb = m.buf[want];  want += 1u + 5u * nb;
      want += 1u;   /* the object count byte */
      chk(name, "NBT first object == sym-derived offset", ev.objs_off == want);
      chk(name, "NBT obj_ptr == 0x4000 + (that % 0x4000)", ev.obj_ptr == 0x4000u + (want % 0x4000u));
      chk(name, "NBT obj_bank", ev.obj_bank == want / 0x4000u);
    } else printf("  [%s] (no .sym: NBT pinned by count/bytes only)\n", name);
    chk(name, "NBT first object bytes", rgm2_object_event(&g, &ev, 0, o13) && o13[0] == 0x29 && o13[1] == 0x0C && o13[2] == 0x0A);
    chk(name, "NBT has 4 warps 2 coord 4 bg 3 objects", ev.n_warps == 4 && ev.n_coords == 2 && ev.n_bgs == 4 && ev.n_objs == 3);
  }
  /* seam landings (trace sec. 2), conn y/x from the ROM records; start cells on the edge row y=0 */
  {
    GbMap2Map nb, r29, r27, r26;
    chk(name, "maps", rgm2_map(&g, 24, 4, &nb) && rgm2_map(&g, 24, 3, &r29) && rgm2_map(&g, 24, 2, &r27) && rgm2_map(&g, 24, 1, &r26));
    seam_pin("NBT W -> Route 29", &g, &nb, GBMAP_SEAM_W, 0, 0, 24, 3, 59, 0);
    seam_pin("NBT E -> Route 27", &g, &nb, GBMAP_SEAM_E, 19, 0, 24, 2, 0, 0);
    seam_pin("Route 29 W -> Cherrygrove", &g, &r29, GBMAP_SEAM_W, 0, 0, 26, 3, 39, 0);
    seam_pin("Route 27 E -> Route 26", &g, &r27, GBMAP_SEAM_E, 79, 0, 24, 1, 0, 90);
    seam_pin("Route 26 W at y=0 -> outside", &g, &r26, GBMAP_SEAM_W, 0, 0, 24, 2, -1, -1);
  }
  free(m.buf);
}


/* ===================== P472-M1 part B: the save-flag readers ===================== *
 * ORACLE (independent of rgm2_events and of the readers): every `<Name>_MapEvents` label of the decomp's symbol file
 * is one map's events block (368 on Gold, 388 on Crystal = the map_const lines of constants/map_constants.asm);
 * this test decodes each block with its OWN byte walk (2 header bytes, then count + 5 B warps, count + 8 B coords,
 * count + 5 B bg events, count + 13 B objects) and counts item balls / trainers / hidden items from the bytes.
 * Flag numbers come from counting constants/event_flags.asm (const +1, const_skip +1, const_next N = N). */
static bool sym_next(FILE* f, uint32_t* off, char* name, size_t ncap) {
  char line[256];
  while (fgets(line, sizeof line, f)) {
    unsigned bank, addr; char nm[128];
    if (sscanf(line, "%x:%x %127s", &bank, &addr, nm) != 3) continue;
    *off = (addr < 0x4000u) ? addr : bank * 0x4000u + (addr - 0x4000u);
    snprintf(name, ncap, "%s", nm);
    return true;
  }
  return false;
}

static int flag_num(const char* asmpath, const char* want) {
  FILE* f = fopen(asmpath, "r");
  char line[256];
  int v = 0, hit = -1;
  if (!f) return -1;
  size_t wl = strlen(want);
  while (fgets(line, sizeof line, f)) {
    const char* p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (!strncmp(p, "const_skip", 10)) { v++; continue; }
    if (!strncmp(p, "const_next ", 11)) { v = atoi(p + 11); continue; }
    if (strncmp(p, "const ", 6)) continue;
    p += 6;
    if (!strncmp(p, want, wl) && (p[wl] == 0 || p[wl] == '\n' || p[wl] == ' ' || p[wl] == ';' || p[wl] == '\r')) hit = v;
    v++;
  }
  fclose(f);
  return hit;
}

typedef struct { int blocks, balls, trainers, hidden, people, trainer_own; } OracleCounts;

static OracleCounts oracle_counts(const Mem* m, const char* sympath) {
  OracleCounts c; memset(&c, 0, sizeof c);
  FILE* f = fopen(sympath, "r");
  uint32_t off; char name[128];
  if (!f) return c;
  while (sym_next(f, &off, name, sizeof name)) {
    size_t n = strlen(name);
    if (n < 10 || strcmp(name + n - 10, "_MapEvents") != 0) continue;
    uint32_t p = off + 2u;
    uint32_t nw = m->buf[p++]; p += nw * 5u;
    uint32_t nc = m->buf[p++]; p += nc * 8u;
    uint32_t nb = m->buf[p++];
    for (uint32_t i = 0; i < nb; i++) if (m->buf[p + i * 5u + 2u] == 7u) c.hidden++;
    p += nb * 5u;
    uint32_t no = m->buf[p++];
    for (uint32_t i = 0; i < no; i++) {
      const uint8_t* o = m->buf + p + i * 13u;
      unsigned t = o[7] & 0x0Fu;
      unsigned fl = o[11] | ((unsigned)o[12] << 8);
      if (t == 1u && fl != 0xFFFFu) c.balls++;
      else if (t == 2u && (o[9] | (o[10] << 8)) >= 0x4000) { c.trainers++; if (fl != 0xFFFFu) c.trainer_own++; }   /* a home-bank script has no trainer header; its own hide flag also lists as a person (gb_maplist2.c) */
      else if (t != 1u && fl != 0xFFFFu) c.people++;
    }
    c.blocks++;
  }
  fclose(f);
  return c;
}

/* Walk every map the located tables define; calls back per map with its events. */
typedef struct { int balls, trainers, hidden, people; } ReaderCounts;

static void reader_counts(const RomGbMap2* g, Mem* m, ReaderCounts* rc,
                          void (*each)(void* u, const RomGbMap2* g, uint8_t gr, uint8_t nu, const GbMap2Events* ev), void* u) {
  uint32_t counts[64];
  memset(rc, 0, sizeof *rc);
  derive_group_counts(m, g, counts);
  for (uint32_t gi = 0; gi < g->n_groups; gi++)
    for (uint32_t n = 1; n <= counts[gi]; n++) {
      GbMap2Events ev; uint8_t item, tg, ti, ty; uint16_t fl;
      if (!rgm2_events(g, (uint8_t)(gi + 1), (uint8_t)n, &ev)) continue;
      for (uint8_t i = 0; i < ev.n_objs; i++) {
        if (rgm2_itemball(g, &ev, i, &item, &fl)) rc->balls++;
        else if (rgm2_trainer(g, &ev, i, &fl, &tg, &ti)) rc->trainers++;
        else if (rgm2_object_flag(g, &ev, i, &fl, &ty) && ty != 1u && fl != 0xFFFFu) rc->people++;   /* incl. a trainer-typed object with no header */
      }
      for (uint8_t i = 0; i < ev.n_bgs; i++) if (rgm2_hidden_item(g, &ev, i, &item, &fl)) rc->hidden++;
      if (each) each(u, g, (uint8_t)(gi + 1), (uint8_t)n, &ev);
    }
}

typedef struct {
  uint32_t want_events_off;   /* Route 29 / Route 30 events block (sym) */
  int ball_flag, trainer_flag, hidden_flag;
  uint32_t ball_item_off, trainer_hdr_off, hidden_data_off;
  int found_ball, found_trainer, found_hidden, ball_in_route29;
  uint8_t ball_item, hid_item;
} Spot;

static void spot_each(void* u, const RomGbMap2* g, uint8_t gr, uint8_t nu, const GbMap2Events* ev) {
  Spot* sp = (Spot*)u;
  (void)gr; (void)nu;
  for (uint8_t i = 0; i < ev->n_objs; i++) {
    uint8_t it, tg, ti, o[13]; uint16_t fl;
    if (rgm2_itemball(g, ev, i, &it, &fl) && (int)fl == sp->ball_flag) {
      sp->found_ball++; sp->ball_item = it;
      if (ev->events_off == sp->want_events_off) sp->ball_in_route29 = 1;
      if (rgm2_object_event(g, ev, i, o)) {
        uint32_t so = (uint32_t)ev->obj_bank * 0x4000u + (uint32_t)((o[9] | (o[10] << 8)) - 0x4000u);
        if (so != sp->ball_item_off) sp->found_ball += 100;   /* script pointer must land on the sym label */
      }
    }
    if (rgm2_trainer(g, ev, i, &fl, &tg, &ti) && (int)fl == sp->trainer_flag) {
      sp->found_trainer++;
      if (rgm2_object_event(g, ev, i, o)) {
        uint32_t so = (uint32_t)ev->obj_bank * 0x4000u + (uint32_t)((o[9] | (o[10] << 8)) - 0x4000u);
        if (so != sp->trainer_hdr_off) sp->found_trainer += 100;
      }
    }
  }
  for (uint8_t i = 0; i < ev->n_bgs; i++) {
    uint8_t it, b[5]; uint16_t fl;
    if (rgm2_hidden_item(g, ev, i, &it, &fl) && (int)fl == sp->hidden_flag) {
      sp->found_hidden++; sp->hid_item = it;
      if (rgm2_bg_event(g, ev, i, b)) {
        uint32_t so = (uint32_t)ev->obj_bank * 0x4000u + (uint32_t)((b[3] | (b[4] << 8)) - 0x4000u);
        if (so != sp->hidden_data_off) sp->found_hidden += 100;
      }
    }
  }
}

static void test_p472_flags(const char* rom_file, const char* name, const char* sympath,
                            const char* flagspath, const char* mapconstpath, int want_maps) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "open", 0); free(m.buf); return; }

  /* map count: the structural walk, the symbol file's _MapEvents labels and the decomp's map_const lines agree */
  uint32_t gc[64];
  uint32_t total_maps = derive_group_counts(&m, &g, gc);
  int mapconst = 0;
  { FILE* f = fopen(mapconstpath, "r"); char line[256];
    if (f) { while (fgets(line, sizeof line, f)) if (!strncmp(line, "\tmap_const ", 11)) mapconst++; fclose(f); } }
  OracleCounts oc = oracle_counts(&m, sympath);
  printf("  [%s] maps: rom walk %u, _MapEvents labels %d, map_const lines %d\n", name, total_maps, oc.blocks, mapconst);
  chk(name, "map count == the _MapEvents labels", (int)total_maps == oc.blocks);
  chk(name, "map count == map_const lines", (int)total_maps == mapconst);
  chk(name, "map count == the pinned total", (int)total_maps == want_maps);

  /* totals */
  Spot sp; memset(&sp, 0, sizeof sp);
  sp.ball_flag = flag_num(flagspath, "EVENT_ROUTE_29_POTION");
  sp.trainer_flag = flag_num(flagspath, "EVENT_BEAT_YOUNGSTER_JOEY");
  sp.hidden_flag = flag_num(flagspath, "EVENT_ROUTE_30_HIDDEN_POTION");
  chk(name, "flag numbers found in event_flags.asm", sp.ball_flag > 0 && sp.trainer_flag > 0 && sp.hidden_flag > 0);
  chk(name, "route29 events sym", sym_off(sympath, "Route29_MapEvents", &sp.want_events_off));
  chk(name, "route29 potion sym", sym_off(sympath, "Route29Potion", &sp.ball_item_off));
  chk(name, "joey trainer sym", sym_off(sympath, "TrainerYoungsterJoey", &sp.trainer_hdr_off));
  chk(name, "route30 hidden potion sym", sym_off(sympath, "Route30HiddenPotion", &sp.hidden_data_off));
  ReaderCounts rc;
  reader_counts(&g, &m, &rc, spot_each, &sp);
  printf("  [%s] item balls %d (oracle %d)  trainers %d (%d)  hidden %d (%d)  people %d (%d)\n", name,
         rc.balls, oc.balls, rc.trainers, oc.trainers, rc.hidden, oc.hidden, rc.people, oc.people);
  chk(name, "item balls == oracle count", rc.balls == oc.balls && rc.balls > 50);
  chk(name, "trainers == oracle count", rc.trainers == oc.trainers && rc.trainers > 100);
  chk(name, "hidden items == oracle count", rc.hidden == oc.hidden && rc.hidden > 30);
  chk(name, "people == oracle count", rc.people == oc.people && rc.people > 100);
  /* P472 M1-1 / FX2 D3: the Gb map lists' PEOPLE total (host_gbmaplist2_test pins 321 Gold, 371 Crystal) is these two oracle counts summed */
  printf("  [%s] oracle people + trainers' own flags = %d + %d = %d\n", name, oc.people, oc.trainer_own, oc.people + oc.trainer_own);
  chk(name, "people + trainer own-flag == the gb map list pin (321 Gold / 371 Crystal)", oc.people + oc.trainer_own == (strcmp(name, "Gold") == 0 ? 321 : 371));

  /* spot rows: Route 29's Potion ball, Youngster Joey, Route 30's hidden Potion: flag, script pointer, item */
  chk(name, "spot item ball: one row, flag EVENT_ROUTE_29_POTION, in Route 29, script ptr on its label",
      sp.found_ball == 1 && sp.ball_in_route29);
  chk(name, "spot item ball: item == the label's data byte", sp.ball_item == m.buf[sp.ball_item_off] && sp.ball_item != 0);
  chk(name, "spot trainer: flag EVENT_BEAT_YOUNGSTER_JOEY, header on its label",
      sp.found_trainer == 1 && (m.buf[sp.trainer_hdr_off] | (m.buf[sp.trainer_hdr_off + 1] << 8)) == sp.trainer_flag);
  chk(name, "spot hidden item: flag EVENT_ROUTE_30_HIDDEN_POTION, bg script ptr on its label, item == data byte 2",
      sp.found_hidden == 1 && sp.hid_item == m.buf[sp.hidden_data_off + 2]);

  /* refusals */
  GbMap2Events ev; uint8_t it = 7; uint16_t fl = 7, fl2; uint8_t ty;
  chk(name, "events (24,4)", rgm2_events(&g, 24, 4, &ev));
  chk(name, "no item ball past the object count", !rgm2_itemball(&g, &ev, ev.n_objs, &it, &fl) && it == 0 && fl == 0);
  chk(name, "no hidden item past the bg count", !rgm2_hidden_item(&g, &ev, ev.n_bgs, &it, &fl));
  chk(name, "no trainer past the object count", !rgm2_trainer_flag(&g, &ev, ev.n_objs, &fl));
  chk(name, "NBT object 0 is not a ball, trainer", !rgm2_itemball(&g, &ev, 0, &it, &fl) && !rgm2_trainer_flag(&g, &ev, 0, &fl));
  chk(name, "NBT object 0 type read", rgm2_object_flag(&g, &ev, 0, &fl2, &ty));
  chk(name, "NBT bg 0 is not a hidden item", ev.n_bgs > 0 && !rgm2_hidden_item(&g, &ev, 0, &it, &fl));
  chk(name, "NULL guards", !rgm2_itemball(&g, 0, 0, &it, &fl) && !rgm2_trainer_flag(&g, &ev, 0, 0) && !rgm2_hidden_item(0, &ev, 0, &it, &fl));
  free(m.buf);
}

/* B509-L2: the engine-flag locator + daily gate. ORACLE: wDailyFlags1's address from the decomp .sym (independent of the
 * code-shape anchors), the 8 daily bits in order, and a pinned count of daily-gated objects over every map. */
static void test_engine(const char* rom_file, const char* name, const char* sympath, bool crystal,
                        unsigned want_addr, int want_rows_min, unsigned want_gated) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "open", 0); free(m.buf); return; }
  GbEngineFlags e;
  chk(name, "engine locator ok", rgm2_engine_open(&g, scratch, sizeof scratch, &e) && e.ok);
  chk(name, "wDailyFlags1 address (shape) == the .sym's", e.daily_addr == want_addr);
  { /* the .sym oracle: bank 01 wDailyFlags1 line */
    FILE* f = fopen(sympath, "r"); char line[256]; unsigned a = 0; int hit = 0;
    while (f && fgets(line, sizeof line, f)) {
      unsigned b, ad; char nm[96];
      if (sscanf(line, "%x:%x %95s", &b, &ad, nm) == 3 && !strcmp(nm, "wDailyFlags1")) { a = ad; hit++; }
    }
    if (f) fclose(f);
    chk(name, "sym has one wDailyFlags1 == shape result", hit == 1 && a == e.daily_addr);
  }
  chk(name, "table rows plausible", (int)e.n_rows >= want_rows_min);
  int nbit[16] = {0}, ndaily = 0;
  for (uint16_t i = 0; i < e.n_rows; i++) {
    int b = rgm2_engine_daily_bit(&g, &e, i);
    if (b >= 0) { chk(name, "daily bit in 0..15", b < 16); nbit[b & 15]++; ndaily++; }
  }
  int each1 = 1; for (int b = 0; b < 16; b++) if (nbit[b] > 1) each1 = 0;
  chk(name, "no daily bit has two table rows", each1);
  chk(name, "wDailyFlags1 bits 0..7 all present", nbit[0] && nbit[1] && nbit[2] && nbit[3] && nbit[4] && nbit[5] && nbit[6] && nbit[7]);
  chk(name, "daily bit of an out-of-table index is -1", rgm2_engine_daily_bit(&g, &e, 60000) == -1);
  uint32_t gc[64]; derive_group_counts(&m, &g, gc);
  unsigned gated = 0;
  for (uint32_t gi = 0; gi < g.n_groups; gi++)
    for (uint32_t nu = 1; nu <= gc[gi]; nu++) {
      GbMap2Events ev;
      if (!rgm2_events(&g, (uint8_t)(gi + 1u), (uint8_t)nu, &ev)) continue;
      for (uint8_t i = 0; i < ev.n_objs; i++) {
        uint8_t bit = 99;
        if (rgm2_daily_gate(&g, &e, &ev, i, crystal, &bit)) { gated++; chk(name, "gate bit < 16", bit < 16); }
      }
    }
  printf("  [%s] daily bits in table %d, daily-gated objects %u (pin %u)\n", name, ndaily, gated, want_gated);
  chk(name, "daily-gated object count pinned", gated == want_gated);
  free(m.buf);
}


/* ===================== B533-B: script trainers (gym leaders, the Elite Four, rivals) ===================== *
 * A script object that loads a trainer, starts the battle and sets one flag F after it. Synthetic scripts pin every refusal and the
 * STORY / PLAIN split; the corpus pass pins the accepted set per game against constants/event_flags.asm (EVENT_BEAT_* by NAME). */
typedef struct { uint8_t* buf; uint32_t len; } SynMem;
static bool syn_rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const SynMem* m = (const SynMem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}
/* A 64 KB image with one object (bank 1, record at 0x4100, type byte `type`) whose script is `sc[0..n)` at 0x5000. */
static bool syn_trainer(const uint8_t* sc, unsigned n, bool crystal, uint8_t type, uint16_t* flag, uint8_t* tg, uint8_t* ti, uint8_t* story) {
  static uint8_t img[0x10000];
  memset(img, 0xFF, sizeof img);
  memset(img + 0x4100, 0, ROM_GBMAP2_OBJ_LEN);
  img[0x4100 + 7] = type; img[0x4100 + 9] = 0x00; img[0x4100 + 10] = 0x50;
  memcpy(img + 0x5000, sc, n);
  SynMem sm = { img, sizeof img };
  RomGbMap2 g; memset(&g, 0, sizeof g);
  g.read = syn_rd; g.ctx = &sm; g.size = sizeof img; g.ok = 1;
  GbMap2Events ev; memset(&ev, 0, sizeof ev);
  ev.objs_off = 0x4100; ev.obj_bank = 1; ev.n_objs = 1;
  return rgm2_script_trainer(&g, &ev, 0, crystal, flag, tg, ti, story);
}
static bool syn_gift(const uint8_t* sc, unsigned n, bool crystal, GbGift* gf) {
  static uint8_t img[0x10000];
  memset(img, 0xFF, sizeof img);
  memset(img + 0x4100, 0, ROM_GBMAP2_OBJ_LEN);
  img[0x4100 + 9] = 0x00; img[0x4100 + 10] = 0x50;
  memcpy(img + 0x5000, sc, n);
  SynMem sm = { img, sizeof img };
  RomGbMap2 g; memset(&g, 0, sizeof g);
  g.read = syn_rd; g.ctx = &sm; g.size = sizeof img; g.ok = 1;
  GbMap2Events ev; memset(&ev, 0, sizeof ev);
  ev.objs_off = 0x4100; ev.obj_bank = 1; ev.n_objs = 1;
  return rgm2_gift_walk(&g, &ev, 0, crystal, gf);
}
/* tiny assembler: ops are appended into a script buffer */
typedef struct { uint8_t b[400]; unsigned n; bool cr; } Sx;
static void sx_b(Sx* x, unsigned v) { x->b[x->n++] = (uint8_t)v; }
static void sx_w(Sx* x, unsigned op, unsigned a) { sx_b(x, op); sx_b(x, a & 0xFFu); sx_b(x, a >> 8); }
static void sx_load(Sx* x, unsigned g, unsigned i) { sx_w(x, x->cr ? 0x5Eu : 0x5Du, g | (i << 8)); }
static void sx_battle(Sx* x) { sx_b(x, x->cr ? 0x5Fu : 0x5Eu); }
static void sx_setev(Sx* x, unsigned f) { sx_w(x, 0x33u, f); }
static void sx_end(Sx* x) { sx_b(x, x->cr ? 0x91u : 0x90u); }
static void sx_chk(Sx* x, unsigned f) { sx_w(x, 0x31u, f); }
static void sx_iftrue(Sx* x, unsigned at) { sx_w(x, 0x09u, 0x5000u + at); }
static void sx_fix(Sx* x, unsigned from) { x->b[from + 4] = (uint8_t)((0x5000u + x->n) & 0xFFu); x->b[from + 5] = (uint8_t)((0x5000u + x->n) >> 8); }   /* the iftrue at `from` jumps to the end */

static void test_script_synthetic(bool crystal, const char* name) {
  Sx x; uint16_t f; uint8_t tg, ti, st;
  /* beat flag only -> PLAIN */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "script trainer: load, battle, setevent F, end -> accepted, F + trainer pair, PLAIN",
      syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234 && tg == 7 && ti == 3 && st == 0);
  /* an object that is not a plain script object (type 2 = trainer-typed) is not walked */
  chk(name, "a trainer-typed object is not a script trainer", !syn_trainer(x.b, x.n, crystal, 2, &f, &tg, &ti, &st));
  /* STORY by a flag write only (M8) */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_w(&x, 0x35u, 77); sx_end(&x);
  chk(name, "STORY by a setflag-style write after F only", syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234 && st == 1);
  /* STORY by a give only (M8) */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_w(&x, 0x1Fu, 0x0105u); sx_end(&x);
  chk(name, "STORY by a give after F only", syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234 && st == 1);
  /* STORY by a second setevent */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_setev(&x, 1235); sx_end(&x);
  chk(name, "STORY by a second setevent; F stays the FIRST one", syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234 && st == 1);
  /* setevent before startbattle (M5): before loadtrainer, and between loadtrainer and startbattle */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_setev(&x, 99); sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "REFUSED: a setevent before loadtrainer on the battle path", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 0 && tg == 0 && ti == 0 && st == 0);
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_setev(&x, 99); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "REFUSED: a setevent between loadtrainer and startbattle", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  /* a give between startbattle and F (M10: the Sage Li shape) */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_battle(&x); sx_w(&x, 0x1Fu, 0x0105u); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "REFUSED: a give between startbattle and F (F would be the gift's flag)", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  /* no loadtrainer / no F after the battle / a second loadtrainer */
  memset(&x, 0, sizeof x); x.cr = crystal; sx_setev(&x, 1234); sx_end(&x);
  chk(name, "REFUSED: no battle at all", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  memset(&x, 0, sizeof x); x.cr = crystal; sx_load(&x, 7, 3); sx_battle(&x); sx_end(&x);
  chk(name, "REFUSED: a battle with no flag after it", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_load(&x, 7, 3); sx_load(&x, 8, 1); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "REFUSED: a second loadtrainer before the battle", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  /* two paths with different F (checkevent Z; iftrue B; A: load,battle,setevent F1,end; B: load,battle,setevent F2,end) */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_chk(&x, 5); sx_iftrue(&x, 6 + 8);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1300); sx_end(&x);
  chk(name, "REFUSED: two paths that set different flags", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  /* two paths with the SAME F are one trainer */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_chk(&x, 5); sx_iftrue(&x, 6 + 8);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "two paths that agree on F and the trainer are accepted", syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234 && st == 0);
  /* an event written on ANOTHER branch (a chat path) does not refuse the battle path */
  memset(&x, 0, sizeof x); x.cr = crystal;
  sx_chk(&x, 5); sx_iftrue(&x, 6 + 8);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  sx_setev(&x, 4321); sx_end(&x);
  chk(name, "an event set on another branch (no battle there) leaves the battle path accepted",
      syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234 && st == 0);
  /* the step cap is 128 for a trainer walk: 100 neutral ops are fine, 140 are not */
  memset(&x, 0, sizeof x); x.cr = crystal;
  for (int k = 0; k < 100; k++) sx_b(&x, 0x47u);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "100 neutral ops then the battle: inside the 128-step cap", syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st) && f == 1234);
  memset(&x, 0, sizeof x); x.cr = crystal;
  for (int k = 0; k < 140; k++) sx_b(&x, 0x47u);
  sx_load(&x, 7, 3); sx_battle(&x); sx_setev(&x, 1234); sx_end(&x);
  chk(name, "140 neutral ops then the battle: past the cap, refused", !syn_trainer(x.b, x.n, crystal, 0, &f, &tg, &ti, &st));
  /* gift mode is unchanged with a loadtrainer in the path: it still taints (dirty), as before B533 (M6) */
  { GbGift gf;
    memset(&x, 0, sizeof x); x.cr = crystal;
    sx_chk(&x, 700); sx_iftrue(&x, 0);
    sx_w(&x, 0x1Fu, 0x0105u); sx_setev(&x, 700); sx_load(&x, 7, 3); sx_end(&x); sx_fix(&x, 0);
    chk(name, "gift walk: a loadtrainer on the gift path still leaves it dirty (LOADTR reads as TAINT)",
        syn_gift(x.b, x.n, crystal, &gf) && gf.flag == 700 && gf.kind == RGM2_GIFT_ITEM && gf.dirty == 1);
    memset(&x, 0, sizeof x); x.cr = crystal;
    sx_chk(&x, 700); sx_iftrue(&x, 0);
    sx_w(&x, 0x1Fu, 0x0105u); sx_setev(&x, 700); sx_battle(&x); sx_end(&x); sx_fix(&x, 0);
    chk(name, "gift walk: a startbattle on the gift path still leaves it dirty",
        syn_gift(x.b, x.n, crystal, &gf) && gf.flag == 700 && gf.dirty == 1);
    memset(&x, 0, sizeof x); x.cr = crystal;
    sx_chk(&x, 700); sx_iftrue(&x, 0);
    sx_w(&x, 0x1Fu, 0x0105u); sx_setev(&x, 700); sx_end(&x); sx_fix(&x, 0);
    chk(name, "gift walk: the same path without the battle op is clean",
        syn_gift(x.b, x.n, crystal, &gf) && gf.flag == 700 && gf.kind == RGM2_GIFT_ITEM && gf.dirty == 0);
  }
}

/* The corpus pass: every accepted script trainer of the game, named by EVENT_BEAT_* in event_flags.asm. */
static void test_script_corpus(const char* rom_file, const char* name, const char* flagasm, bool crystal, const char* const* want, int nwant,
                               const char* const* plain, int nplain) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP script trainers (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "script trainers: open", 0); free(m.buf); return; }
  int acc = 0, story = 0, hit[40] = { 0 }, plain_ok = 0, sage = 0;
  if (flag_num(flagasm, "EVENT_BEAT_FALKNER") < 0) { printf("  [%s] SKIP script trainers (no assets/upstream oracle)\n", name); free(m.buf); return; }
  for (unsigned gi = 1; gi <= g.n_groups; gi++)
    for (unsigned nu = 1; nu <= 200; nu++) {
      GbMap2Events ev;
      if (!rgm2_events(&g, (uint8_t)gi, (uint8_t)nu, &ev)) continue;
      for (uint8_t i = 0; i < ev.n_objs; i++) {
        uint16_t f; uint8_t tg, ti, st;
        if (!rgm2_script_trainer(&g, &ev, i, crystal, &f, &tg, &ti, &st)) continue;
        acc++; story += st;
        if (gi == 3 && nu == 3 && i == 2) sage++;
        for (int k = 0; k < nwant && k < 40; k++) if (flag_num(flagasm, want[k]) == (int)f) hit[k]++;
        for (int k = 0; k < nplain; k++) if (flag_num(flagasm, plain[k]) == (int)f) { if (st == 0) plain_ok++; }
      }
    }
  int each = 1;
  for (int k = 0; k < nwant; k++) if (hit[k] != 1) { each = 0; printf("  [%s] script trainer %s: hit %d\n", name, want[k], hit[k]); }
  printf("  [%s] script trainers accepted %d (STORY %d, PLAIN %d)\n", name, acc, story, acc - story);
  chk(name, "script trainers: the accepted set is exactly the named EVENT_BEAT_* list, each flag once", acc == nwant && each);
  chk(name, "script trainers: STORY 23 (every leader, the Elite Four, Lance, Blue, Stanly, Kiyo), the rest PLAIN", story == 23);
  chk(name, "script trainers: the named PLAIN ones (officers, Janine's gym trainers) read PLAIN", plain_ok == nplain);
  chk(name, "script trainers: Sprout Tower 3.3 object 2 (Sage Li, a give before his flag) is not one", sage == 0);
  free(m.buf);
}


/* B543b step 1: what a script-trainer probe on every person-like object adds to a map build's ROM reads. Models FatFs with FF_FS_TINY 0:
 * one 512-B sector buffer per FIL, a read costs one disk_read per touched sector that is not the buffered one. */
typedef struct { Mem* m; uint32_t cur; unsigned sectors, calls; } CostCtx;
static bool rd_cost(void* ctx, uint32_t off, void* dst, uint32_t len) {
  CostCtx* c = (CostCtx*)ctx;
  if (len) {
    const uint32_t s0 = off / 512u, s1 = (off + len - 1u) / 512u;
    for (uint32_t k = s0; k <= s1; k++) if (k != c->cur) { c->sectors++; c->cur = k; }
    c->calls++;
  }
  return rd_mem(c->m, off, dst, len);
}
static void test_script_cost(const char* rom_file, const char* name, bool crystal, uint8_t grp, uint8_t num, const char* what) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP script cost (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096], sc1[4096];
  CostCtx cc = { &m, 0xFFFFFFFFu, 0, 0 };
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_cost, &cc, m.len, scratch, sizeof scratch)) { chk(name, "script cost: open", 0); free(m.buf); return; }
  GbMap2Events ev;
  cc.cur = 0xFFFFFFFFu; cc.sectors = 0; cc.calls = 0;
  if (!rgm2_events(&g, grp, num, &ev)) { chk(name, "script cost: events", 0); free(m.buf); return; }
  for (uint8_t i = 0; i < ev.n_objs; i++) {            /* what gbmk2_objects already reads */
    uint8_t o[ROM_GBMAP2_OBJ_LEN];
    if (!rgm2_object_event(&g, &ev, i, o)) continue;
    const unsigned type = o[7] & 0x0Fu;
    uint16_t f2 = 0; uint8_t a = 0, b = 0;
    if (type == ROM_GBMAP2_TYPE_BALL) rgm2_itemball(&g, &ev, i, &a, &f2);
    else if (type == ROM_GBMAP2_TYPE_TRAINER) rgm2_trainer(&g, &ev, i, &f2, &a, &b);
  }
  const unsigned base = cc.sectors, base_calls = cc.calls;
  unsigned leaders = 0, probed = 0;
  for (uint8_t i = 0; i < ev.n_objs; i++) {
    uint8_t o[ROM_GBMAP2_OBJ_LEN];
    if (!rgm2_object_event(&g, &ev, i, o)) continue;
    const unsigned type = o[7] & 0x0Fu;
    if (type == ROM_GBMAP2_TYPE_BALL || type == ROM_GBMAP2_TYPE_TRAINER) continue;
    uint16_t f2; uint8_t tg, ti, st;
    probed++;
    const unsigned before = cc.sectors;
    if (rgm2_script_trainer(&g, &ev, i, crystal, &f2, &tg, &ti, &st)) {
      leaders++;
      CostCtx one = { &m, 0xFFFFFFFFu, 0, 0 };         /* one lazy hover: this probe alone, cold buffer (worst case) */
      RomGbMap2 g1;
      if (rgm2_open(&g1, rd_cost, &one, m.len, sc1, sizeof sc1)) {
        one.cur = 0xFFFFFFFFu; one.sectors = 0;
        uint16_t f3; uint8_t a3, b3, s3;
        rgm2_script_trainer(&g1, &ev, i, crystal, &f3, &a3, &b3, &s3);
        printf("  [%s]   leader %u.%u object %u (trainer %u-%u story %u): in-build probe %u sectors, cold single hover %u sectors\n", name, (unsigned)grp, (unsigned)num, (unsigned)i, (unsigned)tg, (unsigned)ti, (unsigned)st, cc.sectors - before, one.sectors);
      }
    }
  }
  printf("  [%s] script cost %s (%u.%u): objects %u, baseline object reads %u sectors / %u calls; script_trainer probes %u (leaders %u) add %u sectors / %u calls\n",
         name, what, (unsigned)grp, (unsigned)num, (unsigned)ev.n_objs, base, base_calls, probed, leaders, cc.sectors - base, cc.calls - base_calls);
  if (grp == 10 && num == 7) chk(name, "script cost: Violet Gym has a script trainer (Falkner) to locate", leaders >= 1);
  free(m.buf);
}


/* B543c: a script-trainer person can share its 2x2 block with another object (gbmk2_at must prefer the located one). Corpus fact: Gold and Crystal
 * map 22.5: object 0 is a script trainer (leader 7-1), object 5 stands in the same block as a plain person. Violet Gym (10.7) has no such
 * sharing (Falkner's block holds only him), so the shared-block case is pinned here, not at Falkner. */
static void test_shared_block(const char* rom_file, const char* name, bool crystal) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP shared block (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g; GbMap2Events ev;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch) || !rgm2_events(&g, 22, 5, &ev)) { chk(name, "shared block: open", 0); free(m.buf); return; }
  uint8_t o0[ROM_GBMAP2_OBJ_LEN], o5[ROM_GBMAP2_OBJ_LEN];
  uint16_t f2; uint8_t tg, ti, st;
  const bool got = rgm2_object_event(&g, &ev, 0, o0) && rgm2_object_event(&g, &ev, 5, o5);
  chk(name, "shared block: objects 0 and 5 of 22.5 read", got);
  if (!got) { free(m.buf); return; }
  chk(name, "shared block: both objects stand in one 2x2 block", ((o0[1] - 4) >> 1) == ((o5[1] - 4) >> 1) && ((o0[2] - 4) >> 1) == ((o5[2] - 4) >> 1));
  chk(name, "shared block: object 0 is a script trainer (leader 7-1)", rgm2_script_trainer(&g, &ev, 0, crystal, &f2, &tg, &ti, &st) && tg == 7 && ti == 1);
  chk(name, "shared block: object 5 is not", !rgm2_script_trainer(&g, &ev, 5, crystal, &f2, &tg, &ti, &st));
  if (rgm2_events(&g, 10, 7, &ev)) {
    unsigned in_blk = 0; uint8_t f[ROM_GBMAP2_OBJ_LEN];
    rgm2_object_event(&g, &ev, 0, f);
    for (uint8_t i = 0; i < ev.n_objs; i++) {
      uint8_t p[ROM_GBMAP2_OBJ_LEN];
      if (rgm2_object_event(&g, &ev, i, p) && p[0] && ((p[1] - 4) >> 1) == ((f[1] - 4) >> 1) && ((p[2] - 4) >> 1) == ((f[2] - 4) >> 1)) in_blk++;
    }
    chk(name, "Violet Gym: Falkner alone in his block (no statue shares it)", in_blk == 1);
  }
  free(m.buf);
}

static const char* const k_st_gold[] = {
  "EVENT_BEAT_JASMINE", "EVENT_BEAT_PRYCE", "EVENT_BEAT_BLACKBELT_KIYO", "EVENT_BEAT_MORTY", "EVENT_BEAT_CLAIR", "EVENT_BEAT_BLAINE",
  "EVENT_BEAT_MISTY", "EVENT_BEAT_BUGSY", "EVENT_BEAT_OFFICER_DIRK", "EVENT_BEAT_FALKNER", "EVENT_BEAT_OFFICER_KEITH", "EVENT_BEAT_WHITNEY",
  "EVENT_BEAT_LTSURGE", "EVENT_BEAT_BROCK", "EVENT_BEAT_SAILOR_STANLY", "EVENT_BEAT_ELITE_4_WILL", "EVENT_BEAT_ELITE_4_KOGA",
  "EVENT_BEAT_ELITE_4_BRUNO", "EVENT_BEAT_ELITE_4_KAREN", "EVENT_BEAT_CHAMPION_LANCE", "EVENT_BEAT_JANINE", "EVENT_BEAT_LASS_ALICE",
  "EVENT_BEAT_LASS_LINDA", "EVENT_BEAT_PICNICKER_CINDY", "EVENT_BEAT_CAMPER_BARRY", "EVENT_BEAT_ERIKA", "EVENT_BEAT_CHUCK", "EVENT_BEAT_BLUE",
  "EVENT_BEAT_SABRINA", "EVENT_BEAT_POKEFANF_JAIME", "EVENT_BEAT_CAMPER_QUENTIN",
};
static const char* const k_st_plain[] = {
  "EVENT_BEAT_OFFICER_DIRK", "EVENT_BEAT_OFFICER_KEITH", "EVENT_BEAT_LASS_ALICE", "EVENT_BEAT_LASS_LINDA", "EVENT_BEAT_PICNICKER_CINDY",
  "EVENT_BEAT_CAMPER_BARRY", "EVENT_BEAT_POKEFANF_JAIME", "EVENT_BEAT_CAMPER_QUENTIN",
};

int main(void) {
  test_one_rom("Gold.gbc", "Gold", 0x940ed, 0x156be, 26, 29, 368);
  test_one_rom("Crystal.gbc", "Crystal", 0x94000, 0x4d596, 26, 37, 388);
  test_x2_game("Gold.gbc", "Gold", "assets/upstream/pokegold/symbols/pokegold.sym", "NewBarkTown_MapEvents", 1);
  test_x2_game("Crystal.gbc", "Crystal", "assets/upstream/pokecrystal/symbols/pokecrystal.sym", "NewBarkTown_MapEvents", 0);
  test_live_saves();
  test_negative_controls("Gold.gbc", "Gold", 0x2cc6, 0x2dfa);
  test_negative_controls("Crystal.gbc", "Crystal", 0x2bed, 0x2d27);
  test_offgame_refusal();
  test_bank_boundary_mutation();
  test_number_bound("Gold.gbc", "Gold");
  test_number_bound("Crystal.gbc", "Crystal");
  test_walkable("Gold.gbc", "Gold");
  test_walkable("Crystal.gbc", "Crystal");
  test_walkable_other_tilesets("Gold.gbc", "Gold", 0x09, 0x06, 0x0b);
  test_walkable_other_tilesets("Crystal.gbc", "Crystal", 0x0a, 0x07, 0x0c);
  test_colour("Gold.gbc", "Gold", 0x0b6ce, 0x0b75e, 0x02, 0x8010);
  test_colour("Crystal.gbc", "Crystal", 0x0b279, 0x0b319, 0x13, 0x4c011);

  test_p472_flags("Gold.gbc", "Gold", "assets/upstream/pokegold/symbols/pokegold.sym",
                  "assets/upstream/pokegold/constants/event_flags.asm", "assets/upstream/pokegold/constants/map_constants.asm", 368);
  test_p472_flags("Crystal.gbc", "Crystal", "assets/upstream/pokecrystal/symbols/pokecrystal.sym",
                  "assets/upstream/pokecrystal/constants/event_flags.asm", "assets/upstream/pokecrystal/constants/map_constants.asm", 388);

  test_engine("Gold.gbc", "Gold", "assets/upstream/pokegold/symbols/pokegold.sym", false, 0xD968, 14, 3);
  test_engine("Crystal.gbc", "Crystal", "assets/upstream/pokecrystal/symbols/pokecrystal.sym", true, 0xDC1E, 16, 3);

  test_script_synthetic(false, "synthetic GS");
  test_script_synthetic(true, "synthetic Crystal");
  test_script_corpus("Gold.gbc", "Gold", "assets/upstream/pokegold/constants/event_flags.asm", false, k_st_gold, 29, k_st_plain, 6);
  test_script_corpus("Crystal.gbc", "Crystal", "assets/upstream/pokecrystal/constants/event_flags.asm", true, k_st_gold, 31, k_st_plain, 8);
  test_script_cost("Gold.gbc", "Gold", false, 11, 2, "Goldenrod City");
  test_script_cost("Gold.gbc", "Gold", false, 10, 7, "Violet Gym");
  test_script_cost("Crystal.gbc", "Crystal", true, 11, 2, "Goldenrod City");
  test_script_cost("Crystal.gbc", "Crystal", true, 10, 7, "Violet Gym");
  test_shared_block("Gold.gbc", "Gold", false);
  test_shared_block("Crystal.gbc", "Crystal", true);

  if (!g_ran) { printf("host_romgbmap2_test: SKIP (no corpus)\n"); return 0; }
  printf("host_romgbmap2_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

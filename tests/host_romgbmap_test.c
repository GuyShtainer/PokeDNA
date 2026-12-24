/* Host (PC) test for rom_gbmap -- Gen-1 (Red/Blue/Yellow) MAP data located BY
 * SHAPE in real cartridge dumps. rom_gbmap does all its I/O through the
 * caller's GbReadFn, so the code under test is byte-for-byte the code that
 * runs on the GBA.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_romgbmap_test.c \
 *      source/gb_shapescan.c source/rom_gbmap.c -o /tmp/hgbmap && /tmp/hgbmap
 *
 * ORACLE: an independent throwaway Python re-implementation of the exact
 * same shape (the same session's own scratch analysis, not copied from this
 * C file), run against Guy's real Red.gb/Yellow.gb and cross-checked against
 * `assets/upstream/pokered`'s own .sym files + BACKLOG #91's design-doc
 * grilling section (the corrected 10+N*11+2 Gen-1 header shape, verified
 * there against PalletTown_h's real bytes: connection map ids 12/32 =
 * ROUTE_1/ROUTE_21, both width 10, Object ptr $42C3 -- exactly what this
 * test's WANT table also expects, independently re-derived here).
 *
 * Coverage:
 *   1) both dumps locate all 3 tables (MapHeaderBanks/MapHeaderPointers/
 *      Tilesets) at the exact oracle offsets, via TWO DIFFERENT anchor
 *      shapes (Red: MapHeaderPointers read inline; Yellow: through the
 *      bank-switched GetMapHeaderPointer indirection) -- proving the anchor
 *      generalizes, not just happens to work on one ROM;
 *   2) Pallet Town (map id 0) parses to the CORRECTED header shape: 2
 *      connections (ROUTE_1 north, ROUTE_21 south), both width 10, and the
 *      Object pointer lands exactly on PalletTown_Object ($42C3) -- the
 *      doc's own grilling section's smoking-gun cross-check, re-verified
 *      here as a regression test;
 *   3) map id 0's own tileset (OVERWORLD, id 0) resolves to the exact
 *      Overworld_Block/Overworld_GFX file offsets;
 *   4) the player's ACTUAL current map (read from Red.sav/Yellow.sav's real
 *      SRAM bytes at the corrected $A60A/$A60D/$A60E offsets, gb_fields.c's
 *      own GBF_MAP_ID/POS_X/POS_Y) parses to a structurally plausible
 *      header -- proves the pipeline works end-to-end on a save file too,
 *      not just a hand-picked map id;
 *   5) NEGATIVE CONTROLS (fail-closed): corrupting one byte inside any of
 *      the 3 anchors makes rgm1_open() fail entirely (ok=false, every
 *      offset 0) -- not a wrong answer, no answer; forging a SECOND copy of
 *      an anchor elsewhere in the ROM makes rgm1_open() refuse too (the
 *      "ambiguous fallback" the design calls for, not a coin-flip pick of
 *      either candidate).
 *
 * ROMs are Guy's own dumps: they live OUTSIDE the repo and are never copied
 * into it, so a missing corpus SKIPS rather than failing.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "rom_gbmap.h"

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0, g_ran = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

/* ---------------------------------------------------------------- file I/O */
typedef struct { FILE* f; } FileCtx;
static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FileCtx* fc = (FileCtx*)ctx;
  if (fseek(fc->f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, fc->f) == len;
}
static long file_size(const char* p) {
  FILE* f = fopen(p, "rb");
  if (!f) return -1;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fclose(f);
  return n;
}
static uint8_t* file_load(const char* p, long* out_n) {
  long n = file_size(p);
  if (n <= 0) return NULL;
  FILE* f = fopen(p, "rb");
  if (!f) return NULL;
  uint8_t* buf = (uint8_t*)malloc((size_t)n);
  if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); fclose(f); return NULL; }
  fclose(f);
  *out_n = n;
  return buf;
}

/* ------------------------------------------------------------- memory I/O */
typedef struct { const uint8_t* buf; uint32_t size; } MemCtx;
static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  MemCtx* m = (MemCtx*)ctx;
  if (off >= m->size || len > m->size - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}

static uint8_t g_scratch[ROM_GBMAP_SCRATCH_MIN];

/* ------------------------------------------------------------- oracle ---- */
typedef struct {
  const char* file;
  uint32_t banks_off, ptrs_off, ts_off;
} Want;

static const Want WANT[] = {
  { "Red.gb",    0xC23D, 0x01AE, 0xC7BE },
  { "Yellow.gb", 0xFC3E4, 0xFC1F2, 0xC558 },
};
#define NWANT (int)(sizeof WANT / sizeof WANT[0])

static void test_locate_and_pallet(const Want* w) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", ROMS, w->file);
  long sz = file_size(path);
  if (sz <= 0) { printf("SKIP %s: corpus not present\n", w->file); return; }
  g_ran++;

  FileCtx fc; fc.f = fopen(path, "rb");
  chk(w->file, "fopen", fc.f != NULL);
  if (!fc.f) return;

  RomGbMap1 g;
  bool ok = rgm1_open(&g, file_read, &fc, (uint32_t)sz, g_scratch, sizeof g_scratch);
  chk(w->file, "rgm1_open ok", ok);
  chk(w->file, "banks_off matches oracle", g.banks_off == w->banks_off);
  chk(w->file, "ptrs_off matches oracle", g.ptrs_off == w->ptrs_off);
  chk(w->file, "tilesets_off matches oracle", g.tilesets_off == w->ts_off);

  /* Pallet Town, map id 0 -- the design's own grilling smoking-gun. */
  GbMap1Header h;
  bool hok = rgm1_header(&g, 0, &h);
  chk(w->file, "PalletTown header parses", hok);
  if (hok) {
    chk(w->file, "PalletTown tileset_id == OVERWORLD(0)", h.tileset_id == 0);
    chk(w->file, "PalletTown height == 9", h.height == 9);
    chk(w->file, "PalletTown width == 10", h.width == 10);
    chk(w->file, "PalletTown has 2 connections", h.nconn == 2);
    if (h.nconn == 2) {
      chk(w->file, "conn[0] == ROUTE_1 (12)", h.conn[0].map_id == 12);
      chk(w->file, "conn[0] width == 10", h.conn[0].width == 10);
      chk(w->file, "conn[1] == ROUTE_21 (32)", h.conn[1].map_id == 32);
      chk(w->file, "conn[1] width == 10", h.conn[1].width == 10);
    }
    /* Object pointer's own FILE bytes must equal PalletTown_Object ($42C3),
     * the corrected-layout smoking gun from the design's grilling section. */
    uint8_t obj2[2] = {0};
    file_read(&fc, h.obj_off, obj2, 2);
    uint16_t obj = (uint16_t)(obj2[0] | (obj2[1] << 8));
    chk(w->file, "Object ptr == $42C3 (PalletTown_Object)", obj == 0x42C3);

    GbMap1Tileset ts;
    bool tsok = rgm1_tileset(&g, h.tileset_id, &ts);
    chk(w->file, "OVERWORLD tileset resolves", tsok);
    if (tsok) {
      chk(w->file, "OVERWORLD gfx_bank == 25", ts.gfx_bank == 25);
      chk(w->file, "OVERWORLD gfx_off == 0x64000", ts.gfx_off == 0x64000);
    }
  }
  fclose(fc.f);
}

/* Player's real current map, off Guy's own .sav bytes -- the corrected
 * $A60A/$A60D/$A60E SRAM offsets (both Red and Yellow, per BACKLOG #91's
 * design grilling §A1: Red/Yellow SHARE this block, no per-game branch). */
static void test_player_map(const char* rom_file, const char* sav_file) {
  char rpath[512], spath[512];
  snprintf(rpath, sizeof rpath, "%s/%s", ROMS, rom_file);
  snprintf(spath, sizeof spath, "%s/%s", ROMS, sav_file);
  long rn = file_size(rpath), sn = file_size(spath);
  if (rn <= 0 || sn <= 0) { printf("SKIP %s/%s: corpus not present\n", rom_file, sav_file); return; }
  g_ran++;

  FileCtx fc; fc.f = fopen(rpath, "rb");
  chk(rom_file, "fopen rom", fc.f != NULL);
  if (!fc.f) return;
  RomGbMap1 g;
  bool ok = rgm1_open(&g, file_read, &fc, (uint32_t)rn, g_scratch, sizeof g_scratch);
  chk(rom_file, "rgm1_open ok", ok);

  FILE* sf = fopen(spath, "rb");
  chk(sav_file, "fopen sav", sf != NULL);
  if (sf && ok) {
    uint8_t map_id = 0, x = 0, y = 0;
    fseek(sf, 0x260A, SEEK_SET); (void)!fread(&map_id, 1, 1, sf);
    fseek(sf, 0x260D, SEEK_SET); (void)!fread(&y, 1, 1, sf);
    fseek(sf, 0x260E, SEEK_SET); (void)!fread(&x, 1, 1, sf);
    GbMap1Header h;
    bool hok = rgm1_header(&g, map_id, &h);
    chk(rom_file, "player's own current map parses", hok);
    if (hok) {
      chk(rom_file, "player x is inside the map's own width*8 px", (uint32_t)x < (uint32_t)h.width * 8u);
      chk(rom_file, "player y is inside the map's own height*8 px", (uint32_t)y < (uint32_t)h.height * 8u);
      printf("  %s player map_id=%u (%ux%u blocks) x=%u y=%u\n",
             rom_file, map_id, h.width, h.height, x, y);
    }
    fclose(sf);
  }
  fclose(fc.f);
}

/* ----------------------------------------------------- negative controls */
static void test_negative_controls(void) {
  char path[512];
  snprintf(path, sizeof path, "%s/Red.gb", ROMS);
  long n = 0;
  uint8_t* buf = file_load(path, &n);
  if (!buf) { printf("SKIP negative controls: corpus not present\n"); return; }
  g_ran++;

  /* Baseline: the unmodified buffer must still locate everything. */
  {
    MemCtx m = { buf, (uint32_t)n };
    RomGbMap1 g;
    bool ok = rgm1_open(&g, mem_read, &m, (uint32_t)n, g_scratch, sizeof g_scratch);
    chk("negctl", "baseline (unmodified RAM copy) locates", ok);
  }

  /* Corrupt one byte inside the MapHeaderPointers anchor (CB 78 C0 at
   * 0x109B on Red.gb) -- the whole open must fail closed, not silently
   * mis-locate. */
  {
    uint8_t* cp = (uint8_t*)malloc((size_t)n);
    memcpy(cp, buf, (size_t)n);
    cp[0x109C] ^= 0xFFu;   /* the 0x78 byte of CB 78 C0 */
    MemCtx m = { cp, (uint32_t)n };
    RomGbMap1 g;
    bool ok = rgm1_open(&g, mem_read, &m, (uint32_t)n, g_scratch, sizeof g_scratch);
    chk("negctl", "corrupted CB78C0 byte -> rgm1_open fails closed", !ok);
    if (!ok) chk("negctl", "failed open zeroes every offset", g.banks_off == 0 && g.ptrs_off == 0 && g.tilesets_off == 0 && g.ok == 0);
    free(cp);
  }

  /* Corrupt one byte inside the MapHeaderBanks anchor. */
  {
    uint8_t* cp = (uint8_t*)malloc((size_t)n);
    memcpy(cp, buf, (size_t)n);
    cp[0x12BC] ^= 0xFFu;   /* the leading 0xE5 (push hl) of the 14-byte anchor */
    MemCtx m = { cp, (uint32_t)n };
    RomGbMap1 g;
    bool ok = rgm1_open(&g, mem_read, &m, (uint32_t)n, g_scratch, sizeof g_scratch);
    chk("negctl", "corrupted MapHeaderBanks anchor -> rgm1_open fails closed", !ok);
    free(cp);
  }

  /* Forge a SECOND copy of the MapHeaderPointers anchor (CB 78 C0 21 lo hi)
   * at an unrelated offset -- rgm1_open must refuse (ambiguous), not
   * silently accept whichever hit scan_one() found first. */
  {
    uint8_t* cp = (uint8_t*)malloc((size_t)n);
    memcpy(cp, buf, (size_t)n);
    uint32_t forge_at = 0x2000;   /* deep in bank-0 code/data, unrelated to the real anchor */
    cp[forge_at + 0] = 0xCB; cp[forge_at + 1] = 0x78; cp[forge_at + 2] = 0xC0;
    cp[forge_at + 3] = 0x21; cp[forge_at + 4] = 0x00; cp[forge_at + 5] = 0x10;
    MemCtx m = { cp, (uint32_t)n };
    RomGbMap1 g;
    bool ok = rgm1_open(&g, mem_read, &m, (uint32_t)n, g_scratch, sizeof g_scratch);
    chk("negctl", "forged 2nd MapHeaderPointers anchor -> rgm1_open refuses (ambiguous)", !ok);
    free(cp);
  }

  free(buf);
}

/* m1 review D1: wXCoord/wYCoord -> block is ONE halving (coord >> 1), not
 * two -- a second /2 put the player marker on the Pokemon Center counter
 * instead of the floor on every map. gbmap_block_of() (rom_gbmap.h) is the
 * pure helper pdna_gbmap.c itself calls; this asserts it directly against
 * Red.sav's own real SRAM bytes, plus the shell's own viewport clamp
 * (VBW=5, pdna_gbmap.c) so a regression in EITHER the halving or the clamp
 * shows up here, not just on a screenshot.
 *
 * MUTATION EVIDENCE (not shipped): reverting gbmap_block_of() to
 * `coord >> 1 >> 1` (the old double-halving bug) turns Red.sav's block_px
 * from 3 into 1, so the "block_px == 3" check below fails -- confirmed by
 * hand before this commit, then reverted back to `>> 1`. */
static void test_block_conversion(void) {
  char spath[512];
  snprintf(spath, sizeof spath, "%s/Red.sav", ROMS);
  FILE* sf = fopen(spath, "rb");
  if (!sf) { printf("SKIP block conversion: corpus not present\n"); return; }
  g_ran++;

  uint8_t x = 0, y = 0;
  fseek(sf, 0x260D, SEEK_SET); (void)!fread(&y, 1, 1, sf);
  fseek(sf, 0x260E, SEEK_SET); (void)!fread(&x, 1, 1, sf);
  fclose(sf);

  int block_px = gbmap_block_of(x);
  int block_py = gbmap_block_of(y);
  chk("Red.sav", "block_px == 3 (D1: one halving, not two)", block_px == 3);
  chk("Red.sav", "block_py == 2 (D1: one halving, not two)", block_py == 2);

  /* Red's own current map (VIRIDIAN_POKECENTER, id 41) is 7x4 blocks
   * (test_player_map() above prints this live); the shell's own viewport is
   * VBW=5 blocks wide (pdna_gbmap.c), centred on the player and clamped to
   * [0, width-VBW]. block_px=3 - VBW/2=2 = 1, within [0, 7-5=2] -- no
   * clamping needed, so the initial vbx is exactly 1. */
  const int VBW = 5;
  char rpath[512];
  snprintf(rpath, sizeof rpath, "%s/Red.gb", ROMS);
  long rn = file_size(rpath);
  if (rn > 0) {
    FileCtx fc; fc.f = fopen(rpath, "rb");
    if (fc.f) {
      RomGbMap1 g;
      if (rgm1_open(&g, file_read, &fc, (uint32_t)rn, g_scratch, sizeof g_scratch)) {
        GbMap1Header h;
        if (rgm1_header(&g, 41, &h)) {
          int vbx = block_px - VBW / 2;
          if (vbx < 0) vbx = 0;
          int max_vbx = (int)h.width > VBW ? (int)h.width - VBW : 0;
          if (vbx > max_vbx) vbx = max_vbx;
          chk("Red.sav", "initial vbx == 1", vbx == 1);
        }
      }
      fclose(fc.f);
    }
  }
}

/* m1 review D2: the Gen-1 map header height/width bound was 64, refusing
 * Route 17 and Route 23 (Red map id 28/34, Yellow same ids) -- both are
 * 10x72 blocks, taller than the old bound. The corrected bound is 128
 * (rom_gbmap.c's own `height > 128`/`width > 128` check).
 *
 * MUTATION EVIDENCE (not shipped): reverting rom_gbmap.c's bound back to
 * `height > 64 || ... || width > 64` makes BOTH checks below fail on BOTH
 * ROMs (rgm1_header returns false for id 28/34: height 72 > 64) --
 * confirmed by hand before this commit, then reverted back to 128. */
static void test_route_headers(const char* rom_file) {
  char rpath[512];
  snprintf(rpath, sizeof rpath, "%s/%s", ROMS, rom_file);
  long rn = file_size(rpath);
  if (rn <= 0) { printf("SKIP route headers %s: corpus not present\n", rom_file); return; }
  g_ran++;

  FileCtx fc; fc.f = fopen(rpath, "rb");
  chk(rom_file, "fopen rom", fc.f != NULL);
  if (!fc.f) return;
  RomGbMap1 g;
  bool ok = rgm1_open(&g, file_read, &fc, (uint32_t)rn, g_scratch, sizeof g_scratch);
  chk(rom_file, "rgm1_open ok", ok);
  if (ok) {
    GbMap1Header h28;
    bool ok28 = rgm1_header(&g, 28, &h28);
    chk(rom_file, "map id 28 (Route 17) parses (D2: 10x72 > old 64 bound)", ok28);
    if (ok28) {
      chk(rom_file, "Route 17 height == 72", h28.height == 72);
      chk(rom_file, "Route 17 width == 10", h28.width == 10);
    }
    GbMap1Header h34;
    bool ok34 = rgm1_header(&g, 34, &h34);
    chk(rom_file, "map id 34 (Route 23) parses (D2: 10x72 > old 64 bound)", ok34);
    if (ok34) {
      chk(rom_file, "Route 23 height == 72", h34.height == 72);
      chk(rom_file, "Route 23 width == 10", h34.width == 10);
    }
  }
  fclose(fc.f);
}

/* m1 review D7: cb_ts()'s structural filter now runs INSIDE the scan
 * callback, so scan_one()'s own hit cap (now 2, was 64) counts real
 * candidates -- this is the negative side of that change: a Gen-2/Gen-3 ROM
 * must still produce EITHER 0 filtered `5F 21` hits or more than 1 (never
 * exactly 1), so rgm1_open() fails closed on every non-Gen-1 ROM, not just
 * on Red/Yellow's own corrupted anchors. Emerald.gba lives one directory up
 * from ROMS (roms/, not roms/gb/). */
static void test_offgame_fails_closed(const char* dir, const char* file) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dir, file);
  long n = file_size(path);
  if (n <= 0) { printf("SKIP off-game control %s: corpus not present\n", file); return; }
  g_ran++;

  FileCtx fc; fc.f = fopen(path, "rb");
  chk(file, "fopen", fc.f != NULL);
  if (!fc.f) return;
  RomGbMap1 g;
  bool ok = rgm1_open(&g, file_read, &fc, (uint32_t)n, g_scratch, sizeof g_scratch);
  chk(file, "rgm1_open fails closed on a non-Gen-1 ROM", !ok);
  if (!ok) chk(file, "failed open zeroes every offset", g.banks_off == 0 && g.ptrs_off == 0 && g.tilesets_off == 0 && g.ok == 0);
  fclose(fc.f);
}

/* m1 review D8: a map id past the real MapHeaderBanks/MapHeaderPointers table
 * used to read adjacent, unrelated bytes that could COINCIDENTALLY still
 * look like a plausible (small height/width) header -- confirmed live on
 * BOTH ROMs before g->num_maps existed: Red map id 248 parsed as an "OK"
 * 105x71 header (home-bank garbage), Yellow map id 254 parsed as an "OK"
 * 8x17 header. rgm1_open()'s own g->num_maps (248 Red-shape / 249
 * Yellow-shape) now bounds rgm1_header() directly.
 *
 * MUTATION EVIDENCE (not shipped): reverting rgm1_header() to skip the
 * `map_id >= g->num_maps` check reproduces BOTH spurious "OK" parses above
 * -- confirmed by hand before this commit, then the check restored. */
static void test_id_past_table(const char* rom_file, uint8_t last_valid_id,
                                uint8_t first_refused_id) {
  char rpath[512];
  snprintf(rpath, sizeof rpath, "%s/%s", ROMS, rom_file);
  long rn = file_size(rpath);
  if (rn <= 0) { printf("SKIP id-past-table %s: corpus not present\n", rom_file); return; }
  g_ran++;

  FileCtx fc; fc.f = fopen(rpath, "rb");
  chk(rom_file, "fopen rom", fc.f != NULL);
  if (!fc.f) return;
  RomGbMap1 g;
  bool ok = rgm1_open(&g, file_read, &fc, (uint32_t)rn, g_scratch, sizeof g_scratch);
  chk(rom_file, "rgm1_open ok", ok);
  if (ok) {
    GbMap1Header h_last;
    char what[96];
    snprintf(what, sizeof what, "last real map id %u still parses", last_valid_id);
    chk(rom_file, what, rgm1_header(&g, last_valid_id, &h_last));

    GbMap1Header h_bad;
    snprintf(what, sizeof what, "map id %u (past the table) is refused (D8)", first_refused_id);
    chk(rom_file, what, !rgm1_header(&g, first_refused_id, &h_bad));
  }
  fclose(fc.f);
}

/* ===================== P472-X2: cross-map ROM readers ==================== *
 * Oracle for the located offsets is the decomp's own symbol file (numbers
 * only, never code): file offset = bank*0x4000 + addr - 0x4000. The per-map
 * counts are the TR lane's table (tmp/mk_tsv.py: warps = the count byte,
 * npc/trainer/item by the text byte's bit 6 / bit 7). Hard-coded here so the
 * test needs only the ROMs; the .sym checks run when the file is present. */
static const struct { uint8_t id, warps, npcs, trainers, items; } X1_RED[] = {
  {0,3,3,0,0}, {1,5,7,0,0}, {2,7,5,0,0}, {3,10,10,1,0}, {4,6,3,0,0}, {5,9,6,0,0}, {6,13,9,0,0}, {7,9,10,0,0}, {8,5,2,0,0}, {9,2,0,0,0}, {10,8,15,0,0}, {12,0,2,0,0}, {13,6,0,0,2}, {14,0,1,8,0}, {15,3,1,1,1}, {16,5,0,0,0}, {17,4,0,6,0}, {18,5,0,0,0}, {19,5,0,9,0}, {20,0,0,9,1}, {21,4,0,6,0}, {22,5,0,10,0}, {23,4,1,7,2}, {24,0,0,10,0}, {25,0,0,10,0}, {26,4,0,10,1}, {27,9,1,6,0}, {28,0,0,10,0}, {29,4,0,3,0}, {30,0,0,10,0}, {31,2,0,10,0}, {32,0,0,9,0}, {33,1,2,0,0}, {34,4,7,0,0}, {35,0,0,7,1}, {36,1,0,9,1}
};
static const struct { uint8_t id, warps, npcs, trainers, items; } X1_YELLOW[] = {
  {0,3,3,0,0}, {1,5,8,0,0}, {2,7,5,0,0}, {3,10,10,1,0}, {4,6,3,0,0}, {5,9,7,0,0}, {6,13,9,0,0}, {7,9,10,0,0}, {8,5,2,0,0}, {9,2,0,0,0}, {10,8,14,0,0}, {12,0,2,0,0}, {13,7,0,0,2}, {14,0,1,8,0}, {15,3,1,1,1}, {16,5,0,0,0}, {17,4,0,6,0}, {18,5,0,0,0}, {19,5,0,9,0}, {20,0,0,9,1}, {21,4,0,6,0}, {22,5,0,10,0}, {23,4,1,7,2}, {24,0,0,10,0}, {25,0,0,10,0}, {26,4,0,10,1}, {27,9,1,6,0}, {28,0,0,10,0}, {29,4,0,3,0}, {30,1,0,10,0}, {31,2,0,10,0}, {32,0,0,9,0}, {33,1,2,0,0}, {34,4,7,0,0}, {35,0,1,7,1}, {36,1,0,9,1}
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

static uint8_t rb(const uint8_t* rom, uint32_t o) { return rom[o]; }

typedef struct {
  const char* rom; const char* sym; const char* symname;
  uint32_t song, wild, mss, split, sets, tog;
} X1Want;

static void conn_dir_check(const char* who, const GbMap1Header* h, uint8_t dir, uint8_t* cy, uint8_t* cx, uint8_t* mapid) {
  static const uint8_t bit[4] = { 3, 2, 1, 0 };   /* N,S,W,E record order -> mask bit */
  uint8_t idx = 0;
  for (uint8_t d = 0; d < 4; d++) {
    if (!(h->conn_mask & (1u << bit[d]))) continue;
    if (d == dir) { *cy = h->conn[idx].y; *cx = h->conn[idx].x; *mapid = h->conn[idx].map_id; return; }
    idx++;
  }
  chk(who, "connection direction exists", 0);
}

static void test_x2_game(const X1Want* w, int is_red) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, w->rom);
  long rn = 0; uint8_t* rom = file_load(path, &rn);
  if (!rom) { printf("  [%s] SKIP (corpus absent)\n", w->rom); return; }
  g_ran++;
  MemCtx m = { rom, (uint32_t)rn };
  RomGbMap1 g; RomGbMap1X x;
  static uint8_t sc[ROM_GBMAP_SCRATCH_MIN];
  chk(w->rom, "rgm1_open", rgm1_open(&g, mem_read, &m, (uint32_t)rn, sc, sizeof sc));
  chk(w->rom, "rgm1x_open", rgm1x_open(&x, &g, sc, sizeof sc));
  printf("  [%s] sizeof(RomGbMap1X)=%zu sizeof(GbMap1Objects)=%zu sizeof(GbMap1Wild)=%zu\n", w->rom,
         sizeof x, sizeof(GbMap1Objects), sizeof(GbMap1Wild));
  chk(w->rom, "MapSongBanks offset", x.song_off == w->song);
  chk(w->rom, "WildDataPointers offset", x.wild_ptr_off == w->wild);
  chk(w->rom, "MapSpriteSets offset", x.mapsprite_off == w->mss);
  chk(w->rom, "SplitMapSpriteSets offset", x.split_off == w->split);
  chk(w->rom, "SpriteSets offset (real)", x.spsets_off == w->sets);
  chk(w->rom, "ToggleableObjectStates offset", x.toggle_off == w->tog);
  chk(w->rom, "outdoor maps 0x25", x.outdoor_maps == 0x25);
  uint32_t so;
  if (sym_off(w->sym, "MapSongBanks", &so)) {
    chk(w->rom, "sym: MapSongBanks", so == x.song_off);
    chk(w->rom, "sym: WildDataPointers", sym_off(w->sym, "WildDataPointers", &so) && so == x.wild_ptr_off);
    chk(w->rom, "sym: MapSpriteSets", sym_off(w->sym, "MapSpriteSets", &so) && so == x.mapsprite_off);
    chk(w->rom, "sym: SplitMapSpriteSets", sym_off(w->sym, "SplitMapSpriteSets", &so) && so == x.split_off);
    chk(w->rom, "sym: SpriteSets", sym_off(w->sym, "SpriteSets", &so) && so == x.spsets_off);
    chk(w->rom, "sym: ToggleableObjectStates", sym_off(w->sym, "ToggleableObjectStates", &so) && so == x.toggle_off);
  } else printf("  [%s] (no .sym: offsets pinned by constants only)\n", w->rom);

  /* ---- per-map: raw header, objects vs the TR counts --------------------- */
  for (int i = 0; i < 36; i++) {
    uint8_t id = is_red ? X1_RED[i].id : X1_YELLOW[i].id;
    uint8_t ewarps = is_red ? X1_RED[i].warps : X1_YELLOW[i].warps;
    uint8_t enpc = is_red ? X1_RED[i].npcs : X1_YELLOW[i].npcs;
    uint8_t etr = is_red ? X1_RED[i].trainers : X1_YELLOW[i].trainers;
    uint8_t eit = is_red ? X1_RED[i].items : X1_YELLOW[i].items;
    char who[48]; snprintf(who, sizeof who, "%s map %u", w->rom, id);
    GbMap1Header h;
    if (!rgm1_header(&g, id, &h)) { chk(who, "header parses", 0); continue; }
    uint8_t hdr[ROM_GBMAP1_HDR_MAX]; int len = -1;
    chk(who, "header_raw ok", rgm1_header_raw(&g, id, hdr, &len));
    chk(who, "header_raw len = 10+11n+2", len == 10 + 11 * h.nconn + 2);
    if (len > 0) {
      chk(who, "header_raw = ROM bytes", memcmp(hdr, rom + h.hdr_off, (size_t)len) == 0);
      chk(who, "header_raw fields", hdr[0] == h.tileset_id && hdr[1] == h.height && hdr[2] == h.width && hdr[9] == h.conn_mask);
      chk(who, "header_raw ends with the object pointer", len == (int)(h.obj_off - h.hdr_off) + 2);
    }
    GbMap1Objects o;
    bool ok = rgm1_objects(&g, &h, &o);
    chk(who, "objects parse", ok);
    if (!ok) continue;
    int n0 = 0, n1 = 0, n2 = 0;
    for (int k = 0; k < o.nobjs; k++) {
      if (o.obj[k].kind == GBMAP1_OBJ_NPC) { n0++; chk(who, "npc rawlen 6", o.obj[k].rawlen == 6); }
      else if (o.obj[k].kind == GBMAP1_OBJ_ITEM) { n1++; chk(who, "item rawlen 7", o.obj[k].rawlen == 7); }
      else { n2++; chk(who, "trainer rawlen 8", o.obj[k].rawlen == 8); }
    }
    chk(who, "warps == tsv", o.nwarps == ewarps);
    chk(who, "npcs == tsv", n0 == enpc);
    chk(who, "trainers == tsv", n2 == etr);
    chk(who, "items == tsv", n1 == eit);
    chk(who, "objects total", o.nobjs == enpc + etr + eit);
  }
  /* Pallet Town: 3 warps, 3 npcs, 0 trainers; first warp bytes plausible (dest map in range) */
  { GbMap1Header h; GbMap1Objects o; uint8_t row[ROM_GBMAP1_TSROW];
    chk(w->rom, "Pallet header", rgm1_header(&g, 0, &h));
    chk(w->rom, "Pallet objects", rgm1_objects(&g, &h, &o));
    chk(w->rom, "Pallet 3 warps", o.nwarps == 3);
    for (int k = 0; k < o.nwarps; k++) chk(w->rom, "warp dest map < 248", o.warps[k][3] < 248);
    /* tileset rows (decomp tileset_headers: counter tiles / grass tile) */
    chk(w->rom, "tileset row 0", rgm1_tileset_row(&g, 0, row));
    chk(w->rom, "OVERWORLD counter tiles FF FF FF, grass 0x52", row[7]==0xFF && row[8]==0xFF && row[9]==0xFF && row[10]==0x52);
    chk(w->rom, "MART counter tiles 18 19 1E", rgm1_tileset_row(&g, 2, row) && row[7]==0x18 && row[8]==0x19 && row[9]==0x1E && row[10]==0xFF);
    chk(w->rom, "FOREST grass 0x20", rgm1_tileset_row(&g, 3, row) && row[10]==0x20);
    chk(w->rom, "PLATEAU grass 0x45", rgm1_tileset_row(&g, 23, row) && row[10]==0x45);
  }

  /* ---- independent oracle for song / wild / sprite sets / toggles --------- */
  if (sym_off(w->sym, "MapSongBanks", &so)) {
    uint32_t wp, ms, sp, sps, tg;
    sym_off(w->sym, "WildDataPointers", &wp); sym_off(w->sym, "MapSpriteSets", &ms);
    sym_off(w->sym, "SplitMapSpriteSets", &sp); sym_off(w->sym, "SpriteSets", &sps); sym_off(w->sym, "ToggleableObjectStates", &tg);
    uint32_t wbank = wp / 0x4000u;
    int wild_grass = 0, wild_water = 0;
    for (uint32_t id = 0; id < g.num_maps; id++) {
      uint8_t mu, bk; GbMap1Wild wd;
      char who[48]; snprintf(who, sizeof who, "%s oracle map %u", w->rom, id);
      chk(who, "song", rgm1x_song(&x, (uint8_t)id, &mu, &bk) && mu == rb(rom, so + id * 2) && bk == rb(rom, so + id * 2 + 1));
      chk(who, "wild ok", rgm1x_wild(&x, (uint8_t)id, &wd));
      uint32_t d = wbank * 0x4000u + (uint32_t)(rb(rom, wp + id * 2) | (rb(rom, wp + id * 2 + 1) << 8)) - 0x4000u;
      uint8_t gr = rb(rom, d); uint32_t q = d + 1;
      chk(who, "grass rate", wd.grass_rate == gr);
      if (gr) { chk(who, "grass 20 B", wd.grass_n == 20 && memcmp(wd.grass, rom + q, 20) == 0); q += 20; wild_grass++; }
      else chk(who, "no grass bytes copied when rate 0", wd.grass_n == 0 && wd.grass[0] == 0 && wd.grass[19] == 0);
      uint8_t wr = rb(rom, q); q++;
      chk(who, "water rate", wd.water_rate == wr);
      if (wr) { chk(who, "water 20 B", wd.water_n == 20 && memcmp(wd.water, rom + q, 20) == 0); wild_water++; }
      else chk(who, "no water bytes copied when rate 0", wd.water_n == 0 && wd.water[0] == 0 && wd.water[19] == 0);
    }
    printf("  [%s] wild maps: grass %d water %d\n", w->rom, wild_grass, wild_water);
    chk(w->rom, "some maps have grass and water data", wild_grass > 10 && wild_water >= 3);
    /* sprite sets: every outdoor map, both sides of every split line */
    for (uint32_t id = 0; id < 0x25; id++) {
      uint8_t v = rb(rom, ms + id);
      for (int pass = 0; pass < 4; pass++) {
        uint8_t xc = (pass & 1) ? 100 : 0, yc = (pass & 2) ? 100 : 0;
        uint8_t out[11], sid = 0; char who[48]; snprintf(who, sizeof who, "%s spriteset map %u", w->rom, id);
        bool ok = rgm1x_sprite_set(&x, (uint8_t)id, xc, yc, out, &sid);
        chk(who, "resolves", ok);
        if (!ok) continue;
        uint8_t want = v;
        if (v >= 0xF0 && v != 0xF8) {
          uint32_t e = sp + (uint32_t)((v & 0x0F) - 1) * 4;
          uint8_t c = (rb(rom, e) == 1) ? xc : yc;
          want = (c < rb(rom, e + 1)) ? rb(rom, e + 2) : rb(rom, e + 3);
        } else if (v == 0xF8) want = sid;   /* checked by the pins below */
        chk(who, "set id", sid == want);
        chk(who, "11 set bytes", memcmp(out, rom + sps + (uint32_t)(sid - 1) * 11, 11) == 0);
      }
    }
    /* toggles: independent walk of the table */
    for (uint32_t id = 0; id < g.num_maps; id++) {
      GbMap1Toggle t[32]; uint8_t n = 0; uint8_t k = 0; int good = 1;
      char who[48]; snprintf(who, sizeof who, "%s toggles map %u", w->rom, id);
      chk(who, "toggles ok", rgm1x_toggles(&x, (uint8_t)id, t, 32, &n));
      for (uint32_t i = 0; i < 255 && rb(rom, tg + i * 3) != 0xFF; i++) {
        if (rb(rom, tg + i * 3) != id) continue;
        if (k >= n || t[k].obj != rb(rom, tg + i * 3 + 1) || t[k].toggle_id != i) good = 0;
        k++;
      }
      chk(who, "same entries", good && k == n);
    }
    { GbMap1Toggle t[4]; uint8_t n = 0;
      chk(w->rom, "Pallet has the Oak toggle", rgm1x_toggles(&x, 0, t, 4, &n) && n >= 1);
      chk(w->rom, "cap 0 refuses a map that has entries", !rgm1x_toggles(&x, 0, t, 0, &n));
    }
  }
  /* ---- the split rule, pinned to the decomp's own numbers ----------------- */
  {
    uint8_t o[11], s_pewter, s_pallet, s_vermil, s_silence, s_fuchsia, s_lav, t, s;
    chk(w->rom, "set refs", rgm1x_sprite_set(&x, 2, 0, 0, o, &s_pewter) && rgm1x_sprite_set(&x, 0, 0, 0, o, &s_pallet) &&
        rgm1x_sprite_set(&x, 5, 0, 0, o, &s_vermil) && rgm1x_sprite_set(&x, 13, 0, 0, o, &t) /* route 2 */ &&
        rgm1x_sprite_set(&x, 7, 0, 0, o, &s_fuchsia) && rgm1x_sprite_set(&x, 4, 0, 0, o, &s_lav));
    chk(w->rom, "Route 13 set", rgm1x_sprite_set(&x, 24, 0, 0, o, &s_silence));
    /* Route 2: north/south at Y 37: 36 -> Pewter/Cerulean set, 37 -> Pallet/Viridian set */
    chk(w->rom, "Route 2 y=36 north", rgm1x_sprite_set(&x, 13, 0, 36, o, &s) && s == s_pewter);
    chk(w->rom, "Route 2 y=37 south", rgm1x_sprite_set(&x, 13, 0, 37, o, &s) && s == s_pallet);
    chk(w->rom, "Route 2 ignores X", rgm1x_sprite_set(&x, 13, 99, 36, o, &s) && s == s_pewter);
    /* Route 11 (map 29): east/west at X 57: 56 -> Vermilion, 57 -> Silence Bridge */
    chk(w->rom, "Route 11 x=56 west", rgm1x_sprite_set(&x, 22, 56, 0, o, &s) && s == s_vermil);
    chk(w->rom, "Route 11 x=57 east", rgm1x_sprite_set(&x, 22, 57, 0, o, &s) && s == s_silence);
    chk(w->rom, "Route 11 ignores Y", rgm1x_sprite_set(&x, 22, 56, 99, o, &s) && s == s_vermil);
    /* Route 20 (map 32): x<43 Pallet; x>=62 Fuchsia; 55<=x<62 split Y at 8; 43<=x<55 split Y at 13; Y< -> Fuchsia */
    chk(w->rom, "Route 20 x=42", rgm1x_sprite_set(&x, 31, 42, 0, o, &s) && s == s_pallet);
    chk(w->rom, "Route 20 x=62", rgm1x_sprite_set(&x, 31, 62, 50, o, &s) && s == s_fuchsia);
    chk(w->rom, "Route 20 x=57 y=7", rgm1x_sprite_set(&x, 31, 57, 7, o, &s) && s == s_fuchsia);
    chk(w->rom, "Route 20 x=57 y=8", rgm1x_sprite_set(&x, 31, 57, 8, o, &s) && s == s_pallet);
    chk(w->rom, "Route 20 x=50 y=12", rgm1x_sprite_set(&x, 31, 50, 12, o, &s) && s == s_fuchsia);
    chk(w->rom, "Route 20 x=50 y=13", rgm1x_sprite_set(&x, 31, 50, 13, o, &s) && s == s_pallet);
    chk(w->rom, "indoor map refused", !rgm1x_sprite_set(&x, 0x25, 0, 0, o, &s));
    (void)s_lav;
  }
  /* ---- seams (trace sec. 2): conn y/x taken from the ROM records ---------- */
  {
    GbMap1Header src, tgt; uint8_t cy = 0, cx = 0, mid = 0, ox = 0, oy = 0;
    char* who = "seam";
    chk(who, "Pallet", rgm1_header(&g, 0, &src));
    conn_dir_check(who, &src, GBMAP_SEAM_N, &cy, &cx, &mid);
    chk(who, "Pallet N -> Route 1", mid == 12 && rgm1_header(&g, mid, &tgt));
    chk(who, "Pallet N (8,0) -> (8,35)", gbmap_seam_land(GBMAP_SEAM_N, cy, cx, 8, 0, tgt.width, tgt.height, &ox, &oy) && ox == 8 && oy == 35);
    chk(who, "Viridian", rgm1_header(&g, 1, &src));
    conn_dir_check(who, &src, GBMAP_SEAM_N, &cy, &cx, &mid);
    chk(who, "Viridian N -> Route 2", mid == 13 && rgm1_header(&g, mid, &tgt));
    chk(who, "Viridian N (14,0) -> (4,71)", gbmap_seam_land(GBMAP_SEAM_N, cy, cx, 14, 0, tgt.width, tgt.height, &ox, &oy) && ox == 4 && oy == 71);
    chk(who, "Pewter", rgm1_header(&g, 2, &src));
    conn_dir_check(who, &src, GBMAP_SEAM_E, &cy, &cx, &mid);
    chk(who, "Pewter E -> Route 3", mid == 14 && rgm1_header(&g, mid, &tgt));
    chk(who, "Pewter E (39,10) -> (0,2)", gbmap_seam_land(GBMAP_SEAM_E, cy, cx, 39, 10, tgt.width, tgt.height, &ox, &oy) && ox == 0 && oy == 2);
    chk(who, "W/E set X, not add (x=39 would give 39)", ox != 39);
    chk(who, "Cerulean", rgm1_header(&g, 3, &src));
    conn_dir_check(who, &src, GBMAP_SEAM_S, &cy, &cx, &mid);
    chk(who, "Cerulean S -> Route 5", rgm1_header(&g, mid, &tgt));
    chk(who, "Cerulean S x=3 lands outside", !gbmap_seam_land(GBMAP_SEAM_S, cy, cx, 3, 35, tgt.width, tgt.height, &ox, &oy));
    chk(who, "bad dir refused", !gbmap_seam_land(4, 0, 0, 0, 0, 10, 10, &ox, &oy));
  }
  free(rom);
}

static void test_x2(void) {
  static const X1Want RED = { "Red.gb", "assets/upstream/pokered/symbols/pokered.sym", "pokered",
                              0xC04D, 0xCEEB, 0x17A64, 0x17A89, 0x17AB9, 0xCAEA };
  static const X1Want YEL = { "Yellow.gb", "assets/upstream/pokeyellow/symbols/pokeyellow.sym", "pokeyellow",
                              0xFC000, 0xCB95, 0x141E6, 0x1420B, 0x1423B, 0xC892 };
  test_x2_game(&RED, 1);
  test_x2_game(&YEL, 0);
}


/* ---- B533-A: rgm1x_script_trainer (gym leaders and the other hand-written trainers) ----------------------------------------- */
typedef struct { MemCtx m; RomGbMap1 g; RomGbMap1X x; uint8_t* rom; } StEnv;
static bool st_open(StEnv* e, uint8_t* rom, long rn) {
  static uint8_t sc[ROM_GBMAP_SCRATCH_MIN];
  e->rom = rom; e->m.buf = rom; e->m.size = (uint32_t)rn;
  return rgm1_open(&e->g, mem_read, &e->m, (uint32_t)rn, sc, sizeof sc) && rgm1x_open(&e->x, &e->g, sc, sizeof sc);
}
static uint32_t st_off(uint8_t bank, uint16_t a) { return a < 0x4000u ? a : (uint32_t)bank * 0x4000u + (uint32_t)(a - 0x4000u); }
/* the file offsets, read independently of the code under test: the trainer text `text_id` of map `id`, and the map script */
static bool st_where(StEnv* e, uint8_t id, uint8_t text_id, GbMap1Header* h, uint32_t* text, uint32_t* script) {
  if (!rgm1_header(&e->g, id, h)) return false;
  const uint8_t* r = e->rom + h->hdr_off;
  uint32_t tp = st_off(h->bank, (uint16_t)(r[5] | (r[6] << 8))) + 2u * (uint32_t)(text_id - 1u);
  *text = st_off(h->bank, (uint16_t)(e->rom[tp] | (e->rom[tp + 1] << 8)));
  *script = st_off(h->bank, (uint16_t)(r[7] | (r[8] << 8)));
  return true;
}
static bool st_call(StEnv* e, uint8_t map, uint8_t text_id, uint16_t* f, uint8_t* story) {
  GbMap1Header h;
  return rgm1_header(&e->g, map, &h) && rgm1x_script_trainer(&e->x, &h, text_id, f, story, NULL);
}
/* every trainer object of `map` through the reader: how many are accepted */
static int st_accepted_in(StEnv* e, uint8_t map) {
  GbMap1Header h; GbMap1Objects ob; int n = 0; uint16_t f; uint8_t st;
  if (!rgm1_header(&e->g, map, &h) || !rgm1_objects(&e->g, &h, &ob)) return -1;
  for (uint8_t i = 0; i < ob.nobjs; i++)
    if (ob.obj[i].kind == GBMAP1_OBJ_TRAINER && rgm1x_script_trainer(&e->x, &h, (uint8_t)(ob.obj[i].raw[5] & 0x3Fu), &f, &st, NULL)) n++;
  return n;
}

static void test_script_trainer(const char* rom_file) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  long rn = 0; uint8_t* rom = file_load(path, &rn);
  if (!rom) { printf("  [%s] SKIP script trainer (corpus absent)\n", rom_file); return; }
  g_ran++;
  uint8_t* orig = (uint8_t*)malloc((size_t)rn);
  if (!orig) { free(rom); return; }
  memcpy(orig, rom, (size_t)rn);
  StEnv e; uint16_t f = 0; uint8_t st = 9; GbMap1Header h; uint32_t text, script;
  chk(rom_file, "script trainer: open", st_open(&e, rom, rn));
  /* Brock = Pewter Gym (map 54) text 1: flag 119 (EVENT_BEAT_BROCK), STORY */
  chk(rom_file, "Brock (54/text 1): flag 119, STORY", st_call(&e, 54, 1, &f, &st) && f == 119 && st == 1);
  /* B548-A: the ten the extended rule (a-f) finds, by decomp event (BEAT_*), on both ROMs; each is STORY. The four G/S/T trainers
   * (Oak's Lab 40, SS Anne 2F 96, Game Corner 135, Silph Co 11F 235) stay refused until b548b. */
  static const struct { uint8_t map, text; uint16_t flag; const char* what; } ST_WANT[] = {
    { 35, 1, 1345, "Route 24 Rocket (gift)" }, { 166, 1, 665, "Blaine (jp-follow)" },
    { 166, 2, 666, "Cinnabar quiz 0" }, { 166, 3, 667, "quiz 1" }, { 166, 4, 668, "quiz 2" }, { 166, 5, 669, "quiz 3" },
    { 166, 6, 670, "quiz 4" }, { 166, 7, 671, "quiz 5" }, { 166, 8, 672, "quiz 6 (literal set)" }, { 177, 1, 849, "Karate master (chain + unique)" } };
  for (unsigned k = 0; k < sizeof ST_WANT / sizeof ST_WANT[0]; k++) {
    char msg[96]; snprintf(msg, sizeof msg, "%s (%u/text %u): flag %u, STORY", ST_WANT[k].what, ST_WANT[k].map, ST_WANT[k].text, ST_WANT[k].flag);
    uint16_t at = 0xFFFF; GbMap1Header hh;
    bool ok = rgm1_header(&e.g, ST_WANT[k].map, &hh) && rgm1x_script_trainer(&e.x, &hh, ST_WANT[k].text, &f, &st, &at);
    chk(rom_file, msg, ok && f == ST_WANT[k].flag && st == 1 && at < 0x200);
  }
  chk(rom_file, "Oak's Lab (40): refused until b548b", st_accepted_in(&e, 40) == 0);
  chk(rom_file, "SS Anne 2F (96): refused until b548b", st_accepted_in(&e, 96) == 0);
  chk(rom_file, "Game Corner (135): refused until b548b", st_accepted_in(&e, 135) == 0);
  chk(rom_file, "Silph Co 11F (235): refused until b548b", st_accepted_in(&e, 235) == 0);
  chk(rom_file, "karate dojo (177): exactly 1 trainer accepted", st_accepted_in(&e, 177) == 1);
  chk(rom_file, "Cinnabar gym (166): 8 trainers accepted (Blaine + 7 quiz)", st_accepted_in(&e, 166) == 8);
  memset(&h, 0, sizeof h);
  chk(rom_file, "guards: null and text id 0", !rgm1x_script_trainer(NULL, &h, 1, &f, &st, NULL) && !rgm1x_script_trainer(&e.x, NULL, 1, &f, &st, NULL) &&
      !rgm1x_script_trainer(&e.x, &h, 1, NULL, &st, NULL) && !st_call(&e, 54, 0, &f, &st));
  chk(rom_file, "a header trainer (Pewter gym's other trainer, text 2) is not a script trainer", !st_call(&e, 54, 2, &f, &st));
  chk(rom_file, "script trainer: where", st_where(&e, 54, 1, &h, &text, &script));
  /* the text head must be 08 FA lo hi CB 7F (bit 7,a) and the engage + set shapes sit where the plan measured them */
  chk(rom_file, "Brock's text head is 08 FA .. .. CB 7F", rom[text] == 0x08 && rom[text + 1] == 0xFA && rom[text + 4] == 0xCB && rom[text + 5] == 0x7F);
  int engage = -1, set = -1;
  for (uint32_t k = 0; k < 90u; k++) if (rom[text + k] == 0x21 && rom[text + k + 3] == 0xCB && rom[text + k + 4] == 0xF6 && rom[text + k + 5] == 0xCB && rom[text + k + 6] == 0xFE) { engage = (int)k; break; }
  for (uint32_t k = 0; k < 0x180u; k++) if (rom[script + k] == 0x21 && rom[script + k + 1] == rom[text + 2] && rom[script + k + 2] == rom[text + 3] && rom[script + k + 3] == 0xCB && rom[script + k + 4] == 0xFE) { set = (int)k; break; }
  chk(rom_file, "the engage prologue and the map script's set 7,[hl] are found independently", engage >= 0 && set >= 0);
  if (engage < 0 || set < 0) { free(orig); free(rom); return; }
  /* whole ROM: exactly 20 trainer objects are accepted, all STORY, none of them a header trainer (the two readers are disjoint) */
  { int acc = 0, story_n = 0, both = 0;
    static GbMap1Objects ob;
    for (uint32_t id = 0; id < e.g.num_maps && id < 256u; id++) {
      GbMap1Header hh; if (!rgm1_header(&e.g, (uint8_t)id, &hh) || !rgm1_objects(&e.g, &hh, &ob)) continue;
      for (uint8_t i = 0; i < ob.nobjs; i++) {
        if (ob.obj[i].kind != GBMAP1_OBJ_TRAINER) continue;
        uint8_t tx = (uint8_t)(ob.obj[i].raw[5] & 0x3Fu), s2 = 0; uint16_t f1, f2;
        bool a = rgm1x_script_trainer(&e.x, &hh, tx, &f1, &s2, NULL), b = rgm1x_trainer_flag(&e.x, &hh, tx, &f2);
        if (a) { acc++; story_n += s2; }
        if (a && b) both++;
      }
    }
    printf("  [%s] script trainers accepted over the whole ROM: %d (STORY %d, also header trainers %d)\n", rom_file, acc, story_n, both);
    chk(rom_file, "20 script trainers over the whole ROM, all STORY, none also a header trainer (B548-A: 10 -> 20)", acc == 20 && story_n == 20 && both == 0);
  }
  /* mutations of one byte each: the reader must refuse */
  rom[text + engage + 4] = 0x00;
  chk(rom_file, "engage `set 6,[hl]` zeroed -> refused (M1: the engage check is load-bearing)", !st_call(&e, 54, 1, &f, &st));
  memcpy(rom, orig, (size_t)rn);
  rom[text + 5] = 0x78;     /* bit 7,b */
  chk(rom_file, "text `bit 7,b` instead of `bit 7,a` -> refused [F1]", !st_call(&e, 54, 1, &f, &st));
  rom[text + 5] = 0xF8;     /* set 7,b */
  chk(rom_file, "text `set 7,b` -> refused [F1]", !st_call(&e, 54, 1, &f, &st));
  memcpy(rom, orig, (size_t)rn);
  rom[script + set + 4] = 0xF8;   /* the map script sets 7,b */
  chk(rom_file, "map script `set 7,b` instead of `set 7,[hl]` -> refused [F1] (M2: the map-script confirm is load-bearing)", !st_call(&e, 54, 1, &f, &st));
  rom[script + set + 4] = 0xF6;   /* the map script sets 6,[hl]: a different bit */
  chk(rom_file, "map script sets another bit of the same byte -> refused", !st_call(&e, 54, 1, &f, &st));
  memcpy(rom, orig, (size_t)rn);
  rom[text + 2] ^= 0x01;    /* the event byte moves: the script no longer sets what the text tests */
  chk(rom_file, "text tests another byte than the script sets -> refused", !st_call(&e, 54, 1, &f, &st));
  rom[text + 2] = 0x00; rom[text + 3] = 0x00;
  chk(rom_file, "text tests an address outside the event array -> refused", !st_call(&e, 54, 1, &f, &st));
  memcpy(rom, orig, (size_t)rn);
  /* synthetic: a script that does nothing after `set F` -> PLAIN; one more state write -> STORY (M3 / M3b) */
  { const uint8_t sy[6] = { 0x21, rom[text + 2], rom[text + 3], 0xCB, 0xFE, 0xC9 };
    memcpy(rom + script, sy, 6);   /* the first match wins: the script's own later set is never reached */
    chk(rom_file, "synthetic `set F; ret` -> flag 119, PLAIN [F8]", st_call(&e, 54, 1, &f, &st) && f == 119 && st == 0);
    rom[script + 5] = 0xEA;   /* ld [nn],a */
    chk(rom_file, "synthetic `set F; ld [nn],a` -> STORY", st_call(&e, 54, 1, &f, &st) && f == 119 && st == 1);
    rom[script + 5] = 0xCD;   /* call */
    chk(rom_file, "synthetic `set F; call` -> STORY", st_call(&e, 54, 1, &f, &st) && st == 1);
    rom[script + 5] = 0xCB; rom[script + 6] = 0xC6;   /* a second set b,[hl] */
    chk(rom_file, "synthetic `set F; set 0,[hl]` -> STORY", st_call(&e, 54, 1, &f, &st) && st == 1);
    rom[script + 5] = 0xC3; rom[script + 6] = 0xEA;   /* a jp ends the window before the store */
    chk(rom_file, "synthetic `set F; jp ..; ld [nn],a` -> PLAIN (the window stops at jp)", st_call(&e, 54, 1, &f, &st) && st == 0);
    memcpy(rom, orig, (size_t)rn);
    /* B548-A bound edge: the confirming write must START before min(text table - script, 0x200). Brock's bound is 174 (Red) / 175 (Yellow),
     * measured independently here from the header. A 5-byte set at bound-5 is found; at bound+2 it is refused. The sweep reads in
     * 64 B windows with a 7 B overlap (step 57), so the positions at the seams (56 / 57, 113 / 114) are checked too. */
    GbMap1Header hb; uint32_t tx0, sc0;
    chk(rom_file, "bound: where", st_where(&e, 54, 1, &hb, &tx0, &sc0));
    { const uint8_t* hr = rom + hb.hdr_off; uint16_t tpt = (uint16_t)(hr[5] | (hr[6] << 8)), scr = (uint16_t)(hr[7] | (hr[8] << 8));
      unsigned bound = (unsigned)(tpt - scr);
      printf("  [%s] Brock's bound = %u\n", rom_file, bound);
      chk(rom_file, "Brock's bound is 174 (Red) / 175 (Yellow)", bound == (strcmp(rom_file, "Red.gb") == 0 ? 174u : 175u));
      memcpy(rom, orig, (size_t)rn); rom[script + set + 4] = 0xF8;
      memcpy(rom + script + bound - 5u, sy, 5);
      chk(rom_file, "the `set` ending exactly at the bound (start bound-5) -> found, flag 119", st_call(&e, 54, 1, &f, &st) && f == 119);
      memcpy(rom, orig, (size_t)rn); rom[script + set + 4] = 0xF8;
      memcpy(rom + script + bound + 2u, sy, 5);
      chk(rom_file, "the `set` starting at bound+2 (past the text-table start) -> refused [S1]", !st_call(&e, 54, 1, &f, &st));
      static const uint16_t AT[] = { 56, 57, 113, 114 };   /* the chunk seams: ST_CHUNK - 7 = 57 */
      for (unsigned k = 0; k < sizeof AT / sizeof AT[0]; k++) {
        memcpy(rom, orig, (size_t)rn); rom[script + set + 4] = 0xF8;
        memcpy(rom + script + AT[k], sy, 5);
        char msg[96]; snprintf(msg, sizeof msg, "the `set` at script offset %u (a read-window seam) -> found, flag 119", AT[k]);
        chk(rom_file, msg, st_call(&e, 54, 1, &f, &st) && f == 119);
      }
    }
    memcpy(rom, orig, (size_t)rn);
  }
  /* B548-A synthetic guards (S6-S11). Each patches one place in a fresh copy and expects a refusal; the baseline row is checked first so
   * a refusal cannot come from anywhere else. All the offsets are found here from the bytes, not from the code under test. */
  { GbMap1Header hh; uint32_t t1, s1; uint16_t f2; uint8_t st2;
    /* S6: the karate master's OR store `ld a,[ev]; or 3E; ld [ev],a`; 3F sets a second tested bit, so two candidates confirm */
    memcpy(rom, orig, (size_t)rn);
    chk(rom_file, "S6: where (karate 177/1)", st_where(&e, 177, 1, &hh, &t1, &s1));
    int orat = -1;
    for (uint32_t k = 0; k < 0x200u; k++) if (rom[s1 + k] == 0xFA && rom[s1 + k + 3] == 0xF6 && rom[s1 + k + 4] == 0x3E && rom[s1 + k + 5] == 0xEA && rom[s1 + k + 1] == rom[t1 + 2] && rom[s1 + k + 2] == rom[t1 + 3]) { orat = (int)k; break; }
    chk(rom_file, "S6: the karate OR 3E store is in the script", orat >= 0);
    if (orat >= 0) {
      chk(rom_file, "S6: baseline karate accepted (849)", st_call(&e, 177, 1, &f2, &st2) && f2 == 849);
      rom[s1 + orat + 4] = 0x3F;
      chk(rom_file, "S6: OR mask 3E -> 3F confirms two candidates -> refused (unique rule)", !st_call(&e, 177, 1, &f2, &st2));
      memcpy(rom, orig, (size_t)rn);
    }
    /* S7 / S8: Route 24 (35/1) is a gift: the text sets its own tested bit; the script sets exactly one other bit of the byte */
    chk(rom_file, "S7: where (Route 24 35/1)", st_where(&e, 35, 1, &hh, &t1, &s1));
    int own = -1, fa = -1;   /* the head is `08 21 nn nn CB 8E FA ev ..` (a `res` prefix): find the FA, then the text's own `ld hl,ev; set b,[hl]` */
    for (uint32_t k = 1; k < 8u && fa < 0; k++) if (rom[t1 + k] == 0xFA) fa = (int)k;
    for (uint32_t k = 10; fa > 0 && k < 58u; k++) if (rom[t1 + k] == 0x21 && rom[t1 + k + 1] == rom[t1 + fa + 1] && rom[t1 + k + 2] == rom[t1 + fa + 2] && rom[t1 + k + 3] == 0xCB && (rom[t1 + k + 4] & 0xC7) == 0xC6) { own = (int)k; break; }
    chk(rom_file, "S7: Route 24's text sets its own bit", own >= 0 && fa > 0);
    if (own >= 0 && fa > 0) {
      chk(rom_file, "S7: baseline Route 24 accepted (1345)", st_call(&e, 35, 1, &f2, &st2) && f2 == 1345);
      rom[t1 + own + 3] = 0x00; rom[t1 + own + 4] = 0x00;   /* NOP the text's own `set` */
      chk(rom_file, "S7: the text's own `set` NOPed -> not a gift -> refused", !st_call(&e, 35, 1, &f2, &st2));
      memcpy(rom, orig, (size_t)rn);
      /* S8: a second literal set of another bit of the same byte, planted at the last 5 B of the script region */
      uint16_t tpt = (uint16_t)(rom[hh.hdr_off + 5] | (rom[hh.hdr_off + 6] << 8)), scr = (uint16_t)(rom[hh.hdr_off + 7] | (rom[hh.hdr_off + 8] << 8));
      unsigned bnd = (unsigned)(tpt - scr); if (bnd > 0x200u) bnd = 0x200u;
      unsigned cb = (rom[t1 + own + 4] >> 3) & 7u, gb = 1345u & 7u, nb = 0;
      while (nb == cb || nb == gb) nb++;
      const uint8_t two[5] = { 0x21, rom[t1 + fa + 1], rom[t1 + fa + 2], 0xCB, (uint8_t)(0xC6u | (nb << 3)) };
      memcpy(rom + s1 + bnd - 5u, two, 5);
      chk(rom_file, "S8: a second literal set in Route 24's byte -> two others -> refused", !st_call(&e, 35, 1, &f2, &st2));
      memcpy(rom, orig, (size_t)rn);
    }
    /* S9: the text table below the script (a layout the rule does not know): the text pointer is copied there so only the guard can refuse */
    chk(rom_file, "S9: where (Brock 54/1)", st_where(&e, 54, 1, &hh, &t1, &s1));
    { uint16_t scr = (uint16_t)(rom[hh.hdr_off + 7] | (rom[hh.hdr_off + 8] << 8)), tpt = (uint16_t)(rom[hh.hdr_off + 5] | (rom[hh.hdr_off + 6] << 8));
      uint16_t nt = (uint16_t)(scr - 0x40u);   /* a table 64 B below the script, still in this bank */
      uint32_t tb = st_off(hh.bank, nt), ob = st_off(hh.bank, tpt);
      rom[tb] = rom[ob]; rom[tb + 1] = rom[ob + 1];
      rom[hh.hdr_off + 5] = (uint8_t)(nt & 0xFFu); rom[hh.hdr_off + 6] = (uint8_t)(nt >> 8);
      chk(rom_file, "S9: text table below the script -> refused", !st_call(&e, 54, 1, &f2, &st2));
      memcpy(rom, orig, (size_t)rn);
    }
    /* S10 / S11: Blaine (166/1) reaches its engage prologue through a `jp`; its target is moved out of the bank window / an illegal opcode is put before it */
    chk(rom_file, "S10: where (Blaine 166/1)", st_where(&e, 166, 1, &hh, &t1, &s1));
    int jpat = -1;
    for (uint32_t k = 6; k < 60u && jpat < 0; k++) if (rom[t1 + k] == 0xC3) {
      uint16_t a = (uint16_t)(rom[t1 + k + 1] | (rom[t1 + k + 2] << 8)); if (a < 0x4000u || a >= 0x8000u) continue;
      uint32_t to = st_off(hh.bank, a);
      for (uint32_t j = 0; j < 32u; j++) if (rom[to + j] == 0x21 && rom[to + j + 3] == 0xCB && rom[to + j + 4] == 0xF6 && rom[to + j + 5] == 0xCB && rom[to + j + 6] == 0xFE) { jpat = (int)k; break; }
    }
    chk(rom_file, "S10: Blaine's text jumps to its engage prologue", jpat >= 0 && rom[t1 + 1] == 0xFA);
    if (jpat >= 0 && rom[t1 + 1] == 0xFA) {
      chk(rom_file, "S10: baseline Blaine accepted (665)", st_call(&e, 166, 1, &f2, &st2) && f2 == 665);
      rom[t1 + jpat + 1] = 0x00; rom[t1 + jpat + 2] = 0xD0;   /* jp $D000 */
      { uint32_t far = st_off(hh.bank, 0xD000u);   /* plant a real engage prologue where an unguarded read would land (a later bank) */
        static const uint8_t eng[7] = { 0x21, 0x00, 0x00, 0xCB, 0xF6, 0xCB, 0xFE };
        chk(rom_file, "S10: the unguarded target lies inside the ROM", far + 7u < (uint32_t)rn);
        if (far + 7u < (uint32_t)rn) memcpy(rom + far, eng, 7); }
      chk(rom_file, "S10: `C3 00 D0` as the jump target -> refused (outside the bank window)", !st_call(&e, 166, 1, &f2, &st2));
      memcpy(rom, orig, (size_t)rn);
      rom[t1 + 6] = 0xD3;   /* an illegal opcode right after `bit b,a` (the walk's first stop): it ends the walk, no loop */
      chk(rom_file, "S11: illegal opcode 0xD3 in the walked text -> refused, no hang", !st_call(&e, 166, 1, &f2, &st2));
      memcpy(rom, orig, (size_t)rn);
    }
  }
  /* a ROM whose hidden tables did not locate has no event base: no script trainer either (as rgm1x_trainer_flag) */
  { RomGbMap1X xb = e.x; xb.hid_ok = 0; GbMap1Header hh; chk(rom_file, "hid_ok = 0 -> refused", rgm1_header(&e.g, 54, &hh) && !rgm1x_script_trainer(&xb, &hh, 1, &f, &st, NULL)); }
  free(orig);
  free(rom);
}


/* ---- B548-B/C1: rgm1x_mapscript_trainer (rules G / S / T): the four map-script trainers -------------------------------------- */
typedef struct { uint8_t map, obj, kind; uint16_t flag; const char* what; } MsWant;
static const MsWant MS_WANT[4] = {
  { 40, 0, GBMS1_G, 35, "Oak's Lab rival (EVENT_BATTLED_RIVAL_IN_OAKS_LAB)" },
  { 235, 2, GBMS1_G, 1935, "Silph Co 11F Giovanni (EVENT_BEAT_SILPH_CO_GIOVANNI)" },
  { 96, 1, GBMS1_S, (uint16_t)(117u | (4u << 8)), "SS Anne 2F rival (wSSAnne2FCurScript byte 117 -> 4)" },
  { 135, 10, GBMS1_T, 70, "Game Corner rocket (TOGGLE_GAME_CORNER_ROCKET)" } };

/* locate the facts on the (possibly patched) image behind e */
static bool ms_facts(StEnv* e, GbGive1* gv, GbMsLoc* loc) {
  static uint8_t sc[64];
  return rgm1x_give_locate(&e->x, sc, sizeof sc, gv) && rgm1x_ms_locate(&e->x, sc, gv, loc);
}
/* the rule on object `obj` of map `map` (its text id read from the object list) */
static bool ms_call(StEnv* e, const GbMsLoc* loc, uint8_t map, uint8_t obj, GbMs1* out) {
  GbMap1Header h; uint8_t tx = 0;
  return rgm1_header(&e->g, map, &h) && rgm1_object_text(&e->g, &h, obj, &tx) && rgm1x_mapscript_trainer(&e->x, &h, obj, tx, loc, out);
}
/* every trainer object of the ROM that the rule accepts (also: how many header / script-rule trainers it names too, and their flags disagreeing) */
static int ms_scan(StEnv* e, const GbMsLoc* loc, int* both, int* bad_story, int* hit_want) {
  int n = 0; *both = 0; *bad_story = 0; *hit_want = 0;
  for (unsigned m = 0; m < 256u; m++) {
    GbMap1Header h; GbMap1Objects ob; GbMs1 o; uint16_t f; uint8_t st;
    if (!rgm1_header(&e->g, (uint8_t)m, &h) || !rgm1_objects(&e->g, &h, &ob)) continue;
    for (uint8_t i = 0; i < ob.nobjs; i++) {
      if (ob.obj[i].kind != GBMAP1_OBJ_TRAINER) continue;
      uint8_t tx = (uint8_t)(ob.obj[i].raw[5] & 0x3Fu);
      if (!rgm1x_mapscript_trainer(&e->x, &h, i, tx, loc, &o)) continue;
      if (rgm1x_trainer_flag(&e->x, &h, tx, &f) || rgm1x_script_trainer(&e->x, &h, tx, &f, &st, NULL)) {   /* named by a header / script rule first (gb_maplist1's order): the flags must agree */
        /* known, order-dependent: Silph 11F (map 235) other trainers share Giovanni's chain, so run alone the rule gives them 1935; the header rule names them first in gb_maplist1's order, so it never shows */
        if (o.kind == GBMS1_G && o.flag != f && m != 235u) (*both)++;
        continue;
      }
      n++;
      if (o.story != 1u) (*bad_story)++;
      for (int k = 0; k < 4; k++) if (MS_WANT[k].map == m && MS_WANT[k].obj == i && MS_WANT[k].kind == o.kind && MS_WANT[k].flag == o.flag) (*hit_want)++;
    }
  }
  return n;
}
/* the map script's head, found from the bytes: state byte address and the state table's file offset */
static bool ms_head_at(StEnv* e, uint8_t map, uint32_t* tbl, uint16_t* cs) {
  GbMap1Header h;
  if (!rgm1_header(&e->g, map, &h)) return false;
  const uint8_t* r = e->rom + h.hdr_off;
  uint32_t sb = st_off(h.bank, (uint16_t)(r[7] | (r[8] << 8)));
  uint16_t lo = (uint16_t)(e->x.wevent - 0x157u);
  for (uint32_t k = 3; k < 32u; k++) {
    uint16_t a = (uint16_t)(e->rom[sb + k + 1] | (e->rom[sb + k + 2] << 8));
    if (e->rom[sb + k] == 0xFAu && a >= lo && a < (uint16_t)(lo + 200u) && (e->rom[sb + k - 3] == 0x21 || e->rom[sb + k - 3] == 0x11)) {
      *cs = a; *tbl = st_off(h.bank, (uint16_t)(e->rom[sb + k - 2] | (e->rom[sb + k - 1] << 8))); return true;
    }
  }
  return false;
}

static void test_mapscript(const char* rom_file) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  long rn = 0; uint8_t* rom = file_load(path, &rn);
  if (!rom) { printf("  [%s] SKIP map-script trainers (corpus absent)\n", rom_file); return; }
  g_ran++;
  uint8_t* orig = (uint8_t*)malloc((size_t)rn);
  if (!orig) { free(rom); return; }
  memcpy(orig, rom, (size_t)rn);
  StEnv e; GbGive1 gv; GbMsLoc loc; GbMs1 o;
  chk(rom_file, "map-script: open + locate", st_open(&e, rom, rn) && ms_facts(&e, &gv, &loc) && loc.ok);
  /* located facts (the decomp: hide predef id 0x11, wToggleableObjectIndex = 0xCC4D in both ROMs; wCurOpponent = wevent - 0x6EE) */
  chk(rom_file, "located facts: hide predef 0x11, togi 0xCC4D", gv.hide == 0x11u && gv.togi == 0xCC4Du && loc.hide == 0x11u && loc.togi == 0xCC4Du);
  chk(rom_file, "located facts: wCurOpponent == wevent - 0x6EE", loc.copp == (uint16_t)(e.x.wevent - 0x6EEu));
  for (int k = 0; k < 4; k++) {
    bool ok = ms_call(&e, &loc, MS_WANT[k].map, MS_WANT[k].obj, &o);
    chk(rom_file, MS_WANT[k].what, ok && o.kind == MS_WANT[k].kind && o.flag == MS_WANT[k].flag && o.story == 1u);
  }
  { int both, bs, hit, n = ms_scan(&e, &loc, &both, &bs, &hit);
    printf("  [%s] B548-B: %d map-script trainers over the whole ROM (%d outside Silph 11F disagree with a header/script rule that also names them, %d wrong story, %d wanted hit)\n", rom_file, n, both, bs, hit);
    chk(rom_file, "over every trainer text: exactly the four, each with its wanted flag, outside Silph 11F no G flag disagrees with a header/script rule that also names the trainer (gb_maplist1 runs the header rules first), all STORY", n == 4 && hit == 4 && both == 0 && bs == 0); }
  /* the shared chain helper's hop list: SS Anne's entry chain ends at the bare-ret entry 4 */
  chk(rom_file, "SS Anne: linked entry's hop list ends at the value-4 entry", ms_call(&e, &loc, 96, 1, &o) && o.nhops >= 2u && o.nhops <= GBMS1_HOPS && o.hops[o.nhops - 1u] == 4u && o.hops[0] == o.entry);

  uint32_t tbl = 0; uint16_t cs = 0;
  chk(rom_file, "SS Anne: head found from the bytes", ms_head_at(&e, 96, &tbl, &cs) && cs == (uint16_t)(e.x.wevent - 0x157u + 117u));
  if (tbl) {
    /* B4: the end entry of the chain is no bare `ret` (`nop; ret`): S refuses, and T refuses too (its toggle starts OFF: B5) */
    uint16_t a4 = (uint16_t)(e.rom[tbl + 8] | (e.rom[tbl + 9] << 8));
    GbMap1Header hh; rgm1_header(&e.g, 96, &hh);
    uint32_t at = st_off(hh.bank, a4);
    chk(rom_file, "B4 baseline: entry 4 is a bare ret", e.rom[at] == 0xC9u);
    e.rom[at] = 0x00; e.rom[at + 1] = 0xC9;
    chk(rom_file, "B4: entry 4 `nop; ret` -> SS Anne refused", !ms_call(&e, &loc, 96, 1, &o));
    memcpy(rom, orig, (size_t)rn);
    /* B6: a second battle entry whose chain hides the same toggle: the link must be unique, so SS Anne refuses */
    ms_call(&e, &loc, 96, 1, &o);
    uint8_t k0 = o.entry, j = (uint8_t)(k0 == 0u ? 1u : 0u);
    if (j == 4u) j = 3u;
    e.rom[tbl + 2u * j] = e.rom[tbl + 2u * k0]; e.rom[tbl + 2u * j + 1u] = e.rom[tbl + 2u * k0 + 1u];
    chk(rom_file, "B6: a second entry that is the same battle (same chain, same hide) -> SS Anne refused", !ms_call(&e, &loc, 96, 1, &o));
    memcpy(rom, orig, (size_t)rn);
  }
  { /* B5: Game Corner's rocket toggle starts OFF (0x11 instead of 0x15) -> rule T refuses */
    uint32_t t0 = e.x.toggle_off; bool found = false;
    for (uint32_t i = 0; i < 255u; i++) { const uint8_t* q = rom + t0 + i * 3u; if (q[0] == 0xFFu) break; if (q[0] == 135 && q[1] == 11) { rom[t0 + i * 3u + 2u] = 0x11; found = true; break; } }
    chk(rom_file, "B5: toggle entry found", found);
    chk(rom_file, "B5: Game Corner rocket toggle not initially ON -> rule T refuses", !ms_call(&e, &loc, 135, 10, &o));
    memcpy(rom, orig, (size_t)rn);
  }
  { /* B7: eight extra `ld a,$C9; ld [other],a` stores after engage prologues give a second WRAM target a count within 2x: no locate, no rows */
    unsigned put = 0;
    for (uint32_t i = 0x4000u; i + 16u < (uint32_t)rn && put < 8u; i++) {
      if (rom[i] == 0x21 && rom[i + 3] == 0xCB && rom[i + 4] == 0xF6 && rom[i + 5] == 0xCB && rom[i + 6] == 0xFE) {
        const uint8_t st[5] = { 0x3E, 0xC9, 0xEA, 0x6B, 0xCD };
        memcpy(rom + i + 7, st, 5); put++; i += 12;
      }
    }
    GbGive1 g2; GbMsLoc l2; int both, bs, hit;
    chk(rom_file, "B7: eight decoy stores planted", put == 8u);
    chk(rom_file, "B7: wCurOpponent locate fails without a 2x margin (loc.ok == 0)", ms_facts(&e, &g2, &l2) && l2.ok == 0u);
    chk(rom_file, "B7: no map-script trainer is accepted without the locate", ms_scan(&e, &l2, &both, &bs, &hit) == 0);
    memcpy(rom, orig, (size_t)rn);
  }
  free(orig);
  free(rom);
}

int main(void) {
  for (int i = 0; i < NWANT; i++) test_locate_and_pallet(&WANT[i]);
  test_player_map("Red.gb", "Red.sav");
  test_player_map("Yellow.gb", "Yellow.sav");
  test_block_conversion();
  test_route_headers("Red.gb");
  test_route_headers("Yellow.gb");
  test_id_past_table("Red.gb", 247, 248);
  test_id_past_table("Yellow.gb", 248, 254);
  test_negative_controls();
  test_x2();
  test_script_trainer("Red.gb");
  test_script_trainer("Yellow.gb");
  test_mapscript("Red.gb");
  test_mapscript("Yellow.gb");
  test_offgame_fails_closed(ROMS, "Gold.gbc");
  test_offgame_fails_closed(ROMS, "Crystal.gbc");
  test_offgame_fails_closed(ROMS "/..", "Emerald.gba");

  printf("host_romgbmap_test: %d checks, %d failed, %d ROM(s)/pair(s) exercised\n",
         g_check, g_fail, g_ran);
  if (g_ran == 0) { printf("(no corpus found -- SKIPPED, not a pass)\n"); return 0; }
  return g_fail ? 1 : 0;
}

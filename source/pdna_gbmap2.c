/* BACKLOG #91 M1-G2 -- Gen-2 MAP screen (read-only, current map only). See
 * pdna_gbmap2.h for the scope; mirrors pdna_gbmap.c's Gen-1 screen closely,
 * see docs/GB-MAP-DESIGN-G2.md §9 for exactly what transfers unchanged and
 * what differs. */
#include <tonc.h>
#include <string.h>

#ifndef PDNA_DELTA
#include "ff.h"               /* FIL, f_open/f_lseek/f_read/f_close, FA_READ   */
#endif

#include "pdna_gbmap2.h"
#include "pdna_gbmapinfo.h"   /* P472-M1: the info page that opens the screen */
#include "pdna_gbmaplist.h"   /* P472-M1 part B: the Gen-2 map lists */
#include "gb2_warp.h"        /* P472-T2: place mode -- the in-map teleport core; P472-B2: the cross-map build/apply */
#include "gb_riskymap.h"     /* P472-B2: the save-state warnings and the road table */
#include "rom_gbmap2.h"
#include "gb_lz.h"
#include "gb_mapzoom.h"      /* P472-Z1-A: the 1/2 and 1/4 zoom-out downsample */
#include "pdna_gbregion.h"    /* P472-Z1-C: the region view above the 1/4 level */
#include "gb_fields.h"
#include "pdna_gbscreen.h"
#include "pdna_gen12.h"       /* gb12_arena_tail/gb12_arena_tail_release      */
#include "pdna_origin_art.h"  /* PDNA_GEN2                                    */
#include "pdna_app.h"         /* msg_wait, app_gb_rom_path, app_current_save_*/
#include "gb_art_source.h"    /* GB_ROM_PATH_MAX, gb_rom_path_beside          */
#include "pdna_layout.h"      /* PDNA_GBSCR_ACT_*, PDNA_GBMAP2_WRONG_GAME     */
#include "ui.h"
#include "snd.h"

#ifdef PDNA_DELTA
#include "fused_gb.h"
#endif

static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
/* `move_mask` is the subset of `mask` that sounds like movement: while placing, L/R do
 * nothing (SIZE leaves the legend) and must not play the move sound.
 * P472-Z1-A: the map's one key wait, with Gen 3's glide (pdna_map.c:1647-1650): a D-pad held past 10 frames repeats, one step every other
 * frame, and `*fresh` says whether this return is a new press (one block) or a repeat (scaled by the zoom level). */
static u16 s_wait_glide(u16 mask, u16 move_mask, int* hold, bool* fresh) {
  const u16 dpad = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
  for (;;) {
    s_vsync();
    u16 k = key_hit(mask);
    if (k) {
      *hold = 0; *fresh = true;
      if      (k & move_mask) snd_move();
      else if (k & KEY_B) snd_back();
      return k;
    }
    u16 down = (u16)(key_curr_state() & dpad & mask);
    if (!down) { *hold = 0; continue; }
    if (++*hold > 10) { *hold = 9; *fresh = false; return down; }
  }
}
/* s_wait_glide() returns on the very frame key_poll() saw the press EDGE; a dialog that hands
 * control back to a key-reading loop must flush first or the same edge is read twice
 * (pdna_map.c s_flush_keys documents the measured consequences). */
static void s_flush_keys(void) {
  do { VBlankIntrWait(); key_poll(); } while (key_curr_state() & KEY_ANY);
  key_poll();
}
static void s_msg(const char* title, u16 ink, const char* l1, const char* l2) {
  msg_wait(title, ink, l1, l2);
}

/* ---------------------------------------------------------------- ROM I/O */
#ifndef PDNA_DELTA
static bool gbmap2_sd_read(void* ctx, uint32_t off, void* buf, uint32_t len) {
  FIL* f = (FIL*)ctx;
  UINT br = 0;
  if (!f || !buf) return false;
  if (f_lseek(f, (FSIZE_t)off) != FR_OK) return false;
  if (f_read(f, buf, (UINT)len, &br) != FR_OK) return false;
  return br == len;
}

static bool gbmap2_resolve_path(char* out, int cap) {
  const char* reg = app_gb_rom_path(PDNA_GEN2);
  if (reg && reg[0]) {
    int i = 0; for (; reg[i] && i < cap - 1; i++) out[i] = reg[i]; out[i] = 0;
    return true;
  }
  if (app_current_save_is_gb()) return gb_rom_path_beside(app_current_save_path(), PDNA_GEN2, out, cap);
  return false;
}
#endif

/* Cartridge header title check (design §10 risk 1, brief Step 4.8): the one
 * genuinely NEW silent-corruption risk in this slice. A Gold save with a
 * registered Crystal ROM (or vice-versa) would otherwise locate that ROM's
 * tables successfully and draw a plausible but WRONG map -- this is a
 * REFUSAL gate, never a locate-by-address. Measured titles (both corpus
 * ROMs): Gold "POKEMON_GLD", Crystal "PM_CRYSTAL\0". */
static bool gbmap2_title_matches(GbReadFn read, void* ctx, bool want_crystal) {
  uint8_t title[11];
  memset(title, 0, sizeof title);
  if (!read(ctx, 0x134u, title, sizeof title)) return false;
  if (want_crystal) return memcmp(title, "PM_CRYSTAL", 10) == 0;
  return memcmp(title, "POKEMON_GLD", 11) == 0 || memcmp(title, "POKEMON_SLV", 11) == 0;
}

/* ------------------------------------------------------------ view state */
#define VBW 5   /* viewport width, in BLOCKS  */
#define VBH 5   /* viewport height, in BLOCKS */
#define GBMAP2_META_CACHE_BYTES 2048u   /* max retail blockset (design §4)  */
#define GBMAP2_GFX_CACHE_BYTES  4096u   /* 256 tiles * 16 B (design §5.6)   */
/* P472-Z1-A: zoom levels, Gen 3's ladder (pdna_map.c ZL): 0 = 1:1 (or stretched, the shell's own scale), 1 = 1/2, 2 = 1/4.
 * A level shows (VBW << level) x {5, 9, 18} blocks on the same 20 x 18 tile canvas: a block is 4, 2 or 1 tile(s) wide. */
#define GBMAP2_ZMAX         2
#define GBMAP2_VB_CELLS     (GBSCR_COLS * GBSCR_ROWS)   /* the most blocks a viewport holds (1/4: 20 x 18) */
/* The zoom-out tiles live in the map screen's arena tail, past the shell, the blockset cache and the GFX cache:
 * reduced tiles (8192 B), their palette slots (512 B), the viewport's block ids (360 B). */
#define GBMAP2_ZOOM_TAIL_BYTES (GBMZ_TILES_BYTES + GBMZ_SLOT_BYTES + GBMAP2_VB_CELLS)
#define GBMAP2_SHELL_NEED_MEASURED 3072u   /* gbscr_tail_need(PDNA_GEN2, 0, 0), measured on the host */
_Static_assert(GBMAP2_SHELL_NEED_MEASURED + GBMAP2_META_CACHE_BYTES + GBMAP2_GFX_CACHE_BYTES + GBMAP2_ZOOM_TAIL_BYTES <=
               23712u /* GB12_ARENA_TAIL_SLACK */, "the Gen-2 map screen no longer fits the arena tail");

/* A blockset byte is a VRAM tile id, not a decompressed-blob index -- Gen 2
 * splits the BG tile-id space across the GBC's two VRAM banks and Crystal
 * uses both (design §6, the single biggest trap in this slice). WITHOUT
 * this remap, Crystal's ICE_PATH_B2F_MAHOGANY_SIDE renders 86.1% blank. */
static inline uint16_t gbmap2_blob_tile(uint8_t id) {
  return (id < 0x80u) ? (uint16_t)id : (uint16_t)(id - 0x80u + 96u);
}

typedef struct {
  RomGbMap2     g;
  GbMap2Map     map;
  GbMap2Tileset ts;
  int           vbx, vby;               /* viewport origin, in BLOCKS       */
  uint8_t*      block_ids;              /* this viewport's own block ids (arena tail, GBMAP2_VB_CELLS B) */
  int           bw, bh;                 /* P472-Z1-A: the viewport in BLOCKS at the current zoom level   */
  uint8_t       zlv;                    /* P472-Z1-A: zoom level, 0..GBMAP2_ZMAX. Map-local, never persisted */
  GbMzCache     zc;                     /* P472-Z1-A: the reduced tiles, keyed by (level, block)          */
  const uint8_t* gfx;                   /* the decompressed tileset (the 1:1 tile cache)                  */
  uint16_t      gfx_n;                  /* tiles in it                                                    */
  /* M1-G2 colour (BACKLOG #91, design §7.8) -- all NULL/0/false until
   * gbmap2_colour_setup() succeeds; the fixed grey ramp is the fallback
   * whenever it does not (anchor-miss or off-game, never a guess). Both
   * live on the STACK, as GbScreen itself does (see the fresh sizeof
   * measurements in this commit's own report). */
  RomGbMap2Colour colour;
  int             colour_ok;
  uint16_t        colour_pal[8 * 4];                    /* up to 8 palettes x 4 RGB15 */
  uint8_t         colour_palidx[GBSCR_COLS * GBSCR_ROWS]; /* one palette slot per cell  */
  /* review-opus D3: PalMap is one nibble per RAW tile id, 2 ids/byte -- ALL
   * 256 raw ids fit in 128 B. Cached ONCE at open (gbmap2_colour_setup())
   * so panning never re-reads it (was 360 single-byte reads per repaint --
   * one per painted CELL, not per unique tile -- on top of the viewport's
   * own 25; the brief's "panning costs zero ROM reads" promise was being
   * violated by colour alone). */
  uint8_t         palmap[128];
  bool            placing;   /* P472-M1: the L/R zoom hint is left off while the place cursor owns the pad */
  /* P472-B2: a seam crossing reloads the new map's tileset into the SAME arena-tail buffers. */
  uint8_t*        meta_buf;      /* the scratch / blockset cache (scratch_len B)   */
  uint8_t*        gfx_buf;       /* the decompressed GFX cache                    */
  uint32_t        scratch_len;
  bool            dead;          /* a switch failed AND the old map could not be reloaded: leave the view */
} GbMap2State;
#define GBMAP2_ZOOM_HINT_COL 10   /* "D-PAD PAN" takes columns 0..8, "L/R ZOOM" 10..17 of 20 */

/* Locate the 2 colour anchors and precompute up to 8 DAY palettes for
 * `st->map.environment` (fixed for the whole visit -- design §7.5/§7.8
 * pins DAY, no per-frame re-resolution). Applies the roof override
 * (design §7.4) to whichever precomputed palette's own bg_idx is 6
 * (PAL_BG_ROOF), iff the map's environment is TOWN/ROUTE. `scratch` is the
 * SAME buffer rgm2_open()'s own anchor scan already used and is about to
 * become the blockset cache -- colour locate runs strictly BEFORE that
 * reuse, same sequential-reuse argument the blockset cache itself already
 * documents. Returns false (colour_ok stays 0) on any anchor-miss -- never
 * a partial/guessed palette. */
static bool gbmap2_colour_setup(GbMap2State* st, uint8_t* scratch, uint32_t scratch_len) {
  if (!rgm2_colour_open(&st->colour, st->g.read, st->g.ctx, st->g.size, scratch, scratch_len))
    return false;
  for (int p = 0; p < 8; p++) {
    uint8_t bg_idx = 0;
    if (!rgm2_colour_palette(&st->colour, st->g.read, st->g.ctx, st->g.size,
                              st->map.environment, (uint8_t)p, st->colour_pal + p * 4, &bg_idx)) {
      memset(&st->colour, 0, sizeof st->colour);
      return false;
    }
    /* review-opus D1: PAL_BG_ROOF (=6) is the DESTINATION palette slot --
     * the PalMap NIBBLE `p`, the loop index this function is already
     * iterating over -- not `bg_idx` (the source row into TilesetBGPalette,
     * which the outdoor DAY row never sets to 6: $08,$09,$0a,$28,$0c,$0d,
     * $0e,$0f). Gating on bg_idx made this branch dead on every TOWN/ROUTE
     * map in both games. */
    if (p == 6 && (st->map.environment == 1u || st->map.environment == 2u)) {
      uint16_t roof_day[2] = { 0, 0 };
      if (rgm2_colour_roof(&st->colour, st->g.read, st->g.ctx, st->g.size,
                            st->map.environment, st->map.group, roof_day)) {
        /* review-opus D2: LoadMapPals copies BOTH roof words (`ld bc, 4`)
         * into slot 6's colours 1 and 2 -- word0 (morn) -> colour 1,
         * word1 (day) -> colour 2. Writing one value into both dropped
         * the entry's own first colour. */
        st->colour_pal[p * 4 + 1] = roof_day[0];
        st->colour_pal[p * 4 + 2] = roof_day[1];
      }
    }
  }
  /* review-opus D3: cache the WHOLE PalMap (128 B, all 256 raw ids) here,
   * ONCE, so gbmap2_paint() never issues another SD read for it -- this
   * used to be one single-byte read PER PAINTED CELL (360/repaint), not
   * per unique tile, violating "panning costs zero ROM reads" the moment
   * colour was added. Failure here fails the whole colour setup (never a
   * partial/guessed palette). */
  if (!rgm2_colour_palmap(&st->colour, st->g.read, st->g.ctx, st->g.size,
                           st->ts.pal_off, st->palmap)) {
    memset(&st->colour, 0, sizeof st->colour);
    return false;
  }
  return true;
}

/* Read the bw*bh block ids for the CURRENT viewport into st->block_ids.
 * Out-of-map cells get the map's OWN border block (design §9's "visible
 * improvement over Gen 1" -- Gen 1 had no border block and painted blank).
 * One read per in-bounds ROW (the row's blocks are contiguous), bounded at bh <= 18 reads. A refused read
 * leaves that row's span on the border block, never half-filled. */
static void gbmap2_load_viewport_blocks(GbMap2State* st) {
  memset(st->block_ids, st->map.border_block, (size_t)(st->bw * st->bh));
  int n = st->map.width - st->vbx;                 /* in-map blocks to the right of the origin */
  if (n > st->bw) n = st->bw;
  if (n <= 0 || st->vbx < 0) return;
  for (int by = 0; by < st->bh; by++) {
    int mby = st->vby + by;
    if (mby < 0 || mby >= st->map.height) continue;
    uint8_t* row = st->block_ids + by * st->bw;
    if (!st->g.read(st->g.ctx, st->map.blocks_off + (uint32_t)mby * st->map.width + (uint32_t)st->vbx, row, (uint32_t)n))
      memset(row, st->map.border_block, (size_t)n);
  }
}

/* The palette slot (0..7) a RAW tile id paints with: the PalMap nibble (design §7.2). 0 when colour did not locate. */
static uint8_t gbmap2_pal_slot(const GbMap2State* st, uint8_t raw_id) {
  if (!st->colour_ok) return 0u;
  uint8_t b = st->palmap[raw_id >> 1];
  uint8_t nib = (raw_id & 1u) ? (uint8_t)((b >> 4) & 0x0Fu) : (uint8_t)(b & 0x0Fu);
  return (uint8_t)(nib & 0x07u);
}

/* P472-Z1-A: the reduced tile for output tile `q` of `block_id` at the current level (1/2 or 1/4), building the
 * block into the cache on first use. Returns the tile index into the zoom cache, or 0xFFFF when it cannot be built. */
static uint16_t gbmap2_zoom_tile(GbMap2State* st, uint8_t block_id, const uint8_t* meta16, uint8_t q) {
  if (!gbmz_cache_has(&st->zc, st->zlv, block_id)) {
    const uint8_t* src[16];
    uint8_t slot[16];
    for (int i = 0; i < 16; i++) {
      uint16_t blob = gbmap2_blob_tile(meta16[i]);
      src[i] = (blob < st->gfx_n) ? st->gfx + (uint32_t)blob * 16u : 0;
      slot[i] = gbmap2_pal_slot(st, meta16[i]);
    }
    if (!gbmz_cache_build(&st->zc, st->zlv, block_id, src, slot)) return 0xFFFFu;
  }
  return gbmz_tile_index(st->zlv, block_id, q);
}

/* P472-Z1-A: the hint beside D-PAD PAN names the level like Gen 3's HUD (1:1 / 1/2 / 1/4). At 1:1 it is the plain
 * "L/R ZOOM" cue; zoomed out it carries the level ("L/R 1/2 " is padded to the hint's 8 columns so a repaint never
 * leaves a glyph of the longer text behind). While placing, L/R are inert, so only the level is named. */
static const char k_gm2_zl_idle[3][9] = { PDNA_GBMAP_HINT_ZOOM, "L/R 1/2 ", "L/R 1/4 " };   /* S0-MOVE: level names, 8 glyphs */
static const char k_gm2_zl_place[3][9] = { "", "ZOOM 1/2", "ZOOM 1/4" };                    /* S0-MOVE */
/* P472-B2 (S0-MOVE): the shown map's id, Gen-2 form (group.number); at most 9 glyphs. */
static const char k_gm2_hud_fmt[] = "MAP %u.%u";   /* S0-MOVE */
static const char* gbmap2_zoom_label(const GbMap2State* st) {
  int z = st->zlv > GBMAP2_ZMAX ? GBMAP2_ZMAX : st->zlv;
  return st->placing ? k_gm2_zl_place[z] : k_gm2_zl_idle[z];
}

/* Paint the whole 20x18 canvas from st->block_ids + the CACHED blockset
 * (`meta_cache`, already fully resident -- no SD read here, design §9's
 * "panning costs zero ROM reads"). Every blockset byte goes through the
 * VRAM tile-id remap before reaching the shell. */
static void gbmap2_paint(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, uint32_t meta_len) {
  const int cs = 4 >> st->zlv;   /* cells a block spans per side: 4 (1:1), 2 (1/2), 1 (1/4) */
  for (int sy = 0; sy < GBSCR_ROWS; sy++) {
    int by = sy / cs, ty = sy % cs;
    for (int sx = 0; sx < GBSCR_COLS; sx++) {
      int bx = sx / cs, tx = sx % cs;
      int cell = sy * GBSCR_COLS + sx;
      uint8_t block_id = st->block_ids[by * st->bw + bx];
      uint32_t block_off = (uint32_t)block_id * 16u;
      if (block_off + 16u > meta_len) { gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0); continue; }
      if (st->zlv > 0) {   /* P472-Z1-A: a reduced tile; its palette slot rides along */
        uint16_t ti = gbmap2_zoom_tile(st, block_id, meta_cache + block_off, (uint8_t)(ty * cs + tx));
        if (ti == 0xFFFFu) { gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0); continue; }
        if (st->colour_ok) st->colour_palidx[cell] = st->zc.slot[ti];
        gbscr_cell(gs, sx, sy, ti > 255u ? GBSCR_SRC_MAPTILES_HI : GBSCR_SRC_MAPTILES, (uint8_t)(ti & 0xFFu));
        continue;
      }
      uint8_t raw_id = meta_cache[block_off + (uint32_t)(ty * 4 + tx)];
      uint16_t blob_tile = gbmap2_blob_tile(raw_id);
      /* M1-G2 colour (design §7.8): which of the up to 8 precomputed palettes this cell uses
       * (design §7.2: palette_index = palmap_nibble(RAW tile id) & 7 -- the raw id, NOT the
       * §6-remapped blob index) from the CACHED st->palmap (review-opus D3) -- no ROM read here
       * at all, paint or repaint. Only runs when colour located; otherwise the shell's own
       * grey-ramp fallback is unaffected. */
      if (st->colour_ok) st->colour_palidx[cell] = gbmap2_pal_slot(st, raw_id);
      gbscr_cell(gs, sx, sy, GBSCR_SRC_MAPTILES, (uint8_t)(blob_tile & 0xFFu));
    }
  }
  char hud[12];   /* P472-B2: the shown map's id (it can be a neighbour of the save's own map) */
  siprintf(hud, k_gm2_hud_fmt, (unsigned)st->map.group, (unsigned)st->map.number);
  gbscr_text(gs, 0, 0, hud);
  gbscr_text(gs, 0, GBSCR_ROWS - 1, PDNA_GBMAP_HINT);
  gbscr_text(gs, GBMAP2_ZOOM_HINT_COL, GBSCR_ROWS - 1, gbmap2_zoom_label(st));
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* The viewport origin's range at the current level: it never scrolls past the map's far edge. */
static int gbmap2_vmax_x(const GbMap2State* st) { return st->map.width  > st->bw ? st->map.width  - st->bw : 0; }
static int gbmap2_vmax_y(const GbMap2State* st) { return st->map.height > st->bh ? st->map.height - st->bh : 0; }

/* Move the viewport to (nvbx,nvby), clamped to the map; repaint when it changed. */
static bool gbmap2_pan_to(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, int nvbx, int nvby) {
  nvbx = clampi(nvbx, 0, gbmap2_vmax_x(st));
  nvby = clampi(nvby, 0, gbmap2_vmax_y(st));
  if (nvbx == st->vbx && nvby == st->vby) return false;
  st->vbx = nvbx; st->vby = nvby;
  gbmap2_load_viewport_blocks(st);
  gbmap2_paint(gs, st, meta_cache, st->ts.meta_len);
  gbscr_mark_all_dirty(gs);
  return true;
}

/* Pan just enough to keep the block (cx,cy) inside the viewport. */
static void gbmap2_follow(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, int cx, int cy) {
  int nvbx = st->vbx, nvby = st->vby;
  if (cx < st->vbx)              nvbx = cx;
  else if (cx >= st->vbx + st->bw) nvbx = cx - st->bw + 1;
  if (cy < st->vby)              nvby = cy;
  else if (cy >= st->vby + st->bh) nvby = cy - st->bh + 1;
  (void)gbmap2_pan_to(gs, st, meta_cache, nvbx, nvby);
}

/* P472-Z1-A: move to zoom `level` (0..GBMAP2_ZMAX): the viewport keeps its centre block, the block ids reload at the new
 * size, the zoom-tile cache restarts under the new level (its key), and the shell's tile pointer follows: the 1:1 GFX
 * at level 0, the reduced tiles above it. The zoom level is this screen's own state: gb_scale_mode is not touched. */
static void gbmap2_set_level(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, int level) {
  level = clampi(level, 0, GBMAP2_ZMAX);
  int cx = st->vbx + st->bw / 2, cy = st->vby + st->bh / 2;
  st->zlv = (uint8_t)level;
  st->bw = VBW << level;
  st->bh = level == 0 ? VBH : (level == 1 ? 9 : 18);
  st->vbx = clampi(cx - st->bw / 2, 0, gbmap2_vmax_x(st));
  st->vby = clampi(cy - st->bh / 2, 0, gbmap2_vmax_y(st));
  if (level > 0) {
    gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, (uint8_t)level);
    gs->cache.maptiles = st->zc.tiles;
    gs->cache.maptiles_n = (uint16_t)GBMZ_MAX_TILES;
  } else {
    gs->cache.maptiles = st->gfx;
    gs->cache.maptiles_n = st->gfx_n;
  }
  gbmap2_load_viewport_blocks(st);
  gbmap2_paint(gs, st, meta_cache, st->ts.meta_len);
  gbscr_mark_all_dirty(gs);
}

/* P472-M1/Z1-A: L/R climb Gen 3's ladder  stretched <-> 1:1 <-> 1/2 <-> 1/4  (R in, L out); at either end the key is
 * refused. The shell's scale toggle is used ONLY between stretched and 1:1; the zoomed-out levels are screen-local. */
static void gbmap2_zoom(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, bool zoom_in) {
  if (zoom_in) {
    if (st->zlv > 0) { gbmap2_set_level(gs, st, meta_cache, st->zlv - 1); snd_tab(); return; }
    if (gb_scale_mode != 0) { snd_deny(); return; }   /* already at the near end: stretched */
    gbscr_toggle_scale(gs);                           /* 1:1 -> stretched */
    snd_tab();
    return;
  }
  if (gb_scale_mode != 0) { gbscr_toggle_scale(gs); snd_tab(); return; }   /* stretched -> 1:1 */
  if (st->zlv >= GBMAP2_ZMAX) { snd_deny(); return; }                      /* the far end */
  gbmap2_set_level(gs, st, meta_cache, st->zlv + 1);
  snd_tab();
}

/* P472-M1: SEL, the home/away jump of pdna_map.c (:1996-2021). `home` is where the player is;
 * `away` is wherever the view/cursor was last left. The first press (away from home) remembers
 * where it was and goes home; the next press goes back. At home with nothing remembered: refused. */
typedef struct { int home_x, home_y, away_x, away_y; bool at_home, have_away; } GbJump2;
static bool gbjump2_next(GbJump2* j, int cx, int cy, int* tx, int* ty) {
  if (j->at_home) {
    if (!j->have_away) { snd_deny(); return false; }
    *tx = j->away_x; *ty = j->away_y;
  } else {
    j->have_away = true;
    *tx = j->home_x; *ty = j->home_y;
  }
  j->away_x = cx; j->away_y = cy;
  j->at_home = !j->at_home;
  snd_tab();
  return true;
}

/* P472-T2: what the viewer hands the place tail once its shell is closed. Everything the
 * dialogs and the write need, as plain values -- no pointer into the closed shell. */
typedef struct {
  bool     want;           /* A confirmed a cursor block */
  bool     not_walkable;   /* the block's collision says a wall (advisory warning only) */
  uint8_t  group, number;  /* the map the cursor stood on (the target map; a neighbour when a seam was crossed) */
  uint8_t  save_group, save_number;   /* P472-B2: the save's own current map (the in-map / cross-map test) */
  uint16_t width, height;  /* the target map's size in BLOCKS (rgm2_map) */
  int      bx, by;         /* the target BLOCK coordinate */
  bool     lists;          /* START: the view closed to open the map lists (P472-M1 part B) */
  bool     region;         /* P472-Z1-C: the region view picked a place: the caller reopens the view on (rgroup, rnum), view-only */
  uint8_t  rgroup, rnum;
} GbMap2Pick;

/* P472-Z1-C: L at the 1/4 level climbs to the region rung (the Town Map, Johto and Kanto). True when this press is that climb. */
static bool gbmap2_at_region_rung(const GbMap2State* st) {
  return gb_scale_mode == 0 && st->zlv >= GBMAP2_ZMAX && gbrgn_next_level(st->zlv, false) == GBRGN_LEVEL_REGION;
}

/* P472-Z1-C: run the region view on the zoom cache's bytes (reset on return: the 1/4 level repaints). A pick fills `pick` and
 * returns true: the viewer closes and its caller opens the picked map view-only. Browsing only: nothing is written. */
static bool __attribute__((noinline)) gbmap2_region_view(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache,
                                                           const char* const legend[4], GbMap2Pick* pick) {
  GbRgnPick pk; memset(&pk, 0, sizeof pk);
  int r = gbregion_run(gs, 2, st->g.read, st->g.ctx, st->g.size, &st->g, st->map.group, st->map.number, st->zc.tiles, &pk);
  gbscr_set_legend(gs, legend);
  if (r == GBRGN_JUMP) { pick->region = true; pick->rgroup = pk.a; pick->rnum = pk.b; return true; }
  if (r == GBRGN_FAIL) snd_deny(); else snd_back();
  gbmap2_set_level(gs, st, meta_cache, GBMAP2_ZMAX);
  return false;
}

/* Is the block under (bx,by) a wall? Resolved while the ROM is still open; a read failure
 * is "unknown" (no warning), never a guess either way. */
static bool gbmap2_block_not_walkable(const GbMap2State* st, int bx, int by) {
  uint8_t blk = 0xFF;
  bool walkable = true;
  if (bx < 0 || by < 0 || bx >= st->map.width || by >= st->map.height) return false;
  if (!st->g.read(st->g.ctx, st->map.blocks_off + (uint32_t)by * st->map.width + (uint32_t)bx, &blk, 1))
    return false;
  return rgm2_block_walkable(&st->g, &st->ts, blk, &walkable) && !walkable;
}

/* ---------------------------------------------------------------- P472-B2: seams
 * Crossing a map edge that has a connection swaps the shown map to the neighbour at the landed block
 * (pdna_map.c :1696-1745, :424-443, as the Gen-1 screen does); an edge with none stops. */
enum { GBSEAM2_NONE = 0, GBSEAM2_OK, GBSEAM2_OFF };

/* The map's id as one number, group << 8 | number: the home / away jumps remember which map a spot is on. */
static uint16_t gbmap2_mid(uint8_t group, uint8_t number) { return (uint16_t)(((unsigned)group << 8) | number); }
/* Is the shown map the map (group, number)? */
static bool gbmap2_on(const GbMap2State* st, uint8_t group, uint8_t number) {
  return st->map.group == group && st->map.number == number;
}

/* The record index of direction `dir` (GBMAP_SEAM_*) in m->conn[], or -1 when the map has none.
 * Records are stored N,S,W,E; the mask bits are N 3, S 2, W 1, E 0. */
static int gbmap2_conn_index(const GbMap2Map* m, int dir) {
  static const uint8_t bit[4] = { 3, 2, 1, 0 };
  int idx = 0;
  for (int d = 0; d < 4; d++) {
    if (!(m->conn_mask & (1u << bit[d]))) continue;
    if (d == dir) return idx < m->nconn ? idx : -1;
    idx++;
  }
  return -1;
}

/* One crossing: the block (sbx,sby) of the shown map steps off its `dir` edge. On GBSEAM2_OK `nm` is the
 * neighbour and (*lbx,*lby) the landed block, checked against the TARGET map's own size (the step-coordinate
 * landing is 8-bit and wraps); GBSEAM2_OFF = the connection lands off the neighbour; GBSEAM2_NONE = no
 * connection (or an unreadable neighbour): the edge stops. */
static int gbmap2_seam_cross(const GbMap2State* st, int dir, int sbx, int sby, GbMap2Map* nm, int* lbx, int* lby) {
  int i = gbmap2_conn_index(&st->map, dir);
  uint8_t ox = 0, oy = 0;
  if (i < 0 || !rgm2_map(&st->g, st->map.conn[i].group, st->map.conn[i].number, nm)) return GBSEAM2_NONE;
  if (!gbmap_seam_land((uint8_t)dir, st->map.conn[i].y, st->map.conn[i].x, (uint8_t)(sbx * 2), (uint8_t)(sby * 2),
                       nm->width, nm->height, &ox, &oy)) return GBSEAM2_OFF;
  *lbx = ox >> 1; *lby = oy >> 1;
  if (*lbx >= nm->width || *lby >= nm->height) return GBSEAM2_OFF;
  return GBSEAM2_OK;
}

/* Load what the shown map's tileset needs into the arena-tail buffers: the whole GFX, the colour palettes (they use
 * the scratch BEFORE the blockset overwrites it), then the blockset. false = a step failed; the caches are unusable. */
static bool gbmap2_load_tileset(GbMap2State* st) {
  if (st->ts.gfx_off >= st->g.size) return false;
  uint32_t gfx_len = gb_lz_decode(st->g.read, st->g.ctx, st->ts.gfx_off, st->g.size - st->ts.gfx_off,
                                  st->gfx_buf, GBMAP2_GFX_CACHE_BYTES);
  st->colour_ok = gbmap2_colour_setup(st, st->meta_buf, st->scratch_len) ? 1 : 0;
  bool meta_ok = st->ts.meta_len > 0 && st->ts.meta_len <= st->scratch_len &&
                 st->g.read(st->g.ctx, st->ts.meta_off, st->meta_buf, st->ts.meta_len);
  if (gfx_len == 0 || !meta_ok) return false;
  st->gfx = st->gfx_buf; st->gfx_n = (uint16_t)(gfx_len / 16u);
  return true;
}

/* Point the shell at the tiles of the current level and at the colour of the loaded tileset. */
static void gbmap2_bind_tiles(GbScreen* gs, GbMap2State* st) {
  if (st->zlv > 0) { gs->cache.maptiles = st->zc.tiles; gs->cache.maptiles_n = (uint16_t)GBMZ_MAX_TILES; }
  else             { gs->cache.maptiles = st->gfx;      gs->cache.maptiles_n = st->gfx_n; }
  gs->cache.maptiles_pal    = st->colour_ok ? st->colour_pal : 0;
  gs->cache.maptiles_palidx = st->colour_ok ? st->colour_palidx : 0;
}

/* Show the map `nm`: reload its tileset in place, restart the reduced-tile cache (it holds the OLD tileset's tiles),
 * put the viewport at the north-west corner and repaint. false = the new map could not be loaded: the OLD map is
 * reloaded and stays up (st->dead when even that fails; the caller must then leave the view). */
static bool gbmap2_switch_map(GbScreen* gs, GbMap2State* st, const GbMap2Map* nm) {
  const GbMap2Map om = st->map;
  const GbMap2Tileset ots = st->ts;
  GbMap2Tileset nts;
  bool ok = rgm2_tileset(&st->g, nm->tileset_id, &nts);
  if (ok) { st->map = *nm; st->ts = nts; ok = gbmap2_load_tileset(st); }
  if (!ok) { st->map = om; st->ts = ots; if (!gbmap2_load_tileset(st)) st->dead = true; }
  gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, st->zlv);
  gbmap2_bind_tiles(gs, st);
  if (!ok) return false;
  st->vbx = 0; st->vby = 0;
  gbmap2_load_viewport_blocks(st);
  gbmap2_paint(gs, st, st->meta_buf, st->ts.meta_len);
  gbscr_mark_all_dirty(gs);
  return true;
}

/* Step the shown map through its `dir` connection from block (sbx,sby): on GBSEAM2_OK the neighbour is up
 * (viewport at its corner) and (*lbx,*lby) is the landed block. */
static int gbmap2_seam_step(GbScreen* gs, GbMap2State* st, int dir, int sbx, int sby, int* lbx, int* lby) {
  GbMap2Map nm;
  int r = gbmap2_seam_cross(st, dir, sbx, sby, &nm, lbx, lby);
  if (r != GBSEAM2_OK) return r;
  return gbmap2_switch_map(gs, st, &nm) ? GBSEAM2_OK : GBSEAM2_NONE;
}

/* The direction a step off the map takes, E > W > S > N (the game's own order, pdna_map.c :1696); -1 = still on the map. */
static int gbmap2_dir_off(int nx, int ny, const GbMap2Map* m) {
  if (nx >= m->width)  return GBMAP_SEAM_E;
  if (nx < 0)          return GBMAP_SEAM_W;
  if (ny >= m->height) return GBMAP_SEAM_S;
  if (ny < 0)          return GBMAP_SEAM_N;
  return -1;
}
/* The edge a held D-pad key presses toward, same order; -1 = no direction key. */
static int gbmap2_dir_key(u16 k) {
  if (k & KEY_RIGHT) return GBMAP_SEAM_E;
  if (k & KEY_LEFT)  return GBMAP_SEAM_W;
  if (k & KEY_DOWN)  return GBMAP_SEAM_S;
  if (k & KEY_UP)    return GBMAP_SEAM_N;
  return -1;
}

/* The cursor's next block along one axis: `step` blocks, but a step that would leave [0, n) from inside lands on the edge
 * block instead; from the edge block itself a step goes one block off, which the seam code answers. */
static int gbmap2_step(int cur, int step, int n) {
  int nx = cur + step;
  int one = cur + (step < 0 ? -1 : 1);
  if (nx >= 0 && nx < n) return nx;
  if (one >= 0 && one < n) return step < 0 ? 0 : n - 1;
  return one;
}

/* The two note rows ("That spot is off the next map."): painted over the map, wiped by the next key. */
static void gbmap2_seam_note(GbScreen* gs) {
  gbscr_text(gs, 0, GBSCR_ROWS - 3, PDNA_GBMAP_SEAM_L1);
  gbscr_text(gs, 0, GBSCR_ROWS - 2, PDNA_GBMAP_SEAM_L2);
  gbscr_mark_all_dirty(gs);
}

/* Does a press toward `dir` still move the viewport? false = it already sits at that edge of the map. */
static bool gbmap2_pan_moves(const GbMap2State* st, int dir) {
  switch (dir) {
    case GBMAP_SEAM_E: return st->vbx < gbmap2_vmax_x(st);
    case GBMAP_SEAM_W: return st->vbx > 0;
    case GBMAP_SEAM_S: return st->vby < gbmap2_vmax_y(st);
    default:           return st->vby > 0;
  }
}
/* The block a pan crossing leaves from: the viewport's middle along the edge, the edge block across it. */
static int gbmap2_pan_sx(const GbMap2State* st, int dir) {
  if (dir == GBMAP_SEAM_E) return st->map.width - 1;
  if (dir == GBMAP_SEAM_W) return 0;
  return clampi(st->vbx + st->bw / 2, 0, st->map.width - 1);
}
static int gbmap2_pan_sy(const GbMap2State* st, int dir) {
  if (dir == GBMAP_SEAM_S) return st->map.height - 1;
  if (dir == GBMAP_SEAM_N) return 0;
  return clampi(st->vby + st->bh / 2, 0, st->map.height - 1);
}

/* SEL: gbjump2_next picks the spot; when that spot is on another map (a seam was crossed) bring that map up first.
 * `away_mid` is the map the away spot is on, `home_mid` the save's own. false = refused or the map could not be read. */
static bool gbmap2_sel_jump(GbScreen* gs, GbMap2State* st, GbJump2* j, uint16_t* away_mid, uint16_t home_mid,
                            int cx, int cy, int* tx, int* ty) {
  const uint16_t here = gbmap2_mid(st->map.group, st->map.number);
  const uint16_t to = j->at_home ? *away_mid : home_mid;   /* read BEFORE gbjump2_next flips the state */
  if (!gbjump2_next(j, cx, cy, tx, ty)) return false;
  if (to != here) {
    GbMap2Map nm;
    if (!rgm2_map(&st->g, (uint8_t)(to >> 8), (uint8_t)(to & 0xFFu), &nm) || !gbmap2_switch_map(gs, st, &nm)) {
      j->at_home = !j->at_home;   /* undo gbjump2_next's flip */
      snd_deny();
      return false;
    }
  }
  *away_mid = here;
  return true;
}

/* ---------------------------------------------------------------- P472-B2: the place tail (after the shell closes) */
/* S0-MOVE: file-local strings the shared layout does not hold. */
static const char k_gm2_cantwrite_t[] = "READ-ONLY";                      /* S0-MOVE */
static const char k_gm2_nothing_l2[]  = "Nothing was changed.";           /* S0-MOVE */
static const char k_gm2_noread_l1[]   = "Could not read the save.";       /* S0-MOVE */
static const char k_gm2_nobuild_l1[]  = "Could not build that map.";      /* S0-MOVE */
static const char k_gm2_nowrite_l1[]  = "Could not start the write.";     /* S0-MOVE */
static const char k_gm2_line_fmt[]    = "Block (%d,%d)";                  /* S0-MOVE: the in-map confirm line */

/* Append `add` to the NUL-terminated `dst` (capacity `cap`), clipped. */
static void gbm2_cat(char* dst, int cap, const char* add) {
  int n = 0;
  while (dst[n] && n < cap - 1) n++;
  for (int i = 0; add[i] && n < cap - 1; i++) dst[n++] = add[i];
  dst[n] = 0;
}

/* One PLACE ANYWAY? question; false = the user said no. */
static bool gbmap2_ask(const char* line) {
  bool yes = app_confirm(PDNA_GBRISK_TITLE, line);
  s_flush_keys();
  return yes;
}

/* The save-state warnings (Q4/Q5), one PLACE ANYWAY? per set bit: surfing, a pending New-Bark spawn, the Bug Contest.
 * *spawn_ok = the spawn warning was confirmed (only then may the write pass GB2W_ACCEPT_SPAWN). false = the user said
 * no, or the save could not be read; nothing is written before every answer is in. */
static bool gbmap2_warn_state(GbSession* s, bool* spawn_ok) {
  uint8_t mask = 0;
  *spawn_ok = false;
  if (gbrisky_state(s, &mask) != GBS_OK) {
    snd_deny();
    s_msg("MAP", UI_WARN, k_gm2_noread_l1, k_gm2_nothing_l2);
    s_flush_keys();
    return false;
  }
  if ((mask & GBRISK_ST_SURF) && !gbmap2_ask(PDNA_GBRISK_SURF)) return false;
  if (mask & GBRISK_ST_SPAWN) {
    if (!gbmap2_ask(PDNA_GBRISK_SPAWN)) return false;
    *spawn_ok = true;
  }
  if ((mask & GBRISK_ST_CONTEST) && !gbmap2_ask(PDNA_GBRISK_CONTEST)) return false;
  return true;
}

/* Q7: a target the road table does not know, or does not join to the save's own map, is ALLOWED: it warns and asks.
 * Cross-map only (an in-map target is the save's own map). */
static bool gbmap2_warn_noroad(const GbSession* s, const GbMap2Pick* p) {
  const uint8_t game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  GbRiskMap rm;
  if (gbrisky_map(game, p->group, p->number, &rm) && gbrisky_joined(game, p->save_group, p->save_number, p->group, p->number))
    return true;
  char body[64];
  body[0] = 0;
  gbm2_cat(body, (int)sizeof body, PDNA_GBMAP_NOROAD_L1);
  gbm2_cat(body, (int)sizeof body, " ");
  gbm2_cat(body, (int)sizeof body, PDNA_GBMAP_NOROAD_L2);
  return gbmap2_ask(body);
}

/* The confirm line: where, then the suffixes (not walkable, story may skip, bike road). */
static void gbmap2_confirm_line(char* l1, int cap, const GbSession* s, const GbMap2Pick* p, bool cross) {
  const uint8_t game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  if (cross) siprintf(l1, PDNA_GBMAP_XLINE_FMT, (unsigned)p->group, (unsigned)p->number, p->bx, p->by);
  else       siprintf(l1, k_gm2_line_fmt, p->bx, p->by);
  if (p->not_walkable) gbm2_cat(l1, cap, PDNA_GBMAP_NOT_WALKABLE);
  GbRiskMap rm;
  if (gbrisky_map(game, p->group, p->number, &rm) && rm.cls == GBRISK_WARN)
    gbm2_cat(l1, cap, rm.reason == GBRISK_R_BIKE_ROAD ? PDNA_GBMAP_WARN_BIKE : PDNA_GBMAP_WARN_STORY);
}

/* The undo offer after PLACED: only with a valid snapshot; restore runs the same verified write. */
static void gbmap2_undo_offer(GbSession* s, const Gb2WarpSnap* snap) {
  if (!snap->valid) return;             /* no snapshot, no undo */
  bool undo = app_confirm(PDNA_GBMAP_UNDO_TITLE, 0);
  s_flush_keys();
  if (!undo) return;
  GbsStatus ust = GBS_OK;
  if (gb2warp_restore(s, snap, &ust) != GB2W_OK) {
    gb_rollback();
    s_msg("REFUSED", UI_WARN, gbs_status_text(ust), 0);
    s_flush_keys();
    return;
  }
  if (!gb_hold_commit("gb2 teleport undo")) return;
  s_msg("RESTORED", UI_OK, PDNA_GBMAP_RESTORED_L1, PDNA_GBMAP_RESTORED_L2);
  s_flush_keys();
}

/* In-map place (the target is on the save's own map): the confirm, ONE gb2warp_apply, commit, undo. The bounds
 * check and the warnings have run; nothing is written before the confirm. */
static void gbmap2_place_in(GbSession* s, const GbMap2Pick* p, bool accepted) {
  Gb2MapBounds b = { p->group, p->number, p->width, p->height, true };
  Gb2Warp w = { p->group, p->number, (int16_t)p->bx, (int16_t)p->by };
  char l1[80];
  gbmap2_confirm_line(l1, (int)sizeof l1, s, p, false);
  bool yes = app_confirm(PDNA_GBMAP_CONFIRM_TITLE, l1);
  s_flush_keys();
  if (!yes) return;

  Gb2WarpSnap snap;
  GbsStatus wst = GBS_OK;
  int rc = gb2warp_apply(s, &b, &w, accepted ? GB2W_ACCEPT_SPAWN : 0, &snap, &wst);
  if (rc != GB2W_OK) {
    gb_rollback();   /* a Gen-2 field write can leave a VALID half-edit resident in the session image */
    snd_deny();
    if (rc == GB2W_WRITE_FAIL) s_msg("WRITE REFUSED", UI_WARN, gbs_status_text(wst), k_gm2_nothing_l2);
    else s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    s_flush_keys();
    return;
  }
  if (!gb_hold_commit("gb2 teleport")) return;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, accepted ? PDNA_GBMAP_PLACED_SPAWN_L1 : PDNA_GBMAP_PLACED_L1,
        accepted ? PDNA_GBMAP_PLACED_SPAWN_L2 : PDNA_GBMAP_PLACED_L2);
  s_flush_keys();
  gbmap2_undo_offer(s, &snap);
}

static bool gbmap2_open_cached(RomGbMap2* g, RomGbMap2* cache, GbReadFn rd, void* ctx, uint32_t romsz, uint8_t* scratch);

/* P472-B2: everything the cross-map build needs, in ONE arena-tail borrow (never a static, never the stack): the ROM
 * tables, the build, its snapshot and the reader scratch. The apply reads the build, so the borrow is held from the
 * build to the end of the place and released by the one wrapper below. */
typedef struct {
  RomGbMap2   g;
  Gb2XBuild   build;
  Gb2XSnap    snap;
  uint8_t     scratch[ROM_GBMAP2_SCRATCH_MIN];
} Gb2XMem;
_Static_assert(sizeof(Gb2XMem) <= 23712u /* GB12_ARENA_TAIL_SLACK */, "the cross-map build must fit the arena tail slack");

/* Open the ROM and run gb2xwarp_build for the pick into m->build. noinline: its FIL is gone before the dialogs.
 * Returns a GB2W_* code (GB2W_BAD_MAP when the ROM, its title or its tables cannot be read). */
static int __attribute__((noinline)) gbmap2_xbuild(const GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache) {
  const bool want_crystal = gb_session_is_crystal(s);
  const uint8_t game = want_crystal ? GBF_G_CRYSTAL : GBF_G_GS;
  int rc = GB2W_BAD_MAP;
  memset(&m->g, 0, sizeof m->g);
#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  if (gbmap2_resolve_path(path, (int)sizeof path) && f_open(&fil, path, FA_READ) == FR_OK) {
    FSIZE_t fsz = f_size(&fil);
    uint32_t romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
    if (gbmap2_title_matches(gbmap2_sd_read, &fil, want_crystal) &&
        gbmap2_open_cached(&m->g, cache, gbmap2_sd_read, &fil, romsz, m->scratch))
      rc = gb2xwarp_build(&m->g, game, p->group, p->number, (int16_t)p->bx, (int16_t)p->by, &m->build);
    f_close(&fil);   /* the build is done: it was the last ROM read */
  }
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  FusedGbSlice slice = { 0, 0 };
  if (fused_gb_rom(PDNA_GEN2, &base, &romsz)) {
    slice.base = base; slice.size = romsz;
    if (gbmap2_title_matches(fused_gb_slice_read, &slice, want_crystal) &&
        gbmap2_open_cached(&m->g, cache, fused_gb_slice_read, &slice, romsz, m->scratch))
      rc = gb2xwarp_build(&m->g, game, p->group, p->number, (int16_t)p->bx, (int16_t)p->by, &m->build);
  }
#endif
  return rc;
}

/* The undo offer after a cross-map PLACED: gb2xwarp_restore puts the snapshot back byte for byte. */
static void gbmap2_undo_cross(GbSession* s, const Gb2XSnap* snap) {
  if (!snap->valid) return;                       /* no snapshot, no undo */
  bool undo = app_confirm(PDNA_GBMAP_UNDO_TITLE, 0);
  s_flush_keys();
  if (!undo) return;
  GbsStatus ust = gb2xwarp_restore(s, snap);
  if (ust != GBS_OK) {
    gb_rollback();
    s_msg("REFUSED", UI_WARN, gbs_status_text(ust), 0);
    s_flush_keys();
    return;
  }
  if (!gb_hold_commit("gb2 teleport undo")) return;
  s_msg("RESTORED", UI_OK, PDNA_GBMAP_RESTORED_L1, PDNA_GBMAP_RESTORED_L2);
  s_flush_keys();
}

/* Cross-map place, with the arena tail already lent as `m`: build, the confirm, ONE gb2xwarp_apply, commit, undo offer.
 * Nothing is written before every answer is in. */
static void gbmap2_place_cross_run(GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache, bool accepted) {
  int rc = gbmap2_xbuild(s, p, m, cache);
  if (rc != GB2W_OK) {
    snd_deny();
    if (rc == GB2W_OUT_OF_BOUNDS) s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    else s_msg("MAP", UI_WARN, k_gm2_nobuild_l1, k_gm2_nothing_l2);
    s_flush_keys();
    return;
  }
  m->build.accept = accepted ? GB2W_ACCEPT_SPAWN : 0;   /* set only after the spawn warning was confirmed */
  char l1[80];
  gbmap2_confirm_line(l1, (int)sizeof l1, s, p, true);
  bool yes = app_confirm(PDNA_GBMAP_XCONFIRM_TITLE, l1);
  s_flush_keys();
  if (!yes) return;

  GbsStatus wst = GBS_OK;
  int arc = gb2xwarp_apply(s, &m->build, &m->snap, &wst);
  if (arc != GB2W_OK) {
    gb_rollback();   /* a refused write may leave a VALID half-edit resident: discard it, never gbs_finish/save it */
    snd_deny();
    s_msg(PDNA_GBEDIT_REFUSED_TITLE, UI_WARN, arc == GB2W_WRITE_FAIL ? gbs_status_text(wst) : k_gm2_nowrite_l1, k_gm2_nothing_l2);
    s_flush_keys();
    return;
  }
  if (!gb_hold_commit("gb2 teleport")) return;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, accepted ? PDNA_GBMAP_PLACED_SPAWN_L1 : PDNA_GBMAP_PLACED_L1,
        accepted ? PDNA_GBMAP_PLACED_SPAWN_L2 : PDNA_GBMAP_PLACED_L2);
  s_flush_keys();
  gbmap2_undo_cross(s, &m->snap);
}

/* Lends the arena tail to gbmap2_place_cross_run and gives it back on every exit. */
static void gbmap2_place_cross(GbSession* s, const GbMap2Pick* p, RomGbMap2* cache, bool accepted) {
  uint8_t* tail = gb12_arena_tail((uint32_t)sizeof(Gb2XMem));
  if (!tail) {
    snd_deny();
    s_msg("MAP", UI_WARN, PDNA_GBMAP_NOROOM_L1, PDNA_GBMAP_NOROOM_L2);
    s_flush_keys();
    return;
  }
  gbmap2_place_cross_run(s, p, (Gb2XMem*)(void*)tail, cache, accepted);
  gb12_arena_tail_release();
}

/* The place tail, entirely AFTER the shell is closed (the Mode-3 dialogs collide with the shell's Mode-0 VRAM state
 * otherwise -- pdna_gbmap.c's KEY_A comment). Order: the Omega gate, the bounds check, the save-state warnings, the
 * not-joined warning (cross-map), then the confirm and ONE write. A risky place WARNS and asks; it never refuses
 * (Q4/Q5/Q7). `cache` holds the ROM anchors the view's visit already found. */
static void gbmap2_do_place(GbSession* s, const GbMap2Pick* p, RomGbMap2* cache) {
  if (!s || !p) return;
  if (!app_can_edit()) {   /* the write-site gate: Omega only, before anything is applied */
    snd_deny();
    s_msg(k_gm2_cantwrite_t, UI_WARN, app_readonly_why(), 0);
    s_flush_keys();
    return;
  }
  const bool cross = p->group != p->save_group || p->number != p->save_number;
  Gb2MapBounds b = { p->group, p->number, p->width, p->height, true };
  Gb2Warp w = { p->group, p->number, (int16_t)p->bx, (int16_t)p->by };
  /* the spot must be on the map the cursor stood on (an in-map target is also checked against the save's own map) */
  if (gb2warp_check(&b, &w, cross ? p->group : p->save_group, cross ? p->number : p->save_number, 0) != GB2W_OK) {
    snd_deny();
    s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    s_flush_keys();
    return;
  }
  bool accepted = false;
  if (!gbmap2_warn_state(s, &accepted)) return;
  if (cross && !gbmap2_warn_noroad(s, p)) return;
  if (cross) gbmap2_place_cross(s, p, cache, accepted);
  else       gbmap2_place_in(s, p, accepted);
}

/* P472-Z1-A: outline block (bx,by) in `colour` when it is inside the viewport; a block is 4, 2 or 1 cell(s) wide by level. */
static void gbmap2_frame(const GbMap2State* st, int bx, int by, u16 colour) {
  int rx = bx - st->vbx, ry = by - st->vby;
  if (rx < 0 || rx >= st->bw || ry < 0 || ry >= st->bh) return;
  int cs = 4 >> st->zlv;
  int x0, y0, x1, y1;
  gbscr_cell_rect(rx * cs, ry * cs, cs, cs, &x0, &y0, &x1, &y1);
  m3_frame(x0, y0, x1, y1, colour);
}

/* P472-Z1-A: the SEL jump's home at the CURRENT level: the view centred on the player, nothing remembered yet. */
static GbJump2 gbmap2_home_jump(const GbMap2State* st, int block_px, int block_py) {
  int hx = clampi(block_px - st->bw / 2, 0, gbmap2_vmax_x(st));
  int hy = clampi(block_py - st->bh / 2, 0, gbmap2_vmax_y(st));
  GbJump2 j = { hx, hy, 0, 0, st->vbx == hx && st->vby == hy, false };
  return j;
}

/* The viewer: draws the current map, runs the placing cursor, and returns the pick (if any)
 * in `pick`. noinline so ITS frame (GbMap2State is big) is gone before the place tail runs. */
static void __attribute__((noinline)) gbmap2_view(GbSession* s, bool can_edit, GbMap2Pick* pick, const GbMlAim* aim) {
  if (!s || s->gen != GB_GEN2) return;

  bool want_crystal = gb_session_is_crystal(s);
  GbGame game = want_crystal ? GBF_G_CRYSTAL : GBF_G_GS;

  uint32_t goff = gbf_off(game, GBF_MAP_GROUP);
  uint32_t noff = gbf_off(game, GBF_MAP_NUMBER);
  uint32_t xoff = gbf_off(game, GBF_POS_X);
  uint32_t yoff = gbf_off(game, GBF_POS_Y);
  uint8_t group = 0, number = 0, px = 0, py = 0;
  if (!goff || gbs_read_field(s, goff, &group, 1) != GBS_OK ||
      !noff || gbs_read_field(s, noff, &number, 1) != GBS_OK ||
      !xoff || gbs_read_field(s, xoff, &px, 1) != GBS_OK ||
      !yoff || gbs_read_field(s, yoff, &py, 1) != GBS_OK) {
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, "Could not read the player's", "own position.");
    return;
  }
  if (aim && aim->set) { group = aim->group; number = aim->num; px = aim->x; py = aim->y; }   /* a lists jump: that map, view-only (the caller passes can_edit=false) */

  uint32_t shell_need = gbscr_tail_need(PDNA_GEN2, 0, 0);
  uint32_t scratch_len = ROM_GBMAP2_SCRATCH_MIN > GBMAP2_META_CACHE_BYTES
                          ? ROM_GBMAP2_SCRATCH_MIN : GBMAP2_META_CACHE_BYTES;
  /* Locate-scan scratch and the blockset cache are used SEQUENTIALLY
   * (locate fully finishes before the first blockset read, same argument
   * pdna_gbmap.c makes for Gen 1) so they SHARE `scratch_len` bytes; the
   * decompressed GFX cache is held SEPARATELY because it must stay
   * resident WHILE the blockset cache is also in use during painting
   * (design doc's own "Grilling 2026-09-11" A7 correction). */
  uint32_t extra = scratch_len + GBMAP2_GFX_CACHE_BYTES + GBMAP2_ZOOM_TAIL_BYTES;
  uint32_t need = shell_need + extra;
  uint8_t* tail = gb12_arena_tail(need);

  GbScreen gs;
  const char* reason = 0;
  bool ok = gbscr_open(PDNA_GEN2, &gs, tail, shell_need, 0, 0, &reason);
  if (!ok) {
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, reason ? reason : PDNA_GBSCR_REASON_UNAVAILABLE, 0);
    return;
  }

  uint8_t* meta_cache = tail + shell_need;                 /* scratch, then blockset cache */
  uint8_t* gfx_cache   = meta_cache + scratch_len;          /* decompressed GFX, held separately */
  uint8_t* zoom_tiles  = gfx_cache + GBMAP2_GFX_CACHE_BYTES;   /* P472-Z1-A: reduced tiles for 1/2 and 1/4 */
  uint8_t* zoom_slots  = zoom_tiles + GBMZ_TILES_BYTES;        /* their palette slots */

  GbMap2State st;
  memset(&st, 0, sizeof st);
  st.block_ids = zoom_slots + GBMZ_SLOT_BYTES;               /* GBMAP2_VB_CELLS B: the viewport's block ids */
  st.bw = VBW; st.bh = VBH; st.zlv = 0;
  gbmz_cache_reset(&st.zc, zoom_tiles, zoom_slots, 0);
  st.meta_buf = meta_cache; st.gfx_buf = gfx_cache; st.scratch_len = scratch_len;   /* P472-B2: a seam reloads the tileset in place */

  bool fil_opened = false;        /* did we manage to open SOME ROM file at all */
  bool title_ok = false;          /* the ROM's own header title matches the save's game */
  bool located = false;           /* rgm2_open() succeeded */

#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  bool fil_open = gbmap2_resolve_path(path, (int)sizeof path) &&
                  f_open(&fil, path, FA_READ) == FR_OK;
  fil_opened = fil_open;
  uint32_t romsz = 0;
  if (fil_open) { FSIZE_t fsz = f_size(&fil); romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz; }
  if (fil_open) title_ok = gbmap2_title_matches(gbmap2_sd_read, &fil, want_crystal);
  if (title_ok) located = rgm2_open(&st.g, gbmap2_sd_read, &fil, romsz, meta_cache, scratch_len);
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  fil_opened = fused_gb_rom(PDNA_GEN2, &base, &romsz);
  FusedGbSlice slice = { base, romsz };
  if (fil_opened) title_ok = gbmap2_title_matches(fused_gb_slice_read, &slice, want_crystal);
  if (title_ok) located = rgm2_open(&st.g, fused_gb_slice_read, &slice, romsz, meta_cache, scratch_len);
#endif

  bool map_ok = located && rgm2_map(&st.g, group, number, &st.map) &&
                rgm2_tileset(&st.g, st.map.tileset_id, &st.ts);

#ifndef PDNA_DELTA
  if (fil_open) f_close(&fil);
#endif

  if (!map_ok) {
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    const char* why;
    if (!fil_opened) why = "Could not open the ROM.";
    else if (!title_ok) why = PDNA_GBMAP2_WRONG_GAME;
    else if (!located) why = "This ROM could not be read.";
    else why = "This map could not be read.";
    s_msg("MAP", UI_WARN, why, 0);
    return;
  }

#ifndef PDNA_DELTA
  memset(&fil, 0, sizeof fil);
  if (f_open(&fil, path, FA_READ) != FR_OK) {
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, "Could not reopen the ROM.", 0);
    return;
  }
  st.g.read = gbmap2_sd_read;
  st.g.ctx = &fil;
#endif

  /* Decompress the WHOLE tileset GFX ONCE, here, not lazily -- streaming is
   * impossible (design §5.4: back-references reach absolute offset 0 of the
   * output). This IS the tile cache from here on; panning costs zero ROM
   * reads (design §9). */
  uint32_t gfx_len = gb_lz_decode(st.g.read, st.g.ctx, st.ts.gfx_off,
                                   st.g.size - st.ts.gfx_off, gfx_cache, GBMAP2_GFX_CACHE_BYTES);

  /* M1-G2 colour (BACKLOG #91, design §7.8): locate + precompute BEFORE the
   * blockset cache overwrites `meta_cache` -- this is the SAME
   * scratch-then-cache sequential reuse rgm2_open()'s own anchor scan
   * already establishes, extended by one more sequential user. Anchor-miss
   * (wrong ROM shape) leaves colour_ok false and the shell's own fixed
   * grey ramp paints instead -- never a guessed address. */
  st.colour_ok = gbmap2_colour_setup(&st, meta_cache, scratch_len) ? 1 : 0;

  /* Cache the WHOLE blockset (<=2048 B) too -- block -> 16 tile ids becomes
   * a memory index, not an SD read (design §4/§9). */
  bool meta_ok = st.ts.meta_len > 0 && st.ts.meta_len <= scratch_len &&
                 st.g.read(st.g.ctx, st.ts.meta_off, meta_cache, st.ts.meta_len);

  if (gfx_len == 0 || !meta_ok) {
#ifndef PDNA_DELTA
    f_close(&fil);
#endif
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, "This map's tile graphics", "could not be decoded.");
    return;
  }

  gs.cache.maptiles = gfx_cache;
  gs.cache.maptiles_n = (uint16_t)(gfx_len / 16u);
  st.gfx = gfx_cache; st.gfx_n = gs.cache.maptiles_n;
  if (st.colour_ok) {
    gs.cache.maptiles_pal = st.colour_pal;
    gs.cache.maptiles_palidx = st.colour_palidx;
  }

  int block_px = gbmap_block_of(px), block_py = gbmap_block_of(py);
  st.vbx = clampi(block_px - st.bw / 2, 0, gbmap2_vmax_x(&st));
  st.vby = clampi(block_py - st.bh / 2, 0, gbmap2_vmax_y(&st));

  bool placing = false, want_place = false, want_lists = false;
  int hold = 0; bool fresh = true;   /* P472-Z1-A: the D-pad glide (s_wait_glide) */
  bool seam_note = false;            /* P472-B2: the "off the next map" rows are up and the next key wipes them */
  const uint16_t home_mid = gbmap2_mid(group, number);   /* the save's own map; SEL jumps between it and the away spot's map */
  uint16_t away_mid = home_mid, caway_mid = home_mid;
  int cur_bx = block_px, cur_by = block_py;
  GbJump2 jump  = { st.vbx, st.vby, 0, 0, true, false };         /* the view opens centred on the player */
  GbJump2 cjump = { block_px, block_py, 0, 0, true, false };     /* SEL while placing: the cursor's own */
  /* P472-M1: A PLACE (only when can_edit), B BACK, SEL JUMP; L/R zoom is the hint in the body. */
  const char* const kLegendPlain[4] = { can_edit ? PDNA_GBSCR_ACT_PLACE : 0,
                                         PDNA_GBSCR_ACT_BACK, PDNA_GBSCR_ACT_JUMP, PDNA_GBSCR_ACT_LISTS };
  /* Zoom and jump do not apply while the cursor owns the D-pad, so the legend drops them there. */
  const char* const kLegendPlacing[4] = { PDNA_GBSCR_ACT_PLACE, PDNA_GBSCR_ACT_BACK, 0, 0 };
  gbscr_set_legend(&gs, kLegendPlain);

  gbmap2_load_viewport_blocks(&st);
  gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);

  for (;;) {
    if (st.dead) { want_place = false; want_lists = false; break; }   /* a seam reload failed twice: nothing valid to show */
    gbscr_flush(&gs, 0);

    if (gbmap2_on(&st, group, number)) gbmap2_frame(&st, block_px, block_py, RGB15(31, 4, 4));   /* the player's own block */
    if (placing) gbmap2_frame(&st, cur_bx, cur_by, RGB15(4, 31, 4));   /* the placing cursor: a second frame, a different colour */

    u16 move_mask = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;   /* L/R/SEL play their own blip or the refusal */
    u16 k = s_wait_glide(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R | KEY_B | KEY_SELECT | KEY_A | KEY_START,
                         move_mask, &hold, &fresh);
    if (seam_note) {   /* the note rows sit over the map until the next key */
      seam_note = false;
      gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);
      gbscr_mark_all_dirty(&gs);
    }
    /* Gen 3 (pdna_map.c:1679): one tap moves ONE block; only a held D-pad scales its step with the zoom, so every block
     * stays reachable and the screen speed stays the same at every level. */
    const int sstep = fresh ? 1 : (1 << st.zlv);

    if (!placing) {
      if (k & KEY_B) break;
      if (k & KEY_START) { want_lists = true; break; }   /* P472-M1 part B: close the view, release the tail, open the lists */
      if ((k & KEY_L) && gbmap2_at_region_rung(&st)) {
        if (gbmap2_region_view(&gs, &st, meta_cache, kLegendPlain, pick)) break;
        continue;
      }
      if (k & (KEY_L | KEY_R)) {
        const uint8_t was_level = st.zlv;
        gbmap2_zoom(&gs, &st, meta_cache, (k & KEY_R) != 0);
        if (st.zlv != was_level) jump = gbmap2_home_jump(&st, block_px, block_py);   /* "home" is per level */
        continue;
      }
      if (k & KEY_SELECT) {
        int tx, ty;
        if (gbmap2_sel_jump(&gs, &st, &jump, &away_mid, home_mid, st.vbx, st.vby, &tx, &ty))
          (void)gbmap2_pan_to(&gs, &st, meta_cache, tx, ty);
        continue;
      }
      if (k & KEY_A) {
        if (!can_edit) { snd_deny(); continue; }
        placing = true; st.placing = true;
        cur_bx = block_px; cur_by = block_py;   /* start the cursor on the player */
        cjump = (GbJump2){ block_px, block_py, 0, 0, true, false };
        caway_mid = home_mid;
        if (!gbmap2_on(&st, group, number)) {   /* browsing a neighbour: the cursor starts on that map's middle */
          cur_bx = st.map.width / 2; cur_by = st.map.height / 2;
          cjump.at_home = false; caway_mid = gbmap2_mid(st.map.group, st.map.number);
          gbmap2_follow(&gs, &st, meta_cache, cur_bx, cur_by);
        }
        gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);   /* drop the L/R zoom hint */
        gbscr_set_legend(&gs, kLegendPlacing);
        gbscr_mark_all_dirty(&gs);   /* the cursor frame is direct framebuffer pixels: only a dirty repaint erases it */
        continue;
      }
      int nvbx = st.vbx, nvby = st.vby;
      if (k & KEY_LEFT)  nvbx -= sstep;
      if (k & KEY_RIGHT) nvbx += sstep;
      if (k & KEY_UP)    nvby -= sstep;
      if (k & KEY_DOWN)  nvby += sstep;
      const int pdir = gbmap2_dir_key(k);
      if (pdir >= 0 && !gbmap2_pan_moves(&st, pdir)) {   /* P472-B2: already at that edge of the map: a connection crosses it */
        int lbx = 0, lby = 0;
        int r = gbmap2_seam_step(&gs, &st, pdir, gbmap2_pan_sx(&st, pdir), gbmap2_pan_sy(&st, pdir), &lbx, &lby);
        if (r == GBSEAM2_OK) {
          (void)gbmap2_pan_to(&gs, &st, meta_cache, lbx - st.bw / 2, lby - st.bh / 2);
          jump.at_home = gbmap2_on(&st, group, number) && st.vbx == jump.home_x && st.vby == jump.home_y;
          hold = 0;   /* or a still-held D-pad re-crosses the seam */
          gbscr_mark_all_dirty(&gs);
        } else {
          snd_deny();
          if (r == GBSEAM2_OFF) { gbmap2_seam_note(&gs); seam_note = true; }
        }
        continue;
      }
      nvbx = clampi(nvbx, 0, gbmap2_vmax_x(&st));
      nvby = clampi(nvby, 0, gbmap2_vmax_y(&st));
      if (gbmap2_pan_to(&gs, &st, meta_cache, nvbx, nvby))
        jump.at_home = gbmap2_on(&st, group, number) && st.vbx == jump.home_x && st.vby == jump.home_y;   /* panned off (or back onto) the player */
      continue;
    }

    /* placing: the D-pad moves the CURSOR; the viewport pans only to keep it in view. B
     * leaves placing; A on the player's own block is a no-op; A elsewhere freezes the
     * target and leaves the shell (dialogs + write run in gbmap2_do_place). */
    if (k & KEY_B) {
      placing = false; st.placing = false;
      gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);   /* the L/R zoom hint is back */
      gbscr_set_legend(&gs, kLegendPlain);
      gbscr_mark_all_dirty(&gs);
      continue;
    }
    if (k & KEY_A) {
      if (gbmap2_on(&st, group, number) && cur_bx == block_px && cur_by == block_py) {
        snd_back();
        placing = false; st.placing = false;
        gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);
        gbscr_set_legend(&gs, kLegendPlain);
        gbscr_mark_all_dirty(&gs);
        continue;
      }
      want_place = true;
      break;
    }
    if (k & (KEY_L | KEY_R)) continue;   /* zoom is inert while placing */
    if (k & KEY_SELECT) {   /* the cursor jumps between the player's block and where it was left */
      int tx, ty;
      if (gbmap2_sel_jump(&gs, &st, &cjump, &caway_mid, home_mid, cur_bx, cur_by, &tx, &ty)) {
        cur_bx = clampi(tx, 0, st.map.width - 1); cur_by = clampi(ty, 0, st.map.height - 1);
        gbmap2_follow(&gs, &st, meta_cache, cur_bx, cur_by);
        gbscr_mark_all_dirty(&gs);
      }
      continue;
    }

    int ncx = cur_bx, ncy = cur_by;
    if (k & KEY_LEFT)  ncx = gbmap2_step(cur_bx, -sstep, st.map.width);
    if (k & KEY_RIGHT) ncx = gbmap2_step(cur_bx, sstep, st.map.width);
    if (k & KEY_UP)    ncy = gbmap2_step(cur_by, -sstep, st.map.height);
    if (k & KEY_DOWN)  ncy = gbmap2_step(cur_by, sstep, st.map.height);
    const int cdir = gbmap2_dir_off(ncx, ncy, &st.map);
    if (cdir >= 0) {   /* P472-B2: off the map: a connection lands on the neighbour, none stops the cursor */
      int lbx = 0, lby = 0;
      int r = gbmap2_seam_step(&gs, &st, cdir, clampi(cur_bx, 0, st.map.width - 1), clampi(cur_by, 0, st.map.height - 1), &lbx, &lby);
      if (r == GBSEAM2_OK) {
        cur_bx = lbx; cur_by = lby;
        (void)gbmap2_pan_to(&gs, &st, meta_cache, lbx - st.bw / 2, lby - st.bh / 2);
        cjump.at_home = false;
        hold = 0;
        gbscr_mark_all_dirty(&gs);
      } else {
        snd_deny();
        if (r == GBSEAM2_OFF) { gbmap2_seam_note(&gs); seam_note = true; }
      }
      continue;
    }
    if (ncx == cur_bx && ncy == cur_by) continue;
    cur_bx = ncx; cur_by = ncy;
    cjump.at_home = gbmap2_on(&st, group, number) && cur_bx == block_px && cur_by == block_py;
    gbmap2_follow(&gs, &st, meta_cache, cur_bx, cur_by);
    gbscr_mark_all_dirty(&gs);   /* the cursor moved: a repaint erases the stale outline */
  }

  pick->lists = want_lists;
  if (want_place) {   /* walkability resolved while the ROM is still open (advisory only) */
    pick->want = true;
    pick->group = st.map.group; pick->number = st.map.number;   /* the map the cursor stood on */
    pick->save_group = group; pick->save_number = number;        /* the save's own */
    pick->width = st.map.width; pick->height = st.map.height;
    pick->bx = cur_bx; pick->by = cur_by;
    pick->not_walkable = gbmap2_block_not_walkable(&st, cur_bx, cur_by);
  }

#ifndef PDNA_DELTA
  f_close(&fil);
#endif
  gbscr_close(&gs);
  gb12_arena_tail_release();
}

/* P472-M1: how many maps the ROM holds. Every group but the highest-addressed one ends where the
 * next group's pointer begins (9-byte records, the same gap rule rom_gbmap2.c applies per group);
 * the highest one has no next pointer, so it is counted by asking rgm2_map for 1, 2, ... until
 * it refuses (rgm2_map applies its own plausibility test). Bounded: 64 groups, 200 maps each. */
static uint16_t gbmap2_total_maps(const RomGbMap2* g) {
  uint16_t ptr[64];
  uint16_t n = g->n_groups > 64 ? 64 : g->n_groups;
  uint8_t p2[2];
  for (uint16_t i = 0; i < n; i++) {
    if (!g->read(g->ctx, g->groups_off + (uint32_t)i * 2u, p2, 2)) return 0;
    ptr[i] = (uint16_t)(p2[0] | (p2[1] << 8));
  }
  uint32_t total = 0;
  for (uint16_t i = 0; i < n; i++) {
    uint32_t gap = 0xFFFFFFFFu;
    for (uint16_t j = 0; j < n; j++)
      if (ptr[j] > ptr[i] && (uint32_t)(ptr[j] - ptr[i]) / 9u < gap) gap = (uint32_t)(ptr[j] - ptr[i]) / 9u;
    if (gap != 0xFFFFFFFFu) { total += gap; continue; }
    GbMap2Map m;
    uint32_t c = 0;
    while (c < 200u && rgm2_map(g, (uint8_t)(i + 1), (uint8_t)(c + 1), &m)) c++;
    total += c;
  }
  return (uint16_t)(total > 0xFFFFu ? 0xFFFFu : total);
}

/* P472-M1: fill the info page (the ROM is opened here, scratch from the arena tail, released before
 * returning; the page is drawn from the result afterwards, never interleaved). */
/* P472-M1 part B: the ROM-anchor scan (rgm2_open: three code anchors found by shape across the whole file) is the slow
 * part of every open. The anchors are fixed for the ROM file, so one screen visit keeps the result in a STACK local
 * (`cache`, owned by pdna_gbmap_gen2, dead when the screen leaves -- no static) and later opens reuse the offsets, with the
 * live read function and file. Reused only when the file is the same size as when it was scanned; the header-title check
 * still runs on every open. cache == NULL scans every time. */
static bool gbmap2_open_cached(RomGbMap2* g, RomGbMap2* cache, GbReadFn rd, void* ctx, uint32_t romsz, uint8_t* scratch) {
  if (cache && cache->ok && cache->size == romsz) {
    *g = *cache; g->read = rd; g->ctx = ctx;
    return true;
  }
  if (!scratch || !rgm2_open(g, rd, ctx, romsz, scratch, ROM_GBMAP2_SCRATCH_MIN)) return false;
  if (cache) { *cache = *g; cache->read = 0; cache->ctx = 0; }
  return true;
}

static void __attribute__((noinline)) gbmap2_info(GbSession* s, GbMapInfo* out, RomGbMap2* cache) {
  memset(out, 0, sizeof *out);
  out->gen = 2;
  out->err = PDNA_GBSCR_REASON_UNAVAILABLE;
  if (!s || s->gen != GB_GEN2) return;

  bool want_crystal = gb_session_is_crystal(s);
  GbGame game = want_crystal ? GBF_G_CRYSTAL : GBF_G_GS;
  uint32_t goff = gbf_off(game, GBF_MAP_GROUP), noff = gbf_off(game, GBF_MAP_NUMBER);
  uint32_t xoff = gbf_off(game, GBF_POS_X),     yoff = gbf_off(game, GBF_POS_Y);
  if (!goff || gbs_read_field(s, goff, &out->group, 1) != GBS_OK ||
      !noff || gbs_read_field(s, noff, &out->num, 1) != GBS_OK ||
      !xoff || gbs_read_field(s, xoff, &out->x, 1) != GBS_OK ||
      !yoff || gbs_read_field(s, yoff, &out->y, 1) != GBS_OK) {
    out->err = "Could not read the position.";   /* S0-MOVE */
    return;
  }
  uint8_t* scratch = gb12_arena_tail(ROM_GBMAP2_SCRATCH_MIN);
  if (!scratch) return;

  RomGbMap2 g; memset(&g, 0, sizeof g);
  bool opened = false, title_ok = false, located = false;
#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  opened = gbmap2_resolve_path(path, (int)sizeof path) && f_open(&fil, path, FA_READ) == FR_OK;
  if (opened) {
    const char* b = path;
    for (const char* q = path; *q; q++) if (*q == '/') b = q + 1;
    int i = 0;
    for (; b[i] && i < (int)sizeof out->rom - 1; i++) out->rom[i] = b[i];
    out->rom[i] = 0;
    FSIZE_t fsz = f_size(&fil);
    uint32_t romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
    title_ok = gbmap2_title_matches(gbmap2_sd_read, &fil, want_crystal);
    if (title_ok) located = gbmap2_open_cached(&g, cache, gbmap2_sd_read, &fil, romsz, scratch);
  }
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  FusedGbSlice slice = { 0, 0 };
  opened = fused_gb_rom(PDNA_GEN2, &base, &romsz);
  if (opened) {
    slice.base = base; slice.size = romsz;
    title_ok = gbmap2_title_matches(fused_gb_slice_read, &slice, want_crystal);
    if (title_ok) located = gbmap2_open_cached(&g, cache, fused_gb_slice_read, &slice, romsz, scratch);
  }
#endif
  if (!opened)        out->err = "Could not open the ROM.";
  else if (!title_ok) out->err = PDNA_GBMAP2_WRONG_GAME;
  else if (!located)  out->err = "This ROM could not be read.";
  out->lists = located;   /* P472-M1 part B: START opens the map lists once the ROM is located */
  if (located) {
    out->groups = g.n_groups;
    out->maps = gbmap2_total_maps(&g);
    GbMap2Map m; GbMap2Events ev;
    out->ok = rgm2_map(&g, out->group, out->num, &m);
    if (out->ok) {
      out->w = m.width; out->h = m.height;
      if (rgm2_events(&g, out->group, out->num, &ev)) { out->people = ev.n_objs; out->warps = ev.n_warps; out->signs = ev.n_bgs; }
    } else {
      out->err = 0;   /* the drawer shows its own "Could not read this map." */
    }
  }
#ifndef PDNA_DELTA
  if (fil.obj.fs) f_close(&fil);
#endif
  gb12_arena_tail_release();
}

/* P472-M1 part B: the map lists. Opens the ROM (anchors from `cache` when it has them), runs the lists screen with the
 * ROM file still open (a row's jump reads its cell from it), closes it. The GB-screen shell is closed and its arena tail
 * released before this runs; the lists borrow the tail themselves. true = a row's jump was taken (*aim filled). */
static bool __attribute__((noinline)) gbmap2_lists(GbSession* s, bool can_edit, RomGbMap2* cache, uint8_t cg, uint8_t cn,
                                                   bool fresh, GbMlAim* aim) {
  memset(aim, 0, sizeof *aim);
  bool want_crystal = gb_session_is_crystal(s);
  uint8_t* scratch = 0;
  if (!(cache && cache->ok)) { scratch = gb12_arena_tail(ROM_GBMAP2_SCRATCH_MIN); if (!scratch) return false; }
  RomGbMap2 g; memset(&g, 0, sizeof g);
  bool title_ok = false, located = false, jumped = false;
#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  bool opened = gbmap2_resolve_path(path, (int)sizeof path) && f_open(&fil, path, FA_READ) == FR_OK;
  if (opened) {
    FSIZE_t fsz = f_size(&fil);
    uint32_t romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
    title_ok = gbmap2_title_matches(gbmap2_sd_read, &fil, want_crystal);
    if (title_ok) located = gbmap2_open_cached(&g, cache, gbmap2_sd_read, &fil, romsz, scratch);
  }
  if (scratch) gb12_arena_tail_release();
  if (located) jumped = gbmaplist_run(s, can_edit, &g, cg, cn, fresh, aim);
  if (fil.obj.fs) f_close(&fil);
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  FusedGbSlice slice = { 0, 0 };
  if (fused_gb_rom(PDNA_GEN2, &base, &romsz)) {
    slice.base = base; slice.size = romsz;
    title_ok = gbmap2_title_matches(fused_gb_slice_read, &slice, want_crystal);
    if (title_ok) located = gbmap2_open_cached(&g, cache, fused_gb_slice_read, &slice, romsz, scratch);
  }
  if (scratch) gb12_arena_tail_release();
  if (located) jumped = gbmaplist_run(s, can_edit, &g, cg, cn, fresh, aim);
#endif
  if (!located) { snd_deny(); s_msg("MAP LISTS", UI_WARN, "This ROM could not be read.", 0); }
  return jumped;
}

void pdna_gbmap_gen2(GbSession* s, bool can_edit) {
  if (!s || s->gen != GB_GEN2) return;
  /* P472-M1: the info page first (as Gen 3's); A opens the view, START the map lists (part B), B in the view returns
   * here, B on the page leaves. A lists jump opens the view on the target map VIEW-ONLY (no PLACE); B from that view
   * returns to the info page. `cache` keeps the ROM-anchor scan across returns (see gbmap2_open_cached). The bounds
   * are guards: every pass waits on a keypress. */
  RomGbMap2 cache; memset(&cache, 0, sizeof cache);
  bool lists_seen = false;
  for (int visit = 0; visit < 1000; visit++) {
    GbMapInfo info;
    gbmap2_info(s, &info, &cache);
    int ans = gbmapinfo_page(&info);
    GbMlAim aim; memset(&aim, 0, sizeof aim);
    if (ans == GBMAPINFO_LISTS) {
      bool jumped = gbmap2_lists(s, can_edit, &cache, info.group, info.num, !lists_seen, &aim);
      lists_seen = true;
      if (!jumped) continue;                       /* a plain exit: back to the info page */
    } else if (ans != GBMAPINFO_VIEW) {
      return;
    }
    for (int in = 0; in < 1000; in++) {            /* the view; START in it opens the lists and comes back */
      GbMap2Pick pick;
      memset(&pick, 0, sizeof pick);
      gbmap2_view(s, can_edit && !aim.set, &pick, aim.set ? &aim : 0);
      if (pick.want) gbmap2_do_place(s, &pick, &cache);    /* only reachable with can_edit and no aim */
      if (pick.region) {                           /* P472-Z1-C: a region-view pick: that map, view-only */
        aim = (GbMlAim){ true, pick.rgroup, pick.rnum, 0, 0 };
        continue;
      }
      if (!pick.lists) break;
      GbMlAim next;
      uint8_t cg = aim.set ? aim.group : info.group, cn = aim.set ? aim.num : info.num;
      bool jumped = gbmap2_lists(s, can_edit, &cache, cg, cn, !lists_seen, &next);
      lists_seen = true;
      if (jumped) aim = next;
    }
  }
}

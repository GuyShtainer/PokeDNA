/* BACKLOG #91 M1 -- Gen-1 MAP screen (read-only, current map only). See
 * pdna_gbmap.h for the scope. */
#include <tonc.h>
#include <string.h>

#include "ff.h"               /* FIL, f_open/f_lseek/f_read/f_close, FA_READ   */

#include "pdna_gbmap.h"
#include "rom_gbmap.h"
#include "rom_gbjoin.h"   /* B568: the view's one locator pass */
#include "pdna_gbplaces.h"   /* B571: the saved file of found places */
#include "gb1_warp.h"         /* gb1warp_check/gb1warp_coord (BACKLOG #91 M3), P472-X3 cross-map build/apply */
#include "gb_riskymap.h"      /* P472-B1: gbrisky_state/map/joined (every warning before the confirm) */
#include "gb_fields.h"
#include "gb_flags_rw.h"      /* P472-B1-B: gbfl_get_in / gbfl_set_in (the marker states and the START switch) */
#include "gb_item_names.h"    /* P472-B1-B: gb_item_label (the HUD cell line) */
#include "gb_maplist1.h"      /* P472-B1-B: GBML1_FS_* (the flag regions the lists use) */
#include "pdna_gbscreen.h"
#include "gb_mapzoom.h"      /* P472-Z1-B: the 1/2 and 1/4 zoom-out downsample (shared with Gen 2) */
#include "pdna_gbmapinfo.h"   /* P472-M1: the info page that opens the screen */
#include "pdna_gbmaplist1.h"   /* P472-M2-B: the Gen-1 map lists */
#include "pdna_gen12.h"       /* gb12_arena_tail/gb12_arena_tail_release, gb_persist */
#include "pdna_gbregion.h"     /* P472-Z1-C: the region view above the 1/4 level */
#include "pdna_gbplace.h"      /* P472-W5D: the place name for the HUD and the panel header */
#include "pdna_origin_art.h"  /* PDNA_GEN1                                    */
#include "pdna_app.h"         /* msg_wait, app_gb_rom_path, app_current_save_*, app_confirm */
#include "gb_art_source.h"    /* GB_ROM_PATH_MAX, gb_rom_path_beside          */
#include "pdna_maplist.h"     /* B509-F1: ml_dlg_yes */
#include "ml_panelfmt.h"
#include "pdna_layout.h"      /* PDNA_GBSCR_ACT_*/
#include "ui.h"
#include "snd.h"
#include "log.h"
#include "gb_glove.h"      /* B522-F: the glove sprite replaces the yellow cursor frame */

#include "fused_gb.h"          /* B524-H2: the fused Game Boy ROM, read first in every build */
#include "gb_romtitle.h"      /* B524-H2: ...only when its title is the open save's game */

static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
/* P472-PN1: a dialog that hands control back to a key-reading loop flushes first, or the same press edge is read twice. */
static void s_flush_keys(void) {
  do { VBlankIntrWait(); key_poll(); } while (key_curr_state() & KEY_ANY);
  key_poll();
}
static void s_msg(const char* title, u16 ink, const char* l1, const char* l2) {
  msg_wait(title, ink, l1, l2);
}

/* ---------------------------------------------------------------- ROM I/O */
/* B524-H2: ONE ROM source for every site below. A fused Gen-1 Game Boy ROM (cart space) is tried FIRST, in every build, and
 * counts only when its header title is the open save's game (gb_romtitle.h: Red/Blue vs Yellow from the save's own Yellow
 * window); no fused entry or another game's title = a miss, and the SD file (registered path, else beside the save) is
 * opened instead. gbmap_rom_read is the one reader callback both arms go through, so no site parses ROM bytes its own way.
 * Never pass the fused slice's pointer to f_write/disk_write and never read it from an SD callback or IRQ (fused_gb.h). */
typedef struct {
  FusedGbSlice sl;                    /* the fused ROM, when `fused`                      */
  bool         fused;
  char         path[GB_ROM_PATH_MAX]; /* the SD file, when not fused                      */
  FIL          fil;                   /* open iff !fused and gbmap_rom_open returned a class != NONE */
} GbmapRom;

static bool gbmap_sd_read(void* ctx, uint32_t off, void* buf, uint32_t len) {
  FIL* f = (FIL*)ctx;
  UINT br = 0;
  if (!f || !buf) return false;
  if (f_lseek(f, (FSIZE_t)off) != FR_OK) return false;
  if (f_read(f, buf, (UINT)len, &br) != FR_OK) return false;
  return br == len;
}

/* Same order gbscr_resolve_path() (pdna_gbscreen.c, static to that TU) uses
 * -- duplicated here via the PUBLIC accessors it itself is built on, since
 * that helper is not exported. */
static bool gbmap_resolve_path(char* out, int cap) {
  const char* reg = app_gb_rom_path(PDNA_GEN1);
  if (reg && reg[0]) {
    int i = 0; for (; reg[i] && i < cap - 1; i++) out[i] = reg[i]; out[i] = 0;
    return true;
  }
  if (app_current_save_is_gb()) return gb_rom_path_beside(app_current_save_path(), PDNA_GEN1, out, cap);
  return false;
}

/* The one ROM reader (RomReadFn shape): fused slice first-class, SD file second. */
static bool gbmap_rom_read(void* ctx, uint32_t off, void* buf, uint32_t len) {
  GbmapRom* r = (GbmapRom*)ctx;
  if (!r || !buf) return false;
  if (r->fused) return fused_gb_slice_read(&r->sl, off, buf, len);
  return gbmap_sd_read(&r->fil, off, buf, len);
}

uint8_t* gbmap_scan_lend(uint32_t least, uint32_t* len) {
  *len = GBJ_LEND_BYTES;
  uint8_t* p = gb12_arena_tail(GBJ_LEND_BYTES);
  if (!p) { *len = least; p = gb12_arena_tail(least); }
  return p;
}

#define GBMAP_FILE_ROOM 512u   /* the file (432 B), then the proof buffer */
_Static_assert(sizeof(GbPlaces) <= GBMAP_FILE_ROOM, "the file fits in front of the proof buffer");

bool __attribute__((noinline)) gbmap_info_lend(GbmapLoan* l, bool fresh, uint32_t least) {
  l->file = 0; l->proof = 0;
#ifndef PDNA_DELTA
  if (fresh) {
    uint8_t* p = gb12_arena_tail(GBJ_LEND_BYTES + GBMAP_FILE_ROOM + GBJ_PROOF_BYTES);
    if (p) {
      l->scratch = p; l->len = GBJ_LEND_BYTES;
      l->file = (GbPlaces*)(void*)(p + GBJ_LEND_BYTES);
      l->proof = p + GBJ_LEND_BYTES + GBMAP_FILE_ROOM;
      return true;
    }
  }
#else
  (void)fresh;
#endif
  l->scratch = gbmap_scan_lend(least, &l->len);
  return l->scratch != 0;
}

/* Close the SD file (a fused ROM has nothing to close); safe twice and on a source that never opened. */
static void gbmap_rom_close(GbmapRom* r) {
  if (r && !r->fused && r->fil.obj.fs) f_close(&r->fil);
}

/* B542a/b: the title family the open save wants, per arm. The detector says Yellow -> YELLOW on both. Otherwise the SD arm
 * follows the player's answer (gb12_game_get): 1/2 Red/Blue, 3 Yellow, "I don't know" or never asked = GBRT_GEN1_ANY (every
 * Gen-1 ROM is view-only). The fused arm was chosen by whoever built the image: Red/Blue unless a stored 3 says Yellow; a stored 0 ("I don't know") is view-only there too. A
 * failed want read is Red/Blue, so a Yellow ROM lands in RO, never OK. */
static GbRomTitleWant gbmap_want(GbSession* s, bool fused) {
  GbRomTitleWant want = GBRT_RED_BLUE;
  int g;
  if (!gb12_rom_want(s, &want)) want = GBRT_RED_BLUE;
  if (want == GBRT_YELLOW) return GBRT_YELLOW;
  g = gb12_game_get();
  if (fused) return (g == 3) ? GBRT_YELLOW : (g == 0) ? GBRT_GEN1_ANY : GBRT_RED_BLUE;   /* never asked: the image's game; "I don't know": view only */
  if (g == 3) return GBRT_YELLOW;
  return (g == 1 || g == 2) ? GBRT_RED_BLUE : GBRT_GEN1_ANY;
}

/* Open the ROM for the open Gen-1 save `s`: both arms are classified by gb_romtitle_gen1_class and gb_romtitle_gen1_best picks
 * (OK fused > OK SD > RO fused > RO SD > WRONG > NONE). Returns the class: OK = edit, RO = view only (another Gen-1 game),
 * WRONG = a ROM that is not Red/Blue/Yellow (left open for gbmap_rom_close), NONE = nothing opened. */
static int gbmap_rom_open(GbmapRom* r, GbSession* s, uint32_t* romsz) {
  GbRomTitleWant want, fwant;
  FusedGbSlice t = { 0, 0 };
  int fcls = GB1RC_NONE, scls = GB1RC_NONE, best;
  bool use_fused = false;
  if (!r || !romsz) return GB1RC_NONE;
  memset(r, 0, sizeof *r);
  want = gbmap_want(s, false);
  fwant = gbmap_want(s, true);
  if (fused_gb_rom(PDNA_GEN1, &t.base, &t.size)) {
    fcls = gb_romtitle_gen1_class(fused_gb_slice_read, &t, fwant);
    if (fcls == GB1RC_OK) { r->sl = t; r->fused = true; *romsz = t.size; return GB1RC_OK; }
  }
  if (gbmap_resolve_path(r->path, (int)sizeof r->path) && f_open(&r->fil, r->path, FA_READ) == FR_OK) {
    FSIZE_t fsz = f_size(&r->fil);
    *romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
    scls = gb_romtitle_gen1_class(gbmap_rom_read, r, want);   /* r->fused is false here */
  }
  best = gb_romtitle_gen1_best(fcls, scls, &use_fused);
  if (best != GB1RC_NONE && use_fused) {
    gbmap_rom_close(r);
    r->sl = t; r->fused = true; *romsz = t.size;
  }
  return best;
}

/* B542b: true when the save's own bytes say Yellow (nothing to ask, nothing to set). */
static bool gbmap1_is_yellow(GbSession* s) {
  GbRomTitleWant w = GBRT_RED_BLUE;
  return gb12_rom_want(s, &w) && w == GBRT_YELLOW;
}

/* B542b: the SD ROM is view-only for want of an answer (the player has not said which game the save is from). */
static bool gbmap1_unset(GbSession* s) { return gbmap_want(s, false) == GBRT_GEN1_ANY; }

/* B542b: ask which game the save is from, and keep the answer (gb12_game_set: per save, shared with the transfers). `force`
 * is the map page's SEL (asks even when answered, starting on the stored game). Not forced: asked once, unless the save is
 * detector-sure Yellow or a fused ROM of the right family already serves it (no SD ROM is needed then). B stores nothing: the
 * map opens view-only this time and asks again next time. "I don't know" explains how to tell, then opens view-only. */
static void __attribute__((noinline)) gbmap1_game_ask(GbSession* s, bool force) {
  int v;
  if (!s || gbmap1_is_yellow(s)) return;
  if (!force) {
    FusedGbSlice t = { 0, 0 };
    if (gb12_game_get() >= 0) return;
    if (fused_gb_rom(PDNA_GEN1, &t.base, &t.size) &&
        gb_romtitle_gen1_class(fused_gb_slice_read, &t, gbmap_want(s, true)) == GB1RC_OK) return;
  }
  v = gb12_pick_gen1_game(force ? gb12_game_get() : -1);
  if (v < 0) return;
  (void)gb12_game_set((uint8_t)v);   /* a failed write is logged there; the answer still holds this session */
  if (v != 0) return;
  s_msg(PDNA_GB1GAME_HOW_T, UI_TITLE, PDNA_GB1GAME_HOW1_L1, PDNA_GB1GAME_HOW1_L2);
  s_msg(PDNA_GB1GAME_HOW_T, UI_TITLE, PDNA_GB1GAME_HOW2_L1, PDNA_GB1GAME_HOW2_L2);
  s_msg(PDNA_GB1GAME_VIEW_T, UI_WARN, PDNA_GB1GAME_VIEW_L1, PDNA_GB1GAME_VIEW_L2);
}

/* Reopen after gbmap_rom_close, for the decode pass: the fused slice is still valid, the SD file is opened afresh. */
static bool gbmap_rom_reopen(GbmapRom* r) {
  if (!r) return false;
  if (r->fused) return true;
  memset(&r->fil, 0, sizeof r->fil);
  return f_open(&r->fil, r->path, FA_READ) == FR_OK;
}

/* ------------------------------------------------------------ view state */
#define VBW 5   /* viewport width, in BLOCKS (5*4 = 20 tiles == GBSCR_COLS)  */
#define VBH 5   /* viewport height, in BLOCKS (5*4 = 20 tiles, clipped to
                 * GBSCR_ROWS=18 -- the bottom 2 tile rows of the 5th block
                 * row are simply never iterated)                            */
#define MAPTILE_CACHE_TILES 256
#define MAPTILE_CACHE_BYTES (MAPTILE_CACHE_TILES * 16u)   /* 4,096 -- design's own budget */
/* P472-Z1-B: zoom levels, Gen 3's ladder (pdna_map.c ZL) as Z1-A built it for Gen 2: 0 = 1:1 (or the shell's stretched scale),
 * 1 = 1/2, 2 = 1/4. A level shows (VBW << level) x {5, 9, 18} blocks on the same 20 x 18 tile canvas: a block is 4, 2 or 1
 * tile(s) wide. The level is this screen's own state; gb_scale_mode is never written below 1:1 and never persisted. */
#define GBMAP_ZMAX     2
#define GBMAP_VB_CELLS (GBSCR_COLS * GBSCR_ROWS)   /* the most blocks a viewport holds (1/4: 20 x 18) */
/* The zoom data sits in the arena tail beside the shell, the tile cache and the marker table: the reduced tiles (8192 B), their
 * palette slots (512 B; Gen 1 has one palette, so they stay 0) and the viewport's block ids (360 B). */
#define GBMAP_ZOOM_TAIL_BYTES (GBMZ_TILES_BYTES + GBMZ_SLOT_BYTES + GBMAP_VB_CELLS)
#define GBMAP_ZOOM_HINT_COL 10   /* "D-PAD PAN" takes columns 0..8, "L/R ZOOM" 10..17 of 20 */

/* ------------------------------------------------------------ P472-B1-B: markers */
/* What the map shows on top of the blocks, read from the user's own ROM for the shown map: people, trainers, item balls
 * (the object block), hidden items and coins (rgm1x_hidden) and doors (the header's warps). The table lives in the arena
 * tail beside the shell (GbMkBuf, never a static), is rebuilt whenever another map is shown, and reads each flag from the
 * save the way the lists do: a toggle bit SET = the object is gone (a taken ball, a hidden person); a hidden-item bit SET =
 * taken. Coordinates are player STEPS (a block = 2 x 2 steps); an object's ROM y/x carry the game's +4 border. */
#define GBMK_HUD_W    20   /* GBSCR_COLS: one HUD line */
#define GBMK_MAX      72u  /* 16 objects + 24 hidden entries + 32 warps, the game's own caps */
#define GBMK_TOG_MAX  32u
#define GBMK_HID_MAX  24u
#define GBMK_NONE     0xFFu
enum { GBMK_PERSON = 1, GBMK_TRAINER, GBMK_ITEM, GBMK_HIDDEN, GBMK_COIN, GBMK_DOOR };
/* B546: a located trainer's flag packs the event number (bits 0-11), the story bit and the beaten bit; 0xFFFF = not located
 * (tested first everywhere). GbMk keeps its size: the arena tail and the panel floor depend on it. */
#define GBMK_FL_NUM    0x0FFFu
#define GBMK_FL_STORY  0x4000u
#define GBMK_FL_BEATEN 0x8000u
_Static_assert(ROM_GBMAP1_EVENT_BITS <= 0x1000u, "B546: the trainer event number must fit GBMK_FL_NUM");
typedef struct {
  uint16_t flag;       /* hidden: the bit in its region; trainer: the beaten event flag | GBMK_FL_* (0xFFFF = not located) */
  uint8_t  kind, gone; /* gone: toggle bit set (person/trainer/item) or taken (hidden item/coin) */
  uint8_t  sx, sy;     /* steps */
  uint8_t  tid;        /* the toggle id of an object that has one, else GBMK_NONE */
  uint8_t  arg;        /* item id / trainer class / door: the target map */
  uint8_t  aux;        /* person: its number; trainer: its set; hidden: its region; door: the target warp */
} GbMk;
_Static_assert(sizeof(GbMk) == 10u, "B546: GbMk must not grow");
typedef struct {
  RomGbMap1X    x;     /* the located tables (rgm1x_open once per view) */
  GbMap1Objects ob;    /* the shown map's objects and warps */
  GbMap1Toggle  tg[GBMK_TOG_MAX];
  GbMap1Hidden  hd[GBMK_HID_MAX];
  GbMk          mk[GBMK_MAX];
  uint8_t       n;     /* entries in mk */
  uint8_t       map;   /* the map the table was built for, GBMK_NONE = none yet */
  bool          x_ok;  /* the tables located (the lists, the toggles and the hidden items need them) */
} GbMkBuf;

typedef struct {
  RomGbMap1     g;
  GbMap1Header  hdr;
  GbMap1Tileset ts;
  int           vbx, vby;      /* viewport origin, in BLOCKS               */
  uint8_t*      block_ids;     /* this viewport's own block ids (arena tail, GBMAP_VB_CELLS B) */
  int           bw, bh;        /* P472-Z1-B: the viewport in BLOCKS at the current zoom level   */
  uint8_t       zlv;           /* P472-Z1-B: zoom level 0..GBMAP_ZMAX, map-local, never persisted */
  GbMzCache     zc;            /* P472-Z1-B: the reduced tiles, keyed by (level, block)          */
  uint8_t       tile_seen[MAPTILE_CACHE_TILES];   /* decoded-this-visit set */
  bool          placing;       /* P472-M1: L/R zoom is inert while placing, so the hint hides */
  bool          seam_note;     /* B558-F6: the "off the next map" rows are up: their two rows are opaque text boxes for the emblems */
  char          hud_a[GBMK_HUD_W + 1], hud_b[GBMK_HUD_W + 1];   /* P472-B1-B: the cursor's cell lines (empty = none) */
  uint8_t       hud_row;       /* the first of the two rows they sit on */
  bool          ed;            /* P472-W5A: the visit can write; the HUD offers START: remove/take only then */
  RomGbTown     tn;            /* P472-W5D: the Town Map tables (located once per view); gen 0 = not located */
  char          pl[GBPLACE_BUF];   /* P472-W5D: the shown map's place name, resolved when the map loads ("MAP 0.n" when it cannot be) */
} GbMapState;
/* P472-Z1-B: the whole Gen-1 map screen in the arena tail: shell (3,072 B measured for both gens), the tile cache / locate scratch
 * (4,096), the marker table, then the zoom data. */
_Static_assert(3072u + MAPTILE_CACHE_BYTES + 4u + sizeof(GbMkBuf) + 4u + GBMAP_ZOOM_TAIL_BYTES <= GB12_ARENA_TAIL_SLACK,
               "the Gen-1 map screen no longer fits the arena tail");
/* B533 C1: what the panel's lists get = the slack minus the lend offset (gbmap1_open's own expression); it must stay above the floor the host pins. */
#define GBMAP1_LEND_OFF ((((((3072u + (ROM_GBMAP_SCRATCH_MIN > MAPTILE_CACHE_BYTES ? ROM_GBMAP_SCRATCH_MIN : MAPTILE_CACHE_BYTES)) + 3u) & ~3u) + GBMAP_VB_CELLS + 3u) & ~3u) + (uint32_t)sizeof(GbMkBuf))
_Static_assert(GB12_ARENA_TAIL_SLACK - GBMAP1_LEND_OFF >= GBML1_PANEL_MIN_CAP, "B533 C1: the Gen-1 map panel's lists must fit every Gen-1 ROM");

/* Read the bw*bh block ids for the CURRENT viewport into st->block_ids
 * (out-of-map positions get block id 0xFF, which never decodes -- the
 * render loop treats it as BLANK). One 1-byte read per in-bounds cell,
 * bounded at bw*bh (25 at 1:1, up to 360 at 1/4) reads, never the whole map. */
static void gbmap_load_viewport_blocks(GbMapState* st) {
  memset(st->block_ids, 0xFF, (size_t)(st->bw * st->bh));
  for (int by = 0; by < st->bh; by++) {
    int mby = st->vby + by;
    if (mby < 0 || mby >= st->hdr.height) continue;
    for (int bx = 0; bx < st->bw; bx++) {
      int mbx = st->vbx + bx;
      if (mbx < 0 || mbx >= st->hdr.width) continue;
      uint8_t id = 0xFF;
      st->g.read(st->g.ctx, st->hdr.blocks_off + (uint32_t)mby * st->hdr.width + (uint32_t)mbx, &id, 1);
      st->block_ids[by * st->bw + bx] = id;
    }
  }
}

/* Ensure `tile_id`'s 16 raw 2bpp bytes are decoded into `maptiles` (a no-op
 * if already decoded this visit -- SD reads happen at most once per unique
 * tile id per screen visit, never per repaint/per-cell). */
static void gbmap_ensure_tile(GbMapState* st, uint8_t* maptiles, uint8_t tile_id) {
  if (st->tile_seen[tile_id]) return;
  if (rgm1_tile2bpp(&st->g, &st->ts, tile_id, maptiles + (uint32_t)tile_id * 16u))
    st->tile_seen[tile_id] = 1;
}

/* P472-B1 (S0-MOVE): the shown map's id, Gen-1 form (group 0); at most 9 glyphs. */
static const char k_gbm_hud_fmt[] = "MAP 0.%u";   /* S0-MOVE */

/* P472-W5D: resolve the shown map's place name ONCE, when it loads (a ROM read, never during a draw); the number when the lookup fails. */
static void gbmap_place_set(GbMapState* st) {
  if (!gbplace_name(&st->tn, 0, 1, st->hdr.map_id, 0, GBSCR_COLS, st->pl)) siprintf(st->pl, k_gbm_hud_fmt, (unsigned)st->hdr.map_id);
}

/* P472-Z1-B: the reduced tile for output tile `q` of `block_id` at the current level (1/2 or 1/4), building the block into the
 * zoom cache on first use from the 1:1 tile cache (each source tile is decoded once, as at 1:1). Returns the index into the
 * zoom cache, or 0xFFFF when the block cannot be built (a block id past the cache's 128, a failed read). */
static uint16_t gbmap_zoom_tile(GbMapState* st, uint8_t* maptiles, uint8_t block_id, uint8_t q) {
  if (!gbmz_cache_has(&st->zc, st->zlv, block_id)) {
    uint8_t tiles16[16];
    const uint8_t* src[16];
    static const uint8_t k_slot0[16] = { 0 };
    if (!rgm1_block(&st->g, &st->ts, block_id, tiles16)) return 0xFFFFu;
    for (int i = 0; i < 16; i++) {
      gbmap_ensure_tile(st, maptiles, tiles16[i]);
      src[i] = st->tile_seen[tiles16[i]] ? maptiles + (uint32_t)tiles16[i] * 16u : 0;
    }
    if (!gbmz_cache_build(&st->zc, st->zlv, block_id, src, k_slot0)) return 0xFFFFu;
  }
  return gbmz_tile_index(st->zlv, block_id, q);
}

/* P472-Z1-B: the hint beside D-PAD PAN names the level like Gen 3's HUD; at 1:1 it is the plain "L/R ZOOM" cue, zoomed out it
 * carries the level, padded to the hint's 8 columns so a repaint never leaves a glyph of a longer text behind. Placing
 * keeps L/R inert, so only the level is named there. */
static const char k_gbm_zl_idle[3][9] = { PDNA_GBMAP_HINT_ZOOM, "L/R 1/2 ", "L/R 1/4 " };   /* S0-MOVE: level names, 8 glyphs */
static const char k_gbm_zl_place[3][9] = { "", "ZOOM 1/2", "ZOOM 1/4" };                    /* S0-MOVE */
static const char* gbmap_zoom_label(const GbMapState* st) {
  int z = st->zlv > GBMAP_ZMAX ? GBMAP_ZMAX : st->zlv;
  return st->placing ? k_gbm_zl_place[z] : k_gbm_zl_idle[z];
}

/* Paint the whole 20x18 canvas from st->block_ids + the tileset's blockset,
 * lazily decoding any newly-seen tile id into `maptiles`. A block is cs = 4 >> level cells wide. */
static void gbmap_paint(GbScreen* gs, GbMapState* st, uint8_t* maptiles) {
  const int cs = 4 >> st->zlv;
  for (int sy = 0; sy < GBSCR_ROWS; sy++) {
    int by = sy / cs, ty = sy % cs;
    for (int sx = 0; sx < GBSCR_COLS; sx++) {
      int bx = sx / cs, tx = sx % cs;
      uint8_t block_id = st->block_ids[by * st->bw + bx];
      if (block_id == 0xFF) { gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0); continue; }
      if (st->zlv > 0) {   /* P472-Z1-B: a reduced tile */
        uint16_t ti = gbmap_zoom_tile(st, maptiles, block_id, (uint8_t)(ty * cs + tx));
        if (ti == 0xFFFFu) { gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0); continue; }
        gbscr_cell(gs, sx, sy, ti > 255u ? GBSCR_SRC_MAPTILES_HI : GBSCR_SRC_MAPTILES, (uint8_t)(ti & 0xFFu));
        continue;
      }
      uint8_t tiles16[16];
      if (!rgm1_block(&st->g, &st->ts, block_id, tiles16)) {
        gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0);
        continue;
      }
      uint8_t tile_id = tiles16[ty * 4 + tx];
      gbmap_ensure_tile(st, maptiles, tile_id);
      if (!st->tile_seen[tile_id]) { gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0); continue; }   /* read failed: blank, never scratch bytes (m1 review D9) */
      gbscr_cell(gs, sx, sy, GBSCR_SRC_MAPTILES, tile_id);
    }
  }
  /* The pan hint and (P472-M1) the L/R zoom hint live in the map's own body, overlaid on the
   * last row every repaint: the legend's four slots are A/B/SEL/START. L/R zoom does nothing
   * while the place cursor owns the D-pad, so its hint is left off then. */
  gbscr_text(gs, 0, 0, st->pl);   /* P472-B1/W5D: the shown map's place (it can be a neighbour of the save's own map) */
  if (strchr(st->pl, '~')) gbscr_cell(gs, gbscr_text_cols(PDNA_GEN1, st->pl) - 1, 0, GBSCR_SRC_FONT, 0xE8u);   /* P472-W5E: the GB font has no "~" (it encodes as a blank cell); the "." glyph overwrites that cell, so no gap */
  if (st->hud_a[0]) gbscr_text(gs, 0, st->hud_row, st->hud_a);       /* P472-B1-B: what is under the cursor */
  if (st->hud_b[0]) gbscr_text(gs, 0, st->hud_row + 1, st->hud_b);
  gbscr_text(gs, 0, GBSCR_ROWS - 1, PDNA_GBMAP_HINT);
  if (!st->placing || st->zlv > 0) gbscr_text(gs, GBMAP_ZOOM_HINT_COL, GBSCR_ROWS - 1, gbmap_zoom_label(st));
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* P472-W5D: a map smaller than the zoomed-out screen is centred, as Gen 3 centres it: the origin goes negative by half the slack
 * (the loaders already leave the cells outside the map blank), so the cursor, the markers and the overlay move with it. 1:1 keeps 0. */
static int gbmap_vmin_x(const GbMapState* st) { return st->zlv > 0 && st->hdr.width  < st->bw ? -((st->bw - st->hdr.width)  / 2) : 0; }
static int gbmap_vmin_y(const GbMapState* st) { return st->zlv > 0 && st->hdr.height < st->bh ? -((st->bh - st->hdr.height) / 2) : 0; }
static int gbmap_vmax_x(const GbMapState* st) { return st->hdr.width  > st->bw ? st->hdr.width  - st->bw : gbmap_vmin_x(st); }
static int gbmap_vmax_y(const GbMapState* st) { return st->hdr.height > st->bh ? st->hdr.height - st->bh : gbmap_vmin_y(st); }

/* ------------------------------------------------------------ P472-B1-B: marker table, art, HUD */
static GbMk* gbmk_push(GbMkBuf* b, const GbMk* m) {
  if (b->n >= GBMK_MAX) return 0;
  b->mk[b->n] = *m;
  return &b->mk[b->n++];
}

/* The toggle id of object `i` (0-based; the toggle table counts from 1, sprite slot 0 is the player). */
static uint8_t gbmk_tid(const GbMkBuf* b, uint8_t nt, uint8_t i) {
  for (uint8_t k = 0; k < nt; k++) if (b->tg[k].obj == (uint8_t)(i + 1u)) return b->tg[k].toggle_id;
  return GBMK_NONE;
}

static void gbmk_objects(GbSession* s, const GbMapState* st, GbMkBuf* b, uint8_t nt) {
  uint8_t n = b->ob.nobjs > ROM_GBMAP1_MAX_OBJECTS ? (uint8_t)ROM_GBMAP1_MAX_OBJECTS : b->ob.nobjs;
  for (uint8_t i = 0; i < n; i++) {
    const uint8_t* r = b->ob.obj[i].raw;
    if (r[1] < 4u || r[2] < 4u) continue;              /* the game's +4 border: below it the entry is not on the map */
    GbMk m; memset(&m, 0, sizeof m);
    m.sy = (uint8_t)(r[1] - 4u); m.sx = (uint8_t)(r[2] - 4u);
    m.tid = gbmk_tid(b, nt, i);
    m.flag = 0xFFFFu;
    m.aux = (uint8_t)(i + 1u);
    if (b->ob.obj[i].kind == GBMAP1_OBJ_ITEM) { m.kind = GBMK_ITEM; m.arg = r[6]; }
    else if (b->ob.obj[i].kind == GBMAP1_OBJ_TRAINER) {
      uint16_t f = 0xFFFFu;
      uint8_t tx = (uint8_t)(r[5] & 0x3Fu), story = 0;
      m.kind = GBMK_TRAINER; m.arg = r[6]; m.aux = r[7];
      /* B546: the lists' own order (gb_maplist1.c): the header's trainer table, else a gym leader's script (the sixth argument
       * is NULL: the marker needs no `at`). A map-script trainer (Oak's Lab, Silph 11F, SS Anne 2F, Game Corner) stays unlocated. */
      bool ok = b->x_ok && (rgm1x_trainer_flag(&b->x, &st->hdr, tx, &f) || rgm1x_script_trainer(&b->x, &st->hdr, tx, &f, &story, NULL));
      if (ok && f < ROM_GBMAP1_EVENT_BITS) {
        m.flag = (uint16_t)(f | (story ? GBMK_FL_STORY : 0u) |
                            (gbfl_get_in(s, GBF_G_RED, GBF_EVENT_FLAGS_BASE, f) ? GBMK_FL_BEATEN : 0u));
      }
    } else m.kind = GBMK_PERSON;
    m.gone = (m.tid != GBMK_NONE && gbfl_get_in(s, GBF_G_RED, GBF_TOGGLE_OBJ_FLAGS, m.tid)) ? 1u : 0u;   /* bit SET = gone */
    (void)gbmk_push(b, &m);
  }
}

static void gbmk_hidden(GbSession* s, GbMkBuf* b, uint8_t nh) {
  for (uint8_t k = 0; k < nh && k < GBMK_HID_MAX; k++) {
    const GbMap1Hidden* h = &b->hd[k];
    GbMk m; memset(&m, 0, sizeof m);
    bool coin = h->region == GBMAP1_HREG_COIN;
    m.kind = coin ? GBMK_COIN : GBMK_HIDDEN;
    m.sx = h->x; m.sy = h->y; m.tid = GBMK_NONE;
    m.arg = h->item; m.aux = h->region; m.flag = h->bit;
    m.gone = gbfl_get_in(s, GBF_G_RED, coin ? GBF_HIDDEN_COIN_FLAGS : GBF_HIDDEN_ITEM_FLAGS, h->bit) ? 1u : 0u;   /* bit SET = taken */
    (void)gbmk_push(b, &m);
  }
}

/* Rebuilds the table for the map the view shows (the header in st->hdr). A map whose object block cannot be read has none. */
static void gbmk_build(GbSession* s, const GbMapState* st, GbMkBuf* b) {
  uint8_t nt = 0, nh = 0;
  b->n = 0; b->map = st->hdr.map_id;
  if (!rgm1_objects(&st->g, &st->hdr, &b->ob)) return;
  if (!b->x_ok || !rgm1x_toggles(&b->x, st->hdr.map_id, b->tg, GBMK_TOG_MAX, &nt)) nt = 0;
  gbmk_objects(s, st, b, nt);
  if (b->x_ok && rgm1x_hidden(&b->x, st->hdr.map_id, b->hd, GBMK_HID_MAX, &nh)) gbmk_hidden(s, b, nh);
  for (uint8_t w = 0; w < b->ob.nwarps && w < ROM_GBMAP1_MAX_WARPS; w++) {
    GbMk m; memset(&m, 0, sizeof m);
    m.kind = GBMK_DOOR; m.sy = b->ob.warps[w][0]; m.sx = b->ob.warps[w][1];
    m.tid = GBMK_NONE; m.arg = b->ob.warps[w][3]; m.aux = b->ob.warps[w][2]; m.flag = 0xFFFFu;
    (void)gbmk_push(b, &m);
  }
}

/* The hide rule, shared by the drawing and the glove's hover colour: a person, trainer or ball whose toggle bit is set is not
 * drawn; a taken hidden item or coin is (small and dim). */
static bool gbmk_drawn(const GbMk* m) {
  return !(m->gone && m->kind != GBMK_HIDDEN && m->kind != GBMK_COIN);
}

/* The marker START and the HUD answer to in block (bx,by): a switchable one (item, hidden item/coin) first, then a door, then a person. */
static int gbmk_rank(uint8_t kind) { return (kind == GBMK_ITEM || kind == GBMK_HIDDEN || kind == GBMK_COIN) ? 0 : (kind == GBMK_DOOR ? 1 : 2); }
static const GbMk* gbmk_at(const GbMkBuf* b, int bx, int by) {
  const GbMk* best = 0;
  int br = 9;
  for (uint8_t i = 0; i < b->n; i++) {
    const GbMk* m = &b->mk[i];
    if ((int)(m->sx >> 1) != bx || (int)(m->sy >> 1) != by) continue;
    const int r = 2 * gbmk_rank(m->kind) + (gbmk_drawn(m) ? 0 : 1);   /* a drawn person outranks a gone one in the same block */
    if (r < br) { best = m; br = r; }
  }
  return best;
}

/* Emblems, drawn in code: '#' outline, '+' the kind's fill, 'o' the accent, '.' clear. One drawing per kind, scaled to the 2 x 2 cells of a step. */
static const char* const k_gbmk_art_person[8] = { "..####..", ".#oooo#.", ".#oooo#.", "..####..", ".######.", "#++++++#", ".#++++#.", "..#..#.." };
static const char* const k_gbmk_art_ball[8]   = { "..####..", ".#++++#.", "#++++++#", "########", "#oooooo#", "#oooooo#", ".#oooo#.", "..####.." };
static const char* const k_gbmk_art_hidden[8] = { "...##...", "..#++#..", ".#++++#.", "#++oo++#", "#++oo++#", ".#++++#.", "..#++#..", "...##..." };
static const char* const k_gbmk_art_taken[8]  = { "........", "...##...", "..#++#..", ".#++++#.", ".#++++#.", "..#++#..", "...##...", "........" };
static const char* const k_gbmk_art_door[8]   = { ".######.", "#++++++#", "#++++++#", "#++++o+#", "#++++++#", "#++++++#", "#++++++#", "########" };
#define GBMK_EDGE   RGB15(2, 2, 5)
#define GBMK_ACCENT RGB15(31, 31, 31)

/* B555-UI r3: a pixel rectangle of map text, an OPAQUE box: an emblem pixel inside it is never drawn, whatever lies under it (the
 * glyphs and their white ground stay whole, so the name and the hint read cleanly). The part of an emblem outside the box still
 * shows (an emblem is two cells high at 1:1, the box one). At a zoom where an emblem is one cell high it may sit wholly under
 * the text and is then not seen; that is accepted. */
typedef struct { int x0, y0, x1, y1; } GbMkTxt;

static bool gbmk_in_text(const GbMkTxt* t, int nt, int x, int y) {
  for (int i = 0; i < nt; i++)
    if (x >= t[i].x0 && x < t[i].x1 && y >= t[i].y0 && y < t[i].y1) return true;
  return false;
}

static void gbmk_emblem(const char* const art[8], COLOR fill, int x0, int y0, int x1, int y1, const GbMkTxt* t, int nt) {
  int w = x1 - x0, h = y1 - y0;
  if (w <= 0 || h <= 0) return;
  for (int y = 0; y < h; y++) {
    const char* row = art[y * 8 / h];
    for (int x = 0; x < w; x++) {
      char c = row[x * 8 / w];
      if (c == '.' || gbmk_in_text(t, nt, x0 + x, y0 + y)) continue;
      m3_plot(x0 + x, y0 + y, c == '#' ? GBMK_EDGE : (c == '+' ? fill : GBMK_ACCENT));
    }
  }
}

/* Draws the visible markers on the framebuffer after the shell flush (like the cursor frames). A person, trainer or ball whose
 * toggle bit is set is NOT drawn (the hide rule); a taken hidden item is drawn small and dim, a clear one bright. A marker that
 * would sit under the HUD text is skipped while the text is up. */
static void gbmk_draw(const GbMapState* st, const GbMkBuf* b) {
  int hcols = 0;
  for (int i = 0; st->hud_a[i]; i++) hcols = i + 1;
  for (int i = 0; st->hud_b[i]; i++) if (i + 1 > hcols) hcols = i + 1;
  /* B555-UI r2: the place name (row 0), the hint (bottom row) and the zoom label are opaque text boxes: no emblem pixel is drawn inside them. */
  GbMkTxt txt[5]; int nt = 0;
  gbscr_cell_rect(0, 0, gbscr_text_cols(PDNA_GEN1, st->pl), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  gbscr_cell_rect(0, GBSCR_ROWS - 1, gbscr_text_cols(PDNA_GEN1, PDNA_GBMAP_HINT), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  if (!st->placing || st->zlv > 0) {
    gbscr_cell_rect(GBMAP_ZOOM_HINT_COL, GBSCR_ROWS - 1, gbscr_text_cols(PDNA_GEN1, gbmap_zoom_label(st)), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  }
  if (st->seam_note) {   /* B558-F6: the two note rows (GBSCR_ROWS - 3, - 2) stay whole too */
    gbscr_cell_rect(0, GBSCR_ROWS - 3, gbscr_text_cols(PDNA_GEN1, PDNA_GBMAP_SEAM_L1), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
    gbscr_cell_rect(0, GBSCR_ROWS - 2, gbscr_text_cols(PDNA_GEN1, PDNA_GBMAP_SEAM_L2), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  }
  for (uint8_t i = 0; i < b->n; i++) {
    const GbMk* m = &b->mk[i];
    if (!gbmk_drawn(m)) continue;   /* the hide rule */
    /* P472-Z1-B: a step is cs/2 cells (2, 1 or half a cell); an emblem is one step wide down to a one-cell floor, and at 1/4 the
     * 2 x 2 steps of a block merge into the block's one cell, showing the highest-ranked marker (gbmk_at's rule). */
    const int cs = 4 >> st->zlv, msz = cs >> 1 ? cs >> 1 : 1;
    if (st->zlv == 2 && gbmk_at(b, m->sx >> 1, m->sy >> 1) != m) continue;
    int cx = ((int)m->sx - 2 * st->vbx) * cs / 2, cy = ((int)m->sy - 2 * st->vby) * cs / 2;
    if (cx < 0 || cy < 0 || cx + msz > GBSCR_COLS || cy + msz > GBSCR_ROWS) continue;
    if (hcols > 0 && cy < st->hud_row + 2 && cy + msz > st->hud_row && cx < hcols) continue;
    int x0, y0, x1, y1;
    gbscr_cell_rect(cx, cy, msz, msz, &x0, &y0, &x1, &y1);
    switch (m->kind) {
      case GBMK_PERSON:  gbmk_emblem(k_gbmk_art_person, RGB15(6, 12, 31), x0, y0, x1, y1, txt, nt); break;
      case GBMK_TRAINER: gbmk_emblem(k_gbmk_art_person, RGB15(31, 6, 4), x0, y0, x1, y1, txt, nt); break;
      case GBMK_ITEM:    gbmk_emblem(k_gbmk_art_ball, RGB15(31, 5, 5), x0, y0, x1, y1, txt, nt); break;
      case GBMK_DOOR:    gbmk_emblem(k_gbmk_art_door, RGB15(3, 22, 8), x0, y0, x1, y1, txt, nt); break;
      default:           gbmk_emblem(m->gone ? k_gbmk_art_taken : k_gbmk_art_hidden,
                                     m->gone ? RGB15(16, 11, 18) : (m->kind == GBMK_COIN ? RGB15(31, 18, 2) : RGB15(31, 27, 3)),
                                     x0, y0, x1, y1, txt, nt); break;
    }
  }
}

/* ------------------------------------------------------------- M3 write -- */
/* ALL FIVE fields the boot path actually consumes, not just the two the design
 * doc's table originally named (map-gen1 review D1, Pre-report self-audit item
 * 3): wCurrentTileBlockMapViewPointer, wXCoord, wYCoord, wXBlockCoord,
 * wYBlockCoord. LoadCurrentMapView RENDERS from the view pointer, not from the
 * coord pair -- a write that only sets the coords moves the player LOGICALLY
 * without moving the map (the failing boot trace this fix is for).
 *
 * The pointer is DERIVED (gb1warp_viewptr(), gb1_warp.h) and validated BEFORE
 * the first byte of this write lands: an underivable pointer writes NOTHING at
 * all, never a partial position (same fail-closed contract gb1warp_check()
 * itself already carries one level up). XBLOCK/YBLOCK are always written 0 --
 * gb1warp_coord() always returns an EVEN coordinate (block*2), so X&1/Y&1 are
 * always 0 for a block-aligned teleport destination; nothing here needs to
 * re-derive them from the coord pair the way the game's own dungeon-tileset
 * transition code does.
 *
 * Every write goes through gbs_write_field, the SAME structural+reparse+verify
 * gate every other GB field edit in this codebase uses (gb_clock.c/
 * gb_trainer.c/gb_bag.c/...) -- this module adds no new write mechanism, only
 * new callers of the existing one. Returns the first non-OK status if any
 * write refuses (fail-fast, matching gbs_write_field's own per-call verify
 * contract); the caller must treat any non-GBS_OK as "the session's own image
 * may hold a half-edit now" and gb_rollback() before doing anything else with
 * it (map-gen1 review D5) -- NOT just skip gb_persist().
 *
 * SIXTH field, map-gen1 R-A: wDestinationWarpID ($D42F Red / $D42E Yellow,
 * save offset 0x26DB) is written LAST, as 0xFF -- the game's own "no warp
 * pending" sentinel. engine/overworld/tilesets.asm:38-53 skips the
 * hPreviousTileset guard on any DungeonTilesets map (every GYM/CAVERN/
 * FOREST/MANSION/FACILITY/CEMETERY/LOBBY/LAB/GATE/SHIP/MUSEUM) and, if this
 * byte != 0xFF, LoadDestinationWarpPosition overwrites the view pointer/Y/X
 * this function just wrote from the map's OWN warp_to table on next load --
 * silently undoing the teleport on every dungeon-tileset interior. 0xFF is
 * truthful here, not a workaround: after a teleport no warp IS pending, the
 * player is simply standing somewhere. Writing it makes that overwrite
 * structurally unreachable on every tileset, not empirically unobserved on
 * one map (R-A). */
static GbsStatus gbmap_write_pos(GbSession* s, uint16_t width, int16_t bx, int16_t by) {
  uint16_t vp;
  if (!gb1warp_viewptr(width, bx, by, &vp)) return GBS_ERR_ARG;   /* nothing written yet */

  uint32_t vpoff = gbf_off(GBF_G_RED, GBF_POS_VIEWPTR);
  uint32_t xoff  = gbf_off(GBF_G_RED, GBF_POS_X);
  uint32_t yoff  = gbf_off(GBF_G_RED, GBF_POS_Y);
  uint32_t xbk   = gbf_off(GBF_G_RED, GBF_POS_XBLOCK);
  uint32_t ybk   = gbf_off(GBF_G_RED, GBF_POS_YBLOCK);
  uint32_t dwoff = gbf_off(GBF_G_RED, GBF_DEST_WARP_ID);
  if (!vpoff || !xoff || !yoff || !xbk || !ybk || !dwoff) return GBS_ERR_ARG;

  uint8_t vpbuf[2] = { (uint8_t)(vp & 0xFF), (uint8_t)(vp >> 8) };   /* LE, matching
                                                                       * SRAM's own
                                                                       * lo/hi layout */
  uint8_t xcoord = gb1warp_coord(bx), ycoord = gb1warp_coord(by), zero = 0;
  uint8_t no_warp_pending = 0xFF;

  GbsStatus st = gbs_write_field(s, vpoff, vpbuf, sizeof vpbuf);
  if (st != GBS_OK) return st;
  st = gbs_write_field(s, yoff, &ycoord, 1);
  if (st != GBS_OK) return st;
  st = gbs_write_field(s, xoff, &xcoord, 1);
  if (st != GBS_OK) return st;
  st = gbs_write_field(s, ybk, &zero, 1);
  if (st != GBS_OK) return st;
  st = gbs_write_field(s, xbk, &zero, 1);
  if (st != GBS_OK) return st;
  st = gbs_write_field(s, dwoff, &no_warp_pending, 1);
  if (st != GBS_OK) return st;
  return gbs_finish(s);
}

/* map-gen1 review D3: the undo restores the exact 6 BYTES a snapshot took before
 * the forward write above touched anything (viewptr lo/hi, Y, X, YBLOCK, XBLOCK --
 * contiguous at GBF_POS_VIEWPTR's own offset through GBF_POS_XBLOCK's, in both Red
 * and Yellow), never a re-derived XBLOCK/YBLOCK pair -- re-deriving from a starting
 * coordinate that happened to be ODD (an ordinary state) would write a position
 * that boots fine and desyncs the very next step, permanently.
 *
 * R-A adds a SEVENTH restored byte, wDestinationWarpID (0x26DB) -- it is NOT
 * contiguous with the 0x260b..0x2610 run above (0x26DB sits 0xCB bytes past
 * 0x2610), so this is a genuinely SECOND snapshot read and a second restore
 * write, not a widened single run. Undoing a teleport restores whatever warp
 * state the player was actually in before the edit (usually already 0xFF on
 * an ordinary non-warp-pending boot, but never assumed -- read back
 * verbatim like every other byte here). */
static GbsStatus gbmap_restore_pos(GbSession* s, const uint8_t snap[6], uint8_t warp_snap) {
  uint32_t off = gbf_off(GBF_G_RED, GBF_POS_VIEWPTR);
  uint32_t dwoff = gbf_off(GBF_G_RED, GBF_DEST_WARP_ID);
  if (!off || !dwoff) return GBS_ERR_ARG;
  GbsStatus st = gbs_write_field(s, off, snap, 6);
  if (st != GBS_OK) return st;
  st = gbs_write_field(s, dwoff, &warp_snap, 1);
  if (st != GBS_OK) return st;
  return gbs_finish(s);
}

/* P472-M1: what the view hands back when A confirmed a place target. The confirm dialog and
 * the write run in the caller, after the view's frame (and the shell) are gone. P472-B1: `map_id`
 * is the map the cursor stood on (it may be a neighbour reached over a seam), `save_map` the map
 * the save holds; the size is the cursor's map's own. */
typedef struct {
  bool     want;
  uint8_t  map_id, save_map;
  uint16_t width, height;
  int      bx, by;
  bool     not_walkable;
  /* P472-B1-B: the view's other ways out. `lists` = START opened the map lists; `act` = a marker switch the view could not run
   * itself (it draws through the Mode-3 UI, so it runs after the shell is gone): flip flag `flag` of region `fs`, or the read-only
   * deny. The rmap/rbx/rby triple is both ways: the view reports where its cursor stood, and is handed it back to resume there. */
  bool     lists;
  uint8_t  act, fs;
  uint16_t flag;
  bool     rvalid;
  uint8_t  rmap;
  int      rbx, rby;
  bool     open_panel;   /* P472-PN1 (in): the info page's START: open the panel over the view at once */
  bool     seen;         /* P472-PN1 (in/out): the lists have been opened this visit (the filters keep their state) */
  bool     ro_rom;       /* B542a (out): the view opened view-only because the ROM is another Gen-1 game */
} Gb1Pick;
enum { GB1ACT_NONE = 0, GB1ACT_FLIP, GB1ACT_DENY };

/* P472-B1 (S0-MOVE): file-local strings the shared layout does not hold. */
static const char k_gbm_lastmap_l1[] = "Leaving by the door may glitch; place again from here.";   /* S0-MOVE: a warn body, 2 x 184 px */
static const char k_gbm_cantwrite_t[] = "READ-ONLY";                                              /* S0-MOVE */
/* P472-B1-B (S0-MOVE): the cursor's cell lines, at most 20 glyphs each (the canvas is 20 cells wide). */
static const char k_gbm_hud_person[]  = "Person";                /* S0-MOVE */
static const char k_gbm_hud_trainer[] = "Trainer %u-%u";         /* S0-MOVE: class - set */
static const char k_gbm_hud_item[]    = "ITEM-%u";               /* S0-MOVE: an id outside the name table */
static const char k_gbm_hud_hidden[]  = "Hidden %s";             /* S0-MOVE: Hidden + the item's name */
static const char k_gbm_hud_coins[]   = "Hidden coins";          /* S0-MOVE */
static const char k_gbm_hud_door[]    = "Door to map %u";        /* S0-MOVE */
static const char k_gbm_hud_exit[]    = "Door out";              /* S0-MOVE: the destination is the map you came from */
static const char k_gbm_hud_here[]    = "Here. START: remove";   /* S0-MOVE */
static const char k_gbm_hud_gone[]    = "Gone. START: restore";  /* S0-MOVE */
static const char k_gbm_hud_taken[]   = "Taken. START:restore";  /* S0-MOVE: a hidden item/coin that was picked up */
static const char k_gbm_hud_open[]    = "Here. START: take";     /* S0-MOVE: a hidden item still there */
static const char k_gbm_hud_go[]      = "START: go there";       /* S0-MOVE */
static const char k_gbm_hud_vo_here[] = "Here";                  /* S0-MOVE: P472-W5A, a view-only visit offers no START switch */
static const char k_gbm_hud_vo_gone[] = "Gone";                  /* S0-MOVE */
static const char k_gbm_flip_log[]    = "gbmap1: marker flip region %u flag %u -> %s";   /* S0-MOVE */
static const char k_gbm_save_t[]      = "Save data changes?";    /* S0-MOVE */
static const char k_gbm_save_l[]      = "Edits write immediately."; /* S0-MOVE */
static const char k_gbm_edit_t[]      = "EDIT REFUSED";          /* S0-MOVE */
static const char k_gbm_nothing_l2[] = "Nothing was changed.";                                    /* S0-MOVE */
static const char k_gbm_noread_l1[] = "Could not read the save.";                                 /* S0-MOVE */
static const char k_gbm_nobuild_l1[] = "Could not build that map.";                                  /* S0-MOVE */
static const char k_gbm_nowrite_l1[] = "Could not start the write.";                                 /* S0-MOVE */
static const char k_gbm_line_fmt[] = "Block (%d,%d)";                                             /* S0-MOVE: the in-map confirm line */

/* Append `add` to the NUL-terminated `dst` (capacity `cap`), clipped. */
static void gbm_cat(char* dst, int cap, const char* add) {
  int n = 0;
  while (dst[n] && n < cap - 1) n++;
  for (int i = 0; add[i] && n < cap - 1; i++) dst[n++] = add[i];
  dst[n] = 0;
}

/* P472-B1 (Q4/Q5): the save-state warnings, one PLACE ANYWAY? confirm per set bit (Gen 1 has the
 * surf and Safari bits only). false = the user said no, or the save could not be read; nothing is
 * written before every answer is in. */
static bool gbmap_warn_state(GbSession* s) {
  uint8_t mask = 0;
  if (gbrisky_state(s, &mask) != GBS_OK) {
    snd_deny();
    s_msg("MAP", UI_WARN, k_gbm_noread_l1, k_gbm_nothing_l2);
    return false;
  }
  if ((mask & GBRISK_ST_SURF) && !app_confirm(PDNA_GBRISK_TITLE, PDNA_GBRISK_SURF)) return false;
  if ((mask & GBRISK_ST_SAFARI) && !app_confirm(PDNA_GBRISK_TITLE, PDNA_GBRISK_SAFARI)) return false;
  return true;
}

/* P472-B1 (Q7): a target the road table does not know, or does not join to the save's own map,
 * is ALLOWED: it warns and asks. Cross-map only (an in-map target is the save's own map). */
static bool gbmap_warn_noroad(const Gb1Pick* p) {
  GbRiskMap rm;
  bool known = gbrisky_map(GBF_G_RED, 0, p->map_id, &rm);
  if (known && gbrisky_joined(GBF_G_RED, 0, p->save_map, 0, p->map_id)) return true;
  char body[64];
  body[0] = 0;
  gbm_cat(body, (int)sizeof body, PDNA_GBMAP_NOROAD_L1);
  gbm_cat(body, (int)sizeof body, " ");
  gbm_cat(body, (int)sizeof body, PDNA_GBMAP_NOROAD_L2);
  return app_confirm(PDNA_GBRISK_TITLE, body);
}

/* The confirm line: where, then the suffixes (not walkable, story may skip, bike road). */
static void gbmap_confirm_line(char* l1, int cap, const Gb1Pick* p, bool cross) {
  if (cross) siprintf(l1, PDNA_GBMAP_XLINE_FMT, 0u, (unsigned)p->map_id, p->bx, p->by);
  else       siprintf(l1, k_gbm_line_fmt, p->bx, p->by);
  if (p->not_walkable) gbm_cat(l1, cap, PDNA_GBMAP_NOT_WALKABLE);
  GbRiskMap rm;
  if (gbrisky_map(GBF_G_RED, 0, p->map_id, &rm) && rm.cls == GBRISK_WARN)
    gbm_cat(l1, cap, rm.reason == GBRISK_R_BIKE_ROAD ? PDNA_GBMAP_WARN_BIKE : PDNA_GBMAP_WARN_STORY);
}

/* The undo offer after PLACED, in-map: restores the exact snapshot bytes (D3/R-A). */
static void gbmap_undo_in(GbSession* s, const uint8_t snap[6], uint8_t warp_snap) {
  if (!app_confirm(PDNA_GBMAP_UNDO_TITLE, 0)) return;
  GbsStatus ust = gbmap_restore_pos(s, snap, warp_snap);
  if (ust != GBS_OK) {
    gb_rollback();   /* same D5 posture as the write-refused path */
    s_msg("REFUSED", UI_WARN, gbs_status_text(ust), 0);
    return;
  }
  if (!gb_hold_commit("gb1 teleport undo")) return;
  s_msg("RESTORED", UI_OK, PDNA_GBMAP_RESTORED_L1, PDNA_GBMAP_RESTORED_L2);
}

/* In-map place (the target is on the save's own map): snapshot, one verified write, commit, undo. */
static bool gbmap_place_in(GbSession* s, const Gb1Pick* p) {
  /* The snapshot this visit ever takes -- the raw 6 contiguous bytes (map-gen1
   * review D3) PLUS the R-A warp-pending byte at its own, non-contiguous
   * offset -- both taken BEFORE the first write. A failed snapshot read still
   * lets the placement proceed (the forward write's own checksummed re-verify
   * is self-contained), it just means no undo can be offered afterward. */
  uint8_t snap[6];
  uint32_t snap_off = gbf_off(GBF_G_RED, GBF_POS_VIEWPTR);
  uint8_t warp_snap = 0;
  uint32_t warp_snap_off = gbf_off(GBF_G_RED, GBF_DEST_WARP_ID);
  bool have_snap = snap_off && gbs_read_field(s, snap_off, snap, sizeof snap) == GBS_OK &&
                   warp_snap_off && gbs_read_field(s, warp_snap_off, &warp_snap, 1) == GBS_OK;

  GbsStatus wst = gbmap_write_pos(s, p->width, (int16_t)p->bx, (int16_t)p->by);
  if (wst != GBS_OK) {
    gb_rollback();   /* map-gen1 review D5: a Gen-1 field write re-checksums and
                       * re-verifies the image on EVERY call, so a failure partway
                       * through this batch can leave a VALID half-edit resident --
                       * discard it, don't let a later edit's gb_persist() flush it */
    s_msg("WRITE REFUSED", UI_WARN, gbs_status_text(wst), k_gbm_nothing_l2);
    return false;
  }
  if (!gb_hold_commit("gb1 teleport")) return false;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, PDNA_GBMAP_PLACED_L1, PDNA_GBMAP_PLACED_L2);
  if (have_snap) gbmap_undo_in(s, snap, warp_snap);   /* undo offer gated on having the snapshot (D3) */
  return true;
}

/* P472-B1: everything the cross-map build needs, in ONE arena-tail borrow (never a static, never
 * the stack): the ROM tables, the reader scratch, the save's old sprite state, the build and its
 * snapshot. The apply reads the build, so the borrow is held from the build to the end of the
 * place and released by the one wrapper below. */
typedef struct {
  RomGbMap1   g;
  RomGbMap1X  x;
  Gb1XBuild   build;
  Gb1XSnap    snap;
  uint8_t     old_sprites[GB1X_SPR_LEN];
  uint8_t     scratch[ROM_GBMAP_SCRATCH_MIN];
} Gb1XMem;
_Static_assert(sizeof(Gb1XMem) <= GB12_ARENA_TAIL_SLACK, "the cross-map build must fit the arena tail slack");

/* Open the ROM and run gb1xwarp_build for the pick into m->build. noinline: its FIL is gone
 * before the dialogs. Returns a GB1XW_* code (GB1XW_ARG when the save, the ROM or its tables
 * cannot be read). */
static int __attribute__((noinline)) gbmap_xbuild(GbSession* s, const Gb1Pick* p, Gb1XMem* m, Gbj1Visit* vc) {
  uint32_t spr_off = gbf_off(GBF_G_RED, GBF_G1_SPRITE_STATE);
  uint32_t map_off = gbf_off(GBF_G_RED, GBF_MAP_ID);
  uint8_t old_map = 0;
  if (!spr_off || !map_off || gbs_read_field(s, spr_off, m->old_sprites, sizeof m->old_sprites) != GBS_OK ||
      gbs_read_field(s, map_off, &old_map, 1) != GBS_OK) return GB1XW_ARG;
  memset(&m->g, 0, sizeof m->g);
  memset(&m->x, 0, sizeof m->x);
  int rc = GB1XW_ARG;
  GbmapRom rom; uint32_t romsz = 0;
  int cls = gbmap_rom_open(&rom, s, &romsz);
  if (cls == GB1RC_OK) {   /* RO and WRONG refuse the warp like a failed open: a warp is a save write */
    if (gbj1_visit_open(vc, rom.fused, &m->g, &m->x, 0, gbmap_rom_read, &rom, romsz, m->scratch, sizeof m->scratch) && m->x.ok)
      rc = gb1xwarp_build(&m->g, &m->x, p->map_id, (int16_t)p->bx, (int16_t)p->by, m->old_sprites, old_map, &m->build);
  }
  gbmap_rom_close(&rom);   /* the build is done: it was the last ROM read (also closes a refused SD file) */
  return rc;
}

/* The undo offer after a cross-map PLACED: gb1xwarp_restore puts the snapshot back byte for byte. */
static void gbmap_undo_cross(GbSession* s, const Gb1XSnap* snap) {
  if (!snap->valid) return;                       /* no snapshot, no undo */
  if (!app_confirm(PDNA_GBMAP_UNDO_TITLE, 0)) return;
  GbsStatus ust = gb1xwarp_restore(s, snap);
  if (ust != GBS_OK) {
    gb_rollback();
    s_msg("REFUSED", UI_WARN, gbs_status_text(ust), 0);
    return;
  }
  if (!gb_hold_commit("gb1 teleport undo")) return;
  s_msg("RESTORED", UI_OK, PDNA_GBMAP_RESTORED_L1, PDNA_GBMAP_RESTORED_L2);
}

/* Cross-map place, with the arena tail already lent as `m`: build, the LASTMAP warning, the
 * confirm, ONE gb1xwarp_apply, commit, undo offer. Nothing is written before every answer is in. */
static bool gbmap_place_cross_run(GbSession* s, const Gb1Pick* p, Gb1XMem* m, Gbj1Visit* vc) {
  int rc = gbmap_xbuild(s, p, m, vc);
  if (rc != GB1XW_OK) {
    snd_deny();
    if (rc == GB1XW_OUT_OF_BOUNDS) s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    else s_msg("MAP", UI_WARN, k_gbm_nobuild_l1, k_gbm_nothing_l2);
    return false;
  }
  /* An indoor target with no door map in the ROM: a warning, never a refusal. */
  if ((m->build.flags & GB1X_FLAG_LASTMAP_UNKNOWN) && !app_confirm(PDNA_GBRISK_TITLE, k_gbm_lastmap_l1)) return false;
  char l1[80];
  gbmap_confirm_line(l1, (int)sizeof l1, p, true);
  if (!app_confirm(PDNA_GBMAP_XCONFIRM_TITLE, l1)) return false;

  GbsStatus wst = GBS_OK;
  int arc = gb1xwarp_apply(s, &m->build, &m->snap, &wst);
  if (arc != GB1XW_OK) {
    gb_rollback();   /* a refused write may leave a VALID half-edit resident: discard it, never gbs_finish/save it */
    snd_deny();
    s_msg(PDNA_GBEDIT_REFUSED_TITLE, UI_WARN, arc == GB1XW_WRITE ? gbs_status_text(wst) : k_gbm_nowrite_l1, k_gbm_nothing_l2);
    return false;
  }
  if (!gb_hold_commit("gb1 teleport")) return false;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, PDNA_GBMAP_PLACED_L1, PDNA_GBMAP_PLACED_L2);
  gbmap_undo_cross(s, &m->snap);
  return true;
}

/* Lends the arena tail to gbmap_place_cross_run and gives it back on every exit. */
static bool gbmap_place_cross(GbSession* s, const Gb1Pick* p, Gbj1Visit* vc) {
  uint8_t* tail = gb12_arena_tail((uint32_t)sizeof(Gb1XMem));
  if (!tail) {
    snd_deny();
    s_msg("MAP", UI_WARN, PDNA_GBMAP_NOROOM_L1, PDNA_GBMAP_NOROOM_L2);
    return false;
  }
  const bool done = gbmap_place_cross_run(s, p, (Gb1XMem*)(void*)tail, vc);
  gb12_arena_tail_release();
  return done;
}

/* map-gen1 review D8 / P472-B1: the confirm+write+persist tail, run AFTER the shell is closed (see
 * the KEY_A handler's comment in the view). Order: the Omega gate, the bounds check, the save-state
 * warnings, the not-joined warning (cross-map), then the confirm and ONE write. A risky place
 * WARNS and asks; it never refuses (Q4/Q5/Q7). true = a place was made (a declined question or a refusal stays on the map, as Gen 3). */
static bool gbmap_do_place(GbSession* s, const Gb1Pick* p, Gbj1Visit* vc) {
  if (!s || !p) return false;
  if (!app_can_edit()) {   /* the write-site gate: Omega only, before anything is applied */
    snd_deny();
    s_msg(k_gbm_cantwrite_t, UI_WARN, app_readonly_why(), 0);
    return false;
  }
  Gb1MapBounds b = { p->map_id, p->width, p->height, true };
  Gb1Warp w = { p->map_id, (int16_t)p->bx, (int16_t)p->by };
  if (gb1warp_check(&b, &w) != GB1W_OK) {
    snd_deny();
    s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    return false;
  }
  bool cross = p->map_id != p->save_map;
  if (!gbmap_warn_state(s)) return false;
  if (cross && !gbmap_warn_noroad(p)) return false;
  if (cross) return gbmap_place_cross(s, p, vc);
  char l1[80];
  gbmap_confirm_line(l1, (int)sizeof l1, p, false);
  if (!app_confirm(PDNA_GBMAP_CONFIRM_TITLE, l1)) return false;
  return gbmap_place_in(s, p);
}

/* ------------------------------------------------------------ P472-B1-B: the cursor's cell lines */
static void gbmk_cpy(char* dst, const char* src) {
  int i = 0;
  for (; src[i] && i < GBMK_HUD_W; i++) dst[i] = src[i];
  dst[i] = 0;
}

/* Fills the two HUD lines for block (cbx,cby) (empty = nothing under the cursor) and the rows they sit on (the bottom pair,
 * or the top pair when the cursor is in the lower half). true = the text or its place changed, so the screen needs a repaint. */
static bool __attribute__((noinline)) gbmk_hud_sync(GbMapState* st, const GbMkBuf* b, int cbx, int cby) {
  char a[GBMK_HUD_W + 1], c[GBMK_HUD_W + 1], t[28];
  a[0] = 0; c[0] = 0;
  const GbMk* m = gbmk_at(b, cbx, cby);
  if (m) {
    switch (m->kind) {
      case GBMK_PERSON:  gbmk_cpy(a, k_gbm_hud_person); break;
      case GBMK_TRAINER: siprintf(t, k_gbm_hud_trainer, (unsigned)m->arg, (unsigned)m->aux); gbmk_cpy(a, t); break;
      case GBMK_ITEM:
        if (!gb_item_label(GBIN_GEN1, m->arg, t, (int)sizeof t)) siprintf(t, k_gbm_hud_item, (unsigned)m->arg);
        gbmk_cpy(a, t); break;
      case GBMK_HIDDEN:
        if (!gb_item_label(GBIN_GEN1, m->arg, t, 16)) siprintf(t, k_gbm_hud_item, (unsigned)m->arg);
        { char u[28]; siprintf(u, k_gbm_hud_hidden, t); gbmk_cpy(a, u); }
        break;
      case GBMK_COIN:    gbmk_cpy(a, k_gbm_hud_coins); break;
      default:
        if (m->arg == 0xFFu) gbmk_cpy(a, k_gbm_hud_exit);
        else { siprintf(t, k_gbm_hud_door, (unsigned)m->arg); gbmk_cpy(a, t); }
        break;
    }
    char w[12]; w[0] = 0;
    if (m->kind == GBMK_TRAINER && m->flag != 0xFFFFu) {   /* B546: the Gen-3 HUD's own words ("!" before a story trainer) */
      siprintf(w, "%s%s", (m->flag & GBMK_FL_STORY) ? "!" : "", ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, (m->flag & GBMK_FL_BEATEN) != 0u));
    }
    if (m->kind == GBMK_DOOR) gbmk_cpy(c, k_gbm_hud_go);
    else if (m->kind == GBMK_HIDDEN || m->kind == GBMK_COIN) gbmk_cpy(c, !st->ed ? (m->gone ? k_gbm_hud_vo_gone : k_gbm_hud_vo_here) : m->gone ? k_gbm_hud_taken : k_gbm_hud_open);
    else if (m->tid != GBMK_NONE) {
      gbmk_cpy(c, !st->ed ? (m->gone ? k_gbm_hud_vo_gone : k_gbm_hud_vo_here) : m->gone ? k_gbm_hud_gone : k_gbm_hud_here);
      if (w[0]) {   /* the toggle owns line c: the word joins line a; a long id shortens to "n-m" so "beaten" always fits */
        if (strlen(a) + 1u + strlen(w) > GBMK_HUD_W) { siprintf(t, "%u-%u", (unsigned)m->arg, (unsigned)m->aux); gbmk_cpy(a, t); }
        strcat(a, " "); strcat(a, w);
      }
    } else if (w[0]) gbmk_cpy(c, w);
  }
  uint8_t row = (cby - st->vby) * (4 >> st->zlv) >= GBSCR_ROWS / 2 ? 1u : (uint8_t)(GBSCR_ROWS - 3);
  bool ch = strcmp(a, st->hud_a) != 0 || strcmp(c, st->hud_b) != 0 || row != st->hud_row;
  memcpy(st->hud_a, a, sizeof a); memcpy(st->hud_b, c, sizeof c); st->hud_row = row;
  return ch;
}

/* ------------------------------------------------------------ P472-B1-B: switching a marker from the view */
#define GB1FL_MAX 16u
typedef struct {
  bool    warned;                 /* the CAUTION showed once this visit */
  uint8_t n;
  struct { uint8_t fs; uint16_t flag; bool orig; } e[GB1FL_MAX];   /* every flag touched this visit and its value before the first switch */
} Gb1Flips;
/* B548-C: 7 regions: 4 = GBF_G1_MAP_SCRIPTS (never read here: gbmap1_fget's STATE branch comes first), 5 = the badge byte, 6 = wBeatGymFlags: the related flags of a story trainer
 * the lists panel flips arrive as panel keys of regions 5/6 (gbmap1_flips_join). gbmap1_flip's `fs > 3u` guard stays (the map's own flips are regions 0-3). */
static const GbField k_gbm_fs_field[7] = { GBF_EVENT_FLAGS_BASE, GBF_TOGGLE_OBJ_FLAGS, GBF_HIDDEN_ITEM_FLAGS, GBF_HIDDEN_COIN_FLAGS, GBF_G1_MAP_SCRIPTS, GBF_BADGES, GBF_G1_BEAT_GYM };

/* B548-C1: a logged flag's state. Region 4 (GBML1_FS_STATE, the map-script state bytes; flag = the byte index) is "the byte is
 * non-zero": a switch only moves it between 0 and the row's value, so zero-ness is the whole state. */
static bool gbmap1_fget(GbSession* s, uint8_t fs, uint16_t flag) {
  if (fs == GBML1_FS_STATE) { uint8_t b = 0; return gbfl_get_u8_in(s, GBF_G_RED, GBF_G1_MAP_SCRIPTS, flag, &b) && b != 0u; }
  return gbfl_get_in(s, GBF_G_RED, k_gbm_fs_field[fs], flag);
}

static bool gbmap1_flips_dirty(GbSession* s, const Gb1Flips* f) {
  for (uint8_t i = 0; i < f->n; i++)
    if (gbmap1_fget(s, f->e[i].fs, f->e[i].flag) != f->e[i].orig) return true;
  return false;
}

/* The same close as the lists': ONE gbs_finish for the whole visit; a refusal rolls the image back and says so; a visit whose
 * switches all undid each other writes nothing. */
static void __attribute__((noinline)) gbmap1_flips_finish(GbSession* s, bool dirty) {
  if (!dirty) return;
  if (!gb_hold_live() && !app_confirm(k_gbm_save_t, k_gbm_save_l)) { gb_rollback(); return; }
  GbsStatus st = gbs_finish(s);
  if (st != GBS_OK) {
    gb_rollback();
    snd_error();
    msg_wait(k_gbm_edit_t, UI_WARN, gbs_status_text(st), PDNA_GBFLIP_NOCHANGE_L2);
  } else {
    gb_hold_commit("map flags");
  }
}

static void __attribute__((noinline)) gbmap1_flips_commit(GbSession* s, Gb1Flips* f) {
  bool dirty = f->n && gbmap1_flips_dirty(s, f);
  f->n = 0;
  gbmap1_flips_finish(s, dirty);
}

/* P472-PN1: the panel's flips join the visit's log (a flag already logged keeps its first value). A flag log that cannot hold them
 * commits first: the image carries every flip already, so ONE finish writes them all. n < 0: the panel committed itself. */
static void gbmap1_flips_join(GbSession* s, Gb1Flips* f, const uint16_t* keys, int n) {
  if (n < 0) { f->n = 0; return; }
  for (int i = 0; i < n; i++) {
    uint8_t fs = 0; uint16_t flag = 0;
    if (!gbmaplist1_key_decode(keys[i], &fs, &flag)) continue;
    uint8_t j = 0;
    while (j < f->n && !(f->e[j].fs == fs && f->e[j].flag == flag)) j++;
    if (j < f->n) continue;
    if (f->n >= GB1FL_MAX) { f->n = 0; gbmap1_flips_finish(s, true); return; }   /* every flip is in the image: this one write holds them all */
    f->e[f->n].fs = fs; f->e[f->n].flag = flag;
    f->e[f->n].orig = !gbmap1_fget(s, fs, flag);
    f->n++;
  }
}

/* The one switch: the live session's bit through gbfl_set_in (the same call the lists use), logged so the close can tell a net
 * change from a switch and its undo. CAUTION once per visit. */
static void __attribute__((noinline)) gbmap1_flip(GbSession* s, Gb1Flips* f, uint8_t fs, uint16_t flag) {
  if (!app_can_edit()) { snd_deny(); s_msg(k_gbm_cantwrite_t, UI_WARN, app_readonly_why(), 0); return; }   /* the write-site gate */
  if (fs > 3u) return;
  uint8_t probe = 0;
  uint32_t fo = gbf_off(GBF_G_RED, k_gbm_fs_field[fs]);
  if (!fo || gbs_read_field(s, fo, &probe, 1) != GBS_OK) {
    msg_wait(k_gbm_edit_t, UI_WARN, PDNA_GBFLIP_NOSAVE_L1, PDNA_GBFLIP_NOCHANGE_L2);
    return;
  }
  if (!f->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T, UI_WARN, PDNA_GBFLIP_CAUTION_L1, PDNA_GBFLIP_CAUTION_L2); f->warned = true; }
  if (f->n >= GB1FL_MAX) gbmap1_flips_commit(s, f);
  bool was = gbfl_get_in(s, GBF_G_RED, k_gbm_fs_field[fs], flag);
  if (gbfl_set_in(s, GBF_G_RED, k_gbm_fs_field[fs], flag, !was) != GBS_OK) { gb_rollback(); f->n = 0; snd_deny(); return; }
  uint8_t i = 0;
  while (i < f->n && !(f->e[i].fs == fs && f->e[i].flag == flag)) i++;
  if (i == f->n) { f->e[i].fs = fs; f->e[i].flag = flag; f->e[i].orig = was; f->n++; }
  log_line(k_gbm_flip_log, (unsigned)fs, (unsigned)flag, was ? "clear" : "set");
}

/* Move the viewport to (nvbx,nvby), clamped to the map, and repaint when it changed.
 * Returns true when the viewport moved. */
static bool gbmap_pan_to(GbScreen* gs, GbMapState* st, uint8_t* maptiles, int nvbx, int nvby) {
  nvbx = clampi(nvbx, gbmap_vmin_x(st), gbmap_vmax_x(st));
  nvby = clampi(nvby, gbmap_vmin_y(st), gbmap_vmax_y(st));
  if (nvbx == st->vbx && nvby == st->vby) return false;
  st->vbx = nvbx; st->vby = nvby;
  gbmap_load_viewport_blocks(st);
  gbmap_paint(gs, st, maptiles);
  gbscr_mark_all_dirty(gs);
  return true;
}

/* ---------------------------------------------------------------- P472-B1: seams -- */
/* Crossing a map edge that has a connection swaps the shown map to the neighbour at the landed
 * block (pdna_map.c :1696-1745, :424-443); an edge with none stops. */
enum { GBSEAM_NONE = 0, GBSEAM_OK, GBSEAM_OFF };

/* The record index of direction `dir` (GBMAP_SEAM_*) in h->conn[], or -1 when the map has none.
 * Records are stored N,S,W,E; the mask bits are N 3, S 2, W 1, E 0. */
static int gbmap_conn_index(const GbMap1Header* h, int dir) {
  static const uint8_t bit[4] = { 3, 2, 1, 0 };
  int idx = 0;
  for (int d = 0; d < 4; d++) {
    if (!(h->conn_mask & (1u << bit[d]))) continue;
    if (d == dir) return idx < h->nconn ? idx : -1;
    idx++;
  }
  return -1;
}

/* One crossing: the block (sbx,sby) of the shown map steps off its `dir` edge. On GBSEAM_OK `nh` is
 * the neighbour's header and (*lbx,*lby) the landed block; GBSEAM_OFF = the connection lands off
 * the neighbour; GBSEAM_NONE = no connection (or an unreadable neighbour), the edge stops. */
static int gbmap_seam_cross(const GbMapState* st, int dir, int sbx, int sby, GbMap1Header* nh,
                            int* lbx, int* lby) {
  int i = gbmap_conn_index(&st->hdr, dir);
  uint8_t ox = 0, oy = 0;
  if (i < 0 || !rgm1_header(&st->g, st->hdr.conn[i].map_id, nh)) return GBSEAM_NONE;
  if (!gbmap_seam_land((uint8_t)dir, st->hdr.conn[i].y, st->hdr.conn[i].x, (uint8_t)(sbx * 2),
                       (uint8_t)(sby * 2), nh->width, nh->height, &ox, &oy)) return GBSEAM_OFF;
  *lbx = ox >> 1; *lby = oy >> 1;
  return GBSEAM_OK;
}

/* Show the map `nh`: load its tileset, drop every cached tile (the cache holds the OLD tileset's
 * ids), restart the viewport at its north-west corner and repaint. false leaves the old map up. */
static bool gbmap_switch_map(GbScreen* gs, GbMapState* st, uint8_t* maptiles, const GbMap1Header* nh) {
  GbMap1Tileset nts;
  if (!rgm1_tileset(&st->g, nh->tileset_id, &nts)) return false;
  st->hdr = *nh; st->ts = nts;
  gbmap_place_set(st);
  memset(st->tile_seen, 0, sizeof st->tile_seen);
  gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, st->zlv);   /* P472-Z1-B: the reduced tiles belong to the old tileset too */
  st->vbx = gbmap_vmin_x(st); st->vby = gbmap_vmin_y(st);   /* the north-west corner (centred when the map is smaller than the zoomed screen) */
  gbmap_load_viewport_blocks(st);
  gbmap_paint(gs, st, maptiles);
  gbscr_mark_all_dirty(gs);
  return true;
}

/* The direction a step off the map takes, E > W > S > N (the game's own order, pdna_map.c :1696). */
static int gbmap_dir_off(int nx, int ny, const GbMap1Header* h) {
  if (nx >= h->width)  return GBMAP_SEAM_E;
  if (nx < 0)          return GBMAP_SEAM_W;
  if (ny >= h->height) return GBMAP_SEAM_S;
  if (ny < 0)          return GBMAP_SEAM_N;
  return -1;
}

/* Step the shown map through its `dir` connection from block (sbx,sby): on GBSEAM_OK the neighbour
 * is up (viewport at its corner) and (*lbx,*lby) is the landed block. */
static int gbmap_seam_step(GbScreen* gs, GbMapState* st, uint8_t* maptiles, int dir, int sbx, int sby,
                           int* lbx, int* lby) {
  GbMap1Header nh;
  int r = gbmap_seam_cross(st, dir, sbx, sby, &nh, lbx, lby);
  if (r != GBSEAM_OK) return r;
  return gbmap_switch_map(gs, st, maptiles, &nh) ? GBSEAM_OK : GBSEAM_NONE;
}

/* The two note rows ("That spot is off the next map."): painted over the map, wiped by the next key. */
static void gbmap_seam_note(GbScreen* gs) {
  gbscr_text(gs, 0, GBSCR_ROWS - 3, PDNA_GBMAP_SEAM_L1);
  gbscr_text(gs, 0, GBSCR_ROWS - 2, PDNA_GBMAP_SEAM_L2);
  gbscr_mark_all_dirty(gs);
}

/* P472-Z1-B: the viewport origin's range at the current level: it never scrolls past the map's far edge. */

/* P472-Z1-B: move to zoom `level` (0..GBMAP_ZMAX): the viewport centres on the cursor block (cbx,cby), the block ids reload at
 * the new size, the zoom-tile cache restarts under the new level (its key) and the shell's tile pointer follows: the 1:1
 * cache at level 0, the reduced tiles above it. gb_scale_mode is not touched. */
static void gbmap_set_level(GbScreen* gs, GbMapState* st, uint8_t* maptiles, int level, int cbx, int cby) {
  level = clampi(level, 0, GBMAP_ZMAX);
  st->zlv = (uint8_t)level;
  st->bw = VBW << level;
  st->bh = level == 0 ? VBH : (level == 1 ? 9 : 18);
  st->vbx = clampi(cbx - st->bw / 2, gbmap_vmin_x(st), gbmap_vmax_x(st));
  st->vby = clampi(cby - st->bh / 2, gbmap_vmin_y(st), gbmap_vmax_y(st));
  if (level > 0) {
    gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, (uint8_t)level);
    gs->cache.maptiles = st->zc.tiles;
    gs->cache.maptiles_n = (uint16_t)GBMZ_MAX_TILES;
  } else {
    gs->cache.maptiles = maptiles;
    gs->cache.maptiles_n = MAPTILE_CACHE_TILES;
  }
  gbmap_load_viewport_blocks(st);
  gbmap_paint(gs, st, maptiles);
  gbscr_mark_all_dirty(gs);
}

/* P472-M1/Z1-B: L/R climb Gen 3's ladder  stretched <-> 1:1 <-> 1/2 <-> 1/4  (R in, L out); at either end the key is refused.
 * The shell's scale toggle is used ONLY between stretched and 1:1; the zoomed-out levels are screen-local. */
static void gbmap_zoom(GbScreen* gs, GbMapState* st, uint8_t* maptiles, bool zoom_in, int cbx, int cby) {
  if (zoom_in) {
    if (st->zlv > 0) { gbmap_set_level(gs, st, maptiles, st->zlv - 1, cbx, cby); snd_tab(); return; }
    if (gb_scale_mode != 0) { snd_deny(); return; }   /* already at the near end: stretched */
    gbscr_toggle_scale(gs);                           /* 1:1 -> stretched */
    snd_tab();
    return;
  }
  if (gb_scale_mode != 0) { gbscr_toggle_scale(gs); snd_tab(); return; }   /* stretched -> 1:1 */
  if (st->zlv >= GBMAP_ZMAX) { snd_deny(); return; }                       /* the far end */
  gbmap_set_level(gs, st, maptiles, st->zlv + 1, cbx, cby);
  snd_tab();
}

/* P472-M1: SEL, the home/away jump of pdna_map.c (:1996-2021). `home` is where the player is (the
 * view origin that centres it, or the player's own block while placing); `away` is wherever the
 * view/cursor was last left. The first press (view away from home) remembers where it was and goes
 * home; the next press goes back. At home with nothing remembered it is refused. */
typedef struct {
  int home_x, home_y, away_x, away_y;
  bool at_home, have_away;
  uint8_t home_map, away_map;   /* P472-B1: the maps those spots are on                              */
  uint8_t cur_map, to_map;      /* the caller keeps cur_map = the shown map; the jump answers to_map */
} GbJump;
static bool gbjump_next(GbJump* j, int cx, int cy, int* tx, int* ty) {
  if (j->at_home) {
    if (!j->have_away) { snd_deny(); return false; }
    *tx = j->away_x; *ty = j->away_y; j->to_map = j->away_map;
  } else {
    j->have_away = true;
    *tx = j->home_x; *ty = j->home_y; j->to_map = j->home_map;
  }
  j->away_x = cx; j->away_y = cy; j->away_map = j->cur_map;
  j->at_home = !j->at_home;
  snd_tab();
  return true;
}

/* P472-Z1-C: L at the 1/4 level climbs to the region rung (Gen 3's ladder, pdna_map.c ZL): the Town Map. True when this press is
 * that climb. The zoom ladder's own refusal at the far end stays for every other level and for the stretched view. */
static bool gbmap_at_region_rung(const GbMapState* st) {
  return gb_scale_mode == 0 && st->zlv >= GBMAP_ZMAX && gbrgn_next_level(st->zlv, false) == GBRGN_LEVEL_REGION;
}

/* P472-Z1-C: the region view. It borrows the zoom cache's bytes (the shell's tile source) and gives them back reset: the 1/4 level
 * repaints on return. A pick switches the view to that map (PLACE stays, as Gen 3): the cursor lands on its middle block. Browsing only, nothing is written. */
static void __attribute__((noinline)) gbmap_region_view(GbScreen* gs, GbMapState* st, uint8_t* maptiles, GbJump* cj,
                                                          const char* const legend[4], int* cbx, int* cby) {
  GbRgnPick pk; memset(&pk, 0, sizeof pk);
  int r = gbregion_run(gs, 1, &st->tn, st->g.read, st->g.ctx, st->g.size, 0, st->hdr.map_id, 0, st->zc.tiles, &pk);
  gbscr_set_legend(gs, legend);
  if (r == GBRGN_FAIL) { snd_deny(); }
  else if (r == GBRGN_JUMP) {
    GbMap1Header nh;
    if (pk.a == st->hdr.map_id || (rgm1_header(&st->g, pk.a, &nh) && gbmap_switch_map(gs, st, maptiles, &nh))) {
      *cbx = st->hdr.width / 2; *cby = st->hdr.height / 2;
      cj->cur_map = st->hdr.map_id;
      cj->at_home = (cj->cur_map == cj->home_map && *cbx == cj->home_x && *cby == cj->home_y);
    } else snd_deny();
  } else snd_back();
  gbmap_set_level(gs, st, maptiles, GBMAP_ZMAX, *cbx, *cby);   /* resets the zoom cache the region view used and repaints */
  gbscr_mark_all_dirty(gs);
}

/* Pan just enough to keep the block (cx,cy) inside the viewport. */
static void gbmap_follow(GbScreen* gs, GbMapState* st, uint8_t* maptiles, int cx, int cy) {
  int nvbx = st->vbx, nvby = st->vby;
  if (cx < st->vbx)             nvbx = cx;
  else if (cx >= st->vbx + st->bw) nvbx = cx - st->bw + 1;
  if (cy < st->vby)             nvby = cy;
  else if (cy >= st->vby + st->bh) nvby = cy - st->bh + 1;
  (void)gbmap_pan_to(gs, st, maptiles, nvbx, nvby);
}

/* SEL, when the spot it answers is on another map (a seam was crossed): bring that map up first.
 * false = it could not be read; the caller drops the jump. */
static bool gbmap_jump_map(GbScreen* gs, GbMapState* st, uint8_t* maptiles, GbJump* j) {
  if (j->to_map == st->hdr.map_id) return true;
  GbMap1Header nh;
  if (!rgm1_header(&st->g, j->to_map, &nh) || !gbmap_switch_map(gs, st, maptiles, &nh)) {
    j->at_home = !j->at_home;   /* undo gbjump_next's flip */
    snd_deny();
    return false;
  }
  j->cur_map = j->to_map;
  return true;
}

/* P472-Z1-B: the cursor's next block along one axis: `step` blocks, but a step that would leave [0, n) from inside lands on the
 * edge block instead; from the edge block itself a step goes one block off, which the seam code answers. */
static int gbmap_step(int cur, int step, int n) {
  int nx = cur + step;
  if (nx >= 0 && nx < n) return nx;
  if (cur + (step < 0 ? -1 : 1) >= 0 && cur + (step < 0 ? -1 : 1) < n) return step < 0 ? 0 : n - 1;
  return cur + (step < 0 ? -1 : 1);
}

/* P472-B1: one press = one block, holding glides (pdna_map.c :1634-1639: after 10 held frames a
 * step every 2 frames). `*hold` is the frame count; a fresh press and a seam crossing both reset it,
 * or a still-held D-pad would run straight on over the seam. */
static u16 gbmap_wait(u16 mask, u16 move_mask, int* hold, bool* fresh) {
  for (;;) {
    s_vsync();
    u16 k = key_hit(mask);
    if (k) {
      *fresh = true;
      if (k & move_mask) { *hold = 0; snd_move(); }
      else if (k & KEY_B) snd_back();
      return k;
    }
    u16 down = (u16)(key_curr_state() & move_mask);
    if (down && ++*hold > 10) { *hold = 9; snd_move(); *fresh = false; return down; }
    if (!down) *hold = 0;
  }
}

/* The shell's framebuffer pixels over the map: the player's block (red), the markers, the green placing frame (the plain cursor is
 * the glove sprite, B522-F). Opaque and idempotent, so the panel redraws them after every repaint. */
static void gbmap1_overlay(const GbMapState* st, const GbMkBuf* mk, uint8_t map_id, int pbx, int pby, int cbx, int cby, bool placing) {
  const int cs = 4 >> st->zlv;   /* P472-Z1-B: cells a block spans per side */
  int rel_bx = pbx - st->vbx, rel_by = pby - st->vby;
  if (st->hdr.map_id == map_id && rel_bx >= 0 && rel_bx < st->bw && rel_by >= 0 && rel_by < st->bh) {
    int px0, py0, px1, py1;
    gbscr_cell_rect(rel_bx * cs, rel_by * cs, cs, cs, &px0, &py0, &px1, &py1);
  { int hy0; gbscr_cell_rect(0, GBSCR_ROWS - 1, 1, 1, 0, &hy0, 0, 0); if (py1 > hy0 && py0 < hy0) py1 = hy0; }   /* P472-W5D: the frame stops above the hint row (a block wholly on that row keeps its frame) */
    m3_frame(px0, py0, px1, py1, RGB15(31, 4, 4));
  }
  gbmk_draw(st, mk);   /* P472-B1-B: the markers sit under the cursor frame */
  /* B522-F: the cursor is the glove sprite (gbmap1_glove); only the green placing frame stays a block. */
  if (!placing) return;
  int crel_bx = cbx - st->vbx, crel_by = cby - st->vby;
  if (crel_bx >= 0 && crel_bx < st->bw && crel_by >= 0 && crel_by < st->bh) {
    int cx0, cy0, cx1, cy1;
    gbscr_cell_rect(crel_bx * cs, crel_by * cs, cs, cs, &cx0, &cy0, &cx1, &cy1);
  { int hy0; gbscr_cell_rect(0, GBSCR_ROWS - 1, 1, 1, 0, &hy0, 0, 0); if (cy1 > hy0 && cy0 < hy0) cy1 = hy0; }   /* P472-W5D: the frame stops above the hint row (a block wholly on that row keeps its frame) */
    m3_frame(cx0, cy0, cx1, cy1, RGB15(4, 31, 4));
  }
}

/* B522-F: the glove on the cursor block, its fingertip at the block's quarter point; orange when a DRAWN marker (person, trainer,
 * ball, hidden item, coin, door) is under it. The cursor is always inside the viewport (the move code re-pans); if not, no glove. */
static void gbmap1_glove(const GbMapState* st, const GbMkBuf* mk, int cbx, int cby) {
  const int cs = 4 >> st->zlv;
  int rx = cbx - st->vbx, ry = cby - st->vby;
  if (rx < 0 || rx >= st->bw || ry < 0 || ry >= st->bh) { gbglove_hide(); return; }
  int x0, y0, x1, y1;
  gbscr_cell_rect(rx * cs, ry * cs, cs, cs, &x0, &y0, &x1, &y1);
  const GbMk* m = gbmk_at(mk, cbx, cby);
  const bool hot = m && gbmk_drawn(m) &&
                   (m->kind == GBMK_PERSON || m->kind == GBMK_TRAINER || m->kind == GBMK_ITEM ||
                    m->kind == GBMK_HIDDEN || m->kind == GBMK_COIN || m->kind == GBMK_DOOR);
  gbglove_place(x0 + (x1 - x0) / 4, y0 + (y1 - y0) / 4, hot);
}

/* ---------------------------------------------------------------- P472-PN1: the see-through list panel
 * Gen 3's panel (pdna_map.c mlp_*) on the Game Boy map: see pdna_gbmap2.c for the shape (Mode 3, one bitmap shared with the text, so
 * the panel's wipe is a full gbscr_flush from the tile cache, the overlays, and a software darkening; ink-only text). */
typedef struct {
  GbSession*     s;
  GbScreen*      gs;
  GbMapState*    st;
  uint8_t*       maptiles;
  GbMkBuf*       mk;
  int*           cbx;                 /* the view's cursor block: the hooks move it */
  int*           cby;
  uint8_t        map_id;              /* the save's own map and block (the red frame) */
  int            pbx, pby;
  bool           wide;                /* the chooser: the whole screen darker */
} Gb1Pnl;

static Gb1Pnl* gb1p_host(void* vc) { return (Gb1Pnl*)gbmaplist1_host(vc); }

static void gb1p_frame(void* vc) { (void)vc; }   /* no sprites to keep alive on this screen */

static const char* gb1p_place(void* vc, int* x, int* y) {
  Gb1Pnl* h = gb1p_host(vc);
  *x = *h->cbx * 2; *y = *h->cby * 2;            /* steps, as the lists' own cells are */
  return h->st->pl;
}

/* -1 unreadable, 0 another map (nothing done), 1 done. load=true switches the map: that reads the ROM and paints into the shell's
 * cells only; nothing reaches the screen until the panel's erase flushes (no drawing during a transfer). */
static int gb1p_follow(void* vc, int list, int k, bool load) {
  Gb1Pnl* h = gb1p_host(vc);
  GbMapState* st = h->st;
  GbMlAim t;
  if (!gbmaplist1_target(vc, list, k, &t)) return -1;
  if (st->hdr.map_id != t.num) {
    if (!load) return 0;
    GbMap1Header nh;
    if (!rgm1_header(&st->g, t.num, &nh) || !gbmap_switch_map(h->gs, st, h->maptiles, &nh)) return -1;
    gbmk_build(h->s, st, h->mk);
  }
  *h->cbx = clampi(gbmap_block_of(t.x), 0, st->hdr.width - 1);
  *h->cby = clampi(gbmap_block_of(t.y), 0, st->hdr.height - 1);
  gbmap_follow(h->gs, st, h->maptiles, *h->cbx, *h->cby);
  gbscr_mark_all_dirty(h->gs);
  return 1;
}

static void gb1p_leave(void* vc) { (void)vc; gbglove_dialog_hide(); }   /* Mode 3 already: the first scan's progress line just draws */
static void gb1p_back(void* vc) { (void)vc; s_flush_keys(); }   /* the next erase puts the map back */
static void gb1p_widen(void* vc, bool wide) { gb1p_host(vc)->wide = wide; }

/* A modal dialog over the panel (title, up to 4 lines, the prompt): the Mode-3 UI; the next erase puts the map back. */
static bool gb1p_ask(void* vc, const char* title, const char* const* lines, int nl, bool yesno) {
  (void)vc;
  gbglove_dialog_hide();   /* B541: no glove over the dialog text; the panel's next erase puts it back */
  ui_clear();
  ui_text(8, 30, UI_TITLE, title);
  for (int i = 0; i < nl && i < 4; i++) ui_text(8, 50 + i * 12, UI_TEXT, lines[i]);
  ui_text(8, 108, UI_TEXT, ml_dlg_yes(title, yesno));
  u16 k;
  do { s_vsync(); k = key_hit(KEY_A | KEY_B); } while (!k);
  s_flush_keys();
  return yesno ? (k & KEY_A) != 0 : true;
}

/* The map under the whole screen, the overlays on it, then the panel's rectangles darker (the bar's strip too: ink only needs a
 * dark ground to read on). A flip since the last paint rebuilds the markers first (a taken ball must vanish at once). */
static void gb1p_erase(void* vc, int x, int y, int w, int hh) {
  (void)x; (void)y; (void)w; (void)hh;             /* Gen 3 only ever asks for the whole screen */
  Gb1Pnl* h = gb1p_host(vc);
  gbglove_panel(h->wide);                        /* B541: a dialog hid the glove; B567: it also stays off the panel's text */
  if (gbmaplist1_take_flipped(vc)) gbmk_build(h->s, h->st, h->mk);
  h->st->hud_a[0] = 0; h->st->hud_b[0] = 0;       /* the view's cell lines sit under the panel's own text: the panel shows none (the view re-syncs them on return) */
  gbmap_paint(h->gs, h->st, h->maptiles);
  gbscr_mark_all_dirty(h->gs);
  gbscr_flush(h->gs, 0);
  gbmap1_overlay(h->st, h->mk, h->map_id, h->pbx, h->pby, *h->cbx, *h->cby, false);
  if (h->wide) gbscr_dim_rect(0, 0, 240, 160, 3);   /* the chooser: the whole screen darker */
  else {
    /* B509-L3 A2: the panel is the 128x144 left block (16 cells x 18 lines) plus the legend strip under it; the map stays visible beside it. */
    gbscr_dim_rect(0, 0, PDNA_A2_DIM_W, PDNA_A2_DIM_H, 2);
    ui_fill_rect(0, 0, 36, PDNA_A2_DIM_H, RGB15(1, 2, 4));   /* the shell's A/B/SEL/START key labels sit left of the map: the panel's text must not land on them */
    ui_fill_rect(0, 0, 240, 16, RGB15(1, 2, 4));             /* B509-F1: the header strip solid: the view's name bar must not show under "WHOLE GAME" */
    ui_fill_rect(0, PDNA_A2_DIM_H, 240, 160 - PDNA_A2_DIM_H, RGB15(1, 2, 4));   /* the legend strip: solid, the view's own hint line must not ghost through it */
  }
  tte_set_ink(RGB15(31, 31, 31));
}

#define G1P_RGB(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))
/* The panel's colours in the bitmap: one tte ink per run (same six as Gen 3), the dot a small filled square. */
static void gb1p_put(void* vc, int cx, int cy, const char* s, int col) {
  (void)vc;
  static const u16 k_rgb[MLF_COLORS] = { G1P_RGB(31, 31, 31), G1P_RGB(12, 28, 12), G1P_RGB(31, 23, 3), G1P_RGB(31, 9, 8), G1P_RGB(8, 27, 31), G1P_RGB(20, 20, 22) };   /* white, green, amber, red, cyan, grey: the Gen 3 six */
  tte_set_ink(k_rgb[(unsigned)col < MLF_COLORS ? col : 0]);
  for (int i = 0; s[i]; i++) {
    const int x = (cx + i) * 8, y = cy * 8;
    if (s[i] == 0x7f) ui_fill_rect(x + 2, y + 2, 4, 4, k_rgb[(unsigned)col < MLF_COLORS ? col : 0]);
    else if (s[i] != ' ') { char b[2] = { s[i], 0 }; if (b[0] == '#') b[0] = '?'; tte_set_pos(x, y); tte_write(b); }
  }
}

static const MlPanelEnv k_gb1p_env = { gb1p_frame, gb1p_follow, gb1p_place, gb1p_leave, gb1p_back, gb1p_widen, gb1p_ask, gb1p_erase, gb1p_put };
enum { GB1P_STAY = 0, GB1P_FULL };

/* Opens the panel over the shown map and puts the view back in order afterwards. The panel is a 1:1 view: the zoom and the
 * stretched mode are forced off while it is up and restored after. The lists borrow everything past the marker table (the zoom
 * data is idle at 1:1 and restarts at its next level). STAY leaves the view at the row; B, "View: full screen" and a failure
 * return it to where it was opened. */
static int __attribute__((noinline)) gbmap1_panel_run(Gb1Pnl* h, bool can_edit, uint8_t* lend, uint32_t lendlen, Gb1Flips* fl, bool* seen) {
  GbMapState* st = h->st;
  GbScreen* gs = h->gs;
  const uint8_t om = st->hdr.map_id;
  const int obx = *h->cbx, oby = *h->cby;
  const uint8_t oz = st->zlv;
  const uint8_t osc = gb_scale_mode;
  if (gb_scale_mode != 0) gbscr_toggle_scale(gs);
  if (st->zlv != 0) gbmap_set_level(gs, st, h->maptiles, 0, obx, oby);
  const int ovx = st->vbx, ovy = st->vby;          /* the viewport the panel opened on (at 1:1) */
  h->wide = false;
  uint16_t nk[GB1FL_MAX];
  int nn = 0;
  int r = gbmaplist1_panel(h->s, can_edit, &st->g, &h->mk->x, om, !*seen, lend, lendlen, h, &k_gb1p_env, nk, (int)GB1FL_MAX, &nn, &fl->warned);
  *seen = true;
  gbmap1_flips_join(h->s, fl, nk, nn);
  if (r != MLP_STAY) {                           /* B, full screen, nothing to show: back to where it was opened */
    if (st->hdr.map_id != om) {
      GbMap1Header nh;
      if (rgm1_header(&st->g, om, &nh)) (void)gbmap_switch_map(gs, st, h->maptiles, &nh);
    }
    *h->cbx = obx; *h->cby = oby;
    (void)gbmap_pan_to(gs, st, h->maptiles, ovx, ovy);   /* the opening viewport, not just a pan that keeps the cursor in view */
  }
  gbmk_build(h->s, st, h->mk);
  if (oz != 0) gbmap_set_level(gs, st, h->maptiles, oz, *h->cbx, *h->cby);
  if (osc != 0 && gb_scale_mode == 0) gbscr_toggle_scale(gs);
  s_flush_keys();
  if (r == MLP_FAIL) snd_deny();
  gbmap_paint(gs, st, h->maptiles);
  gbscr_mark_all_dirty(gs);
  return r == MLP_FULL ? GB1P_FULL : GB1P_STAY;
}

static void __attribute__((noinline)) gbmap1_view(GbSession* s, bool can_edit, Gb1Pick* pick, const GbMlAim* aim, Gb1Flips* fl,
                                                   Gbj1Visit* vc) {
  if (!s || s->gen != GB_GEN1 || !pick) return;

  /* Player's current map + position -- same GBF_MAP_ID/POS_X/POS_Y offsets
   * gb_fields.c already carries for every other Gen-1 screen (Red/Yellow
   * share one SRAM block, gb_fields.c's own D() derivation, cross-checked
   * live against Red.sav/Yellow.sav by tests/host_romgbmap_test.c). */
  uint32_t moff = gbf_off(GBF_G_RED, GBF_MAP_ID);
  uint32_t xoff = gbf_off(GBF_G_RED, GBF_POS_X);
  uint32_t yoff = gbf_off(GBF_G_RED, GBF_POS_Y);
  uint8_t map_id = 0, px = 0, py = 0;
  if (!moff || gbs_read_field(s, moff, &map_id, 1) != GBS_OK ||
      !xoff || gbs_read_field(s, xoff, &px, 1) != GBS_OK ||
      !yoff || gbs_read_field(s, yoff, &py, 1) != GBS_OK) {
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, "Could not read the player's", "own position.");
    return;
  }

  uint32_t shell_need = gbscr_tail_need(PDNA_GEN1, 0, 0);
  uint32_t extra = ROM_GBMAP_SCRATCH_MIN > MAPTILE_CACHE_BYTES
                    ? ROM_GBMAP_SCRATCH_MIN : MAPTILE_CACHE_BYTES;
  /* Scratch (locate scan) and the final tile cache are used SEQUENTIALLY
   * (locate finishes fully before the first tile decode), so they SHARE the
   * same `extra` bytes rather than summing -- `extra` is sized to the
   * larger of the two needs. */
  /* P472-PN1: everything the panel needs while it is up comes first (the shell, the tile cache, the viewport's block ids, the marker
   * table), the zoom data after it. The panel forces 1:1, so the zoom data is idle then: the lists borrow everything past the marker
   * table. The request is the whole slack. */
  uint32_t ids_off = (shell_need + extra + 3u) & ~3u;                    /* GBMAP_VB_CELLS B: the viewport's block ids */
  uint32_t mk_off = (ids_off + GBMAP_VB_CELLS + 3u) & ~3u;               /* P472-B1-B: the marker table, in the same tail */
  uint32_t lend_off = mk_off + (uint32_t)sizeof(GbMkBuf);
  uint32_t zoom_off = (lend_off + 3u) & ~3u;                             /* P472-Z1-B: the zoom tiles and slots */
  uint8_t* tail = gb12_arena_tail(GB12_ARENA_TAIL_SLACK);
  uint8_t* lend = tail ? tail + lend_off : 0;
  uint32_t lendlen = GB12_ARENA_TAIL_SLACK - lend_off;

  GbScreen gs;
  const char* reason = 0;
  gbscr_loading();
  bool ok = gbscr_open(PDNA_GEN1, &gs, tail, shell_need, 0, 0, &reason);
  if (!ok) {
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, reason ? reason : PDNA_GBSCR_REASON_UNAVAILABLE, 0);
    return;
  }

  uint8_t* scratch_or_cache = tail + shell_need;   /* `extra` bytes, reused  */
  GbMkBuf* mk = (GbMkBuf*)(tail + mk_off);
  memset(mk, 0, sizeof *mk);
  mk->map = 0xFFu;                                  /* not built yet */

  GbMapState st;
  memset(&st, 0, sizeof st);
  st.ed = can_edit;
  st.block_ids = tail + ids_off;
  st.bw = VBW; st.bh = VBH; st.zlv = 0;
  gbmz_cache_reset(&st.zc, tail + zoom_off, tail + zoom_off + GBMZ_TILES_BYTES, 0);

  GbmapRom rom;
  uint32_t romsz = 0;
  int cls = gbmap_rom_open(&rom, s, &romsz);
  bool fil_open = cls != GB1RC_NONE;
  bool rom_ok = cls == GB1RC_OK || cls == GB1RC_RO;
  if (cls == GB1RC_RO) { can_edit = false; st.ed = false; pick->ro_rom = true; }   /* another Gen-1 game: view only, before any gate reads it */
  /* B568: one ROM pass for everything this screen locates: the map tables, the toggles / hidden tables (P472-B1-B, mk->x) and
   * the place names (P472-W5D, st.tn: fail-closed, the number shows). The info page before this one already kept it (vc). */
  if (rom_ok) rom_ok = gbj1_visit_open(vc, rom.fused, &st.g, &mk->x, &st.tn, gbmap_rom_read, &rom, romsz, scratch_or_cache, extra);

  bool map_ok = rom_ok && rgm1_header(&st.g, map_id, &st.hdr) &&
                rgm1_tileset(&st.g, st.hdr.tileset_id, &st.ts);

  if (fil_open) gbmap_rom_close(&rom); /* even when the open failed (m1 re-verify N4); the open's own reads are all done by now -- the
                                 * viewport/tile decode below re-opens per read via
                                 * st.g.ctx, which now dangles: reopen before use  */

  if (!map_ok) {
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, rom_ok ? "This map could not be read." :
              cls == GB1RC_WRONG ? PDNA_GBMAP2_WRONG_GAME : "Could not open the ROM.", 0);
    return;
  }

  /* Reopen the ROM for the viewport/tile reads below -- the open above
   * closed over the FIL (SD build) that is no longer valid; a fresh FIL
   * (SD) or the SAME fused slice (delta, still valid -- it is a plain
   * pointer into cartridge space, never closed) backs every read from here
   * on. Same "close after the locate pass, reopen for the decode pass"
   * shape gbscr_decode_pic_gen1() already uses one level up. `fil` (above)
   * is already closed and its lifetime is over by this point -- reused here
   * instead of a second FIL (608 B) so only one is ever live on the stack
   * (m1 review D5). */
  if (!gbmap_rom_reopen(&rom)) {
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, "Could not reopen the ROM.", 0);
    return;
  }
  st.g.read = gbmap_rom_read;
  st.g.ctx = &rom;

  mk->x_ok = mk->x.ok != 0;
  gbmap_place_set(&st);
  uint8_t* maptiles = scratch_or_cache;   /* scan scratch's job is done; reuse */
  gs.cache.maptiles = maptiles;
  gs.cache.maptiles_n = MAPTILE_CACHE_TILES;

  int block_px = gbmap_block_of(px), block_py = gbmap_block_of(py);   /* see
                                                * rom_gbmap.h's own gbmap_block_of()
                                                * doc comment for why this is ONE
                                                * halving, not two (m1 review D1). */
  st.vbx = clampi(block_px - st.bw / 2, gbmap_vmin_x(&st), gbmap_vmax_x(&st));
  st.vby = clampi(block_py - st.bh / 2, gbmap_vmin_y(&st), gbmap_vmax_y(&st));

  /* M3 state -- all local to this one screen visit (rule 6: smallest scope).
   * `want_place` freezes the cursor's target and breaks the render loop the
   * moment A confirms it; the actual dialog/write happens after gbscr_close()
   * below (see the KEY_A handler's own comment for why). */
  bool placing = false, want_place = false;
  int cur_bx = block_px, cur_by = block_py;
  GbJump cjump = { block_px, block_py, 0, 0, true, false, map_id, map_id, map_id, map_id };   /* SEL while placing: the cursor's own home/away */

  int  hold = 0;          /* P472-B1: held-D-pad frames (gbmap_wait) */
  /* P472-M1: A PLACE (only when can_edit), B BACK, SEL JUMP; L/R zoom is the hint in the body. */
  const char* const kLegendPlain[4] = { can_edit ? PDNA_GBSCR_ACT_PLACE : 0,
                                         PDNA_GBSCR_ACT_BACK, PDNA_GBSCR_ACT_JUMP, PDNA_GBSCR_ACT_LISTS };
  /* map-gen1 review D7: while placing, the D-pad moves the CURSOR, not the
   * viewport -- the zoom and jump keys are not advertised there. */
  const char* const kLegendPlacing[4] = { PDNA_GBSCR_ACT_PLACE, PDNA_GBSCR_ACT_BACK, 0, 0 };
  gbscr_set_legend(&gs, kLegendPlain);

  /* P472-B1-B: a lists jump (view-only) or a return from a switch/lists opens on the map and block the cursor stood on. */
  {
    bool have = false; uint8_t rm = map_id; int rbx = 0, rby = 0;
    if (aim && aim->set) { have = true; rm = aim->num; rbx = aim->x >> 1; rby = aim->y >> 1; }
    else if (pick->rvalid) { have = true; rm = pick->rmap; rbx = pick->rbx; rby = pick->rby; }
    if (have) {
      GbMap1Header nh;
      if (rm == st.hdr.map_id || (rgm1_header(&st.g, rm, &nh) && gbmap_switch_map(&gs, &st, maptiles, &nh))) {
        cur_bx = clampi(rbx, 0, st.hdr.width - 1); cur_by = clampi(rby, 0, st.hdr.height - 1);
        cjump.at_home = (st.hdr.map_id == map_id && cur_bx == block_px && cur_by == block_py);
        cjump.cur_map = st.hdr.map_id;
        st.vbx = clampi(cur_bx - st.bw / 2, gbmap_vmin_x(&st), gbmap_vmax_x(&st));
        st.vby = clampi(cur_by - st.bh / 2, gbmap_vmin_y(&st), gbmap_vmax_y(&st));
      }
    }
  }
  gbmap_load_viewport_blocks(&st);
  gbmk_build(s, &st, mk);
  (void)gbmk_hud_sync(&st, mk, cur_bx, cur_by);
  gbmap_paint(&gs, &st, maptiles);
  bool want_lists = false;
  bool panel_now = pick->open_panel;   /* P472-PN1 */
  gbglove_on();   /* B522-F: the glove sprite is the cursor; gbglove_off on the one exit below */
  Gb1Pnl pnl;
  memset(&pnl, 0, sizeof pnl);
  pnl.s = s; pnl.gs = &gs; pnl.st = &st; pnl.maptiles = maptiles; pnl.mk = mk; pnl.map_id = map_id;
  pnl.cbx = &cur_bx; pnl.cby = &cur_by;
  uint8_t want_act = GB1ACT_NONE, want_fs = 0; uint16_t want_flag = 0;

  for (;;) {
    gbglove_hide();   /* B522-F: first, before any dispatch or redraw: no sub-screen draws under a stale sprite */
    if (mk->map != st.hdr.map_id) gbmk_build(s, &st, mk);   /* a seam, a jump or a door changed the shown map */
    if (gbmk_hud_sync(&st, mk, cur_bx, cur_by)) { gbmap_paint(&gs, &st, maptiles); gbscr_mark_all_dirty(&gs); }
    gbscr_flush(&gs, 0);

    /* The player's frame (iff its block is in the loaded viewport), the markers and the cursor frame. */
    gbmap1_overlay(&st, mk, map_id, block_px, block_py, cur_bx, cur_by, placing);
    gbmap1_glove(&st, mk, cur_bx, cur_by);   /* B522-F: after the overlay; the panel below keeps the glove (hover frozen) */

    if (panel_now) {   /* P472-PN1: START on an empty tile, or the info page's START (open_panel) */
      panel_now = false;
      pnl.pbx = block_px; pnl.pby = block_py;
      int pr = gbmap1_panel_run(&pnl, can_edit, lend, lendlen, fl, &pick->seen);
      cjump.at_home = (st.hdr.map_id == map_id && cur_bx == block_px && cur_by == block_py);
      cjump.cur_map = st.hdr.map_id;
      if (pr == GB1P_FULL) { want_lists = true; break; }   /* the chooser's "View: full screen": close the view, the full lists open */
      (void)gbmk_hud_sync(&st, mk, cur_bx, cur_by);
      gbmap_paint(&gs, &st, maptiles);
      gbscr_mark_all_dirty(&gs);
      hold = 0;
      continue;
    }

    /* Only the D-pad sounds like movement; L/R/SEL play their own tab blip or the refusal. */
    bool fresh = true;
    u16 k = gbmap_wait(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R |
                       KEY_B | KEY_SELECT | KEY_A | KEY_START, KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT, &hold, &fresh);
    gbglove_hide();   /* B522-F: a key was taken; the dialogs and sub-screens it opens draw without the sprite */
    if (st.seam_note) {   /* the note rows sit over the map until the next key */
      st.seam_note = false;
      gbmap_paint(&gs, &st, maptiles);
      gbscr_mark_all_dirty(&gs);
    }
    cjump.cur_map = st.hdr.map_id;   /* SEL answers relative to the shown map */

    if (!placing) {
      if (k & KEY_B) break;
      /* P472-M1: L zooms out, R zooms in (pdna_map.c :1745-1800); SEL jumps home/away (:1996-2021).
       * Before this lane L/R/SEL all toggled SIZE. */
      if ((k & KEY_L) && gbmap_at_region_rung(&st)) { gbmap_region_view(&gs, &st, maptiles, &cjump, kLegendPlain, &cur_bx, &cur_by); continue; }
      if (k & (KEY_L | KEY_R)) { gbmap_zoom(&gs, &st, maptiles, (k & KEY_R) != 0, cur_bx, cur_by); continue; }

      if (k & KEY_A) {
        if (!can_edit) { snd_deny(); continue; }
        placing = true; st.placing = true;        /* the placing cursor starts where the plain one stands */
        gbmap_paint(&gs, &st, maptiles);        /* drop the L/R zoom hint */
        gbscr_set_legend(&gs, kLegendPlacing);   /* D7: zoom/jump are not advertised while placing */
        gbscr_mark_all_dirty(&gs);   /* the cursor frame is new pixels m3_frame()
                                      * draws directly on the framebuffer -- a
                                      * dirty-tile repaint is the only thing that
                                      * erases a STALE one later (m1 review's own
                                      * precedent, gb_hof's cursor comment) */
        continue;
      }
      /* P472-B1-B: START on a marker switches it (a ball or hidden item, or any toggled person) or opens the door's map; on
       * nothing it opens the lists (Gen 2's START). The switch draws dialogs, so the view breaks out (as PLACE does) and the
       * caller runs it after the shell is gone; read-only is the same break-out with a deny. */
      if (k & KEY_START) {
        const GbMk* m = gbmk_at(mk, cur_bx, cur_by);
        if (m && m->kind == GBMK_DOOR) {
          GbMap1Header nh;
          if (m->arg == 0xFFu || !rgm1_header(&st.g, m->arg, &nh) || !gbmap_switch_map(&gs, &st, maptiles, &nh)) { snd_deny(); continue; }
          snd_ok();
          gbmk_build(s, &st, mk);
          cur_bx = 0; cur_by = 0;
          { uint8_t seen = 0;
            for (uint8_t i = 0; i < mk->n; i++) {
              if (mk->mk[i].kind != GBMK_DOOR) continue;
              if (seen++ == m->aux) { cur_bx = mk->mk[i].sx >> 1; cur_by = mk->mk[i].sy >> 1; break; }
            } }
          cjump.cur_map = st.hdr.map_id;
          cjump.at_home = false;
          gbmap_follow(&gs, &st, maptiles, cur_bx, cur_by);
          (void)gbmk_hud_sync(&st, mk, cur_bx, cur_by);
          gbmap_paint(&gs, &st, maptiles);
          gbscr_mark_all_dirty(&gs);
          continue;
        }
        if (m && (m->kind == GBMK_HIDDEN || m->kind == GBMK_COIN || m->tid != GBMK_NONE)) {
          if (!can_edit) want_act = GB1ACT_DENY;
          else {
            want_act = GB1ACT_FLIP;
            want_fs = m->kind == GBMK_HIDDEN ? GBML1_FS_HIDDEN_ITEM : (m->kind == GBMK_COIN ? GBML1_FS_HIDDEN_COIN : GBML1_FS_TOGGLE);
            want_flag = (m->kind == GBMK_HIDDEN || m->kind == GBMK_COIN) ? m->flag : m->tid;
          }
          break;
        }
        if (m) { snd_deny(); continue; }   /* a plain person: nothing to switch, and no lists on top of it */
        panel_now = true;    /* P472-PN1: the lists as the see-through panel over the map (Gen 3's START on an empty tile) */
        continue;
      }
    } else {
    /* ---- placing == true: D-pad moves the CURSOR, not the viewport -- the
     * viewport pans only when the cursor would otherwise leave it, so the
     * whole map stays reachable one block at a time (M2's stitching is not
     * needed for this -- the cursor never leaves the map this header's own
     * width/height already bounds it to). B cancels back to the plain view.
     * A FREEZES the target and BREAKS OUT of this whole screen -- the actual
     * confirm dialog + write happen AFTER gbscr_close() below, never while
     * this shell is open: pdna_gbtrainer.c's own card-commit flow (its outer
     * pdna_gbtrainer(), after its inner gbscr loop returns) is the estab-
     * lished precedent for this codebase's GB-screen shell -- app_confirm()/
     * msg_wait() draw through the shared Mode-3 UI (ui_clear/ui_panel), which
     * collides with whatever VRAM state the shell's own Mode-0 GB-tile render
     * left behind if drawn while the shell is still "open" (exactly the class
     * of bug pdna_map.c's own do_drop() header comment documents for the
     * Gen-3 screen's mgfx_exit()/mgfx_enter() dance -- this shell's fix is to
     * simply not re-enter it, not to reproduce that dance). */
    if (k & KEY_B) {
      placing = false; st.placing = false;
      gbmap_paint(&gs, &st, maptiles);       /* the L/R zoom hint is back */
      gbscr_set_legend(&gs, kLegendPlain);   /* D7: restore the plain legend */
      snd_back();
      gbscr_mark_all_dirty(&gs);   /* erase the now-stale cursor frame (see the
                                    * KEY_A handler's own comment above) */
      continue;
    }
    if (k & KEY_A) {
      if (st.hdr.map_id == map_id && cur_bx == block_px && cur_by == block_py) {   /* no-op: already there */
        snd_back();
        placing = false; st.placing = false;
        gbmap_paint(&gs, &st, maptiles);
        gbscr_set_legend(&gs, kLegendPlain);   /* D7: restore the plain legend */
        gbscr_mark_all_dirty(&gs);   /* same erase as the KEY_B path above */
        continue;
      }
      want_place = true;
      break;
    }
    /* L/R zoom is inert while placing (as before this lane). SEL does what Gen 3's does while
     * grabbing: the cursor jumps between the player's block and where it was last left, and the
     * viewport follows it. */
    if (k & (KEY_L | KEY_R)) continue;
    }
    if (k & KEY_SELECT) {   /* both modes: the cursor jumps between the player's block and where it was last left */
      int tx, ty;
      if (gbjump_next(&cjump, cur_bx, cur_by, &tx, &ty) && gbmap_jump_map(&gs, &st, maptiles, &cjump)) {
        cur_bx = clampi(tx, 0, st.hdr.width - 1); cur_by = clampi(ty, 0, st.hdr.height - 1);
        gbmap_follow(&gs, &st, maptiles, cur_bx, cur_by);
        gbscr_mark_all_dirty(&gs);
      }
      continue;
    }

    /* Gen 3 (pdna_map.c:1679): one tap moves ONE block; only a held D-pad scales its step with the zoom. A held step never
     * jumps over the map's edge: it stops on the last block, and the NEXT step at the edge is the seam crossing. */
    const int sstep = fresh ? 1 : (1 << st.zlv);
    int ncx = cur_bx, ncy = cur_by;
    if (k & KEY_LEFT)  ncx = gbmap_step(cur_bx, -sstep, st.hdr.width);
    if (k & KEY_RIGHT) ncx = gbmap_step(cur_bx, sstep, st.hdr.width);
    if (k & KEY_UP)    ncy = gbmap_step(cur_by, -sstep, st.hdr.height);
    if (k & KEY_DOWN)  ncy = gbmap_step(cur_by, sstep, st.hdr.height);
    int dir = gbmap_dir_off(ncx, ncy, &st.hdr);
    if (dir >= 0) {   /* off the map: a connection lands on the neighbour, none stops the cursor */
      int lbx = 0, lby = 0;
      int r = gbmap_seam_step(&gs, &st, maptiles, dir, clampi(cur_bx, 0, st.hdr.width - 1),
                              clampi(cur_by, 0, st.hdr.height - 1), &lbx, &lby);
      if (r == GBSEAM_OK) {
        cur_bx = lbx; cur_by = lby;
        (void)gbmap_pan_to(&gs, &st, maptiles, lbx - st.bw / 2, lby - st.bh / 2);
        cjump.at_home = false;
        hold = 0;   /* or a still-held D-pad re-crosses the seam */
        gbscr_mark_all_dirty(&gs);
      } else {
        snd_deny();
        if (r == GBSEAM_OFF) { gbmap_seam_note(&gs); st.seam_note = true; }
      }
      continue;
    }
    cur_bx = ncx; cur_by = ncy;
    cjump.at_home = (st.hdr.map_id == map_id && cur_bx == block_px && cur_by == block_py);
    gbmap_follow(&gs, &st, maptiles, cur_bx, cur_by);
    gbscr_mark_all_dirty(&gs);   /* the cursor moved -- its frame's own pixel rect
                                  * changed even when the viewport itself did not
                                  * pan (a plain repaint of the SAME tiles is what
                                  * erases the previous position's stale outline) */
  }

  /* map-gen1 review D2: is the placed-on block walkable? Resolved HERE, while
   * the ROM (st.g) is still open -- the shell/FIL below are about to close, and
   * the confirm dialog runs after that (see the comment on that dialog for
   * why). A read failure just means "unknown", never a warning -- this is
   * advisory only, so silence on a read failure is the safe default, not a
   * guess in either direction. */
  bool not_walkable = false;
  if (want_place) {
    uint8_t blk_id = 0xFF;
    if (st.g.read(st.g.ctx, st.hdr.blocks_off + (uint32_t)cur_by * st.hdr.width + (uint32_t)cur_bx,
                 &blk_id, 1)) {
      bool walkable = true;
      if (rgm1_block_walkable(&st.g, &st.ts, blk_id, &walkable)) not_walkable = !walkable;
    }
  }

  gbmap_rom_close(&rom);
  gbglove_off();   /* B522-F: OBJ back off before the shell closes (the box screen turns it on itself) */
  gbscr_close(&gs);
  gb12_arena_tail_release();

  /* ---- M3: the confirm dialog + write + persist run in the caller (pdna_gbmap_gen1), entirely
   * AFTER the shell is closed and this frame is gone (see the KEY_A comment above for why).
   * `map_id` never changes (this screen's own scope is the CURRENT map only, gb1_warp.h's own top
   * comment) -- the bounds check is still run for real in gbmap_do_place(), because a hand-carried
   * (map_id,bx,by) triple must never be trusted just because it usually agrees with itself
   * (design §7: "never trust a hand-typed pair"). */
  pick->lists = want_lists;
  pick->act = want_act; pick->fs = want_fs; pick->flag = want_flag;
  pick->rvalid = true; pick->rmap = st.hdr.map_id; pick->rbx = cur_bx; pick->rby = cur_by;
  if (want_place) {
    pick->want = true;
    pick->map_id = st.hdr.map_id;    /* the map the cursor stood on, maybe a neighbour */
    pick->save_map = map_id;
    pick->width = st.hdr.width; pick->height = st.hdr.height;
    pick->bx = cur_bx; pick->by = cur_by;
    pick->not_walkable = not_walkable;
  }
}

/* The file name after the last '/', clipped to cap-1 bytes. */
static void gbmap_base_name(const char* path, char* out, int cap) {
  const char* b = path;
  for (const char* p = path; *p; p++) if (*p == '/') b = p + 1;
  int i = 0;
  for (; b[i] && i < cap - 1; i++) out[i] = b[i];
  out[i] = 0;
}

/* P472-M1: fill the info page. Reads the saved position, opens the ROM (scratch from the arena
 * tail, released before returning) and counts what the saved map holds. Everything is read here,
 * then the page is drawn from the result (never interleaved). noinline: its frame (a FIL and the
 * object block) is gone before the view's frame exists. */
static void __attribute__((noinline)) gbmap1_info(GbSession* s, GbMapInfo* out, Gbj1Visit* vc) {
  memset(out, 0, sizeof *out);
  out->gen = 1;
  out->err = PDNA_GBSCR_REASON_UNAVAILABLE;
  if (!s || s->gen != GB_GEN1) return;
  out->lists = true;   /* P472-M2-B: START opens the map lists */
  if (!gbmap1_is_yellow(s)) {   /* B542b: SEL sets the game; the page says which is set */
    int g = gb12_game_get();
    out->game = true;
    if (g == 1) siprintf(out->game_line, PDNA_GBINFO_GAME_FMT, PDNA_XFER_GAME_RED);
    else if (g == 2) siprintf(out->game_line, PDNA_GBINFO_GAME_FMT, PDNA_XFER_GAME_BLUE);
    else if (g == 3) siprintf(out->game_line, PDNA_GBINFO_GAME_FMT, PDNA_XFER_GAME_YELLOW);
    else siprintf(out->game_line, "%s", PDNA_GBINFO_GAME_UNSET);
  }

  uint32_t moff = gbf_off(GBF_G_RED, GBF_MAP_ID);
  uint32_t xoff = gbf_off(GBF_G_RED, GBF_POS_X);
  uint32_t yoff = gbf_off(GBF_G_RED, GBF_POS_Y);
  if (!moff || gbs_read_field(s, moff, &out->num, 1) != GBS_OK ||
      !xoff || gbs_read_field(s, xoff, &out->x, 1) != GBS_OK ||
      !yoff || gbs_read_field(s, yoff, &out->y, 1) != GBS_OK) {
    out->err = "Could not read the position.";   /* S0-MOVE */
    return;
  }
  GbmapLoan loan;
  if (!gbmap_info_lend(&loan, !vc->key.ok, ROM_GBMAP_SCRATCH_MIN)) return;
#ifndef PDNA_DELTA
  GbplHow how = GBPL_NONE;
  if (loan.file) gbplaces_read(1u, loan.file);   /* B571: before the ROM is opened */
#endif

  RomGbMap1 g; memset(&g, 0, sizeof g);
  GbMap1Header hdr;
  bool rom_ok = false;
  GbmapRom rom; uint32_t romsz = 0;
  int cls = gbmap_rom_open(&rom, s, &romsz);
  if (cls == GB1RC_NONE) out->err = PDNA_GBINFO_NO_ROM;   /* B567: no ROM for this save */
  if (cls != GB1RC_NONE) {
    if (cls != GB1RC_WRONG) {
      bool located = true;
#ifndef PDNA_DELTA
      /* B571: fill the visit from the built-in row, a saved record or the scan; a failed one is not run twice */
      if (loan.file)
        located = gbj1_visit_fill(vc, rom.fused, gbmap_rom_read, &rom, romsz, loan.scratch, loan.len, loan.file, loan.proof,
                                  app_can_edit(), &how);
#endif
      if (located) rom_ok = gbj1_visit_open(vc, rom.fused, &g, 0, 0, gbmap_rom_read, &rom, romsz, loan.scratch, loan.len);
    } else {
      out->err = PDNA_GBMAP1_INFO_WRONG;
    }
    if (cls == GB1RC_RO && !gbmap1_unset(s)) out->note = PDNA_GBMAP1_RO_NOTE;   /* unset: the game line already says "not set" */
    if (!rom.fused) gbmap_base_name(rom.path, out->rom, (int)sizeof out->rom);   /* a fused ROM has no file name to show */
    if (cls == GB1RC_OK && rom.fused && gb12_game_get() < 0) siprintf(out->game_line, "%s", PDNA_GBINFO_GAME_BUILTIN);   /* never asked: the image's own game */
  }
  if (rom_ok) {
    out->maps = g.num_maps;
    out->ok = rgm1_header(&g, out->num, &hdr);
    if (out->ok) {
      out->w = (uint8_t)hdr.width; out->h = (uint8_t)hdr.height;
      GbMap1Objects ob;   /* ~340 B; one of these per page visit */
      if (rgm1_objects(&g, &hdr, &ob)) { out->people = ob.nobjs; out->warps = ob.nwarps; out->signs = ob.nsigns; }
    } else {
      out->err = 0;   /* the drawer shows its own "Could not read this map." */
    }
  }
  gbmap_rom_close(&rom);
#ifndef PDNA_DELTA
  if (loan.file) gbplaces_done(1u, loan.file, how);   /* B571: after the ROM is closed, before the loan goes back */
#endif
  gb12_arena_tail_release();
}

/* P472-M2-B: the map lists. Opens the ROM and its located tables (scratch from the arena tail, released before the
 * lists borrow the tail themselves), runs the lists screen with the ROM file still open, closes it. The GB-screen shell
 * is closed and its arena tail released before this runs. true = a row's jump was taken (*aim filled; never yet on Gen 1). */
static bool __attribute__((noinline)) gbmap1_lists(GbSession* s, bool can_edit, uint8_t cur_map, bool fresh, GbMlAim* aim,
                                                    Gbj1Visit* vc) {
  memset(aim, 0, sizeof *aim);
  uint32_t slen = 0;
  uint8_t* scratch = gbmap_scan_lend(ROM_GBMAP_SCRATCH_MIN, &slen);
  if (!scratch) return false;
  RomGbMap1 g; memset(&g, 0, sizeof g);
  RomGbMap1X x; memset(&x, 0, sizeof x);
  bool located = false, jumped = false;
  GbmapRom rom; uint32_t romsz = 0;
  int cls = gbmap_rom_open(&rom, s, &romsz);
  if (cls == GB1RC_OK || cls == GB1RC_RO) {
    located = gbj1_visit_open(vc, rom.fused, &g, &x, 0, gbmap_rom_read, &rom, romsz, scratch, slen) && x.ok;
  }
  gb12_arena_tail_release();
  if (located) jumped = gbmaplist1_run(s, can_edit && cls == GB1RC_OK, &g, &x, cur_map, fresh, aim);
  gbmap_rom_close(&rom);
  if (!located) { snd_deny(); s_msg("MAP LISTS", UI_WARN, cls == GB1RC_WRONG ? PDNA_GBMAP2_WRONG_GAME : "This ROM could not be read.", 0); }
  return jumped;
}

void pdna_gbmap_gen1(GbSession* s, bool can_edit) {
  if (!s || s->gen != GB_GEN1) return;
  /* P472-M1: the info page first (as Gen 3's); A opens the view, START the map lists (M2-B), B in the view returns
   * here, B on the page leaves. P472-B1-B: START in the view also opens the lists (on nothing) or switches the marker under
   * the cursor; the view comes back where its cursor stood. A lists jump would open the view view-only on the target (the
   * Gen-1 lists take no jump yet, so none arrives). The marker switches of one visit commit together when it ends. The
   * bounds are guards, not limits anyone reaches: each pass waits on a keypress. */
  bool lists_seen = false;
  Gb1Flips fl; memset(&fl, 0, sizeof fl);
  Gbj1Visit vc; memset(&vc, 0, sizeof vc);   /* B568: what this visit located (rom_gbjoin.h) */
  gbmap1_game_ask(s, false);   /* B542b: the first open asks which game the save is from */
  for (int visit = 0; visit < 1000; visit++) {
    GbMapInfo info;
    if (!vc.key.ok) gbscr_loading();   /* B567: the first page scans the ROM; later ones take the kept result */
    gbmap1_info(s, &info, &vc);
    int ans = gbmapinfo_page(&info);
    if (ans == GBMAPINFO_GAME) { gbmap1_game_ask(s, true); memset(&vc, 0, sizeof vc); continue; }   /* B542b: SEL on the page; B568: forget */
    GbMlAim aim; memset(&aim, 0, sizeof aim);
    bool first_panel = false;
    if (ans == GBMAPINFO_LISTS) first_panel = true;   /* P472-PN1: START on the page opens the view with the panel up (Gen 3's own entry) */
    else if (ans != GBMAPINFO_VIEW) return;
    Gb1Pick pick;
    memset(&pick, 0, sizeof pick);
    bool vonly = aim.set;                          /* a lists jump: the whole visit is view-only */
    for (int in = 0; in < 1000; in++) {            /* the view; START in it switches a marker or opens the lists and comes back */
      Gb1Pick back = pick;                         /* where the cursor stood, handed to the next pass */
      memset(&pick, 0, sizeof pick);
      pick.rvalid = back.rvalid; pick.rmap = back.rmap; pick.rbx = back.rbx; pick.rby = back.rby;
      pick.open_panel = first_panel; first_panel = false;
      pick.seen = lists_seen;
      gbmap1_view(s, can_edit && !vonly, &pick, aim.set ? &aim : 0, &fl, &vc);
      lists_seen = pick.seen;
      aim.set = false;                             /* a jump opens the view once; the cursor is carried from then on */
      bool placed = false;
      if (pick.want) { gbmap1_flips_commit(s, &fl); placed = gbmap_do_place(s, &pick, &vc); }
      if (pick.act == GB1ACT_FLIP) gbmap1_flip(s, &fl, pick.fs, pick.flag);
      else if (pick.act == GB1ACT_DENY) { snd_deny(); s_msg(k_gbm_cantwrite_t, UI_WARN, pick.ro_rom ? (gbmap1_unset(s) ? PDNA_GBMAP1_RO_UNSET_WHY : PDNA_GBMAP1_RO_ROM_WHY) : app_can_edit() ? PDNA_GBMAP_VIEWONLY_WHY : app_readonly_why(), 0); }
      if (pick.lists) {
        GbMlAim next;
        gbmap1_flips_commit(s, &fl);               /* the lists keep their own touched mask; commit this one first */
        bool jumped = gbmap1_lists(s, can_edit, pick.rmap, !lists_seen, &next, &vc);
        lists_seen = true;
        if (jumped) { aim = next; vonly = true; continue; }   /* the view reopens on the row's cell, view-only */
      }
      if (!pick.act && !pick.lists && !pick.want) break;   /* B: back to the info page */
      if (pick.want && placed) break;              /* a placed character: back to the info page; a declined question stays on the map (Gen 3) */
    }
    gbmap1_flips_commit(s, &fl);
  }
}

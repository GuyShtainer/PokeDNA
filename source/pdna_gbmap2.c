/* BACKLOG #91 M1-G2 -- Gen-2 MAP screen (read-only, current map only). See
 * pdna_gbmap2.h for the scope; mirrors pdna_gbmap.c's Gen-1 screen closely,
 * see docs/GB-MAP-DESIGN-G2.md §9 for exactly what transfers unchanged and
 * what differs. */
#include <tonc.h>
#include <string.h>

#include "ff.h"               /* FIL, f_open/f_lseek/f_read/f_close, FA_READ   */

#include "pdna_gbmap2.h"
#include "pdna_gbmapinfo.h"   /* P472-M1: the info page that opens the screen */
#include "pdna_gbmaplist.h"   /* P472-M1 part B: the Gen-2 map lists */
#include "pdna_maplist.h"     /* B509-F1: ml_dlg_yes */
#include "ml_panelfmt.h"      /* B509-R1: MLF_COLORS for the panel colour hook */
#include "gb2_warp.h"        /* P472-T2: place mode -- the in-map teleport core; P472-B2: the cross-map build/apply */
#include "gb_riskymap.h"     /* P472-B2: the save-state warnings and the road table */
#include "rom_gbmap2.h"
#include "rom_gbjoin.h"   /* B568: the view's one locator pass */
#include "gb_lz.h"
#include "gb_mapzoom.h"      /* P472-Z1-A: the 1/2 and 1/4 zoom-out downsample */
#include "pdna_gbregion.h"
#include "pdna_gbplace.h"      /* P472-W5D: the place name for the HUD and the panel header */    /* P472-Z1-C: the region view above the 1/4 level */
#include "gb_fields.h"
#include "gb_flags_rw.h"      /* P472-B2-B: gbfl_get / gbfl_set (the marker states and the START switch) */
#include "gb_item_names.h"    /* P472-B2-B: gb_item_label (the HUD cell line) */
#include "gb_maplist2.h"      /* P472-B2-B: GBML2_FLAGS, the event-flag region the lists share */
#include "gb_mlkeys.h"         /* B509-L2 (B1): list keys = event bits + daily bits; get/set/editable read the right region */
#include "pdna_gbscreen.h"
#include "pdna_gen12.h"       /* gb12_arena_tail/gb12_arena_tail_release      */
#include "pdna_origin_art.h"  /* PDNA_GEN2                                    */
#include "pdna_app.h"         /* msg_wait, app_gb_rom_path, app_current_save_*/
#include "gb_art_source.h"    /* GB_ROM_PATH_MAX, gb_rom_path_beside          */
#include "pdna_layout.h"      /* PDNA_GBSCR_ACT_*, PDNA_GBMAP2_WRONG_GAME     */
#include "ui.h"
#include "snd.h"
#include "log.h"             /* P472-B2-B: log_line (the marker switch) */
#include "gb_glove.h"        /* B522-F: the glove sprite replaces the yellow cursor frame */

#include "fused_gb.h"          /* B524-H2: the fused Game Boy ROM, read first in every build */
#include "gb_romtitle.h"      /* B524-H2: the one header-title check (Gen 1 shares it) */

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
/* B524-H2: ONE ROM source for every site below (Gen 1's twin: pdna_gbmap.c). A fused Gen-2 Game Boy ROM (cart space) is
 * tried FIRST, in every build, and only when its header title is the open save's game (a fused Gold never serves a Crystal
 * save); no fused entry or another game's title = a miss, and the SD file (registered path, else beside the save) is opened
 * instead and title-checked the same way (design §10 risk 1: a Gold save with a Crystal ROM would locate its tables and draw a
 * plausible but WRONG map -- a REFUSAL gate, never a locate-by-address). gbmap2_rom_read is the one reader callback both
 * arms go through. Never pass the fused slice's pointer to f_write/disk_write and never read it from an SD callback or
 * IRQ (fused_gb.h). */
typedef struct {
  FusedGbSlice sl;                    /* the fused ROM, when `fused`                       */
  bool         fused;
  char         path[GB_ROM_PATH_MAX]; /* the SD file, when not fused                       */
  FIL          fil;                   /* open iff !fused and gbmap2_rom_open returned > NONE */
} GbmapRom2;

enum { GM2R_NONE = 0, GM2R_WRONG, GM2R_OK };   /* no ROM could be opened / opened but another game's title / usable */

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

/* The one ROM reader (RomReadFn shape): fused slice first-class, SD file second. */
static bool gbmap2_rom_read(void* ctx, uint32_t off, void* buf, uint32_t len) {
  GbmapRom2* r = (GbmapRom2*)ctx;
  if (!r || !buf) return false;
  if (r->fused) return fused_gb_slice_read(&r->sl, off, buf, len);
  return gbmap2_sd_read(&r->fil, off, buf, len);
}

/* Open the ROM for a Gen-2 save (Gold/Silver, or Crystal when want_crystal): fused first (title must match), else the SD
 * file, title-checked. GM2R_WRONG leaves the SD file open for gbmap2_rom_close. */
static int gbmap2_rom_open(GbmapRom2* r, bool want_crystal, uint32_t* romsz) {
  const GbRomTitleWant want = want_crystal ? GBRT_CRYSTAL : GBRT_GOLD_SILVER;
  FusedGbSlice t = { 0, 0 };
  if (!r || !romsz) return GM2R_NONE;
  memset(r, 0, sizeof *r);
  if (fused_gb_rom(PDNA_GEN2, &t.base, &t.size) && gb_romtitle_matches(fused_gb_slice_read, &t, want)) {
    r->sl = t; r->fused = true; *romsz = t.size;
    return GM2R_OK;
  }
  if (!gbmap2_resolve_path(r->path, (int)sizeof r->path) || f_open(&r->fil, r->path, FA_READ) != FR_OK) return GM2R_NONE;
  FSIZE_t fsz = f_size(&r->fil);
  *romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
  return gb_romtitle_matches(gbmap2_rom_read, r, want) ? GM2R_OK : GM2R_WRONG;
}

/* Close the SD file (a fused ROM has nothing to close); safe twice and on a source that never opened. */
static void gbmap2_rom_close(GbmapRom2* r) {
  if (r && !r->fused && r->fil.obj.fs) f_close(&r->fil);
}

/* Reopen after gbmap2_rom_close, for the decode pass: the fused slice is still valid, the SD file is opened afresh. */
static bool gbmap2_rom_reopen(GbmapRom2* r) {
  if (!r) return false;
  if (r->fused) return true;
  memset(&r->fil, 0, sizeof r->fil);
  return f_open(&r->fil, r->path, FA_READ) == FR_OK;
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

/* A blockset byte is a VRAM tile id, not a decompressed-blob index -- Gen 2
 * splits the BG tile-id space across the GBC's two VRAM banks and Crystal
 * uses both (design §6, the single biggest trap in this slice). WITHOUT
 * this remap, Crystal's ICE_PATH_B2F_MAHOGANY_SIDE renders 86.1% blank. */
static inline uint16_t gbmap2_blob_tile(uint8_t id) {
  return (id < 0x80u) ? (uint16_t)id : (uint16_t)(id - 0x80u + 96u);
}

/* ------------------------------------------------------------ P472-B2-B: markers */
/* The Gen-2 twin of pdna_gbmap.c's B1-B table: what the map shows on top of the blocks, read from the user's own ROM for the
 * shown map -- people and trainers and item balls (the object events), hidden items (the bg events of the item kind) and doors
 * (the warps). The table lives in the arena tail past the zoom data (GbMk2Buf, never a static), is rebuilt whenever another map
 * is shown, and reads each flag from the save: a ball or person whose event flag is SET is gone (the game's own mask rule,
 * gb2_warp.c mask_of); a hidden item's flag SET = taken. Coordinates are player STEPS (a block = 2 x 2 steps); an object's y/x
 * carry the game's +4 border, a bg event's and a warp's do not. The corpus's busiest map holds 40 (33 warps), so 48 is a guard. */
#define GBMK2_HUD_W 20   /* GBSCR_COLS: one HUD line */
#define GBMK2_MAX   48u
#define GBMK2_NOFLAG 0xFFFFu
enum { GBMK2_PERSON = 1, GBMK2_TRAINER, GBMK2_ITEM, GBMK2_HIDDEN, GBMK2_DOOR };
typedef struct {
  uint16_t flag;       /* the event flag that hides / takes it (GBMK2_NOFLAG = none, or outside the save's flag region) */
  uint8_t  kind, gone; /* gone: flag set (person/trainer/ball) or taken (hidden item) */
  uint8_t  sx, sy;     /* steps */
  uint8_t  a, b;       /* item: id; trainer: group, id; door: target group, number */
  uint8_t  c;          /* door: the target warp (1-based, the game's own warp_to); trainer/person: GBMK2_C_* bits */
  uint8_t  i;          /* door: its own index in the map's warps */
} GbMk2;
/* B543: a trainer's c byte is bits, never a warp: header located / its beat flag (the header's own, f2) is set / a story trainer.
 * Only kind TRAINER (and a PERSON that is a script trainer, if one is ever stored) carries them; a DOOR keeps its warp number. */
#define GBMK2_C_LOC    0x01u
#define GBMK2_C_BEATEN 0x02u
#define GBMK2_C_STORY  0x04u
#define GBMK2_C_TRIED  0x08u   /* B543b: a person's script-trainer probe ran (lazy: once per marker per build, on the first hover) */
_Static_assert(sizeof(GbMk2) == 10u, "B543: GbMk2 must not grow (GBMAP2_LEND_OFF and the B533 C1 panel floor)");
typedef struct {
  GbMk2   mk[GBMK2_MAX];
  uint8_t n;
  uint8_t group, number;   /* the map the table was built for, 0 = none yet (groups count from 1) */
} GbMk2Buf;
/* The whole Gen-2 map screen in the arena tail: shell (3,072 B measured on the host), the blockset cache / locate scratch (2,048),
 * the GFX cache (4,096), the zoom data, then the marker table. P472-PN1: the blockset cache now sits on the shell's own scan-scratch
 * bytes (free once the shell is open), and the zoom data goes last so the panel's lists can borrow it. */
#define GBMAP2_SHELL_NEED_MEASURED 3072u   /* gbscr_tail_need(PDNA_GEN2, 0, 0), measured on the host */
_Static_assert(GBMAP2_SHELL_NEED_MEASURED + GBMAP2_GFX_CACHE_BYTES + GBMAP2_ZOOM_TAIL_BYTES + 4u +
               sizeof(GbMk2Buf) <= GB12_ARENA_TAIL_SLACK, "the Gen-2 map screen no longer fits the arena tail");
#define GBMAP2_LEND_OFF (((GBMAP2_SHELL_NEED_MEASURED + GBMAP2_GFX_CACHE_BYTES + GBMAP2_VB_CELLS + 3u) & ~3u) + (uint32_t)sizeof(GbMk2Buf))
_Static_assert(GB12_ARENA_TAIL_SLACK - GBMAP2_LEND_OFF >= GBML2_PANEL_MIN_CAP, "B533 C1: the map panel's lists must fit every Gen-2 ROM");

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
  bool            seam_note; /* B558-F6: the "off the next map" rows are up: their two rows are opaque text boxes for the emblems */
  char            hud_a[GBMK2_HUD_W + 1], hud_b[GBMK2_HUD_W + 1];   /* P472-B2-B: the cursor's cell lines (empty = none) */
  uint8_t         hud_row;   /* the first of the two rows they sit on */
  bool            ed;        /* P472-W5A: the visit can write; the HUD offers START: remove/take only then */
  /* P472-B2: a seam crossing reloads the new map's tileset into the SAME arena-tail buffers. */
  uint8_t*        meta_buf;      /* the scratch / blockset cache (scratch_len B)   */
  uint8_t*        gfx_buf;       /* the decompressed GFX cache                    */
  uint32_t        scratch_len;
  bool            dead;          /* a switch failed AND the old map could not be reloaded: leave the view */
  RomGbTown       tn;            /* P472-W5D: the Town Map tables (located once per view); gen 0 = not located */
  char            pl[GBPLACE_BUF];   /* P472-W5D: the shown map's place name, resolved when the map loads ("MAP g.n" when it cannot be) */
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
  if (!st->colour.ok && !rgm2_colour_open(&st->colour, st->g.read, st->g.ctx, st->g.size, scratch, scratch_len))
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
  const int x0 = st->vbx < 0 ? -st->vbx : 0;       /* P472-W5D: a centred small map starts that many cells in */
  const int sx = st->vbx < 0 ? 0 : st->vbx;
  int n = st->map.width - sx;                      /* in-map blocks to the right of the origin */
  if (n > st->bw - x0) n = st->bw - x0;
  if (n <= 0) return;
  for (int by = 0; by < st->bh; by++) {
    int mby = st->vby + by;
    if (mby < 0 || mby >= st->map.height) continue;
    uint8_t* row = st->block_ids + by * st->bw + x0;
    if (!st->g.read(st->g.ctx, st->map.blocks_off + (uint32_t)mby * st->map.width + (uint32_t)sx, row, (uint32_t)n))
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

/* P472-W5D: resolve the shown map's place name ONCE, when it loads (a ROM read, never during a draw); the number when the lookup fails. */
static void gbmap2_place_set(GbMap2State* st) {
  if (!gbplace_name(&st->tn, &st->g, 2, st->map.group, st->map.number, GBSCR_COLS, st->pl))
    siprintf(st->pl, k_gm2_hud_fmt, (unsigned)st->map.group, (unsigned)st->map.number);
}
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
  gbscr_text(gs, 0, 0, st->pl);   /* P472-B2/W5D: the shown map's place (it can be a neighbour of the save's own map) */
  if (strchr(st->pl, '~')) gbscr_cell(gs, gbscr_text_cols(PDNA_GEN2, st->pl) - 1, 0, GBSCR_SRC_FONT, 0xE8u);   /* P472-W5E: the GB font has no "~" (it encodes as a blank cell); the "." glyph overwrites that cell, so no gap */
  if (st->hud_a[0]) gbscr_text(gs, 0, st->hud_row, st->hud_a);       /* P472-B2-B: what is under the cursor */
  if (st->hud_b[0]) gbscr_text(gs, 0, st->hud_row + 1, st->hud_b);
  gbscr_text(gs, 0, GBSCR_ROWS - 1, PDNA_GBMAP_HINT);
  gbscr_text(gs, GBMAP2_ZOOM_HINT_COL, GBSCR_ROWS - 1, gbmap2_zoom_label(st));
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* The viewport origin's range at the current level: it never scrolls past the map's far edge. */
/* P472-W5D: a map smaller than the zoomed-out screen is centred, as Gen 3 centres it: the origin goes negative by half the slack (the
 * loader fills the cells outside the map with the border block), so the cursor, the markers and the overlay move with it. 1:1 keeps 0. */
static int gbmap2_vmin_x(const GbMap2State* st) { return st->zlv > 0 && st->map.width  < st->bw ? -((st->bw - st->map.width)  / 2) : 0; }
static int gbmap2_vmin_y(const GbMap2State* st) { return st->zlv > 0 && st->map.height < st->bh ? -((st->bh - st->map.height) / 2) : 0; }
static int gbmap2_vmax_x(const GbMap2State* st) { return st->map.width  > st->bw ? st->map.width  - st->bw : gbmap2_vmin_x(st); }
static int gbmap2_vmax_y(const GbMap2State* st) { return st->map.height > st->bh ? st->map.height - st->bh : gbmap2_vmin_y(st); }

/* Move the viewport to (nvbx,nvby), clamped to the map; repaint when it changed. */
static bool gbmap2_pan_to(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, int nvbx, int nvby) {
  nvbx = clampi(nvbx, gbmap2_vmin_x(st), gbmap2_vmax_x(st));
  nvby = clampi(nvby, gbmap2_vmin_y(st), gbmap2_vmax_y(st));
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

/* P472-Z1-A: move to zoom `level` (0..GBMAP2_ZMAX): the viewport centres on the cursor block (cbx,cby) (P472-B2-B: the plain view
 * has a cursor now, as Gen 1's), the block ids reload at the new size, the zoom-tile cache restarts under the new level (its key), and the shell's tile pointer follows: the 1:1 GFX
 * at level 0, the reduced tiles above it. The zoom level is this screen's own state: gb_scale_mode is not touched. */
static void gbmap2_set_level(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, int level, int cx, int cy) {
  level = clampi(level, 0, GBMAP2_ZMAX);
  st->zlv = (uint8_t)level;
  st->bw = VBW << level;
  st->bh = level == 0 ? VBH : (level == 1 ? 9 : 18);
  st->vbx = clampi(cx - st->bw / 2, gbmap2_vmin_x(st), gbmap2_vmax_x(st));
  st->vby = clampi(cy - st->bh / 2, gbmap2_vmin_y(st), gbmap2_vmax_y(st));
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
static void gbmap2_zoom(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache, bool zoom_in, int cx, int cy) {
  if (zoom_in) {
    if (st->zlv > 0) { gbmap2_set_level(gs, st, meta_cache, st->zlv - 1, cx, cy); snd_tab(); return; }
    if (gb_scale_mode != 0) { snd_deny(); return; }   /* already at the near end: stretched */
    gbscr_toggle_scale(gs);                           /* 1:1 -> stretched */
    snd_tab();
    return;
  }
  if (gb_scale_mode != 0) { gbscr_toggle_scale(gs); snd_tab(); return; }   /* stretched -> 1:1 */
  if (st->zlv >= GBMAP2_ZMAX) { snd_deny(); return; }                      /* the far end */
  gbmap2_set_level(gs, st, meta_cache, st->zlv + 1, cx, cy);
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
  bool     seen;           /* P472-PN1: the lists were opened before this visit (in/out: the panel keeps the filters then) */
  bool     open_panel;     /* P472-PN1 (in): the info page's START: open the panel over the view at once */
  bool     lists;          /* START: the view closed to open the map lists (P472-M1 part B) */
  bool     region;         /* P472-Z1-C: the region view picked a place: the caller reopens the view on (rgroup, rnum), view-only */
  uint8_t  rgroup, rnum;
  /* P472-B2-B: the view's other ways out. `act` = a marker switch the view cannot run itself (it draws through the Mode-3 UI, so
   * it runs after the shell is gone): flip event flag `flag`, or the read-only deny. The cgroup/cnum/cbx/cby quad is both ways: the
   * view reports where its cursor stood, and is handed it back to resume there. */
  uint8_t  act;
  uint16_t flag;
  bool     rvalid;
  uint8_t  cgroup, cnum;
  int      cbx, cby;
} GbMap2Pick;
enum { GB2ACT_NONE = 0, GB2ACT_FLIP, GB2ACT_DENY };

/* P472-Z1-C: L at the 1/4 level climbs to the region rung (the Town Map, Johto and Kanto). True when this press is that climb. */
static bool gbmap2_at_region_rung(const GbMap2State* st) {
  return gb_scale_mode == 0 && st->zlv >= GBMAP2_ZMAX && gbrgn_next_level(st->zlv, false) == GBRGN_LEVEL_REGION;
}

/* P472-Z1-C: run the region view on the zoom cache's bytes (reset on return: the 1/4 level repaints). A pick fills `pick` and
 * returns true: the viewer closes and its caller opens the picked map view-only. Browsing only: nothing is written. */
static bool __attribute__((noinline)) gbmap2_region_view(GbScreen* gs, GbMap2State* st, const uint8_t* meta_cache,
                                                           const char* const legend[4], GbMap2Pick* pick, int cx, int cy) {
  GbRgnPick pk; memset(&pk, 0, sizeof pk);
  int r = gbregion_run(gs, 2, st->g.read, st->g.ctx, st->g.size, &st->g, st->map.group, st->map.number, st->zc.tiles, &pk);
  gbscr_set_legend(gs, legend);
  if (r == GBRGN_JUMP) { pick->region = true; pick->rgroup = pk.a; pick->rnum = pk.b; return true; }
  if (r == GBRGN_FAIL) snd_deny(); else snd_back();
  gbmap2_set_level(gs, st, meta_cache, GBMAP2_ZMAX, cx, cy);
  return false;
}

/* Is the block under (bx,by) a wall? Resolved while the ROM is still open; a read failure
 * is "unknown" (no warning), never a guess either way. */
static bool __attribute__((noipa)) gbmap2_block_not_walkable(const GbMap2State* st, int bx, int by) {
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
  gbmap2_place_set(st);
  gbmz_cache_reset(&st->zc, st->zc.tiles, st->zc.slot, st->zlv);
  gbmap2_bind_tiles(gs, st);
  if (!ok) return false;
  st->vbx = gbmap2_vmin_x(st); st->vby = gbmap2_vmin_y(st);   /* the north-west corner (centred when the map is smaller than the zoomed screen) */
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
static bool gbmap2_place_in(GbSession* s, const GbMap2Pick* p, bool accepted) {
  Gb2MapBounds b = { p->group, p->number, p->width, p->height, true };
  Gb2Warp w = { p->group, p->number, (int16_t)p->bx, (int16_t)p->by };
  char l1[80];
  gbmap2_confirm_line(l1, (int)sizeof l1, s, p, false);
  bool yes = app_confirm(PDNA_GBMAP_CONFIRM_TITLE, l1);
  s_flush_keys();
  if (!yes) return false;

  Gb2WarpSnap snap;
  GbsStatus wst = GBS_OK;
  int rc = gb2warp_apply(s, &b, &w, accepted ? GB2W_ACCEPT_SPAWN : 0, &snap, &wst);
  if (rc != GB2W_OK) {
    gb_rollback();   /* a Gen-2 field write can leave a VALID half-edit resident in the session image */
    snd_deny();
    if (rc == GB2W_WRITE_FAIL) s_msg("WRITE REFUSED", UI_WARN, gbs_status_text(wst), k_gm2_nothing_l2);
    else s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    s_flush_keys();
    return false;
  }
  if (!gb_hold_commit("gb2 teleport")) return false;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, accepted ? PDNA_GBMAP_PLACED_SPAWN_L1 : PDNA_GBMAP_PLACED_L1,
        accepted ? PDNA_GBMAP_PLACED_SPAWN_L2 : PDNA_GBMAP_PLACED_L2);
  s_flush_keys();
  gbmap2_undo_offer(s, &snap);
  return true;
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
_Static_assert(sizeof(Gb2XMem) <= GB12_ARENA_TAIL_SLACK, "the cross-map build must fit the arena tail slack");

/* Open the ROM and run gb2xwarp_build for the pick into m->build. noinline: its FIL is gone before the dialogs.
 * Returns a GB2W_* code (GB2W_BAD_MAP when the ROM, its title or its tables cannot be read). */
static int __attribute__((noinline)) gbmap2_xbuild(const GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache) {
  const bool want_crystal = gb_session_is_crystal(s);
  const uint8_t game = want_crystal ? GBF_G_CRYSTAL : GBF_G_GS;
  int rc = GB2W_BAD_MAP;
  memset(&m->g, 0, sizeof m->g);
  GbmapRom2 rom; uint32_t romsz = 0;
  if (gbmap2_rom_open(&rom, want_crystal, &romsz) == GM2R_OK) {
    if (gbmap2_open_cached(&m->g, cache, gbmap2_rom_read, &rom, romsz, m->scratch))
      rc = gb2xwarp_build(&m->g, game, p->group, p->number, (int16_t)p->bx, (int16_t)p->by, &m->build);
  }
  gbmap2_rom_close(&rom);   /* the build is done: it was the last ROM read (a never-opened source closes as a no-op) */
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
static bool gbmap2_place_cross_run(GbSession* s, const GbMap2Pick* p, Gb2XMem* m, RomGbMap2* cache, bool accepted) {
  int rc = gbmap2_xbuild(s, p, m, cache);
  if (rc != GB2W_OK) {
    snd_deny();
    if (rc == GB2W_OUT_OF_BOUNDS) s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    else s_msg("MAP", UI_WARN, k_gm2_nobuild_l1, k_gm2_nothing_l2);
    s_flush_keys();
    return false;
  }
  m->build.accept = accepted ? GB2W_ACCEPT_SPAWN : 0;   /* set only after the spawn warning was confirmed */
  char l1[80];
  gbmap2_confirm_line(l1, (int)sizeof l1, s, p, true);
  bool yes = app_confirm(PDNA_GBMAP_XCONFIRM_TITLE, l1);
  s_flush_keys();
  if (!yes) return false;

  GbsStatus wst = GBS_OK;
  int arc = gb2xwarp_apply(s, &m->build, &m->snap, &wst);
  if (arc != GB2W_OK) {
    gb_rollback();   /* a refused write may leave a VALID half-edit resident: discard it, never gbs_finish/save it */
    snd_deny();
    s_msg(PDNA_GBEDIT_REFUSED_TITLE, UI_WARN, arc == GB2W_WRITE_FAIL ? gbs_status_text(wst) : k_gm2_nowrite_l1, k_gm2_nothing_l2);
    s_flush_keys();
    return false;
  }
  if (!gb_hold_commit("gb2 teleport")) return false;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, accepted ? PDNA_GBMAP_PLACED_SPAWN_L1 : PDNA_GBMAP_PLACED_L1,
        accepted ? PDNA_GBMAP_PLACED_SPAWN_L2 : PDNA_GBMAP_PLACED_L2);
  s_flush_keys();
  gbmap2_undo_cross(s, &m->snap);
  return true;
}

/* Lends the arena tail to gbmap2_place_cross_run and gives it back on every exit. */
static bool gbmap2_place_cross(GbSession* s, const GbMap2Pick* p, RomGbMap2* cache, bool accepted) {
  uint8_t* tail = gb12_arena_tail((uint32_t)sizeof(Gb2XMem));
  if (!tail) {
    snd_deny();
    s_msg("MAP", UI_WARN, PDNA_GBMAP_NOROOM_L1, PDNA_GBMAP_NOROOM_L2);
    s_flush_keys();
    return false;
  }
  const bool done = gbmap2_place_cross_run(s, p, (Gb2XMem*)(void*)tail, cache, accepted);
  gb12_arena_tail_release();
  return done;
}

/* The place tail, entirely AFTER the shell is closed (the Mode-3 dialogs collide with the shell's Mode-0 VRAM state
 * otherwise -- pdna_gbmap.c's KEY_A comment). Order: the Omega gate, the bounds check, the save-state warnings, the
 * not-joined warning (cross-map), then the confirm and ONE write. A risky place WARNS and asks; it never refuses
 * (Q4/Q5/Q7). true = a place was made (a declined warning or a refusal stays on the map, as Gen 3). `cache` holds the ROM anchors the view's visit already found. */
static bool gbmap2_do_place(GbSession* s, const GbMap2Pick* p, RomGbMap2* cache) {
  if (!s || !p) return false;
  if (!app_can_edit()) {   /* the write-site gate: Omega only, before anything is applied */
    snd_deny();
    s_msg(k_gm2_cantwrite_t, UI_WARN, app_readonly_why(), 0);
    s_flush_keys();
    return false;
  }
  const bool cross = p->group != p->save_group || p->number != p->save_number;
  Gb2MapBounds b = { p->group, p->number, p->width, p->height, true };
  Gb2Warp w = { p->group, p->number, (int16_t)p->bx, (int16_t)p->by };
  /* the spot must be on the map the cursor stood on (an in-map target is also checked against the save's own map) */
  if (gb2warp_check(&b, &w, cross ? p->group : p->save_group, cross ? p->number : p->save_number, 0) != GB2W_OK) {
    snd_deny();
    s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    s_flush_keys();
    return false;
  }
  bool accepted = false;
  if (!gbmap2_warn_state(s, &accepted)) return false;
  if (cross && !gbmap2_warn_noroad(s, p)) return false;
  return cross ? gbmap2_place_cross(s, p, cache, accepted) : gbmap2_place_in(s, p, accepted);
}

/* P472-Z1-A: outline block (bx,by) in `colour` when it is inside the viewport; a block is 4, 2 or 1 cell(s) wide by level. */
static void gbmap2_frame(const GbMap2State* st, int bx, int by, u16 colour) {
  int rx = bx - st->vbx, ry = by - st->vby;
  if (rx < 0 || rx >= st->bw || ry < 0 || ry >= st->bh) return;
  int cs = 4 >> st->zlv;
  int x0, y0, x1, y1;
  gbscr_cell_rect(rx * cs, ry * cs, cs, cs, &x0, &y0, &x1, &y1);
  { int hy0; gbscr_cell_rect(0, GBSCR_ROWS - 1, 1, 1, 0, &hy0, 0, 0); if (y1 > hy0 && y0 < hy0) y1 = hy0; }   /* P472-W5D: the frame stops above the hint row (a block wholly on that row keeps its frame) */
  m3_frame(x0, y0, x1, y1, colour);
}

/* ------------------------------------------------------------ P472-B2-B: the marker table, drawing, HUD, switching */
static const char k_gm2_hud_person[]  = "Person";                /* S0-MOVE */
static const char k_gm2_hud_trainer[] = "Trainer %u-%u";         /* S0-MOVE: group - id */
static const char k_gm2_hud_trainer0[] = "Trainer";              /* S0-MOVE: no readable header */
static const char k_gm2_hud_item[]    = "ITEM-%u";               /* S0-MOVE: an id outside the name table */
static const char k_gm2_hud_hidden[]  = "Hidden %s";             /* S0-MOVE */
static const char k_gm2_hud_door[]    = "Door to map %u.%u";     /* S0-MOVE: group.number */
static const char k_gm2_hud_exit[]    = "Door out";              /* S0-MOVE: the target is the map you came from */
static const char k_gm2_hud_here[]    = "Here. START: remove";   /* S0-MOVE */
static const char k_gm2_hud_gone[]    = "Gone. START: restore";  /* S0-MOVE */
static const char k_gm2_hud_taken[]   = "Taken. START:restore";  /* S0-MOVE */
static const char k_gm2_hud_open[]    = "Here. START: take";     /* S0-MOVE */
static const char k_gm2_hud_go[]      = "START: go there";       /* S0-MOVE */
static const char k_gm2_hud_vo_here[] = "Here";                  /* S0-MOVE: P472-W5A, a view-only visit offers no START switch */
static const char k_gm2_hud_gonep[]   = "Gone";                  /* S0-MOVE: a person whose flag hides it */
static const char k_gm2_save_t[]      = "Save data changes?";    /* S0-MOVE */
static const char k_gm2_save_l[]      = "Edits write immediately."; /* S0-MOVE */
static const char k_gm2_edit_t[]      = "EDIT REFUSED";          /* S0-MOVE */
static const char k_gm2_flip_log[]    = "gbmap2: marker flip flag %u -> %s";   /* S0-MOVE */

static uint16_t gbmk2_rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((unsigned)p[1] << 8)); }

/* The game's own mask rule (gb2_warp.c mask_of), minus the always-hidden cases the table never holds: a flag inside the save's
 * region that is SET hides the object. */
static bool gbmk2_flag_set(const GbSession* s, GbGame game, uint16_t flag) {
  return flag < (uint16_t)GBML2_FLAGS && gbfl_get(s, game, flag);
}

static void gbmk2_push(GbMk2Buf* b, const GbMk2* m) {
  if (b->n < GBMK2_MAX) b->mk[b->n++] = *m;
}

/* The people, trainers and item balls of the shown map: sprite 0 and the always-masked flags (high byte 0xFF, low not) are never on
 * screen and are left out; a flag set = gone (kept: the HUD says so, and START can restore a ball). */
static void gbmk2_objects(const GbSession* s, GbGame game, const GbMap2State* st, const GbMap2Events* ev, GbMk2Buf* b) {
  for (uint8_t i = 0; i < ev->n_objs && b->n < GBMK2_MAX; i++) {
    uint8_t o[ROM_GBMAP2_OBJ_LEN];
    if (!rgm2_object_event(&st->g, ev, i, o)) continue;
    const uint16_t flag = gbmk2_rd16(o + 11);
    const unsigned type = o[7] & 0x0Fu;
    if (o[0] == 0u) continue;
    if ((flag >> 8) == 0xFFu && (flag & 0xFFu) != 0xFFu) continue;
    GbMk2 m; memset(&m, 0, sizeof m);
    m.sx = (uint8_t)(o[2] >= 4u ? o[2] - 4u : 0u); m.sy = (uint8_t)(o[1] >= 4u ? o[1] - 4u : 0u);
    m.i = i; m.flag = GBMK2_NOFLAG;
    if (flag != GBMK2_NOFLAG && flag < (uint16_t)GBML2_FLAGS) { m.flag = flag; m.gone = gbmk2_flag_set(s, game, flag) ? 1u : 0u; }
    if (type == ROM_GBMAP2_TYPE_BALL) {
      uint8_t item = 0; uint16_t f2 = 0;
      m.kind = GBMK2_ITEM;
      if (rgm2_itemball(&st->g, ev, i, &item, &f2)) m.a = item;
    } else if (type == ROM_GBMAP2_TYPE_TRAINER) {
      uint16_t f2 = 0; uint8_t tg = 0, ti = 0;
      m.kind = GBMK2_TRAINER;
      if (rgm2_trainer(&st->g, ev, i, &f2, &tg, &ti)) {
        m.a = tg; m.b = ti; m.c = GBMK2_C_LOC;
        if (gbmk2_flag_set(s, game, f2)) m.c |= GBMK2_C_BEATEN;   /* B543: the header's beat flag (gbmk2_flag_set bounds it) */
      }
    } else m.kind = GBMK2_PERSON;
    gbmk2_push(b, &m);
  }
}

/* The hidden items (bg events of the item kind): their found-it flag SET = taken. */
static void gbmk2_hidden(const GbSession* s, GbGame game, const GbMap2State* st, const GbMap2Events* ev, GbMk2Buf* b) {
  for (uint8_t i = 0; i < ev->n_bgs && b->n < GBMK2_MAX; i++) {
    uint8_t bg[ROM_GBMAP2_BG_LEN], item = 0; uint16_t flag = 0;
    if (!rgm2_bg_event(&st->g, ev, i, bg) || !rgm2_hidden_item(&st->g, ev, i, &item, &flag)) continue;
    GbMk2 m; memset(&m, 0, sizeof m);
    m.kind = GBMK2_HIDDEN; m.sy = bg[0]; m.sx = bg[1]; m.a = item; m.i = i;
    m.flag = flag < (uint16_t)GBML2_FLAGS ? flag : GBMK2_NOFLAG;
    m.gone = (m.flag != GBMK2_NOFLAG && gbmk2_flag_set(s, game, flag)) ? 1u : 0u;
    gbmk2_push(b, &m);
  }
}

/* Rebuild the table for the shown map. The warps (doors) come last, so a crowded map drops doors before items. */
static void __attribute__((noinline)) gbmk2_build(const GbSession* s, GbGame game, const GbMap2State* st, GbMk2Buf* b) {
  memset(b, 0, sizeof *b);
  b->group = st->map.group; b->number = st->map.number;
  GbMap2Events ev;
  if (!rgm2_events(&st->g, st->map.group, st->map.number, &ev)) return;
  gbmk2_objects(s, game, st, &ev, b);
  gbmk2_hidden(s, game, st, &ev, b);
  for (uint8_t w = 0; w < ev.n_warps && b->n < GBMK2_MAX; w++) {
    uint8_t wr[ROM_GBMAP2_WARP_LEN];
    if (!st->g.read(st->g.ctx, ev.warps_off + (uint32_t)w * ROM_GBMAP2_WARP_LEN, wr, sizeof wr)) continue;
    GbMk2 m; memset(&m, 0, sizeof m);
    m.kind = GBMK2_DOOR; m.sy = wr[0]; m.sx = wr[1]; m.c = wr[2]; m.a = wr[3]; m.b = wr[4]; m.i = w; m.flag = GBMK2_NOFLAG;
    gbmk2_push(b, &m);
  }
}

/* The hide rule, shared by the drawing and the glove's hover colour (B522-F): everything but a hidden item is gone once toggled. */
static bool gbmk2_drawn(const GbMk2* m) {
  return !(m->gone && m->kind != GBMK2_HIDDEN);
}
/* The marker START and the HUD answer to in block (bx,by): a switchable one (ball, hidden item) first, then a door, then a person. */
static int gbmk2_rank(const GbMk2* m) {
  return (m->kind == GBMK2_ITEM || m->kind == GBMK2_HIDDEN) ? 0 : (m->kind == GBMK2_DOOR ? 1 : 2);
}
static const GbMk2* gbmk2_at(const GbMk2Buf* b, int bx, int by) {
  const GbMk2* best = 0;
  int br = 99;
  for (uint8_t i = 0; i < b->n; i++) {
    const GbMk2* m = &b->mk[i];
    if ((int)(m->sx >> 1) != bx || (int)(m->sy >> 1) != by) continue;
    /* B543c: among the persons of one block, a located one (a probed script trainer, a gym leader) beats a plain one: the block's other
     * person (a statue, a bystander) must not hide him. Rank 4k = located, 4k+1 = not; +2 when the person is gone (a drawn one beats a gone one). */
    const int r = 4 * gbmk2_rank(m) + (gbmk2_drawn(m) ? 0 : 2) + (((m->kind == GBMK2_PERSON || m->kind == GBMK2_TRAINER) && (m->c & GBMK2_C_LOC)) ? 0 : 1);
    if (r < br) { best = m; br = r; }
  }
  return best;
}
/* A ball or hidden item whose flag lies in the save's region: START switches it. */
static bool gbmk2_switchable(const GbMk2* m) {
  return (m->kind == GBMK2_ITEM || m->kind == GBMK2_HIDDEN) && m->flag != GBMK2_NOFLAG;
}

/* Emblems, the same drawings as Gen 1's (B1-B): '#' outline, '+' the kind's fill, 'o' the accent, '.' clear. */
static const char* const k_gmk2_art_person[8] = { "..####..", ".#oooo#.", ".#oooo#.", "..####..", ".######.", "#++++++#", ".#++++#.", "..#..#.." };
static const char* const k_gmk2_art_ball[8]   = { "..####..", ".#++++#.", "#++++++#", "########", "#oooooo#", "#oooooo#", ".#oooo#.", "..####.." };
static const char* const k_gmk2_art_hidden[8] = { "...##...", "..#++#..", ".#++++#.", "#++oo++#", "#++oo++#", ".#++++#.", "..#++#..", "...##..." };
static const char* const k_gmk2_art_taken[8]  = { "........", "...##...", "..#++#..", ".#++++#.", ".#++++#.", "..#++#..", "...##...", "........" };
static const char* const k_gmk2_art_door[8]   = { ".######.", "#++++++#", "#++++++#", "#++++o+#", "#++++++#", "#++++++#", "#++++++#", "########" };
#define GBMK2_EDGE   RGB15(2, 2, 5)
#define GBMK2_ACCENT RGB15(31, 31, 31)

/* B555-UI r3: a pixel rectangle of map text, an OPAQUE box: an emblem pixel inside it is never drawn, whatever lies under it (the
 * glyphs and their white ground stay whole, so the name and the hint read cleanly). The part of an emblem outside the box still
 * shows (an emblem is two cells high at 1:1, the box one). At a zoom where an emblem is one cell high it may sit wholly under
 * the text and is then not seen; that is accepted. */
typedef struct { int x0, y0, x1, y1; } GbMk2Txt;

static bool gbmk2_in_text(const GbMk2Txt* t, int nt, int x, int y) {
  for (int i = 0; i < nt; i++)
    if (x >= t[i].x0 && x < t[i].x1 && y >= t[i].y0 && y < t[i].y1) return true;
  return false;
}

static void gbmk2_emblem(const char* const art[8], COLOR fill, int x0, int y0, int x1, int y1, const GbMk2Txt* t, int nt) {
  int w = x1 - x0, h = y1 - y0;
  if (w <= 0 || h <= 0) return;
  for (int y = 0; y < h; y++) {
    const char* row = art[y * 8 / h];
    for (int x = 0; x < w; x++) {
      char c = row[x * 8 / w];
      if (c == '.' || gbmk2_in_text(t, nt, x0 + x, y0 + y)) continue;
      m3_plot(x0 + x, y0 + y, c == '#' ? GBMK2_EDGE : (c == '+' ? fill : GBMK2_ACCENT));
    }
  }
}

/* Draws the visible markers on the framebuffer after the shell flush. A person, trainer or ball whose flag is set is NOT drawn
 * (the hide rule); a taken hidden item is drawn small and dim, a clear one bright. A marker under the HUD text is skipped. */
static void gbmk2_draw(const GbMap2State* st, const GbMk2Buf* b) {
  int hcols = 0;
  for (int i = 0; st->hud_a[i]; i++) hcols = i + 1;
  for (int i = 0; st->hud_b[i]; i++) if (i + 1 > hcols) hcols = i + 1;
  /* B555-UI r2: the place name (row 0), the hint (bottom row) and the zoom label are opaque text boxes: no emblem pixel is drawn inside them. */
  GbMk2Txt txt[5]; int nt = 0;
  gbscr_cell_rect(0, 0, gbscr_text_cols(PDNA_GEN2, st->pl), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  gbscr_cell_rect(0, GBSCR_ROWS - 1, gbscr_text_cols(PDNA_GEN2, PDNA_GBMAP_HINT), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  gbscr_cell_rect(GBMAP2_ZOOM_HINT_COL, GBSCR_ROWS - 1, gbscr_text_cols(PDNA_GEN2, gbmap2_zoom_label(st)), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  if (st->seam_note) {   /* B558-F6: the two note rows (GBSCR_ROWS - 3, - 2) stay whole too */
    gbscr_cell_rect(0, GBSCR_ROWS - 3, gbscr_text_cols(PDNA_GEN2, PDNA_GBMAP_SEAM_L1), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
    gbscr_cell_rect(0, GBSCR_ROWS - 2, gbscr_text_cols(PDNA_GEN2, PDNA_GBMAP_SEAM_L2), 1, &txt[nt].x0, &txt[nt].y0, &txt[nt].x1, &txt[nt].y1); nt++;
  }
  for (uint8_t i = 0; i < b->n; i++) {
    const GbMk2* m = &b->mk[i];
    if (!gbmk2_drawn(m)) continue;   /* the hide rule */
    const int cs = 4 >> st->zlv, msz = cs >> 1 ? cs >> 1 : 1;
    if (st->zlv == 2 && gbmk2_at(b, m->sx >> 1, m->sy >> 1) != m) continue;
    int cx = ((int)m->sx - 2 * st->vbx) * cs / 2, cy = ((int)m->sy - 2 * st->vby) * cs / 2;
    if (cx < 0 || cy < 0 || cx + msz > GBSCR_COLS || cy + msz > GBSCR_ROWS) continue;
    if (hcols > 0 && cy < st->hud_row + 2 && cy + msz > st->hud_row && cx < hcols) continue;
    int x0, y0, x1, y1;
    gbscr_cell_rect(cx, cy, msz, msz, &x0, &y0, &x1, &y1);
    switch (m->kind) {
      case GBMK2_PERSON:  gbmk2_emblem(k_gmk2_art_person, RGB15(6, 12, 31), x0, y0, x1, y1, txt, nt); break;
      case GBMK2_TRAINER: gbmk2_emblem(k_gmk2_art_person, RGB15(31, 6, 4), x0, y0, x1, y1, txt, nt); break;
      case GBMK2_ITEM:    gbmk2_emblem(k_gmk2_art_ball, RGB15(31, 5, 5), x0, y0, x1, y1, txt, nt); break;
      case GBMK2_DOOR:    gbmk2_emblem(k_gmk2_art_door, RGB15(3, 22, 8), x0, y0, x1, y1, txt, nt); break;
      default:            gbmk2_emblem(m->gone ? k_gmk2_art_taken : k_gmk2_art_hidden,
                                       m->gone ? RGB15(16, 11, 18) : RGB15(31, 27, 3), x0, y0, x1, y1, txt, nt); break;
    }
  }
}

static void gbmk2_cpy(char* dst, const char* src) {
  int i = 0;
  for (; src[i] && i < GBMK2_HUD_W; i++) dst[i] = src[i];
  dst[i] = 0;
}

/* B543b: a person under the cursor may be a script trainer (a gym leader, the Elite Four). The probe reads the ROM, so it runs lazily: once
 * per marker per build, on the first hover; the result lives in the marker (a/b/c), TRIED keeps the second frame free. */
static void gbmk2_probe(const GbSession* s, GbGame game, const GbMap2State* st, GbMk2* m) {
  m->c |= GBMK2_C_TRIED;
  GbMap2Events ev; uint16_t f2 = 0; uint8_t tg = 0, ti = 0, story = 0;
  if (!rgm2_events(&st->g, st->map.group, st->map.number, &ev)) return;
  if (!rgm2_script_trainer(&st->g, &ev, m->i, game == GBF_G_CRYSTAL, &f2, &tg, &ti, &story)) return;
  m->a = tg; m->b = ti; m->c |= GBMK2_C_LOC | (story ? GBMK2_C_STORY : 0u);
  if (gbmk2_flag_set(s, game, f2)) m->c |= GBMK2_C_BEATEN;
}

/* Fills the two HUD lines for block (cbx,cby) (empty = nothing under the cursor) and the rows they sit on. true = the text or its
 * place changed, so the screen needs a repaint. */
static bool __attribute__((noinline)) gbmk2_hud_sync(GbMap2State* st, GbMk2Buf* b, const GbSession* s, GbGame game, int cbx, int cby) {
  char a[GBMK2_HUD_W + 1], c[GBMK2_HUD_W + 1], t[28];
  a[0] = 0; c[0] = 0;
  for (uint8_t i = 0; i < b->n; i++) {   /* B543c: every untried person in the block, so a leader sharing it is found, not hidden */
    GbMk2* q = &b->mk[i];
    if (q->kind == GBMK2_PERSON && !(q->c & GBMK2_C_TRIED) && (int)(q->sx >> 1) == cbx && (int)(q->sy >> 1) == cby) gbmk2_probe(s, game, st, q);   /* B543b */
  }
  const GbMk2* m = gbmk2_at(b, cbx, cby);
  if (m) {
    switch (m->kind) {
      case GBMK2_PERSON:
        if (m->c & GBMK2_C_LOC) { siprintf(t, k_gm2_hud_trainer, (unsigned)m->a, (unsigned)m->b); gbmk2_cpy(a, t); }   /* B543b */
        else gbmk2_cpy(a, k_gm2_hud_person);
        break;
      case GBMK2_TRAINER:
        if (m->c & GBMK2_C_LOC) { siprintf(t, k_gm2_hud_trainer, (unsigned)m->a, (unsigned)m->b); gbmk2_cpy(a, t); }
        else gbmk2_cpy(a, k_gm2_hud_trainer0);
        break;
      case GBMK2_ITEM:
        if (!gb_item_label(GBIN_GEN2, m->a, t, (int)sizeof t)) siprintf(t, k_gm2_hud_item, (unsigned)m->a);
        gbmk2_cpy(a, t); break;
      case GBMK2_HIDDEN:
        if (!gb_item_label(GBIN_GEN2, m->a, t, 16)) siprintf(t, k_gm2_hud_item, (unsigned)m->a);
        { char u[28]; siprintf(u, k_gm2_hud_hidden, t); gbmk2_cpy(a, u); }
        break;
      default:
        if (m->a == 0xFFu) gbmk2_cpy(a, k_gm2_hud_exit);
        else { siprintf(t, k_gm2_hud_door, (unsigned)m->a, (unsigned)m->b); gbmk2_cpy(a, t); }
        break;
    }
    if (m->kind == GBMK2_DOOR) gbmk2_cpy(c, k_gm2_hud_go);
    else if (m->kind == GBMK2_HIDDEN && gbmk2_switchable(m)) gbmk2_cpy(c, !st->ed ? (m->gone ? k_gm2_hud_gonep : k_gm2_hud_vo_here) : m->gone ? k_gm2_hud_taken : k_gm2_hud_open);
    else if (m->kind == GBMK2_ITEM && gbmk2_switchable(m)) gbmk2_cpy(c, !st->ed ? (m->gone ? k_gm2_hud_gonep : k_gm2_hud_vo_here) : m->gone ? k_gm2_hud_gone : k_gm2_hud_here);
    else if (m->gone) gbmk2_cpy(c, k_gm2_hud_gonep);
    else if ((m->kind == GBMK2_TRAINER || m->kind == GBMK2_PERSON) && (m->c & GBMK2_C_LOC)) {   /* B543: Gen 3's own word, panel "done" == "beaten" */
      const char* w = ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, (m->c & GBMK2_C_BEATEN) != 0u);
      if (m->c & GBMK2_C_STORY) { t[0] = '!'; gbmk2_cpy(t + 1, w); gbmk2_cpy(c, t); }   /* B543b: the panel's '!' for a story trainer */
      else gbmk2_cpy(c, w);
    }
  }
  uint8_t row = (cby - st->vby) * (4 >> st->zlv) >= GBSCR_ROWS / 2 ? 1u : (uint8_t)(GBSCR_ROWS - 3);
  bool ch = strcmp(a, st->hud_a) != 0 || strcmp(c, st->hud_b) != 0 || row != st->hud_row;
  memcpy(st->hud_a, a, sizeof a); memcpy(st->hud_b, c, sizeof c); st->hud_row = row;
  return ch;
}

/* ---- switching a marker: runs in the caller, after the shell is closed (it draws dialogs through the Mode-3 UI) ---- */
#define GB2FL_MAX 16u
typedef struct {
  bool     warned;                /* the CAUTION showed once this visit */
  uint8_t  n;
  struct { uint16_t flag; bool orig; } e[GB2FL_MAX];   /* every KEY (gb_maplist2.h: event bit, or 2048 + a daily bit) touched this visit and its value before the first switch */
} Gb2Flips;

static bool gbmap2_flips_dirty(const GbSession* s, GbGame game, const Gb2Flips* f) {
  for (uint8_t i = 0; i < f->n; i++)
    if (gbml2_key_get(s, game, f->e[i].flag) != f->e[i].orig) return true;
  return false;
}

/* The same close as the lists': ONE gbs_finish for the whole visit; a refusal rolls the image back and says so; a visit whose
 * switches all undid each other writes nothing (a fruit key excepted: a net-zero flip after a daily reset leaves the reset's bytes in
 * the image, which is what the game does, so "writes nothing" does not hold for it). */
static void __attribute__((noinline)) gbmap2_flips_finish(GbSession* s, bool dirty) {
  if (!dirty) return;
  if (!gb_hold_live() && !app_confirm(k_gm2_save_t, k_gm2_save_l)) { gb_rollback(); return; }
  GbsStatus st = gbs_finish(s);
  if (st != GBS_OK) {
    gb_rollback();
    snd_error();
    msg_wait(k_gm2_edit_t, UI_WARN, gbs_status_text(st), PDNA_GBFLIP_NOCHANGE_L2);
  } else {
    gb_hold_commit("map flags");
  }
}

static void __attribute__((noinline)) gbmap2_flips_commit(GbSession* s, Gb2Flips* f) {
  const GbGame game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  bool dirty = f->n && gbmap2_flips_dirty(s, game, f);
  f->n = 0;
  gbmap2_flips_finish(s, dirty);
}

/* P472-PN1: the panel's flips join the visit's log (a flag already logged keeps its first value). A flag log that cannot hold them
 * commits first: the image carries every flip already, so ONE finish writes them all. n < 0: the panel committed itself. */
static void gbmap2_flips_join(GbSession* s, Gb2Flips* f, const uint16_t* flags, int n) {
  const GbGame game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  if (n < 0) { f->n = 0; return; }
  for (int i = 0; i < n; i++) {
    uint8_t j = 0;
    while (j < f->n && f->e[j].flag != flags[i]) j++;
    if (j < f->n) continue;
    if (f->n >= GB2FL_MAX) { f->n = 0; gbmap2_flips_finish(s, true); return; }   /* every flip is in the image: this one write holds them all */
    f->e[f->n].flag = flags[i];
    f->e[f->n].orig = !gbml2_key_get(s, game, flags[i]);
    f->n++;
  }
}

/* The one switch: the live session's bit through gbfl_set (the lists' own call), logged so the close can tell a net change from a
 * switch and its undo. CAUTION once per visit. */
static void __attribute__((noinline)) gbmap2_flip(GbSession* s, Gb2Flips* f, uint16_t flag) {
  const GbGame game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  const bool omega = app_can_edit();   /* the write-site gate: Omega only, before anything is applied */
  if (!omega) { snd_deny(); s_msg(k_gm2_cantwrite_t, UI_WARN, app_readonly_why(), 0); return; }
  uint8_t probe = 0;
  const GbField kf = gbml2_key_field(flag);   /* B514-F: the key's own field; a fruit key also reads wDailyFlags1 (bit 4 is part of its state) */
  const uint32_t fo = kf == GBF_FIELD_COUNT ? 0u : gbf_off(game, kf);
  const uint32_t fd = flag >= (uint16_t)GBML2_FRUIT_BASE ? gbf_off(game, GBF_DAILY_FLAGS_G2) : fo;
  if (flag >= (uint16_t)GBML2_KEYS || !gbml2_key_editable(game, flag) || !fo || !fd || gbs_read_field(s, fo, &probe, 1) != GBS_OK ||
      gbs_read_field(s, fd, &probe, 1) != GBS_OK) {
    msg_wait(k_gm2_edit_t, UI_WARN, PDNA_GBFLIP_NOSAVE_L1, PDNA_GBFLIP_NOCHANGE_L2);
    return;
  }
  if (!f->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T, UI_WARN, PDNA_GBFLIP_CAUTION_L1, PDNA_GBFLIP_CAUTION_L2); f->warned = true; }
  if (f->n >= GB2FL_MAX) gbmap2_flips_commit(s, f);
  bool was = gbml2_key_get(s, game, flag);
  if (gbml2_key_set(s, game, flag, !was) != GBS_OK) { gb_rollback(); f->n = 0; snd_deny(); return; }
  uint8_t i = 0;
  while (i < f->n && f->e[i].flag != flag) i++;
  if (i == f->n) { f->e[i].flag = flag; f->e[i].orig = was; f->n++; }
  log_line(k_gm2_flip_log, (unsigned)flag, was ? "clear" : "set");
}

/* The shell's framebuffer pixels over the map: the player's block (red), the markers, the green placing frame (the plain
 * cursor is the glove sprite, B522-F). Opaque and idempotent, so the panel redraws them after every repaint. */
static void gbmap2_overlay(const GbMap2State* st, const GbMk2Buf* mk, uint8_t group, uint8_t number, int pbx, int pby,
                           int cbx, int cby, bool placing) {
  if (gbmap2_on(st, group, number)) gbmap2_frame(st, pbx, pby, RGB15(31, 4, 4));   /* the player's own block */
  gbmk2_draw(st, mk);   /* P472-B2-B: the markers sit under the cursor frame */
  if (placing) gbmap2_frame(st, cbx, cby, RGB15(4, 31, 4));   /* B522-F: the plain cursor is the glove sprite (gbmap2_glove) */
}

/* B522-F: the glove on the cursor block, fingertip at the block's quarter point; orange on a DRAWN marker (person, trainer, ball,
 * hidden item, door; Gen 2 has no coins). Outside the viewport: no glove. */
static void gbmap2_glove(const GbMap2State* st, const GbMk2Buf* mk, int cbx, int cby) {
  int rx = cbx - st->vbx, ry = cby - st->vby;
  if (rx < 0 || rx >= st->bw || ry < 0 || ry >= st->bh) { gbglove_hide(); return; }
  const int cs = 4 >> st->zlv;
  int x0, y0, x1, y1;
  gbscr_cell_rect(rx * cs, ry * cs, cs, cs, &x0, &y0, &x1, &y1);
  const GbMk2* m = gbmk2_at(mk, cbx, cby);
  const bool hot = m && gbmk2_drawn(m) &&
                   (m->kind == GBMK2_PERSON || m->kind == GBMK2_TRAINER || m->kind == GBMK2_ITEM ||
                    m->kind == GBMK2_HIDDEN || m->kind == GBMK2_DOOR);
  gbglove_place(x0 + (x1 - x0) / 4, y0 + (y1 - y0) / 4, hot);
}

/* ---------------------------------------------------------------- P472-PN1: the see-through list panel
 * Gen 3's panel (pdna_map.c mlp_*) on the Game Boy map. The map is Mode 3, one bitmap shared with the text, so the panel's wipe is
 * a full gbscr_flush (the tiles come from the cache, no second frame buffer) followed by the overlays and a software darkening of
 * the panel's rectangles; the text itself is ink only (tte's default Mode-3 glyph writer is transparent). */
typedef struct {
  GbSession*     s;
  GbScreen*      gs;
  GbMap2State*   st;
  const uint8_t* meta;
  GbMk2Buf*      mk;
  GbGame         game;
  int*           cbx;                 /* the view's cursor block: the hooks move it */
  int*           cby;
  uint8_t        group, number;       /* the save's own map and block (the red frame) */
  int            pbx, pby;
  bool           wide;                /* the chooser: the whole screen darker */
} Gb2Pnl;

static Gb2Pnl* gb2p_host(void* vc) { return (Gb2Pnl*)gbmaplist_host(vc); }

static void gb2p_frame(void* vc) { (void)vc; }   /* no sprites to keep alive on this screen */

static const char* gb2p_place(void* vc, int* x, int* y) {
  Gb2Pnl* h = gb2p_host(vc);
  *x = *h->cbx * 2; *y = *h->cby * 2;            /* steps, as the lists' own cells are */
  return h->st->pl;
}

/* -1 unreadable, 0 another map (nothing done), 1 done, -2 the old map is gone. load=true switches the map: that reads the ROM and
 * paints into the shell's cells only; nothing reaches the screen until the panel's erase flushes (no drawing during a transfer). */
static int gb2p_follow(void* vc, int list, int k, bool load) {
  Gb2Pnl* h = gb2p_host(vc);
  GbMap2State* st = h->st;
  GbMlAim t;
  if (!gbmaplist_target(vc, list, k, &t)) return -1;
  if (!gbmap2_on(st, t.group, t.num)) {
    if (!load) return 0;
    GbMap2Map nm;
    if (!rgm2_map(&st->g, t.group, t.num, &nm)) return -1;
    bool ok = gbmap2_switch_map(h->gs, st, &nm);
    if (st->dead) return -2;
    if (!ok) return -1;
    gbmk2_build(h->s, h->game, st, h->mk);
  }
  *h->cbx = clampi(gbmap_block_of(t.x), 0, st->map.width - 1);
  *h->cby = clampi(gbmap_block_of(t.y), 0, st->map.height - 1);
  gbmap2_follow(h->gs, st, h->meta, *h->cbx, *h->cby);
  gbscr_mark_all_dirty(h->gs);
  return 1;
}

static void gb2p_leave(void* vc) { (void)vc; gbglove_dialog_hide(); }   /* Mode 3 already: the first scan's progress line just draws */
static void gb2p_back(void* vc) { (void)vc; s_flush_keys(); }   /* the next erase puts the map back */
static void gb2p_widen(void* vc, bool wide) { gb2p_host(vc)->wide = wide; }

/* A modal dialog over the panel (title, up to 4 lines, the prompt): the Mode-3 UI; the next erase puts the map back. */
static bool gb2p_ask(void* vc, const char* title, const char* const* lines, int nl, bool yesno) {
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
static void gb2p_erase(void* vc, int x, int y, int w, int hh) {
  (void)x; (void)y; (void)w; (void)hh;             /* Gen 3 only ever asks for the whole screen */
  Gb2Pnl* h = gb2p_host(vc);
  gbglove_panel(h->wide);                        /* B541: a dialog hid the glove; B567: it also stays off the panel's text */
  if (gbmaplist_take_flipped(vc)) gbmk2_build(h->s, h->game, h->st, h->mk);
  h->st->hud_a[0] = 0; h->st->hud_b[0] = 0;       /* the view's cell lines sit under the panel's own text: the panel shows none (the view re-syncs them on return) */
  gbmap2_paint(h->gs, h->st, h->meta, h->st->ts.meta_len);
  gbscr_mark_all_dirty(h->gs);
  gbscr_flush(h->gs, 0);
  gbmap2_overlay(h->st, h->mk, h->group, h->number, h->pbx, h->pby, *h->cbx, *h->cby, false);
  if (h->wide) gbscr_dim_rect(0, 0, 240, 160, 3);
  else {   /* B509-F1: the A2 shape, as gb1p_erase: block dim, key-label column, header strip and legend strip solid */
    gbscr_dim_rect(0, 0, PDNA_A2_DIM_W, PDNA_A2_DIM_H, 2);
    ui_fill_rect(0, 0, 36, PDNA_A2_DIM_H, RGB15(1, 2, 4));
    ui_fill_rect(0, 0, 240, 16, RGB15(1, 2, 4));
    ui_fill_rect(0, PDNA_A2_DIM_H, 240, 160 - PDNA_A2_DIM_H, RGB15(1, 2, 4));
  }
  tte_set_ink(RGB15(31, 31, 31));
}

#define G2P_RGB(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))
/* B509-R1: the A2 colours in the bitmap, as Gen 1's gb1p_put: one tte ink per run (white, green, amber, red, cyan, grey), the dot a small filled square. */
static void gb2p_put(void* vc, int cx, int cy, const char* s, int col) {
  (void)vc;
  static const u16 k_rgb[MLF_COLORS] = { G2P_RGB(31, 31, 31), G2P_RGB(12, 28, 12), G2P_RGB(31, 23, 3), G2P_RGB(31, 9, 8), G2P_RGB(8, 27, 31), G2P_RGB(20, 20, 22) };
  const u16 ink = k_rgb[(unsigned)col < MLF_COLORS ? col : 0];
  tte_set_ink(ink);
  for (int i = 0; s[i]; i++) {
    const int x = (cx + i) * 8, y = cy * 8;
    if (s[i] == 0x7f) ui_fill_rect(x + 2, y + 2, 4, 4, ink);
    else if (s[i] != ' ') { char b[2] = { s[i], 0 }; if (b[0] == '#') b[0] = '?'; tte_set_pos(x, y); tte_write(b); }
  }
}

static const MlPanelEnv k_gb2p_env = { gb2p_frame, gb2p_follow, gb2p_place, gb2p_leave, gb2p_back, gb2p_widen, gb2p_ask, gb2p_erase, gb2p_put };
enum { GB2P_STAY = 0, GB2P_FULL, GB2P_DEAD };

/* Opens the panel over the shown map and puts the view back in order afterwards. The panel is a 1:1 view: the zoom and the
 * stretched mode are forced off while it is up and restored after. The lists borrow everything past the marker table (the zoom
 * data is idle at 1:1 and restarts at its next level). STAY leaves the view at the row; B, "View: full screen" and a failure
 * return it to where it was opened. */
static int __attribute__((noinline)) gbmap2_panel_run(Gb2Pnl* h, bool can_edit, uint8_t* lend, uint32_t lendlen, Gb2Flips* fl, bool* seen) {
  GbMap2State* st = h->st;
  GbScreen* gs = h->gs;
  const uint8_t og = st->map.group, on = st->map.number;
  const int obx = *h->cbx, oby = *h->cby;
  const uint8_t oz = st->zlv;
  const uint8_t osc = gb_scale_mode;
  if (gb_scale_mode != 0) gbscr_toggle_scale(gs);
  if (st->zlv != 0) gbmap2_set_level(gs, st, h->meta, 0, obx, oby);
  const int ovx = st->vbx, ovy = st->vby;          /* the viewport the panel opened on (at 1:1) */
  h->wide = false;
  uint16_t nf[GB2FL_MAX];
  int nn = 0;
  int r = gbmaplist_panel(h->s, can_edit, &st->g, og, on, !*seen, lend, lendlen, h, &k_gb2p_env, nf, (int)GB2FL_MAX, &nn, &fl->warned);
  *seen = true;
  gbmap2_flips_join(h->s, fl, nf, nn);
  if (st->dead) return GB2P_DEAD;
  if (r != MLP_STAY) {                           /* B, full screen, nothing to show: back to where it was opened */
    if (!gbmap2_on(st, og, on)) {
      GbMap2Map nm;
      if (!rgm2_map(&st->g, og, on, &nm) || !gbmap2_switch_map(gs, st, &nm)) return GB2P_DEAD;
    }
    *h->cbx = obx; *h->cby = oby;
    (void)gbmap2_pan_to(gs, st, h->meta, ovx, ovy);   /* the opening viewport, not just a pan that keeps the cursor in view */
  }
  gbmk2_build(h->s, h->game, st, h->mk);
  if (oz != 0) gbmap2_set_level(gs, st, h->meta, oz, *h->cbx, *h->cby);
  if (osc != 0 && gb_scale_mode == 0) gbscr_toggle_scale(gs);
  s_flush_keys();
  if (r == MLP_FAIL) snd_deny();
  gbmap2_paint(gs, st, h->meta, st->ts.meta_len);
  gbscr_mark_all_dirty(gs);
  return r == MLP_FULL ? GB2P_FULL : GB2P_STAY;
}

/* The viewer: draws the current map, runs the placing cursor, and returns the pick (if any)
 * in `pick`. noinline so ITS frame (GbMap2State is big) is gone before the place tail runs. */
/* P472-PN1: the view's one blockset read goes through this wrapper so the dispatch is a struct-field load (RomGbMap2.read @0) in
 * every variant; as a bare st.g.read the compiler spilled the pointer to the stack on delta and the stack walker lost the target. */
static bool __attribute__((noipa)) gbmap2_rd(const RomGbMap2* g, uint32_t off, void* buf, uint32_t n) {
  return g->read(g->ctx, off, buf, n);
}

static void __attribute__((noinline)) gbmap2_view(GbSession* s, bool can_edit, GbMap2Pick* pick, const GbMlAim* aim, Gb2Flips* fl) {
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
  if (aim && aim->set) { group = aim->group; number = aim->num; px = aim->x; py = aim->y; }   /* a lists jump (view-only) or a region pick (PLACE kept): that map; the caller sets can_edit */

  uint32_t shell_need = gbscr_tail_need(PDNA_GEN2, 0, 0);
  uint32_t scratch_len = ROM_GBMAP2_SCRATCH_MIN > GBMAP2_META_CACHE_BYTES
                          ? ROM_GBMAP2_SCRATCH_MIN : GBMAP2_META_CACHE_BYTES;
  /* Locate-scan scratch and the blockset cache are used SEQUENTIALLY
   * (locate fully finishes before the first blockset read, same argument
   * pdna_gbmap.c makes for Gen 1) so they SHARE `scratch_len` bytes; the
   * decompressed GFX cache is held SEPARATELY because it must stay
   * resident WHILE the blockset cache is also in use during painting
   * (design doc's own "Grilling 2026-09-11" A7 correction). */
  /* P472-PN1: the layout puts everything the panel needs while it is up first (the blockset cache on the shell's scratch bytes, which
   * are free once gbscr_open returns; the font; the GFX cache; the viewport's block ids; the marker table) and the zoom data
   * after it. The panel forces 1:1, so the zoom data is idle then: the lists borrow everything past the marker table. */
  uint8_t* tail = gb12_arena_tail(GB12_ARENA_TAIL_SLACK);   /* the whole slack: the panel's lists borrow what the view does not hold */

  GbScreen gs;
  const char* reason = 0;
  gbscr_loading();
  bool ok = gbscr_open(PDNA_GEN2, &gs, tail, shell_need, 0, 0, &reason);
  if (!ok) {
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, reason ? reason : PDNA_GBSCR_REASON_UNAVAILABLE, 0);
    return;
  }

  /* P472-W5D (F8 "Gold HUD text garbled", real bug from PN1's re-layout): gbscr_cache_plan() puts the FONT at tail[0..1,024) (ram_off 0),
   * so the scratch / blockset cache may not start at `tail`: it overwrote the font and every HUD glyph came out as junk tiles. The free
   * bytes are the scan scratch's remainder, tail[shell_need - scratch_len ..) up to the GFX cache at tail + shell_need (scratch_len =
   * ROM_GBUI_SCRATCH_MIN, so that start is exactly the end of the font). */
  _Static_assert(GBMAP2_META_CACHE_BYTES <= ROM_GBUI_SCRATCH_MIN && ROM_GBMAP2_SCRATCH_MIN <= ROM_GBUI_SCRATCH_MIN, "the blockset cache fits the scan scratch's remainder");
  uint8_t* meta_cache = tail + (shell_need - scratch_len);   /* scratch, then blockset cache: past the font, ends at the GFX cache */
  uint8_t* gfx_cache   = tail + shell_need;                 /* decompressed GFX, held separately */

  GbMap2State st;
  memset(&st, 0, sizeof st);
  st.ed = can_edit;
  st.block_ids = gfx_cache + GBMAP2_GFX_CACHE_BYTES;         /* GBMAP2_VB_CELLS B: the viewport's block ids */
  GbMk2Buf* mk = (GbMk2Buf*)(((uintptr_t)(st.block_ids + GBMAP2_VB_CELLS) + 3u) & ~(uintptr_t)3u);   /* P472-B2-B: 4-aligned */
  memset(mk, 0, sizeof *mk);
  uint8_t* lend = (uint8_t*)mk + sizeof *mk;                 /* P472-PN1: from here on the panel's lists borrow the tail */
  uint8_t* zoom_tiles  = (uint8_t*)(((uintptr_t)lend + 3u) & ~(uintptr_t)3u);   /* P472-Z1-A: reduced tiles for 1/2 and 1/4 */
  uint8_t* zoom_slots  = zoom_tiles + GBMZ_TILES_BYTES;        /* their palette slots */
  const uint32_t lendlen = (uint32_t)(tail + GB12_ARENA_TAIL_SLACK - lend);
  st.bw = VBW; st.bh = VBH; st.zlv = 0;
  gbmz_cache_reset(&st.zc, zoom_tiles, zoom_slots, 0);
  st.meta_buf = meta_cache; st.gfx_buf = gfx_cache; st.scratch_len = scratch_len;   /* P472-B2: a seam reloads the tileset in place */

  bool fil_opened = false;        /* did we manage to open SOME ROM file at all */
  bool title_ok = false;          /* the ROM's own header title matches the save's game */
  bool located = false;           /* rgm2_open() succeeded */

  GbmapRom2 rom;
  uint32_t romsz = 0;
  const int rom_rc = gbmap2_rom_open(&rom, want_crystal, &romsz);
  fil_opened = rom_rc != GM2R_NONE;
  title_ok = rom_rc == GM2R_OK;
  /* B568: one ROM pass for everything this screen locates: the map tables, the colour tables (st.colour) and the place names
   * (P472-W5D, st.tn: fail-closed, the number shows). */
  if (title_ok) located = gbj2_open(&st.g, &st.colour, &st.tn, gbmap2_rom_read, &rom, romsz, meta_cache, scratch_len);

  bool map_ok = located && rgm2_map(&st.g, group, number, &st.map) &&
                rgm2_tileset(&st.g, st.map.tileset_id, &st.ts);

  gbmap2_rom_close(&rom);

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

  if (!gbmap2_rom_reopen(&rom)) {
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, "Could not reopen the ROM.", 0);
    return;
  }
  st.g.read = gbmap2_rom_read;
  st.g.ctx = &rom;

  gbmap2_place_set(&st);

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
                 gbmap2_rd(&st.g, st.ts.meta_off, meta_cache, st.ts.meta_len);

  if (gfx_len == 0 || !meta_ok) {
    gbmap2_rom_close(&rom);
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
  st.vbx = clampi(block_px - st.bw / 2, gbmap2_vmin_x(&st), gbmap2_vmax_x(&st));
  st.vby = clampi(block_py - st.bh / 2, gbmap2_vmin_y(&st), gbmap2_vmax_y(&st));

  bool placing = false, want_place = false, want_lists = false;
  bool panel_now = pick->open_panel;   /* P472-PN1 */
  Gb2Pnl pnl;
  memset(&pnl, 0, sizeof pnl);
  pnl.s = s; pnl.gs = &gs; pnl.st = &st; pnl.meta = meta_cache; pnl.mk = mk; pnl.game = game; pnl.group = group; pnl.number = number;
  int hold = 0; bool fresh = true;   /* P472-Z1-A: the D-pad glide (s_wait_glide) */
  uint8_t want_act = GB2ACT_NONE; uint16_t want_flag = 0;
  const uint16_t home_mid = gbmap2_mid(group, number);   /* the save's own map; SEL jumps between it and the away spot's map */
  uint16_t caway_mid = home_mid;
  int cur_bx = block_px, cur_by = block_py;   /* P472-B2-B: the cursor, in both modes (Gen 1's shape): the D-pad moves it, the viewport follows */
  GbJump2 cjump = { block_px, block_py, 0, 0, true, false };     /* SEL: the cursor's own home/away */
  pnl.cbx = &cur_bx; pnl.cby = &cur_by;
  /* P472-M1: A PLACE (only when can_edit), B BACK, SEL JUMP; L/R zoom is the hint in the body. */
  const char* const kLegendPlain[4] = { can_edit ? PDNA_GBSCR_ACT_PLACE : 0,
                                         PDNA_GBSCR_ACT_BACK, PDNA_GBSCR_ACT_JUMP, PDNA_GBSCR_ACT_LISTS };
  /* Zoom and jump do not apply while the cursor owns the D-pad, so the legend drops them there. */
  const char* const kLegendPlacing[4] = { PDNA_GBSCR_ACT_PLACE, PDNA_GBSCR_ACT_BACK, 0, 0 };
  gbscr_set_legend(&gs, kLegendPlain);

  /* A return from a marker switch or the lists: the view reopens on the map and block its cursor stood on. */
  if (pick->rvalid) {
    GbMap2Map rm;
    if ((pick->cgroup == st.map.group && pick->cnum == st.map.number) ||
        (rgm2_map(&st.g, pick->cgroup, pick->cnum, &rm) && gbmap2_switch_map(&gs, &st, &rm))) {
      cur_bx = clampi(pick->cbx, 0, st.map.width - 1); cur_by = clampi(pick->cby, 0, st.map.height - 1);
      cjump.at_home = gbmap2_on(&st, group, number) && cur_bx == block_px && cur_by == block_py;
      caway_mid = gbmap2_mid(st.map.group, st.map.number);
      st.vbx = clampi(cur_bx - st.bw / 2, gbmap2_vmin_x(&st), gbmap2_vmax_x(&st));
      st.vby = clampi(cur_by - st.bh / 2, gbmap2_vmin_y(&st), gbmap2_vmax_y(&st));
    }
  }
  gbmap2_load_viewport_blocks(&st);
  gbmk2_build(s, game, &st, mk);
  (void)gbmk2_hud_sync(&st, mk, s, game, cur_bx, cur_by);
  gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);
  gbglove_on();   /* B522-F: the glove sprite is the cursor; gbglove_off on the one exit below */

  for (;;) {
    gbglove_hide();   /* B522-F: first, before any dispatch or redraw: no sub-screen draws under a stale sprite */
    if (st.dead) { want_place = false; want_lists = false; want_act = GB2ACT_NONE; break; }   /* a seam reload failed twice: nothing valid to show */
    if (mk->group != st.map.group || mk->number != st.map.number) gbmk2_build(s, game, &st, mk);   /* a seam, a jump or a door changed the shown map */
    if (gbmk2_hud_sync(&st, mk, s, game, cur_bx, cur_by)) { gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len); gbscr_mark_all_dirty(&gs); }
    gbscr_flush(&gs, 0);

    gbmap2_overlay(&st, mk, group, number, block_px, block_py, cur_bx, cur_by, placing);
    gbmap2_glove(&st, mk, cur_bx, cur_by);   /* B522-F: after the overlay; the panel below keeps the glove (hover frozen) */

    if (panel_now) {   /* P472-PN1: START on an empty tile, or the info page's START (open_panel) */
      panel_now = false;
      pnl.pbx = block_px; pnl.pby = block_py;
      int pr = gbmap2_panel_run(&pnl, can_edit, lend, lendlen, fl, &pick->seen);
      if (pr == GB2P_DEAD || st.dead) { want_place = false; want_lists = false; want_act = GB2ACT_NONE; break; }
      cjump.at_home = gbmap2_on(&st, group, number) && cur_bx == block_px && cur_by == block_py;
      caway_mid = gbmap2_mid(st.map.group, st.map.number);
      if (pr == GB2P_FULL) { want_lists = true; break; }   /* the chooser's "View: full screen": close the view, the full lists open */
      (void)gbmk2_hud_sync(&st, mk, s, game, cur_bx, cur_by);
      gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);
      gbscr_mark_all_dirty(&gs);
      fresh = true; hold = 0;
      continue;
    }

    u16 move_mask = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;   /* L/R/SEL play their own blip or the refusal */
    u16 k = s_wait_glide(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R | KEY_B | KEY_SELECT | KEY_A | KEY_START,
                         move_mask, &hold, &fresh);
    gbglove_hide();   /* B522-F: a key was taken; the dialogs and sub-screens it opens draw without the sprite */
    if (st.seam_note) {   /* the note rows sit over the map until the next key */
      st.seam_note = false;
      gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);
      gbscr_mark_all_dirty(&gs);
    }
    /* Gen 3 (pdna_map.c:1679): one tap moves ONE block; only a held D-pad scales its step with the zoom, so every block
     * stays reachable and the screen speed stays the same at every level. */
    const int sstep = fresh ? 1 : (1 << st.zlv);

    if (!placing) {
      if (k & KEY_B) break;
      /* P472-B2-B: START on a marker switches it (a ball or hidden item: the break-out, run after the shell is gone, as PLACE
       * is) or opens the door's map; on nothing it opens the lists. Read-only is the same break-out with a deny. */
      if (k & KEY_START) {
        const GbMk2* m = gbmk2_at(mk, cur_bx, cur_by);
        if (m && m->kind == GBMK2_DOOR) {
          GbMap2Map nm; GbMap2Events dev;
          if (m->a == 0xFFu || !rgm2_map(&st.g, m->a, m->b, &nm) || !gbmap2_switch_map(&gs, &st, &nm)) { snd_deny(); continue; }
          snd_ok();
          gbmk2_build(s, game, &st, mk);
          cur_bx = 0; cur_by = 0;
          if (rgm2_events(&st.g, nm.group, nm.number, &dev) && m->c >= 1u && m->c <= dev.n_warps) {   /* the game's own warp_to: 1-based */
            for (uint8_t i = 0; i < mk->n; i++)
              if (mk->mk[i].kind == GBMK2_DOOR && mk->mk[i].i == (uint8_t)(m->c - 1u)) { cur_bx = mk->mk[i].sx >> 1; cur_by = mk->mk[i].sy >> 1; break; }
          }
          cur_bx = clampi(cur_bx, 0, st.map.width - 1); cur_by = clampi(cur_by, 0, st.map.height - 1);
          cjump.at_home = false; caway_mid = gbmap2_mid(st.map.group, st.map.number);
          gbmap2_follow(&gs, &st, meta_cache, cur_bx, cur_by);
          (void)gbmk2_hud_sync(&st, mk, s, game, cur_bx, cur_by);
          gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);
          gbscr_mark_all_dirty(&gs);
          continue;
        }
        if (m && gbmk2_switchable(m)) {
          if (!can_edit) want_act = GB2ACT_DENY;
          else { want_act = GB2ACT_FLIP; want_flag = m->flag; }
          break;
        }
        if (m) { snd_deny(); continue; }   /* a person, or a ball nothing hides: nothing to switch, and no lists on top of it */
        panel_now = true;    /* P472-PN1: the lists as the see-through panel over the map (Gen 3's START on an empty tile) */
        continue;
      }
      if ((k & KEY_L) && gbmap2_at_region_rung(&st)) {
        if (gbmap2_region_view(&gs, &st, meta_cache, kLegendPlain, pick, cur_bx, cur_by)) break;
        continue;
      }
      if (k & (KEY_L | KEY_R)) { gbmap2_zoom(&gs, &st, meta_cache, (k & KEY_R) != 0, cur_bx, cur_by); continue; }
      if (k & KEY_A) {
        if (!can_edit) { snd_deny(); continue; }
        placing = true; st.placing = true;   /* the placing cursor starts where the plain one stands */
        gbmap2_paint(&gs, &st, meta_cache, st.ts.meta_len);   /* drop the L/R zoom hint */
        gbscr_set_legend(&gs, kLegendPlacing);
        gbscr_mark_all_dirty(&gs);   /* the cursor frame is direct framebuffer pixels: only a dirty repaint erases it */
        continue;
      }
    } else {
      /* placing: the same cursor; B leaves placing; A on the player's own block is a no-op; A elsewhere freezes the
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
    }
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
        if (r == GBSEAM2_OFF) { gbmap2_seam_note(&gs); st.seam_note = true; }
      }
      continue;
    }
    if (ncx == cur_bx && ncy == cur_by) continue;
    cur_bx = ncx; cur_by = ncy;
    cjump.at_home = gbmap2_on(&st, group, number) && cur_bx == block_px && cur_by == block_py;
    gbmap2_follow(&gs, &st, meta_cache, cur_bx, cur_by);
    gbscr_mark_all_dirty(&gs);   /* the cursor moved: a repaint erases the stale outline */
  }

  pick->act = want_act; pick->flag = want_flag;
  pick->rvalid = true; pick->cgroup = st.map.group; pick->cnum = st.map.number; pick->cbx = cur_bx; pick->cby = cur_by;
  pick->lists = want_lists;
  if (want_place) {   /* walkability resolved while the ROM is still open (advisory only) */
    pick->want = true;
    pick->group = st.map.group; pick->number = st.map.number;   /* the map the cursor stood on */
    pick->save_group = group; pick->save_number = number;        /* the save's own */
    pick->width = st.map.width; pick->height = st.map.height;
    pick->bx = cur_bx; pick->by = cur_by;
    pick->not_walkable = gbmap2_block_not_walkable(&st, cur_bx, cur_by);
  }

  gbmap2_rom_close(&rom);
  gbglove_off();   /* B522-F: OBJ back off before the shell closes (the box screen turns it on itself) */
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
  bool located = false;
  GbmapRom2 rom; uint32_t romsz = 0;
  const int rom_rc = gbmap2_rom_open(&rom, want_crystal, &romsz);
  const bool opened = rom_rc != GM2R_NONE, title_ok = rom_rc == GM2R_OK;
  if (opened && !rom.fused) {   /* a fused ROM has no file name to show */
    const char* b = rom.path;
    for (const char* q = rom.path; *q; q++) if (*q == '/') b = q + 1;
    int i = 0;
    for (; b[i] && i < (int)sizeof out->rom - 1; i++) out->rom[i] = b[i];
    out->rom[i] = 0;
  }
  if (title_ok) located = gbmap2_open_cached(&g, cache, gbmap2_rom_read, &rom, romsz, scratch);
  if (!opened)        out->err = PDNA_GBINFO_NO_ROM;   /* B567: no ROM for this save */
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
  gbmap2_rom_close(&rom);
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
  bool located = false, jumped = false;
  GbmapRom2 rom; uint32_t romsz = 0;
  if (gbmap2_rom_open(&rom, want_crystal, &romsz) == GM2R_OK)
    located = gbmap2_open_cached(&g, cache, gbmap2_rom_read, &rom, romsz, scratch);
  if (scratch) gb12_arena_tail_release();
  if (located) jumped = gbmaplist_run(s, can_edit, &g, cg, cn, fresh, aim);
  gbmap2_rom_close(&rom);
  if (!located) { snd_deny(); s_msg("MAP LISTS", UI_WARN, "This ROM could not be read.", 0); }
  return jumped;
}

void pdna_gbmap_gen2(GbSession* s, bool can_edit) {
  if (!s || s->gen != GB_GEN2) return;
  /* P472-M1: the info page first (as Gen 3's); A opens the view, START the map lists (part B), B in the view returns
   * here, B on the page leaves. A lists jump opens the view on the target map VIEW-ONLY (no PLACE); B from that view
   * returns to the info page. `cache` keeps the ROM-anchor scan across returns (see gbmap2_open_cached). The bounds
   * are guards: every pass waits on a keypress. */
  maplist_visit_reset();                           /* B509-R1: the lists keep their filters (and "this map") for THIS visit only, as Gen 3's map_view */
  RomGbMap2 cache; memset(&cache, 0, sizeof cache);
  bool lists_seen = false;
  Gb2Flips fl; memset(&fl, 0, sizeof fl);
  for (int visit = 0; visit < 1000; visit++) {
    GbMapInfo info;
    if (!cache.ok) gbscr_loading();   /* B567: the first page scans the ROM; later ones take the kept result */
    gbmap2_info(s, &info, &cache);
    int ans = gbmapinfo_page(&info);
    GbMlAim aim; memset(&aim, 0, sizeof aim);
    bool first_panel = false;
    if (ans == GBMAPINFO_LISTS) first_panel = true;   /* P472-PN1: START on the page opens the view with the panel up (Gen 3's own entry) */
    else if (ans != GBMAPINFO_VIEW) return;
    GbMap2Pick pick;
    memset(&pick, 0, sizeof pick);
    bool vonly = false;                            /* set only by a lists jump: the rest of the visit is view-only (a region pick keeps PLACE) */
    for (int in = 0; in < 1000; in++) {            /* the view; START in it switches a marker or opens the lists and comes back */
      GbMap2Pick back = pick;                      /* where the cursor stood, handed to the next pass */
      memset(&pick, 0, sizeof pick);
      pick.open_panel = first_panel; first_panel = false;
      pick.rvalid = back.rvalid; pick.cgroup = back.cgroup; pick.cnum = back.cnum; pick.cbx = back.cbx; pick.cby = back.cby;
      pick.seen = lists_seen;
      gbmap2_view(s, can_edit && !vonly, &pick, aim.set ? &aim : 0, &fl);
      lists_seen = pick.seen;
      bool placed = false;
      if (pick.want) { gbmap2_flips_commit(s, &fl); placed = gbmap2_do_place(s, &pick, &cache); }   /* only reachable with can_edit and not view-only */
      if (pick.want && !placed) continue;          /* declined or refused: stay on the map, the cursor carried (Gen 3) */
      if (pick.act == GB2ACT_FLIP) gbmap2_flip(s, &fl, pick.flag);
      else if (pick.act == GB2ACT_DENY) { snd_deny(); s_msg(k_gm2_cantwrite_t, UI_WARN, app_can_edit() ? PDNA_GBMAP_VIEWONLY_WHY : app_readonly_why(), 0); }
      if (pick.region) {                           /* P472-Z1-C: a region-view pick: that map, view-only */
        aim = (GbMlAim){ true, pick.rgroup, pick.rnum, 0, 0 };   /* a region pick keeps PLACE (vonly stays as it was), as Gen 1 and Gen 3 */
        pick.rvalid = false;
        continue;
      }
      if (pick.lists) {
        gbmap2_flips_commit(s, &fl);               /* the lists keep their own touched mask; commit this one first */
        GbMlAim next;
        uint8_t cg = aim.set ? aim.group : info.group, cn = aim.set ? aim.num : info.num;
        bool jumped = gbmap2_lists(s, can_edit, &cache, cg, cn, !lists_seen, &next);
        lists_seen = true;
        if (jumped) { aim = next; vonly = true; pick.rvalid = false; }
        continue;
      }
      if (!pick.act) break;                        /* B, or a placed character: back to the info page */
    }
    gbmap2_flips_commit(s, &fl);
  }
}

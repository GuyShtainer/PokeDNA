/* BACKLOG #91 M1 -- Gen-1 MAP screen (read-only, current map only). See
 * pdna_gbmap.h for the scope. */
#include <tonc.h>
#include <string.h>

#ifndef PDNA_DELTA
#include "ff.h"               /* FIL, f_open/f_lseek/f_read/f_close, FA_READ   */
#endif

#include "pdna_gbmap.h"
#include "rom_gbmap.h"
#include "gb1_warp.h"         /* gb1warp_check/gb1warp_coord (BACKLOG #91 M3), P472-X3 cross-map build/apply */
#include "gb_riskymap.h"      /* P472-B1: gbrisky_state/map/joined (every warning before the confirm) */
#include "gb_fields.h"
#include "pdna_gbscreen.h"
#include "pdna_gbmapinfo.h"   /* P472-M1: the info page that opens the screen */
#include "pdna_gbmaplist1.h"   /* P472-M2-B: the Gen-1 map lists */
#include "pdna_gen12.h"       /* gb12_arena_tail/gb12_arena_tail_release, gb_persist */
#include "pdna_origin_art.h"  /* PDNA_GEN1                                    */
#include "pdna_app.h"         /* msg_wait, app_gb_rom_path, app_current_save_*, app_confirm */
#include "gb_art_source.h"    /* GB_ROM_PATH_MAX, gb_rom_path_beside          */
#include "pdna_layout.h"      /* PDNA_GBSCR_ACT_*/
#include "ui.h"
#include "snd.h"

#ifdef PDNA_DELTA
#include "fused_gb.h"
#endif

static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static void s_msg(const char* title, u16 ink, const char* l1, const char* l2) {
  msg_wait(title, ink, l1, l2);
}

/* ---------------------------------------------------------------- ROM I/O */
#ifndef PDNA_DELTA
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
#endif

/* ------------------------------------------------------------ view state */
#define VBW 5   /* viewport width, in BLOCKS (5*4 = 20 tiles == GBSCR_COLS)  */
#define VBH 5   /* viewport height, in BLOCKS (5*4 = 20 tiles, clipped to
                 * GBSCR_ROWS=18 -- the bottom 2 tile rows of the 5th block
                 * row are simply never iterated)                            */
#define MAPTILE_CACHE_TILES 256
#define MAPTILE_CACHE_BYTES (MAPTILE_CACHE_TILES * 16u)   /* 4,096 -- design's own budget */
#define GBMAP_ZOOM_HINT_COL 10   /* "D-PAD PAN" takes columns 0..8, "L/R ZOOM" 10..17 of 20 */

typedef struct {
  RomGbMap1     g;
  GbMap1Header  hdr;
  GbMap1Tileset ts;
  int           vbx, vby;      /* viewport origin, in BLOCKS               */
  uint8_t       block_ids[VBW * VBH];   /* this viewport's own block ids    */
  uint8_t       tile_seen[MAPTILE_CACHE_TILES];   /* decoded-this-visit set */
  bool          placing;       /* P472-M1: L/R zoom is inert while placing, so the hint hides */
} GbMapState;

/* Read the VBW*VBH block ids for the CURRENT viewport into st->block_ids
 * (out-of-map positions get block id 0xFF, which never decodes -- the
 * render loop treats it as BLANK). One 1-byte read per in-bounds cell,
 * bounded at VBW*VBH == 25 reads, never the whole map. */
static void gbmap_load_viewport_blocks(GbMapState* st) {
  memset(st->block_ids, 0xFF, sizeof st->block_ids);
  for (int by = 0; by < VBH; by++) {
    int mby = st->vby + by;
    if (mby < 0 || mby >= st->hdr.height) continue;
    for (int bx = 0; bx < VBW; bx++) {
      int mbx = st->vbx + bx;
      if (mbx < 0 || mbx >= st->hdr.width) continue;
      uint8_t id = 0xFF;
      st->g.read(st->g.ctx, st->hdr.blocks_off + (uint32_t)mby * st->hdr.width + (uint32_t)mbx, &id, 1);
      st->block_ids[by * VBW + bx] = id;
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

/* Paint the whole 20x18 canvas from st->block_ids + the tileset's blockset,
 * lazily decoding any newly-seen tile id into `maptiles`. */
static void gbmap_paint(GbScreen* gs, GbMapState* st, uint8_t* maptiles) {
  for (int sy = 0; sy < GBSCR_ROWS; sy++) {
    int by = sy / 4, ty = sy % 4;
    for (int sx = 0; sx < GBSCR_COLS; sx++) {
      int bx = sx / 4, tx = sx % 4;
      uint8_t block_id = st->block_ids[by * VBW + bx];
      if (block_id == 0xFF) { gbscr_cell(gs, sx, sy, GBSCR_SRC_BLANK, 0); continue; }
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
  char hud[12];   /* P472-B1: the shown map's id (it can be a neighbour of the save's own map) */
  siprintf(hud, k_gbm_hud_fmt, (unsigned)st->hdr.map_id);
  gbscr_text(gs, 0, 0, hud);
  gbscr_text(gs, 0, GBSCR_ROWS - 1, PDNA_GBMAP_HINT);
  if (!st->placing) gbscr_text(gs, GBMAP_ZOOM_HINT_COL, GBSCR_ROWS - 1, PDNA_GBMAP_HINT_ZOOM);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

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
} Gb1Pick;

/* P472-B1 (S0-MOVE): file-local strings the shared layout does not hold. */
static const char k_gbm_lastmap_l1[] = "Leaving by the door may glitch; place again from here.";   /* S0-MOVE: a warn body, 2 x 184 px */
static const char k_gbm_cantwrite_t[] = "READ-ONLY";                                              /* S0-MOVE */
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
static void gbmap_place_in(GbSession* s, const Gb1Pick* p) {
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
    return;
  }
  if (!gb_hold_commit("gb1 teleport")) return;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, PDNA_GBMAP_PLACED_L1, PDNA_GBMAP_PLACED_L2);
  if (have_snap) gbmap_undo_in(s, snap, warp_snap);   /* undo offer gated on having the snapshot (D3) */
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
static int __attribute__((noinline)) gbmap_xbuild(GbSession* s, const Gb1Pick* p, Gb1XMem* m) {
  uint32_t spr_off = gbf_off(GBF_G_RED, GBF_G1_SPRITE_STATE);
  uint32_t map_off = gbf_off(GBF_G_RED, GBF_MAP_ID);
  uint8_t old_map = 0;
  if (!spr_off || !map_off || gbs_read_field(s, spr_off, m->old_sprites, sizeof m->old_sprites) != GBS_OK ||
      gbs_read_field(s, map_off, &old_map, 1) != GBS_OK) return GB1XW_ARG;
  memset(&m->g, 0, sizeof m->g);
  memset(&m->x, 0, sizeof m->x);
  int rc = GB1XW_ARG;
#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  if (gbmap_resolve_path(path, (int)sizeof path) && f_open(&fil, path, FA_READ) == FR_OK) {
    FSIZE_t fsz = f_size(&fil);
    uint32_t romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
    if (rgm1_open(&m->g, gbmap_sd_read, &fil, romsz, m->scratch, sizeof m->scratch) &&
        rgm1x_open(&m->x, &m->g, m->scratch, sizeof m->scratch))
      rc = gb1xwarp_build(&m->g, &m->x, p->map_id, (int16_t)p->bx, (int16_t)p->by, m->old_sprites, old_map, &m->build);
    f_close(&fil);   /* the build is done: it was the last ROM read */
  }
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  FusedGbSlice slice = { 0, 0 };
  if (fused_gb_rom(PDNA_GEN1, &base, &romsz)) {
    slice.base = base; slice.size = romsz;
    if (rgm1_open(&m->g, fused_gb_slice_read, &slice, romsz, m->scratch, sizeof m->scratch) &&
        rgm1x_open(&m->x, &m->g, m->scratch, sizeof m->scratch))
      rc = gb1xwarp_build(&m->g, &m->x, p->map_id, (int16_t)p->bx, (int16_t)p->by, m->old_sprites, old_map, &m->build);
  }
#endif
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
static void gbmap_place_cross_run(GbSession* s, const Gb1Pick* p, Gb1XMem* m) {
  int rc = gbmap_xbuild(s, p, m);
  if (rc != GB1XW_OK) {
    snd_deny();
    if (rc == GB1XW_OUT_OF_BOUNDS) s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    else s_msg("MAP", UI_WARN, k_gbm_nobuild_l1, k_gbm_nothing_l2);
    return;
  }
  /* An indoor target with no door map in the ROM: a warning, never a refusal. */
  if ((m->build.flags & GB1X_FLAG_LASTMAP_UNKNOWN) && !app_confirm(PDNA_GBRISK_TITLE, k_gbm_lastmap_l1)) return;
  char l1[80];
  gbmap_confirm_line(l1, (int)sizeof l1, p, true);
  if (!app_confirm(PDNA_GBMAP_XCONFIRM_TITLE, l1)) return;

  GbsStatus wst = GBS_OK;
  int arc = gb1xwarp_apply(s, &m->build, &m->snap, &wst);
  if (arc != GB1XW_OK) {
    gb_rollback();   /* a refused write may leave a VALID half-edit resident: discard it, never gbs_finish/save it */
    snd_deny();
    s_msg(PDNA_GBEDIT_REFUSED_TITLE, UI_WARN, arc == GB1XW_WRITE ? gbs_status_text(wst) : k_gbm_nowrite_l1, k_gbm_nothing_l2);
    return;
  }
  if (!gb_hold_commit("gb1 teleport")) return;   /* gb_persist already messaged + rolled back */
  s_msg("PLACED", UI_OK, PDNA_GBMAP_PLACED_L1, PDNA_GBMAP_PLACED_L2);
  gbmap_undo_cross(s, &m->snap);
}

/* Lends the arena tail to gbmap_place_cross_run and gives it back on every exit. */
static void gbmap_place_cross(GbSession* s, const Gb1Pick* p) {
  uint8_t* tail = gb12_arena_tail((uint32_t)sizeof(Gb1XMem));
  if (!tail) {
    snd_deny();
    s_msg("MAP", UI_WARN, PDNA_GBMAP_NOROOM_L1, PDNA_GBMAP_NOROOM_L2);
    return;
  }
  gbmap_place_cross_run(s, p, (Gb1XMem*)(void*)tail);
  gb12_arena_tail_release();
}

/* map-gen1 review D8 / P472-B1: the confirm+write+persist tail, run AFTER the shell is closed (see
 * the KEY_A handler's comment in the view). Order: the Omega gate, the bounds check, the save-state
 * warnings, the not-joined warning (cross-map), then the confirm and ONE write. A risky place
 * WARNS and asks; it never refuses (Q4/Q5/Q7). */
static void gbmap_do_place(GbSession* s, const Gb1Pick* p) {
  if (!s || !p) return;
  if (!app_can_edit()) {   /* the write-site gate: Omega only, before anything is applied */
    snd_deny();
    s_msg(k_gbm_cantwrite_t, UI_WARN, app_readonly_why(), 0);
    return;
  }
  Gb1MapBounds b = { p->map_id, p->width, p->height, true };
  Gb1Warp w = { p->map_id, (int16_t)p->bx, (int16_t)p->by };
  if (gb1warp_check(&b, &w) != GB1W_OK) {
    snd_deny();
    s_msg("CANNOT PLACE", UI_WARN, PDNA_GBMAP_CANNOT_L1, PDNA_GBMAP_CANNOT_L2);
    return;
  }
  bool cross = p->map_id != p->save_map;
  if (!gbmap_warn_state(s)) return;
  if (cross && !gbmap_warn_noroad(p)) return;
  if (cross) { gbmap_place_cross(s, p); return; }
  char l1[80];
  gbmap_confirm_line(l1, (int)sizeof l1, p, false);
  if (!app_confirm(PDNA_GBMAP_CONFIRM_TITLE, l1)) return;
  gbmap_place_in(s, p);
}

/* Move the viewport to (nvbx,nvby), clamped to the map, and repaint when it changed.
 * Returns true when the viewport moved. */
static bool gbmap_pan_to(GbScreen* gs, GbMapState* st, uint8_t* maptiles, int nvbx, int nvby) {
  nvbx = clampi(nvbx, 0, st->hdr.width  > VBW ? st->hdr.width  - VBW : 0);
  nvby = clampi(nvby, 0, st->hdr.height > VBH ? st->hdr.height - VBH : 0);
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
  memset(st->tile_seen, 0, sizeof st->tile_seen);
  st->vbx = 0; st->vby = 0;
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
static int gbmap_dir_key(u16 k) {
  if (k & KEY_RIGHT) return GBMAP_SEAM_E;
  if (k & KEY_LEFT)  return GBMAP_SEAM_W;
  if (k & KEY_DOWN)  return GBMAP_SEAM_S;
  if (k & KEY_UP)    return GBMAP_SEAM_N;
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

/* P472-M1: L/R step the shell's two scales the way Gen 3's zoom steps (R in = stretched, L out =
 * 1:1); at an end the key is refused. */
static void gbmap_zoom(GbScreen* gs, bool zoom_in) {
  if (zoom_in == (gb_scale_mode != 0)) { snd_deny(); return; }
  gbscr_toggle_scale(gs);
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

/* Pan just enough to keep the block (cx,cy) inside the viewport. */
static void gbmap_follow(GbScreen* gs, GbMapState* st, uint8_t* maptiles, int cx, int cy) {
  int nvbx = st->vbx, nvby = st->vby;
  if (cx < st->vbx)             nvbx = cx;
  else if (cx >= st->vbx + VBW) nvbx = cx - VBW + 1;
  if (cy < st->vby)             nvby = cy;
  else if (cy >= st->vby + VBH) nvby = cy - VBH + 1;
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
static void gbmap_jump_to(GbScreen* gs, GbMapState* st, uint8_t* maptiles, GbJump* j, int tx, int ty) {
  if (!gbmap_jump_map(gs, st, maptiles, j)) return;
  (void)gbmap_pan_to(gs, st, maptiles, tx, ty);
}

/* P472-B1: one press = one block, holding glides (pdna_map.c :1634-1639: after 10 held frames a
 * step every 2 frames). `*hold` is the frame count; a fresh press and a seam crossing both reset it,
 * or a still-held D-pad would run straight on over the seam. */
static u16 gbmap_wait(u16 mask, u16 move_mask, int* hold) {
  for (;;) {
    s_vsync();
    u16 k = key_hit(mask);
    if (k) {
      if (k & move_mask) { *hold = 0; snd_move(); }
      else if (k & KEY_B) snd_back();
      return k;
    }
    u16 down = (u16)(key_curr_state() & move_mask);
    if (down && ++*hold > 10) { *hold = 9; snd_move(); return down; }
    if (!down) *hold = 0;
  }
}

static void __attribute__((noinline)) gbmap1_view(GbSession* s, bool can_edit, Gb1Pick* pick) {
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
  uint32_t need = shell_need + extra;
  uint8_t* tail = gb12_arena_tail(need);

  GbScreen gs;
  const char* reason = 0;
  bool ok = gbscr_open(PDNA_GEN1, &gs, tail, shell_need, 0, 0, &reason);
  if (!ok) {
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, reason ? reason : PDNA_GBSCR_REASON_UNAVAILABLE, 0);
    return;
  }

  uint8_t* scratch_or_cache = tail + shell_need;   /* `extra` bytes, reused  */

  GbMapState st;
  memset(&st, 0, sizeof st);

#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  bool fil_open = gbmap_resolve_path(path, (int)sizeof path) &&
                  f_open(&fil, path, FA_READ) == FR_OK;
  bool rom_ok = fil_open;
  uint32_t romsz = 0;
  if (rom_ok) { FSIZE_t fsz = f_size(&fil); romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz; }
  if (rom_ok) rom_ok = rgm1_open(&st.g, gbmap_sd_read, &fil, romsz, scratch_or_cache, ROM_GBMAP_SCRATCH_MIN);
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  bool rom_ok = fused_gb_rom(PDNA_GEN1, &base, &romsz);
  FusedGbSlice slice = { base, romsz };
  if (rom_ok) rom_ok = rgm1_open(&st.g, fused_gb_slice_read, &slice, romsz, scratch_or_cache, ROM_GBMAP_SCRATCH_MIN);
#endif

  bool map_ok = rom_ok && rgm1_header(&st.g, map_id, &st.hdr) &&
                rgm1_tileset(&st.g, st.hdr.tileset_id, &st.ts);

#ifndef PDNA_DELTA
  if (fil_open) f_close(&fil); /* even when rgm1_open failed (m1 re-verify N4); rgm1_open's own reads are all done by now -- the
                                 * viewport/tile decode below re-opens per read via
                                 * st.g.ctx, which now dangles: reopen before use  */
#endif

  if (!map_ok) {
    gbscr_close(&gs);
    gb12_arena_tail_release();
    ui_clear();
    snd_deny();
    s_msg("MAP", UI_WARN, rom_ok ? "This map could not be read." : "Could not open the ROM.", 0);
    return;
  }

  /* Reopen the ROM for the viewport/tile reads below -- rgm1_open() above
   * closed over the FIL (SD build) that is no longer valid; a fresh FIL
   * (SD) or the SAME fused slice (delta, still valid -- it is a plain
   * pointer into cartridge space, never closed) backs every read from here
   * on. Same "close after the locate pass, reopen for the decode pass"
   * shape gbscr_decode_pic_gen1() already uses one level up. `fil` (above)
   * is already closed and its lifetime is over by this point -- reused here
   * instead of a second FIL (608 B) so only one is ever live on the stack
   * (m1 review D5). */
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
  st.g.read = gbmap_sd_read;
  st.g.ctx = &fil;
#endif

  uint8_t* maptiles = scratch_or_cache;   /* scan scratch's job is done; reuse */
  gs.cache.maptiles = maptiles;
  gs.cache.maptiles_n = MAPTILE_CACHE_TILES;

  int block_px = gbmap_block_of(px), block_py = gbmap_block_of(py);   /* see
                                                * rom_gbmap.h's own gbmap_block_of()
                                                * doc comment for why this is ONE
                                                * halving, not two (m1 review D1). */
  st.vbx = clampi(block_px - VBW / 2, 0, st.hdr.width  > VBW ? st.hdr.width  - VBW : 0);
  st.vby = clampi(block_py - VBH / 2, 0, st.hdr.height > VBH ? st.hdr.height - VBH : 0);

  /* M3 state -- all local to this one screen visit (rule 6: smallest scope).
   * `want_place` freezes the cursor's target and breaks the render loop the
   * moment A confirms it; the actual dialog/write happens after gbscr_close()
   * below (see the KEY_A handler's own comment for why). */
  bool placing = false, want_place = false;
  int cur_bx = block_px, cur_by = block_py;
  GbJump cjump = { block_px, block_py, 0, 0, true, false, map_id, map_id, map_id, map_id };   /* SEL while placing: the cursor's own home/away */

  GbJump jump = { st.vbx, st.vby, 0, 0, true, false, map_id, map_id, map_id, map_id };   /* the view opens centred on the player */
  int  hold = 0;          /* P472-B1: held-D-pad frames (gbmap_wait) */
  bool seam_note = false; /* the "off the next map" rows are up and the next key wipes them */
  /* P472-M1: A PLACE (only when can_edit), B BACK, SEL JUMP; L/R zoom is the hint in the body. */
  const char* const kLegendPlain[4] = { can_edit ? PDNA_GBSCR_ACT_PLACE : 0,
                                         PDNA_GBSCR_ACT_BACK, PDNA_GBSCR_ACT_JUMP, 0 };
  /* map-gen1 review D7: while placing, the D-pad moves the CURSOR, not the
   * viewport -- the zoom and jump keys are not advertised there. */
  const char* const kLegendPlacing[4] = { PDNA_GBSCR_ACT_PLACE, PDNA_GBSCR_ACT_BACK, 0, 0 };
  gbscr_set_legend(&gs, kLegendPlain);

  gbmap_load_viewport_blocks(&st);
  gbmap_paint(&gs, &st, maptiles);

  for (;;) {
    gbscr_flush(&gs, 0);

    /* Player marker: a frame around the player's own on-screen block, iff
     * it is inside the currently-loaded viewport. */
    int rel_bx = block_px - st.vbx, rel_by = block_py - st.vby;
    if (st.hdr.map_id == map_id && rel_bx >= 0 && rel_bx < VBW && rel_by >= 0 && rel_by < VBH) {
      int px0, py0, px1, py1;
      gbscr_cell_rect(rel_bx * 4, rel_by * 4, 4, 4, &px0, &py0, &px1, &py1);
      m3_frame(px0, py0, px1, py1, RGB15(31, 4, 4));
    }
    /* Teleport cursor: a SECOND frame, a different colour, only while placing
     * and only when it is inside the loaded viewport (it always is -- the
     * cursor-move code below re-pans the viewport to keep it in view -- this
     * guard is belt-and-braces, not load-bearing). */
    if (placing) {
      int crel_bx = cur_bx - st.vbx, crel_by = cur_by - st.vby;
      if (crel_bx >= 0 && crel_bx < VBW && crel_by >= 0 && crel_by < VBH) {
        int cx0, cy0, cx1, cy1;
        gbscr_cell_rect(crel_bx * 4, crel_by * 4, 4, 4, &cx0, &cy0, &cx1, &cy1);
        m3_frame(cx0, cy0, cx1, cy1, RGB15(4, 31, 4));
      }
    }

    /* Only the D-pad sounds like movement; L/R/SEL play their own tab blip or the refusal. */
    u16 k = gbmap_wait(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R |
                       KEY_B | KEY_SELECT | KEY_A, KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT, &hold);
    if (seam_note) {   /* the note rows sit over the map until the next key */
      seam_note = false;
      gbmap_paint(&gs, &st, maptiles);
      gbscr_mark_all_dirty(&gs);
    }
    jump.cur_map = cjump.cur_map = st.hdr.map_id;   /* SEL answers relative to the shown map */

    if (!placing) {
      if (k & KEY_B) break;
      /* P472-M1: L zooms out, R zooms in (pdna_map.c :1745-1800); SEL jumps home/away (:1996-2021).
       * Before this lane L/R/SEL all toggled SIZE. */
      if (k & (KEY_L | KEY_R)) { gbmap_zoom(&gs, (k & KEY_R) != 0); continue; }
      if (k & KEY_SELECT) {
        int tx, ty;
        if (gbjump_next(&jump, st.vbx, st.vby, &tx, &ty)) gbmap_jump_to(&gs, &st, maptiles, &jump, tx, ty);
        continue;
      }

      if (k & KEY_A) {
        if (!can_edit) { snd_deny(); continue; }
        placing = true; st.placing = true;
        cur_bx = block_px; cur_by = block_py;   /* start the cursor on the player */
        if (st.hdr.map_id != map_id) {   /* a seam was crossed: start on the shown map, in the view's middle */
          cur_bx = clampi(st.vbx + VBW / 2, 0, st.hdr.width - 1);
          cur_by = clampi(st.vby + VBH / 2, 0, st.hdr.height - 1);
        }
        cjump = (GbJump){ block_px, block_py, 0, 0, st.hdr.map_id == map_id, false, map_id, map_id, st.hdr.map_id, map_id };
        gbmap_paint(&gs, &st, maptiles);        /* drop the L/R zoom hint */
        gbscr_set_legend(&gs, kLegendPlacing);   /* D7: zoom/jump are not advertised while placing */
        gbscr_mark_all_dirty(&gs);   /* the cursor frame is new pixels m3_frame()
                                      * draws directly on the framebuffer -- a
                                      * dirty-tile repaint is the only thing that
                                      * erases a STALE one later (m1 review's own
                                      * precedent, gb_hof's cursor comment) */
        continue;
      }

      int nvbx = st.vbx, nvby = st.vby;
      if (k & KEY_LEFT)  nvbx--;
      if (k & KEY_RIGHT) nvbx++;
      if (k & KEY_UP)    nvby--;
      if (k & KEY_DOWN)  nvby++;
      if (gbmap_pan_to(&gs, &st, maptiles, nvbx, nvby)) {
        jump.at_home = (st.hdr.map_id == jump.home_map && st.vbx == jump.home_x && st.vby == jump.home_y);   /* panned off (or back onto) the player */
        continue;
      }
      /* The pan is stopped by the map's own edge: a connection there takes the view to the
       * neighbour (the view's middle block is the crossing point); none = the edge stops. */
      int dir = gbmap_dir_key(k), lbx = 0, lby = 0;
      if (dir < 0) continue;
      int r = gbmap_seam_step(&gs, &st, maptiles, dir,
                              clampi(st.vbx + VBW / 2, 0, st.hdr.width - 1),
                              clampi(st.vby + VBH / 2, 0, st.hdr.height - 1), &lbx, &lby);
      if (r == GBSEAM_OK) {
        (void)gbmap_pan_to(&gs, &st, maptiles, lbx - VBW / 2, lby - VBH / 2);
        jump.at_home = false;
        hold = 0;   /* or a still-held D-pad re-crosses the seam */
      } else {
        snd_deny();
        if (r == GBSEAM_OFF) { gbmap_seam_note(&gs); seam_note = true; }
      }
      continue;
    }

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
    if (k & KEY_SELECT) {
      int tx, ty;
      if (gbjump_next(&cjump, cur_bx, cur_by, &tx, &ty) && gbmap_jump_map(&gs, &st, maptiles, &cjump)) {
        cur_bx = clampi(tx, 0, st.hdr.width - 1); cur_by = clampi(ty, 0, st.hdr.height - 1);
        gbmap_follow(&gs, &st, maptiles, cur_bx, cur_by);
        gbscr_mark_all_dirty(&gs);
      }
      continue;
    }

    int ncx = cur_bx, ncy = cur_by;
    if (k & KEY_LEFT)  ncx--;
    if (k & KEY_RIGHT) ncx++;
    if (k & KEY_UP)    ncy--;
    if (k & KEY_DOWN)  ncy++;
    int dir = gbmap_dir_off(ncx, ncy, &st.hdr);
    if (dir >= 0) {   /* off the map: a connection lands on the neighbour, none stops the cursor */
      int lbx = 0, lby = 0;
      int r = gbmap_seam_step(&gs, &st, maptiles, dir, clampi(cur_bx, 0, st.hdr.width - 1),
                              clampi(cur_by, 0, st.hdr.height - 1), &lbx, &lby);
      if (r == GBSEAM_OK) {
        cur_bx = lbx; cur_by = lby;
        (void)gbmap_pan_to(&gs, &st, maptiles, lbx - VBW / 2, lby - VBH / 2);
        cjump.at_home = false;
        hold = 0;   /* or a still-held D-pad re-crosses the seam */
        gbscr_mark_all_dirty(&gs);
      } else {
        snd_deny();
        if (r == GBSEAM_OFF) { gbmap_seam_note(&gs); seam_note = true; }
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

#ifndef PDNA_DELTA
  f_close(&fil);
#endif
  gbscr_close(&gs);
  gb12_arena_tail_release();

  /* ---- M3: the confirm dialog + write + persist run in the caller (pdna_gbmap_gen1), entirely
   * AFTER the shell is closed and this frame is gone (see the KEY_A comment above for why).
   * `map_id` never changes (this screen's own scope is the CURRENT map only, gb1_warp.h's own top
   * comment) -- the bounds check is still run for real in gbmap_do_place(), because a hand-carried
   * (map_id,bx,by) triple must never be trusted just because it usually agrees with itself
   * (design §7: "never trust a hand-typed pair"). */
  if (want_place) {
    pick->want = true;
    pick->map_id = st.hdr.map_id;    /* the map the cursor stood on, maybe a neighbour */
    pick->save_map = map_id;
    pick->width = st.hdr.width; pick->height = st.hdr.height;
    pick->bx = cur_bx; pick->by = cur_by;
    pick->not_walkable = not_walkable;
  }
}

#ifndef PDNA_DELTA
/* The file name after the last '/', clipped to cap-1 bytes. */
static void gbmap_base_name(const char* path, char* out, int cap) {
  const char* b = path;
  for (const char* p = path; *p; p++) if (*p == '/') b = p + 1;
  int i = 0;
  for (; b[i] && i < cap - 1; i++) out[i] = b[i];
  out[i] = 0;
}
#endif

/* P472-M1: fill the info page. Reads the saved position, opens the ROM (scratch from the arena
 * tail, released before returning) and counts what the saved map holds. Everything is read here,
 * then the page is drawn from the result (never interleaved). noinline: its frame (a FIL and the
 * object block) is gone before the view's frame exists. */
static void __attribute__((noinline)) gbmap1_info(GbSession* s, GbMapInfo* out) {
  memset(out, 0, sizeof *out);
  out->gen = 1;
  out->err = PDNA_GBSCR_REASON_UNAVAILABLE;
  if (!s || s->gen != GB_GEN1) return;
  out->lists = true;   /* P472-M2-B: START opens the map lists */

  uint32_t moff = gbf_off(GBF_G_RED, GBF_MAP_ID);
  uint32_t xoff = gbf_off(GBF_G_RED, GBF_POS_X);
  uint32_t yoff = gbf_off(GBF_G_RED, GBF_POS_Y);
  if (!moff || gbs_read_field(s, moff, &out->num, 1) != GBS_OK ||
      !xoff || gbs_read_field(s, xoff, &out->x, 1) != GBS_OK ||
      !yoff || gbs_read_field(s, yoff, &out->y, 1) != GBS_OK) {
    out->err = "Could not read the position.";   /* S0-MOVE */
    return;
  }
  uint8_t* scratch = gb12_arena_tail(ROM_GBMAP_SCRATCH_MIN);
  if (!scratch) return;

  RomGbMap1 g; memset(&g, 0, sizeof g);
  GbMap1Header hdr;
  bool rom_ok = false;
#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  if (gbmap_resolve_path(path, (int)sizeof path) && f_open(&fil, path, FA_READ) == FR_OK) {
    FSIZE_t fsz = f_size(&fil);
    rom_ok = rgm1_open(&g, gbmap_sd_read, &fil, (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz,
                       scratch, ROM_GBMAP_SCRATCH_MIN);
    gbmap_base_name(path, out->rom, (int)sizeof out->rom);
  }
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  FusedGbSlice slice = { 0, 0 };
  if (fused_gb_rom(PDNA_GEN1, &base, &romsz)) {
    slice.base = base; slice.size = romsz;
    rom_ok = rgm1_open(&g, fused_gb_slice_read, &slice, romsz, scratch, ROM_GBMAP_SCRATCH_MIN);
  }
#endif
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
#ifndef PDNA_DELTA
  if (fil.obj.fs) f_close(&fil);
#endif
  gb12_arena_tail_release();
}

/* P472-M2-B: the map lists. Opens the ROM and its located tables (scratch from the arena tail, released before the
 * lists borrow the tail themselves), runs the lists screen with the ROM file still open, closes it. The GB-screen shell
 * is closed and its arena tail released before this runs. true = a row's jump was taken (*aim filled; never yet on Gen 1). */
static bool __attribute__((noinline)) gbmap1_lists(GbSession* s, bool can_edit, uint8_t cur_map, bool fresh, GbMlAim* aim) {
  memset(aim, 0, sizeof *aim);
  uint8_t* scratch = gb12_arena_tail(ROM_GBMAP_SCRATCH_MIN);
  if (!scratch) return false;
  RomGbMap1 g; memset(&g, 0, sizeof g);
  RomGbMap1X x; memset(&x, 0, sizeof x);
  bool located = false, jumped = false;
#ifndef PDNA_DELTA
  char path[GB_ROM_PATH_MAX];
  FIL fil; memset(&fil, 0, sizeof fil);
  if (gbmap_resolve_path(path, (int)sizeof path) && f_open(&fil, path, FA_READ) == FR_OK) {
    FSIZE_t fsz = f_size(&fil);
    uint32_t romsz = (fsz > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)fsz;
    located = rgm1_open(&g, gbmap_sd_read, &fil, romsz, scratch, ROM_GBMAP_SCRATCH_MIN) &&
              rgm1x_open(&x, &g, scratch, ROM_GBMAP_SCRATCH_MIN);
  }
  gb12_arena_tail_release();
  if (located) jumped = gbmaplist1_run(s, can_edit, &g, &x, cur_map, fresh, aim);
  if (fil.obj.fs) f_close(&fil);
#else
  const uint8_t* base = 0; uint32_t romsz = 0;
  FusedGbSlice slice = { 0, 0 };
  if (fused_gb_rom(PDNA_GEN1, &base, &romsz)) {
    slice.base = base; slice.size = romsz;
    located = rgm1_open(&g, fused_gb_slice_read, &slice, romsz, scratch, ROM_GBMAP_SCRATCH_MIN) &&
              rgm1x_open(&x, &g, scratch, ROM_GBMAP_SCRATCH_MIN);
  }
  gb12_arena_tail_release();
  if (located) jumped = gbmaplist1_run(s, can_edit, &g, &x, cur_map, fresh, aim);
#endif
  if (!located) { snd_deny(); s_msg("MAP LISTS", UI_WARN, "This ROM could not be read.", 0); }
  return jumped;
}

void pdna_gbmap_gen1(GbSession* s, bool can_edit) {
  if (!s || s->gen != GB_GEN1) return;
  /* P472-M1: the info page first (as Gen 3's); A opens the view, START the map lists (M2-B), B in the view returns
   * here, B on the page leaves. A lists jump would open the view view-only (like Gen 2's); the Gen-1 view takes no
   * aim yet (B1-B), so the lists refuse START and no jump arrives. The bound is a guard, not a limit anyone reaches:
   * each pass waits on a keypress. */
  bool lists_seen = false;
  for (int visit = 0; visit < 1000; visit++) {
    GbMapInfo info;
    gbmap1_info(s, &info);
    int ans = gbmapinfo_page(&info);
    GbMlAim aim; memset(&aim, 0, sizeof aim);
    if (ans == GBMAPINFO_LISTS) {
      (void)gbmap1_lists(s, can_edit, info.num, !lists_seen, &aim);
      lists_seen = true;
      continue;                                    /* back to the info page (no jump is ever taken yet) */
    } else if (ans != GBMAPINFO_VIEW) {
      return;
    }
    Gb1Pick pick;
    memset(&pick, 0, sizeof pick);
    gbmap1_view(s, can_edit && !aim.set, &pick);
    if (pick.want)
      gbmap_do_place(s, &pick);
  }
}

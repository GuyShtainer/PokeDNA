#ifndef GB1_WARP_H
#define GB1_WARP_H

#include <stdint.h>
#include <stdbool.h>

#include "rom_gbmap.h"     /* P472-X3: RomGbMap1 / RomGbMap1X for the cross-map build */
#include "gb_session.h"    /* P472-X3: GbSession / GbsStatus for the cross-map apply  */

/*
 * Gen-1 (Red/Blue/Yellow) in-map teleport -- BACKLOG #91 M3 (Gen 1 half).
 * docs/GB-MAP-DESIGN.md §7, as corrected by its "Grilling 2026-09-10" section's
 * finding A4.
 *
 * WHY THIS IS NOT gen3_warp.h'S SHAPE, EVEN THOUGH IT MIRRORS ITS INTENT:
 * Gen 3 writes `continueGameWarp` -- a SEPARATE pending-warp field the game's own
 * boot code consumes and uses to rewrite `pos`/`location` itself, because patching
 * `pos` directly would leave weather/mapLayoutId/music/mapView inconsistent and let
 * LoadSavedMapView() blit past a fixed-size buffer with no bounds check.
 *
 * Gen 1/2 has NO such indirection layer. `wCurMap`/`wXCoord`/`wYCoord` (or the Gen-2
 * equivalent) ARE the resume state -- the SAME bytes LoadMainData copies straight back
 * from SRAM into WRAM on Continue, with no separate "pending warp" concept to write
 * instead. The Grilling section's A4 finding traced the actual boot consumer
 * (Continue -> EnterMap -> LoadMapData -> LoadCurrentMapView, pokered home/
 * overworld.asm) and found it performs NO cross-field bounds validation of its own --
 * so, exactly as for Gen 3, the safety of this write comes ENTIRELY from THIS
 * module's own pre-write check, not from anything the game does on load.
 *
 * SCOPE: this module only validates/converts a destination WITHIN the map the
 * player is already on (the caller already has that map's own width/height from
 * rgm1_header(), the same locate-by-shape table Gen-1 MAP M1 already reads). A
 * cross-map teleport (BACKLOG #91's own phased plan, "M3 -- gated on M2's bounds
 * table") needs the all-maps browser (M2, unbuilt for Gen 1) to enumerate every
 * map's own bounds AND the risky-map research §7/§10 both flag as still open --
 * doing that here would be exactly the class of locator that trusts a shape it
 * has not verified. `map_id` is carried on both sides purely as a belt-and-braces
 * identity check (the caller must pass the SAME map for both bounds and warp).
 *
 * Pure C: no tonc, no FatFs, no GBA headers -- tests/host_gb1warp_test.c runs this
 * exact code on the PC.
 */

typedef struct {
  uint8_t  map_id;
  uint16_t width, height;   /* in BLOCKS -- rgm1_header()'s own out->width/height */
  bool     known;
} Gb1MapBounds;

typedef struct {
  uint8_t map_id;
  int16_t bx, by;            /* target BLOCK coordinate within that map          */
} Gb1Warp;

enum {
  GB1W_OK = 0,
  GB1W_BAD_MAP,           /* map_id mismatch, or bounds not known -- NEVER write  */
  GB1W_OUT_OF_BOUNDS,     /* bx/by outside the map's own width/height             */
};

/* Validate a destination against the CURRENT map's own bounds. Mirrors
 * g3warp_check()'s posture: an unvalidated bounds struct must never be trusted,
 * and a (map_id) mismatch between `b` and `w` is refused the same as an unknown
 * one -- the caller must always pass the SAME map's own just-located header. */
int gb1warp_check(const Gb1MapBounds* b, const Gb1Warp* w);

/* Block index -> the byte VALUE stored at wXCoord/wYCoord. One coordinate unit is
 * HALF a block (rom_gbmap.h's own gbmap_block_of(): `coord >> 1`); this is that
 * function's exact inverse (`block << 1`), so it always lands on the block's own
 * NW corner with bit 0 clear -- which is also the input tilesets.asm's own
 * `wYCoord/wXCoord & 1` derivation of wXBlockCoord/wYBlockCoord needs to land on
 * 0, the value this module's caller writes there directly rather than relying on
 * the game to re-derive it (belt: the derivation only runs on a dungeon-tileset
 * transition per that routine's own guard, not unconditionally on every load).
 * Clamped to [0,127] block first so the doubled result never reaches 0xFF (which
 * would collide with no real sentinel here, but staying inside a byte matters). */
uint8_t gb1warp_coord(int16_t block);

/* map-gen1 review D1: wCurrentTileBlockMapViewPointer -- what LoadCurrentMapView
 * ACTUALLY RENDERS FROM (gb_fields.h's GBF_POS_VIEWPTR), which nothing else on the
 * boot path recomputes. The game's own derivation (pokered/pokeyellow home/
 * overworld.asm, event_displacement macro, coords.asm:75-79):
 *   viewptr = wOverworldMap + 7 + W + (W+6)*by + bx
 * with wOverworldMap = $C6E8 in Red, Blue AND Yellow, W the map's own width in
 * BLOCKS, and (bx,by) the destination BLOCK coordinate (gbmap_block_of()'s own
 * units -- the same pair gb1warp_check() validates). Verified against both corpus
 * saves untouched: Red W=7 bx=3 by=2 -> 0xC713; Yellow W=4 bx=1 by=2 -> 0xC708.
 *
 * Fails closed (returns false, `*out` untouched) for any input that would not land
 * inside the game's own wOverworldMap buffer, [0xC6E8, 0xCBFC) -- an underivable
 * pointer must never be written, so the caller's contract is "check this FIRST,
 * before the first byte of the position write lands" (gbmap_write_pos does). Does
 * NOT trust the caller's own bounds check alone: `width` and `bx`/`by` are
 * independently re-validated here (golden rule 7), even though every real call site
 * already ran them through gb1warp_check(). */
bool gb1warp_viewptr(uint16_t width, int16_t bx, int16_t by, uint16_t* out);

/* ======================================================================
 * P472-X3: Gen-1 CROSS-MAP write (Red/Blue/Yellow). The in-map functions above move the
 * player inside the map the save already holds; these rebuild the whole saved map state
 * for ANOTHER map, because Continue runs the header cache the SAVE holds (it only
 * reloads tile blocks/tileset by pointer): docs/P472-lanes/tr/trace-xmap.md "Gen 1".
 *
 * Two steps, nothing hidden between them:
 *   gb1xwarp_build  ROM + target -> a Gb1XBuild (pure: reads the ROM only, writes nothing)
 *   gb1xwarp_apply  snapshot, write the Gb1XBuild (every gbs_write_field call fixes the Gen-1
 *                   checksum itself; the closing gbs_finish is a no-op there); gb1xwarp_restore undoes.
 * Both structs are CALLER-OWNED (the map screen keeps them in its arena tail): ~0.9 KB and
 * ~1.0 KB, never statics. Written set per game: the 475-byte header-cache span 0x2607-0x27e1
 * (only the fields named below change), the two wild blocks 0x2b33/0x2b50 (21 B each), the
 * 512-byte sprite state 0x2d2c, Yellow's 0x26dc/0x26dd, sTileAnimations 0x3522 and the
 * checksum 0x3523.
 * ====================================================================== */

enum {
  GB1XW_OK = 0,
  GB1XW_ARG,          /* NULL argument / reader table not ok / session not an open Gen-1 */
  GB1XW_BAD_MAP,      /* target map id outside the ROM table or its header unreadable    */
  GB1XW_OUT_OF_BOUNDS,/* the block is outside the target map (bx == width included)       */
  GB1XW_VIEWPTR,      /* the view pointer does not derive inside wOverworldMap            */
  GB1XW_HEADER,       /* raw header / tileset row unreadable or disagrees with the parse  */
  GB1XW_OBJECTS,      /* object block unreadable, or more than 15 people                  */
  GB1XW_SONG,         /* music row unreadable                                              */
  GB1XW_WILD,         /* wild data unreadable                                              */
  GB1XW_SPRITESET,    /* outdoor map whose sprite set cannot be derived                    */
  GB1XW_SNAPSHOT,     /* apply: the snapshot read failed, nothing written                  */
  GB1XW_WRITE,        /* apply: a write was refused; the snapshot was put back (st_out)    */
  GB1XW_NO_LASTMAP    /* internal: no door map for an indoor target (surfaces as the flag) */
};

#define GB1X_CACHE_LEN  475u    /* GBF_G1_MAPHDR_CACHE: 0x2607 .. 0x27e1 */
#define GB1X_HDR_LEN    54u     /* 0x2613 .. 0x2648: tileset,h,w,3 ptrs,mask,4 x 11 connection headers */
#define GB1X_BGW_LEN    131u    /* 0x2659 .. 0x26db: bg tile, nwarps, 32 x 4 warps, wDestinationWarpID */
#define GB1X_OBJ_LEN    118u    /* 0x275c .. 0x27d1: signs, wNumSprites, sprite data+extra, Height2/Width2 */
#define GB1X_WILD_LEN   21u
#define GB1X_SPR_LEN    512u

/* Gb1XBuild.flags */
#define GB1X_FLAG_YELLOW          0x01u  /* Pikachu bytes are written                                    */
#define GB1X_FLAG_OUTDOOR         0x02u  /* target is an outdoor map (wSpriteSet is built)               */
#define GB1X_FLAG_LASTMAP         0x04u  /* indoor target: last_map is the door map to write to wLastMap */
#define GB1X_FLAG_LASTMAP_UNKNOWN 0x08u  /* indoor target with no door map in the ROM (unused *_COPY maps,
                                          * link rooms): wLastMap is left alone. The place screen should
                                          * warn: "Leaving by the door may glitch; place again from here." */

typedef struct {
  uint8_t target_map;
  uint8_t outdoor_maps;      /* x->outdoor_maps: ids below it are outdoor (the sprite-set rule) */
  uint8_t flags;             /* GB1X_FLAG_* above                                                */
  uint8_t last_map;          /* 0x2611 wLastMap, written when GB1X_FLAG_LASTMAP                   */
  uint8_t tile_anim;         /* 0x3522 sTileAnimations: byte 12 of the target tileset's header   */
  uint8_t valid;             /* 1 only when every part below was built                           */
  uint8_t music[2];          /* 0x2607 wMapMusicSoundID, 0x2608 wMapMusicROMBank                  */
  uint8_t pos[7];            /* 0x260a wCurMap, viewptr (lo,hi), Y, X, YBlock 0, XBlock 0         */
  uint8_t hdr[GB1X_HDR_LEN]; /* 0x2613 ..                                                          */
  uint8_t spriteset[12];     /* 0x2649 wSpriteSet + wSpriteSetID (outdoor targets only)           */
  uint8_t bgwarp[GB1X_BGW_LEN];
  uint8_t objs[GB1X_OBJ_LEN];
  uint8_t tsrow[11];         /* 0x27d7 wTilesetBank .. wGrassTile                                  */
  uint8_t wild_grass[GB1X_WILD_LEN];
  uint8_t wild_water[GB1X_WILD_LEN];
  uint8_t sprites[GB1X_SPR_LEN];
} Gb1XBuild;

typedef struct {
  uint8_t valid;
  uint8_t tile_anim;
  uint8_t cache[GB1X_CACHE_LEN];
  uint8_t wild_grass[GB1X_WILD_LEN];
  uint8_t wild_water[GB1X_WILD_LEN];
  uint8_t sprites[GB1X_SPR_LEN];
} Gb1XSnap;

/* Compose the new map state. `old_sprite_state` = the save's current 512 sprite-state bytes
 * (slot 0, the player, is carried over); `old_map` = the save's current wCurMap (0x260a). For an
 * INDOOR target the build computes wLastMap from the ROM: the outdoor map whose door leads in
 * (directly, or through a chain of indoor maps), consistent with the target's own LAST_MAP exit
 * warps (dest id k < nwarps and that warp leads back to the target); `old_map` wins when it is
 * one of the candidates, else the lowest id. No candidate: GB1X_FLAG_LASTMAP_UNKNOWN. Every reader failure, a block outside the target or a
 * view pointer that does not derive returns a GB1XW_* code with `out->valid == 0`. */
int gb1xwarp_build(const RomGbMap1* g, const RomGbMap1X* x, uint8_t target_map,
                   int16_t bx, int16_t by, const uint8_t* old_sprite_state, uint8_t old_map,
                   Gb1XBuild* out);

/* Snapshot the write set into `snap`, write `b`, then one gbs_finish. On a refused write the
 * snapshot is put back (best effort) and GB1XW_WRITE is returned with the failing status in
 * *st_out (st_out may be NULL). Needs an open, resident Gen-1 session. */
int gb1xwarp_apply(GbSession* s, const Gb1XBuild* b, Gb1XSnap* snap, GbsStatus* st_out);

/* Write a snapshot taken by gb1xwarp_apply back, byte for byte, and gbs_finish. */
GbsStatus gb1xwarp_restore(GbSession* s, const Gb1XSnap* snap);

#endif /* GB1_WARP_H */

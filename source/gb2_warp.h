#ifndef GB2_WARP_H
#define GB2_WARP_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "rom_gbmap2.h"

/*
 * Gen-2 (Gold/Silver/Crystal) in-map teleport -- P472 lane T1 (item 910).
 *
 * Continue runs LoadMapAttributes_SkipObjects and does NOT run RefreshPlayerCoords, so
 * the saved player struct and the player's map object are what the game collides and
 * draws from. A position write therefore has to mirror what RefreshPlayerCoords would
 * have written (measured on both corpus saves): wXCoord/wYCoord = the block coordinate
 * (block*2); player struct MAP_X/MAP_Y and LAST_MAP_X/LAST_MAP_Y (+0x10..+0x13) =
 * coord + 4; the player map object's Y/X ([2],[3]) = coord + 4.
 *
 * A saved wSpawnAfterChampion != 0 makes Continue warp to New Bark instead of loading the
 * saved position, so a teleport written over it would be silently discarded: the check
 * REFUSES it (clearing it would change game state; that is Guy's call).
 *
 * SCOPE: in-map only. The target must be the map the save is on (cross-map needs the
 * object rebuild of the later cross-map lane); a different group/number is refused with
 * GB2W_CROSS_MAP. The bounds are passed in as arguments so that lane can reuse the check.
 *
 * Pure C: no tonc, no FatFs, no GBA headers -- tests/host_gb2warp_test.c runs this exact
 * code on the PC.
 */

typedef struct {
  uint8_t  group, number;
  uint16_t width, height;   /* in BLOCKS -- rgm2_map()'s own width/height */
  bool     known;
} Gb2MapBounds;

typedef struct {
  uint8_t group, number;
  int16_t bx, by;           /* target BLOCK coordinate */
} Gb2Warp;

enum {
  GB2W_OK = 0,
  GB2W_BAD_MAP,          /* bounds unknown/degenerate or identity mismatch: never write */
  GB2W_OUT_OF_BOUNDS,    /* bx/by outside the map (or coord + 4 would not fit a byte)   */
  GB2W_SPAWN_FLAG,       /* wSpawnAfterChampion != 0: Continue would discard the write  */
  GB2W_CROSS_MAP,        /* target is not the save's current map (not supported here)   */
  GB2W_NO_FIELD,         /* a field offset is absent on this game: never write          */
  GB2W_WRITE_FAIL        /* a session write refused; the caller must gb_rollback()      */
};

/* The raw bytes the apply overwrote, taken BEFORE the first write; restore puts exactly
 * these back (never re-derived: the corpus X is odd, 13, so block*2 would differ). */
enum { GB2W_SNAP_BYTES = 10 };
typedef struct {
  bool    valid;
  uint8_t raw[GB2W_SNAP_BYTES];  /* group, number, Y, X, struct MAP_X/Y + LAST_X/Y, obj Y, X */
} Gb2WarpSnap;

/* Block index -> the byte stored at wXCoord/wYCoord (block*2, clamped to 0..127 first). */
uint8_t gb2warp_coord(int16_t block);

/* Validate a destination. `b` is the TARGET map's identity + bounds, (cur_group,
 * cur_number) the save's own current map, `spawn_flag` the saved wSpawnAfterChampion. */
int gb2warp_check(const Gb2MapBounds* b, const Gb2Warp* w,
                  uint8_t cur_group, uint8_t cur_number, uint8_t spawn_flag);

/* `accept` bit: the caller showed the spawn warning and the player said yes. With it
 * set a non-zero spawn flag no longer refuses the write (the game will then spawn at New
 * Bark; the saved position is still written). The flag byte itself is NEVER written. */
#define GB2W_ACCEPT_SPAWN 0x01u

/* Read the saved current map + spawn flag, run gb2warp_check, snapshot, write the whole
 * set, gbs_finish. Gen 2 sessions only. `accept` is 0 or GB2W_ACCEPT_SPAWN. `snap` (required) is filled before the first write.
 * On GB2W_WRITE_FAIL `*st_out` (optional) holds the session status and the caller must
 * gb_rollback(); every other non-OK code wrote NOTHING. */
int gb2warp_apply(GbSession* s, const Gb2MapBounds* b, const Gb2Warp* w,
                  uint8_t accept, Gb2WarpSnap* snap, GbsStatus* st_out);

/* Read-only: the saved wSpawnAfterChampion byte into *out. GB2W_OK, or BAD_MAP (closed /
 * not Gen 2 / null), NO_FIELD (offset absent), WRITE_FAIL (read refused; nothing to roll
 * back, st unused). The place screen warns when it is non-zero. */
int gb2warp_spawn_flag(GbSession* s, uint8_t* out);

/* Write a valid snapshot's raw bytes back and gbs_finish. Same failure contract. */
int gb2warp_restore(GbSession* s, const Gb2WarpSnap* snap, GbsStatus* st_out);

/* ======================================================================
 * P472-X4-A: the CROSS-MAP write (item 472). The in-map code above is untouched.
 *
 * Continue (MapSetupScript_Continue) reloads the map header, tile blocks and the map's
 * object EVENTS pointer from the saved group/number, but takes the people from the SAVE:
 * wMap1..15Object, wObjectMasks, the object structs, the object-event count/pointer and
 * wCmdQueue. A place on another map therefore rebuilds all of those for the landing map
 * the way the game's own map load would (ReadObjectEvents/CopyMapObjectEvents,
 * LoadObjectMasks, ClearObjectStructs), plus T1's position set and the group/number.
 *
 * Scene-script pointer: ReadMapScripts runs on Continue and rewrites the PLURAL table
 * pointer (wCurMapSceneScriptsPointer, GBF_G2_SCENE_SCRIPT_PTR), so it is left alone. The
 * SINGULAR wCurMapSceneScriptPointer (GBF_G2_SCENE_SCRIPT_PTR1) is only set by
 * GetCurrentMapSceneID on a warp/connection, which Continue does not run, so a stale one
 * would point at the OLD map's scene variable. It is written as the game would write it: the
 * landing map's row of the ROM MapScenes table (group, number, dw wram; found by shape in
 * rgm2_open), or 0000 for a map with no row (Gb2XBuild.scene, from gb2xwarp_build).
 *
 * People: Continue does not run InitializeVisibleSprites, so anybody already inside the
 * visible window would stay struct-less until they scrolled out and back. gb2xwarp_apply
 * therefore creates their object structs the way InitializeVisibleSprites + CopyObjectStruct
 * do: for every map slot 1..15 in order whose sprite is set, whose mask is clear and whose
 * (X+1-wXCoord) < 12 and (Y+1-wYCoord) < 11 (stored coordinates carry the +4 bias), the
 * first free struct k (1..12) gets sprite, map-object index, movement, direction/action/
 * flags/palette flags from the ROM SpriteMovementData row, MAP/INIT X,Y, radius, sight
 * range, and the slot's own struct id byte is set to k. Not modelled: the sprite's VRAM tile
 * (struct +2) and its default palette (the OverworldSprites table).
 *
 * Written: the ten position bytes (T1's set + group/number), wMap1..15Object 240 B,
 * wObjectMasks 16 B, wObject1..12Struct 480 B (zeroed, then the in-window people), the
 * object count (1) and pointer (2), the singular scene pointer (2), wCmdQueue 64 B
 * (zeroed) = 815 B.
 * NEVER written: wSpawnAfterChampion, wPlayerState, wStatusFlags2 (the screen warns).
 *
 * Time-of-day object masks (LoadObjectMasks' GetObjectTimeMask) are NOT modelled: the
 * saved clock is not consulted; masks come from the object's own event flag only.
 *
 * Both structs are CALLER-OWNED (the map screen keeps them in its arena tail); never
 * statics, never a big stack local in the core.
 * ====================================================================== */
#define GB2X_MAX_OBJ   15u
#define GB2X_OBJ_LEN   16u     /* MAPOBJECT_LENGTH: struct id, 13 event bytes, 2 pad */
#define GB2X_OBJS_LEN  (GB2X_MAX_OBJ * GB2X_OBJ_LEN)   /* 240 */
#define GB2X_MASKS_LEN 16u
#define GB2X_STRUCTS_LEN 480u
#define GB2X_CMDQ_LEN  64u

typedef struct {
  uint8_t  valid;                 /* 1 only when every part below was built              */
  uint8_t  game;                  /* GBF_G_GS or GBF_G_CRYSTAL                           */
  uint8_t  group, number;         /* the landing map                                     */
  uint8_t  nobj;                  /* object events of the landing map (<= 15)            */
  uint8_t  accept;                /* caller sets GB2W_ACCEPT_SPAWN after the spawn warning (build leaves 0) */
  uint8_t  pos[GB2W_SNAP_BYTES];  /* group, number, Y, X, struct X/Y, LAST X/Y, obj Y, X (T1 order) */
  uint8_t  ptr[2];                /* wCurMapObjectEventsPointer, little endian           */
  uint8_t  objs[GB2X_OBJS_LEN];   /* wMap1..15Object                                     */
  uint16_t flag[GB2X_MAX_OBJ];    /* each slot's event flag (0xFFFF = always shown); apply reads the hide bit */
  uint8_t  scene[2];              /* the landing map's MapScenes wram pointer, 0000 when it has no row  */
  uint8_t  mv[GB2X_MAX_OBJ][5];   /* each slot's SpriteMovementData row: facing, action, flags1, flags2, palflags */
} Gb2XBuild;

typedef struct {
  uint8_t valid;
  uint8_t count;
  uint8_t ptr[2];
  uint8_t scene[2];               /* the singular pointer */
  uint8_t pos[GB2W_SNAP_BYTES];
  uint8_t masks[GB2X_MASKS_LEN];
  uint8_t objs[GB2X_OBJS_LEN];
  uint8_t structs[GB2X_STRUCTS_LEN];
  uint8_t cmdq[GB2X_CMDQ_LEN];
} Gb2XSnap;

/* Compose the landing-map state from the ROM alone (pure: writes nothing). `game` is
 * GBF_G_GS or GBF_G_CRYSTAL; bounds come from rgm2_map (bx/by are block coordinates, and
 * block*2 + 4 must fit a byte). Errors reuse GB2W_*: BAD_MAP (reader fails, unknown map,
 * more than 15 people, bad game/arguments), OUT_OF_BOUNDS. On any error `out->valid == 0`. */
int gb2xwarp_build(const RomGbMap2* g, uint8_t game, uint8_t group, uint8_t number,
                   int16_t bx, int16_t by, Gb2XBuild* out);

/* Check, snapshot the whole write set into `snap` (valid before the first write), write
 * through gbs_write_field, then ONE gbs_finish. A non-zero wSpawnAfterChampion returns
 * GB2W_SPAWN_FLAG (nothing written) unless b->accept has GB2W_ACCEPT_SPAWN. Gen 2 only;
 * the session must be the game the build was made for. On GB2W_WRITE_FAIL *st_out holds the
 * status and the caller must gb_rollback(); every other non-OK code wrote NOTHING. The core
 * never saves the session. */
int gb2xwarp_apply(GbSession* s, const Gb2XBuild* b, Gb2XSnap* snap, GbsStatus* st_out);

/* Put a valid snapshot's raw bytes back, then gbs_finish. GBS_ERR_ARG on bad arguments. */
GbsStatus gb2xwarp_restore(GbSession* s, const Gb2XSnap* snap);

#endif /* GB2_WARP_H */

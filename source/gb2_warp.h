#ifndef GB2_WARP_H
#define GB2_WARP_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"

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

#endif /* GB2_WARP_H */

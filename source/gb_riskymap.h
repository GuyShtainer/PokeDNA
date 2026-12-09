#ifndef GB_RISKYMAP_H
#define GB_RISKYMAP_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"

/*
 * Risky-map table for the cross-map teleport (P472 lane X1, item 472).
 *
 * Every map a save can be placed on by road (the 208 rows of the trace's reachable-map
 * list: Red/Yellow 36 each, Gold/Crystal 68 each) is classed SAFE or WARN. A WARN map is
 * one where a forced scene, a story gate or a forced bike road may misbehave after a
 * placement; there is no REFUSE class (Guy's Q4): the caller shows the warning and lets
 * the user decide. Maps not in the table are not road-reachable (or unknown): the lookup
 * returns false and the caller warns "not checked" and lets the user decide (Guy's Q7).
 *
 * `comp` numbers the road-joined components of a game (Gold/Crystal 3, Red/Yellow 1); two
 * maps with the same comp are joined by map connections.
 *
 * The state bits tell the caller what the SAVE is doing right now (surfing, a pending
 * New-Bark spawn, a Bug Contest, the Safari Zone) so it can warn before moving the player.
 *
 * Pure C: no tonc, no FatFs, no GBA headers. The table is `static const` (ROM, no EWRAM).
 */

typedef enum { GBRISK_SAFE = 0, GBRISK_WARN = 1 } GbRiskClass;
typedef enum { GBRISK_R_NONE = 0, GBRISK_R_STORY, GBRISK_R_BIKE_ROAD } GbRiskReason;

typedef struct { uint8_t cls, reason, comp; } GbRiskMap;

/* `game` is a GbGame (GBF_G_RED/YELLOW/GS/CRYSTAL). Gen 1: group 0, number = map id.
 * False = the map is not in that game's table (not road-reachable, or unknown game);
 * `out` is then left untouched. */
bool gbrisky_map(uint8_t game, uint8_t group, uint8_t number, GbRiskMap* out);

/* Both maps known and in the same road-joined component. */
bool gbrisky_joined(uint8_t game, uint8_t g1, uint8_t n1, uint8_t g2, uint8_t n2);

enum { GBRISK_ST_SURF = 1, GBRISK_ST_SPAWN = 2, GBRISK_ST_CONTEST = 4, GBRISK_ST_SAFARI = 8 };

/* What the open save is doing: GBRISK_ST_* bits into *mask_out (0 when nothing applies;
 * SPAWN and CONTEST only exist on Gen 2). Returns GBS_OK, GBS_ERR_ARG (NULL/closed
 * session, or a field the generated table lacks) or the failing read's status; *mask_out
 * is 0 on any failure. */
int gbrisky_state(GbSession* s, uint8_t* mask_out);

#endif /* GB_RISKYMAP_H */

#ifndef OBJ_GROUP_H
#define OBJ_GROUP_H

#include <stdint.h>
#include <stdbool.h>

/*
 * B509: the People list's five groups (Guy 2026-12-09: "people ... pokemon ... trees and rocks ... dolls ... other").
 * Pure C: <stdint.h>/<stdbool.h> only, no ROM access. An object's group is a function of its graphics id (Gen 3
 * ObjectEventGraphicsInfo id, Gen 1/2 sprite id) and, on Gen 3, of its movement type (invisible = Other).
 *
 * The tables hold ids only (numbers read off the games' own constant lists; documented reverse engineering, no decomp text or code).
 * Seven id families, because the ids differ between them: Emerald, Ruby/Sapphire (the same ids up to 217),
 * FireRed/LeafGreen, Red/Blue, Yellow, Gold/Silver, Crystal. An id outside a table is a PERSON.
 */
enum { OG_PEOPLE = 0, OG_POKEMON = 1, OG_TREES = 2, OG_DOLLS = 3, OG_OTHER = 4, OG_GROUPS = 5 };

enum { OG_T_EMERALD = 0, OG_T_RUBY = 1, OG_T_FRLG = 2, OG_T_RB = 3, OG_T_YELLOW = 4, OG_T_GS = 5, OG_T_CRYSTAL = 6, OG_TABLES = 7 };

/* Gen 3: MOVEMENT_TYPE_INVISIBLE in Emerald, Ruby/Sapphire and FireRed/LeafGreen. */
#define OG_MOVE_INVISIBLE 0x4C

/* The group of one object. `table` is OG_T_*; `invisible` = the object's movement type is OG_MOVE_INVISIBLE (always
 * false on Gen 1/2). An unknown table, or an id the table does not list, gives OG_PEOPLE (an invisible object still
 * gives OG_OTHER, whatever the id). */
int og_group(int table, unsigned gfx, bool invisible);

/* NUM_OBJ_EVENT_GFX (Gen 3) or the number of sprite ids (Gen 1/2) of the retail game; 0 for an unknown table. A
 * ROM whose graphics table is a different size is a hack: the caller then asks og_group_inanimate. */
unsigned og_gfx_count(int table);

/* The hack-ROM fallback: the graphics-info "inanimate" bit alone decides (inanimate -> Other, else People). */
int og_group_inanimate(bool inanimate);

/* A short fixed name ("people", "pokemon", "trees", "dolls", "other"); "?" outside 0..OG_GROUPS-1. */
const char* og_group_name(int group);

#endif /* OBJ_GROUP_H */

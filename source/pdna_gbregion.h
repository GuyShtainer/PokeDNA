/* P472-Z1-C: the region view of the Game Boy map screens (Gen 1 Kanto; Gen 2 Johto and Kanto): the Town Map drawn from the
 * user's own ROM above the 1/4 tile level, as Gen 3's pdna_map.c draws its region rung above its tile zooms.
 *
 * Two halves in one file, like pdna_gbscreen.c: the PURE half (node lists, the directional step, the ladder, the Gen-2
 * landmark <-> map tie) touches no tonc/FatFs and is run on the PC by tests/host_gbtown_test.c (-DPDNA_GBREGION_HOST_TEST);
 * the screen half (gbregion_run) is GBA-only. Nothing here writes a save: a pick only tells the caller which map to show. */
#ifndef PDNA_GBREGION_H
#define PDNA_GBREGION_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_gbtown.h"
#include "rom_gbmap2.h"

/* The ladder. Both map screens have the tile levels 0 (1:1), 1 (1/2) and 2 (1/4); the region is the rung above the last. */
#define GBRGN_LEVEL_TILE_TOP 2u
#define GBRGN_LEVEL_REGION   3u
/* The level one L (zoom out) or R (zoom in) press reaches from `level`; it never leaves 0..GBRGN_LEVEL_REGION. */
uint8_t gbrgn_next_level(uint8_t level, bool zoom_in);

/* A place the cursor can stand on: its top-left TILE on the 20 x 18 screen, the key a pick reports (Gen 1: a map id; Gen 2: a
 * landmark row) and the pointer of its name. */
typedef struct { uint8_t cx, cy, key, pad; uint16_t name_ptr; } GbRgnNode;
#define GBRGN_NODES_MAX 128u
#define GBRGN_DIR_UP    0u
#define GBRGN_DIR_DOWN  1u
#define GBRGN_DIR_LEFT  2u
#define GBRGN_DIR_RIGHT 3u

/* Gen 1: the places of the Town Map = the 36 outdoor rows (map ids 0..36 without the unused row 11) and the first map of every
 * indoor group, one per distinct cell (the lowest id wins, so a town beats its houses). Returns the count (0 when unlocated). */
uint8_t gbrgn1_nodes(const RomGbTown* t, GbRgnNode* out, uint8_t max);
/* Gen 1: the node whose cell the map `map_id` is drawn on. False when the id has no cell. */
bool gbrgn1_node_of_map(const RomGbTown* t, const GbRgnNode* nodes, uint8_t n, uint8_t map_id, uint8_t* idx);

/* Gen 2: the landmarks of `region` (0 Johto, 1 Kanto): rows 1..(Kanto's last) whose rgt2_region_of is `region`. */
/* The region (0 Johto, 1 Kanto) of a landmark row on THIS ROM (Gold/Silver rows sit one lower than Crystal's from Kanto on). */
uint8_t gbrgn2_region_of(const RomGbTown* t, uint8_t row);
uint8_t gbrgn2_nodes(const RomGbTown* t, uint8_t region, GbRgnNode* out, uint8_t max);
/* Gen 2: a map's landmark row (byte 5 of its 9-byte header) and, the other way, the map a landmark opens: the first outdoor
 * (town or route) map of the landmark, else its first map, in group then number order. */
bool gbrgn2_landmark_of_map(const RomGbMap2* g, uint8_t group, uint8_t number, uint8_t* landmark);
bool gbrgn2_map_of_landmark(const RomGbMap2* g, uint8_t landmark, uint8_t* group, uint8_t* number);

/* The cursor's step: from node `cur` the nearest node strictly in direction `dir` (primary distance + twice the sideways
 * one). Returns `cur` when nothing lies that way. */
uint8_t gbrgn_step(const GbRgnNode* nodes, uint8_t n, uint8_t cur, uint8_t dir);

/* ----------------------------------------------------------------------- the screen (GBA only) */
#ifndef PDNA_GBREGION_HOST_TEST
#include "pdna_gbscreen.h"
#include "gb_sprite_codec.h"   /* GbReadFn */

/* The caller's scratch: the screen's own tile-cache bytes (the zoom cache, invalid afterwards: the caller resets it). */
#define GBRGN_BUF_BYTES 8192u

#define GBRGN_LEAVE 0   /* B / R: back to the 1/4 tile level */
#define GBRGN_JUMP  1   /* a place was picked: pick->a / pick->b name the map (Gen 1: map id; Gen 2: group, number) */
#define GBRGN_FAIL  2   /* the tables could not be read: nothing was shown */

typedef struct { uint8_t a, b; } GbRgnPick;

/* Run the region view on `gs` until a key leaves it. `town` = the Town Map tables the screen already located (B568: the view
 * never scans for them; gen 0 = not there). `cur_a`/`cur_b` = the map the save stands on (Gen 1: id, 0; Gen 2: group,
 * number); `g2` = the opened Gen-2 ROM tables (NULL on Gen 1). The shell's tile source, legend and map cells are restored
 * to what they were; the caller repaints its own screen. */
int gbregion_run(GbScreen* gs, uint8_t gen, const RomGbTown* town, GbReadFn read, void* ctx, uint32_t size, const RomGbMap2* g2,
                 uint8_t cur_a, uint8_t cur_b, uint8_t* buf, GbRgnPick* pick);
#endif

#endif /* PDNA_GBREGION_H */

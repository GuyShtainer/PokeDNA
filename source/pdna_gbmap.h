#ifndef PDNA_GBMAP_H
#define PDNA_GBMAP_H

#include "gb_session.h"
#include "rom_gbplaces.h"   /* GbPlaces (B571) */

/*
 * BACKLOG #91 M1+M3 -- view of the Gen-1 (Red/Blue/Yellow) CURRENT map,
 * drawn on the shared GB-screen shell (pdna_gbscreen.h) from the user's own
 * ROM, located BY SHAPE (rom_gbmap.h/.c). No connections/stitching (M2,
 * unbuilt): the whole current map's own Blocks array is read once, the
 * D-pad/L/R pan a 5x5-block viewport inside it (clamped to the map's own
 * bounds -- nothing past the edge is ever rendered, so there is no halo to
 * get wrong), SELECT is the shell's own 1:1<->stretched toggle, B closes.
 *
 * M3 (teleport, `can_edit` only): A enters a place-cursor mode (D-pad moves
 * a target block, panning the viewport as needed; A confirms through a
 * dialog, B cancels back to the plain view) that writes the player's own
 * wXCoord/wYCoord (gb1_warp.h) -- confined to THIS map (a cross-map
 * teleport needs the all-maps browser, M2, per the design doc's own phased
 * plan). START restores the pre-placement position once per visit.
 *
 * `s` is the active resident Gen-1 GbSession (the same one Trainer/Bag
 * already read the player's own position off of via gb_fields.c's
 * GBF_MAP_ID/POS_X/POS_Y). `can_edit` gates M3 exactly the way every other
 * Gen-1/2 write screen on this menu is gated by its caller (pdna_gen12.c);
 * a false `can_edit` still allows the read-only M1 view.
 */
void pdna_gbmap_gen1(GbSession* s, bool can_edit);

/* B568: the arena tail as scan scratch for either map screen: GBJ_LEND_BYTES when that much is free, else `least`. NULL when
 * not even that. *len = the bytes lent; give it back with gb12_arena_tail_release(). */
uint8_t* gbmap_scan_lend(uint32_t least, uint32_t* len);

/* B571: the info pages' loan. The scan's scratch as gbmap_scan_lend gives it and, for a fresh visit when the tail holds
 * 1,024 bytes more, room behind it for the saved file of found places (`file`) and its proof buffer (`proof`). Both NULL
 * otherwise (always in the delta build, which has no card). False when not even the scratch is free. One loan: give it back
 * with gb12_arena_tail_release(). */
typedef struct { uint8_t* scratch; uint32_t len; GbPlaces* file; void* proof; } GbmapLoan;
bool gbmap_info_lend(GbmapLoan* l, bool fresh, uint32_t least);

#endif /* PDNA_GBMAP_H */

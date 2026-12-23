#ifndef PDNA_DECOR_H
#define PDNA_DECOR_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_trainer.h"   /* PkGame */
#include "rom_map.h"        /* RomCtx */

/* The Decor screen (P471 G2-1): plain UI, no ROM art, so it exists in both builds. Category list
 * ("Used n/cap") -> category view (held ids, x copies, placed) -> A: Add / Remove one / Put away.
 * Names come from the ROM's gDecorations table when `rc` is non-NULL and resolves, else "No. N".
 * Edits stay in sb1 in RAM; returns true iff sb1 changed -- the CALLER owns the save prompt
 * (like bag_screen: app_hold_sb1). This screen calls no commit and makes no SD access.
 * Ruby/Sapphire/Emerald only: FRLG (no decorations) returns false at once. */
bool decor_screen(uint8_t* sb1, PkGame game, const RomCtx* rc);

/* The decoration's name from the ROM's own table, "No. N" when it cannot be read. Reads the ROM. */
void decor_name(const RomCtx* rc, uint8_t id, char out[17]);

/* B566 S2b: choose a decoration to put in a base. A friend's base offers every id; the own base only the ones the
 * player holds and has not placed. Returns the id 1-120, or 0 (back). Mode 3; uses mon_decomp. */
int decor_pick(uint8_t* sb1, PkGame game, const RomCtx* rc, bool friend_base);

#endif

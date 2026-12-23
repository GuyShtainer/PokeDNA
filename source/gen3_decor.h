#ifndef GEN3_DECOR_H
#define GEN3_DECOR_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_trainer.h"   /* PkGame */

/*
 * Decorations (P471 G1, item 5080 part 1): the eight inventories, the copies placed in the
 * player's room and the own secret base, and "put away". Pure C over a reassembled SaveBlock1.
 *
 * Ruby/Sapphire (PK_RS) and Emerald only. FRLG has neither decorations nor a base: every call
 * returns 0 / false for PK_FRLG, and for any bad argument.
 *
 * Each byte is a decoration id, 0 = empty. Categories (cat 0..7): Desk, Chair, Plant, Ornament,
 * Mat, Poster, Doll, Cushion. Capacities 10,10,10,30,30,10,40,10.
 *
 * F12: placed items stay in the inventory. dc_put_away clears the placed id and its position
 * byte only; dc_held is unchanged. dc_remove (discarding a copy) is refused while every held
 * copy of that id is placed.
 */

#define DC_CATS         8
#define DC_ROOM_SLOTS   12    /* playerRoomDecorations[12] + positions[12]            */
#define DC_BASE_SLOTS   16    /* own base (secret base slot 0): decorations[16] +0x12 */
#define DC_PLACED_MAX   (DC_ROOM_SLOTS + DC_BASE_SLOTS)   /* 28 */

int     dc_cat_count(PkGame g);                              /* 8, or 0 for FRLG */
/* Category (0..7) of a decoration id from the game's own table; -1 for id 0 or id > 120. */
int     dc_id_category(uint8_t id);
/* Next/previous category, wrapping (dir > 0 forward, < 0 back); -1 for FRLG or a bad cat. */
int     dc_cat_step(PkGame g, int cat, int dir);
int     dc_cap(PkGame g, int cat);                           /* 0 when invalid   */
uint8_t dc_get(const uint8_t* sb1, PkGame g, int cat, int i);/* 0 when invalid   */
int     dc_used(const uint8_t* sb1, PkGame g, int cat);      /* non-zero entries */
int     dc_held(const uint8_t* sb1, PkGame g, uint8_t id);   /* copies, all inventories */
int     dc_placed(const uint8_t* sb1, PkGame g, uint8_t id); /* room + own base  */

/* First empty slot of the category; false when full, id == 0, id > 120, or dc_id_category(id) != cat. */
bool    dc_add(uint8_t* sb1, PkGame g, int cat, uint8_t id);
/* Discard entry i; false if empty, or if dc_placed(id) >= dc_held(id). Compacts the
 * category (entries above i move down one, the last used slot is zeroed). */
bool    dc_remove(uint8_t* sb1, PkGame g, int cat, int i);

/* Fills out[] with the placed ids (room entries first, then the base), returns the count (<= 28). */
int     dc_placed_list(const uint8_t* sb1, PkGame g, uint8_t out[DC_PLACED_MAX]);
/* Count of non-zero placed bytes outside 1..120 (skipped by the list and by put-away, never modified). */
int     dc_placed_bad(const uint8_t* sb1, PkGame g);
/* Clears the placed_idx-th entry of dc_placed_list and its position byte; a desk, mat or brick also takes the dolls
 * standing on it (as the game does). Inventory unchanged. */
bool    dc_put_away(uint8_t* sb1, PkGame g, int placed_idx);

#endif

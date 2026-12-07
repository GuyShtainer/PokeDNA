#ifndef GEN3_ITEMS_H
#define GEN3_ITEMS_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_trainer.h"   /* PkGame */

/* Item bag pockets in SaveBlock1. Each slot is {u16 itemId, u16 quantity}; the
 * QUANTITY is XOR'd with the low 16 bits of the SaveBlock2 security key on
 * Emerald/FRLG (Ruby/Sapphire is plaintext). Offsets + capacities are per-game. */
typedef enum { POCKET_ITEMS = 0, POCKET_KEY, POCKET_BALLS, POCKET_TMHM, POCKET_BERRIES, POCKET_COUNT } PkPocket;

const char* pk_pocket_name(int pocket);
int      pk_pocket_cap(PkGame g, int pocket);
/* Which pocket an item BELONGS in (so an added item lands in the right pocket). Gen-3
 * item ids 1..348 are shared across RS/E/FRLG, so the ranges are game-independent. */
int      pk_item_pocket(uint16_t item_id);
uint16_t pk_bag_item(const uint8_t* sb1, PkGame g, int pocket, int slot);
uint16_t pk_bag_qty(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int pocket, int slot);
void     pk_bag_set(uint8_t* sb1, const uint8_t* sb2, PkGame g, int pocket, int slot,
                    uint16_t item_id, uint16_t qty);

/* PC item storage (P471-F): SaveBlock1 pcItems, plaintext {u16 id, u16 qty} (the quantity is NOT
 * XOR'd, unlike the bag). RS/Emerald 0x498 x 50 slots, FRLG 0x298 x 30 slots. The list is kept
 * compact (no gaps), the way the game's item PC does. */
#define PK_PC_MAX_QTY 999
int      pk_pc_cap(PkGame g);
uint16_t pk_pc_item(const uint8_t* sb1, PkGame g, int slot);
uint16_t pk_pc_qty(const uint8_t* sb1, PkGame g, int slot);
/* id 0 + qty 0 removes `slot` and compacts the list. Otherwise stores id/qty at `slot`; a slot
 * past the first empty one lands on the first empty one (never a gap). Returns false and changes
 * nothing for: bad slot/game, qty > 999, id 0 with qty != 0, qty 0 with an id, an id outside the
 * game's item table, a key item (pk_item_pocket == POCKET_KEY), or a full list when appending. */
bool     pk_pc_set(uint8_t* sb1, PkGame g, int slot, uint16_t id, uint16_t qty);

#endif /* GEN3_ITEMS_H */

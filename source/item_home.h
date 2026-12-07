#ifndef ITEM_HOME_H
#define ITEM_HOME_H
/* P471 B1: the give-request record and the give-target rule (pure C; stdint/stdbool only).
 * The ItemHomeReq INSTANCE is not defined here: B2-2 puts it in pdna_gen12.c as EWRAM_BSS.
 * The destination rows g3gb_item_dests()/g3gb_item_dest_rows() are declared in gen3_to_gb.h and
 * defined in item_home.c (see the note there). */
#include <stdint.h>
#include <stdbool.h>

typedef struct {
  uint8_t kind, box, slot, dest;
  uint16_t item, pad;
} ItemHomeReq;
_Static_assert(sizeof(ItemHomeReq) == 8, "ItemHomeReq is 8 bytes");

/* May `give_item` be given to the cell under the cursor? True only for a Gen-3 mon that is not a
 * native Gen-1/2 cell, not an egg, holds nothing, is not pending delete, is not the source cell
 * itself, and when give_item is not Mail. */
bool item_give_target_ok(bool cell_is_gen3_mon, bool is_native, bool is_egg, uint16_t held_item,
                         bool pending_delete, bool is_source, uint16_t give_item);
#endif

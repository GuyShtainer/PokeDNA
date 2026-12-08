#ifndef PDNA_DELIVER_H
#define PDNA_DELIVER_H
/* P471 H2: deliver the waiting items of the item parcel (/PokeDNA/xfer/items.pdp) when a Gen-3 save opens.
 * view_save calls it once, only when app_can_edit() (Omega). sb1/sb2/game are the open save's buffers (file-static in
 * pdna_main.c, hence passed in); pcs is the PC box source the "A Pokemon in the PC" row runs one pdna_box() on.
 * An absent / bad / empty parcel returns silently. Later keeps every entry. A parcel entry is removed ONLY after a verified
 * commit (bag/Item PC) or a true item-hand result (Pokemon). */
#include <stdint.h>
#include <stdbool.h>
#include "gen3_trainer.h"   /* PkGame */
#include "pdna_box.h"       /* BoxSource */

void deliver_waiting(BoxSource* pcs, uint8_t* sb1, const uint8_t* sb2, PkGame game, bool have_pc);
#endif

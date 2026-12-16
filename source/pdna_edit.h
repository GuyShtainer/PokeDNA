#ifndef PDNA_EDIT_H
#define PDNA_EDIT_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_mon.h"
#include "gen3_edit.h"

/* Editable field ids (shared with the inline-editable summary). */
enum {
  F_SPECIES, F_NICK, F_LEVEL, F_NATURE, F_ABILITY, F_SHINY, F_GENDER,
  F_ITEM, F_FRIEND,
  F_CURHP,   /* BACKLOG #231: current HP (party only; box = "-", inert) */
  F_STATUS,  /* B525: status condition (party only, not an egg, not at HP 0; else "-" / "FNT", inert) */
  F_IV0, F_IV1, F_IV2, F_IV3, F_IV4, F_IV5,
  F_EV0, F_EV1, F_EV2, F_EV3, F_EV4, F_EV5,
  F_MV0, F_MV1, F_MV2, F_MV3,
  /* A move's MAXIMUM PP is not stored — it is base PP scaled by the slot's PP Ups
   * (gen3_edit.h). So the two are separate rows: "Max PP n" moves the PP Ups, which is
   * the only thing that can move a maximum, and "PP n" is the current value. */
  F_PPU0, F_PPU1, F_PPU2, F_PPU3,
  F_PP0, F_PP1, F_PP2, F_PP3,   /* current PP of each move (0..max) */
  F_OT,
  /* Region sits ABOVE the place it scopes, and editing it re-homes the met location. */
  F_BALL, F_METREGION, F_METLOC, F_METLEVEL, F_METGAME,
  F_CT0, F_CT1, F_CT2, F_CT3, F_CT4, F_CT5,   /* contest condition: cool/beauty/cute/smart/tough/sheen */
  /* Contest RIBBON rank (BACKLOG #60) — highest rank won per category, 0..4
   * (GC_RANK_NONE..MASTER, gen3_contest.h). Distinct from F_CT0..4 above, which are
   * the condition STATS (raised by Pokeblocks) the mon enters a contest WITH; these
   * are the RESULT — what it has already WON. */
  F_RIB0, F_RIB1, F_RIB2, F_RIB3, F_RIB4,     /* cool/beauty/cute/smart/tough rank */
  F_NUM
};

/* Edit one field: A-press (picker / keyboard / toggle) and dpad LEFT/RIGHT adjust
 * (dir -1/+1, big = L/R shoulders). Shared by the field list and the inline summary. */
void em_field_press(int field, EditMon* e, const PkMon* cur);
void em_field_adjust(int field, int dir, bool big, EditMon* e, const PkMon* cur);

/* Gen-3 origin-game id (1..15) -> short name ("Emerald", "FireRed", "Colo/XD"…). */
const char* pk_metgame_name(uint8_t g);

/* Field-edit screen for ONE Pokémon (PKHeX-style). is_party => 100-byte record,
 * else 80-byte box record. Edits an in-RAM working copy with a live preview.
 * On START + confirm it writes the edited record (100/80 bytes) to out_rec and
 * returns true; B cancels and returns false. It does NOT touch the SD — the
 * caller persists out_rec via the gated verified-write path. */
bool pdna_edit(const uint8_t* rec, bool is_party, uint8_t* out_rec);

#endif /* PDNA_EDIT_H */

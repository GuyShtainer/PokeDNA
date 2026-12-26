/* Listed event and Colosseum/XD Pokemon (B577). Only text and yes/no leave source/gift_check.c: no row,
 * level, id or name. pk2_hook_gift, the other half, is declared in gen3_legality2.h.
 *
 * Pure C (no tonc, no FatFs). */
#ifndef GIFT_CHECK_H
#define GIFT_CHECK_H

#include <stdint.h>
#include "gen3_legality2.h"

/* The check line under a "Where is it from?" pick (ids in origin_pick.h: Colosseum, XD, official event,
 * bonus disc, Pokemon Box egg). NULL when this file has nothing to say for that pick. R is the report the
 * pick is offered under: it already says whether the RNG search refused an event row, so no second search. */
const char* pk2_gift_pick_line(const PkMon* m, uint8_t pick, const Pk2Report* R);

/* Is `move` one an event egg of this Pokemon's line carried that no learnset table lists? Information for the
 * checker's move row only; it proves nothing about the Pokemon asked about. */
bool pk2_gift_egg_move(uint16_t species, uint16_t move);

#if defined(__GNUC__) && !defined(PK_GIFT_IMPL)
/* Weak no-answer fallback so a link without gift_check.c still builds. Same posture as ingame_trades.h. */
__attribute__((weak)) const char* pk2_gift_pick_line(const PkMon* m, uint8_t pick, const Pk2Report* R) {
  (void)m; (void)pick; (void)R; return 0;
}
__attribute__((weak)) bool pk2_gift_egg_move(uint16_t species, uint16_t move) {
  (void)species; (void)move; return false;
}
#endif

#endif /* GIFT_CHECK_H */

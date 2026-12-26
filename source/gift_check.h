/* Listed event and Colosseum/XD Pokemon (B577). Only text and yes/no leave source/gift_check.c: no row,
 * level, id or name. pk2_hook_gift, the other half, is declared in gen3_legality2.h.
 *
 * Pure C (no tonc, no FatFs). */
#ifndef GIFT_CHECK_H
#define GIFT_CHECK_H

#include <stdint.h>
#include "gen3_mon.h"

/* The check line under a "Where is it from?" pick (ids in origin_pick.h: Colosseum, XD, official event,
 * bonus disc, Pokemon Box egg). NULL when this file has nothing to say for that pick. */
const char* pk2_gift_pick_line(const PkMon* m, uint8_t pick);

#if defined(__GNUC__) && !defined(PK_GIFT_IMPL)
/* Weak no-answer fallback so a link without gift_check.c still builds. Same posture as ingame_trades.h. */
__attribute__((weak)) const char* pk2_gift_pick_line(const PkMon* m, uint8_t pick) {
  (void)m; (void)pick; return 0;
}
#endif

#endif /* GIFT_CHECK_H */

/* Box-sweep ordering for the legality screen (B560 A2). Pure C so a host test can drive it.
 * One entry per listed cell: 4 bytes; 30 of them = 120 B on the screen's stack. */
#ifndef LEGALITY_SWEEP_H
#define LEGALITY_SWEEP_H
#include <stdint.h>

typedef struct { uint8_t slot, grade, ninv, nsus; } SwHit;

/* True when `a` is listed before `b`: worse grade first (by pk2_grade_rank, NEVER the raw grade
 * value, because CANNOT TELL = 3 would sort above ILLEGAL), then more hard rows, then more suspect
 * rows, then slot order. */
int sweep_before(const SwHit* a, const SwHit* b);
/* Stable insertion sort of n <= 30 entries by sweep_before. */
void sweep_sort(SwHit* h, int n);
/* The sweep lists only cells that raised something real: QUESTIONABLE or ILLEGAL. */
int sweep_lists(uint8_t grade);

#endif

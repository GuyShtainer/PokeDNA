#ifndef STATUS_COND_H
#define STATUS_COND_H

#include <stdint.h>

/* Status condition core (B525), pure C, shared by every generation.
 * Bits (format facts): sleep turns 0-2, PSN 3, BRN 4, FRZ 5, PAR 6, Gen-3-only TOX 7.
 * One short-tag form everywhere: "OK", "FNT", "SLPn", "PSN", "TOX", "BRN", "FRZ", "PAR". */

#define SC_TAG_MAX 5   /* longest tag "SLP7" + NUL */

/* Write the tag for status byte `st` at current HP `hp` (hp 0 -> "FNT" first) into out.
 * gen 1..3 picks the retail priority. Returns the length written (0 if out is unusable). */
int sc_tag(int gen, uint8_t st, uint16_t hp, char* out, int n);

/* Next/previous canonical state (dir > 0 forward, else back), wrapping: OK, SLP1-7, PSN,
 * [TOX in gen 3], BRN, FRZ, PAR. A multi-bit or unknown byte steps to OK (0). */
uint8_t sc_step(int gen, uint8_t st, int dir);

/* A-press: any ailment -> OK, OK -> PSN. */
uint8_t sc_press(uint8_t st);

#endif

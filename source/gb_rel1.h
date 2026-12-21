#ifndef GB_REL1_H
#define GB_REL1_H

/* B548-C: the related-flags core for Gen-1 story trainers (pure C: no tonc). rgm1x_related (rom_gbmap.c) lists the flags a
 * trainer's win also writes; gbml1_row_related (gb_maplist1.c) turns one row into that list + a GbRel1Sum; this file applies it
 * to a session (all or nothing, with the caller's touched mask) and words the dialog lines. "Flags only": an item is never
 * added or removed. */
#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb_flags_rw.h"
#include "rom_gbmap.h"

/* The dialog's counts. n = the entries. badge/gym are 0 or 1; trainers = events that are another trainer row of the same map;
 * other = every other event; res = entries the win clears (on = 0), counted in none of badge/gym/trainers/other. tog_on / tog_off are for b548d (object toggles). gift / item: the walk saw an item give. */
typedef struct { uint8_t n, badge, gym, trainers, other, tog_on, tog_off, gift, item, res; } GbRel1Sum;

#define GBREL1_LINE_LEN 32u
#define GBREL1_LINES    4u

/* Sets (beat) or clears every entry: target = beat ? e->on : !e->on. An entry already at its target is skipped (no write, no mask
 * bit). Otherwise gbfl_set_in on fld[e->fs] then one XOR of mask bit base[e->fs] + e->bit. fs >= nfs or a key >= xbits refuses.
 * On any failure every entry this call changed is put back, in reverse (value and mask bit) and false is returned. Never commits. */
bool gbrel1_apply(GbSession* s, GbGame g, const GbField* fld, const uint16_t* base, unsigned nfs, uint8_t* xmask,
                  uint32_t xbits, const GbRel1* e, uint8_t n, bool beat);

/* B548f2-F2: the honest list. Compacts e[0..n) in place to the entries a gbrel1_apply with the same `beat` would really change (an entry
 * already at its target is dropped) and returns how many are left. masked_only (the un-beat of a row this visit's "beat with A" made):
 * keep only entries whose mask bit is set, the ones that beat changed. An unreadable entry (fs >= nfs, key >= xbits) is dropped. */
uint8_t gbrel1_keep(GbSession* s, GbGame g, const GbField* fld, const uint16_t* base, unsigned nfs, const uint8_t* xmask,
                    uint32_t xbits, GbRel1* e, uint8_t n, bool beat, bool masked_only);

/* The dialog's lines 0-3 (see pdna_layout.h PDNA_ML_REL_*); returns how many are used (0 when m->n == 0). Each <= 28 glyphs. */
int gbrel1_lines(const GbRel1Sum* m, bool beat, char lines[GBREL1_LINES][GBREL1_LINE_LEN]);

#endif /* GB_REL1_H */

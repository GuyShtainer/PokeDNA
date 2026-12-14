#ifndef GB_MLKEYS_H
#define GB_MLKEYS_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb_flags.h"
#include "gb_fields.h"     /* GbField */
#include "gb_maplist2.h"   /* GBML2_* key space */

/*
 * B509-L2 (review B1): the Gen-2 map lists' row `flag` is a KEY (gb_maplist2.h): 0..2047 an event-flag bit, 2048..2063 a bit of the
 * daily region, 2064..2095 a fruit-tree bit (B514-F). These helpers are the ONE place a key is read or written, so the list, the panel's
 * flip log (pdna_gbmap2.c) and the join/dirty checks all read the right region. Pure C (host-tested over the real saves by
 * tests/host_gbmaplist2_test.c).
 */

/* The save field a key lives in: GBF_EVENT_FLAGS_BASE_G2 (< 2048), GBF_DAILY_FLAGS_G2 (2048..2063), GBF_FRUIT_TREES_G2 (2064..2095),
 * else GBF_FIELD_COUNT (B514-F). */
GbField gbml2_key_field(uint16_t key);

/* The key's bit, read through the live session. False on an unreadable region or a key >= GBML2_KEYS. A fruit key (B514-F) reads true
 * only when its tree bit AND wDailyFlags1 bit 4 are both set. */
bool gbml2_key_get(const GbSession* s, GbGame g, uint16_t key);

/* Is the key one the tool may WRITE? Event keys: yes. Daily keys: Crystal yes (measured save offset); Gold/Silver only once
 * GBML2_GS_DAILY_MEASURED is set (the offset is an inference until an emulator save diff proves it). Fruit keys (B514-F): also need
 * GBML2_FRUIT_MEASURED. Keys >= GBML2_KEYS: no. */
bool gbml2_key_editable(GbGame g, uint16_t key);
/* The same decision with the fruit switch passed in (the pure form the tests drive both ways). */
bool gbml2_key_editable_m(GbGame g, uint16_t key, bool fruit_measured);

/* Writes the key's bit (a no-op writes nothing; a fruit key after a daily reset leaves the reset's bytes, as the game does). GBS_ERR_ARG for a key that is not editable or out of range. Setting a fruit key true
 * when wDailyFlags1 bit 4 is clear does the game's morning reset first (zero the 4 tree bytes, set bit 4), then sets the tree bit
 * (plan Q4: both ways); setting it false clears the tree bit only. */
GbsStatus gbml2_key_set(GbSession* s, GbGame g, uint16_t key, bool v);

#endif /* GB_MLKEYS_H */

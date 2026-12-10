#ifndef GB_MLKEYS_H
#define GB_MLKEYS_H

#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb_flags.h"
#include "gb_maplist2.h"   /* GBML2_* key space */

/*
 * B509-L2 (review B1): the Gen-2 map lists' row `flag` is a KEY (gb_maplist2.h): 0..2047 an event-flag bit, 2048..2063 a bit of the
 * daily region. These helpers are the ONE place a key is read or written, so the list, the panel's flip log (pdna_gbmap2.c) and
 * the join/dirty checks all read the right region. Pure C (host-tested over the real saves by tests/host_gbmaplist2_test.c).
 */

/* The key's bit, read through the live session. False on an unreadable region or a key >= GBML2_KEYS. */
bool gbml2_key_get(const GbSession* s, GbGame g, uint16_t key);

/* Is the key one the tool may WRITE? Event keys: yes. Daily keys: Crystal yes (measured save offset); Gold/Silver only once
 * GBML2_GS_DAILY_MEASURED is set (the offset is an inference until an emulator save diff proves it). Keys >= GBML2_KEYS: no. */
bool gbml2_key_editable(GbGame g, uint16_t key);

/* Writes the key's bit (a no-op writes nothing). GBS_ERR_ARG for a key that is not editable or out of range. */
GbsStatus gbml2_key_set(GbSession* s, GbGame g, uint16_t key, bool v);

#endif /* GB_MLKEYS_H */

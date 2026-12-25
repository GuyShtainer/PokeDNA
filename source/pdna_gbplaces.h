#ifndef PDNA_GBPLACES_H
#define PDNA_GBPLACES_H

#include "rom_gbplaces.h"

/* B571: the card side of the saved file of found places. No tonc, so tests/host_gbplaces_card_test.c links it. */

/* /PokeDNA/gbmap<gen>.loc into *f. No file, another length or a failed read: *f is all zero (which holds no record). */
void gbplaces_read(uint8_t gen, GbPlaces* f);

/* After a fill: log what became of the places, and write the file when the fill put a record in it. The write is the
 * verified one and only when app_can_edit(); refused or failed is one log line and nothing else. */
void gbplaces_done(uint8_t gen, const GbPlaces* f, GbplHow how);

#endif /* PDNA_GBPLACES_H */

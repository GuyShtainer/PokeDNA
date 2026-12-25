#ifndef PDNA_GBPLACES_H
#define PDNA_GBPLACES_H

#include "rom_gbplaces.h"

/* B571: the card side of the saved file of found places. No tonc, so tests/host_gbplaces_card_test.c links it. */

/* The delta build has no card: GBPLACES_ON folds the callers' file path away, so the map files carry no build switch. */
#ifdef PDNA_DELTA
#define GBPLACES_ON 0
static inline bool gbplaces_read(uint8_t gen, GbPlaces* f) { (void)gen; (void)f; return false; }
static inline void gbplaces_done(uint8_t gen, const GbPlaces* f, GbplHow how) { (void)gen; (void)f; (void)how; }
static inline bool gbplaces_may_keep(bool edit_session) { (void)edit_session; return false; }
#else
#define GBPLACES_ON 1
/* /PokeDNA/gbmap<gen>.loc into *f. No file, another length or a failed read: *f is all zero (which holds no record).
 * False when the card failed: the file may hold other games' records, so the caller must not write over it. */
bool gbplaces_read(uint8_t gen, GbPlaces* f);

/* After a fill: log what became of the places, and write the file when the fill put a record in it. The write is the
 * verified one and only when app_can_edit(); refused or failed is one log line and nothing else. */
void gbplaces_done(uint8_t gen, const GbPlaces* f, GbplHow how);

/* May this visit write the file: an edit session (a read-only one holds its save file open, which a re-mount would
 * make stale), an Omega, and no write of it that failed since the start. */
bool gbplaces_may_keep(bool edit_session);
void gbplaces_session_reset(void);   /* test seam */
#endif

#endif /* PDNA_GBPLACES_H */

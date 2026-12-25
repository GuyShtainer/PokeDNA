#ifndef PDNA_GBLEARN_H
#define PDNA_GBLEARN_H

#include "rom_gblearn.h"

/* B571: open a ROM's level-up table the cheapest way there is. No tonc, so tests/host_gbplaces_card_test.c links it. */

/* The ROM open now. `fil`: its FIL* and `path` the file it came from; NULL, NULL for a ROM in the image (no file). */
typedef struct {
  GbReadFn    read;
  void*       ctx;
  void*       fil;
  const char* path;
} GblRom;

/* The built-in row, else the saved place (/PokeDNA/gbmap<gen>.loc), else the search; a search that found the table is
 * written to that file when gbplaces_may_keep(edit_session). One whole-file pass at most. The ROM file is closed around
 * the write (a refused write re-mounts the card) and opened again. False: no table, or the file would not open again
 * (it is then closed). `scratch`: >= 2048 bytes, 4-aligned, in use only during the call. */
bool gblearn_open(RomGbLearn* rl, uint8_t gen, uint32_t id_hash, uint32_t size, const GblRom* rom, uint8_t* scratch,
                  uint32_t len, bool edit_session);

#endif /* PDNA_GBLEARN_H */

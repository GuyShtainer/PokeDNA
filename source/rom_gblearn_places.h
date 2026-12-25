#ifndef ROM_GBLEARN_PLACES_H
#define ROM_GBLEARN_PLACES_H

#include "rom_gbjoin.h"     /* GbjFileSum, gbj_file_sum_ok */
#include "rom_gblearn.h"
#include "rom_gbplaces.h"

/*
 * B571: the level-up table's place in the saved file of found places (rom_gbplaces.h). Pure C. A saved place is a HINT:
 * it is used only when the header hash and the size match, its range holds, rom_gblearn_open_at accepts the table there
 * and BOTH totals of the whole file agree. The order of a whole open is pdna_gblearn.h's.
 */

/* The one whole-file pass of an open: made at the first need, then reused. A pass that failed is not made again. */
typedef struct GblPass {
  GbjFileSum s;
  bool       tried;
} GblPass;

/* True when the file was read through (p->s then holds its totals). `scratch`: >= 2048 bytes. */
bool gbl_pass(GblPass* p, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch, uint32_t len);

/* What a lookup needs of a record, small enough for a stack: the file it came from may then be overwritten. */
typedef struct {
  uint32_t off, a, b;
  uint8_t  bank;
} GblPlace;

/* The learn places an ok `f` holds for this header hash and size whose range holds, newest first. The count. */
uint32_t rom_gblearn_places_take(const GbPlaces* f, uint8_t gen, uint32_t hash, uint32_t size, GblPlace out[GBPL_GAMES]);

/* Open at the first of the `n` places that passes on the ROM in hand. `scratch`: the pass's buffer, >= 2048 bytes.
 * Returns 1 and an opened `*rl`; 0 with `*rl` zeroed, and the caller searches with rom_gblearn_open. */
int rom_gblearn_open_places(RomGbLearn* rl, uint8_t gen, GbReadFn read, void* ctx, uint32_t size, const GblPlace* p,
                            uint32_t n, uint8_t* scratch, uint32_t len, GblPass* pass);

/* The record of an opened `*rl`: the key, the totals and the learn place; no map row. */
void rom_gblearn_place_rec(GbPlacesRec* rec, const RomGbLearn* rl, uint32_t hash, const GbjFileSum* s);

#endif /* ROM_GBLEARN_PLACES_H */

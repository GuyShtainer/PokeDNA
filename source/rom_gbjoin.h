#ifndef ROM_GBJOIN_H
#define ROM_GBJOIN_H

#include "rom_gbmap.h"
#include "rom_gbmap2.h"
#include "rom_gbtown.h"

/*
 * rom_gbjoin -- everything a Game Boy map screen locates in its ROM, in ONE gb_shapescan pass (B568). Pure C.
 * Each result is exactly what the module's own open gives. Returns true when the map tables (g) are located. The others
 * are optional and say so themselves (x->ok / c->ok / t->gen), and a missing one never refuses g. A failed read refuses
 * everything: false, and all three left unlocated. scratch / scratch_len as the separate opens want them (>= 2048).
 */
bool gbj1_open(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len);
bool gbj2_open(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len);

#endif /* ROM_GBJOIN_H */

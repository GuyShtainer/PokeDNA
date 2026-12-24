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

/*
 * The visit cache: what one visit to a map screen has located, so that coming back (a marker switch, the lists, a
 * declined PLACE, a region pick) scans nothing again. A stack local of the screen, zeroed to start; zero it again to
 * forget. A result is used again only when the ROM opened NOW has the same size, the same source (fused or card) and the
 * same header bytes 0x100..0x14F. Only a successful open is kept, and no reader, context or file is kept with it: the
 * outputs get the reader given now. The caller still opens the ROM and checks its title before every call.
 */
typedef struct { uint32_t size, hash; uint8_t fused, ok; } GbVisitKey;
typedef struct { GbVisitKey key; RomGbMap1 g; RomGbMap1X x; RomGbTown t; } Gbj1Visit;
typedef struct { GbVisitKey key; RomGbMap2 g; RomGbMap2Colour c; RomGbTown t; } Gbj2Visit;

/* gbj1_open / gbj2_open through the cache. g is required; x, c and t may be NULL when the caller has no use for them
 * (they are still located and kept). The scratch is used only when the ROM has to be scanned. False = refused: the
 * outputs are unlocated and nothing is kept. */
bool gbj1_visit_open(Gbj1Visit* v, bool fused, RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len);
bool gbj2_visit_open(Gbj2Visit* v, bool fused, RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len);

/* The scratch a map screen lends a scan when that much is free: chunks of 4,096, a quarter of the reads of 2,048. */
#define GBJ_LEND_BYTES 8192u

#endif /* ROM_GBJOIN_H */

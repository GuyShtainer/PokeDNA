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
 * The built-in places (B569): where the scanner found its patterns in four known ROMs (rom_gbjoin_known.h). A row is used
 * only when the header hash and the size match, every stored place still passes its own matcher, the same decides as the
 * scan's accept it with every table the screens use, AND both totals of the whole file agree (gbj_file_sum_ok: the header's
 * checksum, and the row's order-dependent total). The checksum alone misses edits that cancel out; the ordered total
 * is there to catch them (32 bits, not a proof). Tables are always read from the ROM in hand. Any miss or failed read: false, all three zero, and the
 * caller scans. It never refuses a ROM.
 */
#define GBJ_KNOWN_OFFS 16u
typedef struct {
  uint32_t hash, size;             /* the visit key's header hash (0x100..0x14F) and the file's size */
  uint32_t mix;                    /* the file's order-dependent total, as gbj_file_sum_ok makes it */
  uint8_t  n[GB_SHAPE_JOBS];       /* hits kept per job, in the joined scan's job order */
  uint32_t off[GBJ_KNOWN_OFFS];    /* the hits, job after job */
} GbjKnownRow;

/* Reads the whole file in chunks and makes both totals. Returns true when the sum of every byte but 0x14E and 0x14F equals
 * their big-endian word (16 bits); *mix receives the order-dependent total over the file's little-endian 32-bit words, the
 * last one zero-padded (a += word; b = rotl32(b, 5) + a; mix is b, modulo 2^32). False on a failed read, *mix then 0. size > 0x14F,
 * scratch_len >= 2048 (false, too, when not even one 512-byte chunk fits). Reads through the guard q (a direct call, so the stack walk needs nothing declared here). The one
 * definition of both totals: the app and tools/gen_gbknown.c call it. */
bool gbj_file_sum_ok(GbReadGuard* q, uint32_t size, uint8_t* scratch, uint32_t scratch_len, uint32_t* mix);

bool gbj1_open_known(RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
                     uint8_t* scratch, uint32_t scratch_len);
bool gbj2_open_known(RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx, uint32_t size,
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
 * (they are still located and kept). A fill tries the built-in places first, then scans. The scratch is used only for a
 * fill. False = refused: the
 * outputs are unlocated and nothing is kept. */
bool gbj1_visit_open(Gbj1Visit* v, bool fused, RomGbMap1* g, RomGbMap1X* x, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len);
bool gbj2_visit_open(Gbj2Visit* v, bool fused, RomGbMap2* g, RomGbMap2Colour* c, RomGbTown* t, GbReadFn read, void* ctx,
                     uint32_t size, uint8_t* scratch, uint32_t scratch_len);

/* The scratch a map screen lends a scan when that much is free: chunks of 4,096, a quarter of the reads of 2,048. */
#define GBJ_LEND_BYTES 8192u

#endif /* ROM_GBJOIN_H */

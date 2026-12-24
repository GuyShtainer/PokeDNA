/* P472-Z1-B: the Game Boy Town Map data (Gen 1: Red/Blue/Yellow; Gen 2: Gold/Silver/Crystal), located BY SHAPE in the user's
 * own ROM. Pure C: no tonc, no FatFs, no GBA headers. All I/O goes through the caller's GbReadFn, so tests/host_gbtown_test.c
 * runs this exact code on the PC against the corpus ROMs.
 *
 * What is found (the decomps gave only the table shapes and sizes; every anchor below was re-derived from the corpus bytes):
 *   Gen 1: ExternalMapEntries (37 x 3 B: coord nibbles y|x, name ptr) with InternalMapEntries right behind it (4 B: group
 *          ceiling, coord, name ptr; 0xFF ends) = the map id -> cell table; CompressedMap (run-length: high nibble tile,
 *          low nibble run, 0-terminated, 360 cells); WorldMapTileGraphics (16 tiles, 2bpp) found by the loader's own idiom.
 *   Gen 2: Landmarks (96 x 4 B: x+8, y+16 pixels, name ptr), JohtoMap and KantoMap (360 tile ids + 0xFF each, back to back)
 *          and TownMapGFX (LZ, 48 tiles) found by the loader's idiom. */
#ifndef ROM_GBTOWN_H
#define ROM_GBTOWN_H

#include <stdint.h>
#include <stdbool.h>
#include "gb_shapescan.h"      /* brings gb_sprite_codec.h */
#include "gb_sprite_codec.h"   /* GbReadFn */

#define RGT_SCRATCH_MIN   2048u
#define RGT1_EXT_N        37u      /* ExternalMapEntries rows: map ids 0 .. FIRST_INDOOR_MAP - 1 */
#define RGT1_FIRST_INDOOR 37u
#define RGT1_INT_MAX      80u      /* InternalMapEntries rows scanned before the table is refused */
#define RGT1_MAP_CELLS    360u     /* 20 x 18 */
#define RGT1_TILES_BYTES  256u     /* WorldMapTileGraphics: 16 tiles */
#define RGT2_LM_N         96u      /* landmark rows */
#define RGT2_MAP_CELLS    360u
#define RGT2_KANTO_ROWS   48u      /* Kanto owns this many landmark rows, from the one named PALLET TOWN (Crystal row 47, Gold/Silver row 46) */

typedef struct {
  GbReadFn read;
  void*    ctx;
  uint32_t size;
  uint8_t  gen;            /* 1 or 2; 0 = not located (every offset below is 0) */
  uint32_t bank_base;      /* file offset of the bank the name table sits in (name ptrs 0x4000.. are relative to it) */
  /* Gen 1 */
  uint32_t ext_off;        /* ExternalMapEntries */
  uint32_t int_off;        /* InternalMapEntries */
  uint8_t  int_n;          /* its rows (without the 0xFF end) */
  uint32_t rle_off;        /* CompressedMap */
  uint32_t tiles_off;      /* WorldMapTileGraphics, 256 B */
  /* Gen 2 */
  uint32_t lm_off;         /* Landmarks, RGT2_LM_N rows */
  uint32_t map_off[2];     /* JohtoMap, KantoMap: 360 tile ids each, a 0xFF behind each */
  uint32_t gfx_off;        /* TownMapGFX: the LZ blob (48 tiles once decompressed) */
  uint8_t  kanto_first;    /* first Kanto landmark row, located by its name (PALLET TOWN); Kanto is kanto_first .. +RGT2_KANTO_ROWS-1 */
} RomGbTown;

/* Locate the tables for `gen` (1 or 2). scratch/scratch_len (>= RGT_SCRATCH_MIN) is used only during the call. Fail-closed:
 * false leaves gen = 0 and every offset 0, never a half-located result. Each anchor must be found EXACTLY once. */
bool rgt_open(RomGbTown* t, GbReadFn read, void* ctx, uint32_t size, uint8_t gen, uint8_t* scratch, uint32_t scratch_len);

/* Gen 1: the cell and name pointer of map `map_id` (external row for ids below RGT1_FIRST_INDOOR, else the first internal row
 * whose group ceiling is above the id). x, y are the cell's column and row (0..15). False for an unlocated table. */
bool rgt1_entry(const RomGbTown* t, uint8_t map_id, uint8_t* x, uint8_t* y, uint16_t* name_ptr);

/* Gen 1: decode CompressedMap into out[RGT1_MAP_CELLS] as tile numbers 0..15 (the 16 tiles of WorldMapTileGraphics).
 * False when the stream does not fill exactly 360 cells. */
bool rgt1_map(const RomGbTown* t, uint8_t* out);

/* Gen 2: landmark row `idx` (0..RGT2_LM_N-1): the pixel position (x, y) it marks on the 160 x 144 screen (the +8/+16 bias of
 * the table removed) and its name pointer. */
bool rgt2_landmark(const RomGbTown* t, uint8_t idx, int16_t* px, int16_t* py, uint16_t* name_ptr);

/* Gen 2: the region (0 = Johto, 1 = Kanto) a landmark row is drawn on. Row 0 (the "special" row), the ship row after Kanto and
 * every row before kanto_first are Johto's. Gold/Silver have one Johto landmark fewer than Crystal, so the split is per ROM. */
uint8_t rgt2_region_of(const RomGbTown* t, uint8_t idx);

/* Gen 2: the 360 tile ids of region `region` (0 Johto, 1 Kanto) into out[RGT2_MAP_CELLS]. */
bool rgt2_map(const RomGbTown* t, uint8_t region, uint8_t* out);

/* Either gen: read the name text a pointer from the tables names (the game's own charmap bytes, 0x50-terminated) into out,
 * at most cap-1 bytes + a 0x50. Returns the byte count (without the terminator), 0 on a bad pointer. */
uint8_t rgt_name_raw(const RomGbTown* t, uint16_t name_ptr, uint8_t* out, uint8_t cap);

/* ---- B568: the open in two halves, so one gb_shapescan pass can serve several modules (rom_gbjoin.c) ----------------
 * jobs() fills the job records and points them at `h`; decide() reads the hits after the pass. */
#define RGT_JOBS 3u
typedef struct { uint32_t off[RGT_JOBS][2]; } RgtHits;
extern const GbShapeRule rgt1_rules[RGT_JOBS];
extern const GbShapeRule rgt2_rules[RGT_JOBS];
void rgt_jobs(uint8_t gen, GbShapeJob* jobs, RgtHits* h);
bool rgt_decide(RomGbTown* t, uint8_t gen, const GbShapeJob* jobs);   /* t->read / ctx / size set by the caller, the rest zero */

#endif

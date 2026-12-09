/* P472-Z1-A: the pure downsample behind the Game Boy map screens' zoom-out levels (1/2 and 1/4), as Gen 3's
 * zoom works on its map. No tonc, no FatFs: tests/host_gbmapzoom_test.c compiles this file on the PC.
 *
 * One map BLOCK is 4 x 4 tiles of GB 2bpp (16 B a tile, rows of two bitplane bytes, bit 7 = leftmost pixel).
 *   level 1 (1/2): the block becomes 2 x 2 tiles  (each output pixel comes from a 2 x 2 pixel group)
 *   level 2 (1/4): the block becomes 1 tile       (each output pixel comes from a 4 x 4 pixel group)
 * The rule is written once and pinned: the output pixel is the colour index (0..3) that most pixels of its
 * group carry; a tie goes to the HIGHER index (the darker shade, so thin outlines survive). The output tile's
 * palette slot is the slot most of its source tiles carry; a tie goes to the LOWER slot.
 *
 * The cache holds the reduced tiles of every block seen at the current level. Its key is (level, block): a
 * level change resets it, so tiles built for one level are never served at another. */
#ifndef GB_MAPZOOM_H
#define GB_MAPZOOM_H

#include <stdint.h>
#include <stdbool.h>

#define GBMZ_BLOCK_TILES  16u     /* 4 x 4 source tiles in a block */
#define GBMZ_MAX_BLOCKS   128u    /* a retail blockset is at most 2048 B = 128 blocks of 16 ids */
#define GBMZ_MAX_TILES    (GBMZ_MAX_BLOCKS * 4u)          /* level 1 is the larger: 4 tiles a block */
#define GBMZ_TILES_BYTES  (GBMZ_MAX_TILES * 16u)          /* 8192 */
#define GBMZ_SLOT_BYTES   GBMZ_MAX_TILES                  /* one palette slot per output tile */

/* Output tiles per block at `level`: 4 (level 1), 1 (level 2), 0 for any other level. */
uint8_t gbmz_per_block(uint8_t level);

/* Index of output tile `q` of `block` at `level`. q counts row-major over the block's output tiles
 * (level 1: 0..3 = TL, TR, BL, BR; level 2: 0). Returns 0xFFFF for an invalid level, block or q. */
uint16_t gbmz_tile_index(uint8_t level, uint16_t block, uint8_t q);

/* Reduce one block. src[i] is the 16-byte 2bpp tile at block position i (row-major 4 x 4; NULL reads as colour 0);
 * slot[i] its palette slot (0..7). Writes gbmz_per_block(level) tiles (16 B each) to out_tiles and one slot per
 * tile to out_slot. Returns false (nothing written) for an invalid level or a NULL pointer. */
bool gbmz_reduce(const uint8_t* const src[16], const uint8_t slot[16], uint8_t level,
                 uint8_t* out_tiles, uint8_t* out_slot);

/* The cache. tiles = GBMZ_TILES_BYTES, slot = GBMZ_SLOT_BYTES, both caller-owned (the screen's arena tail). */
typedef struct {
  uint8_t* tiles;
  uint8_t* slot;
  uint8_t  built[GBMZ_MAX_BLOCKS / 8u];
  uint8_t  level;
} GbMzCache;

/* (Re)bind the buffers and start empty at `level`. */
void gbmz_cache_reset(GbMzCache* c, uint8_t* tiles, uint8_t* slot, uint8_t level);
/* Has `block` been built AT THIS LEVEL? A different `level` than the cache's is always false. */
bool gbmz_cache_has(const GbMzCache* c, uint8_t level, uint16_t block);
/* Reduce `block` into the cache (see gbmz_reduce) and mark it built. False on a bad level/block/pointer. */
bool gbmz_cache_build(GbMzCache* c, uint8_t level, uint16_t block, const uint8_t* const src[16], const uint8_t slot[16]);

#endif

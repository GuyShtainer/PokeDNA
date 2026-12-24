#ifndef GB_SHAPESCAN_H
#define GB_SHAPESCAN_H

#include <stdint.h>

#include "gb_sprite_codec.h"   /* GbReadFn */

/*
 * gb_shapescan -- one forward pass over a Game Boy ROM for up to GB_SHAPE_JOBS shape patterns at once (B568).
 * The window rule is gb_scanwin.h's. Pure C: no tonc, no FatFs, no statics.
 *
 * A pattern is a const GbShapeRule (in ROM): the matcher, its length, and a cheap GATE that is tried before the matcher
 * is called -- the range of first bytes it can start with, and up to two range tests at fixed offsets. A gate must be
 * IMPLIED by its matcher (never a new condition): every position the matcher accepts passes the gate.
 * A job is the RAM half: where the hit offsets go and how many there were.
 */

#define GB_SHAPE_JOBS 16u

typedef int (*GbShapeCb)(const uint8_t* w);   /* reads w[0 .. rule->look - 1], nothing else */

typedef struct GbShapeRange {   /* passes when lo <= w[off] <= hi */
  uint16_t off;
  uint8_t  lo, hi;
} GbShapeRange;

#define GB_SHAPE_NOTEST { 0u, 0x00u, 0xFFu }   /* the unused test: every byte passes */

typedef struct GbShapeRule {
  GbShapeCb    cb;
  uint16_t     look;
  uint8_t      p0_lo, p0_hi;   /* every first byte the pattern allows */
  GbShapeRange r[2];
} GbShapeRule;

typedef struct GbShapeJob {
  const GbShapeRule* rule;
  uint32_t* off;   /* caller-owned, `cap` entries: the first `cap` hit offsets, ascending */
  uint32_t  cap;
  uint32_t  n;     /* every hit is counted, so n > cap means "too many" */
} GbShapeJob;

/* The window needed for a pattern of `look` bytes is gb_scanwin.h's: the carry plus one 512-byte chunk.
 * Returns 1 with every job's n / off filled. Returns 0 -- and no job may be used -- when a read fails (no further read
 * is made), when the scratch or the file is too small for the longest pattern, or when njobs is 0 or over
 * GB_SHAPE_JOBS. Each job is offered every position 0 .. size - its OWN look. */
int gb_shapescan(GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len,
                 GbShapeJob* jobs, uint32_t njobs);

#endif /* GB_SHAPESCAN_H */

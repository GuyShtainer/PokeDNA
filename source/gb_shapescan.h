#ifndef GB_SHAPESCAN_H
#define GB_SHAPESCAN_H

#include <stdint.h>

#include "gb_sprite_codec.h"   /* GbReadFn */

/*
 * gb_shapescan -- one forward pass over a Game Boy ROM for up to GB_SHAPE_JOBS shape patterns at once (B568).
 * The window rule is gb_scanwin.h's. Pure C: no tonc, no FatFs, no statics.
 *
 * A pattern is a const GbShapeRule (in ROM): the matcher, its length, and a cheap GATE that is tried before the matcher
 * is called. A gate must be IMPLIED by its matcher (never a new condition): every start the matcher accepts passes it.
 *   - PIVOT: `key` is the offset of the byte the pattern is found by (0 for most). The scanner walks the file once and,
 *     at byte q, offers the rule the start q - key when that byte is in k_lo .. k_hi.
 *   - two range tests at fixed offsets from the START.
 *   - RELATION (at most ONE rule of a set, key 0, look >= 3): `rel` nonzero means the rule is not found by its key byte
 *     but by (uint8_t)(w[2] - w[0]) == rel, tried at every q before the gate word; k_lo / k_hi are not read.
 * ZERO SKIP: eight zero bytes at a word-aligned place let q move on by four, only when NO rule of the set could accept a
 * start whose key byte and next three bytes are all zero (worked out from the gates), and the scratch is word-aligned.
 * A job is the RAM half: where the hit offsets go and how many there were. Jobs are tried from index 0 up, so put the
 * ones that are entered most often first.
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
  uint16_t     look;           /* bytes from the start the matcher may read */
  uint16_t     key;            /* < look */
  uint8_t      k_lo, k_hi;     /* every value the pattern allows at w[key] */
  GbShapeRange r[2];           /* off < look, lo <= hi */
  uint8_t      rel;            /* 0 = none */
} GbShapeRule;

typedef struct GbShapeJob {
  const GbShapeRule* rule;
  uint32_t* off;   /* caller-owned, `cap` entries: the first `cap` hit offsets (START of the pattern), ascending */
  uint32_t  cap;
  uint32_t  n;     /* every hit is counted, so n > cap means "too many" */
} GbShapeJob;

/* The window needed is gb_scanwin.h's carry plus one 512-byte chunk, for a look of
 * max(key) + max(look - key) over the rules.
 * Returns 1 with every job's n / off filled. Returns 0 -- and no job may be used -- when a read fails (no further read
 * is made), when the scratch is too small, when the file is shorter than the longest pattern, when njobs is 0 or over
 * GB_SHAPE_JOBS, or when a rule breaks the limits above. Each job is offered every start 0 .. size - its OWN look. */
int gb_shapescan(GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len,
                 GbShapeJob* jobs, uint32_t njobs);

/* "Any failed read refuses the whole open": an open reads through this wrapper (scan AND the reads that decide the hits),
 * so it can ask afterwards. Once one read has failed, no further read is made. */
typedef struct GbReadGuard {
  GbReadFn read;
  void*    ctx;
  uint8_t  failed;
} GbReadGuard;

bool gb_readguard_read(void* guard, uint32_t off, void* dst, uint32_t len);   /* `guard` is a GbReadGuard* */

#endif /* GB_SHAPESCAN_H */

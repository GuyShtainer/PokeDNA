#ifndef GB_ART_PICK_H
#define GB_ART_PICK_H

#include <stdint.h>
#include <stdbool.h>
#include "fused_gb.h"

/*
 * gb_art_pick -- B524-H1: "one model, two sources" for the Game Boy readers (box art, GB
 * screens, item text). A fused Game Boy ROM (fused_gb.h) is the FIRST source; the SD file is
 * the fallback. Pure C (stdint/stdbool/fused_gb.h only) so tests/host_b524h1_test.c runs the
 * decision and the dispatching reader on the PC with a stub SD reader.
 *
 * FUSED MISS means any of: no fused directory, no fused entry of this generation, an
 * ambiguous one (fused_gb_rom() false), or a fused ROM whose cartridge title is not the title
 * of the game the open save belongs to. The cart build has no fused SAVES, so fused_gb_rom()
 * answers "the only ROM of that generation" -- a fused Gold must not override a registered
 * Crystal (review F4). The "game the save belongs to" is carried as `want_hash`: the 8-bit
 * hash of the 11 title bytes at 0x134 of the SD ROM the save is registered with (0 = no
 * reference known, e.g. nothing registered: the fused ROM is taken as is).
 *
 * FUSED-POINTER RULE (fused_gb.h): a FusedGbSlice base is a raw cart address. Never hand it
 * to f_write/disk_write, never touch it from an SD callback or IRQ, never write a fused LOC
 * record to the SD .loc cache.
 */

#define GBAS_TITLE_OFF 0x134u
#define GBAS_TITLE_LEN 11u

/* Same shape as GbReadFn (gb_sprite_codec.h): 1 on success. */
typedef bool (*GbasReadFn)(void* ctx, uint32_t off, void* dst, uint32_t len);

/* Where one generation's ROM bytes come from; gbas_read() dispatches on `fused`. */
typedef struct {
  GbasReadFn   sd;        /* the FatFs-backed reader, iff !fused (first: tools/stack_edges.txt pins @0) */
  void*        sd_ctx;
  FusedGbSlice slice;     /* valid iff fused                                  */
  uint8_t      fused;     /* 1 = read the slice, 0 = call sd                  */
} GbasSrc;

/* 8-bit hash of the 11 title bytes, never 0 (0 means "no reference"). */
uint8_t gbas_title_hash(const uint8_t t[GBAS_TITLE_LEN]);

/* Read the title at 0x134 through gbas_read() over `s` and hash it. false when the read fails. */
bool gbas_src_title_hash(const GbasSrc* s, uint8_t* out);

/* The fused ROM slice of `gen` iff fused_gb_rom(gen) hits AND (want_hash == 0 OR its title
 * hashes to want_hash). Never touches the SD. */
bool gbas_fused_pick(uint8_t gen, uint8_t want_hash, FusedGbSlice* out);

/* Pick the source: the fused slice first; else, when `sd` is non-NULL, the SD reader. false
 * when neither exists (`s` is then zeroed). */
bool gbas_choose(GbasSrc* s, uint8_t gen, uint8_t want_hash, GbasReadFn sd, void* sd_ctx);

/* Bind `s` to the SD reader alone (no fused lookup): what the registration path hashes. */
void gbas_bind_sd(GbasSrc* s, GbasReadFn sd, void* sd_ctx);

/* The ONE read function: a GbasReadFn over a `const GbasSrc*` ctx. Fused: bounds-checked
 * fused_gb_slice_read(); SD: the stored reader. */
bool gbas_read(void* ctx, uint32_t off, void* dst, uint32_t len);

#endif /* GB_ART_PICK_H */

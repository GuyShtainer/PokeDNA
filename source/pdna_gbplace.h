/* P472-W5D: the place name of a Game Boy map, as Gen 3's map screen shows its place ("PETALBURG~"): Gen 1 the Town Map entry of the
 * map id, Gen 2 the landmark of the map. Pure C (no tonc, no FatFs): the caller resolves it ONCE when a map loads and keeps the
 * short text, so nothing reads the ROM while a frame is drawn. */
#ifndef PDNA_GBPLACE_H
#define PDNA_GBPLACE_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_gbtown.h"
#include "rom_gbmap2.h"

#define GBPLACE_GLYPHS 20   /* the most glyphs ever kept (the Game Boy HUD row is 20 cells); a longer name keeps one fewer and ends in "~" */
#define GBPLACE_BUF    28   /* the caller's buffer (a glyph can take several UTF-8 bytes) */

/* Gen `gen` (1: a = map id; 2: a = group, b = number; g2 is the opened Gen-2 tables). `t` is the located Town Map tables (NULL or
 * unlocated -> false). Writes the readable name into out[GBPLACE_BUF]; false (out untouched) when the lookup fails.
 * `room` = the glyphs the caller can show (HUD: its whole row); a name longer than that keeps room-1 and ends in "~". Clamped to 2..GBPLACE_GLYPHS. */
bool gbplace_name(const RomGbTown* t, const RomGbMap2* g2, uint8_t gen, uint8_t a, uint8_t b, uint8_t room, char* out);

#endif

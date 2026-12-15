#ifndef GB_ROMTITLE_H
#define GB_ROMTITLE_H

#include <stdint.h>
#include <stdbool.h>

/* B524-H2: which Game Boy ROM a fused (cart-space) copy has to be before a reader may serve the open save from
 * it. Pure C (no tonc, no FatFs) so the host tests run it over a stub reader. The header title lives at
 * 0x134: measured on the corpus, Red "POKEMON RED", Yellow "POKEMON YELLOW", Gold "POKEMON_GLD", Crystal
 * "PM_CRYSTAL". A fused ROM of the WRONG game would locate its tables and draw a plausible but wrong map, so a
 * mismatch is a refusal that falls through to the SD file, never a guess. */
typedef enum {
  GBRT_RED_BLUE = 0,   /* Gen 1, any save the Yellow detector does not call Yellow (Red and Blue share their tables) */
  GBRT_YELLOW,         /* Gen 1, a save the Yellow detector recognises */
  GBRT_GOLD_SILVER,    /* Gen 2, Gold or Silver */
  GBRT_CRYSTAL         /* Gen 2, Crystal */
} GbRomTitleWant;

typedef bool (*GbRomTitleRead)(void* ctx, uint32_t off, void* dst, uint32_t len);

/* true when the ROM behind `read` carries the title `want` asks for; false on a short read or any other title. */
bool gb_romtitle_matches(GbRomTitleRead read, void* ctx, GbRomTitleWant want);

#endif /* GB_ROMTITLE_H */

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
  GBRT_CRYSTAL,        /* Gen 2, Crystal */
  GBRT_GEN1_ANY        /* B542b: Gen 1, the player has not said which game (matches nothing; every Gen-1 ROM is view-only) */
} GbRomTitleWant;

typedef bool (*GbRomTitleRead)(void* ctx, uint32_t off, void* dst, uint32_t len);

/* true when the ROM behind `read` carries the title `want` asks for; false on a short read or any other title. */
bool gb_romtitle_matches(GbRomTitleRead read, void* ctx, GbRomTitleWant want);

/* B542a: the Gen-1 map's three-valued rule. NONE = no ROM opened; WRONG = unreadable header or not Red/Blue/Yellow;
 * RO = another Gen-1 game (the map opens view-only); OK = the wanted family (editable). */
enum { GB1RC_NONE = 0, GB1RC_WRONG, GB1RC_RO, GB1RC_OK };

/* Classify the ROM behind `read` for a Gen-1 `want` (GBRT_RED_BLUE or GBRT_YELLOW; any other want = WRONG). */
int gb_romtitle_gen1_class(GbRomTitleRead read, void* ctx, GbRomTitleWant want);

/* B542b: the game a save's BASE file name suggests (after the last '/', case-insensitive): "yellow" 3, "blue" 2,
 * "red" 1, else 0. Values equal BC_ORIGIN_YELLOW/BLUE/RED. */
int gb_game_from_name(const char* path);

/* Arm order: OK fused > OK SD > RO fused > RO SD > WRONG (fused first) > NONE. Returns the winning class and sets
 * *use_fused to the arm that holds it (false when NONE). */
int gb_romtitle_gen1_best(int fused_cls, int sd_cls, bool* use_fused);

#endif /* GB_ROMTITLE_H */

#ifndef PDNA_GBMAPINFO_H
#define PDNA_GBMAPINFO_H

#include <stdbool.h>
#include <stdint.h>

/*
 * P472-M1: the info page that opens the Game Boy map screens (Gen 1 and Gen 2), the twin of
 * pdna_map.c's Gen-3 "MAP (from your ROM)" page. One drawer for both generations; each gen's map
 * screen fills a GbMapInfo from its own ROM readers and acts on the answer:
 *
 *   GBMAPINFO_VIEW   A  -> open the map view (only when `ok`; otherwise snd_deny and stay)
 *   GBMAPINFO_LISTS  START -> the map lists (only when `lists`; otherwise snd_deny and stay)
 *   GBMAPINFO_GAME   SEL -> set the game the save is from (only when `game`; otherwise snd_deny and stay)
 *   GBMAPINFO_BACK   B  -> leave the map screen
 *
 * The page draws in the Mode-3 UI, so it runs with the GB-screen shell CLOSED.
 */
typedef struct {
  uint8_t     gen;        /* 1 or 2                                                       */
  bool        ok;         /* the ROM opened and the saved map was read                    */
  bool        lists;      /* START opens the map lists (Gen 2 only, from the lists lane)   */
  const char* err;        /* shown instead of the map rows when !ok (a static string)      */
  const char* note;       /* B542a: a warning line under the rows when ok (Gen 1: the ROM is another game); 0 = none */
  bool        game;       /* B542b: Gen 1, SEL sets the game the save is from (the page offers it)   */
  char        game_line[28]; /* B542b: "Game: RED" ... or the unset line; "" = none                 */
  char        rom[24];    /* ROM file name (no folder), "" when the ROM is fused in         */
  uint16_t    groups;     /* Gen 2: group count                                           */
  uint16_t    maps;       /* total map count (Gen 1: num_maps)                            */
  uint8_t     group;      /* Gen 2 map group; unused on Gen 1                             */
  uint8_t     num;        /* Gen 1 map id / Gen 2 map number                              */
  uint8_t     x, y;       /* the saved position, in steps                                 */
  uint8_t     w, h;       /* map size in blocks                                           */
  uint8_t     people;     /* object events                                                */
  uint8_t     warps;
  uint8_t     signs;      /* Gen 1 signs / Gen 2 background events                        */
} GbMapInfo;

enum { GBMAPINFO_BACK = 0, GBMAPINFO_VIEW = 1, GBMAPINFO_LISTS = 2, GBMAPINFO_GAME = 3 };

/* Draw the page and wait for A / START / B. Returns one of GBMAPINFO_*. */
int gbmapinfo_page(const GbMapInfo* in);

#endif /* PDNA_GBMAPINFO_H */

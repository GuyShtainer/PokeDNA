/* Places the region map cannot take you to by pointing at them (see map_places.h).
 *
 *  - SKY PILLAR is mapsec 85 with a rect at grid (19,10), but that cell is OWNED by mapsec 46
 *    (ROUTE 131), so the region cursor can never name it. Retail remaps it the same way.
 *  - Sky Pillar's maps are 24.77..24.85; 24.83 is NOT one of them (it is Shoal Cave). Rayquaza
 *    stands on the TOP floor, 24.85.
 *  - FRLG's islands ARE selectable, just on a view the player has to know to switch to.
 *  - Nothing here is gated by a story flag in the ROM data we read, so the list shows the
 *    places whatever the save has done. More revealing than retail: fine for a save viewer. */
#include "map_places.h"

static const MapPlace HOENN[] = {
  { "SKY PILLAR TOP",     "Rayquaza is here",          24,  85, 0x55, 0 },
  { "DESERT RUINS",       "Regirock",                  24,   6, 0x52, 0 },
  { "ISLAND CAVE",        "Regice",                    24,  67, 0x51, 0 },
  { "ANCIENT TOMB",       "Registeel",                 24,  68, 0x53, 0 },
  { "SOUTHERN ISLAND",    "Latias or Latios",          26,  10, 0x49, 0 },
  { "MARINE CAVE",        "Kyogre",                    24, 103, 0xCB, 1 },
  { "TERRA CAVE",         "Groudon",                   24, 105, 0xCD, 1 },
  { "NAVEL ROCK TOP",     "Ho-Oh",                     26,  75, 0xD3, 1 },
  { "NAVEL ROCK BOTTOM",  "Lugia",                     26,  87, 0xD3, 1 },
  { "FARAWAY ISLAND",     "Mew",                       26,  57, 0xC9, 1 },
  { "BIRTH ISLAND",       "Deoxys",                    26,  58, 0xC8, 1 },
  { "SKY PILLAR",         "entrance, from Route 131",  24,  77, 0x55, 0 },
  { "SEALED CHAMBER",     "the braille room",          24,  71, 0x4E, 0 },
  { "SEALED CHAMBER 2",   "inner room",                24,  72, 0x4E, 0 },
  { "UNDERWATER SEALED",  "the dive room above it",    24,  70, 0x4F, 0 },
  { "ARTISAN CAVE",       "Smeargle, first floor",     24, 100, 0xCA, 1 },
  { "MIRAGE TOWER",       "first floor",               24,  94, 0xC7, 1 },
  { "DESERT UNDERPASS",   "by Route 114",              24,  98, 0xD1, 1 },
  { "ALTERING CAVE",      "on Route 103",              24, 106, 0xD2, 1 },
  { "MAGMA HIDEOUT",      "first floor, Jagged Pass",  24,  86, 0xC6, 1 },
  { "TRAINER HILL",       "entrance, by Route 111",    26,  60, 0xD4, 1 },
};

/* Kanto + Sevii: Navel Rock is on SEVII 4-5, Birth Island on SEVII 6-7. */
static const MapPlace KANTO[] = {
  { "NAVEL ROCK",   "Lugia and Ho-Oh",  2,  0, 174, 0 },
  { "BIRTH ISLAND", "Deoxys",           2, 56, 187, 0 },
};

#define N_HOENN ((int)(sizeof HOENN / sizeof HOENN[0]))
#define N_KANTO ((int)(sizeof KANTO / sizeof KANTO[0]))

/* The i-th row that is visible on `g`, or null. Bounded by the table size. */
static const MapPlace* nth(PkGame g, int i) {
  if (i < 0) return 0;
  if (g == PK_FRLG) return (i < N_KANTO) ? &KANTO[i] : 0;
  for (int k = 0; k < N_HOENN; k++) {
    if (HOENN[k].em_only && g != PK_EMERALD) continue;
    if (i == 0) return &HOENN[k];
    i--;
  }
  return 0;
}

int map_places_count(PkGame g) {
  int n = 0;
  while (nth(g, n)) n++;
  return n;
}

const MapPlace* map_places_get(PkGame g, int i) { return nth(g, i); }

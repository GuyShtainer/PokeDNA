#ifndef MAP_PLACES_H
#define MAP_PLACES_H
/* The PLACES list of the map viewer: spots the region map cannot take you to by pointing.
 * Pure C (no tonc); the tables are read by pdna_map.c and checked against the ROMs in
 * tests/host_rommap_test.c. Rows flagged em_only are listed on Emerald only (the event
 * islands and the Emerald-only caves do not exist in Ruby/Sapphire). */
#include <stdint.h>
#include "gen3_trainer.h"      /* PkGame */

typedef struct {
  const char* name;            /* <= 17 characters: the list column ends before x 170 */
  const char* note;            /* <= 27 characters: the one-line caption at y134      */
  uint8_t group, num;          /* the map to open in the tile view                    */
  uint8_t section;             /* that map's own mapsec (the test checks it)          */
  uint8_t em_only;             /* 1 = Emerald only                                    */
} MapPlace;

#define MAP_PLACE_NAME_MAX 17
#define MAP_PLACE_NOTE_MAX 27

int              map_places_count(PkGame g);          /* rows listed for this game      */
const MapPlace*  map_places_get(PkGame g, int i);     /* null when i is out of range    */

#endif

#ifndef ROM_GBPLACES_H
#define ROM_GBPLACES_H

#include "rom_gbjoin.h"

/*
 * rom_gbplaces -- the saved file of found places (B571): /PokeDNA/gbmap1.loc and gbmap2.loc, one per generation, four games
 * each, newest first. Pure C, no FatFs. A record is a HINT, as a built-in row is: gbj1/2_visit_fill (rom_gbjoin.h) uses it
 * only when the header hash and the size match, every stored place still passes its matcher and decide on the ROM in hand,
 * and both totals of the whole file agree. It holds a hash, a size, places and totals only.
 *
 * The file is the struct below, byte for byte (little-endian hosts and the GBA). Raise GBPL_VERSION whenever a map rule or a
 * decide changes (tests/host_gbplaces_test.c keeps the built-in rows' FNV beside it).
 */
#define GBPL_GAMES   4u
#define GBPL_VERSION 1u
#define GBPL_LEARN   8u   /* reserved for the level-up table's place; zero. Its last two bytes are spare and are checked. */

typedef struct {
  GbjKnownRow row;              /* row.mix is the file's order-dependent total */
  uint32_t a;                   /* the file's plain word total */
  uint8_t  learn[GBPL_LEARN];
} GbPlacesRec;

struct GbPlaces {
  uint8_t  magic[4];            /* "PDGP" */
  uint16_t version;
  uint8_t  gen, count;
  uint32_t check;               /* FNV-1a of every byte after this field */
  uint8_t  spare[4];
  GbPlacesRec rec[GBPL_GAMES];
};

_Static_assert(sizeof(GbPlacesRec) == 104u, "the record is part of the file format");
_Static_assert(sizeof(GbPlaces) == 432u, "the file is one sector");

/* True when `f` is a whole, unchanged file of this version and generation. The caller has checked the length. */
bool gbpl_ok(const GbPlaces* f, uint8_t gen);

/* The next record of an ok file for this header hash and size, from index *from (advanced past it); NULL when none. */
const GbPlacesRec* gbpl_find(const GbPlaces* f, uint32_t hash, uint32_t size, uint32_t* from);

/* Put `rec` at the front of `f`. A record of the same hash, size and totals is replaced; else the fifth falls out. An `f`
 * that is not ok for `gen` starts empty. Leaves the file sealed. `rec` must not lie inside `f`. */
void gbpl_put(GbPlaces* f, uint8_t gen, const GbPlacesRec* rec);

/* Recompute the checksum. */
void gbpl_seal(GbPlaces* f);

#endif /* ROM_GBPLACES_H */

#ifndef PDNA_MAPLIST_H
#define PDNA_MAPLIST_H

#include <stdint.h>
#include <stdbool.h>

/*
 * The map lists screens (P450-S5a, MAP-LISTS-DESIGN 4): a menu of four lists (Items, Hidden items,
 * Trainers, People) with their counts, and a plain list of names behind each. Generation-neutral:
 * everything that knows a game (the scanned row table, the flags, the ROM, the place names) comes
 * in through the MlOps table, so a Gen-1/2 scanner can reuse these screens. One static (EWRAM_BSS) holds the
 * per-visit filters; the per-call state lives in locals and in the borrower's buffer.
 *
 * S5b: LEFT/RIGHT step Items -> Hidden items -> Trainers -> People, SELECT opens the chooser (the list, then
 * its filter lines, "Where" and "Search a name"), L/R page by 15, START goes to the row's spot, B goes back.
 *
 * Runs in Mode 3 (the shared UI), so the caller leaves the map's Mode 0 first and rebuilds it after.
 */

/* List numbers (the same four as rom_maplist.h's ML_LIST_*). */
#define PDNA_ML_LISTS 4

/* One list's filter, kept for the visit (MAP-LISTS-DESIGN 4 "Filter menu"). The screens know only that a list has
 * a Show line, a Type line (Items / Hidden items only), an Opt line (Trainers: class; People: switchable) and a
 * Where line; what the numbers mean is the op's (Gen-3: rom_maplist.h ML_SHOW_* / ML_TYPE_* / ML_OPT_*). All 0 =
 * no filtering; where 0 = the whole game. */
typedef struct MlFilter { uint8_t show, type, opt, where; } MlFilter;

typedef struct MlOps {
  /* Gets the rows ready (the scan, with its progress line, on the first open). false = nothing to
   * show; the op has already said why. Called once by maplist_open. */
  bool      (*prepare)(void* ctx);
  /* Rows in `list`, and how many of them are taken / beaten / hidden. */
  int       (*count)(void* ctx, int list);
  int       (*marked)(void* ctx, int list);
  /* Builds the list's position -> row map under filter `f` and the name search `search` ("" = none); returns its
   * length. A name search may read the ROM for many rows: the op brackets those reads and draws its own progress
   * line BETWEEN brackets, never inside one. */
  int       (*open_list)(void* ctx, int list, const MlFilter* f, const char* search);
  /* The pick_rows_ex index buffer for the open list: room for at least `*cap` entries. */
  uint16_t* (*idx_buf)(void* ctx, int* cap);
  /* Text of the k-th row of the open list: name (with its "!" marker), place and state word. Free to read the ROM
   * (the op brackets its own transfers); called BEFORE anything is drawn for the row. */
  void      (*row_text)(void* ctx, int list, int k, char* name, int ncap, char* place, int pcap, char* state, int scap);
  /* START on the k-th row: aims the map at the row's entry (group, number, x, y), to be rebuilt by the caller once the
   * lists have closed. false = it could not be read; nothing changed and the lists stay up. */
  bool      (*jump)(void* ctx, int list, int k);
} MlOps;

/* The menu, then the list picked from it, until B on the menu. Returns true when a row's jump was taken (the
 * caller rebuilds the map at the place the op aimed it at), false on a plain exit. */
bool maplist_open(const MlOps* ops, void* ctx);

/* Forgets the per-visit state (filters, searches, cursors). map_view calls it once at entry; a jump and the
 * re-open that follows keep them (MAP-LISTS-DESIGN: kept for the visit). */
void maplist_reset(void);

#endif /* PDNA_MAPLIST_H */

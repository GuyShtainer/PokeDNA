#ifndef PDNA_MAPLIST_H
#define PDNA_MAPLIST_H

#include <stdint.h>
#include <stdbool.h>

/*
 * The map lists screens (P450-S5a, MAP-LISTS-DESIGN 4): a menu of four lists (Items, Hidden items,
 * Trainers, People) with their counts, and a plain list of names behind each. Generation-neutral:
 * everything that knows a game (the scanned row table, the flags, the ROM, the place names) comes
 * in through the MlOps table, so a Gen-1/2 scanner can reuse these screens. No statics here; the
 * per-call state lives in locals and in the borrower's buffer.
 *
 * Runs in Mode 3 (the shared UI), so the caller leaves the map's Mode 0 first and rebuilds it after.
 */

/* List numbers (the same four as rom_maplist.h's ML_LIST_*). */
#define PDNA_ML_LISTS 4

typedef struct MlOps {
  /* Gets the rows ready (the scan, with its progress line, on the first open). false = nothing to
   * show; the op has already said why. Called once by maplist_open. */
  bool      (*prepare)(void* ctx);
  /* Rows in `list`, and how many of them are taken / beaten / hidden. */
  int       (*count)(void* ctx, int list);
  int       (*marked)(void* ctx, int list);
  /* Builds the list's position -> row map; returns its length (the same as count()). */
  int       (*open_list)(void* ctx, int list);
  /* The pick_rows_ex index buffer for the open list: room for at least `*cap` entries. */
  uint16_t* (*idx_buf)(void* ctx, int* cap);
  /* Text of the k-th row of the open list. Free to read the ROM (the op brackets its own transfers);
   * called BEFORE anything is drawn for the row. */
  void      (*row_text)(void* ctx, int list, int k, char* name, int ncap, char* place, int pcap);
} MlOps;

/* The menu, then the list picked from it, until B on the menu. */
void maplist_open(const MlOps* ops, void* ctx);

#endif /* PDNA_MAPLIST_H */

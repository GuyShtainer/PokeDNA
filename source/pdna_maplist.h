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
  /* P450-S6, the A switch (ask-4504). All four may be NULL (no switching: A only selects). */
  /* Is flipping a flag allowed on this cart (Gen-3: app_can_edit)? false = read-only; why = the one-line reason. */
  bool        (*can_edit)(void* ctx);
  const char* (*why)(void* ctx);
  /* What A on the k-th row of the open list does (Gen-3: rom_maplist.h ML_SW_*), and how many OTHER rows share its flag
   * (*shared). -1 = the row could not be read. Pure reads of the live flag: never touches the ROM. */
  int       (*sw_kind)(void* ctx, int list, int k, int* shared);
  /* Flips the k-th row's flag in the live save block (and the visit's touched mask). Does NOT rebuild the list. */
  bool      (*flip)(void* ctx, int list, int k);
} MlOps;

/* The menu, then the list picked from it, until B on the menu. Returns true when a row's jump was taken (the
 * caller rebuilds the map at the place the op aimed it at), false on a plain exit. */
bool maplist_open(const MlOps* ops, void* ctx);

/* ---- P450-S5c: the see-through panel over the map (MAP-LISTS-DESIGN 4b) ----------------------------------------
 * The same lists, drawn as a 14-cell text panel on the map's BG0 while the map stays up behind it. The map code
 * supplies the hooks below; everything about rows, filters and the chooser is this file's, so both views read and
 * write the one s_ml (filters, search, per-list cursor). */
typedef struct MlPanelEnv {
  /* Once per frame, after the vblank wait and the key poll: keeps the map's sprites alive. */
  void (*frame)(void* ctx);
  /* Aims the map at the k-th row of `list`. load=false: only when the row is on the map that is loaded (moves the
   * cursor and the camera at once), returns 1; returns 0 when the row is on another map (nothing done yet), -1 when the
   * row's place cannot be read. load=true: loads that map (OS-mode: no drawing during the transfer), returns 1 / -1; -2 = the
   * old map is gone (fatal): the panel ends with MLP_FAIL and the caller leaves the view.
   * The map code erases the panel's text when it loads a map; the caller redraws. */
  int  (*follow)(void* ctx, int list, int k, bool load);
  /* The map the screen shows now: its name, and the cursor's cell (line 0 of the panel). */
  const char* (*place)(void* ctx, int* x, int* y);
  /* Mode 3 round trip for the places that must draw in the shared UI (the first scan's progress line, a name search's
   * progress line, the keyboard): leave stops Mode 0; back rebuilds the map where it was and re-arms the panel's windows. */
  void (*leave)(void* ctx);
  void (*back)(void* ctx);
  /* The chooser draws across the whole width: true widens the darkened area to the full screen, false narrows it back. */
  void (*widen)(void* ctx, bool wide);
  /* P450-S6: a modal dialog in the panel's own Mode 0 (title, up to 4 body lines of at most PDNA_ML_DLG_COLS glyphs,
   * the prompt line); the map is hidden while it shows and back after. yesno: A = true, B = false; else A or B = true. The
   * caller redraws the panel. May be NULL: the panel then has no switch dialogs and A only says no. */
  bool (*ask)(void* ctx, const char* title, const char* const* lines, int nl, bool yesno);
  /* P472-PN1: OPTIONAL (NULL = the Gen-3 path: tte_erase_screen on the transparent text layer, and rows overwrite themselves
   * with space padding). A view whose text shares a bitmap with the map (the Game Boy map, Mode 3) sets it: the pixel rect
   * (x, y, w, h) must show the map again (repainted, darkened) with no text on it; the panel then draws ink only. */
  void (*erase)(void* ctx, int x, int y, int w, int h);
} MlPanelEnv;

/* How the panel ended. */
enum { MLP_FAIL = 0, MLP_STAY = 1, MLP_BACK = 2, MLP_FULL = 3 };

/* Runs the panel until START (MLP_STAY: the map is left at the row), B (MLP_BACK: the caller returns the map to where
 * the panel was opened), or the chooser's "View: full screen" (MLP_FULL: the caller opens the full-screen lists).
 * MLP_FAIL = nothing to show (the op said why). The caller has done the first scan already when one was needed. */
int maplist_panel(const MlOps* ops, void* ctx, const MlPanelEnv* env);

/* Forgets the per-visit state (filters, searches, cursors). map_view calls it once at entry; a jump and the
 * re-open that follows keep them (MAP-LISTS-DESIGN: kept for the visit). */
void maplist_reset(void);

#endif /* PDNA_MAPLIST_H */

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
typedef struct MlFilter { uint8_t show, type, opt, where; uint8_t kind; } MlFilter;
/* B509: `kind` picks a People group (0 = every group, n = group n - 1: rom_maplist.h ML_KIND_*). A tab is (list, kind). */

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
   * (*shared). -1 = the row could not be read. Reads the live flag; since B509-L4 a Gen-3 GIFT row also walks the giver's script in the ROM
   * (rom_gift_row_kind), so the op brackets that read with rmbl_pause/resume. Gen 1/2 never touch a ROM here. */
  int       (*sw_kind)(void* ctx, int list, int k, int* shared);
  /* Flips the k-th row's flag in the live save block (and the visit's touched mask). Does NOT rebuild the list. */
  bool      (*flip)(void* ctx, int list, int k);
  /* B509: how many rows of `list` are in People group kind-1 (kind 0 = the whole list); the tab line's counts. May be NULL
   * (the tab counts then come from `count`). Appended last so older MlOps tables stay valid. */
  int       (*count_kind)(void* ctx, int list, int kind);
  /* B513-R: is the k-th row of the open list a Gen-2 fruit tree (it reads as a daily gift, but its words say fruit); NULL = never. */
  bool      (*row_tree)(void* ctx, int list, int k);
  /* B548-C: the related flags a flip of the k-th row also writes (Gen-1 story trainers). Fills up to `cap` dialog lines (the strings live in ctx)
   * and returns how many; 0 = no offer. Called right before flip; may read the ROM (the op brackets it). NULL = never. */
  int       (*rel_text)(void* ctx, int list, int k, const char** lines, int cap);
  /* B548-C: the answer to that ask, called once before flip: all = A (the flip writes the related flags too); B = only this row on a one-way offer, but on an all-or-nothing offer B opens the second box ONLY THIS ONE? (its A: all = false, the own flag alone). NULL = never. */
  void      (*rel_take)(void* ctx, bool all);
  /* B548-C: the row's flag means "battled", win or lose (Oak's Lab rival): the panel says "battled." instead of "beaten.". NULL = never. */
  bool      (*row_battled)(void* ctx, int list, int k);
  /* B548f2-F4: what the row's STORY TRAINER warning may name: bit 0 = a badge changes, bit 1 = a gym state changes; -1 = unknown (the old words). NULL = -1. */
  int       (*rel_peek)(void* ctx, int list, int k);
  /* B548f2-F4: the soft-lock CAUTION, called once before the related-flags ask (so before "A all / B only this one"). NULL = never. */
  void      (*caution)(void* ctx, int list, int k);
} MlOps;

/* B509: the eight tabs, one const table: Items, Hidden, Trainers, People, Pokemon, Trees+rocks, Dolls, Other. A tab is
 * (list, kind). */
#define PDNA_ML_TABS 8
/* B509-F1: the prompt line under a switch dialog ("A switch", "A give again" for the re-give confirms, "A ok" when !yesno). */
const char* ml_dlg_yes(const char* title, bool yesno);
int ml_tab_list(int tab);   /* the tab's list number (0-3), -1 for a bad tab                            */
int ml_tab_kind(int tab);   /* the tab's MlFilter.kind (0 for the first three, 1-5 for the People tabs)  */
/* The next tab from `cur` in direction dir (+1 / -1), wrapping, skipping tabs whose count is 0. counts[PDNA_ML_TABS] = the
 * rows of each tab. Stays on `cur` when every other tab is empty; a bad `cur` or dir returns 0. Pure. */
int ml_tab_next(int cur, int dir, const uint16_t counts[PDNA_ML_TABS]);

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
  /* B509-L3: OPTIONAL (NULL = plain tte in the view's one ink). Draws the glyphs of `s` (ASCII 32..126, plus 0x7f = a round dot) starting at text
   * cell (cx, cy) (8 px cells) in colour `col` (ml_panelfmt.h MLF_C_*). The text may be wider than the cells it replaces; it never wraps. */
  void (*put)(void* ctx, int cx, int cy, const char* s, int col);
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
/* B509-L3: the same, under its new name; also forgets that the panel was opened, so a new visit's first panel starts on "this map" again. */
void maplist_visit_reset(void);

#endif /* PDNA_MAPLIST_H */

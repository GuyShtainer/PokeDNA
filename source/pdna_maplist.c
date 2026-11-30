/*
 * pdna_maplist.c -- the map lists menu and the plain lists behind it (P450-S5a).
 * See pdna_maplist.h. Built on pick_rows_ex (pdna_pick.h): the engine owns paging, the footer and
 * the dirty-row repaint; this file owns what a row looks like and the menu's four lines.
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_maplist.h"
#include "pdna_pick.h"
#include "pdna_layout.h"
#include "ui.h"

#define MENU_ROWS 5            /* the four lists + the dim People note */
#define MENU_NOTE 4

typedef struct {
  const MlOps* ops;
  void*        ctx;
  int          list;                       /* list screen only */
  int          count[PDNA_ML_LISTS];
  int          marked[PDNA_ML_LISTS];
} MlScreen;

static const char* const k_row_fmt[PDNA_ML_LISTS] = {
  PDNA_ML_ROW_ITEMS, PDNA_ML_ROW_HIDDEN, PDNA_ML_ROW_TRAINERS, PDNA_ML_ROW_PEOPLE
};

/* A row owns its whole rect (pick_rows' ROW REPAINT RULE): bar first, then the text. */
static void ml_bar(int y, bool sel) {
  ui_fill_rect(PDNA_FILT_BAR_X, y + PDNA_FILT_BAR_DY, PDNA_FILT_BAR_W, PDNA_FILT_BAR_H, sel ? UI_SEL : UI_BG);
}

static void menu_row(int i, int y, bool sel, void* vc) {
  const MlScreen* m = (const MlScreen*)vc;
  ml_bar(y, sel);
  if (i == MENU_NOTE) {                    /* the dim People line: never selectable text */
    (void)ui_ptext_fit(PDNA_ML_TEXT_X, y, PDNA_ML_TEXT_W, UI_DIM, PDNA_ML_PEOPLE_NOTE);
    return;
  }
  if (i < 0 || i >= PDNA_ML_LISTS) return;
  char line[48];
  siprintf(line, k_row_fmt[i], m->count[i], m->marked[i]);
  (void)ui_ptext_fit(PDNA_ML_TEXT_X, y, PDNA_ML_TEXT_W, sel ? UI_SELTEXT : UI_TEXT, line);
}

static void list_row(int k, int y, bool sel, void* vc) {
  const MlScreen* m = (const MlScreen*)vc;
  char name[40], place[32];
  name[0] = 0; place[0] = 0;
  m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place);
  ml_bar(y, sel);
  u16 ink = sel ? UI_SELTEXT : UI_TEXT;
  (void)ui_ptext_fit(PDNA_ML_NAME_X, y, PDNA_ML_NAME_W, ink, name);
  (void)ui_ptext_fit(PDNA_ML_PLACE_X, y, PDNA_ML_PLACE_W, sel ? UI_SELTEXT : UI_DIM, place);
}

static const char* const k_list_title[PDNA_ML_LISTS] = { "ITEMS", "HIDDEN ITEMS", "TRAINERS", "PEOPLE" };

/* One list: a plain pick_rows_ex of names (no filters yet: P450-S5b). START is the exit key: it jumps to the
 * next list (the return value), keeping nothing; A on a row re-enters the same list at that row with the
 * window top handed back in (top in/out), so the page stays still; B goes back to the menu (-1). Bounded:
 * a visit is at most MAX_REENTER A presses before it returns to the menu. */
#define MAX_REENTER 4096
static int list_screen(MlScreen* m, int list) {
  if (list < 0 || list >= PDNA_ML_LISTS) return -1;
  m->list = list;
  int n = m->ops->open_list(m->ctx, list);
  int cap = 0;
  uint16_t* idx = m->ops->idx_buf(m->ctx, &cap);
  if (n < 0) n = 0;
  if (!idx || cap <= 0) return -1;
  if (n > cap) n = cap;
  int top = 0, cur = 0, key = 0;
  for (int guard = 0; guard < MAX_REENTER; guard++) {
    const PickRowsEx ex = { idx, cap, PR_ROWH9 | PR_NOSORT, KEY_START, &top, &key };
    int r = pick_rows_ex(k_list_title[list], n, cur, list_row, m, 0, &ex);
    if (key == KEY_START) return (list + 1) % PDNA_ML_LISTS;
    if (r < 0) return -1;
    cur = r;                               /* A: nothing to open yet (S5b); stay on the row */
  }
  return -1;
}

void maplist_open(const MlOps* ops, void* ctx) {
  if (!ops || !ops->prepare || !ops->count || !ops->marked || !ops->open_list || !ops->idx_buf || !ops->row_text) return;
  if (!ops->prepare(ctx)) return;
  MlScreen m;
  memset(&m, 0, sizeof m);
  m.ops = ops; m.ctx = ctx;
  for (int l = 0; l < PDNA_ML_LISTS; l++) {
    m.count[l] = ops->count(ctx, l);
    m.marked[l] = ops->marked(ctx, l);
  }
  uint16_t idx[MENU_ROWS];
  int cur = 0, top = 0;
  for (;;) {
    const PickRowsEx ex = { idx, MENU_ROWS, PR_ROWH9 | PR_NOSORT, 0, &top, 0 };
    int r = pick_rows_ex(PDNA_ML_TITLE, MENU_ROWS, cur, menu_row, &m, 0, &ex);
    if (r < 0) return;                     /* B */
    cur = r;
    int next = r < PDNA_ML_LISTS ? r : -1;       /* the note row (A on it) just repaints the menu */
    for (int hop = 0; next >= 0 && hop < PDNA_ML_LISTS * 4; hop++) { cur = next; next = list_screen(&m, next); }
  }
}

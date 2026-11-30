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
#include "osk.h"
#include "snd.h"

#define MENU_ROWS PDNA_ML_LISTS   /* the four lists; the dim People note is painted under the last row */

typedef struct {
  const MlOps* ops;
  void*        ctx;
  int          list;                       /* the list on screen */
  int          count[PDNA_ML_LISTS];
  int          marked[PDNA_ML_LISTS];
  MlFilter     flt[PDNA_ML_LISTS];         /* each list keeps its filter for the visit */
  char         srch[PDNA_ML_LISTS][PDNA_ML_SEARCH_MAX + 1];
  int          cur[PDNA_ML_LISTS], top[PDNA_ML_LISTS];
} MlScreen;

/* The screen state lives for the map visit (design: filters and search are kept after a jump); map_view calls
 * maplist_reset() at entry. EWRAM_BSS (~150 B), never IWRAM. */
static MlScreen EWRAM_BSS s_ml;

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
  if (i < 0 || i >= PDNA_ML_LISTS) return;
  char line[48];
  siprintf(line, k_row_fmt[i], m->count[i], m->marked[i]);
  (void)ui_ptext_fit(PDNA_ML_TEXT_X, y, PDNA_ML_TEXT_W, sel ? UI_SELTEXT : UI_TEXT, line);
  /* the dim People line sits under the last row; that row repaints it on every cursor move */
  if (i == PDNA_ML_LISTS - 1) (void)ui_ptext_fit(PDNA_ML_TEXT_X, y + 9, PDNA_ML_TEXT_W, UI_DIM, PDNA_ML_PEOPLE_NOTE);
}

static void list_row(int k, int y, bool sel, void* vc) {
  const MlScreen* m = (const MlScreen*)vc;
  char name[40], place[32], state[16];
  name[0] = 0; place[0] = 0; state[0] = 0;
  m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
  ml_bar(y, sel);
  u16 ink = sel ? UI_SELTEXT : UI_TEXT, dim = sel ? UI_SELTEXT : UI_DIM;
  (void)ui_ptext_fit(PDNA_ML_NAME_X, y, PDNA_ML_NAME_W, ink, name);
  (void)ui_ptext_fit(PDNA_ML_PLACE_X, y, PDNA_ML_PLACE_W, dim, place);
  (void)ui_ptext_fit(PDNA_ML_STATE_X, y, PDNA_ML_STATE_W, dim, state);
}

static const char* const k_list_title[PDNA_ML_LISTS] = { "ITEMS", "HIDDEN ITEMS", "TRAINERS", "PEOPLE" };
static const char* const k_list_name[PDNA_ML_LISTS]  = { "Items", "Hidden items", "Trainers", "People" };

/* ---- the chooser's value words. The numbers are the op's (Gen-3: rom_maplist.h ML_SHOW_* / ML_TYPE_* / ML_OPT_*) and
 * their order here is the order of those enums; a host pin in tests/host_maplist_test.c holds the partition. ---- */
static const char* const k_show[PDNA_ML_LISTS][3] = {
  { PDNA_ML_V_ALL, PDNA_ML_V_GROUND, PDNA_ML_V_TAKEN }, { PDNA_ML_V_ALL, PDNA_ML_V_GROUND, PDNA_ML_V_TAKEN },
  { PDNA_ML_V_ALL, PDNA_ML_V_READY, PDNA_ML_V_BEATEN }, { PDNA_ML_V_ALL, PDNA_ML_V_SHOWN, PDNA_ML_V_HIDDEN } };
static const char* const k_type[7] = { PDNA_ML_V_ALL, PDNA_ML_V_T_ITEMS, PDNA_ML_V_T_BALLS, PDNA_ML_V_T_BERRIES,
                                       PDNA_ML_V_T_TMHM, PDNA_ML_V_T_KEY, PDNA_ML_V_T_OTHER };
static const char* const k_class[4] = { PDNA_ML_V_ALL, PDNA_ML_V_C_PLAIN, PDNA_ML_V_C_STORY, PDNA_ML_V_C_GATED };
static const char* const k_switch[3] = { PDNA_ML_V_ALL, PDNA_ML_V_S_SWITCH, PDNA_ML_V_S_FIXED };
static const char* const k_where[2] = { PDNA_ML_V_W_GAME, PDNA_ML_V_W_MAP };

#define CH_ROWS 5   /* List, Show, Type|Class|Switch, Where, Search */

static bool filter_active(const MlScreen* m, int l) {
  const MlFilter* f = &m->flt[l];
  return f->show || f->type || f->opt || f->where || m->srch[l][0];
}

/* The third line's format and value for a list. */
static const char* third_fmt(int l) { return l <= 1 ? PDNA_ML_F_TYPE : l == 2 ? PDNA_ML_F_CLASS : PDNA_ML_F_SWITCH; }
static int third_n(int l) { return l <= 1 ? 7 : l == 2 ? 4 : 3; }
static const char* third_word(const MlScreen* m, int l) {
  const MlFilter* f = &m->flt[l];
  return l <= 1 ? k_type[f->type % 7] : l == 2 ? k_class[f->opt % 4] : k_switch[f->opt % 3];
}

static void choose_row(int i, int y, bool sel, void* vc) {
  const MlScreen* m = (const MlScreen*)vc;
  ml_bar(y, sel);
  if (i < 0 || i >= CH_ROWS) return;
  int l = m->list;
  const MlFilter* f = &m->flt[l];
  char line[48];
  switch (i) {
    case 0:  siprintf(line, PDNA_ML_F_LIST, k_list_name[l]); break;
    case 1:  siprintf(line, PDNA_ML_F_SHOW, k_show[l][f->show % 3]); break;
    case 2:  siprintf(line, third_fmt(l), third_word(m, l)); break;
    case 3:  siprintf(line, PDNA_ML_F_WHERE, k_where[f->where & 1]); break;
    default: siprintf(line, PDNA_ML_F_SEARCH, m->srch[l][0] ? m->srch[l] : PDNA_ML_F_SEARCH_NONE); break;
  }
  (void)ui_ptext_fit(PDNA_ML_NAME_X, y, PDNA_ML_ROWS_W, sel ? UI_SELTEXT : UI_TEXT, line);
}

/* SELECT: one small chooser, the list first and then that list's lines. A changes the line under the cursor (the
 * List line steps to the next list); the Search line opens the keyboard. B applies and returns to the list. */
static void chooser(MlScreen* m) {
  uint16_t idx[CH_ROWS];
  int cur = 0, top = 0;
  for (int guard = 0; guard < 4096; guard++) {
    const PickRowsEx ex = { idx, CH_ROWS, PR_ROWH9 | PR_NOSORT, 0, &top, 0, PDNA_ML_CHOOSE_FOOT, 0 };
    int r = pick_rows_ex(PDNA_ML_CHOOSE_TITLE, CH_ROWS, cur, choose_row, m, 0, &ex);
    if (r < 0) return;
    cur = r;
    MlFilter* f = &m->flt[m->list];
    if (r == 0) m->list = (m->list + 1) % PDNA_ML_LISTS;
    else if (r == 1) f->show = (uint8_t)((f->show + 1) % 3);
    else if (r == 2) { int t = (m->list <= 1) ? f->type : f->opt; t = (t + 1) % third_n(m->list);
                       if (m->list <= 1) f->type = (uint8_t)t; else f->opt = (uint8_t)t; }
    else if (r == 3) f->where = (uint8_t)((f->where + 1) & 1);
    else { char out[PDNA_ML_SEARCH_MAX + 1];
           if (osk_search(PDNA_ML_SEARCH_PROMPT, m->srch[m->list], out, (int)sizeof out)) {
             int q = 0; for (; q < PDNA_ML_SEARCH_MAX && out[q]; q++) m->srch[m->list][q] = out[q];
             m->srch[m->list][q] = 0; } }
  }
}

/* The list screens. LEFT/RIGHT step the four lists, SELECT opens the chooser, START jumps, A only selects until S6, B goes back to the menu.
 * Returns true when a jump was taken. Each pass re-opens the list under its filter and search; the position and
 * window top are kept per list. Bounded: at most MAX_PASS passes (key presses that change what is on screen). */
#define MAX_PASS 4096
static bool list_screens(MlScreen* m, int list) {
  if (list < 0 || list >= PDNA_ML_LISTS) return false;
  for (int pass = 0; pass < MAX_PASS; pass++) {
    m->list = list;
    int n = m->ops->open_list(m->ctx, list, &m->flt[list], m->srch[list]);
    int cap = 0;
    uint16_t* idx = m->ops->idx_buf(m->ctx, &cap);
    if (n < 0) n = 0;
    if (!idx || cap <= 0) return false;
    if (n > cap) n = cap;
    if (m->cur[list] >= n) { m->cur[list] = 0; m->top[list] = 0; }
    char title[40];
    siprintf(title, "%s%s", k_list_title[list], filter_active(m, list) ? PDNA_ML_FILTERED_SUFFIX : "");
    int key = 0;
    const PickRowsEx ex = { idx, cap, PR_ROWH9 | PR_NOSORT, KEY_SELECT | KEY_LEFT | KEY_RIGHT | KEY_START, &m->top[list], &key,
                            PDNA_ML_LIST_FOOT, PDNA_ML_NO_ROWS };
    int r = pick_rows_ex(title, n, m->cur[list], list_row, m, 0, &ex);
    if (key == KEY_LEFT)  { list = (list + PDNA_ML_LISTS - 1) % PDNA_ML_LISTS; continue; }
    if (key == KEY_RIGHT) { list = (list + 1) % PDNA_ML_LISTS; continue; }
    if (key == KEY_SELECT) {
      m->list = list;
      MlFilter of[PDNA_ML_LISTS];               /* what the chooser may change: every list's filter and search */
      char os[PDNA_ML_LISTS][PDNA_ML_SEARCH_MAX + 1];
      memcpy(of, m->flt, sizeof of); memcpy(os, m->srch, sizeof os);
      chooser(m);
      if (m->list != list) list = m->list;
      for (int l = 0; l < PDNA_ML_LISTS; l++)   /* only a list whose filter or search changed has moved rows */
        if (memcmp(&of[l], &m->flt[l], sizeof of[l]) != 0 || memcmp(os[l], m->srch[l], sizeof os[l]) != 0) {
          m->cur[l] = 0; m->top[l] = 0;
        }
      continue;
    }
    if (key == KEY_START) {                     /* START: go to that spot (ask-4504); nothing to go to on an empty list */
      if (r < 0) { snd_deny(); continue; }
      m->cur[list] = r;
      if (m->ops->jump && m->ops->jump(m->ctx, list, r)) return true;
      continue;
    }
    if (r < 0) {
      if (key == 0) return false;               /* B */
      continue;                                 /* A on an empty list: nothing happens */
    }
    m->cur[list] = r;                           /* A on a row only moves the cursor until S6 (the switch) */
  }
  return false;
}

void maplist_reset(void) { memset(&s_ml, 0, sizeof s_ml); }

bool maplist_open(const MlOps* ops, void* ctx) {
  if (!ops || !ops->prepare || !ops->count || !ops->marked || !ops->open_list || !ops->idx_buf || !ops->row_text) return false;
  if (!ops->prepare(ctx)) return false;
  MlScreen* m = &s_ml;
  m->ops = ops; m->ctx = ctx;
  for (int l = 0; l < PDNA_ML_LISTS; l++) {
    m->count[l] = ops->count(ctx, l);
    m->marked[l] = ops->marked(ctx, l);
  }
  uint16_t idx[MENU_ROWS];
  int cur = m->list, top = 0;              /* a later visit opens on the list last shown */
  for (int guard = 0; guard < 4096; guard++) {
    const PickRowsEx ex = { idx, MENU_ROWS, PR_ROWH9 | PR_NOSORT, 0, &top, 0, PDNA_ML_MENU_FOOT, 0 };
    int r = pick_rows_ex(PDNA_ML_TITLE, MENU_ROWS, cur, menu_row, m, 0, &ex);
    if (r < 0) return false;               /* B */
    bool jumped = list_screens(m, r);
    cur = m->list;                         /* the menu cursor follows the list last shown */
    if (jumped) return true;
  }
  return false;
}

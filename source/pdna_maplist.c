/*
 * pdna_maplist.c -- the map lists menu and the plain lists behind it (P450-S5a).
 * See pdna_maplist.h. Built on pick_rows_ex (pdna_pick.h): the engine owns paging, the footer and
 * the dirty-row repaint; this file owns what a row looks like and the menu's four lines.
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_maplist.h"
#include "rom_maplist.h"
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
static const char* const k_panel_title[PDNA_ML_LISTS] = { "ITEMS", "HIDDEN", "TRAINERS", "PEOPLE" };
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

/* One chooser line's text, shared by the full-screen chooser and the panel's (P450-S5c): `i` is 0 List, 1 Show,
 * 2 Type|Class|Switch, 3 Where, 4 Search. `line` holds at least 48 bytes. */
static void choose_text(const MlScreen* m, int i, char* line) {
  int l = m->list;
  const MlFilter* f = &m->flt[l];
  switch (i) {
    case 0:  siprintf(line, PDNA_ML_F_LIST, k_list_name[l]); break;
    case 1:  siprintf(line, PDNA_ML_F_SHOW, k_show[l][f->show % 3]); break;
    case 2:  siprintf(line, third_fmt(l), third_word(m, l)); break;
    case 3:  siprintf(line, PDNA_ML_F_WHERE, k_where[f->where & 1]); break;
    default: siprintf(line, PDNA_ML_F_SEARCH, m->srch[l][0] ? m->srch[l] : PDNA_ML_F_SEARCH_NONE); break;
  }
}

static void choose_row(int i, int y, bool sel, void* vc) {
  const MlScreen* m = (const MlScreen*)vc;
  ml_bar(y, sel);
  if (i < 0 || i >= CH_ROWS) return;
  char line[48];
  choose_text(m, i, line);
  (void)ui_ptext_fit(PDNA_ML_NAME_X, y, PDNA_ML_ROWS_W, sel ? UI_SELTEXT : UI_TEXT, line);
}

/* A on a chooser line 0..3: List steps to the next list, the others step their value. */
static void choose_step(MlScreen* m, int r) {
  MlFilter* f = &m->flt[m->list];
  if (r == 0) m->list = (m->list + 1) % PDNA_ML_LISTS;
  else if (r == 1) f->show = (uint8_t)((f->show + 1) % 3);
  else if (r == 2) { int t = (m->list <= 1) ? f->type : f->opt; t = (t + 1) % third_n(m->list);
                     if (m->list <= 1) f->type = (uint8_t)t; else f->opt = (uint8_t)t; }
  else if (r == 3) f->where = (uint8_t)((f->where + 1) & 1);
}

/* The Search line: the keyboard (Mode 3). */
static void choose_search(MlScreen* m) {
  char out[PDNA_ML_SEARCH_MAX + 1];
  if (osk_search(PDNA_ML_SEARCH_PROMPT, m->srch[m->list], out, (int)sizeof out)) {
    int q = 0; for (; q < PDNA_ML_SEARCH_MAX && out[q]; q++) m->srch[m->list][q] = out[q];
    m->srch[m->list][q] = 0;
  }
}

/* What the chooser may change: every list's filter and search. Saved before it opens, and a list whose filter or
 * search moved afterwards starts from its top row (the rows are different ones). */
typedef struct { MlFilter f[PDNA_ML_LISTS]; char s[PDNA_ML_LISTS][PDNA_ML_SEARCH_MAX + 1]; } MlSaved;
static void saved_take(const MlScreen* m, MlSaved* sv) { memcpy(sv->f, m->flt, sizeof sv->f); memcpy(sv->s, m->srch, sizeof sv->s); }
static void saved_reset_moved(MlScreen* m, const MlSaved* sv) {
  for (int l = 0; l < PDNA_ML_LISTS; l++)
    if (memcmp(&sv->f[l], &m->flt[l], sizeof sv->f[l]) != 0 || memcmp(sv->s[l], m->srch[l], sizeof sv->s[l]) != 0) {
      m->cur[l] = 0; m->top[l] = 0;
    }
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
    if (r < 4) choose_step(m, r); else choose_search(m);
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
      MlSaved sv;
      saved_take(m, &sv);
      chooser(m);
      if (m->list != list) list = m->list;
      saved_reset_moved(m, &sv);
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

/* ---- P450-S5c: the see-through panel (MAP-LISTS-DESIGN 4b) ------------------------------------------------------
 * 8x8 text on BG0 (the HUD's tte): lines 0/1 are the heads, lines 2..15 the 14 rows, the bottom bar the selected row in
 * full. Row text is fetched (ROM reads, each in the op's own bracket) BEFORE anything is drawn for the row. */
static bool ml_begin(const MlOps* ops, void* ctx);
#define PNL_ROWS   PDNA_ML_PANEL_ROWS
#define PNL_BAR_Y  132                          /* the HUD's three bottom lines: 132, 141, 150 */
#define PNL_BAR_X  4

/* tte_write treats "#{" as a code and the font has 96 glyphs, so draw through a copy that holds only 32..126. */
static void pnl_write(int x, int y, const char* s, int w) {
  char b[34];
  int n = 0;
  for (; n < w && n < 32 && s[n]; n++) b[n] = (s[n] >= 32 && s[n] < 127 && s[n] != '#') ? s[n] : '?';
  for (; n < w && n < 32; n++) b[n] = ' ';
  b[n] = 0;
  tte_set_pos(x, y);
  tte_write(b);
}

static void pnl_row(const MlScreen* m, int pos, int k, int n, bool sel) {
  char name[40], place[32], state[16], out[ML_PANEL_COLS + 2];
  name[0] = 0; place[0] = 0; state[0] = 0;
  if (k < n) m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
  ml_ascii_fold(name);
  if (k < n) ml_panel_line(out, (int)sizeof out, name, state, sel ? '>' : 0);
  else ml_panel_line(out, (int)sizeof out, "", "", 0);
  pnl_write(0, PDNA_ML_PANEL_Y0 + pos * 8, out, ML_PANEL_COLS);
}

/* The bottom bar: the full row name, its place and state word, the footer. */
static void pnl_bar(const MlScreen* m, int k, int n) {
  char name[40], place[32], state[16], l2[48];
  name[0] = 0; place[0] = 0; state[0] = 0;
  if (n > 0 && k < n) m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
  ml_ascii_fold(name); ml_ascii_fold(place);
  siprintf(l2, "%s%s%s", place, place[0] && state[0] ? "  " : "", state);
  pnl_write(PNL_BAR_X, PNL_BAR_Y, name, PDNA_ML_BAR_COLS);
  pnl_write(PNL_BAR_X, PNL_BAR_Y + 9, l2, PDNA_ML_BAR_COLS);
  pnl_write(PNL_BAR_X, PNL_BAR_Y + 18, PDNA_ML_PANEL_FOOT, PDNA_ML_BAR_COLS);
}

/* The map line's text. The place hook is read at the call site (always_inline, so stack_edges sees MlPanelEnv.place @8
 * in maplist_panel), never through a helper's parameter. */
typedef struct { const char* pl; int x, y; } PnlPlace;
static inline __attribute__((always_inline)) PnlPlace pnl_place(const MlPanelEnv* env, void* ctx) {
  PnlPlace r = { 0, 0, 0 };
  r.pl = env->place(ctx, &r.x, &r.y);
  return r;
}

static void pnl_heads(const MlScreen* m, PnlPlace pp, int n) {
  char h[ML_PANEL_COLS + 2], pl[40];
  strncpy(pl, pp.pl ? pp.pl : "", sizeof pl - 1); pl[sizeof pl - 1] = 0;
  ml_ascii_fold(pl);
  ml_panel_head(h, (int)sizeof h, pl, pp.x, pp.y);
  pnl_write(0, 0, h, ML_PANEL_COLS);
  ml_panel_title(h, (int)sizeof h, k_panel_title[m->list], n, m->count[m->list]);
  pnl_write(0, 8, h, ML_PANEL_COLS);
}

static void pnl_all(const MlScreen* m, PnlPlace pp, int top, int cur, int n) {
  tte_erase_screen();
  pnl_heads(m, pp, n);
  for (int p = 0; p < PNL_ROWS; p++) pnl_row(m, p, top + p, n, top + p == cur);
  pnl_bar(m, cur, n);
}

static void pnl_vsync(const MlPanelEnv* env, void* ctx) {
  VBlankIntrWait();
  snd_vblank();
  key_poll();
  env->frame(ctx);
}

/* SELECT inside the panel: the chooser, drawn across the whole width. Returns true when "View: full screen" was chosen. */
#define PNL_CH_ROWS (CH_ROWS + 1)               /* View + the five lines */
static bool pnl_chooser(MlScreen* m, const MlPanelEnv* env, void* ctx, bool* full) {
  int cur = 0;
  env->widen(ctx, true);
  for (int guard = 0; guard < 100000; guard++) {
    tte_erase_screen();
    pnl_write(8, 4, PDNA_ML_CHOOSE_TITLE, 28);
    for (int i = 0; i < PNL_CH_ROWS; i++) {
      char line[48];
      if (i == 0) siprintf(line, PDNA_ML_F_VIEW, *full ? PDNA_ML_V_VIEW_FULL : PDNA_ML_V_VIEW_PANEL);
      else choose_text(m, i - 1, line);
      pnl_write(4, 20 + i * 9, i == cur ? ">" : " ", 1);
      pnl_write(12, 20 + i * 9, line, 28);
    }
    pnl_write(PNL_BAR_X, 150, PDNA_ML_CHOOSE_FOOT, PDNA_ML_BAR_COLS);
    for (;;) {
      pnl_vsync(env, ctx);
      u16 k = key_hit(KEY_UP | KEY_DOWN | KEY_A | KEY_B);
      if (!k) continue;
      if (k & KEY_B) { env->widen(ctx, false); return false; }
      if (k & KEY_UP)   cur = (cur + PNL_CH_ROWS - 1) % PNL_CH_ROWS;
      else if (k & KEY_DOWN) cur = (cur + 1) % PNL_CH_ROWS;
      else if (cur == 0) *full = !*full;
      else if (cur == PNL_CH_ROWS - 1) {          /* Search: the keyboard needs Mode 3, then the map is rebuilt */
        env->leave(ctx); choose_search(m); env->back(ctx); env->widen(ctx, true);
      } else choose_step(m, cur - 1);
      break;
    }
  }
  env->widen(ctx, false);
  return false;
}

int maplist_panel(const MlOps* ops, void* ctx, const MlPanelEnv* env) {
  if (!ops || !env || !env->frame || !env->follow || !env->place || !env->leave || !env->back || !env->widen) return MLP_FAIL;
  if (!ml_begin(ops, ctx)) return MLP_FAIL;
  MlScreen* m = &s_ml;
  bool full = false;
  int list = m->list;
  for (int pass = 0; pass < MAX_PASS; pass++) {
    m->list = list;
    bool srch = m->srch[list][0] != 0;
    if (srch) env->leave(ctx);                   /* a name search draws its progress line in Mode 3 */
    int n = ops->open_list(ctx, list, &m->flt[list], m->srch[list]);
    if (srch) env->back(ctx);
    int cap = 0;
    uint16_t* idx = ops->idx_buf(ctx, &cap);
    if (!idx || cap <= 0) return MLP_FAIL;
    if (n < 0) n = 0;
    if (n > cap) n = cap;
    if (m->cur[list] >= n) m->cur[list] = 0;
    int cur = m->cur[list];
    int top = cur - PNL_ROWS / 2;
    if (top > n - PNL_ROWS) top = n - PNL_ROWS;
    if (top < 0) top = 0;
    int rest = 0, hold = 0;
    bool pend = false;
    if (n > 0) {
      int fr = env->follow(ctx, list, cur, false);
      if (fr == -2) return MLP_FAIL;
      pend = fr == 0;
      if (pend) rest = PDNA_ML_PANEL_REST;
    }
    pnl_all(m, pnl_place(env, ctx), top, cur, n);
    for (uint32_t fcount = 0; fcount < 0x7fffffffu; fcount++) {
      pnl_vsync(env, ctx);
      u16 hit = key_hit(KEY_UP | KEY_DOWN | KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT | KEY_SELECT | KEY_START | KEY_B);
      u16 held = key_curr_state();
      int step = 0;
      if (hit & (KEY_UP | KEY_DOWN)) { hold = 0; step = (hit & KEY_UP) ? -1 : 1; }
      else if (held & (KEY_UP | KEY_DOWN)) { if (++hold > 15 && (hold & 3) == 0) step = (held & KEY_UP) ? -1 : 1; }
      else hold = 0;
      if (hit & KEY_L) step = -15;
      if (hit & KEY_R) step = 15;
      if (hit & KEY_B) { m->cur[list] = cur; return MLP_BACK; }
      if (hit & KEY_START) {
        m->cur[list] = cur;
        if (pend && n > 0) {
          int fr = env->follow(ctx, list, cur, true);
          if (fr == -2) return MLP_FAIL;
          if (fr < 0) snd_deny();
        }
        return MLP_STAY;
      }
      if (hit & (KEY_LEFT | KEY_RIGHT)) {
        m->cur[list] = cur;
        list = (list + ((hit & KEY_LEFT) ? PDNA_ML_LISTS - 1 : 1)) % PDNA_ML_LISTS;
        break;
      }
      if (hit & KEY_SELECT) {
        MlSaved sv;
        saved_take(m, &sv);
        m->cur[list] = cur;
        m->list = list;
        (void)pnl_chooser(m, env, ctx, &full);
        list = m->list;
        saved_reset_moved(m, &sv);
        if (full) return MLP_FULL;
        break;
      }
      if (step && n > 0) {
        int nc = cur + step;
        if (step == -1 || step == 1) nc = (nc + n) % n;
        else if (nc < 0) nc = 0; else if (nc >= n) nc = n - 1;
        if (nc != cur) {
          int ot = top, old = cur;
          cur = nc;
          if (cur < top) top = cur;
          if (cur >= top + PNL_ROWS) top = cur - PNL_ROWS + 1;
          if (top < 0) top = 0;
          if (top != ot) { for (int p = 0; p < PNL_ROWS; p++) pnl_row(m, p, top + p, n, top + p == cur); }
          else { pnl_row(m, old - top, old, n, false); pnl_row(m, nc - top, nc, n, true); }
          int fr = env->follow(ctx, list, cur, false);
          if (fr == -2) return MLP_FAIL;
          pend = fr == 0;
          rest = PDNA_ML_PANEL_REST;
          if (fr < 0) snd_deny();
          snd_move();
          m->cur[list] = cur;
          pnl_bar(m, cur, n);
          pnl_heads(m, pnl_place(env, ctx), n);
        }
        continue;
      }
      if (pend && n > 0 && --rest <= 0) {         /* rested: load the row's map (no drawing mid-transfer), then redraw */
        pend = false;
        int fr = env->follow(ctx, list, cur, true);
        if (fr == -2) return MLP_FAIL;
        if (fr < 0) snd_deny();
        pnl_all(m, pnl_place(env, ctx), top, cur, n);
      }
    }
  }
  return MLP_FAIL;
}

void maplist_reset(void) { memset(&s_ml, 0, sizeof s_ml); }

/* prepare + the counts, for both views. */
static bool ml_begin(const MlOps* ops, void* ctx) {
  if (!ops || !ops->prepare || !ops->count || !ops->marked || !ops->open_list || !ops->idx_buf || !ops->row_text) return false;
  if (!ops->prepare(ctx)) return false;
  MlScreen* m = &s_ml;
  m->ops = ops; m->ctx = ctx;
  for (int l = 0; l < PDNA_ML_LISTS; l++) {
    m->count[l] = ops->count(ctx, l);
    m->marked[l] = ops->marked(ctx, l);
  }
  return true;
}

bool maplist_open(const MlOps* ops, void* ctx) {
  if (!ml_begin(ops, ctx)) return false;
  MlScreen* m = &s_ml;
  uint16_t idx[MENU_ROWS];
  int cur = 0, top = 0;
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

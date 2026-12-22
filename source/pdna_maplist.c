/*
 * pdna_maplist.c -- the map lists menu and the plain lists behind it (P450-S5a).
 * See pdna_maplist.h. Built on pick_rows_ex (pdna_pick.h): the engine owns paging, the footer and
 * the dirty-row repaint; this file owns what a row looks like and the menu's four lines.
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>
#include <stddef.h>

#include "pdna_maplist.h"
#include "rom_maplist.h"
#include "pdna_pick.h"
#include "pdna_layout.h"
#include "ml_panelfmt.h"
#include "ui.h"
#include "osk.h"
#include "snd.h"
#include "flashcartio.h"

#define MENU_ROWS PDNA_ML_LISTS   /* the four lists; the dim People note is painted under the last row */

typedef struct {
  uint32_t     opens;                      /* P450-S6: lists (re)built; the switch must NOT move it (offset pinned for the shot chain) */
  const MlOps* ops;
  void*        ctx;
  int          list;                       /* the list on screen */
  int          count[PDNA_ML_LISTS];
  int          marked[PDNA_ML_LISTS];
  MlFilter     flt[PDNA_ML_LISTS];         /* each list keeps its filter for the visit */
  char         srch[PDNA_ML_LISTS][PDNA_ML_SEARCH_MAX + 1];
  int          cur[PDNA_ML_LISTS], top[PDNA_ML_LISTS];
  uint16_t     tcount[PDNA_ML_TABS];       /* B509: the rows of each tab under the filters (the tab line skips the empty ones) */
  uint8_t      tab;                        /* B509: the panel's tab (0..7), kept for the visit */
  uint8_t      started;                    /* B509: the panel was opened this visit (its first open starts on THIS MAP) */
  uint8_t      twin[ML_TWIN_MAX / 2];      /* B520: 4-bit twin ord per row of the open list (0 unique); LAST so opens stays at offset 0 */
} MlScreen;

/* The screen state lives for the map visit (design: filters and search are kept after a jump); map_view calls
 * maplist_reset() at entry. EWRAM_BSS (~150 B), never IWRAM. */
static MlScreen EWRAM_BSS s_ml;
_Static_assert(offsetof(MlScreen, opens) == PDNA_ML_OFF_OPENS, "PDNA_ML_OFF_OPENS is stale: update pdna_layout.h");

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

/* B520: number the twins of the open list (same name and place): one pass over row_text, hashed, ords packed into m->twin. Called
 * exactly twice (maplist_panel, list_screens), never per row; noinline so its 64-hash array is not charged to the callers. */
static __attribute__((noinline)) void ml_twins(MlScreen* m, int n) {
  if (n > ML_TWIN_MAX) { memset(m->twin, 0, sizeof m->twin); return; }   /* more rows than the hash array: no twin marks, never stale ones */
  uint32_t h[ML_TWIN_MAX];
  char name[24], place[24], st[2];
  name[0] = 0; place[0] = 0; st[0] = 0;
  for (int k = 0; k < n && k < ML_TWIN_MAX; k++) {
    name[0] = 0; place[0] = 0;
    m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, st, 0);
    ml_ascii_fold(name);
    h[k] = mlf_name_hash(name, place);
  }
  mlf_twin_ords(h, n < 0 ? 0 : n, m->twin, (int)sizeof m->twin);
}

/* B530: the full-screen lists slide the cursor row's long name like the panel (B520): same timing (mlf_slide_off, pause
 * PDNA_A2_SLIDE_PAUSE), but in PIXELS (this font is proportional): one pixel per PDNA_ML_SLIDE_PX_FRAMES frames. list_row fills
 * `sl` when it paints the cursor row; list_tick (pick_rows' per-frame tick) reads it. The row's own bar is the field's backdrop
 * and it is ONE flat colour (ml_bar, UI_SEL), so a step refills the field with it and inks the window in the same frame (right
 * after the vblank wait: no scanline shows the blank field). The stack of list_screens holds the slide (no EWRAM). */
typedef struct { int k, wn, fld, off; char nm[40]; } ListSlide;   /* k = the row it belongs to (-1: none), wn = name px, fld = window px */
typedef struct { const MlScreen* m; ListSlide sl; } ListCtx;

static void list_row(int k, int y, bool sel, void* vc) {
  ListCtx* lc = (ListCtx*)vc;
  const MlScreen* m = lc->m;
  char name[40], place[32], state[16];
  name[0] = 0; place[0] = 0; state[0] = 0;
  m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
  ml_bar(y, sel);
  u16 ink = sel ? UI_SELTEXT : UI_TEXT, dim = sel ? UI_SELTEXT : UI_DIM;
  const int ord = mlf_twin_get(m->twin, k);
  int fld = PDNA_ML_NAME_W;                     /* the drawn name's window: what the cut draw took (a twin keeps its " N" after it) */
  if (ord > 0) {                                /* B520: twins keep " N", fitted into the name column after the name */
    char suf[6];
    siprintf(suf, " %d", ord);
    const int sw = ui_ptext_w(suf);
    const int dw = ui_ptext_fit(PDNA_ML_NAME_X, y, PDNA_ML_NAME_W - sw, ink, name);
    (void)ui_ptext_fit(PDNA_ML_NAME_X + dw, y, sw, ink, suf);
    fld = dw;
  } else {
    (void)ui_ptext_fit(PDNA_ML_NAME_X, y, PDNA_ML_NAME_W, ink, name);
  }
  if (sel) {                                    /* B530: the cursor row's name for the tick (a name that fits never moves) */
    lc->sl.k = k; lc->sl.off = 0; lc->sl.fld = fld; lc->sl.wn = ui_ptext_w(name);
    strncpy(lc->sl.nm, name, sizeof lc->sl.nm - 1);
    lc->sl.nm[sizeof lc->sl.nm - 1] = 0;
  }
  (void)ui_ptext_fit(PDNA_ML_PLACE_X, y, PDNA_ML_PLACE_W, dim, place);
  (void)ui_ptext_fit(PDNA_ML_STATE_X, y, PDNA_ML_STATE_W, dim, state);
}

/* One frame of the cursor row's slide: only when the offset moved, refill the field (the bar's flat UI_SEL) and ink the window. */
static void list_tick(int k, int y, uint32_t t, void* vc) {
  ListSlide* sl = &((ListCtx*)vc)->sl;
  if (sl->k != k || sl->wn <= sl->fld) return;
  const int o = mlf_slide_off(sl->wn, sl->fld, t, PDNA_A2_SLIDE_PAUSE, PDNA_ML_SLIDE_PX_FRAMES);
  if (o == sl->off) return;
  sl->off = o;
  ui_fill_rect(PDNA_ML_NAME_X, y, sl->fld, PDNA_ML_SLIDE_ROWS, UI_SEL);
  (void)ui_ptext_clip(PDNA_ML_NAME_X - o, y, PDNA_ML_NAME_X, PDNA_ML_NAME_X + sl->fld, UI_SELTEXT, sl->nm);
}

static const char* const k_list_title[PDNA_ML_LISTS] = { "ITEMS", "HIDDEN ITEMS", "TRAINERS", "PEOPLE" };
static const char* const k_tab_name[PDNA_ML_TABS] = { "ITEMS", "HIDDEN", "TRAINERS", "PEOPLE", "POKEMON", "TREES+ROCKS", "DOLLS", "OTHER" };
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

/* ---- P450-S6: the A switch (ask-4504), shared by the full-screen lists and the panel ---------------------------
 * ml_switch reads what A does from the op (the class, the live flag, the share count), asks when the design says so
 * (a warning every time, both directions; an explanation for a flag that cannot be switched; the read-only reason),
 * then flips. It never re-opens the list: the row repaints from the live flag, and the counts are re-read. */
typedef struct { const char* title; const char* line[4]; int nl; bool yesno; char share[32]; } MlDlg;

static void dlg_text_ex(MlDlg* d, int kind, int shared, bool done, bool tree, int peek) {
  d->nl = 0; d->yesno = true;
  switch (kind) {
    case ML_SW_WARN_PEOPLE:         d->title = PDNA_ML_DLG_PEOPLE_T;
      d->line[0] = PDNA_ML_DLG_PEOPLE_1; d->line[1] = ml_people_line(done, 2); d->line[2] = ml_people_line(done, 3); break;   /* B548f4 */
    case ML_SW_WARN_OBJECT:         d->title = PDNA_ML_DLG_OBJECT_T;
      d->line[0] = PDNA_ML_DLG_OBJECT_1; d->line[1] = PDNA_ML_DLG_OBJECT_2; d->line[2] = PDNA_ML_DLG_OBJECT_3; break;
    case ML_SW_WARN_TRAINER_READY:  d->title = PDNA_ML_DLG_TRAINER_T;
      d->line[0] = PDNA_ML_DLG_READY_1; d->line[1] = PDNA_ML_DLG_READY_2; d->line[2] = PDNA_ML_DLG_READY_3;
      if (peek == 0) { d->line[1] = PDNA_ML_DLG_READY_2N; d->line[2] = ""; }                    /* B548f2-F4: neither a badge nor a gym changes (Silph Giovanni) */
      else if (peek == 1) d->line[2] = PDNA_ML_DLG_READY_3B;
      else if (peek == 2) d->line[2] = PDNA_ML_DLG_READY_3G;
      break;
    case ML_SW_WARN_TRAINER_BEATEN: d->title = PDNA_ML_DLG_TRAINER_T;
      d->line[0] = PDNA_ML_DLG_BEATEN_1; d->line[1] = PDNA_ML_DLG_BEATEN_2; d->line[2] = PDNA_ML_DLG_BEATEN_3;
      if (peek == 0) d->line[1] = PDNA_ML_DLG_BEATEN_2N;                                        /* B548f2-F4: no badge in the win */
      break;
    case ML_SW_FREE:                d->title = PDNA_ML_DLG_SHARED_T;
      d->line[0] = PDNA_ML_DLG_SHARED_1; d->nl = 1; break;
    case ML_SW_GIFT_DAILY:
      if (tree) {                                                  /* B513-R: a fruit tree, same two states */
        d->title = PDNA_ML_DLG_TREE_T;
        d->line[0] = PDNA_ML_DLG_TREE_1; d->line[1] = PDNA_ML_DLG_TREE_2;
        d->line[2] = done ? PDNA_ML_DLG_TREE_3 : PDNA_ML_DLG_TREE_3M; break;
      }
      d->title = PDNA_ML_DLG_DAILY_T;
      d->line[0] = PDNA_ML_DLG_DAILY_1; d->line[1] = PDNA_ML_DLG_DAILY_2;
      d->line[2] = done ? PDNA_ML_DLG_DAILY_3 : PDNA_ML_DLG_DAILY_3M; break;   /* B509-F1: the text follows the row's state */
    case ML_SW_GIFT_ONCE:           d->title = PDNA_ML_DLG_CAUTION_T;
      d->line[0] = PDNA_ML_DLG_ONCE_1; d->line[1] = PDNA_ML_DLG_ONCE_2; d->line[2] = PDNA_ML_DLG_ONCE_3; break;
    case ML_SW_GIFT_MON:            d->title = PDNA_ML_DLG_CAUTION_T;
      d->line[0] = PDNA_ML_DLG_MON_1; d->line[1] = PDNA_ML_DLG_MON_2; d->line[2] = PDNA_ML_DLG_MON_3; break;
    case ML_SW_FIXED:               d->title = PDNA_ML_DLG_FIXED_T; d->yesno = false;
      d->line[0] = PDNA_ML_DLG_FIXED_1; d->line[1] = PDNA_ML_DLG_FIXED_2; d->line[2] = PDNA_ML_DLG_FIXED_3; break;
    case ML_SW_NO_GIFT:             d->title = PDNA_ML_DLG_NO_T; d->yesno = false;
      d->line[0] = PDNA_ML_DLG_NOGIFT_1; d->line[1] = PDNA_ML_DLG_NOGIFT_2; d->line[2] = PDNA_ML_DLG_NOGIFT_3; break;
    case ML_SW_NO_TEMP:             d->title = PDNA_ML_DLG_NO_T; d->yesno = false;
      d->line[0] = PDNA_ML_DLG_TEMP_1; d->line[1] = PDNA_ML_DLG_TEMP_2; d->line[2] = PDNA_ML_DLG_TEMP_3; break;
    case ML_SW_NO_RESET:            d->title = PDNA_ML_DLG_NO_T; d->yesno = false;
      d->line[0] = PDNA_ML_DLG_RESET_1; d->line[1] = PDNA_ML_DLG_RESET_2; d->line[2] = PDNA_ML_DLG_RESET_3; break;
    default:                        d->title = PDNA_ML_DLG_NO_T; d->yesno = false;
      d->line[0] = PDNA_ML_DLG_GATE_1; d->line[1] = PDNA_ML_DLG_GATE_2; d->line[2] = PDNA_ML_DLG_GATE_3; break;
  }
  if (kind != ML_SW_FREE) d->nl = 3;
  if (shared > 0 && d->yesno) { siprintf(d->share, PDNA_ML_DLG_SHARE, shared); d->line[d->nl++] = d->share; }
}

/* The person text (the explain call and every non-tree row); the tree words are dlg_text_ex(..., true). */
static void dlg_text(MlDlg* d, int kind, int shared, bool done) { dlg_text_ex(d, kind, shared, done, false, -1); }

/* B509-F1: the dialog titles whose A re-gives (CAUTION: a one-time gift or a Pokemon; REALLY?: the second confirm) read GIVE, the rest SWITCH.
 * The panel hooks and the full-screen dialog all take their prompt line from here. */
const char* ml_dlg_yes(const char* title, bool yesno) {
  if (!yesno) return PDNA_ML_DLG_OK;
  if (title && (!strcmp(title, PDNA_ML_DLG_CAUTION_T) || !strcmp(title, PDNA_ML_DLG_SURE_T))) return PDNA_ML_DLG_GIVE;
  if (title && !strcmp(title, PDNA_ML_DLG_REL_T)) return PDNA_ML_DLG_REL_YES;
  if (title && !strcmp(title, PDNA_ML_DLG_REL_T2)) return PDNA_ML_DLG_REL_ALL;
  if (title && !strcmp(title, PDNA_ML_DLG_REL_T3)) return PDNA_ML_DLG_REL_T3_YES;
  return PDNA_ML_DLG_YES;
}

/* The full-screen lists' dialog (Mode 3, the shared UI). true = A. */
static bool dlg3(const MlDlg* d) {
  int h = 32 + d->nl * 11 + 12;
  ui_clear();
  ui_panel(8, 30, 224, h, UI_PANEL, UI_BORDER);
  ui_text(16, 38, d->yesno ? UI_WARN : UI_TITLE, d->title);
  ui_hline(12, 50, 216, UI_BORDER);
  for (int i = 0; i < d->nl; i++) (void)ui_ptext_fit(16, 55 + i * 11, 208, UI_TEXT, d->line[i]);
  (void)ui_ptext_fit(16, 55 + d->nl * 11 + 3, 208, UI_DIM, ml_dlg_yes(d->title, d->yesno));
  for (int guard = 0; guard < 0x7fffff; guard++) {
    VBlankIntrWait();
    snd_vblank();
    key_poll();
    u16 k = key_hit(KEY_A | KEY_B);
    if (!k) continue;
    key_poll();                                  /* the press edge must not reach the list's own key read */
    return (k & KEY_A) != 0;
  }
  return false;
}

/* One dialog in whichever view is up: the panel's own Mode 0 hook, or the Mode 3 panel. */
static bool ml_ask(const MlDlg* d, const MlPanelEnv* env, void* ctx) {
  if (env) return env->ask ? env->ask(ctx, d->title, d->line, d->nl, d->yesno) : false;
  return dlg3(d);
}

/* Does the k-th row's state word say the flag is already taken / given / hidden (the panel's own `done`, ml_panelfmt.c mlf_detail)? */
static __attribute__((noinline)) bool ml_row_done(const MlOps* ops, void* ctx, int list, int k) {
  char name[8], place[4], state[16];
  name[0] = 0; place[0] = 0; state[0] = 0;
  if (!ops->row_text) return false;
  ops->row_text(ctx, list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
  return ml_state_marked(state);   /* B548f4: also "hidden +N" (a row that shares its flag), as the panel reads it */
}

/* B548-C: the RELATED FLAGS ask, right before the own flip. No offer (nl == 0) = the own flip alone. A one-way offer (nl > 0): B = only this
 * row, the own flip still happens. An all-or-nothing offer (nl < 0, a hidden person comes back): B556 (Guy: "Ask the user in cases like that"):
 * A = all; B opens a second box, "ONLY THIS ONE?": A = the own flag alone (the game can freeze), B = nothing is written. Each dialog waits for a
 * fresh press (dlg3: key_hit after a key_poll; the panel hooks flush keys), so B held from box 1 cannot answer box 2. */
static __attribute__((noinline)) bool ml_rel_ask(const MlOps* ops, void* ctx, int list, int k, const MlPanelEnv* env) {
  if (!ops->rel_text || !ops->rel_take) return true;
  MlDlg d;
  memset(&d, 0, sizeof d);
  d.nl = ops->rel_text(ctx, list, k, d.line, 4);
  if (d.nl == 0) { ops->rel_take(ctx, false); return true; }
  const bool must = d.nl < 0;
  if (must) d.nl = -d.nl;
  d.title = must ? PDNA_ML_DLG_REL_T2 : PDNA_ML_DLG_REL_T; d.yesno = true;
  const bool a = ml_ask(&d, env, ctx);
  ops->rel_take(ctx, a);
  if (a || !must) return true;
  d.title = PDNA_ML_DLG_REL_T3; d.nl = 2; d.line[0] = PDNA_ML_DLG_REL_T3_1; d.line[1] = PDNA_ML_DLG_REL_T3_2;
  return ml_ask(&d, env, ctx);                      /* A: rel_take(false) is already set, the own flag flips alone; B: no flip */
}

/* A on the k-th row of `list`. true = the flag was flipped (the caller repaints; nothing is re-opened). */
static bool ml_switch(MlScreen* m, int list, int k, const MlPanelEnv* env) {
  const MlOps* ops = m->ops;
  void* ctx = m->ctx;
  if (!ops->sw_kind || !ops->flip) { snd_deny(); return false; }
  int shared = 0;
  int kind = ops->sw_kind(ctx, list, k, &shared);
  if (kind < 0) { snd_deny(); return false; }
  MlDlg d;
  memset(&d, 0, sizeof d);
  if (kind >= ML_SW_EXPLAIN_FROM) { dlg_text(&d, kind, 0, false); (void)ml_ask(&d, env, ctx); return false; }   /* an explanation: the flag stays */
  if (ops->can_edit && !ops->can_edit(ctx)) {
    d.title = PDNA_ML_DLG_RO_T; d.yesno = false; d.nl = 2;
    d.line[0] = ops->why ? ops->why(ctx) : ""; d.line[1] = PDNA_ML_DLG_RO_L;
    (void)ml_ask(&d, env, ctx);
    return false;
  }
  if (kind != ML_SW_FREE || shared > 0) {          /* a free row asks only when other rows share its flag */
    const bool tree = kind == ML_SW_GIFT_DAILY && ops->row_tree && ops->row_tree(ctx, list, k);
    const int peek = (kind == ML_SW_WARN_TRAINER_READY || kind == ML_SW_WARN_TRAINER_BEATEN) && ops->rel_peek ? ops->rel_peek(ctx, list, k) : -1;
    dlg_text_ex(&d, kind, shared, ml_row_done(ops, ctx, list, k), tree, peek);
    if (!ml_ask(&d, env, ctx)) return false;
  }
  if (kind == ML_SW_GIFT_MON) {                    /* a Pokemon gift is the one flip with a second confirm */
    MlDlg d2;
    memset(&d2, 0, sizeof d2);
    d2.title = PDNA_ML_DLG_SURE_T; d2.yesno = true; d2.nl = 3;
    d2.line[0] = PDNA_ML_DLG_SURE_1; d2.line[1] = PDNA_ML_DLG_SURE_2; d2.line[2] = PDNA_ML_DLG_SURE_3;
    if (!ml_ask(&d2, env, ctx)) return false;
  }
  if (ops->caution) ops->caution(ctx, list, k);   /* B548f2-F4: the soft-lock CAUTION first, then the ask */
  if (!ml_rel_ask(ops, ctx, list, k, env)) return false;
  if (!ops->flip(ctx, list, k)) { snd_deny(); return false; }
  for (int l = 0; l < PDNA_ML_LISTS; l++) m->marked[l] = ops->marked(ctx, l);
  snd_ok();
  return true;
}

/* The list screens. LEFT/RIGHT step the four lists, SELECT opens the chooser, START jumps, A only selects until S6, B goes back to the menu.
 * Returns true when a jump was taken. Each pass re-opens the list under its filter and search; the position and
 * window top are kept per list. Bounded: at most MAX_PASS passes (key presses that change what is on screen). */
#define MAX_PASS 4096
static bool list_screens(MlScreen* m, int list) {
  if (list < 0 || list >= PDNA_ML_LISTS) return false;
  int n = 0;
  bool keep = false;                            /* true after an A switch: the open list is still right, do not rebuild it */
  for (int pass = 0; pass < MAX_PASS; pass++) {
    m->list = list;
    if (!keep) {
      m->flt[list].kind = 0;                    /* the full-screen lists are the whole list; a panel tab's group does not carry over */
      n = m->ops->open_list(m->ctx, list, &m->flt[list], m->srch[list]);
      m->opens++;
      ml_twins(m, n);
    }
    keep = false;
    int cap = 0;
    uint16_t* idx = m->ops->idx_buf(m->ctx, &cap);
    if (n < 0) n = 0;
    if (!idx || cap <= 0) return false;
    if (n > cap) n = cap;
    if (m->cur[list] >= n) { m->cur[list] = 0; m->top[list] = 0; }
    char title[40];
    siprintf(title, "%s%s", k_list_title[list], filter_active(m, list) ? PDNA_ML_FILTERED_SUFFIX : "");
    int key = 0;
    const bool sw = m->ops->flip && m->ops->can_edit && m->ops->can_edit(m->ctx);
    ListCtx lc;
    lc.m = m; lc.sl.k = -1; lc.sl.wn = 0; lc.sl.fld = 0; lc.sl.off = 0; lc.sl.nm[0] = 0;
    const PickRowsEx ex = { idx, cap, PR_ROWH9 | PR_NOSORT, KEY_SELECT | KEY_LEFT | KEY_RIGHT | KEY_START, &m->top[list], &key,
                            sw ? PDNA_ML_LIST_FOOT_SW : PDNA_ML_LIST_FOOT, PDNA_ML_NO_ROWS, list_tick };
    int r = pick_rows_ex(title, n, m->cur[list], list_row, &lc, 0, &ex);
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
    m->cur[list] = r;                           /* A: switch the flag (S6); the pass repaints the row from the live flag */
    (void)ml_switch(m, list, r, 0);
    keep = true;
  }
  return false;
}

/* ---- B509-L3: the A2 see-through panel (Guy 2026-12-09: "looks very good. i approve") -------------------------------
 * 8x8 cells, ink only: the map shows through, dimmed by the view (Gen 3: the BLDY windows; the Game Boy bitmap: `erase`).
 * Text: ml_panelfmt.c (pure, width-pinned). Colour: env->put when the view has it (Gen 3 palette banks, the GB ink), else
 * plain tte in the view's one ink. Row text is fetched (ROM reads, each in the op's own bracket) BEFORE anything is drawn. */
static bool ml_begin(const MlOps* ops, void* ctx);
#define PNL_ROWS   PDNA_A2_ROWS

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

/* One run of ink at cell (cx, cy), padded with spaces to `w` cells (so a shorter text wipes what was there); the dot is '\x7f'. */
static __attribute__((noinline)) void pnl_put(const MlPanelEnv* env, void* ctx, int cx, int cy, const char* s, int w, int col) {
  char b[34];
  int n = 0;
  for (; n < w && n < 32 && s[n]; n++) b[n] = (s[n] >= 32 && s[n] < 127) ? s[n] : (s[n] == 0x7f ? (env->put ? (char)0x7f : '*') : '?');
  for (; n < w && n < 32; n++) b[n] = ' ';
  b[n] = 0;
  if (env->put) env->put(ctx, cx, cy, b, col);
  else { for (int i = 0; b[i]; i++) if (b[i] == '#') b[i] = '?'; tte_set_pos(cx * 8, cy * 8); tte_write(b); }
}

/* Is a switch possible on this cart (the legend's A word and the detail lines' A line read it). One caller of the op's can_edit/flip pair. */
static __attribute__((noinline)) bool pnl_canedit(const MlScreen* m) {
  return m->ops->flip && m->ops->can_edit && m->ops->can_edit(m->ctx);
}

/* A row's what-A-does kind, -1 when the op cannot say (it reads the live flag, never the ROM). */
static __attribute__((noinline)) int pnl_swkind(const MlScreen* m, int k) {
  int sh = 0;
  return m->ops->sw_kind ? m->ops->sw_kind(m->ctx, m->list, k, &sh) : -1;
}

/* B520-FIX2: the Game Boy Mode-3 views slide too. Their text shares the map's bitmap, so a slide step must put the cursor row's name
 * field back to the exact backdrop before the new window is inked. pnl_row snapshots that field (9 cells x 8 rows = 1,152 B) into
 * VRAM 0x06013B00..0x06013F7F, AFTER the erase drew the backdrop and BEFORE the name ink. The hole: Mode 3's framebuffer ends at
 * 0x06012BFF, lzblob.c's LZBLOB_STAGE holds 0x06012C00..0x06013AFF (3,840 B, bag / card / Pokeblock screens only, never with the
 * map list up), lib/flashcartio.h uses 0x06013000 at BOOT only, bitmap-mode OBJ tiles start at 0x06014000 (map_gfx.c VRAM_MT_LIMIT).
 * EWRAM is untouched (656 free, floor 600). */
#define ML_SLIDE_STAGE_OFF 0x13B00u
#define ML_SLIDE_STAGE ((uint16_t*)(MEM_VRAM + ML_SLIDE_STAGE_OFF))
#define ML_SLIDE_PX    (PDNA_A2_NAME * 8)                     /* the name field: cells 1..9, 72 px wide */
/* memcpy16 counts HALFWORDS: one row of the field is ML_SLIDE_PX halfwords (72 px x 2 B), not ML_SLIDE_PX / 2 (B520-FIX3: that copied half of every row) */
#define ML_SLIDE_BYTES (ML_SLIDE_PX * 8 * 2)                  /* x 8 rows x 2 B = 1,152 */
_Static_assert(ML_SLIDE_STAGE_OFF + ML_SLIDE_BYTES <= 0x14000u, "the slide stage must end below the bitmap-mode OBJ tiles at 0x06014000");
_Static_assert(ML_SLIDE_STAGE_OFF >= 0x12C00u + 3840u, "the slide stage must start above lzblob's LZBLOB_STAGE (0x12C00 + 3,840 B)");

/* The cursor row's name field: framebuffer -> stage (snap), stage -> framebuffer (unsnap). Plain halfword copies (VRAM). */
static __attribute__((noinline)) void pnl_snap(int pos) {
  if (pos < 0 || pos >= PNL_ROWS) return;
  const uint16_t* fb = (const uint16_t*)MEM_VRAM + (PDNA_A2_ROW0 + pos) * 8 * 240 + 8;
  for (int y = 0; y < 8; y++) memcpy16(ML_SLIDE_STAGE + y * ML_SLIDE_PX, fb + y * 240, ML_SLIDE_PX);
}
static __attribute__((noinline)) void pnl_unsnap(int pos) {
  if (pos < 0 || pos >= PNL_ROWS) return;
  uint16_t* fb = (uint16_t*)MEM_VRAM + (PDNA_A2_ROW0 + pos) * 8 * 240 + 8;
  for (int y = 0; y < 8; y++) memcpy16(fb + y * 240, ML_SLIDE_STAGE + y * ML_SLIDE_PX, ML_SLIDE_PX);
}

static __attribute__((noinline)) void pnl_row(const MlScreen* m, const MlPanelEnv* env, int pos, int k, int n, bool sel) {
  const int cy = PDNA_A2_ROW0 + pos;
  char name[24], place[4], state[16], out[MLF_LINE];
  name[0] = 0; place[0] = 0; state[0] = 0;
  if (k >= n) { pnl_put(env, m->ctx, 0, cy, "", PDNA_A2_COLS, MLF_C_WHITE); return; }
  m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
  ml_ascii_fold(name);
  int col = MLF_C_WHITE;
  const char* word = mlf_state(m->list, pnl_swkind(m, k), state, &col);
  mlf_row(out, (int)sizeof out, name, word, mlf_twin_get(m->twin, k), -1);
  pnl_put(env, m->ctx, 0, cy, sel ? ">" : "\x7f", 1, sel ? MLF_C_AMBER : col);
  out[PDNA_A2_STATE_COL - 1] = 0;
  if (sel && env->erase) pnl_snap(pos);          /* B520-FIX2: backdrop only, before the name ink */
  pnl_put(env, m->ctx, 1, cy, out + 1, PDNA_A2_NAME + 1, sel ? MLF_C_AMBER : MLF_C_WHITE);
  pnl_put(env, m->ctx, PDNA_A2_STATE_COL, cy, word, PDNA_A2_STATE, col);
}

/* B520: the cursor row's name, kept on the stack of maplist_panel: refilled after every redraw (t and off back to 0), ticked once a
 * frame. fld = the name cells left after the " N" suffix; a name of len <= fld never moves. */
typedef struct { char nm[24]; int len, fld, ord, off; uint32_t t; } PnlSlide;

static __attribute__((noinline)) void pnl_slfill(MlScreen* m, int cur, int n, PnlSlide* sl) {
  char place[4], st[2];
  sl->nm[0] = 0; place[0] = 0; st[0] = 0;
  sl->len = 0; sl->ord = 0; sl->off = 0; sl->t = 0; sl->fld = PDNA_A2_NAME;
  if (cur < 0 || cur >= n) return;
  m->ops->row_text(m->ctx, m->list, cur, sl->nm, (int)sizeof sl->nm, place, (int)sizeof place, st, 0);
  ml_ascii_fold(sl->nm);
  sl->len = (int)strlen(sl->nm);
  sl->ord = mlf_twin_get(m->twin, cur);
  if (sl->ord > 0) sl->fld -= sl->ord > 9 ? 3 : 2;
}

/* The detail lines of the row under the cursor (the A word last, amber). */
static __attribute__((noinline)) void pnl_detail(const MlScreen* m, const MlPanelEnv* env, int k, int n) {
  char d[4][MLF_LINE];
  if (k < n) {
    char name[4], place[4], state[16];
    name[0] = 0; place[0] = 0; state[0] = 0;
    m->ops->row_text(m->ctx, m->list, k, name, (int)sizeof name, place, (int)sizeof place, state, (int)sizeof state);
    const int sk = pnl_swkind(m, k);
    mlf_detail(d, m->list, sk, state, pnl_canedit(m), sk == ML_SW_GIFT_DAILY && m->ops->row_tree && m->ops->row_tree(m->ctx, m->list, k),
               m->ops->row_battled && m->ops->row_battled(m->ctx, m->list, k));
  } else { d[0][0] = d[1][0] = d[2][0] = d[3][0] = 0; }
  for (int i = 0; i < 4; i++) pnl_put(env, m->ctx, 0, PDNA_A2_DETAIL0 + i, d[i], PDNA_A2_COLS, i == 3 ? MLF_C_AMBER : MLF_C_WHITE);
}

/* The two legend lines: keys cyan, words white; the info word when the cart is read-only. */
static __attribute__((noinline)) void pnl_legend(const MlScreen* m, const MlPanelEnv* env, bool can_sw) {
  void* c = m->ctx;
  const int y = PDNA_A2_LEGEND0;
  pnl_put(env, c, 0, y, "", PDNA_A2_LEG_COLS, MLF_C_WHITE);
  pnl_put(env, c, 0, y + 1, "", PDNA_A2_LEG_COLS, MLF_C_WHITE);
  pnl_put(env, c, 0, y, PDNA_A2_LEG1_A, 1, MLF_C_CYAN);   pnl_put(env, c, 2, y, can_sw ? PDNA_A2_LEG1_A_W : PDNA_A2_LEG1_A_RO, 6, MLF_C_WHITE);
  pnl_put(env, c, 9, y, PDNA_A2_LEG1_B, 1, MLF_C_CYAN);   pnl_put(env, c, 11, y, PDNA_A2_LEG1_B_W, 4, MLF_C_WHITE);
  pnl_put(env, c, 16, y, PDNA_A2_LEG1_S, 2, MLF_C_CYAN);  pnl_put(env, c, 19, y, PDNA_A2_LEG1_S_W, 8, MLF_C_WHITE);
  pnl_put(env, c, 0, y + 1, PDNA_A2_LEG2_G, 2, MLF_C_CYAN);  pnl_put(env, c, 3, y + 1, PDNA_A2_LEG2_G_W, 5, MLF_C_WHITE);
  pnl_put(env, c, 9, y + 1, PDNA_A2_LEG2_F, 3, MLF_C_CYAN);  pnl_put(env, c, 13, y + 1, PDNA_A2_LEG2_F_W, 6, MLF_C_WHITE);
  pnl_put(env, c, 20, y + 1, PDNA_A2_LEG2_P, 3, MLF_C_CYAN); pnl_put(env, c, 24, y + 1, PDNA_A2_LEG2_P_W, 4, MLF_C_WHITE);
}

/* The map line's text. The place hook is read at the call site (always_inline, so stack_edges sees MlPanelEnv.place @8
 * in maplist_panel), never through a helper's parameter. */
typedef struct { const char* pl; int x, y; } PnlPlace;
static inline __attribute__((always_inline)) PnlPlace pnl_place(const MlPanelEnv* env, void* ctx) {
  PnlPlace r = { 0, 0, 0 };
  r.pl = env->place(ctx, &r.x, &r.y);
  return r;
}

/* Lines 0..2: the tab line, "THIS MAP n here" / "WHOLE GAME n", the place. */
static __attribute__((noinline)) void pnl_heads(const MlScreen* m, const MlPanelEnv* env, PnlPlace pp, int n) {
  char h[MLF_LINE], pl[40], cut[MLF_LINE];
  mlf_tabline(h, (int)sizeof h, k_tab_name[m->tab & 7], m->tab + 1, PDNA_ML_TABS);
  pnl_put(env, m->ctx, 0, 0, h, PDNA_A2_COLS, MLF_C_AMBER);
  mlf_head(h, (int)sizeof h, m->flt[m->list].where == 1, n);
  pnl_put(env, m->ctx, 0, 1, h, PDNA_A2_COLS, MLF_C_WHITE);
  strncpy(pl, pp.pl ? pp.pl : "", sizeof pl - 1); pl[sizeof pl - 1] = 0;
  ml_ascii_fold(pl);
  mlf_cut(cut, (int)sizeof cut, pl, PDNA_A2_COLS - 1);
  pnl_put(env, m->ctx, 0, 2, cut, PDNA_A2_COLS, MLF_C_GREY);
}

/* The panel's wipe. Gen 3: the text layer is erased. A view whose text shares the map's bitmap (the Game Boy Mode-3 views)
 * gives `erase`, which puts the map back under the whole screen (P472-PN1). */
static inline __attribute__((always_inline)) void pnl_clear(const MlPanelEnv* env, void* ctx) {
  if (env->erase) env->erase(ctx, 0, 0, 240, 160);
  else tte_erase_screen();
}

/* Everything but the wipe (a cursor move on Gen 3 only rewrites the cells it owns). */
static void pnl_lines(const MlScreen* m, const MlPanelEnv* env, PnlPlace pp, int top, int cur, int n) {
  pnl_heads(m, env, pp, n);
  for (int p = 0; p < PNL_ROWS; p++) pnl_row(m, env, p, top + p, n, top + p == cur);
  if (n <= 0) { char nr[MLF_LINE]; mlf_cut(nr, (int)sizeof nr, PDNA_A2_NONE, PDNA_A2_COLS); pnl_put(env, m->ctx, 0, PDNA_A2_ROW0, nr, PDNA_A2_COLS, MLF_C_GREY); }
  pnl_detail(m, env, cur, n);
  pnl_legend(m, env, pnl_canedit(m));
}

static void pnl_all(const MlScreen* m, const MlPanelEnv* env, PnlPlace pp, int top, int cur, int n) {
  pnl_clear(env, m->ctx);
  pnl_lines(m, env, pp, top, cur, n);
}

/* One slide step: only the cursor row's name cells 1..9 are rewritten (space padded). Gen 3 (a transparent text layer) overwrites
 * itself; a Game Boy Mode-3 view (env->erase) first puts the field's backdrop back from the VRAM stage (no erase, no repaint). */
static __attribute__((noinline)) void pnl_slide(const MlScreen* m, const MlPanelEnv* env, int pos, const PnlSlide* sl) {
  char cells[PDNA_A2_NAME + 1];
  if (env->erase) pnl_unsnap(pos);
  (void)mlf_name_cells(cells, (int)sizeof cells, sl->nm, sl->ord, PDNA_A2_NAME, sl->off);
  pnl_put(env, m->ctx, 1, PDNA_A2_ROW0 + pos, cells, PDNA_A2_NAME + 1, MLF_C_AMBER);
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
    pnl_clear(env, m->ctx);
    pnl_write(8, 4, PDNA_ML_CHOOSE_TITLE, 28);
    for (int i = 0; i < PNL_CH_ROWS; i++) {
      char line[48];
      if (i == 0) siprintf(line, PDNA_ML_F_VIEW, *full ? PDNA_ML_V_VIEW_FULL : PDNA_ML_V_VIEW_PANEL);
      else choose_text(m, i - 1, line);
      pnl_write(4, 20 + i * 9, i == cur ? ">" : " ", 1);
      pnl_write(12, 20 + i * 9, line, 28);
    }
    pnl_write(4, 150, PDNA_ML_CHOOSE_FOOT, PDNA_ML_BAR_COLS);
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

/* The tab's list is built under that tab's People group (only the People list has groups). */
static int pnl_open(MlScreen* m, int tab, const char* srch) {
  const int list = ml_tab_list(tab);
  m->list = list;
  m->flt[list].kind = (uint8_t)ml_tab_kind(tab);
  return m->ops->open_list(m->ctx, list, &m->flt[list], srch);
}

/* The rows of every tab under the lists' own filters (a name search applies to the open tab only: each search is a ROM scan). The
 * open tab is rebuilt last, so the index buffer holds it on return; returns its length. */
static int pnl_counts(MlScreen* m, int tab, int* cap_out) {
  static const char none[1] = { 0 };
  for (int t = 0; t < PDNA_ML_TABS; t++) {
    if (t == tab) continue;
    int c = pnl_open(m, t, none);
    m->tcount[t] = (uint16_t)(c < 0 ? 0 : (c > 65535 ? 65535 : c));
  }
  int n = pnl_open(m, tab, m->srch[ml_tab_list(tab)]);
  m->opens++;
  m->tcount[tab] = (uint16_t)(n < 0 ? 0 : (n > 65535 ? 65535 : n));
  (void)cap_out;
  return n;
}

int maplist_panel(const MlOps* ops, void* ctx, const MlPanelEnv* env) {
  if (!ops || !env || !env->frame || !env->follow || !env->place || !env->leave || !env->back || !env->widen) return MLP_FAIL;
  if (!ml_begin(ops, ctx)) return MLP_FAIL;
  MlScreen* m = &s_ml;
  if (!m->started) {                               /* the first panel of a visit starts on THIS MAP; the choice then stays for the visit */
    m->started = 1;
    for (int l = 0; l < PDNA_ML_LISTS; l++) m->flt[l].where = ML_WHERE_MAP;
    m->tab = 3;                                    /* People: what the panel is for */
  }
  bool full = false;
  int tab = m->tab & 7;
  bool recount = true;
  for (int pass = 0; pass < MAX_PASS; pass++) {
    int list = ml_tab_list(tab);
    m->tab = (uint8_t)tab;
    m->list = list;
    bool srch = m->srch[list][0] != 0;
    if (srch && recount) env->leave(ctx);          /* a name search draws its progress line in Mode 3 */
    int n;
    if (recount) { n = pnl_counts(m, tab, 0); }
    else { n = pnl_open(m, tab, m->srch[list]); m->opens++; m->tcount[tab] = (uint16_t)(n < 0 ? 0 : n); }
    recount = false;
    if (srch) env->back(ctx);
    if (m->tcount[tab] == 0) {                     /* an empty tab: move to the next one that has rows (stay when none has) */
      int t2 = ml_tab_next(tab, 1, m->tcount);
      if (t2 != tab) { tab = t2; recount = false; list = ml_tab_list(tab); m->tab = (uint8_t)tab; m->list = list;
                       n = pnl_open(m, tab, m->srch[list]); m->opens++; m->tcount[tab] = (uint16_t)(n < 0 ? 0 : n); }
    }
    int cap = 0;
    uint16_t* idx = ops->idx_buf(ctx, &cap);
    if (!idx || cap <= 0) return MLP_FAIL;
    if (n < 0) n = 0;
    if (n > cap) n = cap;
    ml_twins(m, n);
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
    PnlSlide sl;
    pnl_slfill(m, cur, n, &sl);
    pnl_all(m, env, pnl_place(env, ctx), top, cur, n);
    for (uint32_t fcount = 0; fcount < 0x7fffffffu; fcount++) {
      pnl_vsync(env, ctx);
      if (!flashcartio_is_reading && sl.len > sl.fld) {          /* B520: the cursor row's long name slides back and forth */
        sl.t++;
        const int o = mlf_slide_off(sl.len, sl.fld, sl.t, PDNA_A2_SLIDE_PAUSE, PDNA_A2_SLIDE_STEP);
        if (o != sl.off) { sl.off = o; pnl_slide(m, env, cur - top, &sl); }
      }
      u16 hit = key_hit(KEY_UP | KEY_DOWN | KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT | KEY_SELECT | KEY_START | KEY_B | KEY_A);
      u16 held = key_curr_state();
      int step = 0;
      if (hit & (KEY_UP | KEY_DOWN)) { hold = 0; step = (hit & KEY_UP) ? -1 : 1; }
      else if (held & (KEY_UP | KEY_DOWN)) { if (++hold > 15 && (hold & 3) == 0) step = (held & KEY_UP) ? -1 : 1; }
      else hold = 0;
      if (hit & KEY_L) step = -PNL_ROWS;
      if (hit & KEY_R) step = PNL_ROWS;
      if (hit & KEY_B) { m->cur[list] = cur; return MLP_BACK; }
      if ((hit & KEY_A) && n > 0) {                 /* S6: switch the row's flag; the list is NOT re-opened (no re-scan) */
        m->cur[list] = cur;
        (void)ml_switch(m, list, cur, env);
        pnl_slfill(m, cur, n, &sl);
        pnl_all(m, env, pnl_place(env, ctx), top, cur, n);
        continue;
      }
      if (hit & KEY_START) {
        m->cur[list] = cur;
        if (pend && n > 0) {
          int fr = env->follow(ctx, list, cur, true);
          if (fr == -2) return MLP_FAIL;
          if (fr < 0) snd_deny();
        }
        return MLP_STAY;
      }
      if (hit & (KEY_LEFT | KEY_RIGHT)) {           /* the group: the next tab that has rows (the tab keeps its own place only per list) */
        m->cur[list] = cur;
        int t2 = ml_tab_next(tab, (hit & KEY_LEFT) ? -1 : 1, m->tcount);
        if (t2 == tab) { snd_deny(); continue; }
        if (ml_tab_list(t2) == list) m->cur[list] = 0;   /* People tabs share one list: a new group starts at its top */
        tab = t2;
        break;
      }
      if (hit & KEY_SELECT) {
        MlSaved sv;
        saved_take(m, &sv);
        m->cur[list] = cur;
        m->list = list;
        (void)pnl_chooser(m, env, ctx, &full);
        if (m->list != list) tab = m->list < 3 ? m->list : 3;
        saved_reset_moved(m, &sv);
        recount = true;
        if (full) return MLP_FULL;
        break;
      }
      if (step && n > 0) {
        int nc = cur + step;
        if (step == -1 || step == 1) nc = (nc + n) % n;
        else if (nc < 0) nc = 0; else if (nc >= n) nc = n - 1;
        if (nc != cur) {
          cur = nc;
          if (cur < top) top = cur;
          if (cur >= top + PNL_ROWS) top = cur - PNL_ROWS + 1;
          if (top < 0) top = 0;
          int fr = env->follow(ctx, list, cur, false);
          if (fr == -2) return MLP_FAIL;
          pend = fr == 0;
          rest = PDNA_ML_PANEL_REST;
          if (fr < 0) snd_deny();
          snd_move();
          m->cur[list] = cur;
          pnl_slfill(m, cur, n, &sl);                 /* B520: the new row's slide state first, so the paint below never cuts it with the old row's offset */
          if (env->erase) pnl_all(m, env, pnl_place(env, ctx), top, cur, n);   /* the map moved under the panel: put it back, redraw all */
          else pnl_lines(m, env, pnl_place(env, ctx), top, cur, n);
        }
        continue;
      }
      if (pend && n > 0 && --rest <= 0) {         /* rested: load the row's map (no drawing mid-transfer), then redraw */
        pend = false;
        int fr = env->follow(ctx, list, cur, true);
        if (fr == -2) return MLP_FAIL;
        if (fr < 0) snd_deny();
        pnl_slfill(m, cur, n, &sl);
        pnl_all(m, env, pnl_place(env, ctx), top, cur, n);
      }
    }
  }
  return MLP_FAIL;
}

/* A new visit forgets everything: filters, searches, cursors, the tab, and that the panel was opened (so the next panel starts on
 * THIS MAP again). map_view and the Game Boy map views call it once at entry; a jump and the re-open that follows keep them. */
void maplist_visit_reset(void) { memset(&s_ml, 0, sizeof s_ml); }
void maplist_reset(void) { maplist_visit_reset(); }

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

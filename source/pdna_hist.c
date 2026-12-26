/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_hist.c -- the HISTORY screen (BACKLOG #234 slice 3, design D7): the current branch of the undo journal, newest
 * first, with the step the image sits on, the floors (crossed steps undo/redo cannot pass) and recorded-vs-SAVED per
 * step. A = jump (a chained undo/redo through the engine's cursor rule, stopping at floors), START = redo everything
 * reachable (the T2 re-apply surface), B = back. The list is paged: DOWN past the last row goes to older steps.
 *
 * THE TREE (#304, B578): a step whose parent is a fork point (other steps leave it too -- the ones an undo-then-new-step orphaned)
 * is followed by ONE row "+ N other branches" (above the newest step when steps leave it). With one other branch, A opens it at
 * once; with more, A lists their first steps (set off with a "|" and dim; more than 8 in pages of 8) and A on one opens it. The
 * opened branch is its own list, down to the fork: A on a row there jumps onto it (app_history_branch), B returns. The steps left
 * behind stay listed. A on a plain step is the jump along the current branch, exactly as before.
 *
 * Built ONLY on jrn_app.h (rows) and pdna_app.h (the jump, which re-derives the decoded copies), so it carries no
 * Gen-3 layout: slice 4 hosts the same screen for a Game Boy session (pdna_history_screen_rows over the GB arena tail).
 * The Gen-3 rows live in the shared EWRAM borrow (app_box_swap_acquire): no static of its own. */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "jrn_app.h"
#include "pdna_layout.h"   /* #397: PDNA_HIST_DISC */
#include "pdna_app.h"
#include "snd.h"
#include "ui.h"
#include "umode.h"   /* B540: the undo-mode marker core + strings */

#define HH_MAX   48      /* rows in one page of either list                                    */
#define HH_Y0    17      /* first row's y                                                      */
#define HH_RH    11      /* row pitch                                                          */
#define HH_VIS   12      /* rows that fit above the footer                                     */

static void h_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16 h_wait(u16 mask, bool deny_a) {                  /* deny_a: A is refused here (a row nothing can rest on): the deny buzz, never the confirm blip */
  u16 k, fresh;
  do { h_vsync(); fresh = key_hit(mask); k = fresh | key_repeat(mask & (KEY_UP | KEY_DOWN)); } while (!k);
  if (fresh & KEY_A) { if (deny_a) snd_deny(); else snd_ok(); } else if (fresh & KEY_B) snd_back(); else snd_move();
  return k;
}

/* One page of either list. total = n + 1 when the page reaches the list's end (`tail`: the root / fork-point line). */
typedef struct HPage { int n, more, floor_hit, total; bool tail; } HPage;
static bool h_is_cut(const JaHist* r) { return r->kind == JH_STEP && !r->seq; }   /* "older steps are not shown" */
static void h_fetch(JaView* v, JaHist* rows, int max, HPage* pg) {
  pg->n = jrnapp_view_rows(v, rows, max, &pg->more, &pg->floor_hit);
  pg->tail = !pg->more && !pg->floor_hit && !(pg->n && h_is_cut(&rows[pg->n - 1]));
  pg->total = pg->n + (pg->tail ? 1 : 0);
}
/* UP / DOWN. 1 = another page is wanted (*sel = 0, or -1 for its last row). Wraps only when there is one page. */
static int h_move(JaView* v, const HPage* pg, int* sel, u16 k) {
  const bool one = !v->page && !pg->more;
  if (k & KEY_UP) {
    if (*sel > 0) (*sel)--;
    else if (v->page) { v->page--; *sel = -1; return 1; }
    else if (one) *sel = pg->total - 1;
  } else {
    if (*sel + 1 < pg->total) (*sel)++;
    else if (pg->more) { v->page++; *sel = 0; return 1; }
    else if (one) *sel = 0;
  }
  return 0;
}
static void h_scroll(int sel, int* top) {
  if (sel < *top) *top = sel;
  if (sel >= *top + HH_VIS) *top = sel - HH_VIS + 1;
}
static void h_head(const char* title, const HPage* pg, int page, int steps, bool older) {
  char hd[32];
  ui_clear();
  ui_text(4, 2, UI_TITLE, title);
  if (page) siprintf(hd, "page %d", page + 1);
  else siprintf(hd, "%d step%s%s", steps, steps == 1 ? "" : "s", older ? "+" : "");
  ui_ptext_right(UI_SCR_W - 6, 3, UI_DIM, hd);
  ui_hline(0, 13, UI_SCR_W, UI_BORDER);
}

/* One row. `n` real rows, then (when the window reaches the very first step) a pseudo row "before any step". */
static void h_row(const JaHist* rows, int n, int i, int top, bool sel, bool has_root, int first) {   /* first: an opened fork's sibling page */
  int y = HH_Y0 + (i - top) * HH_RH;
  u16 ink;
  char buf[32];
  if (i - top < 0 || i - top >= HH_VIS) return;
  ui_fill_rect(0, y - 1, UI_SCR_W, HH_RH, UI_BG);
  if (sel) ui_panel(1, y - 1, UI_SCR_W - 2, HH_RH, UI_SEL, UI_TITLE);
  if (i < n) {
    const JaHist* r = &rows[i];
    if (r->kind == JH_FORK) {                                  /* the collapsed / opened summary of the other branches at this fork point */
      ink = sel ? UI_SELTEXT : UI_DIM;
      siprintf(buf, "%c %u %s branch%s", r->open ? '-' : '+', (unsigned)r->nsib, r->disc ? PDNA_HIST_DISC : "other", r->nsib == 1 ? "" : "es");   /* #397: disc = the steps thrown away at "Save changes?" -> NO */
      ui_ptext_fit(13, y, 150, ink, buf);
      if (r->open && r->nsib > JA_SIB_SHOW) {
        int last = i;
        while (last + 1 < n && rows[last + 1].kind == JH_SIB) last++;
        siprintf(buf, "%d-%d", first + 1, first + last - i);
        ui_ptext_right(UI_SCR_W - 6, y, UI_DIM, buf);
      }
      return;
    }
    if (h_is_cut(r)) { ui_ptext_fit(13, y, 220, sel ? UI_SELTEXT : UI_DIM, JA_HIST_CUT_TEXT); return; }
    if (r->kind == JH_SIB) {                                   /* another branch's first step: set off (indent + bar + dim), never a jump target */
      ink = sel ? UI_SELTEXT : UI_DIM;
      ui_ptext(15, y, ink, "|");
      ui_ptext_fit(22, y, 108, ink, r->name[0] ? r->name : "(step)");
      if (r->crossed) ui_ptext(134, y, UI_WARN, "FLOOR");
      ui_ptext_right(UI_SCR_W - 6, y, r->saved ? UI_OK : ink, r->saved ? "SAVED" : (r->disc ? PDNA_HIST_DISC : "other branch"));
      return;
    }
    ink = sel ? UI_SELTEXT : (r->ahead ? UI_DIM : UI_TEXT);
    if (r->at_cursor) ui_ptext(4, y, sel ? UI_SELTEXT : UI_TITLE, ">");
    ui_ptext_fit(13, y, 118, ink, r->name[0] ? r->name : "(step)");
    if (r->crossed) ui_ptext(134, y, UI_WARN, "FLOOR");
    siprintf(buf, "%s", r->saved ? "SAVED" : (r->ahead ? "undone" : "recorded"));
    ui_ptext_right(UI_SCR_W - 6, y, r->saved ? UI_OK : (sel ? UI_SELTEXT : UI_WARN), buf);
  } else if (has_root) {
    ink = sel ? UI_SELTEXT : UI_DIM;
    /* B567-F6 row 8: the engine's cursor 0 = the image sits before every step, so no step row has the ">". */
    if (jrnapp_cursor() == 0) ui_ptext(4, y, sel ? UI_SELTEXT : UI_TITLE, ">");
    ui_ptext_fit(13, y, 200, ink, "-- before the first recorded step --");
  }
}

/* Which page of 8 siblings the fork row `r` shows, and its index in the view's open set (-1 = closed). */
static int h_open_at(const JaView* v, const JaHist* r) {
  for (int q = 0; q < v->nopen; q++) if (v->open[q] == r->parent) return q;
  return -1;
}
static int h_first(const JaView* v, const JaHist* r) {
  const int at = h_open_at(v, r);
  return (r->kind == JH_FORK && at >= 0 && v->first[at] < r->nsib) ? v->first[at] : 0;
}

/* The footer's one line: what A does on the selected row. */
static const char* h_hint(const JaView* v, const JaHist* rows, int n, int sel) {
  if (sel < n && rows[sel].kind == JH_FORK && rows[sel].nsib > 1)
    return (rows[sel].open && h_first(v, &rows[sel]) + (int)JA_SIB_SHOW >= (int)rows[sel].nsib) ? "A hide  START newest  B back" : "A show  START newest  B back";
  if (sel < n && (rows[sel].kind == JH_FORK || rows[sel].kind == JH_SIB)) return PDNA_HIST_FOOT_LOOK;
  if (sel < n && h_is_cut(&rows[sel])) return "A -  START newest  B back";
  return "A jump  START newest  B back";
}

static void h_paint_all(const JaView* v, const JaHist* rows, const HPage* pg, int sel, int top, const char* note) {
  int steps = 0;
  for (int i = 0; i < pg->n; i++) if (rows[i].kind == JH_STEP && rows[i].seq) steps++;
  h_head("HISTORY", pg, v->page, steps, pg->more || pg->floor_hit);
  for (int i = top; i < top + HH_VIS && i < pg->total; i++) h_row(rows, pg->n, i, top, i == sel, pg->tail, i < pg->n ? h_first(v, &rows[i]) : 0);
  if (note) ui_text(4, 152, UI_WARN, note); else ui_text(4, 152, UI_DIM, h_hint(v, rows, pg->n, sel));
}

/* The result of a jump/redo-all, in words. AUR_DONE = arrived (nothing to say). */
static void h_say(int rc, int moved, const char* stop) {
  char l1[40];
  if (rc == AUR_DONE) return;
  if (rc == AUR_FLOOR) {
    siprintf(l1, "Stopped at %.24s.", stop[0] ? stop : "a floor");
    msg_wait("STOPPED AT A FLOOR", UI_WARN, l1, moved ? "It crossed files: do it by hand." : PDNA_HIST_UNMOVED);
  } else if (rc == AUR_DIVERGED) {
    msg_wait("HISTORY DIVERGED", UI_WARN, "History diverged here: the save", "no longer matches this step.");
  } else if (rc == AUR_ITEM) {
    msg_wait(PDNA_CARRY_TITLE, UI_WARN, PDNA_CARRY_L1, PDNA_CARRY_L2);
  } else if (rc == AUR_GONE) {
    msg_wait("HISTORY", UI_WARN, PDNA_HIST_GONE, PDNA_HIST_UNMOVED);
  } else if (rc == AUR_ARENA) {
    msg_wait("NOT NOW", UI_WARN, "The box data is on loan to", "another screen. Leave and retry.");
  } else if (rc == AUR_PARTIAL) {
    msg_wait("PARTIAL STEP", UI_WARN, "A step was only partly applied:", "exit without saving it.");
  } else if (rc == AUR_HALF) {
    msg_wait(PDNA_HALF_T, UI_WARN, PDNA_HALF_L1, PDNA_HALF_L2);
  } else if (rc == AUR_NOTHING) {
    msg_wait("HISTORY", UI_OK, jrnapp_changed_outside() ? PDNA_UNDO_OUTSIDE : "Already there.", 0);
  } else {
    msg_wait("HISTORY", UI_WARN, "Could not move there.", "Nothing further was changed.");
  }
}

/* ---- B578: the opened branch ---- */
static void h_branch_row(const JaView* v, const JaHist* rows, const HPage* pg, int i, int top, bool sel) {
  const int y = HH_Y0 + (i - top) * HH_RH;
  const JaHist* r;
  const char* w;
  u16 ink, wink;
  if (i - top < 0 || i - top >= HH_VIS) return;
  if (sel) ui_panel(1, y - 1, UI_SCR_W - 2, HH_RH, UI_SEL, UI_TITLE);
  if (i >= pg->n) { ui_ptext_fit(13, y, 220, sel ? UI_SELTEXT : UI_DIM, PDNA_HIST_PART); return; }
  r = &rows[i];
  if (h_is_cut(r)) { ui_ptext_fit(13, y, 220, sel ? UI_SELTEXT : UI_DIM, JA_HIST_CUT_TEXT); return; }
  ink = sel ? UI_SELTEXT : (r->seq > v->w ? UI_DIM : UI_TEXT);
  ui_ptext_fit(13, y, 118, ink, r->name[0] ? r->name : "(step)");
  if (r->crossed) ui_ptext(134, y, UI_WARN, "FLOOR");
  wink = sel ? UI_SELTEXT : UI_DIM;
  if (r->seq > v->w)  w = PDNA_HIST_CUTOFF;
  else if (r->saved)  { w = "SAVED"; wink = UI_OK; }
  else if (r->nsib)   w = PDNA_HIST_SPLITS;
  else                w = r->disc ? PDNA_HIST_DISC : "undone";
  ui_ptext_right(UI_SCR_W - 6, y, wink, w);
}
static bool h_branch_can(const JaView* v, const JaHist* rows, const HPage* pg, int sel) {
  return sel < pg->n && rows[sel].kind == JH_STEP && !rows[sel].open && v->w;
}
static void h_branch_paint(const JaView* v, const JaHist* rows, const HPage* pg, int sel, int top, uint32_t steps) {
  h_head(PDNA_HIST_OTHER, pg, v->page, (int)steps, false);
  for (int i = top; i < top + HH_VIS && i < pg->total; i++) h_branch_row(v, rows, pg, i, top, i == sel);
  ui_text(4, 152, UI_DIM, h_branch_can(v, rows, pg, sel) ? PDNA_HIST_FOOT_JUMP : PDNA_HIST_FOOT_DENY);
}
/* Page to the newest whole step (a long half move can push it off page 0); w == 0 / not found = the top of page 0. Its row is returned. */
static int h_branch_seek(JaView* v, JaHist* rows, int max, HPage* pg) {
  for (v->page = 0; v->w && v->page < v->cap; v->page++) {
    h_fetch(v, rows, max, pg);
    for (int i = 0; i < pg->n; i++) if (rows[i].seq == v->w) return i;
    if (!pg->more) break;
  }
  v->page = 0;
  h_fetch(v, rows, max, pg);
  return 0;
}

/* The branch opened from the main list, `steps` long, in `v` (jrnapp_branch_open filled it). Returns 0 = back to the list as it
 * was, 1 = the history moved (the list selects the step he sits on); *note = the footer line after a whole jump. noinline: its
 * frame is off the main list's. */
static int __attribute__((noinline)) h_branch(JaView* v, JaHist* rows, int max, uint32_t steps, const char** note) {
  HPage pg;
  int sel = h_branch_seek(v, rows, max, &pg), top = 0;
  if (!pg.n) { msg_wait("HISTORY", UI_WARN, "Could not move there.", "Nothing further was changed."); return 0; }
  for (;;) {
    u16 k;
    h_scroll(sel, &top);
    h_branch_paint(v, rows, &pg, sel, top, steps);
    k = h_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B, !h_branch_can(v, rows, &pg, sel));
    if (k & KEY_B) return 0;
    if (k & (KEY_UP | KEY_DOWN)) {
      if (h_move(v, &pg, &sel, k)) {
        h_fetch(v, rows, max, &pg);
        if (sel < 0 || sel >= pg.total) sel = pg.total - 1;
        top = 0;
      }
    } else if ((k & KEY_A) && h_branch_can(v, rows, &pg, sel)) {
      char stop[25];
      int moved = 0;
      bool kept = false;
      const uint32_t tip0 = jrnapp_tip();   /* a jump that moves nothing can still have made this branch the current line */
      const int rc = app_history_branch(rows[sel].seq, v->w, stop, &moved, &kept);
      if (rc == AUR_STAY) continue;
      if (rc == AUR_DONE) { *note = kept ? PDNA_HIST_MOVED_KEPT : PDNA_HIST_MOVED; return 1; }
      h_say(rc, moved, stop);
      if (moved || jrnapp_tip() != tip0) return 1;
    }
  }
}

/* A on a fork row or another branch's row of the main list. A lone fork and a sibling open that branch (h_branch's result); two or
 * more toggle their list of first steps (8 at a time), which is display state only (0). */
static int h_fork_press(JaView* v, JaHist* rows, int max, int* at_sel, const char** note) {
  const int sel = *at_sel;
  const JaHist* r = &rows[sel];
  if (r->kind == JH_FORK && r->nsib > 1) {
    int at = h_open_at(v, r);
    if (at >= 0 && h_first(v, r) + (int)JA_SIB_SHOW < (int)r->nsib) { v->first[at] = (uint16_t)(h_first(v, r) + JA_SIB_SHOW); return 0; }
    if (at >= 0 || v->nopen >= (int)JA_OPEN_MAX) {          /* close this fork, or the oldest-opened one to make room */
      for (int i = 0; at < 0 && i < sel; i++) if (rows[i].kind == JH_SIB && rows[i].parent == v->open[0]) (*at_sel)--;   /* its list above goes: the hand stays on this fork */
      for (int q = at >= 0 ? at : 0; q + 1 < v->nopen; q++) { v->open[q] = v->open[q + 1]; v->first[q] = v->first[q + 1]; }
      v->nopen--;
    }
    if (at < 0) { v->first[v->nopen] = 0; v->open[v->nopen++] = r->parent; }
    return 0;
  }
  {
    JaView b;
    uint32_t steps = 0;
    const uint32_t skip = (sel > 0 && rows[sel - 1].kind == JH_STEP) ? rows[sel - 1].seq : 0u;   /* this line's own step off the fork */
    memset(&b, 0, sizeof b);
    b.starts = v->starts + JA_HIST_PAGES;
    b.cap = JA_HIST_PAGES;
    b.disc = r->disc;
    if ((r->kind == JH_SIB && !r->seq) || jrnapp_branch_open(&b, r->parent, skip, r->kind == JH_SIB ? r->seq : 0u, &steps) != 0) {
      msg_wait("HISTORY", UI_WARN, "Could not move there.", "Nothing further was changed.");
      return 0;
    }
    return h_branch(&b, rows, max, steps, note);
  }
}

/* After a move: page 0, then down to the page holding the step he sits on (none = before the first step: the root line). */
static int h_seek_cursor(JaView* v, JaHist* rows, int max, HPage* pg) {
  for (v->page = 0; v->page < v->cap; v->page++) {
    h_fetch(v, rows, max, pg);
    for (int i = 0; i < pg->n; i++) if (rows[i].kind == JH_STEP && rows[i].at_cursor) return i;
    if (!pg->more) return pg->total - 1;
  }
  v->page = 0;
  h_fetch(v, rows, max, pg);
  return 0;
}
/* A jump along the current branch changes what the rows above a page say: rebuild from page 0 up to the page on show. */
static void h_reload(JaView* v, JaHist* rows, int max, HPage* pg) {
  const int want = v->page;
  for (v->page = 0; ; v->page++) {
    h_fetch(v, rows, max, pg);
    if ((int)v->page >= want || !pg->more) return;
  }
}

/* The screen over caller-owned `rows`: JA_HIST_BORROW(max) bytes (the rows, then the two lists' page starts). Never touches the
 * buffer's owner: the Gen-3 wrapper below borrows it from the file browser's entries, the Game Boy session from its arena tail. */
void pdna_history_screen_rows(JaHist* rows, int max) {
  JaView v;
  HPage pg;
  int sel = 0, top = 0;
  const char* note = 0;
  if (!rows || max < JA_VIEW_MIN_ROWS) return;
  memset(&v, 0, sizeof v);
  v.starts = (uint32_t*)(void*)(rows + max);
  v.cap = JA_HIST_PAGES;
  h_fetch(&v, rows, max, &pg);
  for (;;) {
    u16 k;
    bool deny;
    if (!pg.n && v.page) { v.page = 0; h_fetch(&v, rows, max, &pg); }
    if (!pg.n) {
      ui_clear();
      ui_text(4, 2, UI_TITLE, "HISTORY");
      ui_hline(0, 13, UI_SCR_W, UI_BORDER);
      { const bool lv = app_undo_live(), gp = app_undo_gap();
        ui_ptext(8, 40, UI_TEXT, lv ? "Nothing recorded in this save yet." : gp ? PDNA_HIST_GAP_L1 : "History is off for this save.");
        ui_ptext(8, 54, UI_DIM, lv ? "Edits you make are recorded here." : gp ? PDNA_HIST_GAP_L2 : "(read-only card, or no journal.)"); }
      ui_text(4, 152, UI_DIM, "B back");
      (void)h_wait(KEY_B, false);
      return;
    }
    if (sel < 0 || sel >= pg.total) sel = pg.total - 1;
    h_scroll(sel, &top);
    h_paint_all(&v, rows, &pg, sel, top, note);
    note = 0;
    deny = sel < pg.n && h_is_cut(&rows[sel]);
    k = h_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B | KEY_START, deny);
    if (k & KEY_B) return;
    if (k & (KEY_UP | KEY_DOWN)) {
      if (h_move(&v, &pg, &sel, k)) { h_fetch(&v, rows, max, &pg); top = 0; }
    } else if ((k & KEY_A) && sel < pg.n && rows[sel].kind != JH_STEP) {
      if (h_fork_press(&v, rows, max, &sel, &note)) { v.nopen = 0; sel = h_seek_cursor(&v, rows, max, &pg); top = 0; }
      else h_fetch(&v, rows, max, &pg);                      /* a toggle, or back from the branch list (it used the rows) */
    } else if ((k & KEY_START) || ((k & KEY_A) && !deny)) {
      char stop[25];
      int moved = 0, rc;
      const uint32_t target = (k & KEY_START) ? jrnapp_tip() : (sel < pg.n ? rows[sel].seq : 0u);
      rc = app_history_jump(target, stop, &moved);
      h_say(rc, moved, stop);
      h_reload(&v, rows, max, &pg);
    }
  }
}

void pdna_history_screen(void) {
  JaHist* rows = (JaHist*)app_box_swap_acquire(JA_HIST_BORROW(HH_MAX));
  if (!rows) { msg_wait("HISTORY", UI_WARN, "Not enough memory right now.", 0); return; }
  pdna_history_screen_rows(rows, HH_MAX);
  app_box_swap_release();
}


/* ---- B540: UNDO MODE (hold SELECT+L/R on the grid opens it). The marker core is umode.c (pure C, host-tested); this is the
 * screen: L/R mark steps to undo/redo, A applies them with ONE app_history_jump, B leaves. Nothing here writes the .sav or the
 * card except that jump (its journal reads + one cursor note). The grid hands over the pre-press cursor (pdna_umode_note) and
 * takes back a one-shot toast count (pdna_umode_toast_take). */
static EWRAM_BSS struct { uint32_t pre; int16_t done; uint8_t valid; } s_um;   /* 8 B */

void pdna_umode_note(uint32_t pre) { s_um.pre = pre; s_um.valid = 1; }
int  pdna_umode_toast_take(void) { int d = s_um.done; s_um.done = 0; return d; }

static void um_row(const JaHist* rows, const UmState* st, int i, int top, int lit) {
  int y = HH_Y0 + (i - top) * HH_RH;
  const bool sel = (i == st->mark);
  u16 ink;
  const char* w = 0;
  u16 wink;
  if (i - top < 0 || i - top >= HH_VIS) return;
  ui_fill_rect(0, y - 1, UI_SCR_W, HH_RH, UI_BG);
  if (sel) ui_panel(1, y - 1, UI_SCR_W - 2, HH_RH, UI_SEL, UI_TITLE);
  if (i >= st->n) {                                          /* the root pseudo row */
    if (i == st->cur) ui_ptext(4, y, sel ? UI_SELTEXT : UI_TITLE, ">");
    ui_ptext_fit(13, y, 200, sel ? UI_SELTEXT : UI_DIM, "-- before the first recorded step --");
    return;
  }
  const JaHist* r = &rows[i];
  if (r->kind != JH_STEP) {                                  /* a fork summary: never a stop */
    char buf[32];
    siprintf(buf, "+ %u %s branch%s", (unsigned)r->nsib, r->disc ? PDNA_HIST_DISC : "other", r->nsib == 1 ? "" : "es");   /* B540-fix1 NIT-6: as History shows it */
    ui_ptext_fit(13, y, 150, sel ? UI_SELTEXT : UI_DIM, buf);
    return;
  }
  ink = sel ? UI_SELTEXT : (r->ahead ? UI_DIM : UI_TEXT);
  if (r->at_cursor) ui_ptext(4, y, sel ? UI_SELTEXT : UI_TITLE, ">");
  ui_ptext_fit(13, y, 118, ink, r->name[0] ? r->name : "(step)");
  if (r->crossed) {
    if (i == lit) { ui_fill_rect(133, y - 1, 34, HH_RH - 1, UI_WARN); ui_ptext(134, y, UI_BG, "FLOOR"); }
    else ui_ptext(134, y, UI_WARN, "FLOOR");
  }
  switch (umode_word(st, rows, i)) {
    case UM_W_UNDO:  w = UM_WORD_UNDO;  wink = UI_WARN; break;
    case UM_W_REDO:  w = UM_WORD_REDO;  wink = UI_OK; break;
    case UM_W_JUST:  w = st->pre_idx > st->cur ? UM_WORD_JUST_R : UM_WORD_JUST_U; wink = UI_TITLE; break;
    case UM_W_SAVED: w = UM_WORD_SAVED; wink = UI_OK; break;
    default:         w = UM_WORD_STAYS; wink = sel ? UI_SELTEXT : UI_DIM; break;
  }
  ui_ptext_right(UI_SCR_W - 6, y, wink, w);
}

static void um_paint(const JaHist* rows, const UmState* st, int top, int lit, const char* note, u16 note_ink) {
  char hd[24];
  const int net = umode_net(st);
  ui_clear();
  ui_text(4, 2, UI_TITLE, UM_TITLE);
  if (net < 0) { siprintf(hd, UM_HD_UNDO, -net); ui_ptext_right(UI_SCR_W - 6, 3, UI_WARN, hd); }
  else if (net > 0) { siprintf(hd, UM_HD_REDO, net); ui_ptext_right(UI_SCR_W - 6, 3, UI_OK, hd); }
  else ui_ptext_right(UI_SCR_W - 6, 3, UI_DIM, UM_HD_NONE);
  ui_hline(0, 13, UI_SCR_W, UI_BORDER);
  for (int i = top; i < top + HH_VIS && i < st->total; i++) um_row(rows, st, i, top, lit);
  if (note) ui_ptext_fit(4, 152, 232, note_ink, note); else ui_ptext(4, 152, UI_DIM, UM_FOOTER);
}

/* One key wait. `held` = the keys that were down on entry: each is ignored until it has been let go (no repeat from the
 * L/R that opened the mode). L/R/UP/DOWN repeat. */
static u16 um_wait(u16* held) {
  u16 f, k;
  do {
    h_vsync();
    *held = (u16)(*held & key_curr_state());
    f = (u16)(key_hit(KEY_L | KEY_R | KEY_UP | KEY_DOWN | KEY_A | KEY_B) & ~*held);
    k = (u16)(f | (key_repeat(KEY_L | KEY_R | KEY_UP | KEY_DOWN) & ~*held));
  } while (!k);
  if (f & KEY_A) snd_ok(); else if (f & KEY_B) snd_back(); else snd_move();
  return k;
}

void pdna_undo_mode_rows(JaHist* rows, int max) {
  UmState st;
  int n, more = 0, floor_hit = 0, top = 0, lit = -1;
  char note[48];
  const char* nt = 0;
  uint32_t pre;
  u16 held = (u16)key_curr_state();                          /* the entry-key mask: the chord's L/R/SELECT are still down */
  if (!rows || max < 1) return;
  pre = s_um.valid ? s_um.pre : UM_PRE_NONE;
  s_um.valid = 0; s_um.done = 0;
  n = jrnapp_history_tree(rows, max, &more, &floor_hit, 0, 0);
  if (n == 0) {
    ui_clear();
    ui_text(4, 2, UI_TITLE, UM_TITLE);
    ui_hline(0, 13, UI_SCR_W, UI_BORDER);
    ui_ptext(8, 40, UI_TEXT, "Nothing recorded to undo here.");   /* the grid arms only on a live journal, so this is a rare race; History says why */
    ui_ptext(8, 54, UI_DIM, "(The History screen has the details.)");
    ui_text(4, 152, UI_DIM, "B back");
    for (;;) { h_vsync(); held = (u16)(held & key_curr_state()); if (key_hit(KEY_B | KEY_A) & ~held) { snd_back(); return; } }
  }
  umode_init(&st, rows, n, !more && !floor_hit, pre);
  if (st.mark >= HH_VIS) top = st.mark - HH_VIS / 2;
  for (;;) {
    u16 k;
    if (top > st.total - HH_VIS) top = st.total - HH_VIS;
    if (top < 0) top = 0;
    um_paint(rows, &st, top, lit, nt, UI_WARN);
    nt = 0; lit = -1;
    k = um_wait(&held);
    if (k & KEY_B) return;
    if (k & KEY_A) {
      if (umode_net(&st) == 0) return;
      char stop[25];
      int moved = 0, rc;
      const int steps = umode_net(&st) < 0 ? -umode_net(&st) : umode_net(&st);
      if (steps == 1) siprintf(note, "%s", UM_APPLY1); else siprintf(note, UM_APPLYN, steps);
      um_paint(rows, &st, top, -1, note, UI_DIM);
      rc = app_history_jump(umode_target(&st, rows), stop, &moved);
      if (rc != AUR_DONE) h_say(rc, moved, stop);
      { const int whole = umode_whole(&st, rows, moved); s_um.done = (rc == AUR_DONE || rc == AUR_FLOOR) ? (int16_t)(umode_net(&st) < 0 ? -whole : whole) : 0; }   /* B540-fix1: whole actions, not halves */
      return;
    }
    if (k & KEY_UP) { if (top > 0) top--; continue; }
    if (k & KEY_DOWN) { if (top + HH_VIS < st.total) top++; continue; }
    {
      const int rcm = umode_key(&st, rows, (k & KEY_L) ? -1 : +1);
      if (rcm == UM_MOVED) {
        if (st.mark < top) top = st.mark;
        if (st.mark >= top + HH_VIS) top = st.mark - HH_VIS + 1;
      } else {
        snd_deny();
        if (rcm == UM_DENY_FLOOR) { siprintf(note, UM_NOTE_FLOOR, rows[st.deny].name[0] ? rows[st.deny].name : "(step)"); lit = st.deny; }
        else if (rcm == UM_DENY_DEEP) siprintf(note, "%s", UM_NOTE_DEEP);
        else siprintf(note, "%s", (k & KEY_L) ? UM_NOTE_END : UM_NOTE_NEWEST);
        nt = note;
      }
    }
  }
}

void pdna_undo_mode(void) {
  JaHist* rows = (JaHist*)app_box_swap_acquire(sizeof(JaHist) * HH_MAX);
  if (!rows) { s_um.valid = 0; msg_wait("UNDO MODE", UI_WARN, "Not enough memory right now.", 0); return; }
  pdna_undo_mode_rows(rows, HH_MAX);
  app_box_swap_release();
}

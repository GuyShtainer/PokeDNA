/* SPDX-License-Identifier: GPL-3.0-or-later
 * pdna_hist.c -- the HISTORY screen (BACKLOG #234 slice 3, design D7): the current branch of the undo journal, newest
 * first, with the step the image sits on, the floors (crossed steps undo/redo cannot pass) and recorded-vs-SAVED per
 * step. A = jump (a chained undo/redo through the engine's cursor rule, stopping at floors), START = redo everything
 * reachable (the T2 re-apply surface), B = back.
 *
 * THE TREE (#304, display only): a step whose parent is a fork point (other steps leave it too -- the ones an undo-then-new-step orphaned)
 * is followed by ONE collapsed row "+ N other branches"; A on it opens it (the other branches' first steps, set off with a "|" and dim) and A
 * again closes it. A on one of those sibling rows does NOTHING but a deny tone and a one-line footer note: only the current branch is a
 * jump target (jumping onto another branch is new apply semantics and waits for Guy). A on a plain step is the jump, exactly as before.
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

#define HH_MAX   48      /* rows in the window (the newest 48 steps of the branch)            */
#define HH_Y0    17      /* first row's y                                                      */
#define HH_RH    11      /* row pitch                                                          */
#define HH_VIS   12      /* rows that fit above the footer                                     */

static void h_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16 h_wait(u16 mask, bool deny_a) {                  /* deny_a: A is refused here (a sibling-branch row): the deny buzz, never the confirm blip */
  u16 k, fresh;
  do { h_vsync(); fresh = key_hit(mask); k = fresh | key_repeat(mask & (KEY_UP | KEY_DOWN)); } while (!k);
  if (fresh & KEY_A) { if (deny_a) snd_deny(); else snd_ok(); } else if (fresh & KEY_B) snd_back(); else snd_move();
  return k;
}

/* One row. `n` real rows, then (when the window reaches the very first step) a pseudo row "before any step". */
static void h_row(const JaHist* rows, int n, int i, int top, bool sel, bool has_root) {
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
      if (r->open && r->nsib > JA_SIB_SHOW) ui_ptext_right(UI_SCR_W - 6, y, UI_DIM, "first 8");
      return;
    }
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

/* The footer's one line: a denial `note` (until the next key), else the hint for what A does on the selected row. */
static const char* h_hint(const JaHist* rows, int n, int sel) {
  if (sel < n && rows[sel].kind == JH_FORK) return rows[sel].open ? "A hide  START newest  B back" : "A show  START newest  B back";
  if (sel < n && rows[sel].kind == JH_SIB) return "A -  START newest  B back";
  return "A jump  START newest  B back";
}

static void h_paint_all(const JaHist* rows, int n, int total, int sel, int top, bool has_root, bool retired, const char* note) {   /* retired: older steps exist past the window (or were retired) */
  char hd[32];
  int steps = 0;
  for (int i = 0; i < n; i++) if (rows[i].kind == JH_STEP) steps++;
  ui_clear();
  ui_text(4, 2, UI_TITLE, "HISTORY");
  siprintf(hd, "%d step%s%s", steps, steps == 1 ? "" : "s", retired ? "+" : "");
  ui_ptext_right(UI_SCR_W - 6, 3, UI_DIM, hd);
  ui_hline(0, 13, UI_SCR_W, UI_BORDER);
  for (int i = top; i < top + HH_VIS && i < total; i++) h_row(rows, n, i, top, i == sel, has_root);
  if (note) ui_text(4, 152, UI_WARN, note); else ui_text(4, 152, UI_DIM, h_hint(rows, n, sel));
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

/* The screen over caller-owned `rows` (`max` rows: the newest `max` steps of the branch). Never touches the row buffer's
 * owner: the Gen-3 wrapper below borrows it from the file browser's entries, the Game Boy session from its arena tail. */
void pdna_history_screen_rows(JaHist* rows, int max) {
  int sel = 0, top = 0, n = 0, more = 0, floor_hit = 0, nopen = 0;
  uint32_t open_forks[JA_OPEN_MAX];                          /* the fork points whose other branches are shown (display state only) */
  bool refetch = true, has_root;
  const char* note = 0;
  if (!rows || max < 1) return;
  for (;;) {
    int total;
    if (refetch) {
      n = jrnapp_history_tree(rows, max, &more, &floor_hit, open_forks, nopen);
      refetch = false;
      if (sel >= n + 1) sel = n;
    }
    if (n == 0) {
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
    has_root = !more && !floor_hit;                          /* the window reaches the first step: "before it" is a valid target */
    total = n + (has_root ? 1 : 0);
    if (sel >= total) sel = total - 1;
    if (sel < top) top = sel;
    if (sel >= top + HH_VIS) top = sel - HH_VIS + 1;
    h_paint_all(rows, n, total, sel, top, has_root, more || floor_hit, note);
    note = 0;
    for (;;) {
      bool on_sib = sel < n && rows[sel].kind == JH_SIB;
      u16 k = h_wait(KEY_UP | KEY_DOWN | KEY_A | KEY_B | KEY_START, on_sib);
      if (k & KEY_B) return;
      if (k & KEY_UP)   { if (sel > 0) sel--; else sel = total - 1; }
      else if (k & KEY_DOWN) { sel = (sel + 1) % total; }
      else if ((k & KEY_A) && sel < n && rows[sel].kind == JH_FORK) {   /* open / close this fork: DISPLAY state only, nothing is applied */
        uint32_t fp = rows[sel].parent;
        int at = -1;
        for (int q = 0; q < nopen; q++) if (open_forks[q] == fp) at = q;
        if (at >= 0) { for (int q = at; q + 1 < nopen; q++) open_forks[q] = open_forks[q + 1]; nopen--; }
        else {
          if (nopen >= (int)JA_OPEN_MAX) { for (int q = 0; q + 1 < nopen; q++) open_forks[q] = open_forks[q + 1]; nopen--; }   /* the oldest-opened fork closes */
          open_forks[nopen++] = fp;
        }
        refetch = true;
        break;
      }
      else if ((k & KEY_A) && on_sib) { note = "Other branch - not jumpable."; break; }   /* the deny tone already played (h_wait); no jump onto a sibling */
      else if (k & (KEY_A | KEY_START)) {
        char stop[25];
        int moved = 0, rc;
        uint32_t target = (k & KEY_START) ? rows[0].seq : (sel < n ? rows[sel].seq : 0u);
        rc = app_history_jump(target, stop, &moved);
        refetch = true;
        h_say(rc, moved, stop);
        break;
      }
      if (sel < top) top = sel;
      if (sel >= top + HH_VIS) top = sel - HH_VIS + 1;
      h_paint_all(rows, n, total, sel, top, has_root, more || floor_hit, 0);
    }
  }
}

void pdna_history_screen(void) {
  JaHist* rows = (JaHist*)app_box_swap_acquire(sizeof(JaHist) * HH_MAX);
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

/* SPDX-License-Identifier: GPL-3.0-or-later
 * umode.c -- see umode.h. Pure C. */
#include <string.h>
#include "umode.h"

static int um_step(const JaHist* rows, int n, int i) { return i >= 0 && i < n && rows[i].kind == JH_STEP; }
/* a stop: a JH_STEP row, or the root row (index n) when the window reaches the first step */
static int um_stop(const UmState* st, const JaHist* rows, int i) {
  return um_step(rows, st->n, i) || (st->has_root && i == st->n);
}
/* the next stop from `i` in direction `d` (+1 older, -1 newer); -1 when none */
static int um_next(const UmState* st, const JaHist* rows, int i, int d) {
  for (i += d; i >= 0 && i < st->total; i += d) if (um_stop(st, rows, i)) return i;
  return -1;
}
/* an older half of a swap ("... k/n", k < n): the image would sit mid-swap, so it is never a resting place */
static int um_half(const JaHist* r) {
  size_t l = strlen(r->name);
  if (l < 4) return 0;
  return r->name[l - 4] == ' ' && r->name[l - 3] >= '1' && r->name[l - 3] <= '9' && r->name[l - 2] == '/' &&
         r->name[l - 1] >= '1' && r->name[l - 1] <= '9' && r->name[l - 3] < r->name[l - 1];
}

void umode_init(UmState* st, const JaHist* rows, int n, int has_root, uint32_t pre_seq) {
  int i;
  memset(st, 0, sizeof *st);
  st->n = (int16_t)n; st->has_root = has_root ? 1 : 0; st->total = (int16_t)(n + st->has_root);
  st->cur = st->has_root ? (int16_t)n : (int16_t)-1;
  for (i = 0; i < n; i++) if (rows[i].kind == JH_STEP && rows[i].at_cursor) { st->cur = (int16_t)i; break; }
  st->mark = st->cur; st->deny = -1; st->pre_idx = -1;
  if (pre_seq == UM_PRE_NONE) return;
  if (pre_seq == 0) { st->pre_idx = st->has_root ? (int16_t)n : (int16_t)-1; return; }   /* fork rows and the root also carry seq 0: never search by seq alone */
  for (i = 0; i < n; i++) if (rows[i].kind == JH_STEP && rows[i].seq == pre_seq) { st->pre_idx = (int16_t)i; break; }
}

/* B540-fix1 MINOR-2: a step that counts as one ACTION: a JH_STEP row that is not the older half of a swap */
static int um_action(const JaHist* rows, int n, int i) { return um_step(rows, n, i) && !um_half(&rows[i]); }

static void um_recount(UmState* st, const JaHist* rows) {
  int i, c = 0;
  if (st->cur < 0) { st->net = 0; return; }
  if (st->mark > st->cur) { for (i = st->cur; i < st->mark; i++) if (um_action(rows, st->n, i)) c++; st->net = (int16_t)-c; return; }
  for (i = st->mark; i < st->cur; i++) if (um_action(rows, st->n, i)) c++;
  st->net = (int16_t)c;
}

int umode_key(UmState* st, const JaHist* rows, int dir) {
  int m, p, k;
  st->deny = -1;
  if (st->cur < 0) return UM_DENY_DEEP;
  m = st->mark;
  if (dir < 0) {
    if (m < st->cur) {                                       /* un-mark a redo: floors do not matter */
      p = um_next(st, rows, m, +1);
      while (p >= 0 && p != st->cur && p < st->n && um_half(&rows[p])) p = um_next(st, rows, p, +1);
      if (p < 0) return UM_DENY_END;
      st->mark = (int16_t)p; um_recount(st, rows); return UM_MOVED;
    }
    p = m;
    do {                                                     /* undo one more; a half-swap landing continues, all or nothing */
      if (p >= st->n) return UM_DENY_END;                    /* the root (or past it): nothing older */
      if (rows[p].crossed) { st->deny = (int16_t)p; return UM_DENY_FLOOR; }
      k = um_next(st, rows, p, +1);
      if (k < 0) return UM_DENY_END;
      p = k;
    } while (p < st->n && um_half(&rows[p]));
    st->mark = (int16_t)p; um_recount(st, rows); return UM_MOVED;
  }
  if (m > st->cur) {                                         /* un-mark an undo */
    p = um_next(st, rows, m, -1);
    while (p >= 0 && p != st->cur && um_half(&rows[p])) p = um_next(st, rows, p, -1);
    if (p < 0) return UM_DENY_END;
    st->mark = (int16_t)p; um_recount(st, rows); return UM_MOVED;
  }
  p = m;
  do {                                                       /* redo one more */
    k = um_next(st, rows, p, -1);
    if (k < 0) return UM_DENY_END;
    if (rows[k].crossed) { st->deny = (int16_t)k; return UM_DENY_FLOOR; }
    p = k;
  } while (um_half(&rows[p]));
  st->mark = (int16_t)p; um_recount(st, rows); return UM_MOVED;
}

int umode_net(const UmState* st) { return st->net; }

int umode_whole(const UmState* st, const JaHist* rows, int moved) {
  int i, c = 0, left = moved;
  if (moved <= 0 || st->cur < 0) return 0;
  if (st->mark > st->cur) { for (i = st->cur; i < st->n && left > 0; i++) if (um_step(rows, st->n, i)) { c += um_action(rows, st->n, i); left--; } }
  else                    { for (i = st->cur - 1; i >= 0 && left > 0; i--) if (um_step(rows, st->n, i)) { c += um_action(rows, st->n, i); left--; } }
  return c > 0 ? c : 1;                                     /* the engine moved something: never "0 steps" */
}

uint32_t umode_target(const UmState* st, const JaHist* rows) {
  if (st->mark < 0 || st->mark >= st->n) return 0;
  return rows[st->mark].seq;
}

int umode_word(const UmState* st, const JaHist* rows, int i) {
  int s;
  if (!um_step(rows, st->n, i) || st->cur < 0) return UM_W_STAYS;
  if (st->mark > st->cur && i >= st->cur && i < st->mark) return UM_W_UNDO;
  if (st->mark < st->cur && i >= st->mark && i < st->cur) return UM_W_REDO;
  if (st->pre_idx >= 0 && ((st->pre_idx < st->cur && i >= st->pre_idx && i < st->cur) ||
                           (st->pre_idx > st->cur && i >= st->cur && i < st->pre_idx))) return UM_W_JUST;
  for (s = 0; s < st->n; s++) if (rows[s].kind == JH_STEP && rows[s].saved) break;   /* the newest saved row is the step the card holds */
  if (s == i) return UM_W_SAVED;
  return UM_W_STAYS;
}

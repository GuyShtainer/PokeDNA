/* SPDX-License-Identifier: GPL-3.0-or-later
 * umode.h -- the UNDO MODE marker core (B540). PURE C: only <stdint.h>/<string.h> and the JaHist row type from jrn_app.h, so
 * tests/host_umode_test.c pins the real rules on the PC. The screen (pdna_hist.c) owns drawing, keys and the one jump.
 * Rows are newest first (index 0 = the tip), as jrnapp_history_tree returns them; only JH_STEP rows and the root row (index n,
 * when the window reaches the first step) are stops. Fork rows are never one. */
#ifndef UMODE_H
#define UMODE_H

#include <stdint.h>
#include "jrn_app.h"

typedef struct UmState {
  int16_t n;        /* rows in the window                                                              */
  int16_t total;    /* n + (has_root ? 1 : 0)                                                          */
  int16_t cur;      /* the row the image sits on now (the root row index n when it sits before step 1); -1 = below the window */
  int16_t mark;     /* the row the image will sit on after A (starts at cur)                           */
  int16_t pre_idx;  /* the row the image sat on before the press that opened the mode; -1 = none       */
  int16_t net;      /* signed ACTION count (swap halves count once) between mark and cur (undo negative), kept up to date by umode_key */
  int16_t deny;     /* the row that caused the last UM_DENY_FLOOR (its name goes in the note); -1 = none */
  uint8_t has_root;
} UmState;

enum { UM_MOVED = 0, UM_DENY_FLOOR, UM_DENY_END, UM_DENY_DEEP };
enum { UM_W_STAYS = 0, UM_W_UNDO, UM_W_REDO, UM_W_JUST, UM_W_SAVED };
#define UM_PRE_NONE 0xFFFFFFFFu   /* umode_init pre_seq: no opening press (no "just" rows) */

void     umode_init(UmState* st, const JaHist* rows, int n, int has_root, uint32_t pre_seq);
int      umode_key(UmState* st, const JaHist* rows, int dir);   /* dir < 0 = L (undo one more), dir > 0 = R (redo one more) */
int      umode_net(const UmState* st);                           /* signed ACTION count (a swap's two halves = 1) between mark and cur; undo is negative */
int      umode_whole(const UmState* st, const JaHist* rows, int moved);  /* whole actions among `moved` engine steps from cur toward mark (min 1 when moved > 0) */
uint32_t umode_target(const UmState* st, const JaHist* rows);   /* rows[mark].seq, 0 for the root row */
int      umode_word(const UmState* st, const JaHist* rows, int i);

/* Strings (B540; new text lives here, never pdna_layout.h). */
#define UM_TITLE        "UNDO MODE"
#define UM_FOOTER       "L undo  R redo  A apply  B cancel"
#define UM_HD_UNDO      "%d to undo"
#define UM_HD_REDO      "%d to redo"
#define UM_HD_NONE      "nothing marked"
#define UM_WORD_UNDO    "will undo"
#define UM_WORD_REDO    "will redo"
#define UM_WORD_JUST_U  "just undone"
#define UM_WORD_JUST_R  "just redone"
#define UM_WORD_SAVED   "SAVED"
#define UM_WORD_STAYS   "stays"
#define UM_TOAST_UNDID1 "Undid 1 step"
#define UM_TOAST_UNDIDN "Undid %d steps"
#define UM_TOAST_REDID1 "Redid 1 step"
#define UM_TOAST_REDIDN "Redid %d steps"
#define UM_APPLY1       "Applying 1 step..."
#define UM_APPLYN       "Applying %d steps..."
#define UM_NOTE_FLOOR   "Floor: %s crossed files."
#define UM_NOTE_END     "Oldest step in view."
#define UM_NOTE_NEWEST  "Nothing newer."
#define UM_NOTE_DEEP    "Use History for steps this old."

#endif /* UMODE_H */

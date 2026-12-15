/* Host test for B540: the undo-mode marker core (source/umode.c), pure C over synthetic JaHist rows (newest first).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_umode_test.c source/umode.c -o /tmp/humode && /tmp/humode
 *
 * tests/host_b540_mutants_test.py recompiles this against copies of umode.c with one rule removed; each must fail a check. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>

#include "umode.h"

static int fails = 0, checks = 0;
static void check(const char* what, int cond) {
  checks++;
  if (!cond) { fails++; printf("  FAIL %s\n", what); }
}

static JaHist rows[16];
static int nrows;
static void reset(void) { memset(rows, 0, sizeof rows); nrows = 0; }
/* push the NEXT older row; seq descends by the caller */
static void row(uint32_t seq, const char* name, int crossed) {
  JaHist* r = &rows[nrows++];
  r->seq = seq; r->kind = JH_STEP; r->crossed = (uint8_t)crossed;
  strncpy(r->name, name, 24);
}
static void fork(void) { JaHist* r = &rows[nrows++]; r->kind = JH_FORK; r->seq = 0; r->nsib = 1; }
/* cursor on row i: rows newer are ahead (undone) */
static void cursor(int i) {
  for (int k = 0; k < nrows; k++) { rows[k].ahead = (uint8_t)(k < i); rows[k].at_cursor = (uint8_t)(k == i); }
}

int main(void) {
  UmState st;

  /* floor: [S4, S3 crossed, S2, S1] */
  reset(); row(4, "S4", 0); row(3, "S3", 1); row(2, "S2", 0); row(1, "S1", 0); cursor(0);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("floor: cur 0", st.cur == 0 && st.mark == 0);
  check("floor: L moves", umode_key(&st, rows, -1) == UM_MOVED && st.mark == 1);
  check("floor: L into the crossed step denies", umode_key(&st, rows, -1) == UM_DENY_FLOOR);
  check("floor: the marker stays", st.mark == 1);
  check("floor: the denying row is S3", st.deny == 1);

  /* un-mark and the redo floor (synthetic) */
  reset(); row(4, "S4", 0); row(3, "S3", 1); row(2, "S2", 0); row(1, "S1", 0); cursor(2);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("redo floor: L marks S2", umode_key(&st, rows, -1) == UM_MOVED && st.mark == 3);
  check("redo floor: R un-marks", umode_key(&st, rows, +1) == UM_MOVED && st.mark == 2);
  check("redo floor: R at cur into a crossed step denies", umode_key(&st, rows, +1) == UM_DENY_FLOOR && st.mark == 2);

  /* snap */
  reset(); row(6, "Box move 2/2", 0); row(5, "Box move 1/2", 0); row(4, "Nick", 0); cursor(0);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("snap: L passes the half", umode_key(&st, rows, -1) == UM_MOVED && st.mark == 2);
  check("snap: net -1 (B540-fix1 MINOR-2: one swap = ONE action, not two halves)", umode_net(&st) == -1);
  check("snap: toast count: 2 engine steps = 1 undone action", umode_whole(&st, rows, 2) == 1 && umode_whole(&st, rows, 1) == 1 && umode_whole(&st, rows, 0) == 0);
  check("snap: target is Nick", umode_target(&st, rows) == 4);
  check("snap: R back to the tip", umode_key(&st, rows, +1) == UM_MOVED && st.mark == 0 && umode_net(&st) == 0);
  rows[1].crossed = 1;
  check("snap crossed half: L denies", umode_key(&st, rows, -1) == UM_DENY_FLOOR);
  check("snap crossed half: all or nothing", st.mark == 0);
  /* a triple */
  reset(); row(9, "Swap 3/3", 0); row(8, "Swap 2/3", 0); row(7, "Swap 1/3", 0); row(6, "Nick", 0); cursor(0);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("triple: L passes 3/3 2/3 1/3 -> Nick", umode_key(&st, rows, -1) == UM_MOVED && st.mark == 3 && umode_net(&st) == -1 && umode_whole(&st, rows, 3) == 1);
  rows[1].crossed = 1; umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("triple crossed middle: denied, mark 0", umode_key(&st, rows, -1) == UM_DENY_FLOOR && st.mark == 0);
  /* redo through a half: cursor on Nick, R must land after the whole group */
  reset(); row(6, "Box move 2/2", 0); row(5, "Box move 1/2", 0); row(4, "Nick", 0); cursor(2);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("snap redo: R passes the half to the tip", umode_key(&st, rows, +1) == UM_MOVED && st.mark == 0 && umode_net(&st) == 1 && umode_whole(&st, rows, 2) == 1);

  /* forks */
  reset(); row(3, "S3", 0); fork(); row(2, "S2", 0); row(1, "S1", 0); cursor(0);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("forks: L skips the fork row", umode_key(&st, rows, -1) == UM_MOVED && st.mark == 2);
  check("forks: L again", umode_key(&st, rows, -1) == UM_MOVED && st.mark == 3);
  check("forks: net -2 (fork not counted)", umode_net(&st) == -2);
  check("forks: the end of the window denies", umode_key(&st, rows, -1) == UM_DENY_END);

  /* pre 0 with a fork + root: [S2, FORK, S1] + root, cursor at the root */
  reset(); row(2, "S2", 0); fork(); row(1, "S1", 0);
  for (int k = 0; k < nrows; k++) rows[k].ahead = 1;   /* the cursor is before step 1: no at_cursor row */
  umode_init(&st, rows, nrows, 1, 0);
  check("pre 0: cur is the root row", st.cur == 3 && st.pre_idx == 3);
  check("pre 0: the root is a JUST-free cursor", umode_word(&st, rows, 2) == UM_W_STAYS);
  /* the brief's exact case: cursor on S1 (index 2), pre_seq 0 -> pre_idx 3 */
  cursor(2);
  umode_init(&st, rows, nrows, 1, 0);
  check("pre 0 with a fork: pre_idx 3", st.pre_idx == 3);
  check("pre 0 with a fork: word(2) is JUST", umode_word(&st, rows, 2) == UM_W_JUST);
  check("pre 0 with a fork: the fork row has no word", umode_word(&st, rows, 1) == UM_W_STAYS);

  /* just after an L-open */
  reset(); row(3, "S3", 0); row(2, "S2", 0); row(1, "S1", 0); cursor(1);
  umode_init(&st, rows, nrows, 0, 3);
  check("L-open: pre_idx 0", st.pre_idx == 0);
  check("L-open: word(0) JUST", umode_word(&st, rows, 0) == UM_W_JUST);
  check("L-open: L marks S2", umode_key(&st, rows, -1) == UM_MOVED && umode_word(&st, rows, 1) == UM_W_UNDO);
  check("L-open: R un-marks, R marks the just step to redo", umode_key(&st, rows, +1) == UM_MOVED && umode_key(&st, rows, +1) == UM_MOVED &&
        umode_word(&st, rows, 0) == UM_W_REDO && umode_net(&st) == 1 && umode_target(&st, rows) == 3);
  /* R-open: the press redid S2 (cursor S2, pre = S1's row... pre_seq = S1) */
  umode_init(&st, rows, nrows, 0, 1); cursor(1); umode_init(&st, rows, nrows, 0, 1);
  check("R-open: pre_idx 2, S2 is JUST", st.pre_idx == 2 && umode_word(&st, rows, 1) == UM_W_JUST);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("no opening press: no JUST", umode_word(&st, rows, 0) != UM_W_JUST && umode_word(&st, rows, 1) != UM_W_JUST);

  /* SAVED */
  reset(); row(3, "S3", 0); row(2, "S2", 0); row(1, "S1", 0); rows[1].saved = 1; rows[2].saved = 1; cursor(0);
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("SAVED on the newest saved row", umode_word(&st, rows, 1) == UM_W_SAVED);
  check("older saved rows say stays", umode_word(&st, rows, 2) == UM_W_STAYS && umode_word(&st, rows, 0) == UM_W_STAYS);

  /* deep + root */
  reset(); row(3, "S3", 0); row(2, "S2", 0); for (int k = 0; k < nrows; k++) rows[k].ahead = 1;
  umode_init(&st, rows, nrows, 0, UM_PRE_NONE);
  check("deep: L denies", umode_key(&st, rows, -1) == UM_DENY_DEEP);
  check("deep: R denies", umode_key(&st, rows, +1) == UM_DENY_DEEP);
  check("deep: net 0", umode_net(&st) == 0);
  reset(); row(3, "S3", 0); row(2, "S2", 0); cursor(0);
  umode_init(&st, rows, nrows, 1, UM_PRE_NONE);
  check("root: L, L reach the root", umode_key(&st, rows, -1) == UM_MOVED && umode_key(&st, rows, -1) == UM_MOVED && st.mark == 2);
  check("root: target is 0, net -2", umode_target(&st, rows) == 0 && umode_net(&st) == -2);
  check("root: nothing older", umode_key(&st, rows, -1) == UM_DENY_END);
  check("root: R newest-first denies at the tip", (umode_key(&st, rows, +1), umode_key(&st, rows, +1), umode_key(&st, rows, +1) == UM_DENY_END));

  printf("host_umode_test: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

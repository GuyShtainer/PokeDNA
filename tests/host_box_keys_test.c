/* Host test for source/box_keys.h (B567 f1-1): the box screen's blind-window key latch.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -I source tests/host_box_keys_test.c source/chord.c -o /tmp/hboxkeys && /tmp/hboxkeys
 *
 * Mutants (each must FAIL): -DMUT_ORDER (second press goes first), -DMUT_ON (window test removed),
 * -DMUT_PREV (prev not updated), -DMUT_UNCHORD (a queued L keeps the old SELECT). tests/host_b567_f1_sites_test.py
 * builds them, and mutates box_keys.h itself for the filter and forget checks. */
#include <stdio.h>

#include "box_keys.h"
#include "chord.h"

#define A 0x0001u
#define B 0x0002u
#define RIGHT 0x0010u
#define SEL BOX_KEY_SELECT
#define L BOX_KEY_L
#define R BOX_KEY_R

static int fails = 0, checks = 0;
#define EXPECT(x) do { checks++; if (!(x)) { fails++; printf("  FAIL line %d: %s\n", __LINE__, #x); } } while (0)

/* The test's own step: the header's, or one of the three broken ones. */
static void step(BoxKeys* k, uint16_t now) {
#if defined(MUT_ORDER)
  box_keys_step(k, now);
  if (k->q[1]) { const uint16_t t = k->q[0]; k->q[0] = k->q[1]; k->q[1] = t; }
#elif defined(MUT_ON)
  k->on = true;
  box_keys_step(k, now);
#elif defined(MUT_PREV)
  const uint16_t was = k->prev;
  box_keys_step(k, now);
  k->prev = was;
#else
  box_keys_step(k, now);
#endif
}

static BoxKeys opened(uint16_t now) {
  BoxKeys k = {0, {0, 0}, false};
  box_keys_open(&k, now);
  return k;
}

/* One loop turn with no fresh press of its own. */
static uint16_t take(BoxKeys* k, uint16_t curr, bool* queued) { return box_keys_take(k, curr, 0, queued); }

int main(void) {
  bool q;
  { BoxKeys k = opened(0);                     /* A then RIGHT comes out A, RIGHT */
    step(&k, A); step(&k, 0); step(&k, RIGHT); step(&k, 0);
    EXPECT(take(&k, 0, &q) == A && q); EXPECT(take(&k, 0, &q) == RIGHT && q); EXPECT(take(&k, 0, &q) == 0 && !q); }
  { BoxKeys k = opened(0);                     /* RIGHT then A comes out RIGHT, A */
    step(&k, RIGHT); step(&k, 0); step(&k, A); step(&k, 0);
    EXPECT(take(&k, 0, &q) == RIGHT); EXPECT(take(&k, 0, &q) == A); }
  { BoxKeys k = opened(0);                     /* a third press is dropped */
    step(&k, A); step(&k, 0); step(&k, B); step(&k, 0); step(&k, RIGHT); step(&k, 0);
    EXPECT(take(&k, 0, &q) == A); EXPECT(take(&k, 0, &q) == B); EXPECT(take(&k, 0, &q) == 0); }
  { BoxKeys k = opened(0);                     /* SELECT held, then L: one entry */
    step(&k, SEL); step(&k, SEL | L); step(&k, 0);
    EXPECT(take(&k, 0, &q) == (SEL | L)); EXPECT(take(&k, 0, &q) == 0); }
  { BoxKeys k = opened(0);                     /* SELECT let go before R: two entries */
    step(&k, SEL); step(&k, 0); step(&k, R); step(&k, 0);
    EXPECT(take(&k, 0, &q) == SEL); EXPECT(take(&k, 0, &q) == R); }
  { BoxKeys k = opened(SEL);                   /* L while SELECT is already down keeps SELECT with it */
    step(&k, SEL | L); step(&k, 0);
    EXPECT(take(&k, 0, &q) == (SEL | L)); }
  { BoxKeys k = opened(0);                     /* the SELECT that L joins is the NEWEST entry */
    step(&k, A); step(&k, 0); step(&k, SEL); step(&k, SEL | R); step(&k, 0);
    EXPECT(take(&k, 0, &q) == A); EXPECT(take(&k, 0, &q) == (SEL | R)); }
  { BoxKeys k = opened(0);                     /* a held key counts once */
    for (int i = 0; i < 60; i++) step(&k, A);
    EXPECT(take(&k, A, &q) == A && q); EXPECT(take(&k, A, &q) == 0); }
  { BoxKeys k = opened(A);                     /* down when the window opened: not a press */
    step(&k, A);
    EXPECT(take(&k, A, &q) == 0); }
  { BoxKeys k = {0, {0, 0}, false};            /* window off records nothing */
    step(&k, A); step(&k, 0);
    EXPECT(k.q[0] == 0); EXPECT(take(&k, 0, &q) == 0 && !q); }
  { BoxKeys k = opened(0);                     /* take closes the window */
    EXPECT(take(&k, 0, &q) == 0); step(&k, A);
    EXPECT(k.q[0] == 0); }
  { BoxKeys k = opened(0);                     /* a press after the last frame's step is this turn's own */
    EXPECT(box_keys_take(&k, B, 0, &q) == B && !q); }
  { BoxKeys k = opened(0);                     /* ...and it goes behind a waiting one */
    step(&k, A); step(&k, 0);
    EXPECT(box_keys_take(&k, B, 0, &q) == A && q); EXPECT(take(&k, 0, &q) == B); }
  { BoxKeys k = {0, {0, 0}, false};            /* closed window: the poll's own press */
    EXPECT(box_keys_take(&k, A, RIGHT, &q) == RIGHT && !q); }
  { BoxKeys k = opened(0);                     /* opening again keeps what waits and what was down */
    step(&k, A); box_keys_open(&k, 0);
    EXPECT(k.q[0] == A); EXPECT(k.prev == A); }
  { BoxKeys k = opened(0);                     /* forget drops everything */
    step(&k, A); box_keys_forget(&k);
    EXPECT(!k.on); EXPECT(take(&k, 0, &q) == 0); }
  { BoxKeys k = opened(0);                     /* ...both entries */
    step(&k, A); step(&k, 0); step(&k, B); step(&k, 0); box_keys_forget(&k);
    EXPECT(k.q[0] == 0); EXPECT(k.q[1] == 0); }
  { BoxKeys k = opened(0);                     /* down at open but not at the last poll: one queued press */
    step(&k, A); step(&k, A);
    EXPECT(take(&k, A, &q) == A && q); EXPECT(take(&k, A, &q) == 0); }

  /* SELECT+L, let go inside the undo's repaint, then L alone in the same repaint: one undo, then a box flip. */
  for (int again = 0; again < 2; again++) {    /* again = 1: SELECT stays down, so it IS a second undo */
    Chord c; chord_reset(&c);
    uint16_t f = 0;
    EXPECT(chord_frame(&c, SEL | L, SEL | L, true, &f) == CHORD_UNDO);
    BoxKeys k = opened(SEL | L);
    const uint16_t s = again ? SEL : 0;
    step(&k, s); step(&k, s | L); step(&k, s);
    uint16_t got = take(&k, s, &q);
    bool forget = box_keys_unchorded(q, got);
#ifdef MUT_UNCHORD
    forget = false;
#endif
    if (forget) c.down = 0;
    const int ev = chord_frame(&c, s, got, true, &f);
    EXPECT(ev == (again ? CHORD_UNDO : CHORD_NONE));
    EXPECT(f == (again ? 0 : L));
  }
  EXPECT(!box_keys_unchorded(false, L));       /* a live press is chord.c's own business */

  /* The filter, every state: A, START, B and RIGHT in, what comes out. */
  for (unsigned st = 0; st < 256; st++) {
    const uint16_t in = A | BOX_KEY_START | B | RIGHT;
    const uint16_t out = box_keys_filter(in, st);
    if (st & BOXQ_GIVE) { EXPECT(out == 0); continue; }
    const bool plain = !(st & BOXQ_TABS) && !(st & BOXQ_CHUNK) && !(st & BOXQ_ITEM_HELD) && !(st & BOXQ_ITEM_MODE);
    const bool hold = (st & BOXQ_HOLDING) != 0;
    const bool pc = (st & BOXQ_FROM_PC) && (st & BOXQ_ON_PC);
    EXPECT((out & (B | RIGHT)) == (B | RIGHT));
    EXPECT(((out & A) != 0) == (plain && (!hold || pc)));
    EXPECT(((out & BOX_KEY_START) != 0) == (plain && !hold));
  }
  /* ...and the cases in words. */
  EXPECT(box_keys_filter(A, 0) == A);                                              /* empty hand: menu */
  EXPECT(box_keys_filter(A, BOXQ_HOLDING | BOXQ_FROM_PC | BOXQ_ON_PC) == A);       /* PC to PC drop */
  EXPECT(box_keys_filter(A, BOXQ_HOLDING | BOXQ_ON_PC) == 0);                      /* Bank to PC */
  EXPECT(box_keys_filter(A, BOXQ_HOLDING | BOXQ_FROM_PC) == 0);                    /* PC to Bank */
  EXPECT(box_keys_filter(A, BOXQ_CHUNK) == 0);                                     /* a block */
  printf("host_box_keys_test: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

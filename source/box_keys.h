/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Guy Shtainer
 *
 * box_keys.h -- B567 f1-1: the box screen's key latch. Pure C (no GBA header), so tests/host_box_keys_test.c runs it.
 *
 * A box repaint or an animation runs for many frames without polling the keys. While one does (the BLIND window) the
 * VBlank handler hands every frame's key state to box_keys_step(), which keeps up to two presses in the order they
 * came. The window is OFF by default: a loop that reads keys for itself never sees a latched press, because closing
 * the window (box_keys_forget) also drops what was waiting. */
#ifndef BOX_KEYS_H
#define BOX_KEYS_H

#include <stdbool.h>
#include <stdint.h>

/* The console's key bits this file has to know (the GBA layout; pdna_box.c asserts they match). */
#define BOX_KEY_A      0x0001u
#define BOX_KEY_SELECT 0x0004u
#define BOX_KEY_START  0x0008u
#define BOX_KEY_R      0x0100u
#define BOX_KEY_L      0x0200u

typedef struct {
  volatile uint16_t prev;   /* keys down at the last step */
  volatile uint16_t q[2];   /* waiting presses, q[0] first; 0 = free */
  volatile bool on;         /* true only inside a blind window */
} BoxKeys;

/* One frame's key state (1 = down). Called from the VBlank handler: it calls nothing. */
static inline __attribute__((always_inline)) void box_keys_step(BoxKeys* k, uint16_t now) {
  if (!k->on) return;
  uint16_t e = (uint16_t)(now & (uint16_t)~k->prev);
  k->prev = now;
  if (!e) return;
  /* L or R pressed while SELECT is held keeps SELECT with it: that is what tells it apart from a later L or R alone. */
  if ((e & (BOX_KEY_L | BOX_KEY_R)) && (now & BOX_KEY_SELECT)) e = (uint16_t)(e | BOX_KEY_SELECT);
  const int newest = k->q[1] ? 1 : 0;
  /* SELECT + L/R is one command (undo/redo): L or R joins a waiting SELECT that is still held. */
  if (k->q[newest] == BOX_KEY_SELECT && (now & BOX_KEY_SELECT) && (e & (BOX_KEY_L | BOX_KEY_R))) {
    k->q[newest] = (uint16_t)(k->q[newest] | e);
    return;
  }
  if (!k->q[0]) k->q[0] = e;
  else if (!k->q[1]) k->q[1] = e;   /* both taken: the third press is dropped */
}

/* Open the window. A window that is already open keeps its `prev`; a waiting press is never cleared. */
static inline void box_keys_open(BoxKeys* k, uint16_t now) {
  if (k->on) return;
  k->prev = now;
  k->on = true;
}

/* Close the window and drop what waits. */
static inline void box_keys_forget(BoxKeys* k) {
  k->on = false;
  k->q[0] = 0;
  k->q[1] = 0;
}

/* The key loop's one read per turn; closes the window. `curr` = the keys down at the last poll, `polled_hit` = the
 * poll's own fresh presses. Returns one press: the oldest waiting one (*queued true; this turn's own press goes behind
 * it when there is room), else this turn's own. The caller keeps the handler off (REG_IME) around this. */
static inline uint16_t box_keys_take(BoxKeys* k, uint16_t curr, uint16_t polled_hit, bool* queued) {
  const uint16_t hit = k->on ? (uint16_t)(curr & (uint16_t)~k->prev) : polled_hit;
  k->on = false;
  *queued = false;
  const uint16_t first = k->q[0];
  if (!first) return hit;
  k->q[0] = k->q[1];
  k->q[1] = 0;
  if (hit) {
    if (!k->q[0]) k->q[0] = hit;
    else if (!k->q[1]) k->q[1] = hit;
  }
  *queued = true;
  return first;
}

/* A waiting L or R that carries no SELECT was pressed with SELECT up: a SELECT the chord still thinks is held was let
 * go unseen, inside the window. The caller forgets it first, or this L or R would be a second undo or redo. */
static inline bool box_keys_unchorded(bool queued, uint16_t keys) {
  return queued && (keys & (BOX_KEY_L | BOX_KEY_R)) && !(keys & BOX_KEY_SELECT);
}

/* What the box screen is doing, for box_keys_filter. */
enum {
  BOXQ_GIVE = 1,        /* picking who gets an item */
  BOXQ_TABS = 2,        /* the cursor is on the top tabs */
  BOXQ_CHUNK = 4,       /* a block in hand */
  BOXQ_ITEM_HELD = 8,   /* an item in hand */
  BOXQ_ITEM_MODE = 16,  /* the item hand */
  BOXQ_HOLDING = 32,    /* a Pokemon in hand */
  BOXQ_FROM_PC = 64,    /* ...lifted from the PC */
  BOXQ_ON_PC = 128      /* the PC is on screen */
};

/* What a press that WAITED through a blind window may still do. A queued A or START opens a menu or lifts with an
 * empty hand (NORMAL and MOVE), and drops one held Pokemon only inside the PC (staged in memory, undoable).
 * Everywhere else it is thrown away, so it never answers a question or confirms a save, a release or a Bank write.
 * In give mode nothing passes. A live press is never passed here. */
static inline uint16_t box_keys_filter(uint16_t keys, unsigned st) {
  if (st & BOXQ_GIVE) return 0;
  bool may_a = !(st & (BOXQ_TABS | BOXQ_CHUNK | BOXQ_ITEM_HELD | BOXQ_ITEM_MODE));
  const bool may_start = may_a && !(st & BOXQ_HOLDING);
  if (st & BOXQ_HOLDING) may_a = may_a && (st & BOXQ_FROM_PC) && (st & BOXQ_ON_PC);
  if (!may_a) keys = (uint16_t)(keys & (uint16_t)~BOX_KEY_A);
  if (!may_start) keys = (uint16_t)(keys & (uint16_t)~BOX_KEY_START);
  return keys;
}

/* pdna_box.c: box_keys_forget on the box screen's latch. box_oam.c calls it from boxoam_suspend / boxoam_exit, so a
 * popup never inherits a press. */
void rp_forget(void);

#endif /* BOX_KEYS_H */

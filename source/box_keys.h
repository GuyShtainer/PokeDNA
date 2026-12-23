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
#define BOX_KEY_SELECT 0x0004u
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
  const uint16_t e = (uint16_t)(now & (uint16_t)~k->prev);
  k->prev = now;
  if (!e) return;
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

/* pdna_box.c: box_keys_forget on the box screen's latch. box_oam.c calls it from boxoam_suspend / boxoam_exit, so a
 * popup never inherits a press. */
void rp_forget(void);

#endif /* BOX_KEYS_H */

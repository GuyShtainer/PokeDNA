/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Guy Shtainer */
/* gbmk_clip.h -- B555-UI: the one rule for "this marker emblem would sit on top of a line of map text".
 * Pure C (no tonc), so tests/host_gbmk_clip_test.c runs it on the host. A marker's emblem covers cells [cx, cx+msz) x [cy, cy+msz);
 * a text line covers cells [0, cols) x [row, row+nrows). The emblem is skipped (not drawn) while the text is up.
 * Used by pdna_gbmap.c's gbmk_draw for the cursor's HUD lines AND the place name on row 0. */
#ifndef GBMK_CLIP_H
#define GBMK_CLIP_H

#include <stdbool.h>

static inline bool gbmk_over_text(int cx, int cy, int msz, int row, int nrows, int cols) {
  if (cols <= 0 || nrows <= 0 || msz <= 0) return false;
  return cy < row + nrows && cy + msz > row && cx < cols;
}

#endif

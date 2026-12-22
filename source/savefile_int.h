/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SAVEFILE_INT_H
#define SAVEFILE_INT_H

/* savefile.c's buffers, shared with save_place.c (B559). Internal: no one else includes this. All four live in
 * savefile.c (EWRAM). s_fil is one pair of file objects behind a latch that REFUSES re-entry: take it with
 * SF_FIL_ACQUIRE, give it back with SF_FIL_RELEASE on every exit. The includer provides log.h. */
#include <stdbool.h>
#include <stdint.h>

#include "ff.h"

extern uint8_t s_cmp[1024];    /* compare/copy chunk */
extern uint8_t s_bufb[1024];   /* second chunk (files_equal) / the second-copy record */
extern FIL s_fil[2];
extern bool s_fil_busy;

#define SF_FIL_ACQUIRE(caller) \
  do { \
    if (s_fil_busy) { log_line("savefile: s_fil re-entered in %s", (caller)); return SF_ERR_LAYOUT; } \
    s_fil_busy = true; \
  } while (0)
#define SF_FIL_RELEASE() do { s_fil_busy = false; } while (0)

#endif /* SAVEFILE_INT_H */

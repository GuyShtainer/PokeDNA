// SPDX-License-Identifier: GPL-3.0-or-later
/* B518-A: the other-saves tree walk + labels for the Mirage finder. Pure C (<stdint.h>, <stdbool.h>, "ff.h"):
 * no tonc, no ui. The walk is a step machine (one call = a bounded slice of FatFs work), so the caller keeps its
 * screen alive between calls. Roots, in order: R3 = the open save's folder (flat), R2 = /SAVER (flat),
 * R1 = /torii/saves (recursive to 5 levels below the root). /torii/backups and /torii/trash are never walked. */
#ifndef MF_TREE_H
#define MF_TREE_H

#include <stdint.h>
#include <stdbool.h>
#include "ff.h"

#define MFT_MAX 32
#define MFT_POOL 3072u
#define MFT_DEPTH 6           /* DIR stack: the root + 5 levels */
#define MFT_PATH 200u         /* == sizeof MfSavCtx.path (pdna_mirfind.h:37) */
#define MFT_FOLDERS 64
#define MFT_READS 4096        /* f_readdir calls in R1 */
#define MFT_FLAT_READS 512    /* f_readdir calls per flat root (R3, R2) */
enum { MFT_MORE = 0, MFT_DONE = 1 };
typedef struct { uint32_t tick; uint16_t off[MFT_MAX]; uint8_t dup[MFT_MAX]; uint8_t n, full, too_long, listed;
                 char pool[MFT_POOL]; } MftList;
typedef struct { DIR d[MFT_DEPTH]; FIL f; FILINFO fi; char dir[MFT_PATH]; const char* open_path;
                 uint16_t folders, reads; uint8_t depth, root, pad[2]; } MftWalk;
/* pad[0] = aborted flag (mft_abort); pad[1] unused. */

_Static_assert(sizeof(MftWalk) <= 5120u, "MftWalk overlays MF_WORK_BYTES (pdna_mirfind.h:26)");

void        mft_begin(MftWalk* w, MftList* L, const char* open_path); /* zeroes L (listed = 0) and w; NULL path = "" */
int         mft_step(MftWalk* w, MftList* L);   /* <= 16 f_readdir + <= 1 f_opendir or 1 candidate check per call */
void        mft_abort(MftWalk* w);              /* closes every open DIR; L->listed stays 0 */
const char* mft_path(const MftList* L, int i);  /* NULL when i is out of range */
void        mft_label(const MftList* L, int i, unsigned cap, char* out);   /* out holds cap + 1; dup suffix kept */
void        mft_label_path(const char* path, unsigned cap, char* out);     /* the bare rule, no dup suffix */
void        mft_dirname(const char* open_path, char* out, unsigned cap);   /* sv_dirname's rule: "" -> "/" */

#endif

/* SPDX-License-Identifier: GPL-3.0-or-later */
/* journal_fs.h -- binds the journal's fs seam (journal.h JrnFs) to the real FatFs.
 * Nothing calls it yet (slice 2). The host power-cut sweep compiles it over the RAM disk. */
#ifndef JOURNAL_FS_H
#define JOURNAL_FS_H

#include "journal.h"

/* The FatFs-backed table. Every call opens, works and closes: no handle outlives it (a
 * power cut or a card swap can never strand one), and FIL lives on the stack of the call. */
extern const JrnFs jrn_fatfs;

/* Settings > Clear history (slice 4): remove <root>/<key>/NNNN.pdj for every ring slot (1..JRN_RING_MAX) and then the
 * directory itself. NOT part of the JrnFs seam on purpose: a journal can never remove a file, only an explicit user action
 * (a destructive confirm, Omega-only) may. Returns the slot files removed (>= 0; an absent directory is 0); it also removes the path record (.pdp) of B490b or JRN_E_IO on
 * a card error other than "absent". A directory that cannot be removed (a stray file) is not an error: with no slot file the
 * journal reads as never started. */
int jrnfs_clear_key(const char* root, uint64_t key);

/* B490b: remove an ORPHAN ring (its save file is gone) -- called ONLY by jrn_app.c's rest-task sweep, after it validated the .pdp / .pdo.
 * Order: the slot files, the ring directory, <root>/r/<hex>.pdo.tmp, .pdo, .pdp.tmp, .pdp (the .pdp last). Returns 1 = the ring is gone
 * (its records too), 0 = the directory would not go (FR_DENIED, a stray file): this ring stays, with its .pdo and .pdp, and the sweep goes
 * on, JRN_E_IO = a card error (the sweep stops), JRN_E_ARG = a bad root. Idempotent: an absent file counts as removed. */
int jrnfs_sweep_key(const char* root, uint64_t key);

#endif /* JOURNAL_FS_H */

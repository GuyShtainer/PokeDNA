/* SPDX-License-Identifier: GPL-3.0-or-later
 * xfer_chain.h -- B547 (Guy 2026-12-21: "Sidecar should not have a limit"): the per-mon transfer ledger as an append-only
 * CHAIN of 8-entry files. The primary <KEY>.pds (xfer/ or the legacy sidecar/, as xr_path_for_key resolves it) is chunk 0
 * and is never renamed; overflow lives in /PokeDNA/xfer/more/<16HEX>.NN.pds (NN = 2 uppercase hex, 01..FF), the same PDS1
 * format. The chain is the primary, then .01, .02 ... up to the first absent chunk. Writes go only to the LAST file; a full
 * last file is followed by a new chunk, never by a rename or an eviction. Crash safety: docs/B547-lanes/plan.md.
 *
 * FatFs + gb_sidecar/xfer_io/xfer_heal only (no tonc.h, no sys.h): host-tested on the RAM disk by
 * tests/host_xfer_chain_test.c. The CALLER brackets a call with rmbl_pause()/rmbl_resume() (no rumble code here). Every helper takes the CALLER's GBSC_FILE_MAX buffer; nothing here owns a buffer. */
#ifndef XFER_CHAIN_H
#define XFER_CHAIN_H

#include <stdint.h>
#include <stdbool.h>
#include "gb_sidecar.h"
#include "savefile.h"
#include "gb_edit.h"      /* GbEditMon (only passed through) */
#include "xfer_rec.h"      /* XrRestorePick */
#include "ff.h"            /* DIR / FILINFO (xr_walk_more_files) */

#define XR_CHAIN_MAX     255                /* chunk numbers 1..255: 8 + 255*8 = 2,048 entries per key */
#define XR_CHAIN_ALL     256                /* xr_chain_find_cell's `upto`: walk to the first absent chunk */
#define XR_CHUNK_NAME_MAX 24                /* "<16HEX>.NN.pds" + NUL */
#define XR_MORE_DIR       "/PokeDNA/xfer/more"   /* = PDNA_XFER_DIR "/more" (xfer_chain.c asserts it) */

/* xr_chain_replace / xr_chain_append results (>= 0 is the new entry's index in its file) */
#define XRC_FULL (-1)                       /* the 2,048-entry wall */
#define XRC_IO   (-2)                       /* a card fault; nothing the caller can use was written */

/* PURE (no card): "<16 UPPER hex>.<2 UPPER hex>.pds", NN 01..FF. out gets the name for xr_chunk_name. */
bool xr_chunk_name(char out[XR_CHUNK_NAME_MAX], uint64_t key, unsigned n);
bool xr_chunk_parse(const char* name, uint64_t* key, unsigned* n);

/* Path of chunk n. n == 0 is xr_path_for_key's path (the file need not exist). false on a bad argument / n > 255. */
bool xr_chunk_path(char out[GBSC_PATH_MAX], uint64_t key, unsigned n);

/* Cached tri-state: is /PokeDNA/xfer/more present? A card without it (every card today) pays no f_stat per lookup.
 * xr_more_cache_reset() forgets it (a test remounting a card, or a card swap). */
bool xr_more_present(void);
void xr_more_cache_reset(void);

/* Does chunk n exist: its file, or an orphan .tmp a reader accepts (xr_orphan_hdr_ok). n == 0: xr_path_for_key's bool. */
bool xr_chunk_present(uint64_t key, unsigned n);

/* Read chunk n into buf(cap). n == 0 is xr_open; n > 0 the same orphan-.tmp read as xr_open (read-only cards).
 * path_out (>= GBSC_PATH_MAX, may be NULL) receives the path either way. SF_ERR_OPEN = absent. */
SfStatus xr_chunk_open(uint64_t key, unsigned n, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out);

/* Highest chunk number of the chain (0 = the primary alone / no ledger). */
unsigned xr_chain_last(uint64_t key);

/* Store `buf`(len) at `path`: an emptied file (count 0) is unlinked (xh_unlink_ledger) only when the NEXT chunk of its
 * chain is absent; while a later chunk exists it is written back as a valid 18-byte empty file, so the primary is never
 * unlinked under a live .01. Any non-empty buffer is one sf_write_verified. SF_OK / the write's status. */
SfStatus xr_ledger_store(const char* path, uint8_t* buf, uint32_t len);

/* Delete a ledger file (stale .tmp first). The one wrapper over xh_unlink_ledger for callers that must unlink outright. */
SfStatus xr_ledger_unlink(const char* path);

/* Find the entry whose first 8 bytes (the cell key, gbsc_find_by_key) are `cell8` in chunks 0..upto-1 (first match wins;
 * stops at the first absent chunk; a corrupt chunk is skipped). On a hit buf holds THAT chunk, *len its length, path_out
 * its path, *n_out its number; returns the index, else -1 (buf unspecified). */
int xr_chain_find_cell(uint64_t key, const uint8_t cell8[8], unsigned upto, uint8_t* buf, uint32_t cap, uint32_t* len,
                       char* path_out, unsigned* n_out);

/* xr_resolve_home (xfer_rec.c) over the concatenated chain: walk the chunks in order, stop at the first whose pick is
 * species-strong (species_written == nowdex), else take the first chunk with any match. On a hit buf holds THAT chunk,
 * *len its length, path_out its path (>= GBSC_PATH_MAX, may be NULL), *n_out its number; returns the index there, else -1. */
int xr_chain_resolve_home(uint64_t key, const GbEditMon* mon, int want_kind, uint16_t nowdex, uint8_t* buf, uint32_t cap,
                          uint32_t* len, char* path_out, unsigned* n_out);

/* THE one writer. Precondition: buf holds the LAST chunk (number last_n, a valid parsed file, *len its length).
 *  - old_cell8 != NULL: the entry with that cell key is superseded. One in the last file goes in the same write; one
 *    in an EARLIER file old_n (>= 0; -1 = none) is removed only AFTER the new entry is on the card (append first, then
 *    re-read old_n, re-find by key, remove, xr_ledger_store). A crash in between leaves a duplicate, never a loss.
 *  - the new entry goes to the last file if it has room, else to a NEW chunk last_n+1 (f_mkdir more/ first); at
 *    last_n == 255 and full it refuses (XRC_FULL).
 *  - clear_keep: clear GBSC_FLAG_KEEP_ASKED on the file the entry lands in.
 * old_idx = the exact index the caller chose inside chunk old_n (-1 = unknown): that entry is removed when its cell still equals
 *   old_cell8, else the cell-key search runs (two entries can share one Gen-3 record head).
 * On return >= 0: buf and *len = the file now holding the entry, path_out its path, *n_out its chunk number, return its index.
 * XRC_FULL / XRC_IO: nothing was added. */
int xr_chain_replace(uint64_t key, unsigned last_n, const uint8_t* old_cell8, int old_n, int old_idx, const GbscEntry* entry,
                     bool clear_keep, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out, unsigned* n_out);

/* Load the last chunk (healing an orphan .tmp of an absent last file, a fresh ledger when there is none) and
 * xr_chain_replace with no old entry. SF_ERR_READ-class problems (corrupt last file) return XRC_IO; the product writers
 * keep their own corrupt-file UI and call xr_chain_replace directly. */
int xr_chain_append(uint64_t key, const GbscEntry* entry, uint8_t* buf, uint32_t cap, uint32_t* len,
                    char* path_out, unsigned* n_out);

/* The restore/view lookups (xr_restore_pick_basic / xr_home_gen, xfer_rec.c) over the chain. Entries only ever append, so
 * "the LAST native NATIVE_HOME entry" is in the LAST chunk that holds one. xr_chain_native_find loads that chunk into buf
 * (*len its length, path_out its path, *n_out its number; both optional) and returns the entry's index, else -1.
 * xr_chain_restore_pick / xr_chain_home_gen are the per-file functions run on that chunk (XR_PICK_NONE / 0 when there is none);
 * gbpc_restore_up and gbpc_restore_done, gb_bridge_restore_up's view and xv_find_original all go through these. */
int xr_chain_native_find(uint64_t key, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out, unsigned* n_out);
XrRestorePick xr_chain_restore_pick(uint64_t key, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out,
                                    unsigned* n_out, GbscEntry* out);
uint8_t xr_chain_home_gen(uint64_t key, uint8_t* buf, uint32_t cap);

/* The pending-transfer promotion's file work (app_xfer_promote keeps the journal, rumble, cache and pending-drop): re-read
 * chunk n of `key`, check entry idx, then either CONSUME it (a G3_HOME entry: removed, xr_ledger_store) or flip a
 * PENDING NATIVE_HOME / ABROAD_G3 entry to CLAIMED (one verified write). Only chunk n is touched. */
typedef enum {
  XRP_READ_FAIL,    /* chunk not re-readable: nothing changed, the pending record is kept */
  XRP_MISMATCH,     /* entry idx is no longer what was pending: nothing changed, the caller drops its record */
  XRP_FAIL,         /* a remove / set_state / write failed: nothing promised, the pending record is kept */
  XRP_CONSUMED,     /* G3_HOME entry removed */
  XRP_CLAIMED       /* NATIVE_HOME entry now CLAIMED */
} XrPromote;
XrPromote xr_chain_promote(uint64_t key, unsigned n, int idx, uint8_t* buf, uint32_t cap);

/* Move the whole chain of old_key to new_key: copy the primary, then the chunks in ascending order (read, gbsc_set_file_key,
 * check the key, sf_write_verified under the new key). Only after EVERY copy verified are the old files unlinked, the highest
 * chunk first and the primary last, so a cut leaves one complete chain. A failed copy removes the files THIS run copied.
 * B555: a move that a power cut stopped resumes. A file already under new_key counts as copied only when it is byte for byte what
 * this re-key would write; anything else there (another record, a draft, a changed file, a read fault) refuses, nothing written.
 * false = nothing is lost (the old chain, possibly with a few leftover old files after a cut during the unlinks, stays). */
bool xr_chain_rekey(uint64_t old_key, uint64_t new_key, uint8_t* buf, uint32_t cap);
/* Would xr_chain_rekey start (the new key is free, or holds this same move cut short)? Reads only; buf is clobbered. */
bool xr_chain_rekey_ok(uint64_t old_key, uint64_t new_key, uint8_t* buf, uint32_t cap);

/* B549: after a walk stopped on a bound with `dir` (the pass-`pass` listing) still open, is there ANOTHER file the walk would
 * have listed? Reads the rest of `dir`, then opens each later pass in the walk's order (pass 1 = the legacy sidecar dir only
 * when legacy_ok; pass 2 = more/). true at the first admissible file: a .pds name (pass 0/1; pass 1 not when its xfer twin
 * exists) or a chunk name (pass 2). Drafts and junk never count. false when every dir ends first. After `budget` entries
 * read with no verdict it returns true ("may be more"). `fi` is the walk's FILINFO; `dir` is left open for the caller. */
bool xr_walk_more_files(DIR* dir, FILINFO* fi, int pass, bool legacy_ok, int budget);

/* RE-KEY routing: the chain primary a ledger path belongs to. A chunk path (more/<K>.NN.pds) maps to the primary
 * xr_chunk_path(key, 0), or false when no primary file is there. Any other path is copied unchanged (false if too long). */
bool xr_chain_primary_of(char out[GBSC_PATH_MAX], const char* path);
/* true when `key` has a primary file; a chunk chain without one gets an empty primary put back (false: not surely absent / write failed) */
bool xr_chain_primary_ensure(uint64_t key);

#endif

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

#define XR_CHAIN_MAX     255                /* chunk numbers 1..255: 8 + 255*8 = 2,048 entries per key */
#define XR_CHAIN_ALL     256                /* xr_chain_find_cell's `upto`: walk to the first absent chunk */
#define XR_CHUNK_NAME_MAX 24                /* "<16HEX>.NN.pds" + NUL */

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
 * On return >= 0: buf and *len = the file now holding the entry, path_out its path, *n_out its chunk number, return its index.
 * XRC_FULL / XRC_IO: nothing was added. */
int xr_chain_replace(uint64_t key, unsigned last_n, const uint8_t* old_cell8, int old_n, const GbscEntry* entry,
                     bool clear_keep, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out, unsigned* n_out);

/* Load the last chunk (healing an orphan .tmp of an absent last file, a fresh ledger when there is none) and
 * xr_chain_replace with no old entry. SF_ERR_READ-class problems (corrupt last file) return XRC_IO; the product writers
 * keep their own corrupt-file UI and call xr_chain_replace directly. */
int xr_chain_append(uint64_t key, const GbscEntry* entry, uint8_t* buf, uint32_t cap, uint32_t* len,
                    char* path_out, unsigned* n_out);

#endif

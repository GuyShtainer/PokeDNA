/* SPDX-License-Identifier: GPL-3.0-or-later
 * xfer_chain.c -- see xfer_chain.h (B547). No tonc.h / sys.h. */
#include "xfer_chain.h"
#include "xfer_io.h"
#include "xfer_heal.h"
#include "xfer_reconcile.h" /* xrc_walk_admit (xr_walk_more_files) */
#include "xfer_rec.h"     /* xr_resolve_home: the single-file pick rule */
#include "bank_cell.h"    /* bc_is_native */
#include "pdna_app.h"      /* PDNA_XFER_DIR, app_can_edit */
#include "log.h"
#include "ff.h"
#include <string.h>

_Static_assert(sizeof XR_MORE_DIR == sizeof(PDNA_XFER_DIR "/more"), "XR_MORE_DIR (xfer_chain.h) = PDNA_XFER_DIR/more");

/* ---- names (pure) ------------------------------------------------------------- */

static const char k_hex[] = "0123456789ABCDEF";

bool xr_chunk_name(char out[XR_CHUNK_NAME_MAX], uint64_t key, unsigned n) {
  if (!out || n < 1 || n > XR_CHAIN_MAX) return false;
  for (int i = 0; i < 16; i++) out[i] = k_hex[(key >> (60 - 4 * i)) & 15];
  out[16] = '.';
  out[17] = k_hex[(n >> 4) & 15];
  out[18] = k_hex[n & 15];
  memcpy(out + 19, ".pds", 5);
  return true;
}

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;                                   /* lowercase is NOT a chunk name */
}

bool xr_chunk_parse(const char* name, uint64_t* key, unsigned* n) {
  if (!name || strlen(name) != 23) return false;
  uint64_t k = 0;
  for (int i = 0; i < 16; i++) { int v = hexv(name[i]); if (v < 0) return false; k = (k << 4) | (uint64_t)v; }
  if (name[16] != '.' || memcmp(name + 19, ".pds", 5) != 0) return false;
  int hi = hexv(name[17]), lo = hexv(name[18]);
  if (hi < 0 || lo < 0) return false;
  unsigned c = (unsigned)(hi << 4 | lo);
  if (c < 1 || c > XR_CHAIN_MAX) return false;
  if (key) *key = k;
  if (n) *n = c;
  return true;
}

bool xr_chunk_path(char out[GBSC_PATH_MAX], uint64_t key, unsigned n) {
  if (!out || n > XR_CHAIN_MAX) return false;
  if (n == 0) { out[0] = 0; (void)xr_path_for_key(out, key); return out[0] != 0; }
  char nm[XR_CHUNK_NAME_MAX];
  if (!xr_chunk_name(nm, key, n)) return false;
  const size_t dl = sizeof XR_MORE_DIR - 1;
  if (dl + 1 + 23 + 1 > GBSC_PATH_MAX) return false;
  memcpy(out, XR_MORE_DIR, dl);
  out[dl] = '/';
  memcpy(out + dl + 1, nm, 24);
  return true;
}

/* ---- the more/ folder, cached --------------------------------------------------- */

static uint8_t s_more;   /* 0 unknown, 1 absent, 2 present (1 byte of .bss, plan: no new EWRAM) */

bool xr_more_present(void) {
  if (s_more == 0) {
    FILINFO fi;
    FRESULT r = f_stat(XR_MORE_DIR, &fi);
    if (r == FR_OK) s_more = 2;
    else if (r == FR_NO_FILE || r == FR_NO_PATH) s_more = 1;
    else return false;                           /* a card fault is "unknown", never cached as absent */
  }
  return s_more == 2;
}

void xr_more_cache_reset(void) { s_more = 0; }

/* ---- presence / open / last ------------------------------------------------------ */

bool xr_chunk_present(uint64_t key, unsigned n) {
  char path[GBSC_PATH_MAX];
  if (n == 0) return xr_path_for_key(path, key);
  if (n > XR_CHAIN_MAX || !xr_more_present() || !xr_chunk_path(path, key, n)) return false;
  FILINFO fi;
  if (f_stat(path, &fi) == FR_OK) return true;
  return xr_tmp_present(path, key);              /* an orphan draft counts: its entries are real */
}

SfStatus xr_chunk_open(uint64_t key, unsigned n, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out) {
  if (n == 0) return xr_open(key, buf, cap, len, path_out);
  char path[GBSC_PATH_MAX];
  if (!buf || !len || !xr_chunk_path(path, key, n)) return SF_ERR_OPEN;
  if (path_out) memcpy(path_out, path, GBSC_PATH_MAX);
  uint32_t sz = 0;
  SfStatus st = sf_read_full(path, buf, cap, &sz);
  if (st == SF_ERR_OPEN && !app_can_edit()) st = xr_read_orphan_tmp(path, key, buf, cap, &sz);
  if (st == SF_OK) *len = sz;
  return st;
}

unsigned xr_chain_last(uint64_t key) {
  unsigned last = 0;
  if (!xr_more_present()) return 0;
  for (unsigned n = 1; n <= XR_CHAIN_MAX; n++) {
    if (!xr_chunk_present(key, n)) break;
    last = n;
  }
  return last;
}

/* a chunk is new only if the card SAYS it and its draft are absent (a read fault is not "absent") */
static __attribute__((noinline)) bool chunk_absent_sure(const char* path) {
  char t[GBSC_PATH_MAX + 8];
  FILINFO fi;
  size_t n = strlen(path);
  if (n + 5 > sizeof t) return false;
  FRESULT r = f_stat(path, &fi);
  if (r != FR_NO_FILE && r != FR_NO_PATH) return false;
  memcpy(t, path, n);
  memcpy(t + n, ".tmp", 5);
  r = f_stat(t, &fi);
  return r == FR_NO_FILE || r == FR_NO_PATH;
}

/* ---- store / unlink -------------------------------------------------------------- */

SfStatus xr_ledger_unlink(const char* path) {
  FRESULT r = xh_unlink_ledger(path);
  return (r == FR_OK || r == FR_NO_FILE) ? SF_OK : SF_ERR_WRITE;   /* absent = already gone, never a fault */
}

/* chunk n+1 of `key` is SURELY absent (n = the caller's last file); a read fault is "maybe present" */
static __attribute__((noinline)) bool chain_end_sure(uint64_t key, unsigned n) {
  char p[GBSC_PATH_MAX];
  return n >= XR_CHAIN_MAX || (xr_chunk_path(p, key, n + 1) && chunk_absent_sure(p));
}

/* the file after `path` in its chain (primary -> more/<KEY>.01, chunk n -> n+1) is SURELY absent */
static bool next_absent_sure(const char* path) {
  const char* base = path;
  for (const char* q = path; *q; q++) if (*q == '/') base = q + 1;
  uint64_t k; unsigned n;
  if (xr_chunk_parse(base, &k, &n)) return chain_end_sure(k, n);
  if (gbsc_key_from_path(path, &k)) return chain_end_sure(k, 0);
  return true;
}

SfStatus xr_ledger_store(const char* path, uint8_t* buf, uint32_t len) {
  if (!path || !buf) return SF_ERR_WRITE;
  if (gbsc_count(buf, len) == 0 && next_absent_sure(path)) return xr_ledger_unlink(path);
  return sf_write_verified(path, buf, len);
}

/* ---- lookup across the chain ------------------------------------------------------ */

int xr_chain_find_cell(uint64_t key, const uint8_t cell8[8], unsigned upto, uint8_t* buf, uint32_t cap, uint32_t* len,
                       char* path_out, unsigned* n_out) {
  if (!cell8 || !buf || !len) return -1;
  for (unsigned n = 0; n < upto && n <= XR_CHAIN_MAX; n++) {
    if (!xr_chunk_present(key, n)) break;
    uint32_t l = 0;
    if (xr_chunk_open(key, n, buf, cap, &l, path_out) != SF_OK || gbsc_count(buf, l) < 0) continue;   /* corrupt: skipped */
    int i = gbsc_find_by_key(buf, l, cell8);
    if (i >= 0) { *len = l; if (n_out) *n_out = n; return i; }
  }
  return -1;
}

/* one chunk's pick; *strong = its pick matches the mon's CURRENT species (xr_resolve_home's preferred kind) */
static __attribute__((noinline)) int chunk_pick(const uint8_t* buf, uint32_t l, const GbEditMon* mon, int kind,
                                                uint16_t nowdex, bool* strong) {
  GbscEntry c;
  int i = xr_resolve_home(buf, l, mon, kind, nowdex);
  *strong = i >= 0 && gbsc_get(buf, l, i, &c) && c.species_written == nowdex;
  return i;
}

int xr_chain_resolve_home(uint64_t key, const GbEditMon* mon, int want_kind, uint16_t nowdex, uint8_t* buf, uint32_t cap,
                          uint32_t* len, char* path_out, unsigned* n_out) {
  if (!mon || !buf || !len) return -1;
  int weak_n = -1, win_n = -1, win_i = -1;
  for (unsigned n = 0; n <= XR_CHAIN_MAX; n++) {
    if (!xr_chunk_present(key, n)) break;
    uint32_t l = 0;
    if (xr_chunk_open(key, n, buf, cap, &l, 0) != SF_OK || gbsc_count(buf, l) < 0) continue;   /* corrupt: skipped */
    bool strong = false;
    int i = chunk_pick(buf, l, mon, want_kind, nowdex, &strong);
    if (i < 0) continue;
    if (strong) { win_n = (int)n; win_i = i; break; }   /* the first species-strong chunk wins */
    if (weak_n < 0) weak_n = (int)n;                    /* else the first chunk with any match */
  }
  if (win_n < 0) win_n = weak_n;
  if (win_n < 0) return -1;
  uint32_t l = 0;                                       /* re-open the winner: buf holds it, path_out names it */
  if (xr_chunk_open(key, (unsigned)win_n, buf, cap, &l, path_out) != SF_OK || gbsc_count(buf, l) < 0) return -1;
  bool strong = false;
  int i = (win_i >= 0) ? win_i : chunk_pick(buf, l, mon, want_kind, nowdex, &strong);
  *len = l;
  if (n_out) *n_out = (unsigned)win_n;
  return i;
}

/* ---- the writer ---------------------------------------------------------------------- */

/* Remove the entry `cell8` from chunk n (an EARLIER file than the one just written). Best effort: a corrupt / unreadable /
 * already-changed file is left alone (the entry is then a harmless duplicate), and a corrupt file is never written. */
static __attribute__((noinline)) void remove_from_earlier(uint64_t key, unsigned n, const uint8_t* cell8, int idx_hint,
                                                          uint8_t* buf, uint32_t cap) {
  char fpath[GBSC_PATH_MAX];
  uint32_t l = 0;
  if (xr_chunk_open(key, n, buf, cap, &l, fpath) != SF_OK || gbsc_count(buf, l) < 0) {
    log_line("xfer_chain: %s not re-read, superseded entry stays as a duplicate", fpath);
    return;
  }
  int i = -1;
  GbscEntry he;
  if (idx_hint >= 0 && gbsc_get(buf, l, idx_hint, &he) && memcmp(he.original80, cell8, 8) == 0) i = idx_hint;   /* the chosen one */
  else i = gbsc_find_by_key(buf, l, cell8);
  if (i < 0 || gbsc_remove(buf, &l, i) != 0) return;
  if (xr_ledger_store(fpath, buf, l) != SF_OK) log_line("xfer_chain: %s removal not written, a duplicate stays", fpath);
}

/* Is there a LIVE primary for `key`? 1 = yes, 0 = SURELY none, -1 = a card fault or a draft: do not decide. p gets the xfer
 * path, the only place a new primary is written (xr_path_for_key answers "absent" on a fault and may name the legacy file). */
static __attribute__((noinline)) int primary_state(char p[GBSC_PATH_MAX], uint64_t key) {
  char s[GBSC_PATH_MAX];
  if (gbsc_path(p, GBSC_PATH_MAX, PDNA_XFER_DIR, key) < 0 || gbsc_path(s, GBSC_PATH_MAX, PDNA_SIDECAR_DIR, key) < 0) return -1;
  if (f_stat(p, 0) == FR_OK) return 1;
  if (!chunk_absent_sure(p)) return -1;
  FRESULT m = f_stat(PDNA_XFER_DIR "/MIGRATED", 0);
  if (m == FR_OK) return 0;                            /* migrated: a /sidecar twin is an inert backup */
  if (m != FR_NO_FILE && m != FR_NO_PATH) return -1;
  if (f_stat(s, 0) == FR_OK) return 1;                 /* not migrated: the legacy file is live */
  return chunk_absent_sure(s) ? 0 : -1;
}

bool xr_chain_primary_ensure(uint64_t key) {   /* a chunk with no primary is invisible: put an empty 18-byte one back */
  char p[GBSC_PATH_MAX]; uint8_t e[24];
  int st = primary_state(p, key);
  if (st != 0) return st > 0;
  return sf_write_verified(p, e, (uint32_t)gbsc_init(e, key)) == SF_OK;
}

int xr_chain_replace(uint64_t key, unsigned last_n, const uint8_t* old_cell8, int old_n, int old_idx, const GbscEntry* entry,
                     bool clear_keep, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out, unsigned* n_out) {
  if (!buf || !len || !entry || !path_out || last_n > XR_CHAIN_MAX || old_n >= (int)last_n || cap < GBSC_FILE_MAX) return XRC_IO;
  if (gbsc_count(buf, *len) < 0) return XRC_IO;
  if (old_cell8 && (old_n < 0 || old_idx < 0)) {    /* a superseded entry in the LAST file rides the one write */
    int io = gbsc_find_by_key(buf, *len, old_cell8);
    if (io >= 0 && gbsc_remove(buf, len, io) != 0) return XRC_IO;
  }
  unsigned n_new = last_n;
  int idx = gbsc_add(buf, len, cap, entry);
  if (idx < 0) {                                     /* the last file is full: a NEW chunk */
    if (last_n >= XR_CHAIN_MAX) return XRC_FULL;
    FRESULT mk = f_mkdir(XR_MORE_DIR);
    if (mk != FR_OK && mk != FR_EXIST) { log_line("xfer_chain: mkdir %s failed (%d)", XR_MORE_DIR, (int)mk); return XRC_IO; }
    n_new = last_n + 1;
    *len = (uint32_t)gbsc_init(buf, key);
    idx = gbsc_add(buf, len, cap, entry);
    if (idx < 0) return XRC_IO;
  } else if (clear_keep) {
    uint16_t fl = gbsc_flags_get(buf, *len);
    if (fl & GBSC_FLAG_KEEP_ASKED) (void)gbsc_flags_set(buf, *len, (uint16_t)(fl & ~GBSC_FLAG_KEEP_ASKED));
  }
  if (!xr_chunk_path(path_out, key, n_new)) return XRC_IO;
  if (n_new == last_n && !chain_end_sure(key, last_n)) {
    log_line("xfer_chain: %s is not proven the chain's last file", path_out);
    return XRC_IO;
  }
  if (n_new != last_n && !chunk_absent_sure(path_out)) {
    log_line("xfer_chain: %s not surely absent", path_out);
    return XRC_IO;
  }
  if (last_n > 0 && !xr_chain_primary_ensure(key)) return XRC_IO;
  SfStatus wst = sf_write_verified(path_out, buf, *len);
  if (n_new != last_n) s_more = 2;   /* a chunk was created: more/ exists */
  if (wst != SF_OK) { log_line("xfer_chain: %s: %s", path_out, sf_status_str(wst)); return XRC_IO; }
  if (n_out) *n_out = n_new;
  if (old_cell8 && old_n >= 0) {                     /* the old entry is removed only AFTER the new one is on the card */
    remove_from_earlier(key, (unsigned)old_n, old_cell8, old_idx, buf, cap);
    uint32_t l2 = 0;                                 /* buf must hold the NEW file again for the caller */
    if (sf_read_full(path_out, buf, cap, &l2) != SF_OK || gbsc_count(buf, l2) < 0) return XRC_IO;
    *len = l2;
  }
  return idx;
}

int xr_chain_append(uint64_t key, const GbscEntry* entry, uint8_t* buf, uint32_t cap, uint32_t* len,
                    char* path_out, unsigned* n_out) {
  if (!buf || !len || !path_out) return XRC_IO;
  unsigned last = xr_chain_last(key);
  char lp[GBSC_PATH_MAX];
  if (!xr_chunk_path(lp, key, last)) return XRC_IO;
  SfStatus st = sf_read_full(lp, buf, cap, len);
  if (st == SF_ERR_OPEN) {
    bool ok = xh_absent_resolve_ex(last ? NULL : PDNA_XFER_DIR, lp, key, buf, cap, app_can_edit(), len, NULL);
    if (!ok) return XRC_IO;
  } else if (st != SF_OK || gbsc_count(buf, *len) < 0) {
    return XRC_IO;
  }
  return xr_chain_replace(key, last, NULL, -1, -1, entry, false, buf, cap, len, path_out, n_out);
}

/* ---- restore / view lookups --------------------------------------------------------- */

/* index of the last native NATIVE_HOME entry of one file (the entry xr_restore_pick_basic / xr_home_gen settle on), else -1 */
static int last_native_idx(const uint8_t* buf, uint32_t len) {
  int count = gbsc_count(buf, len), best = -1;
  for (int i = 0; i < count; i++) {
    GbscEntry cand;
    if (gbsc_get(buf, len, i, &cand) && cand.kind == XR_KIND_NATIVE_HOME && bc_is_native(cand.original80)) best = i;
  }
  return best;
}

int xr_chain_native_find(uint64_t key, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out, unsigned* n_out) {
  if (!buf || !len) return -1;
  int win = -1;
  for (unsigned n = 0; n <= XR_CHAIN_MAX; n++) {
    if (!xr_chunk_present(key, n)) break;
    uint32_t l = 0;
    if (xr_chunk_open(key, n, buf, cap, &l, 0) != SF_OK || gbsc_count(buf, l) < 0) continue;   /* corrupt: skipped */
    if (last_native_idx(buf, l) >= 0) win = (int)n;
  }
  if (win < 0) return -1;
  uint32_t l = 0;                                         /* re-open the winner: buf holds it, path_out names it */
  if (xr_chunk_open(key, (unsigned)win, buf, cap, &l, path_out) != SF_OK || gbsc_count(buf, l) < 0) return -1;
  int idx = last_native_idx(buf, l);
  if (idx < 0) return -1;
  *len = l;
  if (n_out) *n_out = (unsigned)win;
  return idx;
}

XrRestorePick xr_chain_restore_pick(uint64_t key, uint8_t* buf, uint32_t cap, uint32_t* len, char* path_out,
                                    unsigned* n_out, GbscEntry* out) {
  uint32_t l = 0;
  if (xr_chain_native_find(key, buf, cap, &l, path_out, n_out) < 0) return XR_PICK_NONE;
  if (len) *len = l;
  return xr_restore_pick_basic(buf, l, gbsc_count(buf, l), out);
}

uint8_t xr_chain_home_gen(uint64_t key, uint8_t* buf, uint32_t cap) {
  uint32_t l = 0;
  if (xr_chain_native_find(key, buf, cap, &l, NULL, NULL) < 0) return 0;
  return xr_home_gen(buf, l, gbsc_count(buf, l));
}

/* ---- promote (the pending transfer's file work) ----------------------------------------- */

XrPromote xr_chain_promote(uint64_t key, unsigned n, int idx, uint8_t* buf, uint32_t cap) {
  char path[GBSC_PATH_MAX];
  uint32_t len = 0;
  if (!buf || !xr_chunk_path(path, key, n)) return XRP_READ_FAIL;
  if (sf_read_full(path, buf, cap, &len) != SF_OK) { log_line("xfer: promote: could not re-read %s", path); return XRP_READ_FAIL; }
  GbscEntry e;
  if (gbsc_get(buf, len, idx, &e) && e.kind == XR_KIND_G3_HOME && (e.state == XR_STATE_NONE || e.state == XR_STATE_PENDING)) {
    if (gbsc_remove(buf, &len, idx) != 0) { log_line("xfer: promote: g3home consume: remove failed in %s", path); return XRP_FAIL; }
    if (xr_ledger_store(path, buf, len) != SF_OK) { log_line("xfer: promote: g3home consume failed for %s", path); return XRP_FAIL; }
    return XRP_CONSUMED;
  }
  if (!gbsc_get(buf, len, idx, &e) || e.kind != XR_KIND_NATIVE_HOME || e.direction != XR_DIR_ABROAD_G3 ||
      e.state != XR_STATE_PENDING) {
    log_line("xfer: promote: entry %d in %s no longer matches -- giving up", idx, path);
    return XRP_MISMATCH;
  }
  if (gbsc_set_state(buf, len, idx, XR_STATE_CLAIMED) != 0) { log_line("xfer: promote: set_state failed in %s", path); return XRP_FAIL; }
  if (sf_write_verified(path, buf, len) != SF_OK) { log_line("xfer: promote: rewrite failed for %s", path); return XRP_FAIL; }
  return XRP_CLAIMED;
}

/* ---- re-key ----------------------------------------------------------------------------- */

/* a re-key's destination: the primary always goes to xfer/, never where a faulted lookup points */
static bool rekey_dst(char out[GBSC_PATH_MAX], uint64_t key, unsigned n) {
  return n ? xr_chunk_path(out, key, n) : gbsc_path(out, GBSC_PATH_MAX, PDNA_XFER_DIR, key) >= 0;
}

/* a re-key's source file: a faulted lookup must not fall back to the frozen /sidecar twin while xfer/<KEY>.pds stands */
static __attribute__((noinline)) bool rekey_src(char out[GBSC_PATH_MAX], uint64_t key, unsigned n) {
  char x[GBSC_PATH_MAX];
  if (!xr_chunk_path(out, key, n)) return false;
  return n || (rekey_dst(x, key, 0) && (!strcmp(x, out) || chunk_absent_sure(x)));
}

/* `path` holds exactly buf's bytes. A cut inside a rename can leave the same file under `path` AND `path`.tmp: then the .tmp equals
 * buf, and `path` counts only if its own bytes equal the .tmp's. buf is clobbered. */
static __attribute__((noinline)) bool rekey_copied(const char* path, uint8_t* buf, uint32_t cap, uint32_t len) {
  SfWhere w = sf_where_are_the_bytes(path, buf, len);
  if (w != SF_WHERE_TMP_AND_OLD) return w == SF_WHERE_TARGET;
  FILINFO fi;
  if (f_stat(path, &fi) != FR_OK || fi.fsize != len) return false;   /* a longer main would read back cut to cap and look equal */
  return sf_read_full(path, buf, cap, &len) == SF_OK && sf_where_are_the_bytes(path, buf, len) == SF_WHERE_TMP_AND_OLD;
}

/* B558-F5: on a card with no MIGRATED marker (or a faulted marker lookup) a record that stands in BOTH xfer/<OLD>.pds and the frozen
 * /sidecar twin would come back under the old key at the next migration (the twin is copied to xfer again). Refuse that re-key: the
 * next load migrates, then it works. A record only in sidecar, or only in xfer, moves as before. A faulted lookup counts as "stands". */
static __attribute__((noinline)) bool rekey_twin_blocks(uint64_t old_key) {
  char x[GBSC_PATH_MAX], s[GBSC_PATH_MAX];
  if (gbsc_path(x, GBSC_PATH_MAX, PDNA_XFER_DIR, old_key) < 0 || gbsc_path(s, GBSC_PATH_MAX, PDNA_SIDECAR_DIR, old_key) < 0) return true;
  FRESULT m = f_stat(PDNA_XFER_DIR "/MIGRATED", 0);
  if (m == FR_OK) return false;                        /* migrated: the /sidecar twin is an inert backup */
  FRESULT rx = f_stat(x, 0), rs = f_stat(s, 0);
  return rx != FR_NO_FILE && rx != FR_NO_PATH && rs != FR_NO_FILE && rs != FR_NO_PATH;
}

/* Where a re-key starts copying: 0 = the new key is free, 1..last = files 0..n-1 are this same move, cut short, last+1 = all copied,
 * -1 = refuse. A file counts as copied only if it is byte for byte what this re-key would write; every file still to write, and
 * the one after it, must be SURELY absent. Reads only. */
static __attribute__((noinline)) int rekey_first(uint64_t old_key, uint64_t new_key, unsigned last, uint8_t* buf, uint32_t cap) {
  char p[GBSC_PATH_MAX];
  unsigned n = 0;
  if (rekey_twin_blocks(old_key)) return -1;           /* B558-F5: both xfer/<OLD> and its frozen twin stand, not migrated */
  for (; n <= last; n++) {                             /* bounded: last <= 255 */
    uint32_t len = 0;
    if (!rekey_src(p, old_key, n) || sf_read_full(p, buf, cap, &len) != SF_OK ||
        gbsc_set_file_key(buf, len, new_key) != 0 || !rekey_dst(p, new_key, n)) return -1;
    if (rekey_copied(p, buf, cap, len)) continue;
    if (n ? !chunk_absent_sure(p) : primary_state(p, new_key) != 0) return -1;   /* another record, a draft or a fault */
    break;
  }
  for (unsigned k = n; k <= last; k++)
    if (!chain_end_sure(new_key, k)) return -1;
  return (int)n;
}

bool xr_chain_rekey_ok(uint64_t old_key, uint64_t new_key, uint8_t* buf, uint32_t cap) {
  return buf && cap >= GBSC_FILE_MAX && old_key != new_key && rekey_first(old_key, new_key, xr_chain_last(old_key), buf, cap) >= 0;
}

/* unlink the files of `key`'s chunks last..first (highest first); false at the first failure */
static bool unlink_chain_down(uint64_t key, unsigned last, unsigned first, bool dst) {
  char p[GBSC_PATH_MAX];
  for (int n = (int)last; n >= (int)first; n--) {
    if (!(dst ? rekey_dst(p, key, (unsigned)n) : rekey_src(p, key, (unsigned)n))) return false;
    if (xr_ledger_unlink(p) != SF_OK) return false;   /* absent = already gone (a failed copy may or may not have landed) */
  }
  return true;
}

bool xr_chain_rekey(uint64_t old_key, uint64_t new_key, uint8_t* buf, uint32_t cap) {
  if (!buf || cap < GBSC_FILE_MAX || old_key == new_key) return false;
  const unsigned last = xr_chain_last(old_key);
  char op[GBSC_PATH_MAX], np[GBSC_PATH_MAX];
  const int first = rekey_first(old_key, new_key, last, buf, cap);
  if (first < 0) {
    log_line("xfer_chain: rekey: the new key's files are not surely absent");
    return false;                      /* nothing copied, so nothing to roll back */
  }
  for (unsigned n = (unsigned)first; n <= last; n++) {   /* bounded: last <= 255 */
    uint32_t len = 0;
    bool ok = rekey_src(op, old_key, n) && rekey_dst(np, new_key, n) &&
              sf_read_full(op, buf, cap, &len) == SF_OK &&
              gbsc_set_file_key(buf, len, new_key) == 0 && gbsc_file_key(buf, len) == new_key &&
              sf_write_verified(np, buf, len) == SF_OK;
    if (!ok) {                                         /* the old chain is untouched: drop the partial new copies */
      log_line("xfer_chain: rekey copy of chunk %u failed", n);
      (void)unlink_chain_down(new_key, n, (unsigned)first, true);   /* n too: sf_write_verified can fail AFTER its rename (post-swap re-verify) */
      return false;
    }
  }
  if (!chain_end_sure(old_key, last)) {
    log_line("xfer_chain: rekey: chain end not proven");
    (void)unlink_chain_down(new_key, last, (unsigned)first, true);
    return false;
  }
  if (!unlink_chain_down(old_key, last, 0, false) &&
      !(rekey_src(op, old_key, 0) && chunk_absent_sure(op))) {   /* the primary goes last: surely absent = all deleted (B558-F1) */
    log_line("xfer_chain: rekey: an old file stayed");
    return false;
  }
  return true;
}

/* ---- B549 / RE-KEY helpers ------------------------------------------------------ */

bool xr_chain_primary_of(char out[GBSC_PATH_MAX], const char* path) {
  if (!out || !path) return false;
  const char* base = path;
  for (const char* q = path; *q; q++) if (*q == '/') base = q + 1;
  uint64_t key = 0; unsigned n = 0;
  if (xr_chunk_parse(base, &key, &n)) {
    return xr_path_for_key(out, key);   /* false when no primary file is there */
  }
  size_t L = strlen(path);
  if (L >= GBSC_PATH_MAX) return false;
  if (out != path) memcpy(out, path, L + 1);   /* in place (out == path) is already the answer */
  return true;
}

/* true when `fi` (just read from the pass-`pass` dir) is a file the walk would list */
static bool more_admits(const FILINFO* fi, int pass) {
  if (pass == 2) return !(fi->fattrib & AM_DIR) && xr_chunk_parse(fi->fname, NULL, NULL);
  char scratch[25]; uint64_t k = 0;
  if (xrc_walk_admit(fi->fname, (fi->fattrib & AM_DIR) != 0, false, &k, scratch) != XRC_ADMIT_PDS) return false;
  if (pass == 1) {   /* the walk skips a legacy name whose xfer twin exists */
    char tp[GBSC_PATH_MAX]; FILINFO fno;
    size_t dl = sizeof(PDNA_XFER_DIR) - 1, nl = strlen(fi->fname);
    if (dl + 1 + nl >= sizeof tp) return false;
    memcpy(tp, PDNA_XFER_DIR, dl); tp[dl] = '/'; memcpy(tp + dl + 1, fi->fname, nl + 1);
    if (f_stat(tp, &fno) == FR_OK) return false;
  }
  return true;
}

bool xr_walk_more_files(DIR* dir, FILINFO* fi, int pass, bool legacy_ok, int budget) {
  if (!dir || !fi || pass < 0 || pass > 2) return false;
  DIR d2;
  for (int p = pass; p <= 2; p++) {
    DIR* d = dir;
    if (p != pass) {
      if (p == 1 && !legacy_ok) continue;
      if (f_opendir(&d2, p == 1 ? PDNA_SIDECAR_DIR : XR_MORE_DIR) != FR_OK) continue;
      d = &d2;
    }
    bool found = false, out = false;
    while (budget > 0) {
      if (f_readdir(d, fi) != FR_OK || !fi->fname[0]) break;
      budget--;
      if (more_admits(fi, p)) { found = true; break; }
    }
    if (!found && budget <= 0) out = true;
    if (d == &d2) (void)f_closedir(&d2);
    if (found || out) return true;
  }
  return false;
}

/* SPDX-License-Identifier: GPL-3.0-or-later
 * xfer_heal.c -- see xfer_heal.h (BACKLOG #389). */
#include "xfer_heal.h"
#include "gb_sidecar.h"
#include "savefile.h"
#include "log.h"
#include "ff.h"
#include <string.h>

#define XH_SCAN_MAX  256   /* directory entries looked at per scan (golden rule 2)  */
#define XH_CAND_MAX  16    /* orphan keys collected per scan                         */
#define XH_TMP_LEN   24    /* "0123456789ABCDEF.pds.tmp"                             */

/* "<16hex>.pds.tmp" (24 chars, a primary draft) or "<16hex>.NN.pds.tmp" (27 chars, a B547 chunk draft, NN = 2 uppercase
 * hex 01..FF, the only form xr_chunk_name writes). Returns true and fills *key / *cn (0 = primary) on a match. */
static bool orphan_parse(const char* n, uint64_t* key, unsigned* cn) {
  size_t L = strlen(n);
  if (L != XH_TMP_LEN && L != XH_TMP_LEN + 3) return false;
  const char* e = n + 16;
  unsigned c = 0;
  if (L == XH_TMP_LEN + 3) {
    if (e[0] != '.') return false;
    for (int i = 1; i <= 2; i++) {
      char ch = e[i];
      unsigned v = (ch >= '0' && ch <= '9') ? (unsigned)(ch - '0') : (ch >= 'A' && ch <= 'F') ? (unsigned)(ch - 'A' + 10) : 99u;
      if (v > 15) return false;
      c = (c << 4) | v;
    }
    if (c == 0) return false;
    e += 3;
  }
  for (int i = 0; i < 16; i++) {
    char ch = n[i];
    if (!((ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'F') || (ch >= 'a' && ch <= 'f'))) return false;
  }
  if (!(e[0] == '.' && (e[1] | 32) == 'p' && (e[2] | 32) == 'd' && (e[3] | 32) == 's' &&
        e[4] == '.' && (e[5] | 32) == 't' && (e[6] | 32) == 'm' && (e[7] | 32) == 'p')) return false;
  char p[24];
  memcpy(p, n, 16); memcpy(p + 16, ".pds", 5);   /* "<16hex>.pds" */
  if (!gbsc_key_from_path(p, key)) return false;
  *cn = c;
  return true;
}

XhResult xh_heal_key(const char* dir, uint64_t key, uint8_t* scratch, uint32_t cap, bool can_edit) {
  if (!dir) return XH_FAILED;
  char path[GBSC_PATH_MAX];
  if (gbsc_path(path, (int)sizeof path, dir, key) < 0) return XH_FAILED;
  return xh_heal_path(path, key, scratch, cap, can_edit);
}

/* B547: the same heal by FULL path, so a chunk file (more/<KEY>.NN.pds) heals exactly like a primary. */
XhResult xh_heal_path(const char* path, uint64_t key, uint8_t* scratch, uint32_t cap, bool can_edit) {
  if (!path || !scratch || cap < GBSC_FILE_MAX) return XH_FAILED;
  char tmp[GBSC_PATH_MAX + 8];
  size_t pn = strlen(path);
  if (pn + 5 > sizeof tmp) return XH_FAILED;
  memcpy(tmp, path, pn); memcpy(tmp + pn, ".tmp", 5);

  FILINFO fi;
  FRESULT fr = f_stat(path, &fi);
  if (fr == FR_OK) return XH_NONE;                       /* the primary wins; a stale .tmp is not ours to touch */
  if (fr != FR_NO_FILE && fr != FR_NO_PATH) return XH_FAILED;   /* a card fault is not "absent" */
  fr = f_stat(tmp, &fi);
  if (fr == FR_NO_FILE || fr == FR_NO_PATH) return XH_NONE;
  if (fr != FR_OK) return XH_FAILED;

  uint32_t len = 0;
  if (sf_read_full(tmp, scratch, cap, &len) != SF_OK) return XH_FAILED;
  if (len != (uint32_t)fi.fsize) return XH_BAD_TMP;      /* longer than the buffer / torn size */
  if (gbsc_count(scratch, len) < 0 || gbsc_file_key(scratch, len) != key) {
    log_line("xfer: %s.tmp is not a valid ledger for its key, left alone", path);
    return XH_BAD_TMP;
  }
  if (!can_edit) {
    log_line("xfer: %s primary missing, verified .tmp found; card read-only, not restored", path);
    return XH_RO_TMP;
  }
  if (f_rename(tmp, path) != FR_OK) {
    log_line("xfer: %s primary missing, restore from .tmp FAILED (rename)", path);
    return XH_FAILED;
  }
  /* f_rename returning FR_OK is not evidence the card kept it: read the primary back. */
  if (sf_where_are_the_bytes(path, scratch, len) != SF_WHERE_TARGET) {
    log_line("xfer: %s restore from .tmp not confirmed on the card", path);
    return XH_FAILED;
  }
  log_line("xfer: %s primary missing, restored from .tmp", path);
  return XH_RESTORED;
}

/* the candidate's own path: dir + "/<16hex>.pds" (cn 0) or dir + "/<16hex>.<NN>.pds" (a chunk). */
static XhResult xh_heal_cand(const char* dir, uint64_t key, unsigned cn, uint8_t* scratch, uint32_t cap, bool can_edit) {
  if (cn == 0) return xh_heal_key(dir, key, scratch, cap, can_edit);
  char path[GBSC_PATH_MAX], hex[17];
  size_t dl = strlen(dir);
  if (dl + 1 + 23 + 1 > sizeof path) return XH_FAILED;
  gbsc_key_hex(key, hex);
  memcpy(path, dir, dl); path[dl] = '/';
  memcpy(path + dl + 1, hex, 16);
  path[dl + 17] = '.';
  path[dl + 18] = "0123456789ABCDEF"[(cn >> 4) & 15];
  path[dl + 19] = "0123456789ABCDEF"[cn & 15];
  memcpy(path + dl + 20, ".pds", 5);
  return xh_heal_path(path, key, scratch, cap, can_edit);
}

int __attribute__((noinline)) xh_heal_dir(const char* dir, uint8_t* scratch, uint32_t cap, bool can_edit, int* n_ro) {
  if (n_ro) *n_ro = 0;
  if (!dir || !scratch || cap < GBSC_FILE_MAX) return 0;
  uint64_t cand[XH_CAND_MAX];
  uint8_t  candn[XH_CAND_MAX];
  int nc = 0;
  {
    DIR d; FILINFO fi;
    if (f_opendir(&d, dir) != FR_OK) return 0;
    for (int seen = 0; seen < XH_SCAN_MAX && nc < XH_CAND_MAX; seen++) {
      if (f_readdir(&d, &fi) != FR_OK || !fi.fname[0]) break;
      uint64_t k; unsigned cn;
      if ((fi.fattrib & AM_DIR) || !orphan_parse(fi.fname, &k, &cn)) continue;
      candn[nc] = (uint8_t)cn;
      cand[nc++] = k;
    }
    f_closedir(&d);                                      /* healed AFTER the scan: no rename mid-iteration */
  }
  int restored = 0;
  for (int i = 0; i < nc; i++) {
    XhResult r = xh_heal_cand(dir, cand[i], candn[i], scratch, cap, can_edit);
    if (r == XH_RESTORED) restored++;
    else if (r == XH_RO_TMP && n_ro) (*n_ro)++;
  }
  return restored;
}

/* #389 review: delete a ledger -- its stale .tmp FIRST, so a later heal can never resurrect it. */
FRESULT xh_unlink_ledger(const char* path) {
  char tmp[GBSC_PATH_MAX + 8];
  size_t n = strlen(path);
  if (n + 5 > sizeof tmp) return FR_INVALID_NAME;
  memcpy(tmp, path, n);
  memcpy(tmp + n, ".tmp", 5);
  FRESULT tr = f_unlink(tmp);
  if (tr != FR_OK && tr != FR_NO_FILE) return tr;
  return f_unlink(path);
}

/* #394: a BAD <path>.tmp is moved to <path>.tmp.bad (an older .tmp.bad is replaced) before the fresh ledger is
 * started -- the same set-aside the primary-corruption path does -- so a salvageable torn write is kept, not
 * silently overwritten. Not FR_OK = the rename failed (the bytes are still at .tmp): the caller refuses; FR_EXIST =
 * the .tmp.bad is still there (undeletable / a non-empty directory) -- the only case the caller may NAME it. */
static FRESULT xh_set_aside_tmp(const char* path) {
  char tmp[GBSC_PATH_MAX + 8], bad[GBSC_PATH_MAX + 12];
  size_t n = strlen(path);
  if (n + 9 > sizeof bad) return FR_INVALID_NAME;
  memcpy(tmp, path, n); memcpy(tmp + n, ".tmp", 5);
  memcpy(bad, path, n); memcpy(bad + n, ".tmp.bad", 9);
  if (f_stat(bad, 0) == FR_OK)   /* #416(a): the replace is deliberate, but never silent */
    log_line("xfer_heal: %s: an older .tmp.bad salvage exists and is being replaced by this one", path);
  (void)f_unlink(bad);                                   /* an older set-aside: replaced (FR_NO_FILE is the normal case) */
  FRESULT rr = f_rename(tmp, bad);
  log_line("xfer_heal: %s bad .tmp set aside as .tmp.bad (%s)", path, rr == FR_OK ? "OK" : "FAILED");
  return rr;
}

/* #389 review D4: the writers' "ledger read said absent" branch. XH_NONE -> a fresh ledger in buf; XH_RESTORED
 * -> the healed ledger read back into buf; XH_BAD_TMP -> a fresh ledger too (a bad .tmp holds no verified bytes,
 * so the caller's next verified write replaces it; refusing would lock the mon's transfers forever after a
 * torn FIRST write); anything else (read-only .tmp, card fault, a restored file that does not parse) -> refuse. */
bool xh_absent_resolve(const char* dir, const char* path, uint64_t key, uint8_t* buf, uint32_t cap,
                       bool can_edit, uint32_t* len) {
  return xh_absent_resolve_ex(dir, path, key, buf, cap, can_edit, len, 0);
}

bool xh_absent_resolve_ex(const char* dir, const char* path, uint64_t key, uint8_t* buf, uint32_t cap,
                          bool can_edit, uint32_t* len, bool* stuck) {
  if (stuck) *stuck = false;
  if (!path || !buf || !len || cap < GBSC_FILE_MAX) return false;
  /* B547: dir == NULL heals `path` itself (a chunk file under more/); a dir heals <dir>/<key>.pds as before. */
  XhResult hr = dir ? xh_heal_key(dir, key, buf, cap, can_edit) : xh_heal_path(path, key, buf, cap, can_edit);
  /* SF_ERR_OPEN is ANY failed f_open, not "absent": a present primary the caller could not open is refused,
   * never replaced by a fresh ledger (re-verify-za2b F1; the loss predates za2). */
  if (hr == XH_NONE) { FRESULT ps = f_stat(path, 0); if (ps != FR_NO_FILE && ps != FR_NO_PATH) return false; }
  /* An unparseable .tmp is torn scratch from a pull mid-write (savefile only keeps a byte-compared .tmp past
   * the write itself); the caller's next verified write replaces it. */
  if (hr == XH_BAD_TMP) {   /* #394: keep the bad bytes, refuse if they cannot be moved */
    FRESULT sr = xh_set_aside_tmp(path);
    if (sr != FR_OK) { if (stuck) *stuck = (sr == FR_EXIST); return false; }   /* #416(b): only a .tmp.bad that is THERE is named */
  }
  if (hr == XH_NONE || hr == XH_BAD_TMP) { *len = (uint32_t)gbsc_init(buf, key); return true; }
  if (hr == XH_RESTORED) {
    log_line("xfer_heal: %s healed from its .tmp mid-session", path);
    if (sf_read_full(path, buf, cap, len) == SF_OK && gbsc_count(buf, *len) >= 0 &&
        gbsc_file_key(buf, *len) == key) return true;
  }
  return false;
}

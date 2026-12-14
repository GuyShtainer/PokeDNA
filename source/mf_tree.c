// SPDX-License-Identifier: GPL-3.0-or-later
/* mf_tree.c -- B518-A: the other-saves tree walk + labels (pure C, see mf_tree.h). */
#pragma GCC optimize ("Os")
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "ff.h"
#include "mf_tree.h"

#define T_MIN_SIZE   0x1C000u     /* 28 sectors: a Gen-3 save (a Game Boy battery file is 32 KB, never listed) */
#define T_SIG        0x08012025u  /* G3_SIGNATURE, source/gen3_save.h:27 (restated: that header is not pure) */
#define T_SIG_OFF    0xFF8u       /* G3_OFF_SIGNATURE, gen3_save.h:25, inside a 4,096 B sector */
#define T_SECT       4096u
#define T_STEP_READS 16
#define T_CMP        (MFT_PATH + 8u)   /* the ci compare bound: every path is shorter than MFT_PATH */
#define T_TORII      "/torii/saves"
#define T_SAVER      "/SAVER"
#define T_LCAP       24u          /* the sort label */
#define T_DCAP       14u          /* the duplicate label */

static char t_lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool t_ci_eq(const char* a, const char* b) {
  if (!a || !b) return false;
  for (unsigned i = 0; i < T_CMP; i++) {
    if (t_lc(a[i]) != t_lc(b[i])) return false;
    if (!a[i]) return true;
  }
  return false;
}

/* Does s[0..n) end with suf (ci)? */
static bool t_ends(const char* s, unsigned n, const char* suf) {
  unsigned m = (unsigned)strlen(suf);
  if (n < m) return false;
  for (unsigned i = 0; i < m; i++) if (t_lc(s[n - m + i]) != t_lc(suf[i])) return false;
  return true;
}

/* Does s[0..n) start with pre (ci)? */
static bool t_starts(const char* s, unsigned n, const char* pre) {
  unsigned m = (unsigned)strlen(pre);
  if (n < m) return false;
  for (unsigned i = 0; i < m; i++) if (t_lc(s[i]) != t_lc(pre[i])) return false;
  return true;
}

/* ---- public small helpers ------------------------------------------------------------------------------------ */

const char* mft_path(const MftList* L, int i) {
  if (!L || i < 0 || i >= (int)L->n || i >= MFT_MAX) return NULL;
  return L->pool + L->off[i];
}

/* The folder of the open save: "/a/b/x.sav" -> "/a/b", "/x.sav" -> "/", "" -> "/". */
void mft_dirname(const char* open_path, char* out, unsigned cap) {
  const char* p = open_path ? open_path : "";
  int last = -1;
  unsigned n = 0;
  if (!out || cap < 2u) return;
  while (p[n] && n < cap - 1u) { if (p[n] == '/') last = (int)n; n++; }
  if (last <= 0) { out[0] = '/'; out[1] = 0; return; }
  for (int i = 0; i < last; i++) out[i] = p[i];
  out[last] = 0;
}

/* ---- labels -------------------------------------------------------------------------------------------------- */

typedef struct { const char* g; unsigned glen; const char* sl; unsigned sllen; } TLabel;

/* The folder-name part of a Torii path: ".../<folder>/<stem>.sav" -> g = folder minus a ROM extension, sl = stem. */
static bool t_torii_parts(const char* path, unsigned n, TLabel* t) {
  unsigned last = n, prev = n;
  for (unsigned i = 0; i < n; i++) if (path[i] == '/') { prev = last; last = i; }
  if (last >= n || prev >= n || prev < 12u) return false;       /* the '/' after "/torii/saves" is byte 12: the folder starts after it */
  t->sl = path + last + 1u;
  t->sllen = n - last - 1u;
  if (t_ends(t->sl, t->sllen, ".sav")) t->sllen -= 4u;
  t->g = path + prev + 1u;
  t->glen = last - prev - 1u;
  if (t_ends(t->g, t->glen, ".gba") || t_ends(t->g, t->glen, ".agb") || t_ends(t->g, t->glen, ".bin")) t->glen -= 4u;
  return true;
}

/* Anything else: "<game>.sav" or "<game>.<slot>.sav" (split at the last '.' only when the tail starts with a letter). */
static void t_plain_parts(const char* path, unsigned n, TLabel* t) {
  unsigned last = 0;
  bool slash = false;
  for (unsigned i = 0; i < n; i++) if (path[i] == '/') { last = i; slash = true; }
  const char* nm = path + (slash ? last + 1u : 0u);
  unsigned len = n - (slash ? last + 1u : 0u);
  if (t_ends(nm, len, ".sav")) len -= 4u;
  t->g = nm; t->glen = len; t->sl = nm; t->sllen = 0;
  for (unsigned i = len; i > 1u; i--) {
    if (nm[i - 1u] != '.') continue;
    char c = t_lc(nm[i]);
    if (i < len && c >= 'a' && c <= 'z') { t->glen = i - 1u; t->sl = nm + i; t->sllen = len - i; }
    break;
  }
}

/* Drop the leading "Pokemon - " style words, cut at the first " (" or " [", drop a trailing " Version", trim. */
static void t_clean(const char** s, unsigned* np) {
  static const char* const k_pre[4] = { "Pokemon - ", "Pok\xC3\xA9mon - ", "Pokemon ", "Pok\xC3\xA9mon " };
  const char* p = *s;
  unsigned n = *np, i;
  for (i = 0; i < 4u; i++) {
    if (t_starts(p, n, k_pre[i])) { unsigned m = (unsigned)strlen(k_pre[i]); p += m; n -= m; break; }
  }
  for (i = 0; i + 1u < n; i++) if (p[i] == ' ' && (p[i + 1u] == '(' || p[i + 1u] == '[')) { n = i; break; }
  while (n && p[n - 1u] == ' ') n--;
  if (n > 8u && t_ends(p, n, " Version")) n -= 8u;
  while (n && p[n - 1u] == ' ') n--;
  if (n == 0u) return;                       /* nothing left: keep the raw name */
  *s = p; *np = n;
}

/* Copy up to maxc display characters (one per UTF-8 sequence; a byte >= 0x80 or a control byte prints '?'). */
static unsigned t_emit(char* out, unsigned pos, const char* s, unsigned n, unsigned maxc) {
  unsigned c = 0, i = 0;
  while (i < n && c < maxc) {
    unsigned char b = (unsigned char)s[i++];
    if (b >= 0x20u && b < 0x80u) {
      out[pos++] = (char)b;
    } else {
      out[pos++] = '?';
      while (i < n && ((unsigned char)s[i] & 0xC0u) == 0x80u) i++;
    }
    c++;
  }
  return pos;
}

void mft_label_path(const char* path, unsigned cap, char* out) {
  TLabel t;
  char sb[8];
  unsigned n, pos = 0, sn;
  if (!out) return;
  out[0] = 0;
  if (!path || cap == 0u) return;
  n = (unsigned)strlen(path);
  if (n >= MFT_PATH) n = MFT_PATH - 1u;
  if (!(t_starts(path, n, "/torii/saves/") && t_torii_parts(path, n, &t))) t_plain_parts(path, n, &t);
  t_clean(&t.g, &t.glen);
  sn = t_emit(sb, 0, t.sl, t.sllen, 6u);
  if (sn && cap <= sn + 1u) {                   /* no room for a game: the slot alone */
    pos = t_emit(out, 0, sb, sn, cap);
    out[pos] = 0;
    return;
  }
  pos = t_emit(out, 0, t.g, t.glen, sn ? cap - sn - 1u : cap);
  while (pos && out[pos - 1u] == ' ') pos--;
  if (sn) {
    if (pos) out[pos++] = ' ';
    for (unsigned i = 0; i < sn; i++) out[pos++] = sb[i];
  }
  out[pos] = 0;
}

void mft_label(const MftList* L, int i, unsigned cap, char* out) {
  const char* p = mft_path(L, i);
  char sfx[4];
  unsigned sl = 0;
  if (!out) return;
  if (!p) { out[0] = 0; return; }
  unsigned k = L->dup[i];
  if (k >= 2u && cap > 3u) {
    sfx[sl++] = ' ';
    if (k >= 10u) sfx[sl++] = (char)('0' + k / 10u);
    sfx[sl++] = (char)('0' + k % 10u);
    mft_label_path(p, cap - sl, out);
    unsigned n = (unsigned)strlen(out);
    for (unsigned j = 0; j < sl; j++) out[n + j] = sfx[j];
    out[n + sl] = 0;
    return;
  }
  mft_label_path(p, cap, out);
}

/* ---- the list ------------------------------------------------------------------------------------------------ */

static unsigned t_pool_used(const MftList* L) {
  if (!L->n) return 0u;
  return (unsigned)L->off[L->n - 1u] + (unsigned)strlen(L->pool + L->off[L->n - 1u]) + 1u;
}

static bool t_listed(const MftList* L, const char* p) {
  for (int i = 0; i < (int)L->n && i < MFT_MAX; i++) if (t_ci_eq(L->pool + L->off[i], p)) return true;
  return false;
}

/* Append p; a refused add (a 33rd entry, or no pool room) sets L->full. Exactly 32 entries is not full. */
static void t_add(MftList* L, const char* p) {
  unsigned used = t_pool_used(L), m = (unsigned)strlen(p) + 1u;
  if (L->n >= MFT_MAX || used + m > MFT_POOL) { L->full = 1; return; }
  memcpy(L->pool + used, p, m);
  L->off[L->n] = (uint16_t)used;
  L->dup[L->n] = 0;
  L->n++;
}

static int __attribute__((noinline)) t_cmp(const MftList* L, int a, int b) {
  char x[T_LCAP + 1u], y[T_LCAP + 1u];
  mft_label_path(L->pool + L->off[a], T_LCAP, x);
  mft_label_path(L->pool + L->off[b], T_LCAP, y);
  for (unsigned i = 0; i <= T_LCAP; i++) {
    char p = t_lc(x[i]), q = t_lc(y[i]);
    if (p != q) return (unsigned char)p < (unsigned char)q ? -1 : 1;
    if (!p) return 0;
  }
  return 0;
}

static void __attribute__((noinline)) t_sort(MftList* L) {
  for (int i = 1; i < (int)L->n && i < MFT_MAX; i++) {
    int j = i;
    while (j > 0 && t_cmp(L, j - 1, j) > 0) {
      uint16_t o = L->off[j]; L->off[j] = L->off[j - 1]; L->off[j - 1] = o;
      j--;
    }
  }
}

static bool __attribute__((noinline)) t_same14(const MftList* L, int a, int b) {
  char x[T_DCAP + 1u], y[T_DCAP + 1u];
  mft_label_path(L->pool + L->off[a], T_DCAP, x);
  mft_label_path(L->pool + L->off[b], T_DCAP, y);
  return t_ci_eq(x, y);
}

static void __attribute__((noinline)) t_dups(MftList* L) {
  for (int i = 1; i < (int)L->n && i < MFT_MAX; i++) {
    unsigned same = 0;
    for (int j = 0; j < i; j++) if (t_same14(L, j, i)) same++;
    L->dup[i] = same ? (uint8_t)(same + 1u) : 0u;
  }
}

static void __attribute__((noinline)) t_finish(MftList* L) {
  t_sort(L);
  t_dups(L);
  L->tick = (L->n >= MFT_MAX) ? 0xFFFFFFFFu : (uint32_t)((1u << L->n) - 1u);
  L->listed = 1;
}

/* ---- the walk ------------------------------------------------------------------------------------------------ */

static unsigned t_dlen(const MftWalk* w) { return (unsigned)strlen(w->dir); }

/* Would "/name" appended to w->dir stay inside MFT_PATH? */
static bool t_fits(const MftWalk* w, unsigned nlen) {
  unsigned d = t_dlen(w);
  unsigned sep = (d == 1u && w->dir[0] == '/') ? 0u : 1u;
  return d + sep + nlen < MFT_PATH;
}

static void t_join(MftWalk* w, const char* nm) {      /* after t_fits */
  unsigned d = t_dlen(w);
  if (!(d == 1u && w->dir[0] == '/')) w->dir[d++] = '/';
  unsigned m = (unsigned)strlen(nm);
  memcpy(w->dir + d, nm, m + 1u);
}

static void t_close_all(MftWalk* w) {
  while (w->depth > 0u) {
    /* (void): a close has no recovery; with FF_FS_LOCK 0 it only drops the object's volume link. */
    (void)f_closedir(&w->d[w->depth - 1u]);
    w->depth--;
  }
}

static void t_end_root(MftWalk* w) { t_close_all(w); w->root++; }

static void t_pop(MftWalk* w) {
  (void)f_closedir(&w->d[w->depth - 1u]);      /* (void): see t_close_all */
  w->depth--;
  if (w->depth == 0u) { w->root++; return; }
  unsigned d = t_dlen(w);
  while (d > 1u && w->dir[d - 1u] != '/') d--;
  w->dir[d > 1u ? d - 1u : 1u] = 0;
}

/* Is s the folder p (lower case) or somewhere under it? */
static bool t_ci_pre(const char* s, const char* p) {
  while (*p) { if (t_lc(*s++) != *p++) return false; }
  return *s == 0 || *s == '/';
}

static void t_start_root(MftWalk* w) {
  w->reads = 0; w->folders = 0;
  if (w->root == 0u) {
    mft_dirname(w->open_path, w->dir, MFT_PATH);
    /* never the Torii backups or trash, even when the open save sits there */
    if (t_ci_pre(w->dir, "/torii/backups") || t_ci_pre(w->dir, "/torii/trash")) { w->root++; return; }
  } else { const char* r = (w->root == 1u) ? T_SAVER : T_TORII; memcpy(w->dir, r, strlen(r) + 1u); }
  if (f_opendir(&w->d[0], w->dir) == FR_OK) w->depth = 1u;
  else w->root++;                                /* a missing root is normal: next root */
}

/* Signature u32 at 0xFF8 of the 4,096 B sector at byte offset `base`. */
static bool t_sig_at(FIL* f, FSIZE_t base) {
  uint8_t b[4];
  UINT br = 0;
  FSIZE_t at = base + T_SIG_OFF;
  if (f_lseek(f, at) != FR_OK || f_tell(f) != at) return false;
  if (f_read(f, b, 4, &br) != FR_OK || br != 4u) return false;
  return ((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24)) == T_SIG;
}

/* w->dir holds the candidate's full path: signature at sector 0 or sector 14 (read only, closed in this call). */
static bool __attribute__((noinline)) t_has_sig(MftWalk* w) {
  bool ok;
  if (f_open(&w->f, w->dir, FA_READ) != FR_OK) return false;
  ok = t_sig_at(&w->f, 0) || t_sig_at(&w->f, 14u * T_SECT);
  if (f_close(&w->f) != FR_OK) ok = false;
  return ok;
}

static bool t_file_ok(const MftWalk* w) {
  const char* nm = w->fi.fname;
  unsigned n = (unsigned)strlen(nm);
  if (w->fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) return false;
  if (nm[0] == '.' || w->fi.fsize < T_MIN_SIZE) return false;
  return n >= 5u && t_ends(nm, n, ".sav");
}

static void __attribute__((noinline)) t_candidate(MftWalk* w, MftList* L) {
  unsigned nlen = (unsigned)strlen(w->fi.fname), old = t_dlen(w);
  if (!t_fits(w, nlen)) { if (L->too_long < 255u) L->too_long++; return; }
  t_join(w, w->fi.fname);
  if (!t_ci_eq(w->dir, w->open_path) && !t_listed(L, w->dir) && t_has_sig(w)) t_add(L, w->dir);
  w->dir[old] = 0;
}

static bool t_folder_ok(const MftWalk* w) {
  const char* nm = w->fi.fname;
  unsigned n = (unsigned)strlen(nm);
  if (w->fi.fattrib & (AM_HID | AM_SYS)) return false;
  if (nm[0] == '.') return false;
  return !(t_ends(nm, n, ".gb") || t_ends(nm, n, ".gbc"));
}

/* R1 only: descend into the entry in w->fi. Returns true when a DIR was pushed. */
static bool __attribute__((noinline)) t_push(MftWalk* w, MftList* L) {
  unsigned nlen = (unsigned)strlen(w->fi.fname), old = t_dlen(w);
  if (w->root != 2u || !t_folder_ok(w)) return false;
  if (w->depth >= MFT_DEPTH) { L->full = 1; return false; }              /* a cap hit is shown, never silent */
  if (!t_fits(w, nlen)) { if (L->too_long < 255u) L->too_long++; return false; }
  if (w->folders >= MFT_FOLDERS) { L->full = 1; t_end_root(w); return true; }
  w->folders++;
  t_join(w, w->fi.fname);
  if (f_opendir(&w->d[w->depth], w->dir) != FR_OK) { w->dir[old] = 0; return false; }   /* skip this folder only */
  w->depth++;
  return true;
}

static int __attribute__((noinline)) t_scan(MftWalk* w, MftList* L) {
  unsigned cap = (w->root == 2u) ? MFT_READS : MFT_FLAT_READS;
  for (int g = 0; g < T_STEP_READS; g++) {
    if (f_readdir(&w->d[w->depth - 1u], &w->fi) != FR_OK || !w->fi.fname[0]) { t_pop(w); return MFT_MORE; }
    if (++w->reads > cap) { L->full = 1; t_end_root(w); return MFT_MORE; }
    if (L->full) continue;                       /* the list is full: the walk goes on, counting nothing */
    if (w->fi.fattrib & AM_DIR) { if (t_push(w, L)) return MFT_MORE; }
    else if (t_file_ok(w)) { t_candidate(w, L); return MFT_MORE; }
  }
  return MFT_MORE;
}

void mft_begin(MftWalk* w, MftList* L, const char* open_path) {
  if (L) memset(L, 0, sizeof *L);
  if (!w) return;
  memset(w, 0, sizeof *w);
  w->open_path = open_path ? open_path : "";
}

void mft_abort(MftWalk* w) {
  if (!w) return;
  t_close_all(w);
  w->root = 3u;
  w->pad[0] = 1u;                                /* aborted: mft_step never publishes a list */
}

int mft_step(MftWalk* w, MftList* L) {
  if (!w || !L || w->pad[0] || L->listed) return MFT_DONE;
  if (w->root >= 3u) { t_finish(L); return MFT_DONE; }
  if (w->depth == 0u) { t_start_root(w); return MFT_MORE; }
  return t_scan(w, L);
}

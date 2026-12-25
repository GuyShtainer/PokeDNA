#include "savefile.h"

#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "log.h"
#include "sys.h"   /* EWRAM_BSS */
#include "savefile_int.h"

/* Shared compare/copy chunk in EWRAM (.bss), never on the IWRAM stack. */
/* 1 KiB, not 2: EWRAM is genuinely full since the map feature landed, and this only
 * affects copy/compare throughput on a 128 KiB file. Must stay >= 512 and 4-byte aligned
 * so copy_file keeps hitting disk_write's DIRECT path instead of the bounce buffer.
 * (BACKLOG #84a S1, 2026-09-10: halved 2048 -> 1024 to help fund moving files_equal's/
 * copy_file's FIL handles off the IWRAM stack; still well above the 512-B DIRECT floor.) */
uint8_t EWRAM_BSS __attribute__((aligned(4))) s_cmp[1024];   /* review #84a P2: diskio_write.c's DIRECT path needs 4-byte alignment; enforce it, do not rely on GCC's size heuristic */
_Static_assert(sizeof(s_cmp) >= SF_STREAM_CHUNK_MAX, "s_cmp shrank below SF_STREAM_CHUNK_MAX");

/* BACKLOG #84a S1: files_equal and copy_file each kept TWO FatFs FIL structs
 * (sizeof(FIL) ~= 600 with FF_FS_TINY 0) on the IWRAM stack -- 1,232 B / 1,224 B frames
 * on the write path's deepest chain (sf_backup -> copy_file -> files_equal). Both
 * functions are static (file-local, only called from this file) and every caller in
 * this file (sf_backup, sf_backup_rolling, sf_copy) calls copy_file() to completion
 * -- it returns -- before calling files_equal(): never nested, never concurrent, no
 * recursion. So one static EWRAM pair can be shared; s_fil_busy is a latch that
 * REFUSES (never silently aliases two unrelated file handles) if that reasoning is
 * ever violated -- kept unconditional (not #ifndef NDEBUG) because these release
 * builds compile with -DNDEBUG. */
FIL EWRAM_BSS s_fil[2];
bool s_fil_busy = false;
uint8_t EWRAM_BSS __attribute__((aligned(4))) s_bufb[1024];   /* see the note on s_cmp; files_equal and save_place.c */

const char* sf_status_str(SfStatus s) {
  switch (s) {
    case SF_OK:         return "OK";
    case SF_ERR_OPEN:   return "open failed";
    case SF_ERR_READ:   return "read error";
    case SF_ERR_WRITE:  return "write error";
    case SF_ERR_SIZE:   return "bad size";
    case SF_ERR_VERIFY: return "verify mismatch";
    case SF_ERR_BACKUP: return "backup failed";
    case SF_ERR_PARSE:  return "parse/validate failed";
    case SF_ERR_RENAME: return "rename failed";
    case SF_ERR_LAYOUT: return "layout error";
    case SF_ERR_CANCEL: return "cancelled";
    case SF_ERR_SPACE:  return "no space";
    case SF_ERR_FRAG:   return "too fragmented";
    case SF_ERR_UNVERIFIED: return "not verified";
    case SF_ERR_ALIAS:  return SF_ALIAS_STR;
    case SF_ERR_TORN:   return "write cut short";
    default:            return "?";
  }
}

SfStatus sf_read_full(const char* path, uint8_t* buf, uint32_t cap,
                      uint32_t* out_size) {
  FIL f;
  if (f_open(&f, path, FA_READ) != FR_OK) return SF_ERR_OPEN;
  UINT br = 0;
  FRESULT fr = f_read(&f, buf, cap, &br);
  f_close(&f);
  if (fr != FR_OK) return SF_ERR_READ;
  if (out_size) *out_size = (uint32_t)br;
  return SF_OK;
}

/* Compare two open files byte-for-byte using the shared compare buffer. */
static SfStatus files_equal(const char* a, const char* b, bool* equal) {
  *equal = false;
  SF_FIL_ACQUIRE("files_equal");
  FIL* fa = &s_fil[0];
  FIL* fb = &s_fil[1];
  if (f_open(fa, a, FA_READ) != FR_OK) { SF_FIL_RELEASE(); return SF_ERR_OPEN; }
  if (f_open(fb, b, FA_READ) != FR_OK) { f_close(fa); SF_FIL_RELEASE(); return SF_ERR_OPEN; }

  SfStatus st = SF_OK;
  bool same = true;
  if (f_size(fa) != f_size(fb)) same = false;

  while (same) {
    UINT ra = 0, rb = 0;
    if (f_read(fa, s_cmp, sizeof(s_cmp), &ra) != FR_OK) { st = SF_ERR_READ; break; }
    if (f_read(fb, s_bufb, sizeof(s_bufb), &rb) != FR_OK)   { st = SF_ERR_READ; break; }
    if (ra != rb) { same = false; break; }
    if (ra == 0) break; /* both EOF */
    if (memcmp(s_cmp, s_bufb, ra) != 0) { same = false; break; }
  }
  f_close(fa);
  f_close(fb);
  SF_FIL_RELEASE();
  if (st != SF_OK) return st;
  *equal = same;
  return SF_OK;
}

/* Copy src -> dst in 1 KiB chunks. */
static SfStatus copy_file(const char* src, const char* dst, bool* dst_opened) {
  if (dst_opened) *dst_opened = false;       /* P8 4430: true once dst exists on the card (so a failure may leave a partial one) */
  SF_FIL_ACQUIRE("copy_file");
  FIL* fs = &s_fil[0];
  FIL* fd = &s_fil[1];
  if (f_open(fs, src, FA_READ) != FR_OK) { SF_FIL_RELEASE(); return SF_ERR_OPEN; }
  if (f_open(fd, dst, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
    f_close(fs);
    SF_FIL_RELEASE();
    return SF_ERR_OPEN;
  }
  if (dst_opened) *dst_opened = true;
  SfStatus st = SF_OK;
  for (;;) {
    UINT br = 0, bw = 0;
    if (f_read(fs, s_cmp, sizeof(s_cmp), &br) != FR_OK) { st = SF_ERR_READ; break; }
    if (br == 0) break;
    if (f_write(fd, s_cmp, br, &bw) != FR_OK || bw != br) { st = SF_ERR_WRITE; break; }
  }
  f_close(fs);
  if (f_close(fd) != FR_OK && st == SF_OK) st = SF_ERR_WRITE;
  SF_FIL_RELEASE();
  return st;
}

static bool file_exists(const char* path) {
  FILINFO fno;
  return f_stat(path, &fno) == FR_OK;
}

/* P8 4430: what a backup slot holds, WITHOUT mistaking a read glitch for "free". file_exists() maps ANY f_stat
 * error to "absent", so a glitch picked an occupied slot and the copy then truncated a good backup. */
typedef enum { SLOT_ABSENT, SLOT_EMPTY, SLOT_PRESENT, SLOT_IOERR } SlotState;
__attribute__((noinline))
static SlotState slot_state(const char* path) {
  FILINFO fno;
  FRESULT fr = f_stat(path, &fno);
  if (fr == FR_NO_FILE || fr == FR_NO_PATH) return SLOT_ABSENT;
  if (fr != FR_OK) return SLOT_IOERR;
  return fno.fsize == 0 && !(fno.fattrib & AM_DIR) ? SLOT_EMPTY : SLOT_PRESENT;   /* D5: a 0-byte backup is a free slot */
}

/* THE STACK RULE FOR THIS FILE. FatFs' FIL carries a 512-byte sector buffer (~560 bytes)
 * and FILINFO an LFN name buffer (~290, FF_LFN_BUF=255), on a 12,624-byte IWRAM stack --
 * d95202f is what one careless frame there costs. So sf_write_verified keeps NOTHING big
 * of its own (just the 272-byte scratch path) and each step -- write, compare, read-back --
 * borrows its buffer in a SIBLING frame that is gone before the next one starts. Measured
 * with -fstack-usage (-Os, thumb; Makefile savefile.o): sf_write_verified's own frame fell 904 -> 296, and the
 * deepest nesting on the write path is now 296 + 624 (file_matches) = 920 bytes against
 * the old 904 -- sixteen bytes, for three steps that are each read back. */

/* Write buf(len) to `path`, creating/truncating it. Own frame (see above). */
__attribute__((noinline))
static SfStatus write_all(const char* path, const uint8_t* buf, uint32_t len) {
  FIL f;
  if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return SF_ERR_OPEN;
  UINT bw = 0;
  FRESULT fr = f_write(&f, buf, len, &bw);
  FRESULT fc = f_close(&f);
  if (fr != FR_OK || bw != len || fc != FR_OK) return SF_ERR_WRITE;
  return SF_OK;
}

/* Does the file at `path` hold exactly buf(len), as read back off the CARD?
 *
 * The verified-write's byte-compare, lifted out so the write and the after-the-fact
 * "where did my bytes end up" query cannot drift apart -- and so its FIL lives in its own
 * frame instead of sf_write_verified's. */
/* P8 4460: three answers, not two. A read that FAILED is not "the bytes are not there": a persistent write failure
 * keeps FatFs' dirty window unflushable, every later move_window fails, and a two-way answer turned that into a
 * false "Card kept neither copy". MISMATCH is only ever said about bytes that were really read (or a name the
 * directory really does not have). */
typedef enum { FILE_MATCH, FILE_MISMATCH, FILE_IOERR } FileMatch;

__attribute__((noinline))
static FileMatch file_matches(const char* path, const uint8_t* buf, uint32_t len) {
  FIL f;
  FRESULT fo = f_open(&f, path, FA_READ);
  if (fo == FR_NO_FILE || fo == FR_NO_PATH) return FILE_MISMATCH;     /* the directory answered: not there */
  if (fo != FR_OK) return FILE_IOERR;
  if (f_size(&f) != (FSIZE_t)len) { f_close(&f); return FILE_MISMATCH; }
  uint32_t off = 0;
  FileMatch r = FILE_MATCH;
  while (off < len) {
    UINT br = 0;
    uint32_t want = len - off;
    if (want > sizeof(s_cmp)) want = sizeof(s_cmp);
    if (f_read(&f, s_cmp, want, &br) != FR_OK || br != want) { r = FILE_IOERR; break; }
    if (memcmp(s_cmp, buf + off, br) != 0) { r = FILE_MISMATCH; break; }
    off += br;
  }
  f_close(&f);
  return r;
}

/* ---- sf_alias_heal (P8 4330) ---------------------------------------------------------------
 * See savefile.h. Three kinds of pass over the victim's folder, each a SIBLING frame with its own
 * DIR + FILINFO (never the s_fil pool, so no SF_FIL_ACQUIRE clash): 0 = victim's start cluster,
 * 1 = how many entries own it (and is the keeper among them), 2 = hand back the next entry to remove.
 * Removal is done by the caller (f_unlink_keep_chain) and the pass re-run, at most SF_HEAL_MAX times:
 * every removal deletes one group member, so the loop makes progress and the bound is a hard cap. */
#define SF_HEAL_MAX 8
#define SF_HEAL_SEEN 4
static uint32_t EWRAM_BSS s_heal_runs;                  /* P8 B461: heals that COMPLETED (removed a name) this session; past 2*SF_HEAL_MAX the card is cross-linking too often to keep fixing */
static uint32_t EWRAM_BSS s_heal_seen[SF_HEAL_SEEN];   /* D7: 32-bit FNV-1a of (victim, keeper) for each repair that COMPLETED, newest first (0 = empty slot). A hash
                                                        * collision can only refuse a write (safe side); a pair is one (file, operation), so a repaired .bak never
                                                        * locks out the save's own repair. */

typedef struct { DWORD vc; int n; bool kfound; bool orphan; } HealInfo;

static char lc_ascii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static bool name_eq(const char* a, const char* b) {
  while (*a && *b) { if (lc_ascii(*a) != lc_ascii(*b)) return false; a++; b++; }
  return *a == 0 && *b == 0;
}
/* The D7 key of one repair: FNV-1a over victim, a separator, keeper, as 32 bits (never 0). */
static uint32_t heal_key(const char* victim, const char* keeper) {
  uint32_t h = 2166136261u;
  while (*victim) { h ^= (uint8_t)lc_ascii(*victim++); h *= 16777619u; }
  h ^= '|'; h *= 16777619u;
  while (*keeper) { h ^= (uint8_t)lc_ascii(*keeper++); h *= 16777619u; }
  return h ? h : 1u;
}
static bool heal_seen(uint32_t k) { int i; for (i = 0; i < SF_HEAL_SEEN; i++) if (s_heal_seen[i] == k) return true; return false; }
static void heal_note(uint32_t k) { int i; for (i = SF_HEAL_SEEN - 1; i > 0; i--) s_heal_seen[i] = s_heal_seen[i - 1]; s_heal_seen[0] = k; }

/* Index of the last '/' in `path`, or -1. */
static int last_slash(const char* path) {
  int i, at = -1;
  for (i = 0; path[i]; i++) if (path[i] == '/') at = i;
  return at;
}

/* One directory pass. `p` holds the folder path (length dlen) with room for "/name"; pass 2 leaves the full
 * path of the entry to remove in p. Returns -1 read error, 0 finished (pass 0/1 fill *hi), 1 = remove p. */
__attribute__((noinline))
static int heal_pass(char* p, unsigned dlen, const char* vbase, const char* kbase, int pass, HealInfo* hi) {
  DIR d;
  FILINFO fi;
  DWORD sc = 0;
  bool kept = false;
  int rc = 0;
  if (f_opendir(&d, p) != FR_OK) return -1;
  if (pass == 1) { hi->n = 0; hi->kfound = false; }
  for (;;) {
    if (f_readdir_sclust(&d, &fi, &sc) != FR_OK) { rc = -1; break; }
    if (!fi.fname[0]) break;
    if (fi.fattrib & AM_DIR) continue;
    if (pass == 0) { if (name_eq(fi.fname, vbase)) { hi->vc = sc; break; } continue; }
    if (sc == 0 || sc != hi->vc) continue;
    if (pass == 1) { hi->n++; if (kbase && name_eq(fi.fname, kbase)) hi->kfound = true; continue; }
    {
      bool isv = name_eq(fi.fname, vbase), isk = kbase && name_eq(fi.fname, kbase);
      if (hi->kfound ? isk : (!isv && !kept)) { kept = true; continue; }   /* the one name that stays */
      if (hi->orphan && !strchr(fi.fname, '~')) continue;                  /* orphan mode: only a leftover generated 8.3 alias goes */
      if (dlen + 1 + strlen(fi.fname) + 1 > SF_PATH_MAX) { rc = -1; break; }
      if (p[dlen - 1] != '/') p[dlen++] = '/';
      strcpy(p + dlen, fi.fname);
      rc = 1;
      break;
    }
  }
  (void)f_closedir(&d);
  return rc;
}

void sf_alias_heal_session_reset(void) { int i; s_heal_runs = 0; for (i = 0; i < SF_HEAL_SEEN; i++) s_heal_seen[i] = 0; }
void sf_alias_heal_runs_set(uint32_t n) { s_heal_runs = n; }

__attribute__((noinline))
SfStatus sf_alias_heal(const char* victim, const char* keeper) {
  char p[SF_PATH_MAX];
  HealInfo hi;
  int dl, kdl, rounds, r;
  unsigned dlen;
  uint32_t hk;
  const char* kbase = NULL;
  bool orphan = false;
  int removed = 0;
  FRESULT fv;
  if (!victim || !keeper) return SF_ERR_LAYOUT;
  hk = heal_key(victim, keeper);                           /* the ORIGINAL pair: orphan mode swaps `victim` below */
  fv = f_stat(victim, 0);
  if (fv != FR_OK && fv != FR_NO_FILE && fv != FR_NO_PATH) return SF_ERR_OPEN;   /* a read refusal is not "absent": the caller would free a chain another name owns */
  if (fv != FR_OK) {
    /* The victim name is gone. A power cut inside dir_remove (LFN entries first, the 8.3 entry last) can leave its
     * generated 8.3 alias ("BOX07~1.TMP") orphaned on the keeper's chain, where no later lookup would ever find
     * it. So look at the keeper's twins instead, and remove only a '~' alias. */
    FRESULT fk = f_stat(keeper, 0);
    if (fk == FR_NO_FILE || fk == FR_NO_PATH) return SF_OK;
    if (fk != FR_OK) return SF_ERR_OPEN;
    victim = keeper;
    orphan = true;
  }
  dl = last_slash(victim);
  if (dl < 0 || (unsigned)dl >= sizeof p - 1) return SF_OK;
  dlen = dl ? (unsigned)dl : 1u;                           /* "/x" lives in the root folder "/" */
  memcpy(p, victim, dlen); p[dlen] = 0;
  kdl = last_slash(keeper);
  if (kdl == dl && strncmp(victim, keeper, (size_t)dl) == 0) kbase = keeper + kdl + 1;   /* keeper in the same folder */
  if (orphan && !kbase) return SF_OK;
  if (!orphan && kbase && name_eq(kbase, victim + dl + 1)) kbase = NULL;   /* heal(x, x): x is about to be freed, so a TWIN of x is the one that stays */
  hi.vc = 0; hi.n = 0; hi.kfound = false; hi.orphan = orphan;
  if (heal_pass(p, dlen, victim + dl + 1, NULL, 0, &hi) < 0) return SF_ERR_OPEN;
  if (hi.vc == 0) return SF_OK;                            /* an empty file owns no cluster */
  if (heal_pass(p, dlen, victim + dl + 1, kbase, 1, &hi) < 0) return SF_ERR_OPEN;
  if (hi.n < 2) return SF_OK;                              /* no twin */
  if (s_heal_runs >= 2u * SF_HEAL_MAX) {                  /* B461: the FIFO of 4 forgets old pairs, so a card that loops through more pairs would heal forever */
    log_line("write: %s: too many repairs this session - refusing the write", keeper);
    return SF_ERR_ALIAS;
  }
  if (heal_seen(hk)) {                                     /* D7 (fix once, then refuse): a repair of this very (name, keeper) already COMPLETED this session */
    log_line("write: %s has a second name AGAIN - refusing the write", keeper);
    return SF_ERR_ALIAS;
  }
  for (rounds = 0; rounds < SF_HEAL_MAX; rounds++) {
    r = heal_pass(p, dlen, victim + dl + 1, kbase, 2, &hi);
    if (r < 0) return SF_ERR_OPEN;
    if (r == 0) break;
    if (f_unlink_keep_chain(p) != FR_OK) { log_line("write: could not remove the second name %s", p); return SF_ERR_OPEN; }
    log_line("write: %s was a second name for %s (torn rename); name removed, data kept", p, keeper);
    removed++;
    p[dlen] = 0;                                           /* back to the folder path for the next pass */
  }
  if (removed) { heal_note(hk); s_heal_runs++; }                              /* D7 counts a COMPLETED repair only: a card hiccup (SF_ERR_OPEN) before this line arms nothing */
  return SF_OK;
}

__attribute__((noinline))
SfStatus sf_alias_twin(const char* path) {
  char p[SF_PATH_MAX];
  HealInfo hi = {0};
  int dl = path ? last_slash(path) : -1;
  if (dl < 0 || (unsigned)dl >= sizeof p - 1) return SF_OK;
  unsigned dlen = dl ? (unsigned)dl : 1u;
  memcpy(p, path, dlen); p[dlen] = 0;
  if (heal_pass(p, dlen, path + dl + 1, NULL, 0, &hi) < 0) return SF_ERR_OPEN;
  if (hi.vc == 0) return SF_OK;
  if (heal_pass(p, dlen, path + dl + 1, NULL, 1, &hi) < 0) return SF_ERR_OPEN;
  return hi.n < 2 ? SF_OK : SF_ERR_ALIAS;
}

/* Size of `path` per the card, or -1 if it cannot be read. Own frame, same reason. */
__attribute__((noinline))
static long file_size_on_card(const char* path) {
  FILINFO fno;
  if (f_stat(path, &fno) != FR_OK) return -1;
  return (long)fno.fsize;
}

/* Did the "<x>.tmp -> <x>" swap actually reach the CARD?
 *
 * f_rename returning FR_OK is not evidence. An EZ-Flash write has no retry and no
 * read-back (flashcartio_write_sector hands back _EZFO_writeSectors' verdict and nothing
 * ever re-reads it), so a card, a dying contact, or a bad SD copy that ACKs a sector it
 * never stores is invisible to every layer above it -- the same lesson the log learned in
 * 94d9f0c. Every step before the rename was already read back byte-for-byte; the rename
 * was the one still taken on trust, and tests/host_savefat_test.c's sweep found the exact
 * two-write-wide window where it costs the user their .sav (k=260..261 of a 270-write
 * commit, reproduced there).
 *
 * Two facts, both required, both pure reads:
 *   - `path` exists at exactly `len` bytes, and
 *   - `tmp` is GONE.
 * The second is what makes this exact rather than a heuristic. A rename is one directory
 * entry being rewritten: if that write landed, the new name appears and the scratch name
 * disappears together; if it was swallowed, the scratch name is still there. Size alone
 * would have passed a swallowed rename that left a STALE file of the same size under the
 * target name -- and a .sav is always the same size as the .sav it replaces, so that is
 * the common case here, not a corner one.
 *
 * f_stat failing for any OTHER reason is NOT a pass. An unverifiable swap is the bug
 * again; the caller is told it failed and nothing is deleted, so the user still holds
 * every copy they held a moment ago.
 *
 * noinline on purpose: FILINFO carries an LFN name buffer (~290 bytes, FF_LFN_BUF=255) and
 * the callers already have FatFs' 512-byte FIL (or two of them, via copy_file) live on the
 * 12,624-byte IWRAM stack. Sibling frames, never nested -- d95202f is what a careless
 * frame on that stack costs. */
__attribute__((noinline))
static bool swap_landed(const char* path, const char* tmp, uint32_t len) {
  FILINFO fno;
  if (f_stat(path, &fno) != FR_OK) return false;      /* missing, or cannot vouch */
  if ((uint32_t)fno.fsize != len)  return false;      /* short: the card kept part of it */
  if (f_stat(tmp, &fno) != FR_NO_FILE) return false;  /* scratch still there => no rename */
  return true;
}

/* ---- B233: unverified scratch is `<x>.wip`; a `.tmp` is only ever a verified copy ------------------------------
 * Both verified writers write `<x>.wip`, byte-compare it, and only then promote it. A lying card that swallows the
 * cleanup unlink therefore leaves a `.wip` (swept at rest), never an empty `.tmp` that might be the user's last copy. */

/* B233 budget ruling: the scratch code is I/O bound, so it is built for size (host clang ignores it). */
#if defined(__GNUC__) && !defined(__clang__)
#define SF_SMALL __attribute__((optimize("Os")))
#else
#define SF_SMALL
#endif

/* Turn "<x>.wip" into "<x>.tmp" or back, in place. */
SF_SMALL static void wip_suffix(char* nm, const char* ext3) {
  size_t n = strlen(nm);
  if (n >= 4) memcpy(nm + n - 3, ext3, 3);
}

/* Returns 0 (route a: the writer continues), 1 (route b: the whole swap landed), or -SfStatus on failure.
 * Promote the verified `nm` (<x>.wip). Route (a): `.tmp` absent or `path` present: drop the old .tmp, rename .wip ->
 * .tmp, and leave `nm` as "<x>.tmp" for the writer's own swap. Route (b): `.tmp` present and `path` absent (the TMP_ONLY
 * recovery state): the old .tmp may be the only copy, so the .wip goes straight to `path`, and the old .tmp is only
 * dropped once that landed. Own frame: one name buffer, no FILINFO (the f_stat calls take a NULL), swap_landed stays a
 * sibling call. Never calls sf_alias_heal: the writer healed both names before it wrote. */
__attribute__((noinline)) SF_SMALL
static int wip_promote(char* nm, const char* path, uint32_t len) {
  char to[SF_PATH_MAX];
  FRESULT fp, ft;
  size_t n = strlen(nm);
  if (n < 4 || n >= sizeof to) return -(int)SF_ERR_LAYOUT;
  memcpy(to, nm, n + 1);
  wip_suffix(to, "tmp");
  fp = f_stat(path, NULL);
  ft = f_stat(to, NULL);
  if ((fp != FR_OK && fp != FR_NO_FILE && fp != FR_NO_PATH) ||
      (ft != FR_OK && ft != FR_NO_FILE && ft != FR_NO_PATH)) return -(int)SF_ERR_OPEN;
  if (ft == FR_OK && fp != FR_OK) {                 /* (b) TMP_ONLY */
    if (f_rename(nm, path) != FR_OK || !swap_landed(path, nm, len)) {
      log_line("write: %s holds the newest bytes; %s still holds the older copy", nm, to);
      return -(int)SF_ERR_RENAME;
    }
    if (f_unlink(to) != FR_OK) log_line("write: could not drop the old %s", to);
    return 1;
  }
  if (ft == FR_OK && f_unlink(to) != FR_OK) return -(int)SF_ERR_WRITE;      /* (a): path holds the last good copy */
  if (f_rename(nm, to) != FR_OK || !swap_landed(to, nm, len)) return -(int)SF_ERR_WRITE;
  wip_suffix(nm, "tmp");
  return 0;
}

const char* const SF_SCRATCH_DIRS[] = {
  "/PokeDNA", "/PokeDNA/bank", "/PokeDNA/xfer", "/PokeDNA/journal/r",
  "/PokeDNA/battles", "/PokeDNA/art", "/PokeDNA/sidecar",       /* B496: each takes sf_write_verified writes */
  "/PokeDNA/xfer/more",                                      /* B547: the chunk files */
};
_Static_assert(sizeof SF_SCRATCH_DIRS / sizeof SF_SCRATCH_DIRS[0] == SF_SCRATCH_NDIRS, "SF_SCRATCH_NDIRS");

/* The card could not vouch for `p`: keep it, say so, report "kept". */
SF_SMALL static int wip_keep(const char* p) { log_line("scratch: %s kept (card unsure)", p); return 0; }

/* Judge one `.wip` whose full path is in `p` (a SF_PATH_MAX buffer, length `L`): keep it when it is the only card copy
 * of the newest edit (base absent, base.tmp present) or when the card cannot vouch; else drop its name (a twin keeps the
 * chain) and unlink it. Returns 1 deleted, 0 kept. */
__attribute__((noinline)) SF_SMALL
static int wip_judge(char* p, size_t L) {
  char sfx[5];
  char x[SF_PATH_MAX];                             /* the base name: the heal keeps it by name (B501 finding 1) */
  FRESULT fb, ft;
  if (L < 5 || L >= SF_PATH_MAX) return 0;
  memcpy(sfx, p + L - 4, 5);                       /* ".wip" in whatever case, plus the NUL */
  p[L - 4] = 0;
  memcpy(x, p, L - 3);
  fb = f_stat(p, NULL);
  memcpy(p + L - 4, ".tmp", 5);
  ft = f_stat(p, NULL);
  memcpy(p + L - 4, sfx, 5);
  if ((fb != FR_OK && fb != FR_NO_FILE && fb != FR_NO_PATH) || (ft != FR_OK && ft != FR_NO_FILE && ft != FR_NO_PATH)) return wip_keep(p);
  if (fb != FR_OK && ft == FR_OK) return 0;                    /* the only card copy of the newest edit */
  if (s_heal_runs >= SF_HEAL_MAX || sf_alias_heal(p, x) != SF_OK) return wip_keep(p);   /* B502: sweeps stop healing at SF_HEAL_MAX, so real saves keep 8 of the 2*SF_HEAL_MAX the session allows */
  if (f_stat(p, NULL) == FR_OK && f_unlink(p) != FR_OK) return 0;
  return 1;
}

/* Does `nm` end in ".<a><b><c>" (any case, the dot at n-4)? */
SF_SMALL static bool name_ends(const char* nm, char a, char b, char c) {
  size_t n = strlen(nm);
  return n > 4 && nm[n - 4] == '.' && (nm[n - 3] | 32) == a && (nm[n - 2] | 32) == b && (nm[n - 1] | 32) == c;
}

/* B495: judge one rolling-backup scratch (`<x>.baktmp`, suffix length 7, or `<x>.bakftmp`, 8) whose full path is in `p`
 * (a SF_PATH_MAX buffer, length `L`). It goes ONLY when it is byte-equal to `<x>` (it then adds nothing the save does not
 * hold): `<x>` must stat FR_OK (absent: the scratch may be the only copy), the chain must heal, and files_equal must answer
 * SF_OK with equal. Anything else keeps it. Returns 1 removed, 0 kept. */
__attribute__((noinline)) SF_SMALL
static int bak_judge(char* p, size_t L, size_t sl) {
  char x[SF_PATH_MAX];
  bool eq = false;
  if (sl < 7u || sl > 8u || L <= sl || L >= SF_PATH_MAX) return 0;
  memcpy(x, p, L - sl);
  x[L - sl] = 0;
  if (strcmp(x, p) == 0) return wip_keep(p);
  if (f_stat(x, NULL) != FR_OK) return wip_keep(p);
  if (s_heal_runs >= SF_HEAL_MAX || sf_alias_heal(p, x) != SF_OK) return wip_keep(p);   /* B502: sweeps stop healing at SF_HEAL_MAX, so real saves keep 8 of the 2*SF_HEAL_MAX the session allows */
  if (f_stat(p, NULL) == FR_NO_FILE) { log_line("scratch: %s removed (was a second name for another file)", p); return 1; }   /* the heal dropped a cross-linked twin of <x>: same chain, nothing lost */
  if (files_equal(p, x, &eq) != SF_OK || !eq) return wip_keep(p);
  if (f_unlink(p) != FR_OK) return wip_keep(p);
  log_line("scratch: %s removed", p);
  return 1;
}

/* Length of a rolling-backup scratch suffix at the end of `nm` (any case): 7 for ".baktmp", 8 for ".bakftmp", else 0. */
SF_SMALL static size_t bak_sfx(const char* nm) {
  static const char k7[] = ".baktmp", k8[] = ".bakftmp";
  size_t n = strlen(nm), i;
  bool m7 = n > 7u, m8 = n > 8u;
  for (i = 0; i < 7u && m7; i++) if ((nm[n - 7u + i] | 32) != k7[i]) m7 = false;
  for (i = 0; i < 8u && m8; i++) if ((nm[n - 8u + i] | 32) != k8[i]) m8 = false;
  return m7 ? 7u : (m8 ? 8u : 0u);
}

/* Judge one EMPTY `<x>.tmp` (full path in `p`, length `L`; the caller saw size 0 and start cluster 0): it owns no chain,
 * so it has no twin and the unlink frees nothing. Remove it when `<x>` is present, or `<x>` and `<x>.wip` are both
 * absent. Never when `<x>` is absent but `<x>.wip` stands: the .wip keep rule holds that .wip only while a `.tmp`
 * exists. Any unclear f_stat answer keeps it. Returns 1 removed, 0 kept. */
__attribute__((noinline)) SF_SMALL
static int tmp_judge(char* p, size_t L) {
  char sfx[5];
  FRESULT fb, fw;
  if (L < 5 || L >= SF_PATH_MAX) return 0;
  memcpy(sfx, p + L - 4, 5);
  p[L - 4] = 0;
  fb = f_stat(p, NULL);
  memcpy(p + L - 4, ".wip", 5);
  fw = f_stat(p, NULL);
  memcpy(p + L - 4, sfx, 5);
  if ((fb != FR_OK && fb != FR_NO_FILE && fb != FR_NO_PATH) || (fw != FR_OK && fw != FR_NO_FILE && fw != FR_NO_PATH)) return 0;
  if (fb != FR_OK && fw == FR_OK) return 0;                    /* base absent, a .wip waits on this .tmp */
  if (f_unlink(p) != FR_OK) return 0;
  log_line("scratch: %s removed", p);
  return 1;
}

/* One folder, in rounds (B502). Collect first (the directory handle is closed before anything is deleted): a window of 8
 * `.wip` names, empty `.tmp` names (size 0 AND start cluster 0) and rolling-backup scratches. The `.wip` pass runs first,
 * then the empty-`.tmp` pass, then the backups. Names a round judged and KEPT are skipped by the next round, so they never
 * starve the rest; a round that removes nothing new (a card whose deletes do not happen) stops the sweep. */
__attribute__((noinline)) SF_SMALL
static int wip_sweep_dir(const char* dir) {
  DIR d;
  FILINFO fi;
  char w[8][40];
  char p[SF_PATH_MAX];
  unsigned nw, i, seen, tm, bm, pass, cand, rem, round, skip = 0, prev = ~0u;
  DWORD sc = 0;
  size_t dl = strlen(dir);
  int gone = 0, g;
  if (dl + 42 >= sizeof p) return 0;
  for (round = 0; round < 128u; round++) {          /* B502: windows of 8; names already judged and kept are skipped, so they never starve the rest */
    nw = 0; seen = 0; tm = 0; bm = 0; cand = 0;
    if (f_opendir(&d, dir) != FR_OK) return gone;
    for (;;) {
      bool isw, ist, isb;
      if (seen >= 1024u) { if (!round) log_line("scratch: %s: bound hit", dir); break; }
      if (f_readdir_sclust(&d, &fi, &sc) != FR_OK) { (void)f_closedir(&d); return gone; }   /* a read error deletes nothing more */
      if (!fi.fname[0]) break;
      seen++;
      isw = name_ends(fi.fname, 'w', 'i', 'p');
      ist = name_ends(fi.fname, 't', 'm', 'p');
      isb = bak_sfx(fi.fname) != 0;
      if ((fi.fattrib & AM_DIR) || !(isw || ist || isb)) continue;
      if (ist && fi.fsize != 0) continue;
      if (ist && sc != 0) { if (!round) log_line("scratch: %s/%s: chain, kept", dir, fi.fname); continue; }
      if (strlen(fi.fname) >= sizeof w[0]) { if (!round) log_line("scratch: %s/%s: long, kept", dir, fi.fname); continue; }
      if (cand++ < skip) continue;
      if (nw < 8u) { if (ist) tm |= 1u << nw; if (isb) bm |= 1u << nw; strcpy(w[nw++], fi.fname); }
    }
    (void)f_closedir(&d);
    rem = cand > skip ? cand - skip : 0u;
    if (rem == 0u || rem >= prev) { if (rem) log_line("scratch: %s: no progress, stopped", dir); break; }   /* a lying card: deletes that do not happen */
    prev = rem;
    g = 0;
    for (pass = 0; pass < 3; pass++) {                       /* .wip, then empty .tmp, then .baktmp/.bakftmp (B495) */
      for (i = 0; i < nw; i++) {
        if ((((bm >> i) & 1u) ? 2u : (((tm >> i) & 1u) ? 1u : 0u)) != pass) continue;
        memcpy(p, dir, dl);
        p[dl] = '/';
        strcpy(p + dl + 1, w[i]);
        if (pass == 2) g += bak_judge(p, strlen(p), bak_sfx(w[i]));
        else g += pass ? tmp_judge(p, strlen(p)) : wip_judge(p, strlen(p));
      }
    }
    gone += g;
    if (rem <= nw) break;
    skip += nw - (unsigned)g;                         /* the kept ones of this window stay ahead of the next */
  }
  return gone;
}

SF_SMALL int sf_scratch_sweep(const char* const* dirs, unsigned n) {
  unsigned i;
  int gone = 0;
  if (!dirs) return 0;
  for (i = 0; i < n; i++) gone += wip_sweep_dir(dirs[i]);
  return gone;
}

SF_SMALL void sf_scratch_drop(const char* path) {
  char p[SF_PATH_MAX];
  size_t n;
  if (!path) return;
  n = strlen(path);
  if (n + 5 > sizeof p) return;
  memcpy(p, path, n);
  memcpy(p + n, ".wip", 5);
  if (f_stat(p, NULL) != FR_OK) return;
  (void)wip_judge(p, n + 4);
}

/* The verified swap both rolling and full-shelf backups end in: copy src -> tmp, byte-compare, heal any second
 * name before a chain is freed, unlink bak, rename tmp -> bak, read the card back. A noinline sibling: its
 * callers' bak/tmp buffers are already live, and it keeps none of its own. `tag` prefixes the log lines. */
__attribute__((noinline))
static SfStatus backup_swap(const char* src, const char* bak, const char* tmp, const char* tag) {
  long want = file_size_on_card(src);            /* for the read-back after the swap */
  SfStatus st = sf_alias_heal(tmp, src);         /* P8 4330: copy_file's CREATE_ALWAYS frees tmp's chain */
  if (st != SF_OK) { log_line("%s: alias heal: %s", tag, sf_status_str(st)); return st == SF_ERR_ALIAS ? st : SF_ERR_BACKUP; }
  st = copy_file(src, tmp, NULL);
  if (st != SF_OK) { f_unlink(tmp); log_line("%s: copy failed (%s)", tag, sf_status_str(st)); return SF_ERR_BACKUP; }
  bool eq = false;
  st = files_equal(src, tmp, &eq);
  if (st != SF_OK || !eq) { f_unlink(tmp); log_line("%s: verify failed", tag); return SF_ERR_BACKUP; }
  st = sf_alias_heal(bak, bak);                  /* the unlink below frees bak's chain: nobody else may own it */
  if (st != SF_OK) { log_line("%s: alias heal: %s", tag, sf_status_str(st)); return st == SF_ERR_ALIAS ? st : SF_ERR_BACKUP; }
  f_unlink(bak);                                 /* safe now: a verified replacement exists */
  if (f_rename(tmp, bak) != FR_OK) {
    /* Do NOT delete the tmp here. By this line it is a byte-for-byte VERIFIED copy of the
     * save and the previous good bak has already been unlinked, so this unlink is the one
     * action in the function that can remove the user's last copy. The two branches above
     * delete their tmp because theirs is known-BAD (the copy or the compare failed); this
     * one is known-GOOD, which is the whole difference. Same rule as the read-back below
     * and as sf_write_verified: a failing write must never be the thing that throws away a
     * good copy.
     *
     * Honesty about the evidence: the single-transient-error sweep in
     * tests/host_savefat_test.c could NOT drive this to a zero-backup end state, because a
     * FatFs rename that returns an error often still lands -- its directory window is
     * dirty and the next operation flushes it. So this is defense in depth, not a
     * reproduced loss; what the test does pin is that the verified copy is still there
     * under one name or the other. Keeping it is never worse: if the rename did land, this
     * unlink was a no-op on an already-gone file anyway. */
    log_line("%s: rename unconfirmed; copy is in .bak or .baktmp (%s)", tag, tmp);
    return SF_ERR_BACKUP;
  }
  /* Same read-back as sf_write_verified, and for the same reason: an unread rename means
   * "backup OK" can be printed over a card with no bak on it -- and the commit that follows
   * this call would then proceed believing a backup exists. Note the tmp is NOT deleted
   * here: if the swap did not land, that file is the backup. */
  if (want < 0 || !swap_landed(bak, tmp, (uint32_t)want)) {
    log_line("%s: card did not keep the swap (%s may hold it)", tag, tmp);
    return SF_ERR_BACKUP;
  }
  return SF_OK;
}

/* All 21 slots taken: replace the HIGHEST slot (the 20 older backups survive) -- but only through a verified
 * copy in its own scratch ".bakftmp" (never ".baktmp": a rolling backup's scratch must not be touched by this
 * path), so a failed copy can no longer wipe the good .bak20 (4430) and a torn swap is healed (4330). */
__attribute__((noinline))
static SfStatus backup_full_shelf(const char* src_path, char* out_bak, unsigned out_bak_cap) {
  char bak[SF_PATH_MAX], tmp[SF_PATH_MAX];
  siprintf(bak, "%s.bak20", src_path);
  siprintf(tmp, "%s.bakftmp", src_path);
  log_line("backup: all slots full - replacing %s", bak);
  SfStatus st = backup_swap(src_path, bak, tmp, "backup");
  if (st != SF_OK) return st == SF_ERR_ALIAS ? st : SF_ERR_BACKUP;
  if (out_bak && out_bak_cap) { strncpy(out_bak, bak, out_bak_cap - 1); out_bak[out_bak_cap - 1] = 0; }
  log_line("backup OK -> %s", bak);
  return SF_OK;
}

SfStatus sf_backup(const char* src_path, char* out_bak, unsigned out_bak_cap) {
  char bak[SF_PATH_MAX];
  bool chosen = false;
  for (int n = 0; n <= 20 && !chosen; n++) {
    if (n == 0) siprintf(bak, "%s.bak", src_path);
    else        siprintf(bak, "%s.bak%d", src_path, n);
    SlotState ss = slot_state(bak);
    if (ss == SLOT_IOERR) { log_line("backup: could not read the state of %s", bak); return SF_ERR_BACKUP; }
    if (ss != SLOT_PRESENT) chosen = true;       /* never overwrite an existing backup; a 0-byte one is free (D5) */
  }
  if (!chosen) return backup_full_shelf(src_path, out_bak, out_bak_cap);

  bool dst_opened = false;
  SfStatus st = copy_file(src_path, bak, &dst_opened);
  if (st != SF_OK) {
    if (dst_opened) f_unlink(bak);               /* P8 4430: a partial copy is not a backup */
    log_line("backup: copy failed (%s)", sf_status_str(st));
    return SF_ERR_BACKUP;
  }
  bool eq = false;
  st = files_equal(src_path, bak, &eq);
  if (st != SF_OK || !eq) {
    f_unlink(bak);                               /* known-bad: never leave it to pass for a backup */
    log_line("backup: verify failed");
    return SF_ERR_BACKUP;
  }
  if (out_bak && out_bak_cap) {
    strncpy(out_bak, bak, out_bak_cap - 1);
    out_bak[out_bak_cap - 1] = 0;
  }
  log_line("backup OK -> %s", bak);
  return SF_OK;
}

/* Single ROLLING backup: keep one "<src>.bak" without it piling up. Build the new
 * copy in a scratch "<src>.baktmp", verify it byte-for-byte, and only THEN swap it
 * into place (unlink + rename). This mirrors sf_write_verified's invariant: the
 * previous good "<src>.bak" survives until a verified replacement exists, so a
 * mid-copy SD failure never leaves the user with a truncated/missing backup. */
SfStatus sf_backup_rolling(const char* src_path, char* out_bak, unsigned out_bak_cap) {
  char bak[SF_PATH_MAX], tmp[SF_PATH_MAX];
  siprintf(bak, "%s.bak", src_path);
  siprintf(tmp, "%s.baktmp", src_path);
  SfStatus st = backup_swap(src_path, bak, tmp, "rolling backup");
  if (st != SF_OK) return st;
  if (out_bak && out_bak_cap) { strncpy(out_bak, bak, out_bak_cap - 1); out_bak[out_bak_cap - 1] = 0; }
  log_line("rolling backup OK -> %s", bak);
  return SF_OK;
}

SfStatus sf_copy(const char* src_path, const char* dst_path) {
  SfStatus st = copy_file(src_path, dst_path, NULL);
  if (st != SF_OK) { log_line("copy: failed (%s)", sf_status_str(st)); return st; }
  bool eq = false;
  st = files_equal(src_path, dst_path, &eq);
  if (st != SF_OK || !eq) { log_line("copy: verify failed"); return SF_ERR_VERIFY; }
  log_line("copy OK %s -> %s", src_path, dst_path);
  return SF_OK;
}

/* One delete of the file manager's "Delete backups". P8 4330: the unlink frees `bak`'s chain, so a SECOND name on that
 * chain (a cut or refused swap, then a reboot: no heal ran) is dropped first, chain kept -- else the survivor (it may be
 * the save itself) runs into free clusters and the next write overwrites it. A name that cannot be vouched for (the heal
 * refused: a read error, or the D7 repeat) is KEPT: never free a chain somebody else may own. Own frame: sf_alias_heal's
 * DIR + FILINFO are a sibling of the caller's bak[]. Returns 1 removed, 0 not there, -1 kept. */
__attribute__((noinline))
static int clear_one(const char* bak) {
  SlotState ss = slot_state(bak);
  if (ss == SLOT_ABSENT) return 0;
  if (ss == SLOT_IOERR || sf_alias_heal(bak, bak) != SF_OK) { log_line("clear: %s kept (cannot check its chain)", bak); return -1; }
  FRESULT fr = f_unlink(bak);
  if (fr == FR_OK) { log_line("clear: removed %s", bak); return 1; }
  log_line("clear: %s -> fr=%d", bak, (int)fr);
  return -1;
}

/* Delete every "<src>.bak" / ".bakN" file (and a leftover ".baktmp"). Returns the
 * count removed. Guy reported this "broken" on hardware, so it is self-diagnosing
 * now: every candidate's FRESULT is logged (a mismatch between what the writer
 * named and what we sweep shows up in /PokeDNA's log instead of as a silent 0),
 * the sweep runs past the writer's 21-slot ceiling in case older builds left more,
 * and it only stops after several consecutive holes (the writer names densely). */
int sf_clear_backups(const char* src_path) {
  char bak[SF_PATH_MAX]; int removed = 0, misses = 0;
  for (int n = 0; n <= 99 && misses < 5; n++) {
    if (n == 0) siprintf(bak, "%s.bak", src_path);
    else        siprintf(bak, "%s.bak%d", src_path, n);
    int r = clear_one(bak);
    if (r > 0) { removed++; misses = 0; }
    else if (r < 0) misses = 0;                    /* it is there, just not removed: not a hole in the numbering */
    else misses++;
  }
  siprintf(bak, "%s.baktmp", src_path);            /* a crashed rolling backup's scratch */
  if (clear_one(bak) > 0) removed++;
  siprintf(bak, "%s.bakftmp", src_path);           /* a crashed full-shelf backup's scratch */
  if (clear_one(bak) > 0) removed++;
  log_line("clear: %d removed for %s", removed, src_path);
  return removed;
}

SfStatus sf_write_verified(const char* path, const uint8_t* buf, uint32_t len) {
  char tmp[SF_PATH_MAX];
  siprintf(tmp, "%s.wip", path);

  /* 1) write temp. Clean up only what THIS call put there.
   *
   * B233: the write goes to `<path>.wip`, never to `.tmp`. write_all fails with SF_ERR_OPEN (f_open failed) or SF_ERR_WRITE
   * (it ran); either way only this call's own `.wip` is unlinked, so a `.tmp` (a verified copy, possibly the only one of the
   * user's bytes) is never truncated or deleted by a failing write. (The older rule "keep the .tmp on an open failure" is
   * history: the CREATE_ALWAYS truncation it guarded against now lands on the `.wip`.) */
  /* P8 4330: write_all's FA_CREATE_ALWAYS frees tmp's old chain. If a refused or torn rename left tmp and
   * `path` on ONE chain, that free hands path's clusters out -- remove the extra name first (nothing is
   * touched yet, so a refusal is a plain failed write). */
  /* B233: the unverified bytes go to `<x>.wip`, never to `.tmp`. A `.wip` is never a recovery copy, so every failure
   * below deletes it (even SF_ERR_OPEN: the old .tmp is untouched now), and a `.tmp` only ever comes from a verified
   * `.wip`. Heal the `.wip` name FIRST: a torn earlier `.wip -> .tmp` rename leaves {wip,tmp} on one chain, and the
   * `.tmp` heal below would drop the `.tmp` name too, losing the verified copy. */
  SfStatus hst = sf_alias_heal(tmp, tmp);
  if (hst != SF_OK) return hst;
  wip_suffix(tmp, "tmp");
  hst = sf_alias_heal(tmp, path);
  if (hst != SF_OK) return hst;
  wip_suffix(tmp, "wip");
  SfStatus wst = write_all(tmp, buf, len);
  if (wst != SF_OK) { f_unlink(tmp); return wst; }

  /* 2) re-read temp and byte-compare to the intended buffer */
  if (file_matches(tmp, buf, len) != FILE_MATCH) { f_unlink(tmp); return SF_ERR_VERIFY; }
  int pr = wip_promote(tmp, path, len);             /* 0: tmp is "<x>.tmp" again */
  if (pr < 0) return (SfStatus)-pr;
  if (pr > 0) return SF_OK;

  /* 3) swap into place (original only disappears once temp is verified). The unlink frees path's chain:
   * nobody else may own it (4330). tmp holds the verified bytes, so a refusal here is a RENAME-class
   * failure and nothing is deleted. */
  hst = sf_alias_heal(path, path);
  if (hst != SF_OK) return hst == SF_ERR_ALIAS ? hst : SF_ERR_RENAME;
  f_unlink(path); /* ignore error if absent */
  if (f_rename(tmp, path) != FR_OK) {
    /* The original may still be there (a swallowed unlink makes f_rename say FR_EXIST) or
     * it may be gone -- either way the verified bytes are in the .tmp, so KEEP IT. */
    log_line("write: rename %s -> %s failed; bytes kept in the .tmp", tmp, path);
    return SF_ERR_RENAME;
  }

  /* 4) ...and read the CARD back, because f_rename returning FR_OK is not evidence that
   * anything landed (see swap_landed). Nothing is deleted on this path: the user is left
   * holding either the new save under its own name, the old one, or the complete verified
   * .tmp -- and now the tool SAYS which, instead of painting "SAVED" over an empty card. */
  if (!swap_landed(path, tmp, len)) {
    log_line("write: card did not keep the rename - %s holds the verified bytes", tmp);
    return SF_ERR_RENAME;
  }
  return SF_OK;
}

/* Write pass: pull `len` bytes from `src` in `chunk`-sized pieces and stream them to
 * `tmp`, creating/truncating it. Own frame, same reason as write_all. */
__attribute__((noinline))
static SfStatus stream_write_all(const char* tmp, SfStreamFn src, void* ctx, uint32_t len,
                                 uint8_t* scratch, uint32_t chunk) {
  FIL f;
  if (f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return SF_ERR_OPEN;
  SfStatus st = SF_OK;
  uint32_t off = 0;
  while (off < len) {
    uint32_t n = len - off; if (n > chunk) n = chunk;
    if (!src(ctx, off, scratch, n)) { st = SF_ERR_READ; break; }
    UINT bw = 0;
    if (f_write(&f, scratch, n, &bw) != FR_OK || bw != n) { st = SF_ERR_WRITE; break; }
    off += n;
  }
  FRESULT fc = f_close(&f);
  if (st == SF_OK && fc != FR_OK) st = SF_ERR_WRITE;
  return st;
}

/* Verify pass: re-derive the expected bytes from `src` AGAIN and compare them against
 * a fresh read of `tmp` off the card, chunk by chunk — the streamed analogue of
 * file_matches, which compares against a RAM buffer that (for this function) never
 * exists all at once. Own frame, same reason. */
__attribute__((noinline))
static bool stream_file_matches(const char* tmp, SfStreamFn src, void* ctx, uint32_t len,
                                uint8_t* scratch, uint32_t chunk) {
  FIL f;
  if (f_open(&f, tmp, FA_READ) != FR_OK) return false;
  if (f_size(&f) != (FSIZE_t)len) { f_close(&f); return false; }
  bool ok = true;
  uint32_t off = 0;
  while (off < len) {
    uint32_t n = len - off; if (n > chunk) n = chunk;
    if (!src(ctx, off, scratch, n)) { ok = false; break; }   /* fresh "expected" read */
    UINT br = 0;
    if (f_read(&f, s_cmp, n, &br) != FR_OK || br != n) { ok = false; break; } /* fresh "actual" */
    if (memcmp(scratch, s_cmp, n) != 0) { ok = false; break; }
    off += n;
  }
  f_close(&f);
  return ok;
}

SfStatus sf_write_verified_stream(const char* path, SfStreamFn src, void* ctx,
                                  uint32_t len, uint8_t* scratch, uint32_t chunk) {
  if (!src || !scratch || chunk == 0 || chunk > sizeof(s_cmp)) return SF_ERR_LAYOUT;
  char tmp[SF_PATH_MAX];
  siprintf(tmp, "%s.wip", path);

  /* 1) write pass — same cleanup-ownership reasoning as sf_write_verified (B233): every failure here unlinks only this
   * call's own `.wip`; a `.tmp` is only ever a verified copy and is never touched by a failing write pass. */
  SfStatus hst = sf_alias_heal(tmp, tmp);    /* B233: the .wip first, then P8 4330's .tmp heal; see sf_write_verified */
  if (hst != SF_OK) return hst;
  wip_suffix(tmp, "tmp");
  hst = sf_alias_heal(tmp, path);
  if (hst != SF_OK) return hst;
  wip_suffix(tmp, "wip");
  SfStatus wst = stream_write_all(tmp, src, ctx, len, scratch, chunk);
  if (wst != SF_OK) { f_unlink(tmp); return wst; }

  /* 2) re-derive + re-read, chunk by chunk */
  if (!stream_file_matches(tmp, src, ctx, len, scratch, chunk)) {
    f_unlink(tmp);
    return SF_ERR_VERIFY;
  }
  int pr = wip_promote(tmp, path, len);
  if (pr < 0) return (SfStatus)-pr;
  if (pr > 0) return SF_OK;

  /* 3) swap into place — identical to sf_write_verified */
  hst = sf_alias_heal(path, path);
  if (hst != SF_OK) return hst == SF_ERR_ALIAS ? hst : SF_ERR_RENAME;
  f_unlink(path);
  if (f_rename(tmp, path) != FR_OK) {
    log_line("stream write: rename %s -> %s failed; bytes kept in the .tmp", tmp, path);
    return SF_ERR_RENAME;
  }

  /* 4) read the CARD back — same swap_landed check, same reason: FR_OK from f_rename
   * is not evidence anything landed. */
  if (!swap_landed(path, tmp, len)) {
    log_line("stream write: card did not keep the rename - %s holds the verified bytes",
             tmp);
    return SF_ERR_RENAME;
  }
  return SF_OK;
}

/* ---- sf_write_verified_stream_ex ------------------------------------------------ */

static inline __attribute__((always_inline)) bool ex_progress(SfStreamEx* ex, int pass, uint32_t done, uint32_t total) {
  return !ex->progress || ex->progress(ex->uctx, pass, done, total);
}

/* Link-map run count of `path` (read-only handle: a write handle must never carry a map).
 * Own frame (a FIL). Returns false when the map could not be built. */
__attribute__((noinline))
static bool ex_count_runs(const char* path, uint32_t* tbl, uint32_t items, uint32_t* runs) {
  FIL f;
  if (!tbl || items < 4 || f_open(&f, path, FA_READ) != FR_OK) return false;
  tbl[0] = items;
  f.cltbl = tbl;
  FRESULT fr = f_lseek(&f, CREATE_LINKMAP);
  uint32_t need = tbl[0];
  f.cltbl = 0;
  f_close(&f);
  if (fr != FR_OK) return false;
  *runs = (need >= 2) ? (need - 2) / 2 : 0;
  return true;
}

/* Pre-allocate `tmp` to `len` bytes: f_expand (contiguous) first; failing that extend it
 * normally and count the runs. Leaves the (full-size) tmp closed. */
__attribute__((noinline))
static SfStatus ex_prealloc(const char* tmp, uint32_t len, SfStreamEx* ex) {
  FIL f;
  ex->runs = 0; ex->contiguous = false;
  if (f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return SF_ERR_OPEN;
  FRESULT fr = f_expand(&f, (FSIZE_t)len, 1);
  if (fr == FR_OK) {
    ex->contiguous = true; ex->runs = 1;
  } else {
    /* denied: grow it the ordinary way so the chain can be counted BEFORE writing */
    fr = f_lseek(&f, (FSIZE_t)len);
    if (fr != FR_OK || f_tell(&f) != (FSIZE_t)len) {
      f_close(&f); f_unlink(tmp); return SF_ERR_SPACE;
    }
  }
  fr = f_sync(&f);                         /* a cut before this sync would leak the chain */
  FRESULT fc = f_close(&f);
  if (fr != FR_OK || fc != FR_OK) { f_unlink(tmp); return SF_ERR_WRITE; }
  if (!ex->contiguous) {
    if (!ex_count_runs(tmp, ex->clmt, ex->clmt_items, &ex->runs)) {
      f_unlink(tmp); return SF_ERR_FRAG;
    }
    if (ex->max_runs && ex->runs > ex->max_runs) { f_unlink(tmp); return SF_ERR_FRAG; }
  }
  return SF_OK;
}

__attribute__((noinline))
static SfStatus ex_write_all(const char* tmp, SfStreamFn src, void* ctx, uint32_t len,
                             uint8_t* scratch, uint32_t chunk, SfStreamEx* ex, bool inplace) {
  FIL f;
  if (f_open(&f, tmp, inplace ? (FA_WRITE | FA_OPEN_EXISTING) : (FA_WRITE | FA_CREATE_ALWAYS)) != FR_OK)
    return SF_ERR_OPEN;
  SfStatus st = SF_OK;
  uint32_t off = 0;
  if (!ex_progress(ex, 0, 0, len)) st = SF_ERR_CANCEL;
  while (st == SF_OK && off < len) {
    uint32_t n = len - off; if (n > chunk) n = chunk;
    if (!src(ctx, off, scratch, n)) { st = SF_ERR_READ; break; }
    UINT bw = 0;
    if (f_write(&f, scratch, n, &bw) != FR_OK || bw != n) { st = SF_ERR_WRITE; break; }
    if (ex->seen) ex->seen(ex->uctx, 0, off, scratch, n);
    off += n;
    if (!ex_progress(ex, 0, off, len)) st = SF_ERR_CANCEL;
  }
  FRESULT fs = (st == SF_OK) ? f_sync(&f) : FR_OK;
  FRESULT fc = f_close(&f);
  if (st == SF_OK && (fs != FR_OK || fc != FR_OK)) st = SF_ERR_WRITE;
  return st;
}

/* Compare `path` against src. pass = 1 (tmp) or 2 (final). Own frame. */
__attribute__((noinline))
static SfStatus ex_compare(const char* path, SfStreamFn src, void* ctx, uint32_t len,
                           uint8_t* scratch, uint32_t chunk, SfStreamEx* ex, int pass) {
  FIL f;
  if (f_open(&f, path, FA_READ) != FR_OK) return SF_ERR_OPEN;
  if (f_size(&f) != (FSIZE_t)len) { f_close(&f); return SF_ERR_VERIFY; }
  SfStatus st = SF_OK;
  uint32_t off = 0;
  if (!ex_progress(ex, pass, 0, len)) st = SF_ERR_CANCEL;
  while (st == SF_OK && off < len) {
    uint32_t n = len - off; if (n > chunk) n = chunk;
    if (!src(ctx, off, scratch, n)) { st = SF_ERR_READ; break; }
    UINT br = 0;
    if (f_read(&f, ex->cmp, n, &br) != FR_OK || br != n) { st = SF_ERR_READ; break; }
    if (memcmp(scratch, ex->cmp, n) != 0) { st = SF_ERR_VERIFY; break; }
    if (ex->seen) ex->seen(ex->uctx, pass, off, ex->cmp, n);
    off += n;
    if (!ex_progress(ex, pass, off, len)) st = SF_ERR_CANCEL;
  }
  f_close(&f);
  return st;
}

/* Drop FatFs' sector window THROUGH A FRESH OPEN so the next read comes off the card.
 * Never f_mount here (that invalidates every open FIL, and icon_store/the ROM reader keep
 * theirs open all session): only sf_remount, inside sf_where_are_the_bytes, ever mounts.
 * Never read obj.fs after f_close (it is zeroed there). */
__attribute__((noinline))
static bool ex_drop_window(const char* path) {
  FIL v;
  if (f_open(&v, path, FA_READ) != FR_OK) return false;
  FATFS* fs = v.obj.fs;
  f_close(&v);
  if (!fs || fs->wflag) return false;               /* a dirty window: cannot vouch */
  fs->winsect = (LBA_t)0 - 1;
  return true;
}

SfStatus sf_write_verified_stream_ex(const char* path, SfStreamFn src, void* ctx,
                                     uint32_t len, uint8_t* scratch, uint32_t chunk,
                                     SfStreamEx* ex) {
  if (!path || !src || !scratch || !ex || !ex->tmp || !ex->cmp || chunk == 0 || len == 0 ||
      (((uintptr_t)scratch | (uintptr_t)ex->cmp) & 3u) || strcmp(path, ex->tmp) == 0)
    return SF_ERR_LAYOUT;
  const char* tmp = ex->tmp;
  ex->runs = 0; ex->contiguous = false;

  /* 0) pre-allocate, so an unaffordable file is refused before a byte is written */
  bool inplace = false;
  if (ex->prealloc) {
    SfStatus pst = ex_prealloc(tmp, len, ex);
    if (pst != SF_OK) return pst;
    inplace = true;
  }
  /* 1) write pass. A failure after the tmp was created is this call's own debris. */
  SfStatus st = ex_write_all(tmp, src, ctx, len, scratch, chunk, ex, inplace);
  if (st != SF_OK) { if (st != SF_ERR_OPEN || inplace) f_unlink(tmp); return st; }

  /* 2) compare pass: re-derive + re-read the tmp off the card */
  st = ex_compare(tmp, src, ctx, len, scratch, chunk, ex, 1);
  if (st != SF_OK) {
    f_unlink(tmp);
    return (st == SF_ERR_CANCEL) ? st : (st == SF_ERR_VERIFY ? SF_ERR_VERIFY : st);
  }

  /* 3) swap into place, then ask the card whether it landed.
   * P8 4330: no sf_alias_heal here, on purpose. This writer's one caller (fuse_write.c:385) runs fw_cleanup's
   * directory scan first, which already removes a leftover second name of the fixed tmp/target pair. */
  f_unlink(path);
  if (f_rename(tmp, path) != FR_OK) {
    log_line("stream ex: rename %s -> %s failed; bytes kept in the tmp", tmp, path);
    return SF_ERR_RENAME;
  }
  if (!swap_landed(path, tmp, len)) {
    log_line("stream ex: card did not keep the rename - %s holds the verified bytes", tmp);
    return SF_ERR_RENAME;
  }

  /* 4) final check: fresh window, full re-read of the FINAL file */
  if (!ex_drop_window(path)) { log_line("stream ex: window drop refused"); return SF_ERR_UNVERIFIED; }
  st = ex_compare(path, src, ctx, len, scratch, chunk, ex, 2);
  if (st == SF_ERR_CANCEL) return st;       /* the file is complete and verified once already */
  if (st != SF_OK) { log_line("stream ex: final re-read failed (%s)", sf_status_str(st)); return SF_ERR_UNVERIFIED; }
  FILINFO fno;
  if (f_stat(tmp, &fno) != FR_NO_FILE) return SF_ERR_UNVERIFIED;
  return SF_OK;
}

SfStatus sf_verify_stream(const char* path, SfStreamFn src, void* ctx, uint32_t len,
                          uint8_t* scratch, uint32_t chunk, SfStreamEx* ex) {
  if (!path || !src || !scratch || !ex || !ex->cmp || chunk == 0 ||
      (((uintptr_t)scratch | (uintptr_t)ex->cmp) & 3u))
    return SF_ERR_LAYOUT;
  if (!ex_drop_window(path)) return SF_ERR_OPEN;
  return ex_compare(path, src, ctx, len, scratch, chunk, ex, 1);
}

/* ---- sf_where_are_the_bytes (P8 4460) -------------------------------------------------------
 * Ask the card, do not guess. Reads only, except the one bounded re-mount below. Every step is a SIBLING frame
 * (where_pass holds only the two names' answers; file_matches / slot_state carry the FIL / FILINFO).
 * Three answers per name: MATCH / MISMATCH / IOERR. A MATCH on either name wins; otherwise any IOERR (a read that
 * failed, or an existence check that failed) is SF_WHERE_UNKNOWN -- never NEITHER, which says the card kept no copy. */
__attribute__((noinline))
static SfWhere where_pass(const char* path, const char* tmp, const uint8_t* buf, uint32_t len) {
  FileMatch mt = file_matches(tmp, buf, len);
  FileMatch mp = FILE_MISMATCH;
  if (mt == FILE_MATCH) {
    SlotState ss = slot_state(path);                  /* is the old name still there? a failed stat is not "gone" */
    if (ss == SLOT_ABSENT) return SF_WHERE_TMP_ONLY;
    if (ss != SLOT_IOERR) return SF_WHERE_TMP_AND_OLD;
    return SF_WHERE_UNKNOWN;                          /* the bytes are safe in .tmp, but whether `path` exists is unanswered */
  }
  mp = file_matches(path, buf, len);
  if (mp == FILE_MATCH) return SF_WHERE_TARGET;
  if (mt == FILE_IOERR || mp == FILE_IOERR) return SF_WHERE_UNKNOWN;
  return SF_WHERE_NEITHER;
}

/* The ONE f_mount in this file (D3). A persistent write failure leaves FatFs' dirty window unflushable, so every
 * read misses; re-mounting the SAME FATFS drops that window (the same as a power cut at the refused sector, which
 * the F2 sweep and the 4330 heal already cover) and reads reach the card again. flashcartio_activate is never
 * called (it remaps the ROM page). Refused when no volume was registered, while the s_fil pool is in use, or after
 * SF_REMOUNT_MAX calls per session. Every FIL opened before it is invalid afterwards (FatFs' own id check):
 * s_fil is never held across sf_where (s_fil_busy refuses), and no other FIL in this file outlives its call. */
#define SF_REMOUNT_MAX 3
static FATFS* EWRAM_BSS s_vol;
static uint8_t EWRAM_BSS s_remounts;
static bool EWRAM_BSS s_cap_logged;

void sf_set_volume(void* fatfs) { s_vol = (FATFS*)fatfs; }
unsigned sf_remount_count(void) { return s_remounts; }
void sf_remount_session_reset(void) { s_remounts = 0; s_cap_logged = false; }

__attribute__((noinline))
static bool sf_remount(void) {
  if (!s_vol || s_fil_busy) return false;
  if (s_remounts >= SF_REMOUNT_MAX) {
    if (!s_cap_logged) { s_cap_logged = true; log_line("sd: re-mount cap reached (%d)", SF_REMOUNT_MAX); }
    return false;
  }
  s_remounts++;
  FRESULT fr = f_mount(s_vol, "", 1);
  log_line("sd: re-mount for the post-save check fr=%d", (int)fr);
  return true;                                        /* even a failed mount: the pass reads (FatFs mounts by itself) */
}

/* FatFs's own validate() test (ff.c): the object is live while its volume is mounted under the same mount id. */
bool sf_fil_revive(void* fil, const char* path) {
  FIL* f = (FIL*)fil;
  if (!f || !path) return false;
  if (f->obj.fs && f->obj.fs->fs_type && f->obj.id == f->obj.fs->id) return true;   /* still valid: untouched */
  (void)f_close(f);                                    /* a stale object: FR_INVALID_OBJECT, nothing to release */
  memset(f, 0, sizeof *f);
  if (f_open(f, path, FA_READ) != FR_OK) { log_line("sd: re-open after a re-mount failed"); return false; }
  return true;
}

SfWhere sf_where_are_the_bytes(const char* path, const uint8_t* buf, uint32_t len) {
  char tmp[SF_PATH_MAX];
  siprintf(tmp, "%s.tmp", path);
  SfWhere w = where_pass(path, tmp, buf, len);
  if (w == SF_WHERE_UNKNOWN && sf_remount()) w = where_pass(path, tmp, buf, len);   /* one more try, once; the second answer is final */
  if (w == SF_WHERE_NEITHER) {                        /* B233: a refused route-(b) promote leaves the newest bytes in <path>.wip; test the FINAL answer */
    wip_suffix(tmp, "wip");
    if (file_matches(tmp, buf, len) != FILE_MISMATCH) return SF_WHERE_UNKNOWN;   /* only a confirmed absent-or-different .wip keeps NEITHER */
  }
  return w;
}

/* ---- the small cache files (.loc) ---------------------------------------------------------- */
static uint8_t EWRAM_BSS s_cache_refused;   /* a card write of a cache failed: no second try until a restart */

bool sf_cache_refused(void) { return s_cache_refused != 0; }
void sf_cache_refuse(void) { s_cache_refused = 1; }
void sf_cache_session_reset(void) { s_cache_refused = 0; }

/* noinline: the FIL is gone before the look for the bytes (which has its own). Every result counts: an open that
 * fails can already have dirtied a sector, and a failed close is a failed write. */
__attribute__((noinline))
static bool cache_put(const char* path, const void* buf, uint32_t len) {
  FIL f;
  UINT bw = 0;
  if (f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) return false;
  const bool wrote = f_write(&f, buf, (UINT)len, &bw) == FR_OK && bw == len;
  return f_close(&f) == FR_OK && wrote;
}

/* A failed write leaves FatFs a sector it cannot flush, and every later read fails (the ROM's and the save's too).
 * The look for the bytes re-mounts the card once when it cannot read it (at most SF_REMOUNT_MAX a session); the
 * file the caller holds open is stale after that, so it is revived here. */
__attribute__((noinline))
bool sf_cache_write(const char* path, const void* buf, uint32_t len, void* open_fil, const char* open_path) {
  if (!path || !buf || !len || s_cache_refused) return false;
  if (s_remounts >= 2u) return false;                  /* as the settings (cfg_write_file): the last re-mount is for a SAVE */
  if (cache_put(path, buf, len)) return true;
  s_cache_refused = 1;
  log_line("cache: write failed, no more tries: %s", path);
  (void)sf_where_are_the_bytes(path, (const uint8_t*)buf, len);
  if (open_fil) (void)sf_fil_revive(open_fil, open_path);
  return false;
}

/* noinline: bak[SF_PATH_MAX] (272 B) is dead the instant sf_backup_rolling returns, same
 * reasoning as every other noinline scratch buffer in this file -- keep it off the
 * caller's frame across whatever deep chain called this. */
SfStatus __attribute__((noinline)) sf_save_rolling(const char* path, const uint8_t* buf, uint32_t len, bool* out_backed_up) {
  if (out_backed_up) *out_backed_up = false;
  /* fno=NULL (ff.c:4818) -- this call only needs the FRESULT, not FILINFO's ~290-byte
   * LFN buffer. FR_NO_FILE/FR_NO_PATH is the ONLY "never written, nothing to back up"
   * case; any other non-FR_OK result is a card fault (disk error, not ready, timeout,
   * internal error) and must not be mistaken for an empty slot -- that mistake writes a
   * PRESENT file with no backup at all (BACKLOG #150 S150-0 review F1). */
  FRESULT fr = f_stat(path, 0);
  if (fr != FR_NO_FILE && fr != FR_NO_PATH) {
    if (fr != FR_OK) {
      log_line("save_rolling: stat failed (fr=%d) - refusing to write unbacked", (int)fr);
      return SF_ERR_BACKUP;
    }
    char bak[SF_PATH_MAX];
    SfStatus bst = sf_backup_rolling(path, bak, sizeof bak);
    if (bst != SF_OK) {
      log_line("save_rolling: backup failed (%s)", sf_status_str(bst));
      return bst;
    }
    if (out_backed_up) *out_backed_up = true;   /* review G2: only NOW does a .bak exist */
  }
  return sf_write_verified(path, buf, len);
}

/* BACKLOG #158: the verdict box_save() (pdna_bank.c) used to re-derive by hand -- see the
 * doc comment in savefile.h. `buf` is `const void*` (not `const uint8_t*`) purely so a
 * caller with a `uint8_t*` box buffer needs no cast; it is never touched, only forwarded
 * to sf_where_are_the_bytes. */
bool sf_save_rolling_ok(const char* path, const void* buf, uint32_t len, SfWhere* out_where) {
  SfStatus st = sf_save_rolling(path, (const uint8_t*)buf, len, NULL);
  if (st == SF_OK) return true;
  if (st != SF_ERR_RENAME) {
    /* review F3: box_save() dropped sf_status_str(st) from its own log line when this
     * verdict logic moved here (BACKLOG #158) -- SF_ERR_OPEN/SF_ERR_WRITE/SF_ERR_VERIFY
     * (and sf_backup_rolling's own SF_ERR_BACKUP) used to name themselves and now log
     * nothing at all. This is the one place that still has `st`. */
    log_line("save_rolling: failed (%s)", sf_status_str(st));
    return false;    /* hard failure: no ambiguity to report */
  }
  SfWhere w = sf_where_are_the_bytes(path, (const uint8_t*)buf, len);
  if (out_where) *out_where = w;
  return w == SF_WHERE_TARGET;
}

/* B495: the rolling-backup scratch of one open save (`<path>.baktmp`, `<path>.bakftmp`), judged by byte equality. */
SF_SMALL void sf_scratch_bakdrop(const char* path) {
  static const char* const sfx[2] = { ".baktmp", ".bakftmp" };
  char p[SF_PATH_MAX];
  size_t n, sl, k;
  if (!path) return;
  n = strlen(path);
  for (k = 0; k < 2; k++) {
    sl = strlen(sfx[k]);
    if (n + sl + 1 > sizeof p) continue;
    memcpy(p, path, n);
    memcpy(p + n, sfx[k], sl + 1);
    if (f_stat(p, NULL) != FR_OK) continue;
    (void)bak_judge(p, n + sl, sl);
  }
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * save_place.c -- the writer of the second copy and the in-place save (B559 slice B). See save_place.h; the order and
 * the proof rules are save_second.c's.
 *
 * Buffers (savefile_int.h): s_bufb = the record, then (once the plan is out of it) one SOURCE piece; s_cmp = one piece
 * of the card; s_fil[0] = the .sav, s_fil[1] = the copy or the record. Every public function takes the latch once and
 * releases it on every exit. Path buffers live in noinline frames that are gone before the next step starts.
 */
#include "save_place.h"

#include <string.h>

#include "ff.h"
#include "journal.h"
#include "log.h"
#include "save_second.h"
#include "savefile_int.h"

#define SP_SECTOR   512u
#define SP_GB_PLAN  0x8000u
#define SP_GB_MAX   (SP_GB_PLAN + 48u)
#define SP_NOINLINE __attribute__((noinline))

/* ---- small card helpers ---------------------------------------------------------------------------- */
static bool fr_absent(FRESULT fr) { return fr == FR_NO_FILE || fr == FR_NO_PATH; }

/* n bytes at off into dst. */
static bool rd_at(FIL* f, uint32_t off, void* dst, uint32_t n) {
  UINT br = 0;
  if (f_lseek(f, off) != FR_OK) return false;
  return f_read(f, dst, n, &br) == FR_OK && br == n;
}
static bool wr_at(FIL* f, uint32_t off, const void* src, uint32_t n) {
  UINT bw = 0;
  if (f_lseek(f, off) != FR_OK) return false;
  return f_write(f, src, n, &bw) == FR_OK && bw == n;
}

/* The record's plan length against a .sav/image of `len` bytes (a Game Boy file may carry a clock tail). */
static bool rec_len_ok(uint32_t reclen, uint32_t len) {
  return reclen == len || (reclen == SP_GB_PLAN && len > SP_GB_PLAN && len <= SP_GB_MAX);
}

/* The record of `path` into s_bufb and its plan into *pl. SF_ERR_SIZE: there is none (absent, short or not for this
 * path); SF_ERR_OPEN / SF_ERR_READ: the card did not answer. Own frame: one path buffer. */
SP_NOINLINE static SfStatus rec_load(const char* path, SsPlan* pl) {
  char nm[SF_PATH_MAX];
  if (!ss_name(path, nm, sizeof nm, ".rec")) return SF_ERR_LAYOUT;
  FIL* f = &s_fil[1];
  FRESULT fr = f_open(f, nm, FA_READ);
  if (fr_absent(fr)) return SF_ERR_SIZE;
  if (fr != FR_OK) return SF_ERR_OPEN;
  UINT br = 0;
  fr = f_read(f, s_bufb, SS_REC_BYTES, &br);
  (void)f_close(f);
  if (fr != FR_OK) return SF_ERR_READ;
  if (br != SS_REC_BYTES || !ss_rec_check(s_bufb, path, ss_rec_len(s_bufb), pl)) return SF_ERR_SIZE;
  return SF_OK;
}

/* Size of the file, or a status. SF_ERR_SIZE: absent. */
static SfStatus size_of(const char* nm, uint32_t* out) {
  FILINFO fno;
  FRESULT fr = f_stat(nm, &fno);
  if (fr_absent(fr)) return SF_ERR_SIZE;
  if (fr != FR_OK) return SF_ERR_OPEN;
  *out = (uint32_t)fno.fsize;
  return SF_OK;
}

/* ---- sf_read_at ------------------------------------------------------------------------------------ */
SfStatus sf_read_at(const char* path, uint32_t off, void* buf, uint32_t len) {
  if (!path || !buf) return SF_ERR_LAYOUT;
  SF_FIL_ACQUIRE("sf_read_at");
  SfStatus st = SF_OK;
  FIL* f = &s_fil[0];
  if (f_open(f, path, FA_READ) != FR_OK) st = SF_ERR_OPEN;
  else {
    if (!rd_at(f, off, buf, len)) st = SF_ERR_READ;
    (void)f_close(f);
  }
  SF_FIL_RELEASE();
  return st;
}

/* ---- sf_second_keep / sf_second_clear --------------------------------------------------------------- */
/* Remove a name; "no file" is fine. */
static bool drop_name(const char* nm) {
  FRESULT fr = f_unlink(nm);
  return fr == FR_OK || fr_absent(fr);
}

SP_NOINLINE static SfStatus drop_record(const char* path) {
  char rec[SF_PATH_MAX];
  if (!ss_name(path, rec, sizeof rec, ".rec")) return SF_ERR_LAYOUT;
  return drop_name(rec) ? SF_OK : SF_ERR_WRITE;
}

SP_NOINLINE static SfStatus keep_rename(const char* path) {
  char copy[SF_PATH_MAX];
  char kept[SF_PATH_MAX];
  if (!ss_name(path, copy, sizeof copy, ".sav") || !ss_name(path, kept, sizeof kept, ".kept.sav")) return SF_ERR_LAYOUT;
  FRESULT fr = f_stat(copy, 0);                               /* no FILINFO: this frame already holds two paths */
  if (fr_absent(fr)) return SF_ERR_SIZE;                      /* no copy: nothing to keep */
  if (fr != FR_OK) return SF_ERR_OPEN;
  SfStatus st = sf_alias_heal(kept, copy);                    /* the unlink frees kept's chain: not if the copy owns it */
  if (st != SF_OK) return st;
  if (!drop_name(kept)) return SF_ERR_WRITE;
  if (f_rename(copy, kept) != FR_OK) return SF_ERR_RENAME;
  if (f_stat(copy, 0) != FR_NO_FILE || f_stat(kept, 0) != FR_OK) return SF_ERR_RENAME;   /* did it land? */
  return SF_OK;
}

SfStatus sf_second_keep(const char* path) {
  if (!path) return SF_ERR_LAYOUT;
  SfStatus st = keep_rename(path);
  if (st == SF_ERR_SIZE) return SF_OK;
  if (st != SF_OK) return st;
  return drop_record(path);
}

SP_NOINLINE static void clear_copies(const char* path) {
  char copy[SF_PATH_MAX];
  char kept[SF_PATH_MAX];
  if (!ss_name(path, copy, sizeof copy, ".sav") || !ss_name(path, kept, sizeof kept, ".kept.sav")) return;
  if (sf_alias_heal(kept, copy) != SF_OK) return;             /* a twin pair freed twice would corrupt the FAT */
  (void)drop_name(copy);
  (void)drop_name(kept);
}

void sf_second_clear(const char* path) {
  if (!path) return;
  clear_copies(path);
  (void)drop_record(path);
}

bool sf_second_there(const char* path) {
  char copy[SF_PATH_MAX];
  if (!path || !ss_name(path, copy, sizeof copy, ".sav")) return false;
  return !fr_absent(f_stat(copy, 0));
}

/* ---- sf_second_save -------------------------------------------------------------------------------- */
/* Step a: a record of another trainer's save under this path: keep that copy aside. */
SP_NOINLINE static SfStatus save_keep_other(const char* path, const uint8_t* img, uint32_t len) {
  SsPlan pl;
  SfStatus st = rec_load(path, &pl);
  if (st == SF_ERR_READ) st = rec_load(path, &pl);            /* once more; a dead sector then: owner unknown, keep it aside */
  if (st == SF_ERR_SIZE) return SF_OK;
  if (st != SF_OK && st != SF_ERR_READ) return st;
  if (st == SF_OK && ss_rec_tid(s_bufb) == ss_trainer_id(img, len)) return SF_OK;
  log_line("second: the copy is another trainer's, keeping it aside");
  return sf_second_keep(path);
}

/* Step b: the record into s_bufb, from .sav as it is now. *piece = the plan's piece size (1024 without a plan). */
SP_NOINLINE static SfStatus save_plan(const char* path, const uint8_t* img, uint32_t len, int slot, bool shadow,
                                      uint32_t* piece) {
  SsPlan pl;
  *piece = 1024u;
  if (!ss_plan_begin(&pl, img, len, slot, shadow)) { ss_rec_noplan(s_bufb, path, img, len); return SF_OK; }
  FIL* f = &s_fil[0];
  FRESULT fr = f_open(f, path, FA_READ);
  if (fr_absent(fr)) { ss_rec_noplan(s_bufb, path, img, len); return SF_OK; }
  if (fr != FR_OK) return SF_ERR_READ;
  if (f_size(f) < (FSIZE_t)pl.len) {
    (void)f_close(f);
    ss_rec_noplan(s_bufb, path, img, len);
    return SF_OK;
  }
  memset(s_bufb, 0, SS_REC_BYTES);
  SfStatus st = SF_OK;
  for (unsigned p = 0; p < pl.len / pl.piece && st == SF_OK; p++) {
    if (!rd_at(f, p * pl.piece, s_cmp, pl.piece)) st = SF_ERR_READ;
    else ss_plan_old(&pl, s_bufb, img, p, s_cmp);
  }
  (void)f_close(f);
  if (st != SF_OK) return st;
  ss_plan_end(&pl, s_bufb, path, img);
  *piece = pl.piece;
  return SF_OK;
}

/* Does the open file differ from img[0..len)? Writes the differing chunks when `write`. */
static SfStatus copy_walk(FIL* f, const uint8_t* img, uint32_t len, uint32_t piece, bool write) {
  for (uint32_t off = 0; off < len; off += piece) {
    uint32_t n = len - off < piece ? len - off : piece;
    if (!rd_at(f, off, s_cmp, n)) return SF_ERR_READ;
    if (memcmp(s_cmp, img + off, n) == 0) continue;
    if (!write) return SF_ERR_VERIFY;
    if (!wr_at(f, off, img + off, n)) return SF_ERR_WRITE;
  }
  return SF_OK;
}

/* Create the folders and write the copy whole. */
static SfStatus copy_create(const char* nm, const uint8_t* img, uint32_t len) {
  char dir[sizeof SS_DIR];
  memcpy(dir, SS_DIR, sizeof dir);                            /* "/PokeDNA/second/" */
  dir[sizeof SS_DIR - 2] = 0;
  char* cut = strrchr(dir, '/');
  if (!cut) return SF_ERR_LAYOUT;
  *cut = 0;
  FRESULT fr = f_mkdir(dir);                                  /* "/PokeDNA" */
  if (fr != FR_OK && fr != FR_EXIST) return SF_ERR_WRITE;
  *cut = '/';
  fr = f_mkdir(dir);
  if (fr != FR_OK && fr != FR_EXIST) return SF_ERR_WRITE;
  FIL* f = &s_fil[1];
  if (f_open(f, nm, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return SF_ERR_OPEN;
  UINT bw = 0;
  fr = f_write(f, img, len, &bw);
  FRESULT fc = f_close(f);
  return (fr == FR_OK && bw == len && fc == FR_OK) ? SF_OK : SF_ERR_WRITE;
}

/* Step c: the copy holds img, checked. In place (no create flag) when a copy of this size exists. Own frame. */
SP_NOINLINE static SfStatus save_copy(const char* path, const uint8_t* img, uint32_t len, uint32_t piece) {
  char nm[SF_PATH_MAX];
  if (!ss_name(path, nm, sizeof nm, ".sav")) return SF_ERR_LAYOUT;
  SfStatus st = sf_alias_heal(nm, nm);                        /* before any write: a twin would change too */
  if (st != SF_OK) return st;
  uint32_t have = 0;
  st = size_of(nm, &have);
  if (st != SF_OK && st != SF_ERR_SIZE) return st;
  FIL* f = &s_fil[1];
  if (st == SF_OK && have == len) {
    if (f_open(f, nm, FA_READ | FA_WRITE) != FR_OK) return SF_ERR_OPEN;
    st = copy_walk(f, img, len, piece, true);
    if (f_close(f) != FR_OK && st == SF_OK) st = SF_ERR_WRITE;
    if (st == SF_ERR_READ) st = copy_create(nm, img, len);    /* a dead sector in the old copy must not block every save */
  } else {
    st = copy_create(nm, img, len);
  }
  if (st != SF_OK) return st;
  if (f_open(f, nm, FA_READ) != FR_OK) return SF_ERR_OPEN;
  st = (f_size(f) == (FSIZE_t)len) ? copy_walk(f, img, len, piece, false) : SF_ERR_VERIFY;
  (void)f_close(f);
  return st;
}

/* Step d: the record, 1 KiB in place, read back. The old record stays good until this one replaces it. */
SP_NOINLINE static SfStatus save_record(const char* path) {
  char nm[SF_PATH_MAX];
  if (!ss_name(path, nm, sizeof nm, ".rec")) return SF_ERR_LAYOUT;
  FIL* f = &s_fil[1];
  if (f_open(f, nm, FA_READ | FA_WRITE | FA_OPEN_ALWAYS) != FR_OK) return SF_ERR_OPEN;
  SfStatus st = wr_at(f, 0, s_bufb, SS_REC_BYTES) ? SF_OK : SF_ERR_WRITE;
  if (f_close(f) != FR_OK && st == SF_OK) st = SF_ERR_WRITE;
  if (st != SF_OK) return st;
  if (f_open(f, nm, FA_READ) != FR_OK) return SF_ERR_OPEN;
  if (!rd_at(f, 0, s_cmp, SS_REC_BYTES)) st = SF_ERR_READ;
  else if (memcmp(s_cmp, s_bufb, SS_REC_BYTES) != 0) st = SF_ERR_VERIFY;
  (void)f_close(f);
  return st;
}

SfStatus sf_second_save(const char* path, const uint8_t* img, uint32_t len, int slot, bool shadow) {
  if (!path || !img || len == 0) return SF_ERR_LAYOUT;
  SF_FIL_ACQUIRE("sf_second_save");
  uint32_t piece = 1024u;
  SfStatus st = save_keep_other(path, img, len);
  if (st == SF_OK) st = save_plan(path, img, len, slot, shadow, &piece);
  if (st == SF_OK) st = save_copy(path, img, len, piece);
  if (st == SF_OK) st = save_record(path);
  SF_FIL_RELEASE();
  if (st != SF_OK) log_line("second: save failed: %s", sf_status_str(st));
  return st;
}

/* ---- the ops engine -------------------------------------------------------------------------------- */
typedef struct {
  const SsPlan* pl;
  const char* path;        /* the .sav */
  const uint8_t* img;      /* source in RAM, or NULL: the source is s_fil[1] (the copy) */
  uint32_t srclen;         /* source length (may carry a Game Boy clock tail) */
  uint32_t savlen;         /* the .sav's size */
  bool repair;             /* repair form of S; an unreadable .sav piece counts as different */
  bool wrote;              /* a write to .sav was attempted */
  bool done[2];            /* F(m) has run in this pass */
  uint32_t oldcrc0;        /* repair, Gen 2: the record's old CRC of mark 0's piece */
} Run;

static unsigned grp_of(const SsPlan* pl, unsigned p) { return (pl->grp[p >> 2] >> ((p & 3u) * 2u)) & 3u; }
static unsigned pieces(const SsPlan* pl) { return pl->len / pl->piece; }

/* n source bytes at off into s_bufb. */
static bool src_load(Run* r, uint32_t off, uint32_t n) {
  if (r->img) { memcpy(s_bufb, r->img + off, n); return true; }
  return rd_at(&s_fil[1], off, s_bufb, n);
}

/* n bytes of .sav at off into s_cmp. A failed read leaves a FIL that refuses everything after it: open it again. */
static bool sav_load(Run* r, uint32_t off, uint32_t n) {
  if (rd_at(&s_fil[0], off, s_cmp, n)) return true;
  (void)f_close(&s_fil[0]);
  (void)f_open(&s_fil[0], r->path, FA_READ | FA_WRITE);
  return false;
}

static bool sav_put(Run* r, uint32_t off, const void* src, uint32_t n) {
  r->wrote = true;
  return wr_at(&s_fil[0], off, src, n);
}

/* Do all the pieces mark m guards already equal the source? (Gen 3: group 1; Gen 1: all; Gen 2: mark 0 group 0,
 * mark 1 groups 1 and 2.) Unreadable counts as different. */
static bool guarded_equal(Run* r, unsigned m) {
  const SsPlan* pl = r->pl;
  for (unsigned p = 0; p < pieces(pl); p++) {
    unsigned g = grp_of(pl, p);
    if (pl->kind == SS_G3 && g != 1u) continue;
    if ((pl->kind == SS_G2_GS || pl->kind == SS_G2_CRYSTAL) && (m == 0 ? g != 0u : g == 0u)) continue;
    if (!src_load(r, p * pl->piece, pl->piece) || !sav_load(r, p * pl->piece, pl->piece)) return false;
    if (memcmp(s_cmp, s_bufb, pl->piece) != 0) return false;
  }
  return true;
}

/* S(m). Plain form: the one 512-byte sector holding the mark, spoiled. Mark 1 (the Gen 2 primary sum) shares its
 * sector with the start of the active box, and the backup turns good before F(1): so its rest is already the NEW one. */
static bool spoil_plain(Run* r, unsigned m) {
  const SsPlan* pl = r->pl;
  uint32_t sec = pl->mark[m] & ~(SP_SECTOR - 1u);
  if (m == 1u) {
    if (!src_load(r, sec, SP_SECTOR)) return false;
    memcpy(s_bufb + (pl->mark[m] - sec), pl->spoil[m], pl->marklen);
    return sav_put(r, sec, s_bufb, SP_SECTOR);
  }
  if (!sav_load(r, sec, SP_SECTOR)) return false;
  memcpy(s_cmp + (pl->mark[m] - sec), pl->spoil[m], pl->marklen);
  return sav_put(r, sec, s_cmp, SP_SECTOR);
}

/* S(m). Repair form: nothing to do when the guarded pieces are already new or the mark is already spoiled; else the
 * WHOLE mark piece from the new image, spoiled (a sector left as noise by a cut is written whole again). Gen 2 mark 0
 * still OLD: the plain form, because the old primary still loads and the piece may hold the end of a box. */
static bool spoil_repair(Run* r, unsigned m) {
  const SsPlan* pl = r->pl;
  uint32_t off = (pl->mark[m] / pl->piece) * pl->piece, in = pl->mark[m] - off;
  if (guarded_equal(r, m)) return true;
  if (sav_load(r, off, pl->piece)) {
    if (memcmp(s_cmp + in, pl->spoil[m], pl->marklen) == 0) return true;
    if (m == 0 && pl->nmark == 2 && ss_piece_crc(pl, off / pl->piece, s_cmp) == r->oldcrc0) return spoil_plain(r, 0);
  }
  if (!src_load(r, off, pl->piece)) return false;
  memcpy(s_bufb + in, pl->spoil[m], pl->marklen);
  return sav_put(r, off, s_bufb, pl->piece);
}

/* P(g): the pieces of group g that differ, mark pieces excepted. */
static bool put_group(Run* r, unsigned g) {
  const SsPlan* pl = r->pl;
  for (unsigned p = 0; p < pieces(pl); p++) {
    uint32_t off = p * pl->piece;
    if (grp_of(pl, p) != g || ss_mark_of_piece(pl, p) >= 0) continue;
    if (!src_load(r, off, pl->piece)) return false;
    bool got = sav_load(r, off, pl->piece);
    if (!got && !r->repair) return false;
    if (got && memcmp(s_cmp, s_bufb, pl->piece) == 0) continue;
    if (!sav_put(r, off, s_bufb, pl->piece)) return false;
  }
  return true;
}

/* V(g): read group g back; a mark piece whose F has not run yet is skipped. */
static bool verify_group(Run* r, unsigned g) {
  const SsPlan* pl = r->pl;
  for (unsigned p = 0; p < pieces(pl); p++) {
    uint32_t off = p * pl->piece;
    int m = ss_mark_of_piece(pl, p);
    if (grp_of(pl, p) != g || (m >= 0 && !r->done[m])) continue;
    if (!src_load(r, off, pl->piece) || !sav_load(r, off, pl->piece)) return false;
    if (memcmp(s_cmp, s_bufb, pl->piece) != 0) return false;
  }
  return true;
}

/* F(m): the whole piece holding mark m, from the new image. */
static bool fix_mark(Run* r, unsigned m) {
  const SsPlan* pl = r->pl;
  uint32_t off = (pl->mark[m] / pl->piece) * pl->piece;
  if (!src_load(r, off, pl->piece) || !sav_put(r, off, s_bufb, pl->piece)) return false;
  r->done[m] = true;
  return true;
}

static bool run_ops(Run* r) {
  const SsPlan* pl = r->pl;
  for (unsigned i = 0; i < pl->nop && i < SS_OPS_MAX; i++) {
    unsigned arg = pl->op[i].arg;
    bool ok = false;
    switch (pl->op[i].op) {
      case SS_OP_S: ok = r->repair ? spoil_repair(r, arg) : spoil_plain(r, arg); break;
      case SS_OP_P: ok = put_group(r, arg); break;
      case SS_OP_V: ok = verify_group(r, arg); break;
      case SS_OP_F: ok = fix_mark(r, arg); break;
      default: break;
    }
    if (!ok) return false;
  }
  return true;
}

/* The clock tail (bytes past the plan length), after the last F, only where the file already has room. */
static uint32_t tail_len(const Run* r) {
  return (r->srclen > r->pl->len && r->savlen >= r->srclen) ? r->srclen - r->pl->len : 0;
}
static bool put_tail(Run* r) {
  uint32_t n = tail_len(r);
  if (n == 0) return true;
  if (!src_load(r, r->pl->len, n)) return false;
  bool got = sav_load(r, r->pl->len, n);
  if (got && memcmp(s_cmp, s_bufb, n) == 0) return true;
  if (!got && !r->repair) return false;
  return sav_put(r, r->pl->len, s_bufb, n);
}

/* Everything read back off the card. */
static bool sav_is_source(Run* r) {
  const SsPlan* pl = r->pl;
  for (unsigned p = 0; p < pieces(pl); p++) {
    uint32_t off = p * pl->piece;
    if (!src_load(r, off, pl->piece) || !sav_load(r, off, pl->piece)) return false;
    if (memcmp(s_cmp, s_bufb, pl->piece) != 0) return false;
  }
  uint32_t n = tail_len(r);
  if (n == 0) return true;
  if (!src_load(r, pl->len, n) || !sav_load(r, pl->len, n)) return false;
  return memcmp(s_cmp, s_bufb, n) == 0;
}

/* One pass: open, ops, tail, close, reopen, compare. */
static SfStatus run_pass(Run* r) {
  r->done[0] = r->done[1] = false;
  if (f_open(&s_fil[0], r->path, FA_READ | FA_WRITE) != FR_OK) return SF_ERR_OPEN;
  SfStatus st = (run_ops(r) && put_tail(r)) ? SF_OK : SF_ERR_WRITE;
  if (f_close(&s_fil[0]) != FR_OK && st == SF_OK) st = SF_ERR_WRITE;
  if (st != SF_OK) return st;
  if (f_open(&s_fil[0], r->path, FA_READ) != FR_OK) return SF_ERR_OPEN;
  if (!sav_is_source(r)) st = SF_ERR_VERIFY;
  (void)f_close(&s_fil[0]);
  return st;
}

/* A torn rename of our own can leave <path>.wip or <path>.tmp on the .sav's chain: that name goes, the .sav stays. */
SP_NOINLINE static SfStatus drop_scratch_twin(const char* path) {
  char nm[SF_PATH_MAX];
  size_t n = strlen(path);
  if (n + 5u > sizeof nm) return SF_ERR_LAYOUT;
  memcpy(nm, path, n);
  memcpy(nm + n, ".wip", 5);
  SfStatus st = sf_alias_heal(nm, path);
  if (st != SF_OK) return st;
  memcpy(nm + n, ".tmp", 5);
  return sf_alias_heal(nm, path);
}

/* The .sav is ready to be written in place: the only name on its chain (else SF_ERR_ALIAS and nothing is removed),
 * present and at least plan-length long (else SF_ERR_SIZE). */
static SfStatus sav_ready(Run* r) {
  SfStatus st = sf_alias_twin(r->path);
  if (st == SF_ERR_ALIAS) {
    st = drop_scratch_twin(r->path);
    if (st == SF_OK) st = sf_alias_twin(r->path);
  }
  if (st != SF_OK) return st;
  st = size_of(r->path, &r->savlen);
  if (st != SF_OK) return st;
  return r->savlen >= r->pl->len ? SF_OK : SF_ERR_SIZE;
}

/* ---- sf_put_in_place ------------------------------------------------------------------------------- */
/* The plain pass, then on a failure the repair pass. */
static SfStatus run_twice(Run* r) {
  SfStatus st = run_pass(r);
  if (st == SF_OK) return SF_OK;
  log_line("second: in-place write failed (%s), repairing", sf_status_str(st));
  r->repair = true;
  st = run_pass(r);
  if (st == SF_OK) return SF_OK;
  return r->wrote ? SF_ERR_TORN : st;
}

static SfStatus put_locked(const char* path, const uint8_t* img, uint32_t len) {
  SsPlan pl;
  SfStatus st = rec_load(path, &pl);
  if (st != SF_OK) return st;
  if (pl.nop == 0 || !rec_len_ok(pl.len, len) || ss_rec_imgcrc(s_bufb) != jrn_crc32_update(0, img, pl.len))
    return SF_ERR_SIZE;                                       /* the record is not of this image */
  Run r = {0};
  r.pl = &pl; r.path = path; r.img = img; r.srclen = len;
  if (pl.nmark == 2) r.oldcrc0 = ss_rec_piece_crc(s_bufb, pl.mark[0] / pl.piece);
  st = sav_ready(&r);
  if (st == SF_ERR_ALIAS || (st == SF_OK && r.savlen < len)) st = SF_ERR_SIZE;   /* a chain of its own / room for the tail */
  if (st != SF_OK) return st;
  return run_twice(&r);
}

SfStatus sf_put_in_place(const char* path, const uint8_t* img, uint32_t len) {
  if (!path || !img || len == 0) return SF_ERR_LAYOUT;
  SF_FIL_ACQUIRE("sf_put_in_place");
  SfStatus st = put_locked(path, img, len);
  SF_FIL_RELEASE();
  if (st != SF_OK) log_line("second: put in place: %s", sf_status_str(st));
  return st;
}

/* ---- the copy, opened and proven whole -------------------------------------------------------------- */
/* Opens the copy on s_fil[1] when it is `len` bytes (0: any length the record allows) and its first pl->len bytes have
 * the record's CRC. s_bufb must still hold the record. *copylen = its size. Own frame: one path buffer. */
SP_NOINLINE static bool copy_open(const char* path, const SsPlan* pl, uint32_t len, uint32_t* copylen) {
  char nm[SF_PATH_MAX];
  if (!ss_name(path, nm, sizeof nm, ".sav")) return false;
  FIL* f = &s_fil[1];
  if (f_open(f, nm, FA_READ) != FR_OK) return false;
  uint32_t have = (uint32_t)f_size(f), crc = 0, off = 0;
  bool ok = (len == 0 || have == len) && rec_len_ok(pl->len, have);
  while (ok && off < pl->len) {
    uint32_t n = pl->len - off < sizeof s_cmp ? pl->len - off : (uint32_t)sizeof s_cmp;
    ok = rd_at(f, off, s_cmp, n);
    if (ok) crc = jrn_crc32_update(crc, s_cmp, n);
    off += n;
  }
  if (ok && crc == ss_rec_imgcrc(s_bufb)) { *copylen = have; return true; }
  (void)f_close(f);
  return false;
}

/* ---- sf_second_check ------------------------------------------------------------------------------- */
/* The proof over .sav (s_fil[0]) and the copy (s_fil[1]); the record is in s_bufb.
 * Open item 2 (the piece of the write in flight is never checked) is accepted as is: the repair rewrites that piece. */
static bool prove(const char* path, const SsPlan* pl) {
  uint8_t cls[64];
  memset(cls, 0, sizeof cls);
  if (f_open(&s_fil[0], path, FA_READ) != FR_OK) return false;
  bool ok = true;
  for (unsigned p = 0; p < pieces(pl) && ok; p++) {
    uint32_t off = p * pl->piece;
    uint8_t newmark[2] = {0, 0};
    int m = ss_mark_of_piece(pl, p);
    if (!rd_at(&s_fil[1], off, s_cmp, pl->piece)) { ok = false; break; }
    uint32_t crc_new = ss_piece_crc(pl, p, s_cmp);
    if (m >= 0) memcpy(newmark, s_cmp + pl->mark[m] % pl->piece, pl->marklen);
    if (rd_at(&s_fil[0], off, s_cmp, pl->piece)) ss_proof_piece(pl, s_bufb, cls, p, s_cmp, crc_new, newmark);
    else {                                                    /* unreadable: class 0; a fresh FIL for the rest */
      (void)f_close(&s_fil[0]);
      ok = f_open(&s_fil[0], path, FA_READ) == FR_OK;
    }
  }
  (void)f_close(&s_fil[0]);
  return ok && ss_proof_end(pl, cls);
}

/* Does .sav already hold the copy (s_fil[1])? Then the copy offers nothing. Reuses s_bufb: the record is done with. */
static bool sav_is_copy(const char* path, const SsPlan* pl) {
  if (f_open(&s_fil[0], path, FA_READ) != FR_OK) return false;
  bool same = true;
  for (uint32_t off = 0; off < pl->len && same; off += 1024u)
    same = rd_at(&s_fil[1], off, s_bufb, 1024u) && rd_at(&s_fil[0], off, s_cmp, 1024u) && memcmp(s_bufb, s_cmp, 1024u) == 0;
  (void)f_close(&s_fil[0]);
  return same;
}

static SfSecond check_locked(const char* path, uint32_t len) {
  SsPlan pl;
  uint32_t copylen = 0;
  if (rec_load(path, &pl) != SF_OK || !rec_len_ok(pl.len, len)) return SF_SECOND_NONE;
  if (!copy_open(path, &pl, len, &copylen)) return SF_SECOND_NONE;
  SfSecond r = (pl.nop != 0 && prove(path, &pl)) ? SF_SECOND_PROOF : SF_SECOND_COPY;
  if (r == SF_SECOND_COPY && sav_is_copy(path, &pl)) r = SF_SECOND_NONE;
  (void)f_close(&s_fil[1]);
  return r;
}

SfSecond sf_second_check(const char* path, uint32_t len) {
  if (!path || s_fil_busy) return SF_SECOND_NONE;
  s_fil_busy = true;
  SfSecond r = check_locked(path, len);
  SF_FIL_RELEASE();
  return r;
}

/* ---- sf_second_repair ------------------------------------------------------------------------------ */
static SfStatus repair_locked(const char* path) {
  SsPlan pl;
  Run r = {0};
  SfStatus st = rec_load(path, &pl);
  if (st != SF_OK) return st;
  if (pl.nop == 0) return SF_ERR_PARSE;
  if (pl.nmark == 2) r.oldcrc0 = ss_rec_piece_crc(s_bufb, pl.mark[0] / pl.piece);
  if (!copy_open(path, &pl, 0, &r.srclen)) return SF_ERR_VERIFY;   /* never write from a copy that is not the record's */
  r.pl = &pl; r.path = path; r.repair = true;
  st = sav_ready(&r);
  if (st == SF_OK) st = run_pass(&r);
  (void)f_close(&s_fil[1]);
  if (st == SF_OK) return SF_OK;
  return r.wrote ? SF_ERR_TORN : st;
}

SfStatus sf_second_repair(const char* path) {
  if (!path) return SF_ERR_LAYOUT;
  SF_FIL_ACQUIRE("sf_second_repair");
  SfStatus st = repair_locked(path);
  SF_FIL_RELEASE();
  log_line("second: repair: %s", sf_status_str(st));
  return st;
}

/* ---- sf_second_restore ----------------------------------------------------------------------------- */
/* The copy into buf, checked against the record. *slot = the edited Gen 3 slot, -1 when the record has no plan. */
SP_NOINLINE static SfStatus restore_load(const char* path, uint8_t* buf, uint32_t cap, uint32_t* len, int* slot) {
  SsPlan pl;
  SfStatus st = rec_load(path, &pl);
  if (st != SF_OK) return st;
  *slot = pl.nop ? (int)pl.slot : -1;
  if (!copy_open(path, &pl, 0, len)) return SF_ERR_VERIFY;
  if (*len > cap) st = SF_ERR_SIZE;
  else if (!rd_at(&s_fil[1], 0, buf, *len)) st = SF_ERR_READ;
  else if (jrn_crc32_update(0, buf, pl.len) != ss_rec_imgcrc(s_bufb)) st = SF_ERR_VERIFY;
  (void)f_close(&s_fil[1]);
  return st;
}

/* Gen 3: the other slot is written first, piece by piece. Spoil the signature of its LAST section, so that no half of it
 * loads: P(0) puts that piece right at the very end. */
static bool hide_other_slot(Run* r) {
  uint32_t sec = (uint32_t)(1u - r->pl->slot) * 0xE000u + 0xDE00u;                 /* the last 512 bytes of the slot */
  if (f_open(&s_fil[0], r->path, FA_READ | FA_WRITE) != FR_OK) return false;
  bool ok = sav_load(r, sec, SP_SECTOR);
  if (ok) { s_cmp[0x1F8] = 0x5A; ok = sav_put(r, sec, s_cmp, SP_SECTOR); }         /* +0xFF8: low byte of the signature */
  return f_close(&s_fil[0]) == FR_OK && ok;
}

/* buf into a long-enough .sav by the ordinary ops, planned afresh from what .sav holds now, so that a cut leaves a .sav
 * that does not load instead of a mixed one. Record and copy on the card stay as they are. SF_ERR_SIZE: absent, shorter,
 * unreadable, a second name, or no order known for it: write the file whole. */
SP_NOINLINE static SfStatus restore_put(const char* path, const uint8_t* buf, uint32_t len, int slot) {
  SsPlan pl;
  Run r = {0};
  uint32_t piece = 0;
  if (slot < 0) return SF_ERR_SIZE;
  SfStatus st = save_plan(path, buf, len, slot, len == 131072u, &piece);
  if (st != SF_OK || !ss_rec_check(s_bufb, path, ss_rec_len(s_bufb), &pl) || pl.nop == 0) return SF_ERR_SIZE;
  if (pl.nmark == 2) r.oldcrc0 = ss_rec_piece_crc(s_bufb, pl.mark[0] / pl.piece);
  r.pl = &pl; r.path = path; r.img = buf; r.srclen = len;
  st = sav_ready(&r);
  if (st == SF_ERR_ALIAS || (st == SF_OK && r.savlen < len)) st = SF_ERR_SIZE;
  if (st != SF_OK) return st;
  if (pl.shadow && !hide_other_slot(&r)) return r.wrote ? SF_ERR_TORN : SF_ERR_SIZE;
  return run_twice(&r);
}

SfStatus sf_second_restore(const char* path, uint8_t* buf, uint32_t cap) {
  if (!path || !buf) return SF_ERR_LAYOUT;
  SF_FIL_ACQUIRE("sf_second_restore");
  uint32_t len = 0;
  int slot = -1;
  SfStatus st = restore_load(path, buf, cap, &len, &slot);
  bool loaded = st == SF_OK;
  if (loaded) st = restore_put(path, buf, len, slot);
  SF_FIL_RELEASE();
  if (loaded && st == SF_ERR_SIZE) st = sf_write_verified(path, buf, len);   /* absent or shorter .sav */
  log_line("second: restore: %s", sf_status_str(st));
  return st;
}

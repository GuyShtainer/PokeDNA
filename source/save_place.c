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
  FILINFO fno;
  if (!ss_name(path, copy, sizeof copy, ".sav") || !ss_name(path, kept, sizeof kept, ".kept.sav")) return SF_ERR_LAYOUT;
  FRESULT fr = f_stat(copy, &fno);
  if (fr_absent(fr)) return SF_ERR_SIZE;                      /* no copy: nothing to keep */
  if (fr != FR_OK) return SF_ERR_OPEN;
  SfStatus st = sf_alias_heal(kept, copy);                    /* the unlink frees kept's chain: not if the copy owns it */
  if (st != SF_OK) return st;
  if (!drop_name(kept)) return SF_ERR_WRITE;
  if (f_rename(copy, kept) != FR_OK) return SF_ERR_RENAME;
  if (f_stat(copy, &fno) != FR_NO_FILE || f_stat(kept, &fno) != FR_OK) return SF_ERR_RENAME;   /* did it land? */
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

/* ---- sf_second_save -------------------------------------------------------------------------------- */
/* Step a: a record of another trainer's save under this path: keep that copy aside. */
SP_NOINLINE static SfStatus save_keep_other(const char* path, const uint8_t* img, uint32_t len) {
  SsPlan pl;
  SfStatus st = rec_load(path, &pl);
  if (st == SF_ERR_SIZE) return SF_OK;
  if (st != SF_OK) return st;
  if (ss_rec_tid(s_bufb) == ss_trainer_id(img, len)) return SF_OK;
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


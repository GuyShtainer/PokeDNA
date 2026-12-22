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


/* rom_fil_read.c -- see rom_fil_read.h. Pure C: FatFs + log only (no tonc). */
#include "rom_fil_read.h"
#include "log.h"

bool romfil_stale(const FIL* fp) {
  if (!fp) return true;
  return !fp->obj.fs || !fp->obj.fs->fs_type || fp->obj.id != fp->obj.fs->id;
}

/* One seek (skipped when already there) + one read. Returns the FRESULT; a short
 * read (FR_OK, br != len) maps to FR_INVALID_PARAMETER so it never looks like a card error. */
static FRESULT rf_once(FIL* fp, uint32_t off, void* dst, uint32_t len, bool force_seek) {
  UINT br = 0;
  if (force_seek || off != fp->fptr) {
    FRESULT fr = f_lseek(fp, off);
    if (fr != FR_OK) return fr;
  }
  FRESULT fr = f_read(fp, dst, (UINT)len, &br);
  if (fr == FR_OK && br != len) return FR_INVALID_PARAMETER;   /* EOF short read: not a card error */
  return fr;
}

bool rom_fil_read(FIL* fp, uint32_t off, void* dst, uint32_t len,
                  uint8_t* retries, RomFilReopenFn reopen, void* rctx) {
  if (!fp || !dst || !retries) return false;
  bool force = false;
  if (romfil_stale(fp)) {
    if (!reopen || !reopen(rctx)) return false;
    log_line("rom: reopen after card re-mount");
    force = true;   /* a fresh handle sits at 0; seek unconditionally */
  }
  FRESULT fr = rf_once(fp, off, dst, len, force);
  if (fr == FR_OK) return true;
  if (fr != FR_DISK_ERR || *retries >= ROMFIL_DISKERR_MAX) return false;   /* FR_INT_ERR etc: never cleared */
  (*retries)++;
  log_line("rom: read error, retry %u of %u", (unsigned)*retries, (unsigned)ROMFIL_DISKERR_MAX);
  fp->err = 0;   /* drop the latch; the fastseek table stays valid */
  return rf_once(fp, off, dst, len, true) == FR_OK;
}

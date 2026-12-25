/* B571: the card side of the saved file of found places; see pdna_gbplaces.h. */
#include "pdna_gbplaces.h"

#ifndef PDNA_DELTA   /* the delta build has no card */

#include <string.h>

#include "ff.h"
#include "log.h"
#include "pdna_app.h"    /* PDNA_DIR, app_can_edit */
#include "savefile.h"

static const char* path_of(uint8_t gen) { return gen == 1u ? PDNA_DIR "/gbmap1.loc" : PDNA_DIR "/gbmap2.loc"; }

/* noinline: the FIL is gone before the ROM is opened. */
bool __attribute__((noinline)) gbplaces_read(uint8_t gen, GbPlaces* f) {
  FIL fp;
  UINT br = 0;
  memset(f, 0, sizeof *f);
  const FRESULT o = f_open(&fp, path_of(gen), FA_READ);
  if (o != FR_OK) return o == FR_NO_FILE || o == FR_NO_PATH;
  bool ok = true;
  if (f_size(&fp) == (FSIZE_t)sizeof *f && (f_read(&fp, f, sizeof *f, &br) != FR_OK || br != sizeof *f)) {
    memset(f, 0, sizeof *f);
    ok = false;
  }
  f_close(&fp);
  return ok;
}

void gbplaces_session_reset(void) { sf_cache_session_reset(); }

/* one "no second try" flag for every cache file (savefile.c) */
bool gbplaces_may_keep(bool edit_session) { return edit_session && !sf_cache_refused() && app_can_edit(); }

/* A failed write leaves FatFs a sector it cannot flush, and every later read fails (the ROM's too). The look for the
 * bytes re-mounts the card once when it cannot read it (savefile.c, at most 3 times in a session). */
static bool write_file(uint8_t gen, const GbPlaces* f) {
  if (sf_remount_count() >= 2u) return false;   /* as the settings: the last re-mount is for a SAVE */
  f_mkdir(PDNA_DIR);   /* ignore FR_EXIST */
  if (sf_write_verified(path_of(gen), (const uint8_t*)f, sizeof *f) == SF_OK) return true;
  sf_cache_refuse();
  (void)sf_where_are_the_bytes(path_of(gen), (const uint8_t*)f, sizeof *f);
  return false;
}

void __attribute__((noinline)) gbplaces_done(uint8_t gen, const GbPlaces* f, GbplHow how) {
  if (how == GBPL_USED) log_line("places: used");
  else if (how == GBPL_NOT_KEPT) log_line("places: not saved");
  else if (how == GBPL_PUT) log_line(gbplaces_may_keep(true) && write_file(gen, f) ? "places: saved" : "places: not saved");
}

#endif /* PDNA_DELTA */

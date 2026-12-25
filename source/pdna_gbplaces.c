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
void __attribute__((noinline)) gbplaces_read(uint8_t gen, GbPlaces* f) {
  FIL fp;
  UINT br = 0;
  memset(f, 0, sizeof *f);
  if (f_open(&fp, path_of(gen), FA_READ) != FR_OK) return;
  if (f_size(&fp) != (FSIZE_t)sizeof *f || f_read(&fp, f, sizeof *f, &br) != FR_OK || br != sizeof *f)
    memset(f, 0, sizeof *f);
  f_close(&fp);
}

void __attribute__((noinline)) gbplaces_done(uint8_t gen, const GbPlaces* f, GbplHow how) {
  if (how == GBPL_USED) log_line("places: used");
  else if (how == GBPL_NOT_KEPT) log_line("places: not saved");
  else if (how == GBPL_PUT) {
    bool wrote = false;
    if (app_can_edit()) {
      f_mkdir(PDNA_DIR);   /* ignore FR_EXIST */
      wrote = sf_write_verified(path_of(gen), (const uint8_t*)f, sizeof *f) == SF_OK;
    }
    log_line(wrote ? "places: saved" : "places: not saved");
  }
}

#endif /* PDNA_DELTA */

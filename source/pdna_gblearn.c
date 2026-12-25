/* B571: the level-up table's open over the card; see pdna_gblearn.h. */
#include "pdna_gblearn.h"

#include <string.h>

#include "ff.h"
#include "log.h"
#include "pdna_gbplaces.h"
#include "rom_gblearn_places.h"

/* The file is read into `scratch`, its few candidates go to the stack, and `scratch` is then the pass's buffer. */
static bool __attribute__((noinline)) saved_place(RomGbLearn* rl, uint8_t gen, uint32_t hash, uint32_t size,
                                                  const GblRom* rom, uint8_t* scratch, uint32_t len, GblPass* pass) {
  GblPlace p[GBPL_GAMES];
  GbPlaces* const f = (GbPlaces*)(void*)scratch;
  (void)gbplaces_read(gen, f);
  const uint32_t n = rom_gblearn_places_take(f, gen, hash, size, p);
  return n != 0u && rom_gblearn_open_places(rl, gen, rom->read, rom->ctx, size, p, n, scratch, len, pass);
}

/* False only when the ROM file did not open again after the write. */
static bool __attribute__((noinline)) keep_place(const RomGbLearn* rl, uint8_t gen, uint32_t hash, const GblRom* rom,
                                                 uint8_t* scratch, uint32_t len, GblPass* pass, bool edit_session) {
  GbPlaces* const f = (GbPlaces*)(void*)scratch;
  GbPlacesRec* const rec = (GbPlacesRec*)(void*)(scratch + sizeof *f);   /* behind the file: not on the write's stack */
  if (!gbplaces_may_keep(edit_session)) {
    gbplaces_done(gen, f, GBPL_NOT_KEPT);
    return true;
  }
  if (!gbl_pass(pass, rom->read, rom->ctx, rl->size, scratch, len)) return true;   /* no totals: nothing is kept */
  rom_gblearn_place_rec(rec, rl, hash, &pass->s);
  if (!gbplaces_read(gen, f)) {   /* unread is not empty: a write would drop the other games */
    gbplaces_done(gen, f, GBPL_NOT_KEPT);
    return true;
  }
  gbpl_put(f, gen, rec);
  FIL* const fil = (FIL*)rom->fil;
  if (fil) (void)f_close(fil);
  gbplaces_done(gen, f, GBPL_PUT);
  if (!fil) return true;
  memset(fil, 0, sizeof *fil);
  if (f_open(fil, rom->path, FA_READ) == FR_OK) return true;
  log_line("places: the rom did not open again");
  return false;
}

bool __attribute__((noinline)) gblearn_open(RomGbLearn* rl, uint8_t gen, uint32_t id_hash, uint32_t size,
                                            const GblRom* rom, uint8_t* scratch, uint32_t len, bool edit_session) {
  GblPass pass;
  memset(&pass, 0, sizeof pass);
  if (rom_gblearn_open_known(rl, gen, id_hash, rom->read, rom->ctx, size, scratch, len, &pass)) return true;
  if (GBPLACES_ON && saved_place(rl, gen, id_hash, size, rom, scratch, len, &pass)) {
    gbplaces_done(gen, (const GbPlaces*)(const void*)scratch, GBPL_USED);
    return true;
  }
  if (!rom_gblearn_open_buf(rl, gen, rom->read, rom->ctx, size, NULL, 0, scratch, len)) return false;
  if (!GBPLACES_ON || keep_place(rl, gen, id_hash, rom, scratch, len, &pass, edit_session)) return true;
  memset(rl, 0, sizeof *rl);   /* no file behind it: not an open table for a later call */
  return false;
}

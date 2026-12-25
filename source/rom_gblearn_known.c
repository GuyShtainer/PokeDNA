/* The built-in places of the level-up table (see rom_gblearn.h: rom_gblearn_open_known). Pure C. Its own file, so that
 * rom_gblearn.c stays linkable without rom_gbjoin.c's map modules. */
#include <string.h>

#include "rom_gbjoin.h"
#include "rom_gblearn.h"
#include "rom_gblearn_known.h"
#include "rom_gblearn_places.h"

bool gbl_pass(GblPass* p, GbReadFn read, void* ctx, uint32_t size, uint8_t* scratch, uint32_t len) {
  if (!p->tried) {
    GbReadGuard q = { read, ctx, 0 };
    p->tried = true;
    (void)gbj_file_sum_ok(&q, size, scratch, len, &p->s);
  }
  return p->s.done;
}

int __attribute__((noinline)) rom_gblearn_open_known(RomGbLearn* rl, uint8_t gen, uint32_t id_hash, GbReadFn read,
                                                     void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len,
                                                     GblPass* pass) {
  GblPass own;
  memset(&own, 0, sizeof own);
  if (!pass) pass = &own;
  if (!rl) return 0;
  memset(rl, 0, sizeof *rl);
  if (!read || !scratch || scratch_len < 2048u) return 0;
  for (uint32_t i = 0; i < ROM_GBLEARN_KNOWN_COUNT; i++) {
    const RomGbLearnKnownRow* row = &rom_gblearn_known[i];
    if (row->hash != id_hash || row->size != size) continue;
    if (rom_gblearn_open_buf(rl, gen, read, ctx, size, &row->off, row->bank, scratch, scratch_len) &&
        gbl_pass(pass, read, ctx, size, scratch, scratch_len) && pass->s.sum_ok && pass->s.b == row->mix)
      return 1;
    memset(rl, 0, sizeof *rl);
    return 0;
  }
  return 0;
}

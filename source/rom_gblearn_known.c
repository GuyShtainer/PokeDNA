/* The built-in places of the level-up table (see rom_gblearn.h: rom_gblearn_open_known). Pure C. Its own file, so that
 * rom_gblearn.c stays linkable without rom_gbjoin.c's map modules. */
#include <string.h>

#include "rom_gbjoin.h"
#include "rom_gblearn.h"
#include "rom_gblearn_known.h"

int __attribute__((noinline)) rom_gblearn_open_known(RomGbLearn* rl, uint8_t gen, uint32_t id_hash, GbReadFn read,
                                                     void* ctx, uint32_t size, uint8_t* scratch, uint32_t scratch_len) {
  if (!rl) return 0;
  memset(rl, 0, sizeof *rl);
  if (!read || !scratch || scratch_len < 2048u) return 0;
  for (uint32_t i = 0; i < ROM_GBLEARN_KNOWN_COUNT; i++) {
    const RomGbLearnKnownRow* row = &rom_gblearn_known[i];
    if (row->hash != id_hash || row->size != size) continue;
    GbReadGuard q = { read, ctx, 0 };
    uint32_t mix;
    if (rom_gblearn_open_at(rl, gen, read, ctx, size, row->off, row->bank) &&
        gbj_file_sum_ok(&q, size, scratch, scratch_len, &mix) && mix == row->mix)
      return 1;
    memset(rl, 0, sizeof *rl);
    return 0;
  }
  return 0;
}

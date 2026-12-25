/* B571: the level-up table's saved place; see rom_gblearn_places.h. Pure C. */
#include "rom_gblearn_places.h"

#include <string.h>

uint32_t rom_gblearn_places_take(const GbPlaces* f, uint8_t gen, uint32_t hash, uint32_t size, GblPlace out[GBPL_GAMES]) {
  uint32_t n = 0, from = 0;
  const GbPlacesRec* k;
  if (!out || !gbpl_ok(f, gen)) return 0;
  while (n < GBPL_GAMES && (k = gbpl_find(f, hash, size, &from)) != NULL)
    if (gbpl_learn_get(k, gen, size, &out[n].off, &out[n].bank)) {
      out[n].a = k->a;
      out[n].b = k->row.mix;
      n++;
    }
  return n;
}

int rom_gblearn_open_places(RomGbLearn* rl, uint8_t gen, GbReadFn read, void* ctx, uint32_t size, const GblPlace* p,
                            uint32_t n, uint8_t* scratch, uint32_t len, GblPass* pass) {
  if (!rl) return 0;
  memset(rl, 0, sizeof *rl);
  if (!read || !p || !scratch || len < 2048u || !pass) return 0;
  for (uint32_t i = 0; i < n && i < GBPL_GAMES; i++)
    if (rom_gblearn_open_buf(rl, gen, read, ctx, size, &p[i].off, p[i].bank, scratch, len) &&
        gbl_pass(pass, read, ctx, size, scratch, len) && pass->s.a == p[i].a && pass->s.b == p[i].b)
      return 1;
  memset(rl, 0, sizeof *rl);
  return 0;
}

void rom_gblearn_place_rec(GbPlacesRec* rec, const RomGbLearn* rl, uint32_t hash, const GbjFileSum* s) {
  memset(rec, 0, sizeof *rec);
  rec->row.hash = hash;
  rec->row.size = rl->size;
  rec->row.mix = s->b;
  rec->a = s->a;
  gbpl_learn_set(rec, rl->table_off, rl->data_bank);
}

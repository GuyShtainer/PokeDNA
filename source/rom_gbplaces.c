/* B571: the saved file of found places; see rom_gbplaces.h. Pure C. */
#include "rom_gbplaces.h"

#include <stddef.h>
#include <string.h>

static const uint8_t k_magic[4] = { 'P', 'D', 'G', 'P' };

static uint32_t checksum(const GbPlaces* f) {
  const uint8_t* const p = (const uint8_t*)f;
  uint32_t x = 0x811C9DC5u;   /* FNV-1a */
  for (uint32_t i = (uint32_t)offsetof(GbPlaces, spare); i < sizeof *f; i++) x = (x ^ p[i]) * 0x01000193u;
  return x;
}

void gbpl_seal(GbPlaces* f) { f->check = checksum(f); }

bool gbpl_ok(const GbPlaces* f, uint8_t gen) {
  if (!f || memcmp(f->magic, k_magic, sizeof k_magic) != 0 || f->version != GBPL_VERSION || f->gen != gen ||
      f->count > GBPL_GAMES || f->check != checksum(f))
    return false;
  for (uint32_t i = 0; i < sizeof f->spare; i++)
    if (f->spare[i] != 0u) return false;
  for (uint32_t i = 0; i < GBPL_GAMES; i++)
    if (f->rec[i].learn[GBPL_LEARN - 2u] != 0u || f->rec[i].learn[GBPL_LEARN - 1u] != 0u) return false;
  return true;
}

const GbPlacesRec* gbpl_find(const GbPlaces* f, uint32_t hash, uint32_t size, uint32_t* from) {
  for (uint32_t i = *from; i < f->count && i < GBPL_GAMES; i++)
    if (f->rec[i].row.hash == hash && f->rec[i].row.size == size) {
      *from = i + 1u;
      return &f->rec[i];
    }
  *from = GBPL_GAMES;
  return NULL;
}

static bool same_game(const GbPlacesRec* x, const GbPlacesRec* y) {
  return x->row.hash == y->row.hash && x->row.size == y->row.size && x->row.mix == y->row.mix && x->a == y->a;
}

void gbpl_put(GbPlaces* f, uint8_t gen, const GbPlacesRec* rec) {
  if (!gbpl_ok(f, gen)) {
    memset(f, 0, sizeof *f);
    memcpy(f->magic, k_magic, sizeof k_magic);
    f->version = GBPL_VERSION;
    f->gen = gen;
  }
  uint32_t at = 0;   /* the slot that is given up: the same game's, else the first free one, else the oldest */
  while (at < f->count && !same_game(&f->rec[at], rec)) at++;
  if (at == f->count && f->count < GBPL_GAMES) f->count++;
  if (at >= GBPL_GAMES) at = GBPL_GAMES - 1u;
  memmove(&f->rec[1], &f->rec[0], at * sizeof f->rec[0]);
  f->rec[0] = *rec;
  gbpl_seal(f);
}

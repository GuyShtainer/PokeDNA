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
    for (uint32_t k = GBPL_LEARN_USED; k < GBPL_LEARN; k++)
      if (f->rec[i].learn[k] != 0u) return false;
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

bool gbpl_has_row(const GbPlacesRec* r) {
  for (uint32_t j = 0; j < sizeof r->row.n; j++)
    if (r->row.n[j] != 0u) return true;
  return false;
}

static bool has_learn(const GbPlacesRec* r) {
  for (uint32_t k = 0; k < GBPL_LEARN; k++)
    if (r->learn[k] != 0u) return true;
  return false;
}

void gbpl_learn_set(GbPlacesRec* r, uint32_t off, uint8_t bank) {
  memset(r->learn, 0, sizeof r->learn);
  for (uint32_t k = 0; k < 4u; k++) r->learn[k] = (uint8_t)(off >> (8u * k));
  r->learn[4] = bank;
}

bool gbpl_learn_get(const GbPlacesRec* r, uint8_t gen, uint32_t size, uint32_t* off, uint8_t* bank) {
  const uint32_t table = 2u * (gen == 1u ? 190u : 251u);   /* the pointer table's bytes (rom_gblearn.h) */
  const uint32_t at = (uint32_t)r->learn[0] | ((uint32_t)r->learn[1] << 8) | ((uint32_t)r->learn[2] << 16) |
                      ((uint32_t)r->learn[3] << 24);
  if (!has_learn(r) || size < table || at > size - table) return false;
  if (r->learn[4] == 0u || (uint32_t)r->learn[4] >= size / 0x4000u) return false;
  *off = at;
  *bank = r->learn[4];
  return true;
}

/* In place and byte by byte: no record-sized buffer on a stack that already holds the write's chain. */
static void swap_rec(GbPlacesRec* x, GbPlacesRec* y) {
  uint8_t* const p = (uint8_t*)x;
  uint8_t* const q = (uint8_t*)y;
  for (uint32_t i = 0; i < sizeof *x; i++) {
    const uint8_t t = p[i];
    p[i] = q[i];
    q[i] = t;
  }
}

void gbpl_put(GbPlaces* f, uint8_t gen, const GbPlacesRec* rec) {
  if (!gbpl_ok(f, gen)) {
    memset(f, 0, sizeof *f);
    memcpy(f->magic, k_magic, sizeof k_magic);
    f->version = GBPL_VERSION;
    f->gen = gen;
  }
  uint32_t at = 0;
  while (at < f->count && !same_game(&f->rec[at], rec)) at++;
  if (at < f->count) {   /* the same ROM: the half `rec` does not bring stays */
    if (gbpl_has_row(rec)) f->rec[at].row = rec->row;
    if (has_learn(rec)) memcpy(f->rec[at].learn, rec->learn, sizeof rec->learn);
  } else {               /* a new one: the first free slot, else the oldest's */
    if (f->count < GBPL_GAMES) f->count++;
    at = (uint32_t)f->count - 1u;
    f->rec[at] = *rec;
  }
  for (uint32_t i = at; i > 0u && i < GBPL_GAMES; i--) swap_rec(&f->rec[i - 1u], &f->rec[i]);
  gbpl_seal(f);
}

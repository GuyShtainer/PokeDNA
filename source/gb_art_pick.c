/* gb_art_pick.c -- see gb_art_pick.h. Pure C: no tonc, no FatFs, no flashcartio. */
#include <string.h>
#include "gb_art_pick.h"

uint8_t gbas_title_hash(const uint8_t t[GBAS_TITLE_LEN]) {
  uint32_t h = 2166136261u;                       /* FNV-1a over the title bytes */
  for (uint32_t i = 0; i < GBAS_TITLE_LEN; i++) { h ^= t[i]; h *= 16777619u; }
  uint8_t r = (uint8_t)(h ^ (h >> 8) ^ (h >> 16) ^ (h >> 24));
  return r ? r : 1u;
}

bool gbas_src_title_hash(const GbasSrc* s, uint8_t* out) {
  uint8_t t[GBAS_TITLE_LEN];
  if (!s || !out) return false;
  memset(t, 0, sizeof t);
  if (!gbas_read((void*)s, GBAS_TITLE_OFF, t, GBAS_TITLE_LEN)) return false;
  *out = gbas_title_hash(t);
  return true;
}

bool gbas_fused_pick(uint8_t gen, uint8_t want_hash, FusedGbSlice* out) {
  const uint8_t* base = 0;
  uint32_t size = 0;
  if (!out || (gen != FUSED_GB_ROM_GEN1 && gen != FUSED_GB_ROM_GEN2)) return false;
  if (!fused_gb_rom(gen, &base, &size) || !base) return false;
  if (size < GBAS_TITLE_OFF + GBAS_TITLE_LEN) return false;
  if (want_hash != 0 && gbas_title_hash(base + GBAS_TITLE_OFF) != want_hash) return false;
  out->base = base;
  out->size = size;
  return true;
}

bool gbas_choose(GbasSrc* s, uint8_t gen, uint8_t want_hash, GbasReadFn sd, void* sd_ctx) {
  if (!s) return false;
  memset(s, 0, sizeof *s);
  if (gbas_fused_pick(gen, want_hash, &s->slice)) { s->fused = 1; return true; }
  if (!sd) return false;
  s->sd = sd;
  s->sd_ctx = sd_ctx;
  return true;
}

void gbas_bind_sd(GbasSrc* s, GbasReadFn sd, void* sd_ctx) {
  if (!s) return;
  memset(s, 0, sizeof *s);
  s->sd = sd;
  s->sd_ctx = sd_ctx;
}

bool gbas_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const GbasSrc* s = (const GbasSrc*)ctx;
  if (!s || !dst) return false;
  if (s->fused) return fused_gb_slice_read((void*)&s->slice, off, dst, len);
  return s->sd ? s->sd(s->sd_ctx, off, dst, len) : false;
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A made-up 32 KiB Gen-1 cartridge for the level-up table's tests: one pointer table at 0x4000 (bank 1), every species
 * with one move. No game data. */
#ifndef GBSYNTH_H
#define GBSYNTH_H
#include <stdint.h>
#include <string.h>

#define GBSYNTH_SIZE  0x8000u
#define GBSYNTH_TABLE 0x4000u
#define GBSYNTH_BANK  1u

static void gbsynth_make(uint8_t d[GBSYNTH_SIZE]) {
  memset(d, 0, GBSYNTH_SIZE);
  memcpy(d + 0x134, "SYNTHETIC", 9);
  for (uint32_t i = 0; i < 190u; i++) {
    const uint32_t at = 0x4400u + 4u * i;
    d[GBSYNTH_TABLE + 2u * i] = (uint8_t)at;
    d[GBSYNTH_TABLE + 2u * i + 1u] = (uint8_t)(at >> 8);
    d[at + 1u] = 5u;                              /* no evolution; level 5 ... */
    d[at + 2u] = (uint8_t)(1u + i % 100u);        /* ... teaches this move; end */
  }
}

static uint32_t gbsynth_hash(const uint8_t* d) {   /* FNV-1a of 0x100..0x14F, RomGbSprite.id_hash */
  uint32_t x = 0x811C9DC5u;
  for (uint32_t i = 0x100u; i < 0x150u; i++) x = (x ^ d[i]) * 0x01000193u;
  return x;
}
#endif

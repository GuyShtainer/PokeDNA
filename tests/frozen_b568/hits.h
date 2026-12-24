#ifndef B568_HITS_H
#define B568_HITS_H
#include <stdint.h>

/* Where the FROZEN matchers hit, for the oracle test's mutations: up to `per` hits of each matcher. */
typedef struct { uint32_t at, look; } Hit;
typedef struct { int (*cb)(const uint8_t*); uint32_t look; } HitRule;

static inline unsigned b568_hits(const HitRule* rules, unsigned nrules, const uint8_t* rom, uint32_t n, Hit* out,
                                 unsigned max, unsigned per) {
  unsigned total = 0;
  for (unsigned k = 0; k < nrules; k++) {
    unsigned found = 0;
    for (uint32_t i = 0; i + rules[k].look <= n && found < per && total < max; i++)
      if (rules[k].cb(rom + i)) { out[total].at = i; out[total].look = rules[k].look; total++; found++; }
  }
  return total;
}

unsigned old_hits_gbui(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per);
unsigned old_hits_gbmap(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per);
unsigned old_hits_gbmap2(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per);
unsigned old_hits_gbtown(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per);
#endif

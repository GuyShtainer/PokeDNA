/* T2 (B562 S1): source/gb_legal_gen.c (tools/gen_gb_legal.py) against its own re-read of the four ROMs.
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gblegal_tbl_test.c \
 *      source/gb_legal_gen.c -o /tmp/hgbl && /tmp/hgbl
 *
 * 1 every (species, move) of the level-up tables of Red, Yellow, Gold, Crystal passes gbl_can_learn;
 * 2 no (species, level) of the grass, water and rod tables of the four ROMs is below gbl_floor;
 * 3 floors and the legal-pair CRC equal the anchors; spot floors;
 * 4 the five real Pokemon, breeding, catch bytes;  5 trades and out-of-range dex.
 * The C below reads the ROMs by its own code; it shares nothing with the generator but the offsets of the brief.
 * SKIPs (not passes) when the generated table or a ROM is absent. No name of any Pokemon, OT or nickname is stored. */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "gb_legal_tbl.h"

#define ROMS PDNA_ROMS "/gb"
static int g_check, g_fail;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); \
    printf("   [%d]\n", __LINE__); g_fail++; } } while (0)

static uint8_t* load(const char* name, long* n) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, name);
  FILE* f = fopen(path, "rb"); if (!f) return NULL;
  fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t* b = (uint8_t*)malloc((size_t)*n);
  if (!b || fread(b, 1, (size_t)*n, f) != (size_t)*n) { fclose(f); free(b); return NULL; }
  fclose(f); return b;
}
static uint32_t at(const uint8_t* r, uint32_t o) { return r[o] | ((uint32_t)r[o + 1] << 8); }
static uint32_t foff(uint32_t bank, uint32_t p) { return p < 0x4000 ? p : bank * 0x4000 + p - 0x4000; }

static long g_moves;
static void learn_ok(const char* rom, uint16_t dex, uint8_t mv) {
  g_moves++;
  CHECK(gbl_can_learn(dex, mv), "%s species %u move %u fails can_learn", rom, dex, mv);
}
static void slot_ok(const char* rom, uint16_t dex, uint8_t lv) {
  if (dex < 1 || dex > 251 || lv == 0) return;
  CHECK(lv >= gbl_floor(dex), "%s species %u level %u below floor %u", rom, dex, lv, gbl_floor(dex));
}

/* Gen 1: evolutions skipped, level-up moves counted per distinct species */
static void gen1_learn(const char* nm, const uint8_t* r, uint32_t i2d, uint32_t tab, long want) {
  long cnt = 0;
  for (int i = 0; i < 190; i++) {
    uint16_t dex = r[i2d + i]; if (!dex) continue;
    uint32_t p = foff(0x0E, at(r, tab + 2 * i));
    while (r[p]) p += r[p] == 1 ? 3 : r[p] == 2 ? 4 : 3;
    for (p++; r[p]; p += 2) { learn_ok(nm, dex, r[p + 1]); cnt++; }
  }
  CHECK(cnt == want, "%s level-up rows %ld, want %ld", nm, cnt, want);
}
static void gen2_learn(const char* nm, const uint8_t* r, uint32_t tab, long want) {
  long cnt = 0;
  for (uint16_t d = 1; d <= 251; d++) {
    uint32_t p = foff(0x10, at(r, tab + 2 * (d - 1)));
    while (r[p]) { uint8_t k = r[p]; p += k == 1 ? 3 : k == 5 ? 4 : 3; }
    for (p++; r[p]; p += 2) { learn_ok(nm, d, r[p + 1]); cnt++; }
  }
  CHECK(cnt == want, "%s level-up rows %ld, want %ld", nm, cnt, want);
}
static void gen1_wild(const char* nm, const uint8_t* r, uint32_t i2d, uint32_t tab, int maps) {
  for (int m = 0; m < maps; m++) {
    uint32_t p = foff(3, at(r, tab + 2 * m));
    for (int k = 0; k < 2; k++) {
      uint8_t rate = r[p++];
      if (!rate) continue;
      for (int s = 0; s < 10; s++) slot_ok(nm, r[i2d + r[p + 2 * s + 1] - 1], r[p + 2 * s]);
      p += 20;
    }
  }
}
static void gen1_rods(const uint8_t* r, uint32_t i2d, uint32_t good, uint32_t sup, bool yellow) {
  for (int k = 0; k < 2; k++) slot_ok("rod", r[i2d + r[good + 2 * k + 1] - 1], r[good + 2 * k]);
  if (yellow) {
    for (uint32_t p = sup; r[p] != 0xFF; p += 9)
      for (int k = 0; k < 4; k++) slot_ok("Yellow super rod", r[i2d + r[p + 1 + 2 * k] - 1], r[p + 2 + 2 * k]);
  } else {
    for (uint32_t p = sup; r[p] != 0xFF; p += 3) {
      uint32_t l = foff(3, at(r, p + 1));
      for (int k = 0; k < r[l]; k++) slot_ok("Red super rod", r[i2d + r[l + 2 + 2 * k] - 1], r[l + 1 + 2 * k]);
    }
  }
}
static void gen2_table(const char* nm, const uint8_t* r, uint32_t o, int rowlen, int first, int n) {
  for (uint32_t p = o; r[p] != 0xFF; p += (uint32_t)rowlen)
    for (int k = 0; k < n; k++) slot_ok(nm, r[p + first + 2 * k + 1], r[p + first + 2 * k]);
}

static const uint8_t k_floors[251] = {
5,16,32,5,16,36,5,16,36,3,4,7,3,4,7,2,7,36,2,6,2,7,4,10,3,3,5,10,2,16,16,2,16,16,5,5,5,5,3,3,2,13,5,14,14,5,24,5,10,2,
16,5,18,5,10,3,15,5,5,3,10,10,5,15,15,5,14,14,3,12,12,5,20,2,23,23,5,40,5,15,5,30,5,4,29,5,28,5,15,5,5,3,15,15,5,5,16,5,15,5,
23,5,5,5,12,20,20,5,5,16,5,35,5,5,5,5,20,5,10,5,5,5,5,20,15,14,5,5,5,15,5,5,5,5,5,5,5,5,40,5,40,5,5,50,50,50,5,10,55,70,
0,5,16,32,5,14,36,5,18,30,2,6,2,4,3,7,3,7,13,5,27,5,5,5,5,5,5,25,5,15,30,14,5,18,5,10,3,18,27,5,5,5,5,4,15,5,5,5,5,5,
5,5,5,5,31,2,5,5,5,15,5,5,5,5,5,2,25,5,38,5,33,5,5,25,5,5,5,5,24,20,2,25,5,5,5,5,20,5,5,5,5,5,40,40,40,5,20,55,40,40,0 };

static uint32_t crc_upd(uint32_t c, uint8_t b) {
  c ^= b; for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1))); return c;
}
static void pair_anchor(void) {
  uint32_t crc = 0xFFFFFFFFu; long pairs = 0;
  for (uint16_t d = 1; d <= 251; d++) {
    uint8_t cnt = 0;
    for (int m = 1; m <= 251; m++) cnt += gbl_can_learn(d, (uint8_t)m) ? 1 : 0;
    crc = crc_upd(crc, cnt); pairs += cnt;
    for (int m = 1; m <= 251; m++) if (gbl_can_learn(d, (uint8_t)m)) crc = crc_upd(crc, (uint8_t)m);
  }
  CHECK(pairs == 11348, "legal pairs %ld, want 11348", pairs);
  CHECK((crc ^ 0xFFFFFFFFu) == 0x4f56c813u, "pair CRC %08x, want 4f56c813", crc ^ 0xFFFFFFFFu);
}

static void floors_and_spots(void) {
  int sum = 0;
  for (int d = 1; d <= 251; d++) {
    CHECK(gbl_floor((uint16_t)d) == k_floors[d - 1], "floor of %d is %u, want %u", d, gbl_floor((uint16_t)d), k_floors[d - 1]);
    sum += gbl_floor((uint16_t)d);
  }
  CHECK(sum == 2969, "floor sum %d, want 2969", sum);
  CHECK(gbl_floor(149) == 55 && gbl_floor(248) == 55 && gbl_floor(150) == 70 && gbl_floor(26) == 3 &&
        gbl_floor(15) == 7 && gbl_floor(99) == 15, "spot floors (Dragonite, Tyranitar, Mewtwo, Raichu, Beedrill, Kingler)");
  CHECK(gbl_floor(151) == 0 && gbl_floor(251) == 0, "Mew and Celebi floors are 0");
}

static void five_pokemon_and_breed(void) {
  /* plan section 1: the real Pokemon a first run accused. Electrode at 23 meets its floor; Rapidash, Rhydon,
     Dodrio, Xatu are in-game trades (rows checked in trades()); Gen-1 trade species Electrode answers to 0x5D. */
  CHECK(23 >= gbl_floor(101), "Electrode L23 meets its floor %u", gbl_floor(101));
  CHECK(gbl_is_trade(78, 0, 0x9666, 15616) && gbl_is_trade(112, 0, 0x7766, 283) &&
        gbl_is_trade(85, 0, 0x7766, 283) && gbl_is_trade(178, 0, 0x9686, 15616), "Rapidash, Rhydon, Dodrio, Xatu trades");
  static const uint16_t no[12] = {144,145,146,150,151,201,243,244,245,249,250,251};
  int nb = 0;
  for (uint16_t d = 1; d <= 251; d++) {
    bool listed = false; for (int i = 0; i < 12; i++) listed |= no[i] == d;
    CHECK(gbl_can_breed(d) == !listed, "can_breed(%u)", d);
    nb += !gbl_can_breed(d);
  }
  CHECK(nb == 12, "exactly 12 cannot breed, got %d", nb);
  CHECK(gbl_catch_ok(25, 163) && gbl_catch_ok(94, 173) && gbl_catch_ok(149, 9) && gbl_catch_ok(149, 45), "catch bytes that are fine");
  CHECK(!gbl_catch_ok(16, 25) && gbl_catch_ok(16, 45) && !gbl_catch_ok(149, 25) && !gbl_catch_ok(25, 6), "an unused id that is no rate of the line is refused");
  CHECK(gbl_catch_ok(16, 0) && gbl_catch_ok(16, 255), "0 and 255 (Pidgey's rate) are fine");
  CHECK(gbl_prevo(26) == 25 && gbl_prevo(25) == 172 && gbl_prevo(172) == 0 && gbl_prevo(149) == 148, "prevo");
}

static void trades(void) {
  static const struct { uint16_t sp, dv, id; } row[13] = {
    {66,0x3766,37460},{95,0x9666,48926},{100,0x9888,29189},{142,0x9666,26491},{112,0x7766,283},{78,0x9666,15616},
    {66,0x3766,37460},{95,0x9666,48926},{100,0x9888,29189},{142,0x9666,26491},{85,0x7766,283},{178,0x9686,15616},{82,0x9666,50082} };
  for (int i = 0; i < 13; i++) {
    CHECK(gbl_is_trade(row[i].sp, 0, row[i].dv, row[i].id), "trade row %d true", i);
    CHECK(!gbl_is_trade(row[i].sp, 0, row[i].dv, (uint16_t)(row[i].id + 1)), "trade row %d with another OT id false", i);
  }
  CHECK(gbl_is_trade(101, 0x5D, 0, 0) && !gbl_is_trade(16, 0x5D, 0, 0) && !gbl_is_trade(101, 0x5C, 0, 0), "rule T by first OT byte");
  static const uint16_t odd[3] = {0, 252, 65535};
  for (int i = 0; i < 3; i++) {
    uint16_t d = odd[i];
    CHECK(gbl_can_learn(d, 1) && gbl_floor(d) == 0 && gbl_prevo(d) == 0 && gbl_can_breed(d) && gbl_catch_ok(d, 45) &&
          !gbl_is_trade(d, 0x5D, 0x7766, 283), "dex %u answers like the fallback", d);
  }
}

static int rescan(void) {
  long n[4]; const char* nm[4] = {"Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc"};
  uint8_t* r[4];
  for (int i = 0; i < 4; i++) { r[i] = load(nm[i], &n[i]); if (!r[i]) { printf("SKIP (%s not present)\n", nm[i]); return 0; } }
  gen1_learn("Red", r[0], 0x041024, 0x03B05C, 728); gen1_learn("Yellow", r[1], 0x0410B1, 0x03B1E5, 755);
  gen2_learn("Gold", r[2], 0x0427BD, 2207); gen2_learn("Crystal", r[3], 0x0425B1, 2215);
  gen1_wild("Red", r[0], 0x041024, 0x00CEEB, 248); gen1_wild("Yellow", r[1], 0x0410B1, 0x00CB95, 249);
  gen1_rods(r[0], 0x041024, 0x00E27F, 0x00E919, false); gen1_rods(r[1], 0x0410B1, 0x00E12C, 0x0F5EDA, true);
  gen2_table("Gold grass Johto", r[2], 0x02AB35, 47, 5, 21); gen2_table("Gold grass Kanto", r[2], 0x02B7C0, 47, 5, 21);
  gen2_table("Gold grass swarm", r[2], 0x02BE1C, 47, 5, 21); gen2_table("Gold water Johto", r[2], 0x02B669, 9, 3, 3);
  gen2_table("Gold water Kanto", r[2], 0x02BD43, 9, 3, 3); gen2_table("Gold water swarm", r[2], 0x02BED9, 9, 3, 3);
  gen2_table("Crystal grass Johto", r[3], 0x02A5E9, 47, 5, 21); gen2_table("Crystal grass Kanto", r[3], 0x02B274, 47, 5, 21);
  gen2_table("Crystal grass swarm", r[3], 0x02B8D0, 47, 5, 21); gen2_table("Crystal water Johto", r[3], 0x02B11D, 9, 3, 3);
  gen2_table("Crystal water Kanto", r[3], 0x02B7F7, 9, 3, 3);
  printf("  rescanned %ld level-up rows of the four ROMs\n", g_moves);
  for (int i = 0; i < 4; i++) free(r[i]);
  return 1;
}

int main(void) {
  if (!gbl_have()) { printf("SKIP (source/gb_legal_gen.c not linked -- run tools/gen_gb_legal.py)\n"); return 0; }
  int ran = rescan();
  floors_and_spots(); pair_anchor(); five_pokemon_and_breed(); trades();
  if (!ran) printf("  (a ROM was absent: the rescan half did not run)\n");
  printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_check, g_fail);
  return g_fail ? 1 : 0;
}

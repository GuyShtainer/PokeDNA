/* B561-L3 host test: Berry Powder, volcanic-ash steps and the COUNTERS row list.
 *   cc -std=c11 -Wall -Wextra -I source tests/host_counters_test.c source/gen3_save.c \
 *      source/gen3_mon.c source/gen3_box.c source/gen3_trainer.c source/gen3_items.c source/gen3_flags.c source/gen3_edit.c source/gen3_daycare.c source/data_tables.c source/data_desc.c \
 *      -o /tmp/hct && /tmp/hct
 * Run from the repo root (it reads the three tests/fixtures saves; the saves are copied into memory,
 * never written). The offsets below are written out here ON PURPOSE, independent of the
 * source, so a wrong offset in gen3_trainer.c cannot agree with itself. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_trainer.h"

static int fails = 0, checks = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("  FAIL %s\n", msg); } else printf("  ok   %s\n", msg); } while (0)

static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

typedef struct { const char* file; PkGame g; int powder_off; int key_off; int ash_off; int rows; } Case;
static const Case kCases[] = {
  { "tests/fixtures/POKEMON_EMER_BPEE00.sav", PK_EMERALD, 0x1F4, 0xAC,  0x139C + 0x90, 68 },
  { "tests/fixtures/POKEMON_FIRE_BPRE01.sav", PK_FRLG,    0xAF8, 0xF20, -1,            67 },
  { "tests/fixtures/POKEMON_RUBY_AXVE02.sav", PK_RS,      -1,    -1,    0x1340 + 0x90, 53 },
};

static int diff_outside(const uint8_t* a, const uint8_t* b, int n, int lo, int len, int* inside) {
  int out = 0; *inside = 0;
  for (int i = 0; i < n; i++) if (a[i] != b[i]) { if (i >= lo && i < lo + len) (*inside)++; else out++; }
  return out;
}

static int load(const Case* c, uint8_t* sb1, uint8_t* sb2) {
  static uint8_t save[G3_SAVE_FILE_SIZE];
  FILE* f = fopen(c->file, "rb");
  if (!f) { printf("cannot open %s\n", c->file); return 0; }
  size_t n = fread(save, 1, sizeof save, f); fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(save, (uint32_t)n, &info)) return 0;
  gen3_read_saveblock1(save, info.slot, sb1);
  int s0 = gen3_find_section(save, info.slot, 0);
  memcpy(sb2, save + (uint32_t)info.slot * G3_SLOT_BYTES + (uint32_t)s0 * G3_SECTOR_SIZE, G3_SECTOR_DATA_SIZE);
  return 1;
}

static void test_game(const Case* c) {
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES], sb2[G3_SECTOR_DATA_SIZE], o1[G3_SAVEBLOCK1_BYTES], o2[G3_SECTOR_DATA_SIZE];
  printf("\n== %s ==\n", c->file);
  if (!load(c, sb1, sb2)) { checks++; fails++; printf("  FAIL load\n"); return; }
  memcpy(o1, sb1, sizeof sb1); memcpy(o2, sb2, sizeof sb2);
  int in;
  if (c->powder_off >= 0) {
    pk_set_powder(sb2, c->g, 12345);
    CHECK(pk_powder(sb2, c->g) == 12345, "powder: set 12,345 reads back 12,345");
    uint32_t key = le32(o2 + c->key_off);
    CHECK(le32(sb2 + c->powder_off) == (12345u ^ key), "powder: stored word is 12,345 XOR the SaveBlock2 key");
    CHECK(diff_outside(o2, sb2, (int)sizeof sb2, c->powder_off, 4, &in) == 0 && in > 0, "powder: only the 4 powder bytes differ in SaveBlock2");
    CHECK(memcmp(o1, sb1, sizeof sb1) == 0, "powder: SaveBlock1 untouched");
    pk_set_powder(sb2, c->g, 100000);
    CHECK(pk_powder(sb2, c->g) == 99999, "powder: 100,000 clamps to 99,999");
    pk_set_powder(sb2, c->g, 0xFFFFFFFFu);
    CHECK(pk_powder(sb2, c->g) == 99999, "powder: 0xFFFFFFFF clamps to 99,999");
    pk_set_powder(sb2, c->g, 0);
    CHECK(pk_powder(sb2, c->g) == 0 && diff_outside(o2, sb2, (int)sizeof sb2, c->powder_off, 4, &in) == 0, "powder: 0 reads 0, still only the 4 bytes");
  } else {
    pk_set_powder(sb2, c->g, 5);
    CHECK(pk_powder(sb2, c->g) == 0 && memcmp(o2, sb2, sizeof sb2) == 0, "powder: absent in this game, setter writes nothing");
  }
  memcpy(sb2, o2, sizeof sb2);
  if (c->ash_off >= 0) {
    o1[c->ash_off + 2] = sb1[c->ash_off + 2] = 0xAA;      /* the next variable must not be touched */
    pk_set_ash(sb1, c->g, 6789);
    CHECK(pk_ash(sb1, c->g) == 6789, "ash: set 6,789 reads back 6,789");
    CHECK(sb1[c->ash_off] == (6789 & 0xFF) && sb1[c->ash_off + 1] == (6789 >> 8), "ash: stored plain little-endian at the variable slot");
    CHECK(diff_outside(o1, sb1, (int)sizeof sb1, c->ash_off, 2, &in) == 0 && in > 0, "ash: only the 2 ash bytes differ in SaveBlock1");
    CHECK(memcmp(o2, sb2, sizeof sb2) == 0, "ash: SaveBlock2 untouched");
    pk_set_ash(sb1, c->g, 10000);
    CHECK(pk_ash(sb1, c->g) == 9999, "ash: 10,000 clamps to 9,999");
    pk_set_ash(sb1, c->g, 0xFFFF);
    CHECK(pk_ash(sb1, c->g) == 9999, "ash: 0xFFFF clamps to 9,999");
  } else {
    pk_set_ash(sb1, c->g, 5);
    CHECK(pk_ash(sb1, c->g) == 0 && memcmp(o1, sb1, sizeof sb1) == 0, "ash: absent in this game, setter writes nothing");
  }
}

static void test_rows(const Case* c) {
  printf("\n== row kinds, game %d ==\n", (int)c->g);
  CHECK(pk_counter_rows(c->g) == c->rows, "row count");
  CtKind want[4]; int nw = 0;
  want[nw++] = CT_MONEY; want[nw++] = CT_COINS;
  if (c->powder_off >= 0) want[nw++] = CT_POWDER;
  if (c->ash_off >= 0)    want[nw++] = CT_ASH;
  int bad = 0, stats = 0, st;
  for (int r = 0; r < c->rows; r++) {
    CtKind k = pk_counter_row(c->g, r, &st);
    if (r < nw) { if (k != want[r] || st != -1) bad++; }
    else { if (k != CT_STAT || st != r - nw) bad++; else stats++; }
  }
  CHECK(bad == 0, "every row has the right kind (money, coins, powder/ash if any, then stats 0..)");
  CHECK(stats == pk_game_stat_count(c->g), "stat rows == pk_game_stat_count");
  CHECK(pk_counter_row(c->g, 2 + (c->powder_off >= 0) + (c->ash_off >= 0), &st) == CT_STAT && st == 0, "first row after Coins and the counters is stat 0");
  CHECK(pk_counter_row(c->g, c->rows, &st) == CT_STAT && st == -1, "a row past the end is no stat");
}

int main(void) {
  for (unsigned i = 0; i < sizeof kCases / sizeof kCases[0]; i++) { test_game(&kCases[i]); test_rows(&kCases[i]); }
  printf("\n%d/%d checks passed\n", checks - fails, checks);
  return fails ? 1 : 0;
}

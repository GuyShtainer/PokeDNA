/* Host test for the decorations core (gen3_decor.c). Takes the save corpus via argv[1..]
 *   cc -std=c11 -Wall -Wextra -I source tests/host_decor_test.c source/gen3_decor.c source/gen3_save.c \
 *      source/gen3_mon.c source/data_tables.c -o /tmp/hdecor && /tmp/hdecor roms/Ruby.sav roms/Emerald.sav
 * Ruby, Sapphire and Emerald exercise the layout; FRLG saves must return 0 everywhere.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_decor.h"

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

static void layout_arith(PkGame g, unsigned room, unsigned next_after_pos) {
  /* each category ends where the next begins: probe by writing distinct bytes */
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  memset(sb1, 0, sizeof sb1);
  unsigned tot = 0;
  for (int c = 0; c < DC_CATS; c++) {
    tot += (unsigned)dc_cap(g, c);
    for (int i = 0; i < dc_cap(g, c); i++) CHECK(dc_add(sb1, g, c, (uint8_t)(c + 1)), "fill");
    CHECK(!dc_add(sb1, g, c, 1), "full refuses");
  }
  /* 8 categories fill 150 contiguous bytes ending 150 bytes after the first one */
  unsigned first = next_after_pos;
  unsigned nz = 0;
  for (unsigned i = first; i < first + tot; i++) nz += sb1[i] != 0;
  CHECK(tot == 150 && nz == tot, "categories contiguous 150 bytes from the first inventory");
  CHECK(sb1[first + tot] == 0 && sb1[first - 1] == 0, "no spill outside the block");
  (void)room;
}

static void crafted(PkGame g, unsigned room, unsigned base) {
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  memset(sb1, 0, sizeof sb1);
  CHECK(dc_add(sb1, g, 3, 0x20) && dc_held(sb1, g, 0x20) == 1, "add one copy");
  sb1[base + 0x12 + 5] = 0x20; sb1[base + 0x22 + 5] = 0x34;   /* placed in the base only */
  CHECK(dc_placed(sb1, g, 0x20) == 1, "base-only placement counted");
  CHECK(!dc_remove(sb1, g, 3, 0), "remove refused: all copies placed");
  CHECK(dc_add(sb1, g, 3, 0x21) && dc_add(sb1, g, 3, 0x20), "more adds");
  CHECK(dc_remove(sb1, g, 3, 0), "remove ok with a spare copy");
  CHECK(dc_get(sb1, g, 3, 0) == 0x21 && dc_get(sb1, g, 3, 1) == 0x20 && dc_get(sb1, g, 3, 2) == 0, "compacted");
  sb1[room + 2] = 0x21; sb1[room + 12 + 2] = 0x77;            /* room placement + position */
  uint8_t pl[DC_PLACED_MAX];
  CHECK(dc_placed_list(sb1, g, pl) == 2 && pl[0] == 0x21 && pl[1] == 0x20, "list room then base");
  CHECK(dc_put_away(sb1, g, 1), "put away base entry");
  CHECK(sb1[base + 0x12 + 5] == 0 && sb1[base + 0x22 + 5] == 0, "base id+pos cleared");
  CHECK(dc_held(sb1, g, 0x20) == 1 && dc_held(sb1, g, 0x21) == 1, "inventory unchanged (F12)");
  CHECK(dc_put_away(sb1, g, 0) && sb1[room + 2] == 0 && sb1[room + 12 + 2] == 0, "room id+pos cleared");
  CHECK(!dc_put_away(sb1, g, 0) && dc_placed_list(sb1, g, pl) == 0, "nothing left");
  CHECK(dc_add(sb1, g, 0, 5) && dc_remove(sb1, g, 0, 0) && dc_used(sb1, g, 0) == 0, "add/remove round trip");
}

int main(int argc, char** argv) {
  static uint8_t save[G3_SAVE_FILE_SIZE], sb1[G3_SAVEBLOCK1_BYTES];
  layout_arith(PK_RS, 0x2688, 0x26A0);
  layout_arith(PK_EMERALD, 0x271C, 0x2734);
  crafted(PK_RS, 0x2688, 0x1A08);
  crafted(PK_EMERALD, 0x271C, 0x1A9C);
  CHECK(dc_cat_count(PK_FRLG) == 0 && dc_cap(PK_FRLG, 0) == 0 && dc_cat_count(PK_RS) == 8, "cat counts");

  for (int a = 1; a < argc; a++) {
    FILE* f = fopen(argv[a], "rb");
    if (!f) { printf("cannot open %s\n", argv[a]); g_fail++; continue; }
    size_t n = fread(save, 1, sizeof save, f); fclose(f);
    Gen3SaveInfo info;
    if (!gen3_parse(save, (uint32_t)n, &info)) { printf("parse FAILED %s\n", argv[a]); g_fail++; continue; }
    gen3_read_saveblock1(save, info.slot, sb1);
    PkMon party[6]; bool frlg = false;
    pk_read_party_auto(sb1, party, &frlg);
    PkGame g = frlg ? PK_FRLG : (info.version_guess == G3_VER_EMERALD ? PK_EMERALD : PK_RS);
    printf("== %s game=%d\n", argv[a], (int)g);
    if (g == PK_FRLG) {
      uint8_t pl[DC_PLACED_MAX];
      CHECK(dc_cat_count(g) == 0 && dc_used(sb1, g, 0) == 0 && dc_held(sb1, g, 1) == 0 &&
            dc_placed(sb1, g, 1) == 0 && dc_placed_list(sb1, g, pl) == 0 &&
            !dc_add(sb1, g, 0, 1) && !dc_remove(sb1, g, 0, 0) && !dc_put_away(sb1, g, 0), "FRLG all zero");
      continue;
    }
    printf("  used:");
    for (int c = 0; c < DC_CATS; c++) {
      int u = dc_used(sb1, g, c);
      printf(" %d/%d", u, dc_cap(g, c));
      CHECK(u <= dc_cap(g, c), "used <= cap");
      for (int i = 0; i < dc_cap(g, c); i++)           /* packed: no zero before a non-zero */
        CHECK(!(dc_get(sb1, g, c, i) != 0 && i >= u), "ids non-zero-packed");
    }
    uint8_t pl[DC_PLACED_MAX];
    int np = dc_placed_list(sb1, g, pl);
    printf("\n  placed(%d):", np);
    for (int i = 0; i < np; i++) printf(" %u", pl[i]);
    printf("\n");
    for (int id = 1; id < 256; id++)
      CHECK(dc_placed(sb1, g, (uint8_t)id) <= dc_held(sb1, g, (uint8_t)id), "placed copies <= held copies");
  }
  printf("%s\n", g_fail ? "FAILED" : "all ok");
  return g_fail ? 1 : 0;
}

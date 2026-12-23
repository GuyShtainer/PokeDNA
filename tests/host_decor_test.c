/* Host test for the decorations core (gen3_decor.c). Takes the save corpus via argv[1..]
 *   cc -std=c11 -Wall -Wextra -I source tests/host_decor_test.c source/gen3_decor.c source/gen3_sbplace.c source/gen3_save.c \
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

static uint8_t first_id(int cat) {
  for (int id = 1; id <= 120; id++) if (dc_id_category((uint8_t)id) == cat) return (uint8_t)id;
  return 0;
}

static void id_range(void) {
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  PkGame gs[2] = { PK_RS, PK_EMERALD };
  for (int k = 0; k < 2; k++) {
    PkGame g = gs[k];
    memset(sb1, 0, sizeof sb1);
    CHECK(!dc_add(sb1, g, 0, 0) && !dc_add(sb1, g, 0, 121) && !dc_add(sb1, g, 7, 121) &&
          !dc_add(sb1, g, 7, 255), "dc_add refuses 0, 121, 255");
    CHECK(!dc_add(sb1, g, 0, 10) && !dc_add(sb1, g, 1, 5) && !dc_add(sb1, g, 7, 76),
          "dc_add refuses a wrong-category id");
    CHECK(dc_add(sb1, g, 0, 9) && dc_add(sb1, g, 1, 10) && dc_add(sb1, g, 6, 120) &&
          dc_add(sb1, g, 7, 110), "category edges accepted");
  }
  CHECK(dc_id_category(0) == -1 && dc_id_category(121) == -1 && dc_id_category(255) == -1, "invalid ids -1");
  int cnt[DC_CATS] = {0};
  for (int id = 1; id <= 120; id++) { int c = dc_id_category((uint8_t)id); CHECK(c >= 0 && c < DC_CATS, "id in a cat"); if (c >= 0) cnt[c]++; }
  CHECK(cnt[0] == 9 && cnt[1] == 9 && cnt[2] == 6 && cnt[3] == 23 && cnt[4] == 18 && cnt[5] == 10 &&
        cnt[6] == 35 && cnt[7] == 10, "category sizes 9/9/6/23/18/10/35/10");
  CHECK(dc_cat_step(PK_EMERALD, 7, 1) == 0 && dc_cat_step(PK_EMERALD, 0, -1) == 7 &&
        dc_cat_step(PK_RS, 7, 1) == 0 && dc_cat_step(PK_RS, 0, -1) == 7, "dc_cat_step wraps");
  for (int c = 0; c < DC_CATS - 1; c++)
    CHECK(dc_cat_step(PK_EMERALD, c, 1) == c + 1 && dc_cat_step(PK_EMERALD, c + 1, -1) == c, "cat step +-1");
  CHECK(dc_cat_step(PK_FRLG, 0, 1) == -1 && dc_cat_step(PK_FRLG, 3, -1) == -1, "FRLG cat step -1");
}

static void layout_arith(PkGame g, unsigned room, unsigned next_after_pos) {
  /* each category ends where the next begins: probe by writing distinct bytes */
  static uint8_t sb1[G3_SAVEBLOCK1_BYTES];
  memset(sb1, 0, sizeof sb1);
  unsigned tot = 0;
  for (int c = 0; c < DC_CATS; c++) {
    tot += (unsigned)dc_cap(g, c);
    uint8_t id = first_id(c);
    for (int i = 0; i < dc_cap(g, c); i++) CHECK(dc_add(sb1, g, c, id), "fill");
    CHECK(!dc_add(sb1, g, c, id), "full refuses");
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
  /* B531 F2/F3: id 120 is the top valid id: placed, listed, counted; id 121 is not counted */
  sb1[room + 4] = 120; sb1[room + 12 + 4] = 0x11;
  CHECK(dc_placed_list(sb1, g, pl) == 1 && pl[0] == 120, "id 120 placed is valid and listed");
  CHECK(dc_placed(sb1, g, 120) == 1, "dc_placed counts id 120");
  sb1[room + 4] = 0; sb1[room + 12 + 4] = 0;
  sb1[room + 5] = 121; sb1[base + 0x12 + 3] = 200;
  CHECK(dc_placed(sb1, g, 121) == 0 && dc_placed(sb1, g, 200) == 0, "dc_placed skips bytes outside 1..120");
  sb1[room + 5] = 0; sb1[base + 0x12 + 3] = 0;
  /* B531: out-of-range placed bytes are skipped consistently and never modified */
  sb1[room + 1] = 121; sb1[room + 12 + 1] = 0x55;             /* room: id 121 (invalid) */
  sb1[room + 3] = 0x21; sb1[room + 12 + 3] = 0x66;
  sb1[base + 0x12 + 2] = 0xFF; sb1[base + 0x22 + 2] = 0x44;   /* base: id 255 (invalid) */
  sb1[base + 0x12 + 4] = 0x20;
  CHECK(dc_placed_list(sb1, g, pl) == 2 && pl[0] == 0x21 && pl[1] == 0x20, "list skips ids > 120");
  CHECK(dc_placed_bad(sb1, g) == 2, "bad count");
  CHECK(dc_put_away(sb1, g, 0) && sb1[room + 3] == 0 && sb1[room + 1] == 121 && sb1[room + 12 + 1] == 0x55,
        "put away idx0 hits the valid entry, invalid untouched");
  CHECK(dc_put_away(sb1, g, 0) && sb1[base + 0x12 + 4] == 0 && sb1[base + 0x12 + 2] == 0xFF && sb1[base + 0x22 + 2] == 0x44,
        "next valid entry, invalid base untouched");
  CHECK(!dc_put_away(sb1, g, 0) && dc_placed_list(sb1, g, pl) == 0 && dc_placed_bad(sb1, g) == 2, "only invalid left: refused");
}


/* B566 S2a F-f, on the corpus Emerald's own base: putting away a desk takes the dolls standing on it.
 * Desk 3 at (8,3) (slot 15) carries dolls 96 at (8,2) (slot 10) and 89 at (9,2) (slot 13); brick 25 at
 * (1,9) carries doll 76; mat 60 at (8,9) (slot 0) carries none. Compared against the whole SaveBlock1,
 * so a byte too many is as red as a byte too few. */
static int g_pinned = 0, g_emerald = 0;

static bool put_away_slot(uint8_t* sb1, unsigned base, int slot) {
  int n = 0;
  for (int i = 0; i < DC_ROOM_SLOTS; i++) { uint8_t v = sb1[0x271C + i]; if (v >= 1 && v <= 120) n++; }
  for (int i = 0; i < slot; i++) { uint8_t v = sb1[base + 0x12 + i]; if (v >= 1 && v <= 120) n++; }
  return dc_put_away(sb1, PK_EMERALD, n);
}

static void clear_slot(uint8_t* sb1, unsigned base, int slot) {
  sb1[base + 0x12 + slot] = 0;
  sb1[base + 0x22 + slot] = 0;
}

static void corpus_dolls(const uint8_t* sb1) {
  static uint8_t got[G3_SAVEBLOCK1_BYTES], want[G3_SAVEBLOCK1_BYTES];
  unsigned b = 0x1A9C;
  if (sb1[b + 0x12 + 15] != 3 || sb1[b + 0x22 + 15] != 0x83) return;
  g_pinned++;
  CHECK(sb1[b + 0x12 + 10] == 96 && sb1[b + 0x22 + 10] == 0x82 && sb1[b + 0x12 + 13] == 89 &&
        sb1[b + 0x22 + 13] == 0x92 && sb1[b + 0x12 + 9] == 25 && sb1[b + 0x12 + 12] == 76 &&
        sb1[b + 0x12 + 0] == 60, "corpus own base is the one described");
  memcpy(got, sb1, sizeof got); memcpy(want, sb1, sizeof want);
  clear_slot(want, b, 15); clear_slot(want, b, 10); clear_slot(want, b, 13);
  CHECK(put_away_slot(got, b, 15), "put away desk 3");
  CHECK(memcmp(got, want, sizeof got) == 0, "desk 3 takes dolls 96 and 89, nothing else");
  memcpy(got, sb1, sizeof got); memcpy(want, sb1, sizeof want);
  clear_slot(want, b, 0);
  CHECK(put_away_slot(got, b, 0), "put away mat 60");
  CHECK(memcmp(got, want, sizeof got) == 0, "a mat with no doll clears only its own slot");
}


int main(int argc, char** argv) {
  static uint8_t save[G3_SAVE_FILE_SIZE], sb1[G3_SAVEBLOCK1_BYTES];
  layout_arith(PK_RS, 0x2688, 0x26A0);
  layout_arith(PK_EMERALD, 0x271C, 0x2734);
  id_range();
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
    if (g == PK_EMERALD) { g_emerald++; corpus_dolls(sb1); }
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
    for (int i = 0; i < np; i++) CHECK(pl[i] >= 1 && pl[i] <= 120, "placed id in 1..120");
    for (int c = 0; c < DC_CATS; c++)
      for (int i = 0; i < dc_cap(g, c); i++) {
        uint8_t id = dc_get(sb1, g, c, i);
        CHECK(id == 0 || dc_id_category(id) == c, "held id <= 120 and in its category");
      }
    for (int id = 1; id < 256; id++)
      CHECK(dc_placed(sb1, g, (uint8_t)id) <= dc_held(sb1, g, (uint8_t)id), "placed copies <= held copies");
  }
  CHECK(!g_emerald || g_pinned, "an Emerald save was given but none has the pinned own base");
  printf("%s\n", g_fail ? "FAILED" : "all ok");
  return g_fail ? 1 : 0;
}

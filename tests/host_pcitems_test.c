/* P471-F: PC item storage (pk_pc_* in gen3_items.c). Takes the corpus saves in argv[1..].
 *   cc -std=c11 -Wall -Wextra -I source tests/host_pcitems_test.c source/gen3_save.c source/gen3_mon.c \
 *      source/gen3_box.c source/gen3_edit.c source/gen3_daycare.c source/gen3_trainer.c source/gen3_items.c \
 *      source/data_tables.c source/evolutions.c -o /tmp/hpcitems && /tmp/hpcitems <saves...>
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_items.h"
#include "data_tables.h"

static int g_check = 0, g_fail = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { g_fail++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint8_t save[G3_SAVE_FILE_SIZE], sb1[G3_SAVEBLOCK1_BYTES];

static int count(PkGame g) { int n = 0; while (n < pk_pc_cap(g) && pk_pc_item(sb1, g, n)) n++; return n; }

static void one(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  cannot open %s\n", path); g_fail++; return; }
  size_t n = fread(save, 1, sizeof save, f); fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(save, (uint32_t)n, &info)) { printf("  parse FAILED %s\n", path); g_fail++; return; }
  gen3_read_saveblock1(save, info.slot, sb1);
  PkMon party[6]; bool frlg = false;
  pk_read_party_auto(sb1, party, &frlg);
  PkGame g = frlg ? PK_FRLG : (info.version_guess == G3_VER_RS ? PK_RS : PK_EMERALD);
  int cap = pk_pc_cap(g);
  CHECK(cap == (frlg ? 30 : 50), "%s cap %d", path, cap);
  int used = count(g), gap = 0;
  for (int i = used; i < cap; i++) if (pk_pc_item(sb1, g, i) || pk_pc_qty(sb1, g, i)) gap++;
  CHECK(gap == 0, "%s: %d filled slots after the first empty one (list not compact)", path, gap);
  int bad = 0, badq = 0;
  for (int i = 0; i < used; i++) {
    uint16_t id = pk_pc_item(sb1, g, i), q = pk_pc_qty(sb1, g, i);
    if (id > 376) bad++;
    if (q < 1 || q > 999) badq++;
  }
  CHECK(bad == 0, "%s: %d PC slots with an invalid id", path, bad);
  /* FINDING: the corpus Emerald.sav holds 41 PC slots with quantities 0xFEFF-0xFF00 (not 1..999, not the bag key XOR:
   * the decomp's PC quantity is plaintext). Every other corpus save is clean. Pinned so a change shows. */
  int is_em = strstr(path, "Emerald.sav") != NULL;
  CHECK(is_em ? badq == 41 : badq == 0, "%s: %d PC slots with quantity outside 1..999", path, badq);
  printf("  %s game=%d: %d PC items;", path, (int)g, used);
  for (int i = 0; i < used && i < 3; i++) printf(" %s x%u;", pk_item_name(pk_pc_item(sb1, g, i)), pk_pc_qty(sb1, g, i));
  printf("\n");

  /* work on a copy-in-place and restore: set/get, refusals, compaction */
  uint8_t keep[G3_SAVEBLOCK1_BYTES]; memcpy(keep, sb1, sizeof keep);
  int u0 = count(g);
  if (u0 < cap) {
    CHECK(pk_pc_set(sb1, g, cap - 1, 13, 77), "append past end");       /* lands on the first empty slot */
    CHECK(pk_pc_item(sb1, g, u0) == 13 && pk_pc_qty(sb1, g, u0) == 77, "append landed at %d", u0);
    CHECK(count(g) == u0 + 1, "append count");
    CHECK(pk_pc_set(sb1, g, u0, 14, 999), "set 999");
    CHECK(pk_pc_item(sb1, g, u0) == 14 && pk_pc_qty(sb1, g, u0) == 999, "round trip");
    CHECK(!pk_pc_set(sb1, g, u0, 14, 1000), "1000 refused");
    CHECK(pk_pc_qty(sb1, g, u0) == 999, "refusal changes nothing");
    CHECK(!pk_pc_set(sb1, g, u0, 0, 5), "id 0 with qty refused");
    CHECK(!pk_pc_set(sb1, g, u0, 14, 0), "qty 0 with id refused");
    CHECK(!pk_pc_set(sb1, g, u0, 377, 1), "id past table refused");
    CHECK(!pk_pc_set(sb1, g, u0, 0xFFFF, 1), "id 0xFFFF refused");
    CHECK(!pk_pc_set(sb1, g, u0, 259, 1) && !pk_pc_set(sb1, g, u0, 350, 1), "key items refused");
    CHECK(!pk_pc_set(sb1, g, cap, 13, 1) && !pk_pc_set(sb1, g, -1, 13, 1), "slot out of range refused");
    CHECK(pk_pc_item(sb1, g, u0) == 14, "all refusals left the slot alone");
    CHECK(pk_pc_set(sb1, g, u0 + 1, 15, 2), "second append");
    CHECK(pk_pc_set(sb1, g, u0, 0, 0), "remove first appended");
    CHECK(pk_pc_item(sb1, g, u0) == 15 && pk_pc_qty(sb1, g, u0) == 2, "removal compacts (next slides up)");
    CHECK(pk_pc_item(sb1, g, u0 + 1) == 0 && pk_pc_qty(sb1, g, u0 + 1) == 0, "tail cleared");
    CHECK(count(g) == u0 + 1, "count after removal");
  }
  memcpy(sb1, keep, sizeof keep);
  /* P471 G2-2: the PC qty editors start a stored qty over 999 at 999 (corpus Emerald holds 0xFEFF); 999 itself must store */
  for (int i = 0; i < used; i++) {
    uint16_t q = pk_pc_qty(sb1, g, i);
    if (q > PK_PC_MAX_QTY) {
      uint16_t id = pk_pc_item(sb1, g, i);
      CHECK(pk_pc_set(sb1, g, i, id, PK_PC_MAX_QTY) && pk_pc_qty(sb1, g, i) == PK_PC_MAX_QTY, "slot %d: over-999 qty re-stores at 999", i);
      break;
    }
  }
  memcpy(sb1, keep, sizeof keep);
  /* fill to the brim, then a further append fails */
  for (int i = count(g); i < cap; i++) (void)pk_pc_set(sb1, g, i, 13, 1);
  CHECK(count(g) == cap, "filled to cap");
  CHECK(!pk_pc_set(sb1, g, cap - 1 + 0, 0, 1), "id0/qty1 still refused when full");
  CHECK(pk_pc_set(sb1, g, 0, 0, 0) && count(g) == cap - 1, "remove from full list compacts");
  memcpy(sb1, keep, sizeof keep);
}

int main(int argc, char** argv) {
  if (argc < 2) { printf("usage: %s <saves...>\n", argv[0]); return 2; }
  for (int i = 1; i < argc; i++) one(argv[i]);
  CHECK(!pk_pc_set(NULL, PK_EMERALD, 0, 13, 1), "NULL sb1 refused");
  CHECK(pk_pc_cap((PkGame)7) == 0, "bad game cap 0");
  printf("host_pcitems: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

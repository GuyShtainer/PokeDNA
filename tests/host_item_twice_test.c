/* P470-LEDGER step 2 (B469 note): does a BAG-outcome round trip hold the item TWICE?
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_item_twice_test.c \
 *      source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen12_convert.c \
 *      source/gen3_save.c source/gen3_mon.c source/gen3_box.c source/gen3_edit.c \
 *      source/gen3_daycare.c source/data_tables.c source/evolutions.c \
 *      source/gb_edit.c source/gen1_save.c source/gen2_save.c \
 *      source/gen1_write.c source/gen2_write.c source/gb_session.c \
 *      source/xfer_rec.c source/bank_restore.c source/item_map_g2g3.c \
 *      source/gb_moves_legal.c \
 *      -o /tmp/hitemtwice
 *   /tmp/hitemtwice
 *
 * The round trip: a Gen-3 mon holding an item goes DOWN to a Gen-1 save (g3gb_item_ladder says BAG: the item is inserted into the
 * Game Boy bag, pdna_gen12.c gb_paste_write), the ledger keeps original80 (which still holds the item), and the mon comes back UP
 * through gbsc_merge_up_sel (gb_g3home_restore_up). The Bank no longer holds the mon while it is down, so the count is
 * (item on the restored Gen-3 mon) + (item still in the Game Boy bag).
 *
 * ANSWER: the item is held TWICE after the return. Two halves, of different strength. MEASURED: gbsc_merge_up_sel keeps the item
 * (it starts from original80); that check is load-bearing (the reviewer's mutant that clears it turned it RED). CODE-READ, NOT MEASURED: "no restore
 * path removes the GB-bag entry" (the only gbb_* write is pdna_gen12.c:~3414); gb_bag_count == 1 below counts this test's own local
 * bag, and nothing on the restore path runs here. This test PINS the measured half; if a
 * later change makes the return take the item back out of the GB bag, the pin below flips and must be updated deliberately. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "gen3_to_gb.h"
#include "gb_sidecar.h"
#include "gb_bag.h"
#include "gen3_edit.h"
#include "gen3_mon.h"

static int g_check = 0, g_fail = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { g_fail++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
  uint8_t rec[80]; memset(rec, 0, sizeof rec);
  EditMon em; gen3_edit_load(rec, false, &em);   /* an all-zero record is a valid (empty) one: key 0, checksum 0 */
  em_set_species(&em, 25); em_set_level(&em, 20); em_set_item(&em, 13 /* Gen-3 Potion */);
  gen3_edit_commit(&em, rec);
  PkMon pk; CHECK(pk_decode_mon(rec, false, &pk), "the built record decodes");
  CHECK(pk.heldItem == 13, "the built record holds the item (%u)", pk.heldItem);

  uint8_t g1_item = 0;
  G3GbItemOutcome oc = g3gb_item_ladder(GB_GEN1, 13, 0, 20, 0, 50, &g1_item);
  CHECK(oc == G3GB_ITEM_BAG && g1_item != 0, "an empty Gen-1 bag takes the item (outcome %d id %u)", (int)oc, g1_item);

  GbBag bag; memset(&bag, 0, sizeof bag);
  CHECK(gbb_insert(GBF_G_RED, &bag, GBB_POCKET_ITEMS, g1_item, 1) == GBB_OK, "the item goes into the Game Boy bag");

  GbGen1Base g1base; memset(g1base.base, 50, sizeof g1base.base); g1base.type1 = g1base.type2 = 0x14;   /* Gen-1 needs its base row */
  GbEditMon down; Gen3ToGbLoss loss;
  CHECK(gen3_to_gb(rec, GB_GEN1, true, &g1base, &down, &loss) == G3GB_OK, "the mon converts down");
  GbscEntry e; gbsc_entry_from(&e, &down, rec, 0);
  uint8_t back[80]; GbscMergeReport rep;
  CHECK(gbsc_merge_up_sel(&e, &down, 0x0F, back, &rep), "the mon merges back up");
  PkMon pb; CHECK(pk_decode_mon(back, false, &pb), "the restored record decodes");

  int gb_bag_count = 0;
  for (int i = 0; i < bag.pockets[GBB_POCKET_ITEMS].count; i++)
    if (bag.pockets[GBB_POCKET_ITEMS].entries[i].id == g1_item) gb_bag_count += bag.pockets[GBB_POCKET_ITEMS].entries[i].qty;
  int bank_count = (pb.heldItem == 13) ? 1 : 0;
  printf("item count after the round trip: Gen-3 mon %d + Game Boy bag %d = %d\n", bank_count, gb_bag_count, bank_count + gb_bag_count);
  CHECK(bank_count == 1, "the restored mon holds the item (original80 keeps it)");
  CHECK(gb_bag_count == 1, "the Game Boy bag still holds the item");
  CHECK(bank_count + gb_bag_count == 2, "PIN (finding): the item is held twice after the BAG round trip");
  printf("host_item_twice_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

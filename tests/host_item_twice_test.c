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
 * P470-GBRET (B477) rewrite: the pure half is MEASURED, not read off a tautology. The ledger entry's item_out bit (b7, set at
 * paste settle when a BAG/PC insert landed) makes gbsc_merge_up_sel strip the held item from the restored record; item_out = 0
 * (the lift took the item back out of the bag, or the entry never recorded it: the PRESENT / PENDING-lift settles) keeps the
 * original item. The bag side (the lift taking one out) is pinned by tests/host_paste_sweep_test.py over the REAL
 * gb_release_up_hook + gb_lift_ledger + gbb_take_one_and_write. */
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

  GbGen1Base g1base; memset(g1base.base, 50, sizeof g1base.base); g1base.type1 = g1base.type2 = 0x14;   /* Gen-1 needs its base row */
  GbEditMon down; Gen3ToGbLoss loss;
  CHECK(gen3_to_gb(rec, GB_GEN1, true, &g1base, &down, &loss) == G3GB_OK, "the mon converts down");
  GbscEntry e; gbsc_entry_from(&e, &down, rec, 0);
  CHECK(e.item_out == 0, "gbsc_entry_from leaves item_out 0 (only the paste settle sets it)");

  uint8_t back[80]; GbscMergeReport rep; PkMon pb;
  e.item_out = 0;
  CHECK(gbsc_merge_up_sel(&e, &down, 0x0F, back, &rep), "item_out 0: the mon merges back up");
  CHECK(pk_decode_mon(back, false, &pb) && pb.heldItem == 13, "item_out 0: the restored mon keeps its item (%u)", pb.heldItem);

  e.item_out = 1;
  memset(back, 0, sizeof back);
  CHECK(gbsc_merge_up_sel(&e, &down, 0x0F, back, &rep), "item_out 1: the mon merges back up");
  CHECK(pk_decode_mon(back, false, &pb) && pb.heldItem == 0, "item_out 1: the restored mon holds NO item (%u): the item is in the bag", pb.heldItem);
  CHECK(pk.heldItem == 13, "the ledger's own original80 still holds the item (the strip is on the merge, not the record)");
  uint8_t probe[80];
  CHECK(gbsc_merge_up_sel(&e, &down, 0, probe, NULL) && pk_decode_mon(probe, false, &pb) && pb.heldItem == 0,
        "item_out 1: the accept-nothing probe (gb_g3home_restore_up's) also reads no item");
  printf("host_item_twice_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

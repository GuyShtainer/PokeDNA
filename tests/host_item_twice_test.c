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
#include "item_map_g2g3.h"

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

  /* ===== P471 B2-1: dest-aware original, the retired take-back's pure half, and the Gen-2 KEEP return ===== */
  {
    uint8_t o[80]; memcpy(o, rec, 80);
    gbsc_orig_for_dest(o, ITEMDST_BAG);
    CHECK(pk_decode_mon(o, false, &pb) && pb.heldItem == 0, "orig_for_dest BAG: the stored original holds no item (%u)", pb.heldItem);
    memcpy(o, rec, 80); gbsc_orig_for_dest(o, ITEMDST_KEEP);
    CHECK(pk_decode_mon(o, false, &pb) && pb.heldItem == 13 && memcmp(o, rec, 80) == 0, "orig_for_dest KEEP: the original is untouched");
    memcpy(o, rec, 80); gbsc_orig_for_dest(o, ITEMDST_PC);
    CHECK(pk_decode_mon(o, false, &pb) && pb.heldItem == 0, "orig_for_dest PC clears the item");

    /* Bag-dest round trip (Gen 1): original cleared at paste, item_out 1, bag holds one copy: returns holding nothing */
    GbscEntry b; gbsc_entry_from(&b, &down, rec, 0);
    gbsc_orig_for_dest(b.original80, ITEMDST_BAG); b.item_out = 1;
    memset(back, 0xEE, sizeof back);
    CHECK(gbsc_merge_up_sel(&b, &down, 0x0F, back, &rep) && pk_decode_mon(back, false, &pb) && pb.heldItem == 0,
        "Bag dest round trip: the mon returns holding nothing (%u); the bag keeps its one copy", pb.heldItem);

    /* Gen-2 KEEP round trip: gen3_to_gb puts the mapped Gen-2 item on the Game Boy mon */
    GbEditMon g2; Gen3ToGbLoss l2;
    CHECK(gen3_to_gb(rec, GB_GEN2, true, NULL, &g2, &l2) == G3GB_OK, "the mon converts down to Gen 2");
    uint8_t g2item = gb_get_held_item(&g2);
    CHECK(g2item != 0, "Gen 2 KEEP: the Game Boy mon holds the mapped item (%u)", g2item);
    GbscEntry k; gbsc_entry_from(&k, &g2, rec, 0);
    gbsc_orig_for_dest(k.original80, ITEMDST_KEEP);
    memset(back, 0xEE, sizeof back);
    CHECK(gbsc_merge_up_sel(&k, &g2, 0x0F, back, &rep) && pk_decode_mon(back, false, &pb) && pb.heldItem == item_g2_to_g3(g2item) && pb.heldItem != 0,
        "Gen 2 KEEP, item still held: returns holding the mapped Gen-3 id (%u, want %u)", pb.heldItem, item_g2_to_g3(g2item));
    CHECK(!rep.item_taken_off && !rep.gb_item_ignored, "Gen 2 KEEP, still held: no taken-off note");
    GbEditMon off = g2; CHECK(gb_set_held_item(&off, 0), "the item is taken off in Gold");
    memset(back, 0xEE, sizeof back);
    CHECK(gbsc_merge_up_sel(&k, &off, 0x0F, back, &rep) && pk_decode_mon(back, false, &pb) && pb.heldItem == 0,
        "Gen 2 KEEP, item taken off in Gold: returns holding nothing (%u), never original80's item", pb.heldItem);
    CHECK(rep.item_taken_off, "Gen 2 KEEP, taken off: the note flag is set (PDNA_P471_ITEM_RETURN)");
    /* a Bag dest on Gen 2: original cleared, item_out 1, Game Boy mon holds nothing: no note, nothing returns */
    GbscEntry kb = k; gbsc_orig_for_dest(kb.original80, ITEMDST_BAG); kb.item_out = 1;
    CHECK(gbsc_merge_up_sel(&kb, &off, 0x0F, back, &rep) && pk_decode_mon(back, false, &pb) && pb.heldItem == 0 && !rep.item_taken_off,
        "Gen 2 Bag dest: returns holding nothing, no note");
  }
  /* ===== P471 BFIX-A F1: a Game Boy item the return cannot carry is REFUSED (flag), never dropped silently ===== */
  {
    GbEditMon g2; Gen3ToGbLoss l2;
    CHECK(gen3_to_gb(rec, GB_GEN2, true, NULL, &g2, &l2) == G3GB_OK, "F1: the mon converts down to Gen 2");
    uint8_t ok_item = gb_get_held_item(&g2);
    /* (a) the original held nothing, Gold gives PSNCUREBERRY 0x4A (no Gen-3 counterpart) */
    uint8_t blank[80]; memcpy(blank, rec, 80); (void)g3_rec_set_held_item(blank, 0);
    GbscEntry ea; gbsc_entry_from(&ea, &g2, blank, 0);
    GbEditMon gold = g2; CHECK(gb_set_held_item(&gold, 0x4A), "F1(a): Gold holds 0x4A");
    CHECK(item_g2_to_g3(0x4A) == 0, "F1(a): 0x4A has no Gen-3 counterpart");
    uint8_t out[80]; GbscMergeReport r;
    CHECK(gbsc_merge_up_sel(&ea, &gold, 0x0F, out, &r) && r.gb_item_lost, "F1(a): unmappable Gold item on an empty original sets gb_item_lost");
    /* (b) never_on_gb: the original's Gen-3 item has no Gen-2 id (Gen-3 item 5), Gold gives a mappable item */
    uint8_t nb[80]; memcpy(nb, rec, 80); (void)g3_rec_set_held_item(nb, 5);
    GbscEntry eb; gbsc_entry_from(&eb, &g2, nb, 0);
    CHECK(item_g3_to_g2(5) == 0, "F1(b): Gen-3 item 5 has no Gen-2 id");
    GbEditMon gold2 = g2; CHECK(gb_set_held_item(&gold2, ok_item), "F1(b): Gold holds a mappable item");
    CHECK(gbsc_merge_up_sel(&eb, &gold2, 0x0F, out, &r) && r.gb_item_lost, "F1(b): never_on_gb original + a Gold item sets gb_item_lost");
    /* controls: a mappable item on a plain original, and an empty Gold hand, never set the flag */
    GbscEntry ec; gbsc_entry_from(&ec, &g2, rec, 0);
    CHECK(gbsc_merge_up_sel(&ec, &g2, 0x0F, out, &r) && !r.gb_item_lost, "F1 control: a mappable item returns, no flag");
    GbEditMon none = g2; (void)gb_set_held_item(&none, 0);
    CHECK(gbsc_merge_up_sel(&ea, &none, 0x0F, out, &r) && !r.gb_item_lost, "F1 control: nothing held, no flag");
    /* M14: a never_on_gb original keeps its own Gen-3 item when Gold holds nothing (the ledger's item stays) */
    GbscEntry ed; gbsc_entry_from(&ed, &none, nb, 0);
    CHECK(gbsc_merge_up_sel(&ed, &none, 0x0F, out, &r) && pk_decode_mon(out, false, &pb) && pb.heldItem == 5 && !r.gb_item_lost && !r.item_taken_off,
        "M14: a never_on_gb original keeps its item (%u), no flag, no taken-off note", pb.heldItem);
  }
  printf("host_item_twice_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

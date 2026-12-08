/* source/gb2_warp.c cross-map writer (gb2xwarp_*) -- P472 lane X4-A (item 472).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gb2xwarp_test.c source/gb2_warp.c source/gb_riskymap.c source/gb_flags_rw.c source/gb_flags.c source/rom_gbmap2.c source/rom_gbmap.c source/gb_session.c source/gb_edit.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/data_tables.c source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_daycare.c -o /tmp/hgb2xw && /tmp/hgb2xw
 *
 * The expected numbers are an INDEPENDENT witness: every file offset below is a literal
 * (SRAM = WRAM symbol - the game's save-region delta, taken from the pinned .sym files), the
 * 16-byte map_object layout is spelled out, nothing is read back from gb2_warp.c. A missing
 * corpus SKIPS; a present one must pass. Needs the generated source/gb_fields.c.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb2_warp.h"
#include "gb_fields.h"

static int g_fail = 0, g_check = 0;
#define CHECK(c, msg) do { g_check++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

/* {MAP_OBJECTS, MASKS, STRUCTS_1_12, COUNT, PTR, SCENE_PLURAL, SCENE_SINGULAR, CMD_QUEUE, STATUS_FLAGS2, PLAYER_STATE} */
typedef struct { const char* name; GbGame g; uint32_t off[10]; } FieldCase;
static const FieldCase k_fc[2] = {
  { "Gold", GBF_G_GS,
    { 0x22BD, 0x23AD, 0x208D, 0x27B6, 0x27B7, 0x27BA, 0x27A9, 0x226D, 0x23DA, 0x24EA } },
  { "Crystal", GBF_G_CRYSTAL,
    { 0x22BC, 0x23AC, 0x208C, 0x2792, 0x2793, 0x2796, 0x2785, 0x226C, 0x23DB, 0x24EB } },
};
static const GbField k_ids[10] = {
  GBF_G2_MAP_OBJECTS, GBF_G2_OBJECT_MASKS, GBF_G2_OBJECT_STRUCTS_1_12, GBF_G2_OBJ_EVENT_COUNT,
  GBF_G2_OBJ_EVENT_PTR, GBF_G2_SCENE_SCRIPT_PTR, GBF_G2_SCENE_SCRIPT_PTR1, GBF_G2_CMD_QUEUE,
  GBF_G2_STATUS_FLAGS2, GBF_G2_PLAYER_STATE };
static const uint32_t k_len[10] = { 240, 16, 480, 1, 2, 2, 2, 64, 1, 1 };

static void test_fields(void) {
  for (int c = 0; c < 2; c++) {
    const FieldCase* f = &k_fc[c];
    for (int i = 0; i < 10; i++) {
      CHECK(gbf_off(f->g, k_ids[i]) == f->off[i], "write-set field offset equals the independent literal");
      CHECK(gbf_len(f->g, k_ids[i]) == k_len[i], "write-set field length equals the independent literal");
      CHECK(gbf_off(GBF_G_RED, k_ids[i]) == 0 && gbf_off(GBF_G_YELLOW, k_ids[i]) == 0, "Gen 1 has none of them");
    }
    /* 15 map objects x 16 B end where the masks begin (wMap15Object + 16 == wObjectMasks) */
    CHECK(f->off[0] + 240 == f->off[1], "MAP_OBJECTS 240 B (15 x 16) ends exactly at OBJECT_MASKS");
    CHECK(f->off[2] + 480 == f->off[7], "STRUCTS_1_12 (12 x 40) ends exactly at CMD_QUEUE");
    CHECK(f->off[7] + 64 == f->off[0] - 16, "CMD_QUEUE 64 B ends at wMapObjects (the player slot, 16 B before wMap1Object)");
    CHECK(f->off[4] == f->off[3] + 1 && f->off[6] < f->off[5], "count/ptr adjacent; singular scene pointer is a different cell");
  }
}

int main(void) {
  printf("host_gb2xwarp_test\n");
  test_fields();
  printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_check, g_fail);
  return g_fail ? 1 : 0;
}

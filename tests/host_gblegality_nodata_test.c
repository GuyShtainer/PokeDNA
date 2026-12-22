/* B562 S2 T5: a build WITHOUT the Game Boy fact tables must be grey, never LEGAL (model: host_evo_nodata_test.c).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests -DPDNA_HOST_TEST tests/host_gblegality_nodata_test.c tests/gen12_fixture.c \
 *      source/gb_legality.c source/gb_legal_fallback.c source/gb_edit.c source/gen1_save.c source/gen2_save.c \
 *      source/gen3_legality2.c source/gen3_legality_avail.c source/gen3_legality_hooks.c source/gen3_places.c \
 *      source/evolutions.c source/encounters.c source/statics.c source/learnsets2.c source/gen3_pidiv.c \
 *      source/gen3_edit.c source/gen3_mon.c source/gen3_save.c source/gen3_box.c source/gen3_daycare.c \
 *      source/data_tables.c source/ui_font.c -o /tmp/hgbln && /tmp/hgbln
 *
 * NOT on that line: source/gb_legal_gen.c. Without it the weak fallbacks of gb_legal_fallback.c take over, exactly as in a
 * clone that never ran tools/gen_gb_legal.py. The rules that need no table (R1-R6, R10, R12, R14) still run; a table-less
 * record is never LEGAL (grade CANNOT TELL, origin NONE, hooks absent MOVES|ENCOUNTER), and an R2 move is still ILLEGAL. */
#include <stdio.h>
#include <string.h>
#include "gb_legality.h"
#include "gb_legal_tbl.h"
#include "gen1_save.h"
#include "gen2_save.h"
#include "gen12_fixture.h"

static int g_check, g_fail;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); \
    printf("   [%d]\n", __LINE__); g_fail++; } } while (0)

static uint8_t g_img[GBF_MAX_BYTES];

/* Red Pidgey L5 (T3 row 1) or a Gold Chikorita L10, from the fixture's own list. */
static void mk(GbEditMon* e, bool gen1, uint16_t dex, uint8_t level, uint8_t m0) {
  static const GbGen1Base base = { {50, 50, 50, 50, 50}, 0, 0 };
  uint32_t n = gbf_build(gen1 ? GBF_RBY : GBF_GS, g_img, 0);
  if (gen1) {
    Gen1Save s;
    CHECK(gen1_open(g_img, n, &s) == GEN1_OK, "fixture parses");
    CHECK(gb_load(e, GB_GEN1, g_img + gen1_list_offset(&s, gbf_current_box(GBF_RBY)), gbf_current_box(GBF_RBY), 0), "load");
  } else {
    G2Save sv; G2Header hd;
    CHECK(g2_detect(g_img, n, &sv) && g2_read_header(g_img, &sv, &hd), "fixture parses");
    CHECK(gb_load(e, GB_GEN2, g_img + g2_list_offset(&sv, hd.current_box, hd.current_box), hd.current_box, 0), "load");
    CHECK(gb_set_egg(e, false) && gb_set_held_item(e, 0), "no egg, no item");
  }
  CHECK(gb_set_species(e, dex, gen1 ? &base : NULL), "species");
  CHECK(gb_set_level(e, level), "level");
  for (int i = 0; i < 4; i++) CHECK(gb_set_move(e, i, i == 0 ? m0 : 0), "move");
  CHECK(gb_set_dv(e, GB_ATK, 9) && gb_set_dv(e, GB_DEF, 8) && gb_set_dv(e, GB_SPE, 7) && gb_set_dv(e, GB_SPC, 6), "dvs");
  if (gen1) CHECK(gb_set_gen1_catch_rate(e, 0), "catch byte");
}

int main(void) {
  GbEditMon e; Pk2Report R;
  printf("T5: no table\n");
  CHECK(!gbl_have(), "the table is absent in this build");

  mk(&e, true, 16, 5, 33);                                    /* T3 row 1 */
  gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_CANNOT_TELL, "row 1 without tables is grey, not LEGAL (grade %u)", R.grade);
  CHECK(R.origin == PK2_ORG_NONE && !strcmp(R.origin_text, "Some checks are missing in this build"), "origin NONE with B560's line");
  CHECK(R.hooks_absent == (PK2_HOOK_MOVES | PK2_HOOK_ENCOUNTER), "hooks absent MOVES|ENCOUNTER (%u)", R.hooks_absent);
  CHECK(R.n == 0, "no rows (%u)", R.n);

  mk(&e, true, 16, 5, 33); e.rec[0x08] = 166;                 /* an R2 change needs no table */
  gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_ILLEGAL && R.n_invalid == 1, "R2 is still ILLEGAL without tables");

  mk(&e, false, 152, 20, 33); e.rec[0x1F] = 10;               /* R4 */
  gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_ILLEGAL, "R4 is still ILLEGAL without tables");

  mk(&e, false, 152, 10, 33);
  gb_set_dv(&e, GB_ATK, 15); gb_set_dv(&e, GB_DEF, 15); gb_set_dv(&e, GB_SPE, 15); gb_set_dv(&e, GB_SPC, 15);
  gb_legality_check(&e, &R);
  CHECK(R.n == 1 && R.row[0].sev == PK2_INFO && R.grade == PK2_CANNOT_TELL, "R14 still INFO, and the grade stays grey");

  mk(&e, false, 152, 3, 33);                                  /* R8 needs the floor table: silent here */
  gb_legality_check(&e, &R);
  CHECK(R.n == 0 && R.grade == PK2_CANNOT_TELL, "R8 does not run without the table (no accusation from a missing table)");

  mk(&e, false, 152, 10, 126);                                /* R7 needs the move list: silent here */
  gb_legality_check(&e, &R);
  CHECK(R.n == 0 && R.grade == PK2_CANNOT_TELL, "R7 does not run without the table");

  mk(&e, false, 208, 30, 20); gb_set_ppup(&e, 0, 0); e.rec[0x17] = 63;   /* Steelix, Bind at 63 PP: an Onix from Gen 1 */
  gb_legality_check(&e, &R);
  CHECK(R.n == 1 && R.row[0].sev == PK2_INFO && R.grade == PK2_CANNOT_TELL,
        "without the evolution table the old-line exemption covers every species (grade %u)", R.grade);
  gb_set_move(&e, 1, 0); gb_set_move(&e, 2, 33);              /* and an empty slot before a move */
  gb_legality_check(&e, &R);
  CHECK(R.n_suspect == 0 && R.grade == PK2_CANNOT_TELL, "nor does a gap accuse (grade %u)", R.grade);

  printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_check, g_fail);
  return g_fail ? 1 : 0;
}

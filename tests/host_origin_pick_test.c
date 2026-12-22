/* Host test for the "Where is it from?" pick list (source/origin_pick.c) and the box-sweep order
 * (source/legality_sweep.c), B560 A2 tests T6 and T7. Pure C: no saves needed.
 *
 *   cc -std=c11 -DPDNA_HOST_TEST -DPDNA_DELTA -I source tests/host_origin_pick_test.c \
 *      source/origin_pick.c source/legality_sweep.c source/gen3_legality2.c source/gen3_legality_avail.c \
 *      source/gen3_places.c source/evolutions.c source/encounters.c source/statics.c source/bank_cell.c \
 *      source/gb_edit.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c \
 *      source/gen3_save.c source/gen3_box.c source/gen3_mon.c source/gen3_edit.c source/gen3_daycare.c \
 *      source/gen3_clip.c source/gen12_convert.c source/data_tables.c source/bank_plant.c \
 *      source/gb_new_mon.c source/status_cond.c source/gb_editor.c source/gb_item_names.c \
 *      source/gb_session.c source/rom_gblearn.c source/rom_gbbase.c source/rom_gbsprite.c \
 *      source/gb_sprite_codec.c source/ui_font.c source/gb_sidecar.c source/xfer_rec.c \
 *      source/item_map_g2g3.c \
 *      -o /tmp/hop && /tmp/hop
 *
 * T6  the sweep sorts ILLEGAL, QUESTIONABLE, CANNOT TELL (by pk2_grade_rank, never the raw value,
 *     because CANNOT TELL = 3 would sort first), and lists only the first two.
 * T7  a pick never proves or accuses: every origin x every option id, offered or not.
 *     Offered: the list is the one of plan section 2.1, the result's grade is the report's grade
 *     (CANNOT TELL), the check line is the plan's, and neither the record nor the report changed
 *     by one byte. Not offered: refused. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
/* A one-row stand-in for the generated trade table (B560 C2): this test needs no ROM. PID 0xAABBCCDD
 * is "a known trade"; every other PID is not. Defined here, so the header's weak fallbacks are off. */
#define PK_TRADES_IMPL
#include "ingame_trades.h"
static const PkTradeRow s_stub = { 0xAABBCCDDu, 0x00001234u, 25, {1,2,3,4,5,6} };
bool pk_trades_have_data(void) { return true; }
int pk_trades_count(void) { return 1; }
const PkTradeRow* pk_trade_by_pid(uint32_t pid) { return pid == s_stub.pid ? &s_stub : 0; }
const PkTradeRow* pk_trade_at(int i) { return i == 0 ? &s_stub : 0; }
#include "origin_pick.h"
#include "legality_sweep.h"
#include "bank_cell.h"

static int g_fail = 0, g_checks = 0;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

static int same(const char* a, const char* b) { return a && b && strcmp(a, b) == 0; }

/* ---- T6 ---- */
static void t6(void) {
  printf("T6 sweep order\n");
  /* one hit of each grade; the CANNOT TELL one has the most rows and the lowest slot, so a
   * sort that compares raw grade values (3 > 2 > 1) puts it first and the test goes RED */
  SwHit h[3] = { { 1, PK2_CANNOT_TELL, 0, 9 }, { 5, PK2_QUESTIONABLE, 0, 1 }, { 9, PK2_ILLEGAL, 1, 0 } };
  sweep_sort(h, 3);
  CHECK(h[0].grade == PK2_ILLEGAL && h[1].grade == PK2_QUESTIONABLE && h[2].grade == PK2_CANNOT_TELL,
        "T6: ILLEGAL, QUESTIONABLE, CANNOT TELL");
  /* every input order gives that output */
  static const int perm[6][3] = { {0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0} };
  SwHit src[3] = { { 1, PK2_CANNOT_TELL, 0, 9 }, { 5, PK2_QUESTIONABLE, 0, 1 }, { 9, PK2_ILLEGAL, 1, 0 } };
  for (int p = 0; p < 6; p++) {
    SwHit t[3] = { src[perm[p][0]], src[perm[p][1]], src[perm[p][2]] };
    sweep_sort(t, 3);
    CHECK(t[0].grade == PK2_ILLEGAL && t[1].grade == PK2_QUESTIONABLE && t[2].grade == PK2_CANNOT_TELL,
          "T6: any input order sorts the same");
  }
  /* within a grade: more hard rows first, then more suspect rows, then slot order */
  SwHit w[3] = { { 7, PK2_QUESTIONABLE, 0, 2 }, { 3, PK2_QUESTIONABLE, 0, 2 }, { 9, PK2_QUESTIONABLE, 0, 5 } };
  sweep_sort(w, 3);
  CHECK(w[0].slot == 9 && w[1].slot == 3 && w[2].slot == 7, "T6: ties break on rows then slot");
  CHECK(sweep_lists(PK2_ILLEGAL) && sweep_lists(PK2_QUESTIONABLE), "T6: the two real grades are listed");
  CHECK(!sweep_lists(PK2_CANNOT_TELL) && !sweep_lists(PK2_LEGAL), "T6: CANNOT TELL and LEGAL are not listed");
  CHECK(pk2_grade_rank(PK2_LEGAL) < pk2_grade_rank(PK2_CANNOT_TELL) &&
        pk2_grade_rank(PK2_CANNOT_TELL) < pk2_grade_rank(PK2_QUESTIONABLE) &&
        pk2_grade_rank(PK2_QUESTIONABLE) < pk2_grade_rank(PK2_ILLEGAL), "T6: rank order");
}

/* ---- T7 ---- */
typedef struct { uint8_t origin, a, b; } Want;
static const Want k_want[] = {
  { PK2_ORG_GC,           OP_COLOSSEUM,      OP_XD },
  { PK2_ORG_EVENT,        OP_OFFICIAL_EVENT, OP_BONUS_DISC },
  { PK2_ORG_EVENT_EGG,    OP_BOX_EGG,        OP_OFFICIAL_EVENT },
  { PK2_ORG_MARKED_TRADE, OP_GB_GAME,        OP_INGAME_TRADE },
  { PK2_ORG_UNKNOWN,      OP_OFFICIAL_EVENT, OP_GIFT_BATTLE },
  { PK2_ORG_NONE,         OP_OFFICIAL_EVENT, OP_GIFT_BATTLE },
};

static PkMon mkmon(uint16_t species, int egg, uint8_t met_level) {
  PkMon m; memset(&m, 0, sizeof m);
  m.species = species; m.isEgg = egg; m.metLevel = met_level; m.personality = 0x12345678u;
  return m;
}
static Pk2Report mkrep(uint8_t origin, uint8_t grade) {
  Pk2Report R; memset(&R, 0, sizeof R);
  R.origin = origin; R.grade = grade;
  return R;
}

/* one line per (origin, id): the line the plan writes for it */
static const char* want_line(uint8_t origin, uint8_t id, const PkMon* m) {
  int ctl = m->isEgg || m->metLevel == 0;
  switch (id) {
    case OP_COLOSSEUM: case OP_XD: return ctl ? "Does not fit: no eggs in that game." : "No list yet. Nothing to compare.";
    case OP_BONUS_DISC:            return "Event mark found. No event list yet.";
    case OP_BOX_EGG:               return "Hatched, so it can fit. No event list yet.";
    case OP_GB_GAME:               return m->species == 277 ? "Does not fit: too new for Game Boy." : "Fits: this Pokemon is in those games.";
    case OP_INGAME_TRADE:          return "Not a trade PokeDNA knows.";   /* no trade table in this build */
    case OP_GIFT_BATTLE:           return "Not a gift PokeDNA knows.";
    case OP_OFFICIAL_EVENT:
      return origin == PK2_ORG_EVENT_EGG ? "Hatched, so it can fit. No event list yet."
           : origin == PK2_ORG_EVENT     ? "Event mark found. No event list yet."
                                         : "No event mark found. No event list yet.";
    default: return NULL;
  }
}

/* B560 C2: the in-game trade line reads the table. Known PID: "Fits"; unknown PID: "Not a trade". */
static void t_trade_line(void) {
  printf("C2 the trade pick line\n");
  PkMon m = mkmon(25, 0, 5);
  Pk2Report R = mkrep(PK2_ORG_MARKED_TRADE, PK2_CANNOT_TELL);
  OriginPick pk;
  m.personality = 0xAABBCCDDu;
  CHECK(origin_pick_check(&m, &R, OP_INGAME_TRADE, &pk) && same(pk.line, "Fits: same PID as a known trade."),
        "C2: a PID in the trade table fits");
  m.personality = 0xAABBCCDEu;
  CHECK(origin_pick_check(&m, &R, OP_INGAME_TRADE, &pk) && same(pk.line, "Not a trade PokeDNA knows."),
        "C2: a PID not in the table does not");
}

static void t7(void) {
  printf("T7 a pick never proves or accuses\n");
  int offered = 0, refused = 0;
  for (unsigned w = 0; w < sizeof k_want / sizeof k_want[0]; w++) {
    for (int v = 0; v < 2; v++) {                       /* a Pikachu, then a hatched/egg Hoenn mon */
      PkMon m = mkmon(v ? 277 : 25, v, v ? 0 : 5);
      Pk2Report R = mkrep(k_want[w].origin, PK2_CANNOT_TELL);
      PkMon m0 = m; Pk2Report R0 = R;
      uint8_t ids[OP_MAX_LIST];
      int n = origin_pick_list(&m, &R, ids);
      CHECK(n == 3 && ids[0] == k_want[w].a && ids[1] == k_want[w].b && ids[2] == OP_DONT_KNOW,
            "T7: the option list of plan 2.1, 'I don't know' last");
      for (int id = 0; id < 256; id++) {
        OriginPick pk;
        int in_list = id == k_want[w].a || id == k_want[w].b;
        int ok = origin_pick_check(&m, &R, (uint8_t)id, &pk);
        CHECK(ok == in_list, "T7: an option is checked exactly when it is offered");
        if (ok) {
          offered++;
          CHECK(pk.grade == R.grade && pk.grade == PK2_CANNOT_TELL, "T7: a pick hands back CANNOT TELL, never LEGAL or QUESTIONABLE");
          CHECK(pk.grade != PK2_LEGAL && pk.grade != PK2_QUESTIONABLE && pk.grade != PK2_ILLEGAL, "T7: never proves, never accuses");
          CHECK(same(pk.line, want_line(k_want[w].origin, (uint8_t)id, &m)), "T7: the check line of plan 2.1");
          char say[OP_SAY_LEN];
          snprintf(say, sizeof say, "You say: %s (not proven)", origin_pick_word((uint8_t)id));
          CHECK(same(pk.say, say), "T7: the 'You say' row");
        } else {
          refused++;
          CHECK(pk.line == NULL && pk.say[0] == 0 && pk.grade == 0, "T7: a refused pick leaves nothing to show");
        }
      }
      CHECK(memcmp(&m, &m0, sizeof m) == 0, "T7: the Pokemon is byte for byte unchanged");
      CHECK(memcmp(&R, &R0, sizeof R) == 0, "T7: the report is byte for byte unchanged");
    }
  }
  /* a pick exists only on a CANNOT TELL screen with every table: LEGAL, QUESTIONABLE, ILLEGAL,
   * and a missing table each give no list */
  PkMon m = mkmon(25, 0, 5);
  static const uint8_t grades[] = { PK2_LEGAL, PK2_QUESTIONABLE, PK2_ILLEGAL };
  for (unsigned g = 0; g < sizeof grades; g++) {
    Pk2Report R = mkrep(PK2_ORG_GC, grades[g]);
    uint8_t ids[OP_MAX_LIST]; OriginPick pk;
    CHECK(origin_pick_list(&m, &R, ids) == 0 && !origin_pick_check(&m, &R, OP_XD, &pk), "T7: no pick unless CANNOT TELL");
  }
  static const uint8_t bits[] = { PK2_HOOK_MOVES, PK2_HOOK_ENCOUNTER, PK2_HOOK_EVO };
  for (unsigned b = 0; b < sizeof bits; b++) {
    Pk2Report R = mkrep(PK2_ORG_UNKNOWN, PK2_CANNOT_TELL);
    R.hooks_absent = bits[b];
    uint8_t ids[OP_MAX_LIST];
    CHECK(origin_pick_list(&m, &R, ids) == 0, "T7: a missing table gives no pick");
    CHECK(same(origin_sub_text(&R), "Some checks are missing in this build"), "T7: the missing-table line");
  }
  { Pk2Report R = mkrep(PK2_ORG_UNKNOWN, PK2_CANNOT_TELL); R.hooks_absent = PK2_HOOK_PIDIV;
    uint8_t ids[OP_MAX_LIST];
    CHECK(origin_pick_list(&m, &R, ids) == 3, "T7: a missing RNG family does not block the pick (it blocks no verdict)"); }
  /* origins with their own answer have no list even when grey */
  static const uint8_t none[] = { PK2_ORG_WILD, PK2_ORG_TRADE, PK2_ORG_HATCHED, PK2_ORG_EGG, PK2_ORG_PLACED };
  for (unsigned o = 0; o < sizeof none; o++) {
    Pk2Report R = mkrep(none[o], PK2_CANNOT_TELL);
    uint8_t ids[OP_MAX_LIST];
    CHECK(origin_pick_list(&m, &R, ids) == 0, "T7: an origin PokeDNA found has no list");
  }
  { OriginPick pk; Pk2Report R = mkrep(PK2_ORG_UNKNOWN, PK2_CANNOT_TELL);
    CHECK(!origin_pick_check(&m, &R, OP_DONT_KNOW, &pk), "T7: I don't know clears and checks nothing"); }
  /* ids 20 and up stay free for the Game Boy checker */
  for (int id = OP_GB_FIRST; id < 256; id++)
    CHECK(origin_pick_word((uint8_t)id) == NULL, "T7: ids 20 and up are not used here");
  /* sub text */
  { Pk2Report R = mkrep(PK2_ORG_NONE, PK2_CANNOT_TELL);
    CHECK(same(origin_sub_text(&R), "PokeDNA does not know this origin"), "T7: NONE has a line");
    strcpy(R.origin_text, "Wild, ROUTE 119"); R.origin = PK2_ORG_WILD; R.grade = PK2_LEGAL;
    CHECK(same(origin_sub_text(&R), "Wild, ROUTE 119"), "T7: the origin line is the sub text"); }
  printf("     %d picks checked, %d refused\n", offered, refused);
}

/* ---- T6b: the sweep skips native Game Boy cells ---- */
static void t6b(void) {
  printf("T6b sweep skips native Game Boy cells\n");
  uint8_t cell[BC_CELL_BYTES], g3[BC_CELL_BYTES];
  memset(cell, 0, sizeof cell);
  cell[0] = BC_MAGIC_0; cell[1] = BC_MAGIC_1; cell[2] = BC_MAGIC_2; cell[3] = BC_MAGIC_3;
  cell[BC_OFF_GEN] = 1; cell[BC_OFF_OLDBUILD] = BC_OLDBUILD_BYTE;
  cell[30] = 0x77;
  uint32_t id = bc_ident32(cell);
  memcpy(cell + BC_OFF_IDENT32, &id, 4);   /* host is little-endian */
  CHECK(bc_is_native(cell), "T6b: the forged cell is a native Game Boy cell");
  CHECK(sweep_skips_cell(cell), "T6b: a native cell is skipped");
  memset(g3, 0, sizeof g3);
  g3[0] = 0x12; g3[20] = 25;
  CHECK(!sweep_skips_cell(g3), "T6b: a Gen-3 cell beside it is not skipped");
  memset(g3, 0, sizeof g3);
  CHECK(!sweep_skips_cell(g3), "T6b: an empty cell is not skipped");
  cell[30] ^= 1;
  CHECK(!sweep_skips_cell(cell), "T6b: a damaged native cell (ident32 wrong) is not skipped");
}

int main(void) {
  t6();
  t6b();
  t7();
  t_trade_line();
  printf("host_origin_pick_test: %d checks, %d failures\n", g_checks, g_fail);
  printf(g_fail ? "host_origin_pick_test: FAILED\n" : "host_origin_pick_test: ALL PASS\n");
  return g_fail != 0;
}

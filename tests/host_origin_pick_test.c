/* Host test for the "Where is it from?" pick list (source/origin_pick.c) and the box-sweep order
 * (source/legality_sweep.c), B560 A2 tests T6 and T7. Pure C: no saves needed.
 *
 *   cc -std=c11 -DPDNA_HOST_TEST -DPDNA_DELTA -I source -I tests tests/host_origin_pick_test.c \
 *      source/origin_pick.c source/legality_sweep.c source/gen3_legality2.c source/gen3_legality_avail.c \
 *      source/gen3_places.c source/evolutions.c source/encounters.c source/statics.c source/bank_cell.c \
 *      source/gb_edit.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c \
 *      source/gen3_save.c source/gen3_box.c source/gen3_mon.c source/gen3_edit.c source/gen3_daycare.c \
 *      source/gen3_clip.c source/gen12_convert.c source/data_tables.c source/bank_plant.c \
 *      source/gb_new_mon.c source/status_cond.c source/gb_editor.c source/gb_item_names.c \
 *      source/gb_session.c source/rom_gblearn.c source/rom_gbbase.c source/rom_gbsprite.c \
 *      source/gb_sprite_codec.c source/ui_font.c source/gb_sidecar.c source/xfer_rec.c \
 *      source/item_map_g2g3.c source/gb_legality.c source/gb_legal_gen.c tests/gen12_fixture.c \
 *      source/gift_check.c source/gen3_legality_hooks.c source/learnsets2.c source/gen3_pidiv.c \
 *      -o /tmp/hop && /tmp/hop
 *
 * T6  the sweep sorts ILLEGAL, QUESTIONABLE, CANNOT TELL (by pk2_grade_rank, never the raw value,
 *     because CANNOT TELL = 3 would sort first), and lists only the first two.
 * T7  a pick never proves or accuses: every origin x every option id, offered or not.
 *     Offered: the list is the one of plan section 2.1, the result's grade is the report's grade
 *     (CANNOT TELL), the check line is the plan's, and neither the record nor the report changed
 *     by one byte. Not offered: refused.
 * T8  (B562) the same for a Game Boy Pokemon: records built by the fixture, judged by the real
 *     gb_legality_check, the four grey cases x every id, and the check lines of plan section 2. */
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
#include "gb_legality.h"
#include "gb_legal_tbl.h"
#include "gen1_save.h"
#include "gen2_save.h"
#include "gen12_fixture.h"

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
    case OP_COLOSSEUM:             return ctl ? "Does not fit: no eggs in that game." : "Not on the Colosseum list.";
    case OP_XD:                    return ctl ? "Does not fit: no eggs in that game." : "Not on the XD list.";
    case OP_BONUS_DISC:            return "Not a GameCube gift PokeDNA knows.";
    case OP_BOX_EGG:               return "Hatched, so it can fit. Eggs are not listed.";
    case OP_GB_GAME:               return m->species == 277 ? "Does not fit: too new for Game Boy." : "Fits: this Pokemon is in those games.";
    case OP_INGAME_TRADE:          return "Not a trade PokeDNA knows.";   /* no trade table in this build */
    case OP_GIFT_BATTLE:           return "Not a gift PokeDNA knows.";
    case OP_OFFICIAL_EVENT:
      return origin == PK2_ORG_EVENT_EGG ? "Hatched, so it can fit. Eggs are not listed."
           : origin == PK2_ORG_EVENT     ? "Event mark found. Not on the list."
                                         : "No event mark found. Not on the list.";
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
      if (k_want[w].origin == PK2_ORG_EVENT) m.ribbons = 1u << 31;   /* that origin means the event mark is set */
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
  /* ids 20..22 are the Game Boy options (T8 offers them); nothing above has a word */
  CHECK(same(origin_pick_word(OP_GB_STADIUM), "Pokemon Stadium") && same(origin_pick_word(OP_GB_GLITCH), "Glitch in the game") &&
        same(origin_pick_word(OP_GB_VC), "Virtual Console"), "T7: the three Game Boy words");
  CHECK(OP_GB_STADIUM == 20 && OP_GB_GLITCH == 21 && OP_GB_VC == 22, "T7: the Game Boy ids are stable");
  for (int id = OP_GB_VC + 1; id < 256; id++)
    CHECK(origin_pick_word((uint8_t)id) == NULL, "T7: no word above the Game Boy ids");
  /* sub text */
  { Pk2Report R = mkrep(PK2_ORG_NONE, PK2_CANNOT_TELL);
    CHECK(same(origin_sub_text(&R), "PokeDNA does not know this origin"), "T7: NONE has a line");
    strcpy(R.origin_text, "Wild, ROUTE 119"); R.origin = PK2_ORG_WILD; R.grade = PK2_LEGAL;
    CHECK(same(origin_sub_text(&R), "Wild, ROUTE 119"), "T7: the origin line is the sub text"); }
  printf("     %d picks checked, %d refused\n", offered, refused);
}

/* B577: the pick asks the lists first. Their answer follows the record's own event mark, not the
 * report's origin, so a marked record under "unknown" tells the two apart. */
static void t_gift_wired(void) {
  printf("B577 a pick reads the event lists\n");
  PkMon m = mkmon(25, 0, 5);
  m.ribbons = 1u << 31;
  Pk2Report R = mkrep(PK2_ORG_UNKNOWN, PK2_CANNOT_TELL);
  OriginPick pk;
  CHECK(origin_pick_check(&m, &R, OP_OFFICIAL_EVENT, &pk) && same(pk.line, "Event mark found. Not on the list."),
        "B577: the event lists answer the pick");
  CHECK(pk.grade == PK2_CANNOT_TELL, "B577: and the pick still does not grade");
}

/* ---- T6b: native Game Boy cells are told apart from Gen-3 ones ---- */
static void t6b(void) {
  printf("T6b native Game Boy cells are told apart\n");
  uint8_t cell[BC_CELL_BYTES], g3[BC_CELL_BYTES];
  memset(cell, 0, sizeof cell);
  cell[0] = BC_MAGIC_0; cell[1] = BC_MAGIC_1; cell[2] = BC_MAGIC_2; cell[3] = BC_MAGIC_3;
  cell[BC_OFF_GEN] = 1; cell[BC_OFF_OLDBUILD] = BC_OLDBUILD_BYTE;
  cell[30] = 0x77;
  uint32_t id = bc_ident32(cell);
  memcpy(cell + BC_OFF_IDENT32, &id, 4);   /* host is little-endian */
  CHECK(bc_is_native(cell), "T6b: the forged cell is a native Game Boy cell");
  memset(g3, 0, sizeof g3);
  g3[0] = 0x12; g3[20] = 25;
  CHECK(!bc_is_native(g3), "T6b: a Gen-3 cell beside it is not native");
  memset(g3, 0, sizeof g3);
  CHECK(!bc_is_native(g3), "T6b: an empty cell is not native");
  cell[30] ^= 1;
  CHECK(!bc_is_native(cell), "T6b: a damaged native cell (ident32 wrong) is not native");
}

/* ---- T8: Game Boy (B562) ---- */
enum { G_RBY, G_GS, G_CRYSTAL };
static uint8_t g_img[GBF_MAX_BYTES];

/* One Pokemon of the fixture's own list, overwritten: species, level, two moves, OT id, plain DVs. */
static void mk(GbEditMon* e, int game, uint16_t dex, uint8_t level, uint8_t m0, uint8_t m1, uint16_t otid) {
  static const GbGen1Base base = { {50, 50, 50, 50, 50}, 0, 0 };
  static const GbfGame gm[3] = { GBF_RBY, GBF_GS, GBF_CRYSTAL };
  static const uint8_t ot[GB_NAME_BYTES] = { 0x99, 0x90, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50 };
  uint32_t n = gbf_build(gm[game], g_img, 0);
  int ok = 0;
  if (game == G_RBY) {
    Gen1Save s;
    ok = gen1_open(g_img, n, &s) == GEN1_OK &&
         gb_load(e, GB_GEN1, g_img + gen1_list_offset(&s, gbf_current_box(gm[game])), gbf_current_box(gm[game]), 0);
  } else {
    G2Save sv; G2Header hd;
    ok = g2_detect(g_img, n, &sv) && g2_read_header(g_img, &sv, &hd) &&
         gb_load(e, GB_GEN2, g_img + g2_list_offset(&sv, hd.current_box, hd.current_box), hd.current_box, 0);
  }
  CHECK(ok, "T8: fixture loads");
  e->has_caught = (game == G_CRYSTAL);
  if (e->gen == GB_GEN2) { ok = gb_set_egg(e, false) && gb_set_held_item(e, 0); e->rec[0x1D] = 0; e->rec[0x1E] = 0; CHECK(ok, "T8: no egg, no item"); }
  ok = gb_set_species(e, dex, e->gen == GB_GEN1 ? &base : NULL) && gb_set_level(e, level) &&
       gb_set_move(e, 0, m0) && gb_set_move(e, 1, m1) && gb_set_move(e, 2, 0) && gb_set_move(e, 3, 0) &&
       gb_set_dv(e, GB_ATK, 9) && gb_set_dv(e, GB_DEF, 8) && gb_set_dv(e, GB_SPE, 7) && gb_set_dv(e, GB_SPC, 6);
  gb_set_otid(e, otid);
  gb_set_otname_raw(e, ot);
  if (e->gen == GB_GEN1) ok = ok && gb_set_gen1_catch_rate(e, 0);
  if (game == G_CRYSTAL) ok = ok && gb_set_caught(e, 2, level < 10 ? level : 10, 5, 0);
  CHECK(ok, "T8: record built");
}

/* The line of each offered option, in list order; the list is these ids then "I don't know". */
typedef struct { uint8_t id; const char* line; } GbOpt;
#define NOLIST "No event list yet. Nothing to compare."

static void grey(const char* name, const GbEditMon* e, const GbOpt* w, int nw) {
  Pk2Report R;
  gb_legality_check(e, &R);
  CHECK(R.grade == PK2_CANNOT_TELL, name);
  const GbEditMon e0 = *e; const Pk2Report R0 = R;
  uint8_t ids[OP_MAX_LIST];
  int n = origin_pick_list_gb(e, &R, ids);
  CHECK(n == nw + 1, name);
  if (n != nw + 1) { printf("     %s: %d options\n", name, n); return; }
  for (int i = 0; i < nw; i++) CHECK(ids[i] == w[i].id, name);
  CHECK(ids[nw] == OP_DONT_KNOW, name);
  for (int id = 0; id < 256; id++) {
    OriginPick pk;
    const char* line = NULL;
    for (int i = 0; i < nw; i++) if (w[i].id == id) line = w[i].line;
    memset(&pk, 0x5A, sizeof pk);
    int ok = origin_pick_check_gb(e, &R, (uint8_t)id, &pk);
    CHECK(ok == (line != NULL), name);
    if (ok) {
      CHECK(pk.grade == R0.grade, "T8: a pick never changes the grade");
      CHECK(same(pk.line, line), name);
      if (!same(pk.line, line)) printf("     %s id %d: got \"%s\"\n", name, id, pk.line);
      char say[OP_SAY_LEN];
      snprintf(say, sizeof say, "You say: %s (not proven)", origin_pick_word((uint8_t)id));
      CHECK(same(pk.say, say), "T8: the 'You say' row");
    } else {
      CHECK(pk.line == NULL && pk.say[0] == 0 && pk.grade == 0, "T8: a refused pick leaves nothing to show");
    }
  }
  CHECK(memcmp(e, &e0, sizeof e0) == 0, "T8: the record is byte for byte unchanged");
  CHECK(memcmp(&R, &R0, sizeof R) == 0, "T8: the report is byte for byte unchanged");
}

static void no_list(const char* name, const GbEditMon* e, const Pk2Report* R) {
  uint8_t ids[OP_MAX_LIST];
  CHECK(origin_pick_list_gb(e, R, ids) == 0, name);
  for (int id = 0; id < 256; id++) {
    OriginPick pk;
    CHECK(!origin_pick_check_gb(e, R, (uint8_t)id, &pk) && pk.line == NULL && pk.say[0] == 0, name);
  }
}

static void t8(void) {
  printf("T8 Game Boy picks\n");
  GbEditMon e;
  const GbOpt mew_vc[]  = { {OP_OFFICIAL_EVENT, NOLIST}, {OP_GB_GLITCH, "Fits: a known trick makes this one."},
                            {OP_GB_VC, "Fits: OT id 22796."} };
  const GbOpt mew_not[] = { {OP_OFFICIAL_EVENT, NOLIST}, {OP_GB_GLITCH, "Fits: a known trick makes this one."},
                            {OP_GB_VC, "Does not fit: that one has OT id 22796."} };
  mk(&e, G_GS, 151, 5, 1, 0, 22796);      grey("T8: Gold Mew, OT id 22796", &e, mew_vc, 3);
  mk(&e, G_GS, 151, 5, 1, 0, 22797);      grey("T8: Gold Mew, another OT id", &e, mew_not, 3);
  mk(&e, G_RBY, 151, 5, 1, 0, 22796);     grey("T8: Red Mew, OT id 22796", &e, mew_vc, 3);

  const GbOpt cel29[] = { {OP_OFFICIAL_EVENT, NOLIST}, {OP_GB_VC, "Does not fit: it starts at level 30."} };
  const GbOpt cel30[] = { {OP_OFFICIAL_EVENT, NOLIST}, {OP_GB_VC, "Fits: level 30 or more, as in Crystal."} };
  mk(&e, G_CRYSTAL, 251, 29, 33, 0, 12345); grey("T8: Celebi L29", &e, cel29, 2);
  mk(&e, G_CRYSTAL, 251, 30, 33, 0, 12345); grey("T8: Celebi L30", &e, cel30, 2);

  const GbOpt gift[] = { {OP_GB_STADIUM, "Fits: a known Stadium gift."}, {OP_OFFICIAL_EVENT, NOLIST} };
  const GbOpt nope[] = { {OP_GB_STADIUM, "Not a Stadium gift PokeDNA knows."}, {OP_OFFICIAL_EVENT, NOLIST} };
  CHECK(!gbl_can_learn(152, 126) && !gbl_can_learn(152, 57) && !gbl_can_learn(25, 57), "T8 premise: foreign moves");
  mk(&e, G_GS, 152, 10, 33, 126, 2000);   grey("T8: one move, OT id 2000", &e, gift, 2);
  mk(&e, G_GS, 152, 10, 33, 126, 2001);   grey("T8: one move, OT id 2001", &e, gift, 2);
  mk(&e, G_GS, 152, 10, 33, 126, 1999);   grey("T8: one move, OT id 1999", &e, nope, 2);
  mk(&e, G_GS, 152, 10, 33, 126, 2002);   grey("T8: one move, OT id 2002", &e, nope, 2);
  mk(&e, G_RBY, 25, 5, 84, 57, 12345);    grey("T8: Surf on Pikachu, another OT id", &e, gift, 2);
  mk(&e, G_RBY, 26, 20, 84, 57, 12345);   grey("T8: Surf on Raichu, another OT id", &e, gift, 2);
  mk(&e, G_GS, 152, 10, 33, 57, 12345);   grey("T8: Surf on Chikorita is no gift", &e, nope, 2);

  const GbOpt low[] = { {OP_OFFICIAL_EVENT, NOLIST} };
  mk(&e, G_GS, 249, 5, 177, 0, 12345);    grey("T8: Lugia L5", &e, low, 1);
  CHECK(!gbl_can_learn(249, 33), "T8 premise: Lugia does not learn Tackle");
  mk(&e, G_GS, 249, 5, 177, 33, 2000);    grey("T8: Lugia L5 with a foreign move: the low-level list", &e, low, 1);
  mk(&e, G_GS, 249, 40, 177, 33, 2000);   grey("T8: Lugia L40 with a foreign move: the one-move list", &e, gift, 2);

  /* no list: every other grade, from real reports and from a grey report with its grade changed */
  Pk2Report R;
  mk(&e, G_GS, 16, 10, 16, 0, 12345);     gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_LEGAL, "T8 premise: LEGAL");                     no_list("T8: LEGAL has no list", &e, &R);
  mk(&e, G_GS, 152, 10, 126, 56, 12345);  gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_QUESTIONABLE, "T8 premise: QUESTIONABLE");       no_list("T8: QUESTIONABLE has no list", &e, &R);
  mk(&e, G_GS, 151, 20, 1, 0, 22796);     e.rec[0x1F] = 10;             gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_ILLEGAL && R.origin == PK2_ORG_EVENT, "T8 premise: an ILLEGAL Mew");
  no_list("T8: ILLEGAL has no list", &e, &R);
  mk(&e, G_GS, 151, 5, 1, 0, 22796);
  static const uint8_t grades[] = { PK2_LEGAL, PK2_QUESTIONABLE, PK2_ILLEGAL };
  for (unsigned g = 0; g < sizeof grades; g++) {
    gb_legality_check(&e, &R); R.grade = grades[g];                     no_list("T8: only CANNOT TELL has a list", &e, &R);
  }
  gb_legality_check(&e, &R); R.origin = PK2_ORG_NONE; R.hooks_absent = PK2_HOOK_MOVES;
  no_list("T8: a missing table has no list", &e, &R);
}

int main(void) {
  t6();
  t6b();
  t7();
  t_gift_wired();
  t_trade_line();
  t8();
  printf("host_origin_pick_test: %d checks, %d failures\n", g_checks, g_fail);
  printf(g_fail ? "host_origin_pick_test: FAILED\n" : "host_origin_pick_test: ALL PASS\n");
  return g_fail != 0;
}

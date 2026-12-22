/* B562 S2 host test: source/gb_legality.c, the Game Boy legitimacy checker (plan section 8: T1, T3, T4, T6).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gblegality_test.c tests/gen12_fixture.c \
 *      source/gb_legality.c source/gb_legal_gen.c source/gb_edit.c source/bank_cell.c source/gen1_save.c \
 *      source/gen2_save.c source/gen3_legality2.c <the Gen-3 sources gen3_legality2.c links, see run line below> \
 *      -o /tmp/hgbleg && /tmp/hgbleg
 *
 *   The full line (one command, as used by the lane):
 *   cc -std=c11 -Wall -Wextra -I source -I tests -DPDNA_HOST_TEST tests/host_gblegality_test.c tests/gen12_fixture.c \
 *      source/gb_legality.c source/gb_legal_gen.c source/gb_edit.c source/bank_cell.c source/gen1_save.c source/gen2_save.c \
 *      source/gen1_write.c source/gen2_write.c source/gen3_save.c source/gen3_box.c source/gen3_mon.c source/gen3_edit.c \
 *      source/gen3_daycare.c source/gen3_clip.c source/gen12_convert.c source/data_tables.c source/bank_plant.c \
 *      source/gb_new_mon.c source/status_cond.c source/gb_editor.c source/gb_item_names.c source/gb_session.c \
 *      source/rom_gblearn.c source/rom_gbbase.c source/rom_gbsprite.c source/gb_sprite_codec.c source/ui_font.c \
 *      source/gb_sidecar.c source/xfer_rec.c source/item_map_g2g3.c source/gen3_legality2.c \
 *      source/gen3_legality_avail.c source/gen3_legality_hooks.c source/gen3_places.c source/evolutions.c \
 *      source/encounters.c source/statics.c source/learnsets2.c source/gen3_pidiv.c \
 *      -o /tmp/hgbleg && /tmp/hgbleg
 *
 * T1  the four real saves (Red, Yellow, Gold, Crystal), every box and the party: 970 Pokemon, none ILLEGAL or
 *     QUESTIONABLE, grey exactly 12 / 2 / 1 / 2. Grey and odd ones are printed by save, box, slot, species (no names
 *     of nicknames or trainers). SKIPs when a save is absent. The saves are read into memory (a copy), never written.
 * T3  17 built records the games make: none QUESTIONABLE or ILLEGAL, stated origin and grade.
 * T4  one record per rule R1-R14 (R3 twice) fires its row with its grade.
 * T6  a native Bank cell (bc_pack, bc_unpack) gives the same report as the save record; Gold ignores caught bytes.
 * No nickname, OT name or decomp text is stored; OT names are invented. */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "gb_legality.h"
#include "gb_legal_tbl.h"
#include "gb_edit.h"
#include "gen1_save.h"
#include "gen2_save.h"
#include "bank_cell.h"
#include "data_tables.h"
#include "gen12_fixture.h"

static int g_check, g_fail;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); \
    printf("   [%d]\n", __LINE__); g_fail++; } } while (0)

/* ---- report helpers ---- */
static int count_sev(const Pk2Report* R, uint8_t sev) {
  int n = 0;
  for (int i = 0; i < R->n; i++) n += R->row[i].sev == sev;
  return n;
}
static bool has_text(const Pk2Report* R, const char* t) {
  for (int i = 0; i < R->n; i++) if (strstr(R->row[i].text, t)) return true;
  return false;
}
static int count_text(const Pk2Report* R, const char* t) {
  int n = 0;
  for (int i = 0; i < R->n; i++) n += strstr(R->row[i].text, t) != NULL;
  return n;
}
static void dump(const Pk2Report* R) {
  printf("     grade %u origin %u \"%s\" rows %u\n", R->grade, R->origin, R->origin_text, R->n);
  for (int i = 0; i < R->n; i++) printf("       cat %u sev %u \"%s\"\n", R->row[i].cat, R->row[i].sev, R->row[i].text);
}

/* ---- T1: the real saves ---- */
static uint8_t g_sav[GBF_MAX_BYTES + 64];
static uint32_t read_copy(const char* name, uint8_t* buf, uint32_t cap) {
  char p[512]; FILE* f; uint32_t n;
  snprintf(p, sizeof p, "%s/gb/%s", PDNA_ROMS, name);
  f = fopen(p, "rb");
  if (!f) return 0;
  n = (uint32_t)fread(buf, 1, cap, f);
  fclose(f);
  return n;
}
typedef struct { int total, legal, grey, quest, illegal, info_rows, dv15; } Tally;

static void judge(Tally* t, const char* save, int box, int slot, const GbEditMon* e) {
  Pk2Report R;
  gb_legality_check(e, &R);
  t->total++;
  if (R.grade == PK2_ILLEGAL) t->illegal++;
  else if (R.grade == PK2_QUESTIONABLE) t->quest++;
  else if (R.grade == PK2_CANNOT_TELL) t->grey++;
  else t->legal++;
  t->info_rows += count_sev(&R, PK2_INFO);
  t->dv15 += count_text(&R, "All four DVs");
  if (R.grade != PK2_LEGAL || R.n > count_text(&R, "All four DVs")) {
    printf("  odd: %s box %d slot %d dex %u: grade %u, origin \"%s\"", save, box, slot, gb_get_species_dex(e),
           R.grade, R.origin_text);
    for (int i = 0; i < R.n; i++) printf("; [%u] %s", R.row[i].sev, R.row[i].text);
    printf("\n");
  }
}
static bool real_gen1(const char* file, Tally* t) {
  Gen1Save s;
  uint32_t n = read_copy(file, g_sav, sizeof g_sav);
  if (!n) { printf("  SKIP %s (absent)\n", file); return false; }
  CHECK(gen1_open(g_sav, n, &s) == GEN1_OK, "%s parses", file);
  for (int box = 0; box <= GEN1_NUM_BOXES; box++) {
    uint32_t off = gen1_list_offset(&s, box);
    int cnt = gen1_count(&s, box);
    if (!off || cnt <= 0) continue;
    for (int slot = 0; slot < cnt; slot++) {
      GbEditMon e;
      if (gb_load(&e, GB_GEN1, g_sav + off, box, slot)) judge(t, file, box, slot, &e);
      else CHECK(0, "%s box %d slot %d did not load", file, box, slot);
    }
  }
  return true;
}
static bool real_gen2(const char* file, Tally* t) {
  G2Save sv; G2Header hd;
  uint32_t n = read_copy(file, g_sav, sizeof g_sav);
  if (!n) { printf("  SKIP %s (absent)\n", file); return false; }
  CHECK(g2_detect(g_sav, n, &sv) && g2_read_header(g_sav, &sv, &hd), "%s parses", file);
  for (int box = 0; box <= G2_BOX_PARTY; box++) {
    uint32_t off = g2_list_offset(&sv, box, hd.current_box);
    int cnt;
    if (!off) continue;
    cnt = g2_list_count(g_sav + off, box);
    for (int slot = 0; slot < cnt; slot++) {
      GbEditMon e;
      if (!gb_load(&e, GB_GEN2, g_sav + off, box, slot)) { CHECK(0, "%s box %d slot %d did not load", file, box, slot); continue; }
      e.has_caught = (sv.version == G2_VER_CRYSTAL);
      judge(t, file, box, slot, &e);
    }
  }
  return true;
}
static void t1(void) {
  static const struct { const char* f; int gen; int total, grey; } sv[4] = {
    {"Red.sav", 1, 241, 12}, {"Yellow.sav", 1, 165, 2}, {"Gold.sav", 2, 280, 1}, {"Crystal.sav", 2, 284, 2} };
  printf("T1: the four real saves\n");
  for (int i = 0; i < 4; i++) {
    Tally t; bool ran;
    memset(&t, 0, sizeof t);
    ran = sv[i].gen == 1 ? real_gen1(sv[i].f, &t) : real_gen2(sv[i].f, &t);
    if (!ran) continue;
    printf("  %-12s %d Pokemon: %d legal, %d grey, %d QUESTIONABLE, %d ILLEGAL (%d INFO rows, %d of them all-DVs-15)\n",
           sv[i].f, t.total, t.legal, t.grey, t.quest, t.illegal, t.info_rows, t.dv15);
    CHECK(t.total == sv[i].total, "%s: %d Pokemon, wanted %d", sv[i].f, t.total, sv[i].total);
    CHECK(t.illegal == 0 && t.quest == 0, "%s: a real Pokemon is accused (%d ILLEGAL, %d QUESTIONABLE)", sv[i].f, t.illegal, t.quest);
    CHECK(t.grey == sv[i].grey, "%s: %d grey, wanted %d", sv[i].f, t.grey, sv[i].grey);
  }
}

/* ---- built records ---- */
enum { G_RBY = 0, G_GS = 1, G_CRYSTAL = 2 };
#define PP1_OFF 0x1D
#define PP2_OFF 0x17
#define MV1_OFF 0x08
#define MV2_OFF 0x02
static uint8_t g_img[GBF_MAX_BYTES];

static void poke_move(GbEditMon* e, int i, uint8_t m) { e->rec[(e->gen == GB_GEN1 ? MV1_OFF : MV2_OFF) + i] = m; }
static void poke_pp(GbEditMon* e, int i, uint8_t v) { e->rec[(e->gen == GB_GEN1 ? PP1_OFF : PP2_OFF) + i] = v; }

/* A record from the fixture's own list, then overwritten through the setters: species, level, moves, DVs,
 * OT id, an invented OT name, no egg, no item, and for Crystal a caught level of 10 or less. */
static void mk(GbEditMon* e, int game, uint16_t dex, uint8_t level, const uint8_t mv[4]) {
  static const GbGen1Base base = { {50, 50, 50, 50, 50}, 0, 0 };
  static const GbfGame gm[3] = { GBF_RBY, GBF_GS, GBF_CRYSTAL };
  static const uint8_t ot[GB_NAME_BYTES] = { 0x99, 0x90, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50, 0x50 };
  uint32_t n = gbf_build(gm[game], g_img, 0);
  if (game == G_RBY) {
    Gen1Save s;
    CHECK(gen1_open(g_img, n, &s) == GEN1_OK, "fixture Gen 1 parses");
    CHECK(gb_load(e, GB_GEN1, g_img + gen1_list_offset(&s, gbf_current_box(gm[game])), gbf_current_box(gm[game]), 0), "load");
  } else {
    G2Save sv; G2Header hd;
    CHECK(g2_detect(g_img, n, &sv) && g2_read_header(g_img, &sv, &hd), "fixture Gen 2 parses");
    CHECK(gb_load(e, GB_GEN2, g_img + g2_list_offset(&sv, hd.current_box, hd.current_box), hd.current_box, 0), "load");
  }
  e->has_caught = (game == G_CRYSTAL);
  if (e->gen == GB_GEN2) { CHECK(gb_set_egg(e, false), "egg off"); CHECK(gb_set_held_item(e, 0), "no item"); e->rec[0x1D] = 0; e->rec[0x1E] = 0; }
  CHECK(gb_set_species(e, dex, e->gen == GB_GEN1 ? &base : NULL), "species %u", dex);
  CHECK(gb_set_level(e, level), "level %u", level);
  for (int i = 0; i < 4; i++) CHECK(gb_set_move(e, i, mv[i]), "move %d", i);
  CHECK(gb_set_dv(e, GB_ATK, 9) && gb_set_dv(e, GB_DEF, 8) && gb_set_dv(e, GB_SPE, 7) && gb_set_dv(e, GB_SPC, 6), "dvs");
  gb_set_otid(e, 12345);
  gb_set_otname_raw(e, ot);
  if (e->gen == GB_GEN1) CHECK(gb_set_gen1_catch_rate(e, 0), "catch byte");
  if (game == G_CRYSTAL) CHECK(gb_set_caught(e, 2, level < 10 ? level : 10, 5, 0), "caught");
}
static void mv4(uint8_t o[4], int a, int b, int c, int d) { o[0] = (uint8_t)a; o[1] = (uint8_t)b; o[2] = (uint8_t)c; o[3] = (uint8_t)d; }

/* grade, origin, number of INFO / QUESTIONABLE / ILLEGAL rows, and (if given) a row text that must be present */
static void expect(const char* name, const GbEditMon* e, uint8_t grade, uint8_t origin, int ninfo, int nsus, int nill, const char* text) {
  Pk2Report R;
  gb_legality_check(e, &R);
  bool ok = R.grade == grade && R.origin == origin && count_sev(&R, PK2_INFO) == ninfo &&
            count_sev(&R, PK2_SUSPECT) == nsus && count_sev(&R, PK2_INVALID) == nill && (!text || has_text(&R, text));
  CHECK(ok, "%s: wanted grade %u origin %u info %d questionable %d illegal %d text \"%s\"", name, grade, origin, ninfo, nsus, nill, text ? text : "");
  if (!ok) dump(&R);
  for (int i = 0; i < R.n; i++) CHECK(strlen(R.row[i].text) <= 39, "%s: row text over 39 characters", name);
}

/* ---- T3 ---- */
static void t3(void) {
  GbEditMon e; uint8_t m[4];
  printf("T3: records the games make\n");
  mv4(m, 33, 0, 0, 0); mk(&e, G_RBY, 16, 5, m);
  expect("1 Red Pidgey L5", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
  mv4(m, 33, 0, 0, 0); mk(&e, G_RBY, 101, 3, m); e.otname[0] = 0x5D;
  expect("2 Red Electrode L3, OT first byte 5D", &e, PK2_LEGAL, PK2_ORG_TRADE, 0, 0, 0, NULL);
  mv4(m, 84, 45, 0, 0); mk(&e, G_RBY, 25, 5, m); gb_set_gen1_catch_rate(&e, 163);
  expect("3 Yellow Pikachu L5, catch byte 163", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
  mv4(m, 119, 0, 0, 0); mk(&e, G_RBY, 17, 40, m); poke_pp(&e, 0, 63);
  expect("4 Red Pidgeotto, Mirror Move at 63 PP", &e, PK2_LEGAL, PK2_ORG_WILD, 1, 0, 0, "PP from a battle glitch");
  mv4(m, 122, 0, 0, 0); mk(&e, G_RBY, 94, 40, m); gb_set_gen1_catch_rate(&e, 173);
  expect("5 Red Gengar, catch byte 173", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
  CHECK(!gbl_can_learn(25, 19) && !gbl_can_learn(25, 57), "row 6 premise: Pikachu's line learns neither Surf nor Fly");
  mv4(m, 57, 19, 0, 0); mk(&e, G_GS, 25, 20, m);
  expect("6 Pikachu with Surf and Fly", &e, PK2_CANNOT_TELL, PK2_ORG_UNKNOWN, 2, 0, 0, "event move");
  mv4(m, 33, 0, 0, 0); mk(&e, G_GS, 101, 23, m);
  expect("7 Gold Electrode L23", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
  mv4(m, 30, 0, 0, 0); mk(&e, G_GS, 112, 10, m);
  gb_set_dv(&e, GB_ATK, 7); gb_set_dv(&e, GB_DEF, 7); gb_set_dv(&e, GB_SPE, 6); gb_set_dv(&e, GB_SPC, 6); gb_set_otid(&e, 283);
  expect("8 Gold Rhydon L10, DVs 7766, id 283", &e, PK2_LEGAL, PK2_ORG_TRADE, 0, 0, 0, NULL);
  mv4(m, 146, 0, 0, 0); mk(&e, G_CRYSTAL, 239, 5, m); gb_set_caught(&e, 0, 1, 5, 0);
  expect("9 Crystal Elekid L5, Dizzy Punch, caught level 1", &e, PK2_LEGAL, PK2_ORG_HATCHED, 0, 0, 0, NULL);
  mv4(m, 53, 0, 0, 0); mk(&e, G_GS, 4, 5, m);
  expect("10 Gold Charmander L5 with Flamethrower", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
  mv4(m, 177, 0, 0, 0); mk(&e, G_GS, 249, 5, m);
  expect("11 Gold Lugia L5", &e, PK2_CANNOT_TELL, PK2_ORG_UNKNOWN, 1, 0, 0, "below 40");
  mv4(m, 45, 0, 0, 0); mk(&e, G_GS, 175, 5, m); CHECK(gb_set_egg(&e, true), "egg on");
  expect("12 Gold Togepi egg L5", &e, PK2_LEGAL, PK2_ORG_EGG, 0, 0, 0, NULL);
  mv4(m, 144, 0, 0, 0); mk(&e, G_RBY, 132, 30, m); poke_pp(&e, 0, 11); poke_pp(&e, 1, 1);
  expect("13 Red Ditto, Transform 11/10, PP 1 on an empty slot", &e, PK2_LEGAL, PK2_ORG_WILD, 1, 0, 0, "PP from a battle glitch");
  mv4(m, 0, 144, 0, 0); mk(&e, G_RBY, 132, 30, m);
  expect("14 Red Ditto, empty first slot", &e, PK2_LEGAL, PK2_ORG_WILD, 1, 0, 0, "empty move slot");
  mv4(m, 57, 19, 57, 0); mk(&e, G_GS, 132, 30, m);
  expect("15a Gold Ditto, two foreign moves, one twice", &e, PK2_LEGAL, PK2_ORG_WILD, 1, 0, 0, "same move twice");
  mk(&e, G_GS, 151, 30, m);
  expect("15b the same on Mew", &e, PK2_CANNOT_TELL, PK2_ORG_EVENT, 1, 0, 0, "same move twice");
  mv4(m, 33, 0, 33, 0); mk(&e, G_GS, 235, 20, m);
  expect("16 Gold Smeargle, a gap and a double move", &e, PK2_LEGAL, PK2_ORG_WILD, 2, 0, 0, NULL);
  mv4(m, 145, 43, 0, 0); mk(&e, G_RBY, 99, 15, m);
  expect("17 Yellow Kingler L15", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
}

/* ---- T4: one change per rule ---- */
static void t4(void) {
  GbEditMon e; uint8_t m[4];
  printf("T4: each rule fires\n");
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 10, m);
  expect("base Gold Chikorita L10", &e, PK2_LEGAL, PK2_ORG_WILD, 0, 0, 0, NULL);
  mk(&e, G_GS, 152, 10, m); e.rec[0] = 0; e.list_species = 0;
  expect("R1 national number 0", &e, PK2_QUESTIONABLE, PK2_ORG_NONE, 0, 1, 0, "glitch number");
  mk(&e, G_GS, 152, 10, m); poke_move(&e, 1, 252);
  expect("R2 Gen 2 move 252", &e, PK2_ILLEGAL, PK2_ORG_WILD, 0, 0, 1, "id 252");
  mv4(m, 16, 0, 0, 0); mk(&e, G_RBY, 16, 10, m); poke_move(&e, 0, 166);
  expect("R2 Gen 1 move 166, no R3 or R7 beside it", &e, PK2_ILLEGAL, PK2_ORG_WILD, 0, 0, 1, "id 166");
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 10, m); poke_pp(&e, 0, 63);
  expect("R3 new line, old move", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "PP above the maximum");
  mv4(m, 216, 0, 0, 0); mk(&e, G_GS, 16, 10, m); poke_pp(&e, 0, 63);
  { Pk2Report R; gb_legality_check(&e, &R);
    CHECK(has_text(&R, "PP above the maximum") && count_sev(&R, PK2_SUSPECT) >= 1, "R3 old line, Gen-2 move: QUESTIONABLE"); }
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 20, m); e.rec[0x1F] = 10;
  expect("R4 level does not fit EXP", &e, PK2_ILLEGAL, PK2_ORG_WILD, 0, 0, 1, "does not fit its EXP");
  mk(&e, G_GS, 152, 10, m); e.rec[0x1F] = 120;
  { Pk2Report R; gb_legality_check(&e, &R);
    CHECK(has_text(&R, "over 100") && R.grade == PK2_QUESTIONABLE, "R5 level over 100"); }
  mk(&e, G_GS, 152, 1, m);
  { Pk2Report R; gb_legality_check(&e, &R);
    CHECK(has_text(&R, "Level 1 or over 100") && R.grade == PK2_QUESTIONABLE, "R5 level 1"); }
  mv4(m, 33, 33, 0, 0); mk(&e, G_GS, 152, 10, m);
  expect("R6a same move twice", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "same move twice");
  mv4(m, 33, 0, 45, 0); mk(&e, G_GS, 152, 10, m);
  expect("R6b empty slot before a move", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "empty slot");
  mv4(m, 0, 0, 0, 0); mk(&e, G_GS, 152, 10, m);
  expect("R6c no move at all", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "knows no moves");
  CHECK(!gbl_can_learn(152, 126) && !gbl_can_learn(152, 56), "R7 premise: Chikorita learns neither Fire Blast nor Hydro Pump");
  mv4(m, 126, 56, 0, 0); mk(&e, G_GS, 152, 10, m);
  expect("R7 two moves without a source", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 2, 0, "no way to learn");
  mv4(m, 33, 126, 0, 0); mk(&e, G_GS, 152, 10, m);
  expect("R7 one move without a source", &e, PK2_CANNOT_TELL, PK2_ORG_UNKNOWN, 1, 0, 0, "event move");
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 3, m);
  expect("R8 level below the lowest", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "below 5");
  mv4(m, 16, 0, 0, 0); mk(&e, G_RBY, 16, 10, m); gb_set_gen1_catch_rate(&e, 25);
  expect("R9 catch byte fits no game", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "Catch rate byte");
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 7, m); gb_set_egg(&e, true);
  expect("R10 egg not level 5", &e, PK2_QUESTIONABLE, PK2_ORG_EGG, 0, 1, 0, "not level 5");
  mk(&e, G_GS, 153, 5, m); gb_set_egg(&e, true);
  { Pk2Report R; gb_legality_check(&e, &R);   /* R8 also speaks: Bayleef is never found below 16 */
    CHECK(has_text(&R, "cannot come from") && R.grade == PK2_QUESTIONABLE && R.origin == PK2_ORG_EGG, "R11 egg of a species that evolves"); }
  mv4(m, 177, 0, 0, 0); mk(&e, G_GS, 249, 5, m); gb_set_egg(&e, true);
  { Pk2Report R; gb_legality_check(&e, &R);
    CHECK(has_text(&R, "cannot come from") && R.grade == PK2_QUESTIONABLE, "R11 egg of a line that cannot breed"); }
  mv4(m, 33, 45, 0, 0); mk(&e, G_CRYSTAL, 152, 5, m); gb_set_caught(&e, 2, 20, 5, 0);
  expect("R12 Crystal, met above its level", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "above its level now");
  mv4(m, 177, 0, 0, 0); mk(&e, G_CRYSTAL, 249, 40, m); gb_set_caught(&e, 2, 1, 5, 0);
  expect("R13 Crystal, hatched but cannot breed", &e, PK2_QUESTIONABLE, PK2_ORG_PLACED, 0, 1, 0, "cannot breed");
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 10, m);
  gb_set_dv(&e, GB_ATK, 15); gb_set_dv(&e, GB_DEF, 15); gb_set_dv(&e, GB_SPE, 15); gb_set_dv(&e, GB_SPC, 15);
  expect("R14 all four DVs 15", &e, PK2_LEGAL, PK2_ORG_WILD, 1, 0, 0, "All four DVs");
  mv4(m, 30, 0, 0, 0); mk(&e, G_GS, 112, 10, m);
  expect("T off: Rhydon L10 with another OT id", &e, PK2_QUESTIONABLE, PK2_ORG_WILD, 0, 1, 0, "below");
  mv4(m, 177, 0, 0, 0); mk(&e, G_GS, 249, 40, m);
  expect("PLACED: Lugia L40", &e, PK2_LEGAL, PK2_ORG_PLACED, 0, 0, 0, NULL);
  mk(&e, G_GS, 249, 5, m); gb_set_egg(&e, false);
  mv4(m, 33, 0, 0, 0); mk(&e, G_GS, 251, 30, m);
  { Pk2Report R; gb_legality_check(&e, &R); CHECK(R.origin == PK2_ORG_EVENT && R.grade == PK2_CANNOT_TELL, "Celebi is an event Pokemon"); }
}

/* ---- T6: the Bank cell ---- */
static void same_report(const char* tag, const GbEditMon* a, const GbEditMon* b) {
  Pk2Report A, B;
  gb_legality_check(a, &A); gb_legality_check(b, &B);
  CHECK(A.grade == B.grade && A.origin == B.origin && A.n == B.n && !strcmp(A.origin_text, B.origin_text), "%s: cell report differs from the save's", tag);
  for (int i = 0; i < A.n && i < B.n; i++) CHECK(!strcmp(A.row[i].text, B.row[i].text) && A.row[i].sev == B.row[i].sev, "%s: row %d differs", tag, i);
}
static void through_cell(const char* tag, const GbEditMon* e, uint8_t origin_game) {
  uint8_t cell[BC_CELL_BYTES]; GbEditMon back; BcMeta meta;
  CHECK(bc_pack(e, 0, origin_game, 0, 1, cell) == 0, "%s: pack", tag);
  CHECK(bc_unpack(cell, &back, &meta), "%s: unpack", tag);
  back.has_caught = (meta.origin_game == BC_ORIGIN_CRYSTAL);
  same_report(tag, e, &back);
}
static void t6(void) {
  uint8_t m[4]; GbEditMon e, back; Pk2Report R; uint8_t cell[BC_CELL_BYTES]; BcMeta meta;
  printf("T6: Bank cell\n");
  mv4(m, 33, 0, 0, 0); mk(&e, G_RBY, 16, 5, m);          /* what row 1 is, plus a Pikachu with Surf */
  through_cell("Red Pidgey", &e, BC_ORIGIN_RED);
  mv4(m, 57, 19, 0, 0); mk(&e, G_RBY, 25, 20, m);
  through_cell("Red Pikachu with Surf and Fly", &e, BC_ORIGIN_RED);
  mv4(m, 177, 0, 0, 0); mk(&e, G_CRYSTAL, 249, 40, m); gb_set_caught(&e, 2, 1, 5, 0);
  through_cell("Crystal Lugia, caught level 1", &e, BC_ORIGIN_CRYSTAL);
  { Pk2Report A; gb_legality_check(&e, &A); CHECK(count_sev(&A, PK2_SUSPECT) == 1, "Crystal cell keeps the R13 row"); }
  /* Gold: caught bytes are leftovers, never read. A caught level of 40 on a level-5 record would be R12 in Crystal. */
  mv4(m, 33, 45, 0, 0); mk(&e, G_GS, 152, 5, m); e.rec[0x1D] = 40; e.rec[0x1E] = 0;
  gb_legality_check(&e, &R);
  CHECK(R.grade == PK2_LEGAL && R.n == 0, "Gold leftovers in the caught bytes are ignored");
  CHECK(bc_pack(&e, 0, BC_ORIGIN_GOLD, 0, 1, cell) == 0 && bc_unpack(cell, &back, &meta), "Gold cell");
  back.has_caught = (meta.origin_game == BC_ORIGIN_CRYSTAL);
  gb_legality_check(&back, &R);
  CHECK(R.grade == PK2_LEGAL && R.n == 0, "Gold cell: caught bytes ignored");
  back.has_caught = true;
  gb_legality_check(&back, &R);
  CHECK(R.grade == PK2_QUESTIONABLE && has_text(&R, "above its level now"), "the same bytes read as Crystal give R12");
}

int main(void) {
  printf("host_gblegality_test: tables %s\n", gbl_have() ? "present" : "ABSENT");
  CHECK(gbl_have(), "this test needs the generated table (tools/gen_gb_legal.py)");
  if (!gbl_have()) { printf("SKIP: no generated table\n"); return 0; }
  t1(); t3(); t4(); t6();
  printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_check, g_fail);
  return g_fail ? 1 : 0;
}

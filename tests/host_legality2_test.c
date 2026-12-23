/* Host test for the Legality V2 check catalogue (gen3_legality2.c).
 *   cc -std=c11 -DPDNA_HOST_TEST -I source tests/host_legality2_test.c source/gen3_save.c source/gen3_mon.c \
 *      source/gen3_box.c source/gen3_legality2.c source/gen3_legality_avail.c source/gen3_places.c source/evolutions.c \
 *      source/encounters.c source/statics.c source/gen3_edit.c source/gen3_daycare.c source/data_tables.c \
 *      source/ui_font.c -o /tmp/hl2
 *   /tmp/hl2 /path/to/Emerald.sav /path/to/Ruby.sav ...
 *
 * Every argument is a save to check; with none it falls back to one fixture.
 * (tests/run_host_tests.py hands a test the whole 5-save corpus only if the source
 * mentions argv[1] — hence the literal reference here and in main().)
 *
 * Two halves:
 *   (A) the GOLDEN GATE — every LEGITIMATE mon in every save handed to us must come
 *       out with ZERO INVALID verdicts. Those saves are Guy's own cartridges: an
 *       INVALID on a real Pokemon is by definition a false positive and a bug in the
 *       checker, and this gate is what authorises (or forbids) promoting a SUSPECT
 *       check to INVALID. Two populations are excluded from "legitimate" and asserted
 *       to be CAUGHT instead — see the comment above the counters. SUSPECT/INFO counts
 *       are printed per message: that is the calibration data.
 *   (B) NEGATIVE tests — records deliberately broken one field at a time with
 *       gen3_edit.c, each asserting that its OWN check fires (and, where it matters,
 *       that the clean control does not).
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_box.h"
#include "gen3_edit.h"
#include "gen3_places.h"
#include "gen3_legality2.h"
#include "data_tables.h"
#include "ui_font.h"

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

/* ---- SUSPECT/INFO tally across the whole corpus (calibration) ------------- */
#define MAX_TALLY 48
static struct { char text[PK2_TEXT_LEN]; int sev, n; } g_tally[MAX_TALLY];
static int g_ntally = 0;

static void tally(const Pk2Row* r) {
  for (int i = 0; i < g_ntally; i++)
    if (!strcmp(g_tally[i].text, r->text)) { g_tally[i].n++; return; }
  if (g_ntally >= MAX_TALLY) return;
  strcpy(g_tally[g_ntally].text, r->text);
  g_tally[g_ntally].sev = r->sev;
  g_tally[g_ntally].n = 1;
  g_ntally++;
}

static int row_sev(const Pk2Report* R, const char* text) {
  for (int i = 0; i < R->n; i++)
    if (!strcmp(R->row[i].text, text)) return R->row[i].sev;
  return -1;
}

/* ---- (A) the golden gate -------------------------------------------------- */

/* The corpus is NOT uniformly legitimate, which the gate has to account for or it
 * can never pass. Two populations are excluded from "must be clean" and instead
 * asserted to be CAUGHT:
 *
 *   - garbage slots: species out of range / unused internal slot / failed record
 *     checksum. The Emerald and FireRed saves each hold a couple (V1's test knows
 *     about these too).
 *   - hand-edited mons: the LeafGreen save's party is a save-editor test bench —
 *     four mons with EV totals of 1512..1530 (max EVs in all six stats), all-31
 *     IVs, OT "poop", a level-10 Deoxys with a Sapphire origin byte. An EV total
 *     above 510 is impossible on retail and V1 already calls it illegal, so it is
 *     a sound, non-circular way to recognise them. You cannot calibrate a
 *     false-positive gate against a mon somebody built with an editor.
 *
 * Everything else — 647 of the 651 mons — must produce ZERO INVALID rows. */
static int g_saves_read;
static int g_gate_tested, g_gate_invalid;
static int g_cov_eggs, g_cov_party, g_cov_l100, g_cov_jp, g_cov_2abil;
static int g_garbage_total, g_garbage_caught;
static int g_edited_total, g_edited_caught;
/* T10 controls: real Lati@s in the corpus, by what they are (met level 40 off 0x49 = a caught roamer). */
static int g_ctl_roam_rs, g_ctl_roam_e, g_ctl_south, g_ctl_bad;

static void visit(PkMon* m) {
  pk_resolve(m);
  Pk2Report R;
  pk_check_legality2(m, &R);

  int evsum = 0;
  for (int i = 0; i < PK_NSTATS; i++) evsum += m->evs[i];
  int garbage = m->isBadEgg || m->species < 1 || m->species > 411 ||
                pk_national_no(m->species) == 0;
  if (garbage) {
    g_garbage_total++;
    if (R.grade == PK2_ILLEGAL) g_garbage_caught++;
    return;
  }
  if (evsum > 510) {
    g_edited_total++;
    if (R.grade == PK2_ILLEGAL) g_edited_caught++;
    printf("    edited fixture: %-11s L%-3d EV total %d ->", pk_species_name(m->species), m->level, evsum);
    for (int i = 0; i < R.n; i++) printf(" {%s: %s}", pk2_sev_name(R.row[i].sev), R.row[i].text);
    printf("\n");
    return;
  }

  g_gate_tested++;
  if (m->species == 407 || m->species == 408) {
    bool roam = m->metLevel == 40 && m->metLocation != 0x49, any = false;
    for (int i = 0; i < R.n; i++) if (R.row[i].sev != PK2_INFO) any = true;
    if (roam && (m->metGame == 1 || m->metGame == 2)) g_ctl_roam_rs++;
    else if (roam && m->metGame == 3) g_ctl_roam_e++;
    else if (m->metLocation == 0x49) g_ctl_south++;
    if (any && (roam || m->metLocation == 0x49)) {
      g_ctl_bad++;
      printf("    T10 control accused: %s L%d met %d/%d game %d\n", pk_species_name(m->species), m->level,
             m->metLocation, m->metLevel, m->metGame);
    }
  }
  /* Coverage: a gate that passes because it never reached the interesting branches
   * proves nothing. These counters show the real saves actually exercise the egg,
   * party-level/EXP and EXP-cap paths. */
  if (m->isEgg)   g_cov_eggs++;
  if (m->isParty) g_cov_party++;
  if (m->level == 100) g_cov_l100++;
  if (m->language == 1) g_cov_jp++;
  if (pk_species_ability(m->species, 1) != 0) g_cov_2abil++;

  for (int i = 0; i < R.n; i++) {
    if (R.row[i].sev == PK2_INVALID) {
      g_gate_invalid++;
      printf("    INVALID on a real mon: %-11s L%-3d met %d/%d game %d -> %s\n",
             pk_species_name(m->species), m->level, m->metLocation, m->metLevel,
             m->metGame, R.row[i].text);
    } else {
      tally(&R.row[i]);
      if (strncmp(R.row[i].text, "Its game has", 12) == 0 || strncmp(R.row[i].text, "Hatched where", 13) == 0 || strncmp(R.row[i].text, "Wrong Unown", 11) == 0)
        printf("    E1/E6 SUSPECT: L%d metL%d ball%d otid %08X egg%d nick %s %-11s met %d game %d pid %08X\n", m->level, m->metLevel, m->pokeball, (unsigned)m->otId, m->isEgg, m->nickname, pk_species_name(m->species),
               m->metLocation, m->metGame, (unsigned)m->personality);
    }
  }
}

static void run_save(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  (skip, cannot open %s)\n", path); return; }
  static uint8_t save[G3_SAVE_FILE_SIZE];
  size_t n = fread(save, 1, sizeof(save), f);
  fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(save, (uint32_t)n, &info)) { printf("  parse FAILED: %s\n", path); g_fail++; return; }

  static uint8_t sb1[G3_SAVEBLOCK1_BYTES], pc[G3_PC_BYTES];
  gen3_read_saveblock1(save, info.slot, sb1);
  gen3_read_pc_storage(save, info.slot, pc);

  g_saves_read++;
  const char* base = strrchr(path, '/');
  printf("  %s\n", base ? base + 1 : path);
  int before_valid = g_gate_tested, before_bad = g_gate_invalid;
  PkMon party[6]; bool frlg = false;
  int np = pk_read_party_auto(sb1, party, &frlg);
  for (int i = 0; i < np; i++) visit(&party[i]);
  for (int b = 0; b < G3_TOTAL_BOXES; b++) {
    PkMon box[30];
    pk_read_box(pc, b, box);
    for (int s = 0; s < 30; s++) if (box[s].species != 0) visit(&box[s]);
  }
  printf("    %3d mons in the gate, %d INVALID\n", g_gate_tested - before_valid,
         g_gate_invalid - before_bad);
}

/* ---- (B) synthetic fixtures ----------------------------------------------- */

/* One fixture = an EditMon plus the 100-byte record its PkMon points into. The
 * record must outlive the PkMon (PkMon.raw is a back-reference into it), so the
 * caller owns both. */
typedef struct { EditMon e; uint8_t rec[100]; PkMon m; } Fix;

static void fix_new(Fix* x, uint16_t species, uint8_t lvl) {
  uint8_t base[80];
  gen3_build_mon(species, lvl, 0x1234ABCDu, 0x00010002u, "GUY", 3, base);
  gen3_edit_load(base, false, &x->e);
}
static void fix_new_ot(Fix* x, uint32_t otId) {
  uint8_t base[80];
  gen3_build_mon(1, 5, 0x1234ABCDu, otId, "GUY", 3, base);
  gen3_edit_load(base, false, &x->e);
}
static void set_ribbons(Fix* x, uint32_t v) {
  for (int i = 0; i < 4; i++) x->e.sub[3][8 + i] = (uint8_t)(v >> (8 * i));
}
static Pk2Report fix_check(Fix* x) {
  memset(x->rec, 0, sizeof x->rec);
  gen3_edit_commit(&x->e, x->rec);
  Pk2Report R;
  if (!pk_decode_mon(x->rec, x->e.is_party, &x->m)) { printf("  !! fixture decoded as empty\n"); g_fail++; }
  pk_resolve(&x->m);
  pk_check_legality2(&x->m, &R);
  return R;
}
/* Commit first, then poke a PLAINTEXT byte (0x00..0x1F is outside the encrypted
 * 48-byte block and outside the record checksum), then decode. */
static Pk2Report fix_check_poke(Fix* x, int off, uint8_t val) {
  memset(x->rec, 0, sizeof x->rec);
  gen3_edit_commit(&x->e, x->rec);
  x->rec[off] = val;
  Pk2Report R;
  pk_decode_mon(x->rec, x->e.is_party, &x->m);
  pk_resolve(&x->m);
  pk_check_legality2(&x->m, &R);
  return R;
}

/* An assignment is an rvalue in C, so these two wrap "re-run and point at it". */
#define CHK        (R = fix_check(&x), &R)
#define CHKP(o, v) (R = fix_check_poke(&x, (o), (v)), &R)

/* assert that `text` is present at severity `sev` */
static void want(const Pk2Report* R, const char* text, int sev, const char* what) {
  int got = row_sev(R, text);
  if (got != sev) {
    printf("  !! FAIL: %s — expected \"%s\" at %s, got %s\n", what, text,
           pk2_sev_name((uint8_t)sev), got < 0 ? "nothing" : pk2_sev_name((uint8_t)got));
    for (int i = 0; i < R->n; i++)
      printf("       row: [%s] %-8s %s\n", pk2_cat_name(R->row[i].cat),
             pk2_sev_name(R->row[i].sev), R->row[i].text);
    g_fail++;
  }
}
static void want_absent(const Pk2Report* R, const char* text, const char* what) {
  if (row_sev(R, text) >= 0) { printf("  !! FAIL: %s — \"%s\" fired on a clean mon\n", what, text); g_fail++; }
}

static void negatives(void) {
  Fix x;

  /* B-party — the three PARTY-ONLY structural checks. These grade a Pokemon ILLEGAL,
   * and review found all three had NO test at all: deleting them left the suite green.
   * A party record stores its level in PLAINTEXT at 0x54, so it can disagree with EXP;
   * a box record derives the level and cannot. gen3_build_mon makes a box record, so
   * these fixtures flip is_party and poke 0x54 directly (still plaintext, still
   * outside the encrypted block and the record checksum). */
  {
    Fix p; Pk2Report PR;
    fix_new(&p, 1, 50); p.e.is_party = true;

    PR = fix_check_poke(&p, 0x54, 0);            /* level 0 */
    want(&PR, "Level out of 1..100", PK2_INVALID, "party level 0");
    PR = fix_check_poke(&p, 0x54, 101);          /* level 101 */
    want(&PR, "Level out of 1..100", PK2_INVALID, "party level 101");

    PR = fix_check_poke(&p, 0x54, 49);           /* in range, but EXP says 50 */
    want(&PR, "Level does not match EXP", PK2_INVALID, "party level disagrees with EXP");

    PR = fix_check_poke(&p, 0x54, 50);           /* the control: level 50 EXP 50 */
    want_absent(&PR, "Level out of 1..100", "level-range check on a correct party mon");
    want_absent(&PR, "Level does not match EXP", "level/EXP check on a correct party mon");

    /* EXP above the level-100 cap — reachable on a BOX record too, so no party flag.
     * There is no em_set_exp, and EXP lives INSIDE the encrypted Growth substruct, so
     * poking the committed bytes would break the checksum. Write it through the
     * EditMon's own substruct before committing, which is what em_set_level does. */
    Fix c; fix_new(&c, 1, 100);
    c.e.sub[0][4] = 0xFF; c.e.sub[0][5] = 0xFF;
    c.e.sub[0][6] = 0xFF; c.e.sub[0][7] = 0x00;   /* 0x00FFFFFF, far past any cap */
    Pk2Report CR = fix_check(&c);
    want(&CR, "EXP above the level-100 cap", PK2_INVALID, "EXP past the cap");
  }

  /* B-stat — the party stat-formula cross-check gen3_mon.h:72-75 documents but nothing
   * exercised before this batch. gen3_edit.c's own mutators (em_set_level etc.) always
   * recompute the plaintext stats correctly, so the only way to produce a mismatch is
   * to poke a stat byte directly after commit — same idiom as the level tests above. */
  {
    Fix sp; Pk2Report SR;
    fix_new(&sp, 1, 50); em_set_party_flag(&sp.e, true);
    SR = fix_check(&sp);
    want_absent(&SR, "Max HP does not match the stat formula", "correctly-committed party stats");
    want_absent(&SR, "A stat does not match the formula", "correctly-committed party stats");

    SR = fix_check_poke(&sp, 0x58, 1);   /* Max HP low byte -> implausible for L50 */
    want(&SR, "Max HP does not match the stat formula", PK2_INVALID, "hex-edited Max HP");

    SR = fix_check_poke(&sp, 0x5A, 1);   /* Attack low byte */
    want(&SR, "A stat does not match the formula", PK2_INVALID, "hex-edited Attack stat");

    /* A BOX record's stats are something WE compute in pk_resolve — comparing them
     * to the same formula would be tautological, so the check must not run there. */
    Fix bx; fix_new(&bx, 1, 50);
    Pk2Report BR = fix_check(&bx);
    want_absent(&BR, "Max HP does not match the stat formula", "box records are not checked");
  }

  /* B0 — the clean control. gen3_build_mon must produce a mon with NOTHING to say. */
  fix_new(&x, 1, 5);
  Pk2Report R = fix_check(&x);
  if (R.n != 0) {
    printf("  !! FAIL: clean built mon raised %d row(s):\n", R.n);
    for (int i = 0; i < R.n; i++)
      printf("       [%s] %-8s %s\n", pk2_cat_name(R.row[i].cat), pk2_sev_name(R.row[i].sev), R.row[i].text);
    g_fail++;
  }
  /* B560 A1: this unit links no hook module, so the moves/encounter/evolution families are
   * absent: the honest grade is CANNOT TELL, with no suspect and no invalid row. */
  CHECK(R.grade == PK2_CANNOT_TELL, "clean built mon, no hook modules, grades CANNOT TELL");
  CHECK(R.n_suspect == 0 && R.n_invalid == 0, "clean built mon has no SUSPECT and no INVALID row");
  /* This translation unit links NONE of the hook modules, so every family that runs by
   * default must report itself absent. PK2_HOOK_EVO joined the list when the evolution
   * rule landed (source/evolutions.h). */
  CHECK(R.hooks_absent == (PK2_HOOK_MOVES | PK2_HOOK_ENCOUNTER | PK2_HOOK_EVO),
        "absent moves/encounter/evolution hooks are reported (PIDIV is not run by default)");
  pk_check_legality2_ex(&x.m, &R, PK2_RUN_PIDIV);
  CHECK(R.hooks_absent == (PK2_HOOK_MOVES | PK2_HOOK_ENCOUNTER | PK2_HOOK_EVO | PK2_HOOK_PIDIV),
        "PK2_RUN_PIDIV reaches the (absent) PIDIV hook");
  CHECK(R.pidiv_ran == 0, "an absent PIDIV hook leaves pidiv_ran clear");

  /* B1 — structure */
  fix_new(&x, 1, 5);
  for (int i = 0; i < 6; i++) em_set_ev(&x.e, i, 255);
  want(CHK, "EV total over 510", PK2_INVALID, "EV cap");

  fix_new(&x, 1, 5);
  R = fix_check(&x); x.m.ivs[PK_HP] = 35;        /* only reachable on a hand-built PkMon */
  pk_check_legality2(&x.m, &R);
  want(&R, "IV over 31", PK2_INVALID, "IV bound");

  fix_new(&x, 1, 50);
  R = fix_check(&x); x.m.experience = 0xF0000000u;
  pk_check_legality2(&x.m, &R);
  want(&R, "EXP above the level-100 cap", PK2_INVALID, "EXP cap");

  fix_new(&x, 1, 5); em_set_item(&x.e, 400);
  want(CHK, "Held item id out of range", PK2_INVALID, "item id bound");

  {
    uint16_t ghost = 0;
    for (uint16_t it = 1; it <= 376 && !ghost; it++) if (pk_item_games(it) == 0) ghost = it;
    if (ghost) {
      fix_new(&x, 1, 5); em_set_item(&x.e, ghost);
      want(CHK, "Held item exists in no Gen-3 game", PK2_SUSPECT, "placeholder item");
    } else printf("  (no placeholder item id in the table — check not exercised)\n");
  }

  /* Ability slot: Bulbasaur (internal 1) has abilities[1] == ABILITY_NONE, Rattata
   * (internal 19) has two, so the same bit is illegal on one and fine on the other. */
  CHECK(pk_species_ability(1, 1) == 0 && pk_species_ability(19, 1) != 0,
        "fixture species have the ability counts this test assumes");
  fix_new(&x, 1, 5); em_set_ability(&x.e, 1);
  want(CHK, "2nd ability but species has one", PK2_INVALID, "ability slot");
  fix_new(&x, 19, 5); em_set_ability(&x.e, 1);
  want_absent(CHK, "2nd ability but species has one", "2-ability species");

  /* Ability slot vs PID on a two-ability species. The fixture PID is 0x1234ABCD, so
   * PID&1 == 1 and slot 0 is the mismatch; slot 1 matches; an in-game-trade met
   * location is exempt (the trade template writes the slot by hand — src/trade.c:4570).
   *
   * The mismatch has to be MADE now: gen3_build_mon derives the slot from the PID the
   * way CreateBoxMon does (src/pokemon.c:2296-2300), so its output no longer supplies
   * one for free. Clearing it by hand is also the honest fixture — the check is about a
   * record whose slot contradicts its PID, not about what the builder happens to leave. */
  fix_new(&x, 19, 5); em_set_ability(&x.e, 0);
  want(CHK, "Ability slot does not match the PID", PK2_SUSPECT, "ability vs PID");
  fix_new(&x, 19, 5); em_set_ability(&x.e, 1);
  want_absent(CHK, "Ability slot does not match the PID", "slot matches PID");
  /* Both exemptions keep the mismatch in place — otherwise they would be asserting the
   * absence of a row that had no reason to appear, and would pass with the check gone. */
  fix_new(&x, 19, 5); em_set_ability(&x.e, 0); em_set_metloc(&x.e, 0xFE);
  want_absent(CHK, "Ability slot does not match the PID", "in-game-trade exemption");
  fix_new(&x, 19, 5); em_set_ability(&x.e, 0); em_set_metgame(&x.e, 15);
  want_absent(CHK, "Ability slot does not match the PID", "Colosseum/XD exemption");

  fix_new(&x, 260, 5);   /* internal 252..276 = the unused slots */
  want(CHK, "Unused species slot", PK2_INVALID, "unused species");
  fix_new(&x, 1, 5); em_set_species(&x.e, 500);
  want(CHK, "Species id out of range", PK2_INVALID, "species bound");
  fix_new(&x, 1, 5);
  want(CHKP(0x13, 0x01), "Bad egg (checksum failed)", PK2_INVALID, "bad-egg flag");

  /* B2 — moves */
  fix_new(&x, 1, 5); em_set_move(&x.e, 0, 500);
  want(CHK, "Move id out of range", PK2_INVALID, "move id bound");
  fix_new(&x, 1, 5); em_set_move(&x.e, 1, 33);          /* slot 0 is already Tackle */
  want(CHK, "Duplicate move", PK2_INVALID, "duplicate move");
  fix_new(&x, 1, 5); em_set_pp(&x.e, 0, 200);
  want(CHK, "Move 1: PP above maximum", PK2_INVALID, "PP bound");
  fix_new(&x, 1, 5); em_set_move(&x.e, 1, 45); em_set_pp(&x.e, 1, 200);
  want(CHK, "Move 2: PP above maximum", PK2_INVALID, "PP bound names its move");
  fix_new(&x, 1, 5); em_set_move(&x.e, 0, 0);
  want(CHK, "No moves", PK2_INVALID, "empty moveset");

  /* B3 — met */
  fix_new(&x, 1, 5); em_set_metlevel(&x.e, 50);
  want(CHK, "Met level above current level", PK2_INVALID, "met level vs level");
  fix_new(&x, 1, 100); em_set_metlevel(&x.e, 120);
  want(CHK, "Met level above 100", PK2_INVALID, "met level bound");
  fix_new(&x, 1, 5); em_set_metgame(&x.e, 0);
  want(CHK, "Unusual origin game", PK2_SUSPECT, "origin game");
  fix_new(&x, 1, 5); em_set_metloc(&x.e, 0xE0);
  want(CHK, "Invalid met location", PK2_SUSPECT, "met-location dead zone");
  fix_new(&x, 1, 5); em_set_metloc(&x.e, 0xFF);
  want_absent(CHK, "Invalid met location", "fateful met location");
  fix_new(&x, 1, 5); em_set_ball(&x.e, 0);
  want(CHK, "Unusual Poke Ball id", PK2_SUSPECT, "ball id");

  /* B3b — E4, Safari Ball <-> Safari Zone (doc §3 E4). 0x39 is RSE's SAFARI ZONE
   * MAPSEC, 0x10 an ordinary Hoenn route (data_tables.c s_location). */
  fix_new(&x, 1, 5); em_set_ball(&x.e, 5); em_set_metloc(&x.e, 0x10);
  want(CHK, "Safari Ball outside a Safari Zone", PK2_INVALID, "Safari Ball met elsewhere");
  /* A CAUGHT mon (met level > 0) in a Poke Ball with a Safari met place is suspect... */
  fix_new(&x, 1, 5); em_set_ball(&x.e, 4); em_set_metloc(&x.e, 0x39); em_set_metlevel(&x.e, 5);
  want(CHK, "Safari Zone catch, wrong Ball", PK2_SUSPECT, "Safari Zone met without a Safari Ball");
  /* ...but a HATCHED one (met level 0) is exactly Ruby.sav's Skitty: Poke Ball, met where the
   * player stood (egg_hatch.c:388-389) -- legitimate, never flagged (review 2026-09-05). */
  fix_new(&x, 1, 5); em_set_ball(&x.e, 4); em_set_metloc(&x.e, 0x39); em_set_metlevel(&x.e, 0);
  want_absent(CHK, "Safari Zone catch, wrong Ball", "hatched inside the Safari Zone");
  fix_new(&x, 1, 5); em_set_ball(&x.e, 5); em_set_metloc(&x.e, 0x39);
  want_absent(CHK, "Safari Ball outside a Safari Zone", "matched Safari Ball and Zone");
  want_absent(CHK, "Safari Zone catch, wrong Ball", "matched Safari Ball and Zone");

  /* B4 — eggs. Build a CLEAN egg first (level 5, metLevel 0, Poke Ball, hatch
   * counter <= 120, Japanese nickname タマゴ = 60 6F 8B FF with language 1) and
   * require silence; then break one field at a time. */
  #define CLEAN_EGG(lvl) do {                                  \
      fix_new(&x, 1, (lvl));                                   \
      em_set_egg(&x.e, true);                                  \
      em_set_metlevel(&x.e, 0);                                \
      em_set_friendship(&x.e, 20);                             \
      x.e.raw[0x12] = 1;                                       \
      x.e.raw[0x08] = 0x60; x.e.raw[0x09] = 0x6F;              \
      x.e.raw[0x0A] = 0x8B; x.e.raw[0x0B] = 0xFF;              \
    } while (0)

  CLEAN_EGG(5);
  R = fix_check(&x);
  if (R.n != 0) {
    printf("  !! FAIL: clean egg raised %d row(s):\n", R.n);
    for (int i = 0; i < R.n; i++)
      printf("       [%s] %-8s %s\n", pk2_cat_name(R.row[i].cat), pk2_sev_name(R.row[i].sev), R.row[i].text);
    g_fail++;
  }
  CLEAN_EGG(5); em_set_ev(&x.e, PK_HP, 4);
  want(CHK, "Egg has EVs", PK2_INVALID, "egg EVs");
  CLEAN_EGG(5); em_set_contest(&x.e, 0, 10);
  want(CHK, "Egg has contest stats", PK2_INVALID, "egg contest stats");
  CLEAN_EGG(20);
  want(CHK, "Egg level is not 5", PK2_INVALID, "egg level");
  CLEAN_EGG(5); em_set_metlevel(&x.e, 5);
  want(CHK, "Egg met level is not 0", PK2_INVALID, "egg met level");
  CLEAN_EGG(5); em_set_ball(&x.e, 3);
  want(CHK, "Egg is not in a Poke Ball", PK2_SUSPECT, "egg ball");
  CLEAN_EGG(5); em_set_friendship(&x.e, 200);
  want(CHK, "Egg hatch counter over 120", PK2_INVALID, "egg hatch counter");
  CLEAN_EGG(5); x.e.sub[3][8] = 0x01;                    /* Misc bytes 8..11 = ribbons */
  want(CHK, "Egg has ribbons", PK2_SUSPECT, "egg ribbons");
  CLEAN_EGG(5); x.e.sub[3][11] = 0x80;                   /* bit 31 = fateful, legal on the
                                                          * Mystery Gift Surf Pichu egg */
  want_absent(CHK, "Egg has ribbons", "fateful bit on an egg");
  CLEAN_EGG(5); x.e.raw[0x12] = 2;
  want(CHK, "Egg language is not Japanese", PK2_SUSPECT, "egg language");
  CLEAN_EGG(5); x.e.raw[0x08] = 0xBB;                    /* 'A' — no longer タマゴ */
  want(CHK, "Egg name is not the JP egg name", PK2_SUSPECT, "egg nickname");

  /* a hatched mon that kept the egg nickname */
  fix_new(&x, 1, 5);
  x.e.raw[0x08] = 0x60; x.e.raw[0x09] = 0x6F; x.e.raw[0x0A] = 0x8B; x.e.raw[0x0B] = 0xFF;
  want(CHK, "Not an egg but has the egg name", PK2_SUSPECT, "egg name on a non-egg");

  /* B5 — flags */
  fix_new(&x, 1, 5);
  want(CHKP(0x12, 0), "Language byte invalid", PK2_INVALID, "language 0");
  fix_new(&x, 1, 5);
  want(CHKP(0x12, 9), "Language byte invalid", PK2_INVALID, "language 9");
  fix_new(&x, 1, 5);
  want(CHKP(0x12, 6), "Language 6 (Korean) unused in Gen 3", PK2_SUSPECT, "Korean");
  fix_new(&x, 1, 5);
  want(CHKP(0x12, 1), "Name too long for a JP-language mon", PK2_SUSPECT, "JP name length");
  fix_new(&x, 1, 5);
  want(CHKP(0x08, 0xFF), "Nickname is empty", PK2_SUSPECT, "empty nickname");
  fix_new(&x, 1, 5);
  want(CHKP(0x14, 0xFF), "OT name is empty", PK2_SUSPECT, "empty OT name");
  fix_new(&x, 1, 5);
  want(CHKP(0x08, 0xFA), "Control byte in nickname", PK2_SUSPECT, "control byte");
  fix_new(&x, 1, 5);
  want(CHKP(0x14, 0xFC), "Control byte in OT name", PK2_SUSPECT, "OT control byte");

  fix_new(&x, 151, 30);                                   /* Mew */
  want(CHK, "Mew/Deoxys lacks the event flag", PK2_SUSPECT, "Mew without the flag");
  fix_new(&x, 151, 30); x.e.sub[3][11] = 0x80;
  want_absent(CHK, "Mew/Deoxys lacks the event flag", "Mew with the flag");
  fix_new(&x, 1, 5); x.e.sub[3][11] = 0x80;
  want(CHK, "Event/fateful flag is set", PK2_INFO, "fateful on a normal species");
  R = fix_check(&x);
  CHECK(R.grade == PK2_CANNOT_TELL && R.n_suspect == 0 && R.n_invalid == 0,
        "an INFO row is no accusation (CANNOT TELL here: no hook modules linked)");

  fix_new(&x, 1, 5); x.e.sub[3][0] = 0x05;                /* strain 0, 5 days left */
  want(CHK, "Pokerus days but no strain", PK2_INVALID, "pokerus w/o strain");
  fix_new(&x, 1, 5); x.e.sub[3][0] = 0x14;                /* strain 1 -> max 2 days, has 4 */
  want(CHK, "Pokerus days above the strain max", PK2_INVALID, "pokerus day cap");
  fix_new(&x, 1, 5); x.e.sub[3][0] = 0x81;                /* strain 8: Ruby/Sapphire roll it */
  want_absent(CHK, "Pokerus days above the strain max", "Ruby/Sapphire strain 8");
  fix_new(&x, 1, 5); x.e.sub[3][0] = 0x01;                /* Ruby/Sapphire roll with a low nibble only */
  want_absent(CHK, "Pokerus days but no strain", "Ruby/Sapphire 0x01");
  fix_new(&x, 1, 5); x.e.sub[3][0] = 0x23;                /* strain 2, 3 days = the max */
  want_absent(CHK, "Pokerus days above the strain max", "legal pokerus");
  fix_new(&x, 1, 5); x.e.sub[3][0] = 0x20;                /* cured: strain kept, 0 days */
  want_absent(CHK, "Pokerus days but no strain", "cured pokerus");

  /* B4 — blank trainer ID pair (SUSPECT, both halves equal and 0 or 0xFFFF) */
  fix_new_ot(&x, 0x00000000u);
  want(CHK, "Trainer ID and Secret ID blank", PK2_SUSPECT, "TID/SID 0/0");
  fix_new_ot(&x, 0xFFFFFFFFu);
  want(CHK, "Trainer ID and Secret ID blank", PK2_SUSPECT, "TID/SID FFFF/FFFF");
  fix_new_ot(&x, 0x00000001u);
  want_absent(CHK, "Trainer ID and Secret ID blank", "TID 1 SID 0");
  fix_new_ot(&x, 0x0001FFFFu);
  want_absent(CHK, "Trainer ID and Secret ID blank", "TID FFFF SID 1");
  fix_new(&x, 1, 5);
  want_absent(CHK, "Trainer ID and Secret ID blank", "ordinary TID/SID");

  /* G2 — contest ribbon rank fields (3 bits each at 0,3,6,9,12; 0..4 legal). The
   * ribbons word is the Misc substruct's bytes 8..11, little-endian. */
  for (int c = 0; c < 5; c++) {
    fix_new(&x, 1, 5); set_ribbons(&x, 5u << (c * 3));
    want(CHK, "Contest ribbon rank above Master", PK2_SUSPECT, "rank 5 in each field");
  }
  fix_new(&x, 1, 5); set_ribbons(&x, 7u);
  want(CHK, "Contest ribbon rank above Master", PK2_SUSPECT, "rank 7 cool");
  fix_new(&x, 1, 5); set_ribbons(&x, 4u | (4u << 3) | (4u << 6) | (4u << 9) | (4u << 12));
  want_absent(CHK, "Contest ribbon rank above Master", "rank 4 (Master) everywhere is legal");
  fix_new(&x, 1, 5); set_ribbons(&x, 0x07FF8000u);                 /* named ribbons 15..26 only */
  want_absent(CHK, "Contest ribbon rank above Master", "named ribbons alone are not a rank");

  /* B6 — the report itself */
  fix_new(&x, 1, 5);
  for (int i = 0; i < 6; i++) em_set_ev(&x.e, i, 255);
  em_set_metlevel(&x.e, 50);
  R = fix_check(&x);
  CHECK(R.grade == PK2_ILLEGAL, "any INVALID grades the mon ILLEGAL");
  CHECK(R.n_invalid == 2, "both INVALID rows counted");
  CHECK(R.cat_worst[PK2_CAT_STRUCT] == PK2_INVALID && R.cat_worst[PK2_CAT_MET] == PK2_INVALID,
        "per-category worst severity is tracked");
  CHECK(R.cat_n[PK2_CAT_EGG] == 0, "a clean category reports zero rows");
  for (int i = 0; i < R.n; i++)
    CHECK(strlen(R.row[i].text) < PK2_TEXT_LEN, "every row fits the fixed buffer");
}


/* ---- E7 / E8 pins (source/gen3_legality_avail.c) --------------------------- */
#define E7_TEXT "Hatched, but it cannot breed."
#define E8_TEXT "Not found in its origin game."
#define AV_MAX_PX 184   /* budget from the brief; the legality line is measured in the report */

static int text_px(const char* t) {
  int w = 0;
  for (; *t; t++) w += ui_font_w[(unsigned char)*t - 32];
  return w;
}
static uint16_t internal_of(uint16_t nat) {
  for (uint16_t s = 1; s <= 411; s++) if (pk_national_no(s) == nat) return s;
  return 0;
}
/* a mon of national species `nat`, met at level `lvl` in game `game`, location 0x10 */
static Pk2Report avail_check(Fix* x, uint16_t nat, uint8_t lvl, uint8_t game) {
  uint16_t sp = internal_of(nat);
  CHECK(sp != 0, "national species resolves to an internal id");
  fix_new(x, sp, 50);
  em_set_metlevel(&x->e, lvl);
  em_set_metgame(&x->e, game);
  em_set_metloc(&x->e, 0x10);
  return fix_check(x);
}
extern uint8_t g_av_test_hide_wild;     /* gen3_legality_avail.c host seams (PDNA_HOST_TEST) */
extern uint8_t g_av_test_hide_static;
static void avail_pins(void) {
  Fix x; Pk2Report R;
  printf("  E7/E8 widths: E7 %d px, E8 %d px\n", text_px(E7_TEXT), text_px(E8_TEXT));
  CHECK(text_px(E7_TEXT) <= AV_MAX_PX && text_px(E8_TEXT) <= AV_MAX_PX, "E7/E8 literals fit the pixel budget");
  CHECK(text_px(E7_TEXT) == 147 && text_px(E8_TEXT) == 136, "E7/E8 widths match the brief");
  R = avail_check(&x, 150, 0, 3); want(&R, E7_TEXT, PK2_SUSPECT, "hatched Mewtwo");
  R = avail_check(&x, 172, 0, 3); want_absent(&R, E7_TEXT, "hatched Pichu (baby, family walk)");
  R = avail_check(&x, 31, 0, 3);  want_absent(&R, E7_TEXT, "hatched Nidoqueen (family has Nidoran)");
  R = avail_check(&x, 150, 30, 3); want_absent(&R, E7_TEXT, "caught Mewtwo is not hatched");
  R = avail_check(&x, 382, 45, 4); want(&R, E8_TEXT, PK2_SUSPECT, "Kyogre met in FireRed");
  CHECK(R.n_invalid == 0, "E8 is never INVALID");
  R = avail_check(&x, 383, 45, 2); want_absent(&R, E8_TEXT, "Groudon from Ruby static");
  R = avail_check(&x, 201, 25, 4); want_absent(&R, E8_TEXT, "Unown wild in FireRed");
  R = avail_check(&x, 201, 25, 3); want(&R, E8_TEXT, PK2_SUSPECT, "Unown met in Emerald");
  R = avail_check(&x, 151, 30, 3); want_absent(&R, E8_TEXT, "Mew has no table row: never accused");
  R = avail_check(&x, 381, 40, 3); want_absent(&R, E8_TEXT, "Latios roams in Emerald: never accused");
  /* F1: the roamer exemption is RSE only; FRLG roams just the Raikou trio */
  R = avail_check(&x, 381, 40, 4); want(&R, E8_TEXT, PK2_SUSPECT, "Latios met in FireRed is flagged");
  R = avail_check(&x, 380, 40, 5); want(&R, E8_TEXT, PK2_SUSPECT, "Latias met in LeafGreen is flagged");
  R = avail_check(&x, 380, 40, 1); want_absent(&R, E8_TEXT, "Latias roams in Sapphire: never accused");
  R = avail_check(&x, 380, 40, 2); want_absent(&R, E8_TEXT, "Latias roams in Ruby: never accused");
  R = avail_check(&x, 380, 40, 3); want_absent(&R, E8_TEXT, "Latias roams in Emerald: never accused");
  fix_new(&x, internal_of(382), 45); em_set_metlevel(&x.e, 45); em_set_metgame(&x.e, 4); em_set_metloc(&x.e, 0xFE);
  R = fix_check(&x); want_absent(&R, E8_TEXT, "in-game trade marker is exempt");
  /* E8-2: the fateful bit exempts the verdict (event mon, origin game proves nothing) */
  fix_new(&x, internal_of(382), 45); em_set_metlevel(&x.e, 45); em_set_metgame(&x.e, 4); em_set_metloc(&x.e, 0x10);
  x.e.sub[3][11] = 0x80;                                  /* ribbons bit 31 = fateful */
  R = fix_check(&x); want_absent(&R, E8_TEXT, "fateful Kyogre met in FireRed is exempt");
  /* E8-1: a game whose tables were not generated (builder lacks that ROM) yields no verdict */
  /* each half of the guard alone: Unown is a wild species (FRLG wild table), Articuno a static one */
  g_av_test_hide_wild = 1u << 4;                          /* LeafGreen WILD table "missing" */
  R = avail_check(&x, 201, 25, 5); want_absent(&R, E8_TEXT, "Unown met in LeafGreen, wild table unknown");
  g_av_test_hide_wild = 0;
  g_av_test_hide_static = 1u << 4;                        /* LeafGreen STATIC table "missing" */
  R = avail_check(&x, 144, 50, 5); want_absent(&R, E8_TEXT, "Articuno met in LeafGreen, static table unknown");
  R = avail_check(&x, 382, 45, 4); want(&R, E8_TEXT, PK2_SUSPECT, "other games still judged (Kyogre in FireRed)");
  g_av_test_hide_static = 0;
  g_av_test_hide_wild = 1u << 4;
  R = avail_check(&x, 144, 50, 5); want_absent(&R, E8_TEXT, "Articuno met in LeafGreen, wild table unknown (static present)");
  R = avail_check(&x, 382, 45, 4); want(&R, E8_TEXT, PK2_SUSPECT, "other games still judged, wild half");
  g_av_test_hide_wild = 0;
  R = avail_check(&x, 201, 25, 5); want_absent(&R, E8_TEXT, "Unown wild in LeafGreen (tables present)");
  R = avail_check(&x, 144, 50, 5); want_absent(&R, E8_TEXT, "Articuno static in LeafGreen (tables present)");
}

/* B560 D / T10: the four small rules. One record per rule, plus the controls the plan names. */
#define D1_TEXT "Hatched, but not in a Poke Ball"
#define D3_TEXT "Roaming IVs do not fit"
#define D4_TEXT "Unused ribbon bits are set"
static void set_ivs(Fix* x, int hp, int atk, int def, int spe, int spa, int spd) {
  em_set_iv(&x->e, PK_HP, (uint8_t)hp);  em_set_iv(&x->e, PK_ATK, (uint8_t)atk);
  em_set_iv(&x->e, PK_DEF, (uint8_t)def); em_set_iv(&x->e, PK_SPE, (uint8_t)spe);
  em_set_iv(&x->e, PK_SPA, (uint8_t)spa); em_set_iv(&x->e, PK_SPD, (uint8_t)spd);
}
static Pk2Report roamer(Fix* x, uint16_t sp, uint8_t game, uint8_t ml, uint8_t loc, const int iv[6]) {
  fix_new(x, sp, 50);
  em_set_metgame(&x->e, game); em_set_metlevel(&x->e, ml); em_set_metloc(&x->e, loc);
  set_ivs(x, iv[0], iv[1], iv[2], iv[3], iv[4], iv[5]);
  return fix_check(x);
}
static void d_pins(void) {
  Fix x; Pk2Report R;
  CHECK(text_px(D1_TEXT) <= 184 && text_px(D3_TEXT) <= 184 && text_px(D4_TEXT) <= 184, "D texts fit the row budget");
  printf("  D widths: D1 %d px, D3 %d px, D4 %d px\n", text_px(D1_TEXT), text_px(D3_TEXT), text_px(D4_TEXT));

  /* D1: hatched, ball not a Poke Ball -> SUSPECT; the Poke Ball control, Colosseum and event are silent */
  fix_new(&x, 1, 5); em_set_metlevel(&x.e, 0); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0x10); em_set_ball(&x.e, 3);
  want(CHK, D1_TEXT, PK2_SUSPECT, "D1 hatched in a Great Ball");
  em_set_ball(&x.e, 4);
  want_absent(CHK, D1_TEXT, "D1 control: hatched in a Poke Ball");
  em_set_ball(&x.e, 3); em_set_metgame(&x.e, 15);
  want_absent(CHK, D1_TEXT, "D1 Colosseum origin is not judged");
  em_set_metgame(&x.e, 3); set_ribbons(&x, 0x80000000u);
  want_absent(CHK, D1_TEXT, "D1 event (fateful) is not judged");
  set_ribbons(&x, 0); em_set_metloc(&x.e, 0xFF);
  want_absent(CHK, D1_TEXT, "D1 met 0xFF is not judged");
  fix_new(&x, 1, 5); em_set_metlevel(&x.e, 5); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0x10); em_set_ball(&x.e, 3);
  want_absent(CHK, D1_TEXT, "D1 a caught mon in a Great Ball is fine");

  /* D2: hatched Ditto (national 132) says it cannot breed; a caught Ditto and a hatched Pidgey do not */
  R = avail_check(&x, 132, 0, 3);  want(&R, E7_TEXT, PK2_SUSPECT, "D2 hatched Ditto");
  R = avail_check(&x, 132, 20, 3); want_absent(&R, E7_TEXT, "D2 caught Ditto");
  R = avail_check(&x, 16, 0, 3);   want_absent(&R, E7_TEXT, "D2 hatched Pidgey");

  /* D3: roamer IVs. Controls: full-IV Emerald roamer, Southern Island (L50 at 0x49), met level not 40 */
  const int ok[6]   = {31, 7, 0, 0, 0, 0}, hi_atk[6] = {5, 8, 0, 0, 0, 0}, def1[6] = {0, 0, 1, 0, 0, 0};
  const int spe1[6] = {0, 0, 0, 1, 0, 0}, spa1[6] = {0, 0, 0, 0, 1, 0}, spd1[6] = {0, 0, 0, 0, 0, 1};
  const int full[6] = {31, 31, 31, 31, 31, 31};
  R = roamer(&x, 407, 2, 40, 0x10, ok);     want_absent(&R, D3_TEXT, "D3 Ruby roamer, Attack 7, others 0");
  R = roamer(&x, 408, 1, 40, 0x10, ok);     want_absent(&R, D3_TEXT, "D3 Sapphire Latios in range");
  R = roamer(&x, 407, 2, 40, 0x10, hi_atk); want(&R, D3_TEXT, PK2_SUSPECT, "D3 Attack IV 8");
  R = roamer(&x, 407, 2, 40, 0x10, def1);   want(&R, D3_TEXT, PK2_SUSPECT, "D3 Defense IV 1");
  R = roamer(&x, 407, 1, 40, 0x10, spe1);   want(&R, D3_TEXT, PK2_SUSPECT, "D3 Speed IV 1");
  R = roamer(&x, 408, 2, 40, 0x10, spa1);   want(&R, D3_TEXT, PK2_SUSPECT, "D3 Sp. Atk IV 1");
  R = roamer(&x, 408, 1, 40, 0x10, spd1);   want(&R, D3_TEXT, PK2_SUSPECT, "D3 Sp. Def IV 1");
  R = roamer(&x, 407, 3, 40, 0x10, full);   want_absent(&R, D3_TEXT, "D3 control: Emerald keeps full IVs");
  R = roamer(&x, 407, 2, 50, 0x49, full);   want_absent(&R, D3_TEXT, "D3 control: Southern Island L50 at 0x49, full IVs");
  R = roamer(&x, 407, 2, 50, 0x10, full);   want_absent(&R, D3_TEXT, "D3 control: met level not 40 (kills the met-level mutant)");
  R = roamer(&x, 407, 2, 40, 0x49, full);   want_absent(&R, D3_TEXT, "D3 control: place 0x49 is the fixed encounter");
  R = roamer(&x, 407, 4, 40, 0x10, full);   want_absent(&R, D3_TEXT, "D3 FireRed Latias is not a Hoenn roamer");
  R = roamer(&x, 405, 2, 40, 0x10, full);   want_absent(&R, D3_TEXT, "D3 other species");
  fix_new(&x, 407, 50); em_set_metgame(&x.e, 2); em_set_metlevel(&x.e, 40); em_set_metloc(&x.e, 0x10);
  set_ivs(&x, 31, 31, 31, 31, 31, 31); set_ribbons(&x, 0x80000000u);
  want_absent(CHK, D3_TEXT, "D3 event (fateful) is not judged");

  /* D4: each unused ribbon bit alone; controls: bit 26 (World), bit 31 only, origin 15, event */
  for (int b = 27; b <= 30; b++) {
    fix_new(&x, 1, 5); em_set_metgame(&x.e, 3); em_set_metlevel(&x.e, 5); em_set_metloc(&x.e, 0x10);
    set_ribbons(&x, 1u << b);
    want(CHK, D4_TEXT, PK2_SUSPECT, "D4 unused ribbon bit");
  }
  set_ribbons(&x, 1u << 26);   want_absent(CHK, D4_TEXT, "D4 control: bit 26 is World");
  set_ribbons(&x, 0x80000000u); want_absent(CHK, D4_TEXT, "D4 control: bit 31 alone");
  set_ribbons(&x, 0x08000000u | 0x80000000u); want_absent(CHK, D4_TEXT, "D4 event Pokemon are not judged");
  set_ribbons(&x, 0x08000000u); em_set_metloc(&x.e, 0xFF); want_absent(CHK, D4_TEXT, "D4 met 0xFF is not judged");
  em_set_metloc(&x.e, 0x10); em_set_metgame(&x.e, 15);  want_absent(CHK, D4_TEXT, "D4 origin 15 is not judged");
}

/* F7: the create-a-mon warning's condition is the SAME predicate E8 uses. */
static bool has_text(const Pk2Report* R, const char* t) {
  for (int i = 0; i < R->n; i++) if (strcmp(R->row[i].text, t) == 0) return true;
  return false;
}
static void create_warn_pins(void) {
  Fix x; Pk2Report R;
  /* named cases: a Regi on FireRed warns, on Emerald it does not */
  CHECK(pk2_avail_missing(internal_of(377), 4), "Regirock cannot be met in FireRed: warn");
  CHECK(pk2_avail_missing(internal_of(378), 5), "Regice cannot be met in LeafGreen: warn");
  CHECK(!pk2_avail_missing(internal_of(377), 3), "Regirock is in Emerald: no warning");
  CHECK(pk2_avail_missing(internal_of(382), 4), "Kyogre cannot be met in FireRed: warn");
  CHECK(!pk2_avail_missing(internal_of(144), 4), "Articuno is in FireRed: no warning");
  CHECK(pk2_avail_missing(internal_of(144), 3), "Articuno cannot be met in Emerald: warn");
  CHECK(!pk2_avail_missing(internal_of(151), 3), "Mew has no table row: never warned");
  CHECK(!pk2_avail_missing(internal_of(381), 3) && pk2_avail_missing(internal_of(381), 4), "Latios: RSE roams, FRLG warns");
  CHECK(!pk2_avail_missing(internal_of(1), 4), "Bulbasaur (breeds) never warns");
  CHECK(!pk2_avail_missing(internal_of(382), 0) && !pk2_avail_missing(internal_of(382), 15) && !pk2_avail_missing(internal_of(382), 6),
        "no verdict for origin 0, Colosseum/XD or garbage");
  CHECK(!pk2_avail_missing(0, 3) && !pk2_avail_missing(412, 3), "species 0 / out of range never warns");
  /* the sweep: helper == "the legality screen says Not found in its origin game." */
  int agree = 0, warned = 0;
  for (uint16_t nat = 1; nat <= 386; nat++) {
    uint16_t sp = internal_of(nat);
    for (uint8_t g = 1; g <= 5; g++) {
      R = avail_check(&x, nat, 25, g);
      bool row = has_text(&R, E8_TEXT);
      bool pred = pk2_avail_missing(sp, g);
      if (row == pred) agree++;
      warned += pred;
    }
  }
  printf("  create warning: %d of 1930 species x game pairs warn (sweep agrees on %d)\n", warned, agree);
  CHECK(agree == 386 * 5, "pk2_avail_missing == the E8 row for every species x origin game");
  CHECK(warned > 0, "the sweep exercised at least one warning");
}

/* ---- E1 / E6 pins: per-game met place + Tanoby Unown letter ---------------- */
#define E1_TEXT "Its game has no such place."
#define E1H_TEXT "Hatched where no game can."
#define E6_TEXT "Wrong Unown for this chamber."
/* a PID whose Unown letter (low 2 bits of each byte, % 28) is `l`; the 0x40 bits are inert */
static uint32_t pid_letter(unsigned l) {
  return 0x40404040u | ((l >> 6 & 3u) << 24) | ((l >> 4 & 3u) << 16) | ((l >> 2 & 3u) << 8) | (l & 3u);
}
static Pk2Report e1_check(Fix* x, uint16_t sp, uint8_t game, uint8_t loc, uint8_t lvl) {
  fix_new(x, sp, 50);
  em_set_metlevel(&x->e, lvl);
  em_set_metgame(&x->e, game);
  em_set_metloc(&x->e, loc);
  return fix_check(x);
}
static Pk2Report e6_check(Fix* x, uint8_t game, uint8_t loc, unsigned letter) {
  fix_new(x, 201, 25);
  em_set_pid(&x->e, pid_letter(letter));
  em_set_metlevel(&x->e, 25);
  em_set_metgame(&x->e, game);
  em_set_metloc(&x->e, loc);
  return fix_check(x);
}
static void met_place_pins(void) {
  Fix x; Pk2Report R;
  printf("  E1/E6 widths: E1 %d px, E1 hatched %d px, E6 %d px\n", text_px(E1_TEXT), text_px(E1H_TEXT), text_px(E6_TEXT));
  CHECK(text_px(E1_TEXT) <= AV_MAX_PX && text_px(E1H_TEXT) <= AV_MAX_PX && text_px(E6_TEXT) <= AV_MAX_PX,
        "E1/E6 literals fit 184 px");
  /* E1: per-game set (0x58 Pallet Town is FRLG-only; 0x3A is Ruby Battle Tower = Emerald Battle Frontier) */
  R = e1_check(&x, 1, 3, 0x58, 10); want(&R, E1_TEXT, PK2_SUSPECT, "Emerald mon met in Pallet Town");
  CHECK(R.n_invalid == 0, "E1 is never INVALID");
  R = e1_check(&x, 1, 4, 0x58, 10); want_absent(&R, E1_TEXT, "FireRed mon met in Pallet Town");
  R = e1_check(&x, 1, 5, 0x58, 10); want_absent(&R, E1_TEXT, "LeafGreen mon met in Pallet Town");
  R = e1_check(&x, 1, 2, 0xC7, 10); want(&R, E1_TEXT, PK2_SUSPECT, "Ruby mon met at an Emerald-only place (0xC7)");
  R = e1_check(&x, 1, 1, 0xC5, 10); want(&R, E1_TEXT, PK2_SUSPECT, "Sapphire mon met at Emerald-only 0xC5");
  R = e1_check(&x, 1, 3, 0xC7, 10); want_absent(&R, E1_TEXT, "Emerald mon met at 0xC7 (Mirage Tower)");
  R = e1_check(&x, 1, 3, 0x3A, 10); want_absent(&R, E1_TEXT, "Emerald mon met at Battle Frontier");
  R = e1_check(&x, 1, 2, 0x3A, 10); want_absent(&R, E1_TEXT, "Ruby mon met at Battle Tower (same id, Ruby has it)");
  R = e1_check(&x, 1, 3, 0x09, 10); want_absent(&R, E1_TEXT, "Emerald mon met in Mauville");
  R = e1_check(&x, 1, 2, 0x18, 10); want_absent(&R, E1_TEXT, "Ruby mon met at 0x18 (Route 108)");
  R = e1_check(&x, 1, 1, 0x57, 10); want_absent(&R, E1_TEXT, "Sapphire mon met at 0x57");
  R = e1_check(&x, 1, 4, 0x09, 10); want(&R, E1_TEXT, PK2_SUSPECT, "FireRed mon CAUGHT in Mauville");
  R = e1_check(&x, 1, 15, 0x58, 10); want_absent(&R, E1_TEXT, "Colosseum/XD origin is exempt");
  R = e1_check(&x, 1, 3, 0xFE, 10); want_absent(&R, E1_TEXT, "0xFE in-game trade marker is exempt");
  /* F8: an unhatched egg is exempt whatever its met place says (it is stamped at hatch time) */
  fix_new(&x, 1, 5); em_set_egg(&x.e, true); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0xD5); em_set_metlevel(&x.e, 0);
  R = fix_check(&x); want_absent(&R, E1_TEXT, "an egg with a nonsense met place gets no E6 row");
  want_absent(&R, E1H_TEXT, "an egg is not judged by the hatched wording either");
  fix_new(&x, 1, 5); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0xD5); em_set_metlevel(&x.e, 5);
  R = fix_check(&x); want(&R, E1_TEXT, PK2_SUSPECT, "the same place on a non-egg IS flagged (the egg pin is not vacuous)");
  R = e1_check(&x, 1, 15, 0x58, 10); want_absent(&R, E1_TEXT, "Colosseum/XD stays exempt without the old is_gc guard");
  R = e1_check(&x, 1, 3, 0xFD, 0);  want_absent(&R, E1_TEXT, "0xFD special egg marker is exempt");
  fix_new(&x, 1, 50); em_set_metlevel(&x.e, 10); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0x58);
  x.e.sub[3][11] = 0x80;
  R = fix_check(&x); want_absent(&R, E1_TEXT, "fateful mon is exempt");
  /* hatched mon: origin = the game that laid the egg, hatched anywhere (measured: corpus Tyranitar) */
  R = e1_check(&x, 1, 4, 0x09, 0); want_absent(&R, E1_TEXT, "FireRed-laid egg hatched in Mauville");
  want_absent(&R, E1H_TEXT, "FireRed-laid egg hatched in Mauville (hatched wording)");
  R = e1_check(&x, 1, 3, 0xD5, 0); want(&R, E1H_TEXT, PK2_SUSPECT, "hatched at a place no game writes (0xD5)");
  want_absent(&R, E1_TEXT, "a hatched mon never gets the non-hatched wording");
  R = e1_check(&x, 1, 3, 0x58, 10); want(&R, E1_TEXT, PK2_SUSPECT, "caught mon gets the non-hatched wording");
  want_absent(&R, E1H_TEXT, "a caught mon never gets the hatched wording");
  /* E6: Liptoo (0xBD) holds C D H U O; Monean (0xBC) holds A ?; Viapois (0xC2) holds Z ! */
  R = e6_check(&x, 4, 0xBD, 2);  want_absent(&R, E6_TEXT, "FireRed Unown C in Liptoo");
  R = e6_check(&x, 4, 0xBD, 1);  want(&R, E6_TEXT, PK2_SUSPECT, "FireRed Unown B in Liptoo");
  CHECK(R.n_invalid == 0, "E6 is never INVALID");
  R = e6_check(&x, 5, 0xBD, 14); want_absent(&R, E6_TEXT, "LeafGreen Unown O in Liptoo");
  R = e6_check(&x, 5, 0xBD, 0);  want(&R, E6_TEXT, PK2_SUSPECT, "LeafGreen Unown A in Liptoo");
  R = e6_check(&x, 4, 0xBC, 27); want_absent(&R, E6_TEXT, "Unown ? in Monean");
  R = e6_check(&x, 4, 0xBC, 2);  want(&R, E6_TEXT, PK2_SUSPECT, "Unown C in Monean");
  R = e6_check(&x, 4, 0xC2, 26); want_absent(&R, E6_TEXT, "Unown ! in Viapois");
  R = e6_check(&x, 4, 0xC2, 25); want_absent(&R, E6_TEXT, "Unown Z in Viapois");
  R = e6_check(&x, 4, 0xC2, 3);  want(&R, E6_TEXT, PK2_SUSPECT, "Unown D in Viapois");
  R = e6_check(&x, 4, 0xC1, 12); want_absent(&R, E6_TEXT, "Unown M in Rixy");
  R = e6_check(&x, 4, 0xBF, 6);  want(&R, E6_TEXT, PK2_SUSPECT, "Unown G in Dilford (is Scufib's)");
  R = e6_check(&x, 4, 0xC0, 6);  want_absent(&R, E6_TEXT, "Unown G in Scufib");
  R = e6_check(&x, 4, 0x58, 1);  want_absent(&R, E6_TEXT, "Unown met outside the chambers is not judged");
  R = e6_check(&x, 3, 0xBD, 1);  want_absent(&R, E6_TEXT, "Emerald Unown: E6 is FRLG only");
}

/* F4: the editor's place picker (g3_place_in_game, via the game filter its picker opens on) and
 * the E6 check share one lookup, so every ordinary place the picker offers a mon of game g
 * passes E6 for that game. Left out of the walk: NONE (213) and the EGG/TRADE/FATEFUL markers,
 * which the picker offers for every game by design. */
static void picker_pins(void) {
  Fix x; Pk2Report R;
  int offered[6] = {0};
  for (uint8_t g = 1; g <= 5; g++) {
    int gf = g3_game_filter_for(g);
    for (unsigned loc = 0; loc < 213; loc++) {
      if (!g3_place_in_game((uint16_t)loc, gf)) continue;
      offered[g]++;
      R = e1_check(&x, 1, g, (uint8_t)loc, 10);
      want_absent(&R, E1_TEXT, "a place the picker offers passes the met-place check");
    }
    CHECK(offered[g] > 40, "the picker still offers a real list of places per game");
  }
  /* the ids the review found offered-but-flagged are gone */
  CHECK(!g3_place_in_game(0x40, G3_PGAME_EMERALD) && !g3_place_in_game(0x47, G3_PGAME_RS), "Emerald 0x40 / RS 0x47 not offered");
  CHECK(!g3_place_in_game(0x63, G3_PGAME_FRLG) && !g3_place_in_game(0xB8, G3_PGAME_FRLG), "FRLG 0x63 / 0xB8 not offered");
  CHECK(g3_place_in_game(0x42, G3_PGAME_RS) && !g3_place_in_game(0x42, G3_PGAME_EMERALD),
        "0x42 is Ruby/Sapphire's, not Emerald's: each filter reads its own game's table");
  CHECK(g3_place_in_game(0x3A, G3_PGAME_EMERALD) && g3_place_in_game(0xBD, G3_PGAME_FRLG), "Battle Frontier / Liptoo still offered");
}

/* ---- B560 fix: real records the checker used to accuse ---------------------- */

/* A party record's stored stats are behind its EVs until the next level-up: build at 0 Speed EVs,
 * add 8, then put the old Speed back. Stat words: Max HP 0x58, Atk 0x5A, Def 0x5C, Spe 0x5E. */
static uint16_t rec16(const Fix* x, int off) { return (uint16_t)(x->rec[off] | (x->rec[off + 1] << 8)); }

static Pk2Report check_with_stat(Fix* x, int off, uint16_t v) {
  memset(x->rec, 0, sizeof x->rec);
  gen3_edit_commit(&x->e, x->rec);
  x->rec[off] = (uint8_t)v; x->rec[off + 1] = (uint8_t)(v >> 8);
  Pk2Report R;
  pk_decode_mon(x->rec, x->e.is_party, &x->m);
  pk_resolve(&x->m);
  pk_check_legality2(&x->m, &R);
  return R;
}

#define STAT_ROW "A stat does not match the formula"
#define HP_ROW   "Max HP does not match the stat formula"
#define AB_ROW   "Ability slot does not match the PID"
#define ONE_ROW  "2nd ability but species has one"
#define EGGML    "Egg met level is not 0"
#define JPNAME   "Name too long for a JP-language mon"

static void real_mon_pins(void) {
  Fix x; Pk2Report R;

  /* stats lag behind the EVs */
  fix_new(&x, 1, 50); em_set_party_flag(&x.e, true);
  (void)fix_check(&x);
  uint16_t old_spe = rec16(&x, 0x5E);
  em_set_ev(&x.e, PK_SPE, 8);
  (void)fix_check(&x);
  uint16_t new_spe = rec16(&x, 0x5E);
  CHECK(new_spe > old_spe, "fixture: 8 Speed EVs raise the Speed stat");
  R = check_with_stat(&x, 0x5E, old_spe);
  want_absent(&R, STAT_ROW, "party L50 that earned 8 Speed EVs and has not levelled");
  want_absent(&R, HP_ROW, "party L50 that earned 8 Speed EVs and has not levelled (HP)");
  R = check_with_stat(&x, 0x5A, 1);
  want(&R, STAT_ROW, PK2_INVALID, "control: Attack byte 1");
  R = check_with_stat(&x, 0x5E, (uint16_t)(new_spe + 1));
  want(&R, STAT_ROW, PK2_INVALID, "control: Speed above the current-EVs value");

  /* Max HP lags the same way */
  fix_new(&x, 1, 50); em_set_party_flag(&x.e, true);
  (void)fix_check(&x);
  uint16_t old_hp = rec16(&x, 0x58);
  em_set_ev(&x.e, PK_HP, 8);
  (void)fix_check(&x);
  CHECK(rec16(&x, 0x58) > old_hp, "fixture: 8 HP EVs raise Max HP");
  R = check_with_stat(&x, 0x58, old_hp);
  want_absent(&R, HP_ROW, "party L50 that earned 8 HP EVs and has not levelled");

  /* a Deoxys holds its form's stats (Attack form numbers here), only HP is its own */
  fix_new(&x, 410, 30); em_set_party_flag(&x.e, true);
  R = check_with_stat(&x, 0x5A, pk_calc_stat(180, 0, 0, 30, 0));
  want_absent(&R, STAT_ROW, "party Deoxys L30 with Attack-form stats");
  want_absent(&R, HP_ROW, "party Deoxys L30 with Attack-form stats (HP)");
  R = check_with_stat(&x, 0x58, 1);
  want(&R, HP_ROW, PK2_INVALID, "control: Deoxys with HP byte 1");
  R = check_with_stat(&x, 0x5A, 999);
  want(&R, STAT_ROW, PK2_INVALID, "control: Deoxys with Attack 999, above every form");

  /* Pokerus: Ruby/Sapphire rolls are real; impossible values stay */
  static const uint8_t pok_ok[] = {0x01, 0x80, 0x81}, pok_bad[] = {0x02, 0x05, 0x14};
  for (int i = 0; i < 3; i++) {
    fix_new(&x, 1, 5); x.e.sub[3][0] = pok_ok[i];
    R = fix_check(&x);
    for (int r = 0; r < R.n; r++) CHECK(!strstr(R.row[r].text, "Pokerus"), "Pokerus 0x01/0x80/0x81: no Pokerus row");
    fix_new(&x, 1, 5); x.e.sub[3][0] = pok_bad[i];
    R = fix_check(&x);
    bool bad = false;
    for (int r = 0; r < R.n; r++) if (strstr(R.row[r].text, "Pokerus") && R.row[r].sev == PK2_INVALID) bad = true;
    CHECK(bad, "control: Pokerus 0x02/0x05/0x14 stays INVALID");
  }

  /* an unhatched event egg: met level 5 at the fateful place */
  #define EVENT_EGG(loc) do { fix_new(&x, 1, 5); em_set_egg(&x.e, true); em_set_metlevel(&x.e, 5); \
      em_set_metloc(&x.e, (loc)); x.e.raw[0x12] = 1; } while (0)
  EVENT_EGG(0xFF);
  want_absent(CHK, EGGML, "event egg, event bit off, met 0xFF, met level 5");
  EVENT_EGG(0x15);
  want(CHK, EGGML, PK2_INVALID, "control: the same egg met 0x15");
  EVENT_EGG(0x15); x.e.sub[3][11] = 0x80;
  want_absent(CHK, EGGML, "an egg with the event bit, met level 5");

  /* a Japanese egg of a trainer with a 7 letter name */
  fix_new(&x, 1, 5); em_set_egg(&x.e, true); em_set_metlevel(&x.e, 0); x.e.raw[0x12] = 1;
  for (int i = 0; i < 7; i++) x.e.raw[0x14 + i] = (uint8_t)(0xBB + i);
  want_absent(CHK, JPNAME, "Japanese egg, trainer name of 7 letters");
  em_set_egg(&x.e, false);
  want(CHK, JPNAME, PK2_SUSPECT, "control: the same record hatched");

  /* ability slot: species 1 has one ability; find a two-ability species by the table */
  uint16_t two = 1;
  while (two < 411 && !(pk_species_ability(two, 1) != 0 && pk_species_ability(two, 1) != pk_species_ability(two, 0))) two++;
  fix_new(&x, two, 20); em_set_ability(&x.e, 0);         /* PID 0x1234ABCD is odd: slot 0 disagrees */
  want(CHK, AB_ROW, PK2_SUSPECT, "control: ordinary two-ability mon, slot differs from the PID");
  fix_new(&x, two, 20); em_set_ability(&x.e, 0); x.e.sub[3][11] = 0x80;
  want_absent(CHK, AB_ROW, "event Pokemon whose slot differs from the PID");
  fix_new(&x, two, 20); em_set_ability(&x.e, 0); em_set_metloc(&x.e, 0xFF);
  want_absent(CHK, AB_ROW, "met 0xFF, slot differs from the PID");
  fix_new(&x, two, 20); em_set_ability(&x.e, 0); em_set_metloc(&x.e, 0xFD);
  want(CHK, AB_ROW, PK2_SUSPECT, "control: a gift egg takes its slot from the PID");
  uint16_t one = 1;
  while (one < 411 && pk_species_ability(one, 1) != 0) one++;
  fix_new(&x, one, 20); em_set_ability(&x.e, 1); em_set_metgame(&x.e, 15);
  want(CHK, ONE_ROW, PK2_INFO, "GameCube mon, one ability, slot bit set");
  fix_new(&x, one, 20); em_set_ability(&x.e, 1);
  want(CHK, ONE_ROW, PK2_INVALID, "control: the same on a GBA origin");
}

/* ---- main ----------------------------------------------------------------- */

int main(int argc, char** argv) {
  printf("== legality V2: golden gate over the real saves ==\n");
  if (argc > 1) { run_save(argv[1]); for (int i = 2; i < argc; i++) run_save(argv[i]); }
  else run_save("tests/fixtures/POKEMON_EMER_BPEE00.sav");

  printf("(A) %d legitimate mons checked, %d INVALID (want 0)\n", g_gate_tested, g_gate_invalid);
  printf("    excluded: %d garbage slot(s) (%d caught), %d hand-edited mon(s) (%d caught)\n",
         g_garbage_total, g_garbage_caught, g_edited_total, g_edited_caught);
  printf("    coverage: %d egg(s), %d party mon(s), %d at level 100, %d JP-language, "
         "%d two-ability species\n", g_cov_eggs, g_cov_party, g_cov_l100, g_cov_jp, g_cov_2abil);
  CHECK(g_gate_tested > 0, "the corpus produced at least one mon to check");
  /* One lone fixture may legitimately hold no egg, so only demand egg coverage
   * when a real corpus was supplied. */
  if (g_saves_read > 1) CHECK(g_cov_eggs > 0, "the corpus exercises the egg-coherence checks");
  CHECK(g_cov_party > 0, "the corpus exercises the party level-vs-EXP check");
  CHECK(g_gate_invalid == 0, "NO false INVALID on any real Pokemon");
  CHECK(g_garbage_caught == g_garbage_total, "every garbage slot is graded ILLEGAL");
  CHECK(g_edited_caught == g_edited_total, "every hand-edited mon is graded ILLEGAL");

  printf("\n-- SUSPECT/INFO calibration on real data (per check) --\n");
  if (!g_ntally) printf("   (none)\n");
  for (int i = 0; i < g_ntally; i++)
    printf("   %-8s %4d  %s\n", pk2_sev_name((uint8_t)g_tally[i].sev), g_tally[i].n, g_tally[i].text);

  /* Every row must fit the 240 px screen; the checker truncates, so a message that
   * needed truncating is an authoring bug, not a runtime one. */
  for (int i = 0; i < g_ntally; i++)
    CHECK(strlen(g_tally[i].text) < PK2_TEXT_LEN - 1, "message fits a report row");

  printf("\n== negative tests (deliberately broken records) ==\n");
  negatives();
  printf("\n== E7/E8 availability pins ==\n");
  avail_pins();
  printf("\n== E1/E6 met-place pins ==\n");
  met_place_pins();
  printf("\n== F4: picker offers only places E6 accepts ==\n");
  picker_pins();
  printf("\n== B560 D / T10: small rules ==\n");
  d_pins();
  printf("\n== B560 fix: real Pokemon are not accused ==\n");
  real_mon_pins();
  printf("\n== F7: create-a-mon warning predicate ==\n");
  create_warn_pins();
  for (int i = 0; i < g_ntally; i++) {
    CHECK(strcmp(g_tally[i].text, E1_TEXT) != 0, "golden gate: zero E1 on the corpus");
    CHECK(strcmp(g_tally[i].text, E1H_TEXT) != 0, "golden gate: zero hatched E1 on the corpus");
    CHECK(strcmp(g_tally[i].text, E6_TEXT) != 0, "golden gate: zero E6 on the corpus");
    CHECK(strcmp(g_tally[i].text, E7_TEXT) != 0, "golden gate: zero E7 on the corpus");
    CHECK(strcmp(g_tally[i].text, E8_TEXT) != 0, "golden gate: zero E8 on the corpus");
    CHECK(strcmp(g_tally[i].text, D1_TEXT) != 0, "golden gate: zero D1 on the corpus");
    CHECK(strcmp(g_tally[i].text, D3_TEXT) != 0, "golden gate: zero D3 on the corpus");
    CHECK(strcmp(g_tally[i].text, D4_TEXT) != 0, "golden gate: zero D4 on the corpus");
  }

  printf("T10 controls on the corpus: %d R/S roamer(s), %d Emerald roamer(s), %d Southern Island, %d accused\n",
         g_ctl_roam_rs, g_ctl_roam_e, g_ctl_south, g_ctl_bad);
  CHECK(g_ctl_bad == 0, "T10: no real roamer or Southern Island Lati is accused");
  if (g_saves_read > 1) CHECK(g_ctl_roam_e + g_ctl_roam_rs + g_ctl_south > 0, "T10 controls exist on the corpus");
  printf("\n%s: %d failure(s)\n", g_fail ? "FAIL" : "OK", g_fail);
  return g_fail ? 1 : 0;
}

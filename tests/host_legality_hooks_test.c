/* Host test for the Legality V2 table-driven hooks (source/gen3_legality_hooks.c).
 *   cc -std=c11 -O2 -I source tests/host_legality_hooks_test.c source/gen3_legality_hooks.c \
 *      source/gen3_legality2.c source/learnsets2.c source/encounters.c source/statics.c \
 *      source/evolutions.c source/ingame_trades.c \
 *      source/gen3_pidiv.c source/gen3_legality_avail.c \
 *      source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_edit.c source/gen3_daycare.c \
 *      source/data_tables.c source/ui_font.c -o /tmp/hlh
 *   /tmp/hlh /path/to/Emerald.sav /path/to/Ruby.sav ...
 *
 * source/learnsets2.c, source/encounters.c and source/statics.c are GENERATED and
 * git-ignored — run tools/gen_learnsets2.py, tools/gen_encounters.py --from-rom and
 * tools/gen_statics.py --from-rom before this test, or the link above fails (same
 * contract as host_learnsets2_test.c / host_encounters_test.c / host_statics_test.c).
 * -O2 matters: part (C) runs the 65,536-iteration PIDIV search over the whole corpus.
 *
 * Six parts:
 *   (A) the pre-evolution table this module carries — sorted, acyclic, and spot-checked
 *       against the species NAMES, because a mistyped id would silently widen a check
 *       instead of failing anything;
 *   (B) every message the hooks can emit must fit the 240 px row in PokeDNA's 5x7
 *       proportional face (the standing rule of tests/host_textfit_test.c, applied here
 *       because these strings are built at runtime and cannot be pinned as literals);
 *   (C) the GOLDEN GATE: the full hooked catalogue over Guy's own cartridge saves must
 *       produce ZERO INVALID rows. An INVALID on a real Pokemon is a false positive and
 *       a bug. The SUSPECT/INFO distribution PER CHECK is printed — that table is the
 *       P5 calibration input;
 *   (D) negative tests: one deliberately-broken mon per check, each asserting that its
 *       OWN check fires and that the clean control stays silent;
 *   (E) the exemptions and the tri-state: bred / event / in-game-trade / Colosseum-XD /
 *       Smeargle mons must NOT be judged, and a missing table must produce no verdict;
 *   (F) THE TOOL'S OWN OUTPUT: a Pokemon straight out of gen3_build_mon must be judged
 *       by these hooks and not waved through. It used to be stamped met location 255
 *       (METLOC_FATEFUL_ENCOUNTER), which (E) exempts — so PokeDNA hid its own creations
 *       from its own checker. Every (F) assertion is paired with the same record at 255,
 *       which must go silent; that pairing is what proves the checker woke up rather
 *       than that a fixture happens to be clean.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_box.h"
#include "gen3_edit.h"
#include "gen3_legality2.h"
#include "gen3_legality_hooks.h"
#include "ingame_trades.h"
#include "gen3_pidiv.h"
#include "learnsets2.h"
#include "encounters.h"
#include "statics.h"
#include "data_tables.h"
#include "ui_font.h"

static int g_fail = 0, g_checks = 0;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

/* species / move ids used by the fixtures (INTERNAL species ids, gen3_mon.h:20) */
#define SP_BULBASAUR    1
#define SP_CHARMANDER   4
#define SP_CHARIZARD    6
#define SP_SMEARGLE   235
#define SP_POOCHYENA  286
#define SP_MIGHTYENA  287
#define SP_KECLEON    317   /* the Devon-Scope static, the bug this all comes from */
#define SP_ELECTRODE  101   /* what New Mauville's static VOLTORB evolves into      */
#define SP_BELDUM     398
#define SP_LATIAS     407    /* the two RSE roamers                                */
/* (F) fixtures. One ability each (so no PID/ability row muddies the assertions) and
 * TACKLE — gen3_build_mon's placeholder move — learnable at L1, so the only rows they
 * can raise are the encounter ones under test. */
#define SP_SKITTY     315    /* wild in Emerald, NOT on Route 101                  */
#define SP_PIDGEY      16    /* Kanto Route 1, L2-5                                */
#define SP_CATERPIE    10    /* wild in FireRed, NOT on Route 1                    */
#define MV_POUND        1    /* nothing in Gen 3 teaches Pound to Bulbasaur        */
#define MV_PETAL_DANCE 80    /* Bulbasaur EGG move only                            */
#define MV_DRAGON_RAGE 82    /* Charmander L43 / Charizard L54 — the pre-evo case  */
#define MV_SYNTHESIS  235    /* Bulbasaur level-up ONLY, L39                       */
#define MAPSEC_R102  0x11    /* Emerald Route 102: POOCHYENA L3-4                  */
#define MAPSEC_R105  0x14    /* Emerald Route 105: water only, no POOCHYENA        */
#define MAPSEC_R120  0x23    /* Hoenn Route 120: wild KECLEON L25-25 AND the L30
                              * Devon-Scope static — the regression below         */
#define MAPSEC_R101  0x10    /* Hoenn Route 101 — what gen3_build_mon now stamps   */
#define MAPSEC_R1    0x65    /* Kanto Route 1 — ditto, for a FireRed/LeafGreen origin */
#define METLOC_FATEFUL 0xFF  /* METLOC_FATEFUL_ENCOUNTER — the stamp that was wrong */

/* ---- (B) text metrics: a copy of ui_ptext_w(), as host_textfit_test.c does ---- */
#define ROW_BUDGET 220       /* 240 px screen minus the severity glyph + gutter */
static int pwidth(const char* s) {
  int w = 0;
  for (const unsigned char* p = (const unsigned char*)s; *p; p++) {
    unsigned c = *p;
    if (c < 32u || c > 127u) c = '?';
    w += ui_font_w[c - 32];
  }
  return w;
}
static void want_fits(const char* s, const char* what) {
  g_checks++;
  int w = pwidth(s), n = (int)strlen(s);
  if (n >= PK2_TEXT_LEN - 1 || w > ROW_BUDGET) {
    printf("  !! FAIL: %s — \"%s\" is %d chars / %d px (max %d / %d)\n",
           what, s, n, w, PK2_TEXT_LEN - 2, ROW_BUDGET);
    g_fail++;
  }
}

/* The origin line is drawn with ui_ptext_fit over 232 px (it is not a 220 px row). */
static void want_origin_fits(const char* s, const char* what) {
  g_checks++;
  int w = pwidth(s), n = (int)strlen(s);
  if (n >= PK2_ORIGIN_TEXT_LEN || w > 232) {
    printf("  !! FAIL: %s — \"%s\" is %d chars / %d px (max %d / 232)\n", what, s, n, w, PK2_ORIGIN_TEXT_LEN - 1);
    g_fail++;
  }
}
/* ---- fixtures ------------------------------------------------------------- */
/* One fixture = an EditMon plus the record its PkMon points into (PkMon.raw is a
 * back-reference, so the record must outlive it). Same shape as the fixtures in
 * tests/host_legality2_test.c. */
typedef struct { EditMon e; uint8_t rec[100]; PkMon m; } Fix;

/* Every fixture is pinned to Emerald Route 102 so that a case which cares about the met
 * location states its own, and one that does not is never accidentally reading whatever
 * gen3_build_mon happens to stamp today. (Part (F) is the exception: it tests that stamp,
 * so it builds without the override.) */
static void fix_new(Fix* x, uint16_t species, uint8_t lvl) {
  uint8_t base[80];
  gen3_build_mon(species, lvl, 0x1234ABCDu, 0x00010002u, "GUY", 3, base);
  gen3_edit_load(base, false, &x->e);
  em_set_metloc(&x->e, MAPSEC_R102);
  /* ...and pinned to a CAUGHT origin for the same reason. gen3_build_mon now stamps met
   * level 0 (= hatched) on every species with an egg route, which is a legitimate
   * exemption from the move level-window, the encounter hook and the PID/IV search — so
   * a fixture that inherited it would silently stop exercising all three. Cases that
   * want the bred exemption set it themselves (part (E) does). */
  em_set_metlevel(&x->e, lvl);
}
static Pk2Report fix_check_ex(Fix* x, uint8_t flags) {
  memset(x->rec, 0, sizeof x->rec);
  gen3_edit_commit(&x->e, x->rec);
  Pk2Report R;
  if (!pk_decode_mon(x->rec, x->e.is_party, &x->m)) { printf("  !! fixture decoded empty\n"); g_fail++; }
  pk_resolve(&x->m);
  pk_check_legality2_ex(&x->m, &R, flags);
  return R;
}
static Pk2Report fix_check(Fix* x) { return fix_check_ex(x, 0); }

/* Rows carry runtime data ("SYNTHESIS: needs L39, mon is L5"), so most assertions
 * match a SUBSTRING rather than the whole row. */
static const Pk2Row* row_like(const Pk2Report* R, const char* frag) {
  for (int i = 0; i < R->n; i++) if (strstr(R->row[i].text, frag)) return &R->row[i];
  return 0;
}
static void dump(const Pk2Report* R) {
  for (int i = 0; i < R->n; i++)
    printf("       [%s] %-8s %s\n", pk2_cat_name(R->row[i].cat), pk2_sev_name(R->row[i].sev), R->row[i].text);
}
static void want_like(const Pk2Report* R, const char* frag, int sev, int cat, const char* what) {
  g_checks++;
  const Pk2Row* r = row_like(R, frag);
  if (!r || r->sev != sev || r->cat != cat) {
    printf("  !! FAIL: %s — wanted \"%s\" as %s/%s, got %s\n", what, frag,
           pk2_cat_name((uint8_t)cat), pk2_sev_name((uint8_t)sev),
           r ? pk2_sev_name(r->sev) : "nothing");
    dump(R);
    g_fail++;
  }
}
static void want_no_row(const Pk2Report* R, const char* frag, const char* what) {
  g_checks++;
  const Pk2Row* r = row_like(R, frag);
  if (r) {
    printf("  !! FAIL: %s — \"%s\" fired when it must not: %s\n", what, frag, r->text);
    g_fail++;
  }
}

/* ---- (C) calibration tally ------------------------------------------------- */
/* One bucket per CHECK, not per message: the move rows embed the move name, so
 * tallying raw text would produce a hundred one-row lines instead of the
 * distribution the calibration pass needs. */
enum {
  CK_MV_NOSRC = 0, CK_MV_LEVEL, CK_MV_EGG,
  CK_ENC_LEVEL, CK_ENC_PLACE,
  CK_PID_OK, CK_PID_ROAMER, CK_PID_NONE, CK_PID_EXEMPT,
  CK_OTHER, CK_N
};
static const char* ck_name[CK_N] = {
  "C3/4/5  move has no known source",
  "C2      move above its learn level",
  "C5      egg move on an unbred mon",
  "E2      met level outside wild range",
  "E2      species not wild at met place",
  "B1      PIDIV method matched",
  "B1      PIDIV roamer (weak) match",
  "B1      PIDIV no method matched",
  "B1      PIDIV not testable (exempt)",
  "(core, not a hook)",
};
static struct { int n[3]; char ex[3][80]; int nex; } g_ck[CK_N];

static int classify(const Pk2Row* r) {
  if (r->cat == PK2_CAT_MOVES) {
    if (strstr(r->text, ": no way to learn it")) return CK_MV_NOSRC;
    if (strstr(r->text, ": needs L"))            return CK_MV_LEVEL;
    if (strstr(r->text, ": egg move"))           return CK_MV_EGG;
  } else if (r->cat == PK2_CAT_MET) {
    if (strstr(r->text, "Met at L"))             return CK_ENC_LEVEL;
    if (strstr(r->text, "Not found wild"))       return CK_ENC_PLACE;
  } else if (r->cat == PK2_CAT_PID) {
    if (strstr(r->text, "not testable"))         return CK_PID_EXEMPT;
    if (strstr(r->text, "roamer"))               return CK_PID_ROAMER;
    if (strstr(r->text, "No PID/IV"))            return CK_PID_NONE;
    if (strstr(r->text, "seed 0x"))              return CK_PID_OK;
  }
  return CK_OTHER;
}
static void tally(const Pk2Row* r, const PkMon* m) {
  int c = classify(r);
  g_ck[c].n[r->sev]++;
  if (g_ck[c].nex < 3 && c != CK_PID_OK) {
    static const char* gname[6] = { "?", "S", "R", "E", "FR", "LG" };
    snprintf(g_ck[c].ex[g_ck[c].nex], sizeof g_ck[c].ex[0], "%s L%d %s/L%d %s: %s",
             pk_species_name(m->species), m->level,
             m->metGame < 6 ? gname[m->metGame] : "GC", m->metLevel,
             pk_location_name(m->metLocation), r->text);
    g_ck[c].nex++;
  }
}

/* ---- (C) the golden gate --------------------------------------------------- */
/* Exclusions are the ones tests/host_legality2_test.c already justified: garbage
 * slots (bad checksum / impossible species) and the LeafGreen party's hand-edited
 * mons (EV totals of 1512+, which no retail game can produce). You cannot calibrate
 * a false-positive gate against a Pokemon somebody built with an editor. */
static int g_saves, g_tested, g_invalid, g_excluded;
static int g_cov_evolved, g_cov_wildmatch, g_cov_bred, g_cov_pidiv_ran;

/* B560 A1 / T1: where every real Pokemon says it is from, per save. The names under UNKNOWN
 * are listed, never tuned away: they are what the B slices must explain. */
#define T1_SAVES 8
static const char* const k_org_name[11] = {"NONE", "UNKNOWN", "WILD", "MARKED_TRADE", "TRADE",
  "HATCHED", "EGG", "EVENT_EGG", "EVENT", "PLACED", "GC"};
static struct { char name[24]; int n[11]; int grade[4]; char unk[1400]; } g_t1[T1_SAVES];
static int g_t1_cur = -1;
static int g_cur_box, g_cur_slot;
static int g_t1_susp;   /* SUSPECT rows on the real set, listed one per line for the before/after diff */
static int g_real_latias_ok, g_real_latias_bad;   /* corpus Latias met at 0x49 (Southern Island) */

/* B560 C2: every real in-game trade in the corpus is read against the table, then changed one way
 * at a time on a COPY. Run inside visit(), while the save buffer behind m->raw is still the one
 * it was read from. Names and dialogue never print: species and slot only. */
static int g_trade_real, g_trade_ok, g_trade_bad, g_trade_ctl;
static void trade_probe(PkMon* m, const Pk2Report* R) {
  g_trade_real++;
  if (R->origin == PK2_ORG_TRADE && R->n_suspect == 0 && R->n_invalid == 0) g_trade_ok++;
  else { g_trade_bad++; printf("  !! FAIL: a real in-game trade is not TRADE: %s box%d slot%d origin=%d grade=%s\n",
         pk_species_name(m->species), g_cur_box, g_cur_slot, R->origin, pk2_grade_name(R->grade)); g_fail++; }
  if (R->origin != PK2_ORG_TRADE) return;
  PkMon c; Pk2Report Q;
  /* one IV changed, English: SUSPECT; the same record in German: grey, never accused */
  c = *m; c.ivs[PK_ATK] = (uint8_t)(c.ivs[PK_ATK] ^ 1); c.language = 2;
  pk_check_legality2_ex(&c, &Q, 0);
  CHECK(row_like(&Q, "Trade Pokemon was changed"), "T9: a changed trade IV, English: SUSPECT");
  c.language = 5;
  pk_check_legality2_ex(&c, &Q, 0);
  CHECK(Q.n_suspect == 0 && Q.n_invalid == 0 && Q.grade == PK2_CANNOT_TELL && Q.origin == PK2_ORG_MARKED_TRADE &&
        strcmp(Q.origin_text, "In-game trade, other language") == 0,
        "T9: a changed trade IV, German: CANNOT TELL, not accused");
  /* the ROM-order map: swapping Speed and Special Attack must fail when they differ */
  c = *m; c.language = 2;
  if (c.ivs[PK_SPE] != c.ivs[PK_SPA]) {
    uint8_t t = c.ivs[PK_SPE]; c.ivs[PK_SPE] = c.ivs[PK_SPA]; c.ivs[PK_SPA] = t;
    pk_check_legality2_ex(&c, &Q, 0);
    CHECK(row_like(&Q, "Trade Pokemon was changed"), "T9: IV order is pinned: Spe and SpA swapped is a different trade");
    g_trade_ctl++;
  }
  /* the 32-bit id: a different secret id is a different trade */
  c = *m; c.language = 2; c.otId ^= 0x10000u;
  pk_check_legality2_ex(&c, &Q, 0);
  CHECK(row_like(&Q, "Trade Pokemon was changed"), "T9: the secret id is compared too");
  /* evolved and renamed (T5 row 12): the line and the nickname change, the verdict does not */
  c = *m; c.language = 2; c.nickname[0] = 'Q'; c.nickname[1] = 0;
  { const PkTradeRow* t = pk_trade_by_pid(m->personality);
    if (t && pk2_preevo(m->species) == 0) {
      for (uint16_t sp = 1; sp <= 411; sp++) if (pk2_preevo(sp) == t->species) { c.species = sp; break; }
    } }
  pk_check_legality2_ex(&c, &Q, 0);
  CHECK(Q.origin == PK2_ORG_TRADE && Q.n_suspect == 0, "T5 row 12: a trade evolved and renamed is still TRADE");
  /* a species outside the trade's line */
  c = *m; c.language = 2; c.species = (m->species == 25) ? 26 : 25;
  pk_check_legality2_ex(&c, &Q, 0);
  CHECK(row_like(&Q, "Trade Pokemon was changed"), "T9: a different line is a different trade");
}

static void visit(PkMon* m) {
  pk_resolve(m);
  int evsum = 0;
  for (int i = 0; i < PK_NSTATS; i++) evsum += m->evs[i];
  if (m->isBadEgg || m->species < 1 || m->species > 411 || pk_national_no(m->species) == 0 ||
      evsum > 510) { g_excluded++; return; }

  Pk2Report R;
  pk_check_legality2_ex(m, &R, PK2_RUN_PIDIV);
  g_tested++;
  if (pk2_preevo(m->species)) g_cov_evolved++;
  if (!m->isEgg && m->metLevel > 0 && m->metGame >= 1 && m->metGame <= 5 &&
      m->metLocation < 0xFD &&
      pk2_line_wild_at(m->metGame, m->metLocation, m->species, 0, 0) == PK_WILD_YES)
    g_cov_wildmatch++;
  if (m->isEgg || m->metLevel == 0) g_cov_bred++;
  if (R.pidiv_ran) g_cov_pidiv_ran++;

  if (g_t1_cur >= 0 && m->metLocation == 0xFE && !m->isEgg && m->metLevel > 0 && pk_trades_have_data())
    if (pk_trade_by_pid(m->personality)) trade_probe(m, &R);
  if (g_t1_cur >= 0) {
    int o = R.origin < 11 ? R.origin : 0;
    g_t1[g_t1_cur].n[o]++;
    g_t1[g_t1_cur].grade[R.grade & 3]++;
    printf("    T1REC %s box%d slot%d %s L%d grade=%s origin=%s\n", g_t1[g_t1_cur].name, g_cur_box, g_cur_slot,
           pk_species_name(m->species), m->level, pk2_grade_name(R.grade), k_org_name[o]);
    if (o == PK2_ORG_UNKNOWN || o == PK2_ORG_NONE) {
      size_t l = strlen(g_t1[g_t1_cur].unk);
      if (l + 40 < sizeof g_t1[g_t1_cur].unk)
        snprintf(g_t1[g_t1_cur].unk + l, sizeof g_t1[g_t1_cur].unk - l, " %s%s(b%d.%d)",
                 o == PK2_ORG_NONE ? "NONE:" : "", pk_species_name(m->species), g_cur_box, g_cur_slot);
    }
    for (int i = 0; i < R.n; i++)
      if (R.row[i].sev == PK2_SUSPECT || R.row[i].sev == PK2_INVALID) {
        g_t1_susp++;
        printf("    SUSPECTROW %s box%d slot%d %s L%d met%s/%d g%d: %s\n", g_t1[g_t1_cur].name,
               g_cur_box, g_cur_slot, pk_species_name(m->species), m->level,
               pk_location_name(m->metLocation), m->metLevel, m->metGame, R.row[i].text);
      }
    /* Real Latias met at 0x49 (Southern Island, Ruby and Emerald corpus): never accused */
    if ((m->species == SP_LATIAS || m->species == 408) && m->metLocation == 0x49) {
      if (R.n_suspect == 0 && R.n_invalid == 0) g_real_latias_ok++; else g_real_latias_bad++;
    }
  }

  for (int i = 0; i < R.n; i++) {
    tally(&R.row[i], m);
    if (R.row[i].sev == PK2_INVALID && classify(&R.row[i]) != CK_OTHER) {
      g_invalid++;
      printf("    INVALID from a HOOK on a real mon: %-11s L%-3d met %s/L%d game %d -> %s\n",
             pk_species_name(m->species), m->level, pk_location_name(m->metLocation),
             m->metLevel, m->metGame, R.row[i].text);
    }
  }
}

static void run_save(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  (skip, cannot open %s)\n", path); return; }
  static uint8_t save[G3_SAVE_FILE_SIZE];
  size_t n = fread(save, 1, sizeof save, f);
  fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(save, (uint32_t)n, &info)) { printf("  parse FAILED: %s\n", path); g_fail++; return; }

  static uint8_t sb1[G3_SAVEBLOCK1_BYTES], pc[G3_PC_BYTES];
  gen3_read_saveblock1(save, info.slot, sb1);
  gen3_read_pc_storage(save, info.slot, pc);
  g_saves++;

  const char* base = strrchr(path, '/');
  int t0 = g_tested, i0 = g_invalid;
  if (g_saves - 1 < T1_SAVES) {
    g_t1_cur = g_saves - 1;
    snprintf(g_t1[g_t1_cur].name, sizeof g_t1[g_t1_cur].name, "%s", base ? base + 1 : path);
  }
  g_cur_box = -1;
  PkMon party[6]; bool frlg = false;
  int np = pk_read_party_auto(sb1, party, &frlg);
  for (int i = 0; i < np; i++) { g_cur_slot = i; visit(&party[i]); }
  for (int b = 0; b < G3_TOTAL_BOXES; b++) {
    PkMon box[30];
    pk_read_box(pc, b, box);
    g_cur_box = b;
    for (int s = 0; s < 30; s++) if (box[s].species != 0) { g_cur_slot = s; visit(&box[s]); }
  }
  printf("  %-28s %3d mons checked, %d INVALID from a hook\n", base ? base + 1 : path,
         g_tested - t0, g_invalid - i0);
}

/* ---- (D)/(E) negatives and exemptions -------------------------------------- */

/* The LCRNG, written from the decomp facts (include/random.h:12-16, src/random.c:11-16)
 * rather than by calling gen3_pidiv.c, so a wrong constant there cannot cancel out. */
static uint16_t lcrng(uint32_t* s) { *s = *s * 1103515245u + 24691u; return (uint16_t)(*s >> 16); }

static void negatives(void) {
  Fix x;
  Pk2Report R;

  /* The wiring itself: linking this module must make the two sweep hooks STRONG, so
   * the catalogue stops reporting them as absent (gen3_legality2.h:119-126). The
   * PIDIV bit stays clear because an unrun hook never sets it. */
  fix_new(&x, SP_BULBASAUR, 5);
  R = fix_check(&x);
  CHECK(R.hooks_absent == 0, "the moves, encounter and evolution hooks are linked in");
  /* gen3_build_mon's Tackle-at-L5 Bulbasaur is legal in every table, so the sweep
   * hooks must be silent on it. (The PIDIV hook is NOT expected to be: a hand-built
   * PID with all-zero IVs is exactly the uncorrelated pair it exists to notice.) */
  if (R.n) { printf("  !! FAIL: a clean built mon raised %d hook row(s):\n", R.n); dump(&R); g_fail++; }
  g_checks++;
  R = fix_check_ex(&x, PK2_RUN_PIDIV);
  CHECK(R.hooks_absent == 0, "the PIDIV hook is linked in too");

  /* ---- C2: the level window ------------------------------------------------
   * Bulbasaur's SYNTHESIS is level-up-only for the whole line and is learned at
   * L39 in every game group, so a level-5 Bulbasaur cannot have it. */
  CHECK(pk2_line_sources(SP_BULBASAUR, MV_SYNTHESIS) == LG2_SRC_LEVELUP,
        "fixture assumption: SYNTHESIS is level-up-only for Bulbasaur");
  CHECK(pk2_line_min_levelup(SP_BULBASAUR, MV_SYNTHESIS) == 39,
        "fixture assumption: Bulbasaur learns SYNTHESIS at L39");

  fix_new(&x, SP_BULBASAUR, 5); em_set_move(&x.e, 1, MV_SYNTHESIS);
  R = fix_check(&x);
  want_like(&R, "SYNTHESIS: needs L39", PK2_INVALID, PK2_CAT_MOVES, "C2 level window");
  CHECK(R.grade == PK2_ILLEGAL, "C2 grades the mon ILLEGAL");

  fix_new(&x, SP_BULBASAUR, 39); em_set_move(&x.e, 1, MV_SYNTHESIS);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "C2 control: at exactly the learn level it is fine");

  fix_new(&x, SP_BULBASAUR, 40); em_set_move(&x.e, 1, MV_SYNTHESIS);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "C2 control: above the learn level it is fine");

  /* ...and the pre-evolution half of the rule. Charizard learns DRAGON RAGE at
   * L54, Charmander at L43, so a level-50 Charizard that learned it before
   * evolving is LEGAL. Without the pre-evo chain this is the false INVALID the
   * whole table exists to prevent. */
  CHECK(pk2_line_min_levelup(SP_CHARIZARD, MV_DRAGON_RAGE) == 43 &&
        lg2_min_levelup_level(PK_EMERALD, SP_CHARIZARD, MV_DRAGON_RAGE) > 50,
        "fixture assumption: DRAGON RAGE is L43 on Charmander, >L50 on Charizard");
  fix_new(&x, SP_CHARIZARD, 50); em_set_move(&x.e, 1, MV_DRAGON_RAGE);
  R = fix_check(&x);
  want_no_row(&R, "DRAGON RAGE", "C2 honours the pre-evolution's earlier learn level");
  fix_new(&x, SP_CHARIZARD, 42); em_set_move(&x.e, 1, MV_DRAGON_RAGE);
  R = fix_check(&x);
  want_like(&R, "DRAGON RAGE: needs L43", PK2_INVALID, PK2_CAT_MOVES,
            "C2 still fires below the pre-evolution's level");

  /* ---- C3/C4/C5: no known source ------------------------------------------ */
  fix_new(&x, SP_BULBASAUR, 50); em_set_move(&x.e, 1, MV_POUND);
  R = fix_check(&x);
  want_like(&R, "POUND: no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "no-source move");
  CHECK(R.grade == PK2_QUESTIONABLE, "a sourceless move grades QUESTIONABLE, not ILLEGAL");

  /* ---- C5: an egg move on a mon that never was an egg ---------------------- */
  CHECK(pk2_line_sources(SP_BULBASAUR, MV_PETAL_DANCE) == LG2_SRC_EGG,
        "fixture assumption: PETAL DANCE reaches Bulbasaur only as an egg move");
  fix_new(&x, SP_BULBASAUR, 50); em_set_move(&x.e, 1, MV_PETAL_DANCE);
  R = fix_check(&x);
  want_like(&R, "PETAL DANCE: egg move", PK2_SUSPECT, PK2_CAT_MOVES, "egg-only move, unbred");

  /* ...and the same mon hatched (metLevel 0) must be silent. */
  fix_new(&x, SP_BULBASAUR, 50); em_set_move(&x.e, 1, MV_PETAL_DANCE); em_set_metlevel(&x.e, 0);
  R = fix_check(&x);
  want_no_row(&R, "PETAL DANCE", "a hatched mon may know its egg moves");

  /* ---- E2: species at met location + level window -------------------------- */
  {
    uint8_t lo = 0, hi = 0;
    CHECK(pk2_line_wild_at(PK_ENC_EMERALD, MAPSEC_R102, SP_POOCHYENA, &lo, &hi) == PK_WILD_YES &&
          lo == 3 && hi == 4, "fixture assumption: Emerald Route 102 has POOCHYENA L3-4");
    CHECK(pk2_line_wild_at(PK_ENC_EMERALD, MAPSEC_R105, SP_POOCHYENA, 0, 0) == PK_WILD_NO,
          "fixture assumption: Emerald Route 105 has no POOCHYENA");
    CHECK(pk_wild_anywhere(PK_ENC_EMERALD, SP_BELDUM) == PK_WILD_NO,
          "fixture assumption: BELDUM is wild nowhere in Emerald");
  }

  fix_new(&x, SP_POOCHYENA, 10);
  em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 3);
  R = fix_check(&x);
  want_no_row(&R, "wild", "E2 control: caught where and when it could be");

  fix_new(&x, SP_POOCHYENA, 30);
  em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 30);
  R = fix_check(&x);
  want_like(&R, "Met at L30, wild there is L3-4", PK2_SUSPECT, PK2_CAT_MET, "E2 level window");

  fix_new(&x, SP_POOCHYENA, 10);
  em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R105); em_set_metlevel(&x.e, 5);
  R = fix_check(&x);
  want_like(&R, "Not found wild at its met location", PK2_SUSPECT, PK2_CAT_MET, "E2 wrong place");

  /* An evolved mon carries the met data of the form that was CAUGHT: Mightyena on
   * Route 102 at L3 is a Poochyena that evolved, and must stay silent. */
  fix_new(&x, SP_MIGHTYENA, 30);
  em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 3);
  R = fix_check(&x);
  want_no_row(&R, "wild", "E2 honours the pre-evolution's encounter row");

  /* ---- E2 REGRESSION: THE DEVON-SCOPE KECLEON -------------------------------
   * Reported from hardware, in these words: "The sweep is a cool feature but it catches
   * legit keckleons i caught in a legit way." Three of them in Guy's Emerald box 1 and
   * two more in his Ruby, every one caught in normal play, every one flagged "Met at
   * L30, wild there is L25-25".
   *
   * The flag was not a threshold that needed tuning — the hook was reasoning from data
   * that does not describe how a Kecleon is obtained. Routes 118-123 carry an ordinary
   * wild KECLEON row at L25-25, but the Kecleon a player actually meets there is the
   * invisible object event revealed with the Devon Scope, which a map script starts at
   * its own level: `setwildbattle SPECIES_KECLEON, 30` (pokeemerald
   * data/scripts/kecleon.inc:74, data/maps/Route120/scripts.inc:193).
   *
   * Both fixture assumptions below are the ones that made the bug: the wild row really
   * does exist and really does say 25-25, so this is NOT the "wild nowhere" case the
   * next block covers — the hook had a row, matched it, and drew the wrong conclusion. */
  {
    uint8_t lo = 0, hi = 0;
    CHECK(pk2_line_wild_at(PK_ENC_EMERALD, MAPSEC_R120, SP_KECLEON, &lo, &hi) == PK_WILD_YES &&
          lo == 25 && hi == 25,
          "fixture assumption: Emerald Route 120 has a wild KECLEON row at L25-25");
    CHECK(pk2_line_scripted(PK_ENC_EMERALD, SP_KECLEON) == PK_STATIC_YES,
          "fixture assumption: KECLEON is script-placed in Emerald");

    /* Guy's mon, reconstructed: Emerald, Route 120, met at L30. Must be SILENT. */
    for (int game = 1; game <= 3; game++) {          /* Sapphire, Ruby, Emerald */
      fix_new(&x, SP_KECLEON, 30);
      em_set_metgame(&x.e, (uint8_t)game);
      em_set_metloc(&x.e, MAPSEC_R120);
      em_set_metlevel(&x.e, 30);
      R = fix_check(&x);
      want_no_row(&R, "Met at L", "a Devon-Scope KECLEON is not accused of its met level");
      want_no_row(&R, "Not found wild", "...nor of its met place");
      g_checks++;
      /* B560 B2: a script-placed species is PLACED (Special battle); the rule is no SUSPECT and
       * no INVALID row. */
      if (R.n_suspect != 0 || R.n_invalid != 0) {
        printf("  !! FAIL: a legitimately caught KECLEON graded %s\n", pk2_grade_name(R.grade));
        dump(&R);
        g_fail++;
      }
    }

    /* THE CONTROL, and the load-bearing half of this block: the suppression must be
     * about KECLEON, not about the level window switching itself off. The same met
     * data on an ordinary route species still gets the row. */
    fix_new(&x, SP_POOCHYENA, 30);
    em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 30);
    R = fix_check(&x);
    want_like(&R, "Met at L30, wild there is L3-4", PK2_SUSPECT, PK2_CAT_MET,
              "control: an ordinary species is still judged by the wild table");

    /* And the chain: New Mauville places a VOLTORB at L25, so the ELECTRODE that Voltorb
     * became inherits the same silence — its met data belongs to the form that was
     * caught (the reason every other helper here is a pk2_line_* too). */
    CHECK(pk2_line_scripted(PK_ENC_EMERALD, SP_ELECTRODE) == PK_STATIC_YES,
          "the script placement of VOLTORB covers the ELECTRODE it evolves into");
  }

  /* A species that is wild NOWHERE in the origin game is a gift/static/fossil, so it
   * must produce silence, not a SUSPECT. (The species-with-a-script-placement case is
   * handled earlier and for a stronger reason; this gate still carries the routes
   * statics.h cannot see — roamers and the FRLG Game Corner prizes.) */
  fix_new(&x, SP_BELDUM, 20);
  em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R105); em_set_metlevel(&x.e, 5);
  R = fix_check(&x);
  want_no_row(&R, "wild", "a never-wild species is not judged by the wild table");

  /* ...and a section with NO wild slots at all (a building, most towns) says nothing
   * by omission: everything obtained there came from a gift or a trade. */
  {
    const PkWildEntry* rows;
    uint8_t empty = 0;
    for (int ms = 1; ms <= 0xD5; ms++)
      if (pk_wild_mapsec_list(PK_ENC_EMERALD, (uint8_t)ms, &rows) == 0) { empty = (uint8_t)ms; break; }
    CHECK(empty != 0, "the Emerald table has a mapsec with no wild slots to test with");
    fix_new(&x, SP_POOCHYENA, 20);
    em_set_metgame(&x.e, 3); em_set_metloc(&x.e, empty); em_set_metlevel(&x.e, 5);
    R = fix_check(&x);
    want_no_row(&R, "Not found wild", "a section with no wild slots produces no verdict");
  }

  /* ---- B1: PIDIV ----------------------------------------------------------- */
  {
    /* Forge a Method-1 mon: one seed, four consecutive outputs, PID low half first. */
    uint32_t seed = 0x00C0FFEEu, s = seed;
    uint16_t lo = lcrng(&s), hi = lcrng(&s), iv1 = lcrng(&s), iv2 = lcrng(&s);
    uint32_t pid = (uint32_t)lo | ((uint32_t)hi << 16);
    uint8_t base[80];
    gen3_build_mon(SP_BULBASAUR, 20, pid, 0x00010002u, "GUY", 3, base);
    Fix p; gen3_edit_load(base, false, &p.e);
    em_set_metlevel(&p.e, 20);   /* caught, not the builder's hatched default: a bred mon
                                  * is PID/IV-exempt and there would be nothing to search */
    em_set_iv(&p.e, PK_HP,  (uint8_t)(iv1 & 31));
    em_set_iv(&p.e, PK_ATK, (uint8_t)((iv1 >> 5) & 31));
    em_set_iv(&p.e, PK_DEF, (uint8_t)((iv1 >> 10) & 31));
    em_set_iv(&p.e, PK_SPE, (uint8_t)(iv2 & 31));
    em_set_iv(&p.e, PK_SPA, (uint8_t)((iv2 >> 5) & 31));
    em_set_iv(&p.e, PK_SPD, (uint8_t)((iv2 >> 10) & 31));

    R = fix_check_ex(&p, 0);
    CHECK(R.pidiv_ran == 0, "PIDIV does not run in the fast sweep");
    want_no_row(&R, "PID/IV", "no PID/IV row without PK2_RUN_PIDIV");

    R = fix_check_ex(&p, PK2_RUN_PIDIV);
    CHECK(R.pidiv_ran == 1, "the PIDIV hook reports that it ran");
    want_like(&R, "Method 1, seed 0x00C0FFEE", PK2_INFO, PK2_CAT_PID, "PIDIV match");
    CHECK(R.pidiv_method == 1 && R.pidiv_seed == seed, "PIDIV method/seed reach the report");
    CHECK(R.n_suspect == 0 && R.n_invalid == 0, "an INFO PIDIV row leaves no SUSPECT and no INVALID row");

    /* Break the correlation: same PID, perfect IVs — the editor's fingerprint. */
    for (int i = 0; i < PK_NSTATS; i++) em_set_iv(&p.e, i, 31);
    R = fix_check_ex(&p, PK2_RUN_PIDIV);
    want_like(&R, "No PID/IV RNG method matches", PK2_SUSPECT, PK2_CAT_PID, "PIDIV mismatch");
    CHECK(R.pidiv_method == 0, "a mismatch reports no method");
    CHECK(R.grade == PK2_QUESTIONABLE, "a PIDIV mismatch is never worse than QUESTIONABLE");
  }

  /* The RSE roamer. The glitch keeps only the low 8 bits of the first IV word —
   * HP plus the low 3 bits of Attack — and zeroes the rest (gen3_pidiv.h:122-132),
   * so the ordinary 30-bit compare cannot match a legitimately-caught Latias. Build
   * one from a real Method-1 stream, truncated exactly as the save would hold it. */
  {
    uint32_t seed = 0x0BADF00Du, s = seed;
    uint16_t lo = lcrng(&s), hi = lcrng(&s), iv1 = lcrng(&s);
    uint32_t pid = (uint32_t)lo | ((uint32_t)hi << 16);
    uint8_t base[80];
    gen3_build_mon(SP_LATIAS, 40, pid, 0x00010002u, "GUY", 2 /* Ruby */, base);
    Fix p; gen3_edit_load(base, false, &p.e);
    em_set_metloc(&p.e, 0x19);                     /* Route 110, where Guy caught his */
    em_set_iv(&p.e, PK_HP,  (uint8_t)(iv1 & 31));
    em_set_iv(&p.e, PK_ATK, (uint8_t)((iv1 >> 5) & 7));   /* only 3 bits survive */
    R = fix_check_ex(&p, PK2_RUN_PIDIV);
    want_like(&R, "PID/IV roamer match (weak evidence)", PK2_INFO, PK2_CAT_PID, "roamer retry");
    want_no_row(&R, "No PID/IV RNG method matches", "a roamer is not called suspect");

    /* ...and the retry is Latias/Latios-only: the same truncated spread on any other
     * species must NOT get the 8-bit pass. */
    gen3_build_mon(SP_BULBASAUR, 40, pid, 0x00010002u, "GUY", 2, base);
    gen3_edit_load(base, false, &p.e);
    em_set_metloc(&p.e, MAPSEC_R102);
    em_set_metlevel(&p.e, 40);   /* caught: LATIAS above is one of the species the builder
                                  * cannot hatch, so it needs no pin — BULBASAUR does */
    em_set_iv(&p.e, PK_HP,  (uint8_t)(iv1 & 31));
    em_set_iv(&p.e, PK_ATK, (uint8_t)((iv1 >> 5) & 7));
    R = fix_check_ex(&p, PK2_RUN_PIDIV);
    want_like(&R, "No PID/IV RNG method matches", PK2_SUSPECT, PK2_CAT_PID,
              "the roamer retry is not granted to other species");
  }

  /* A hatched mon has no single-stream correlation to test (daycare.c:466). */
  fix_new(&x, SP_BULBASAUR, 20); em_set_metlevel(&x.e, 0);
  R = fix_check_ex(&x, PK2_RUN_PIDIV);
  want_like(&R, "PID/IV not testable (hatched)", PK2_INFO, PK2_CAT_PID, "PIDIV exemption is stated");
  want_no_row(&R, "No PID/IV RNG method matches", "an exempt mon is not called suspect");

  /* B3: an in-game trade's PID comes from a fixed template, so it must be exempted
   * by met location — the exemption gen3_pidiv.c cannot apply itself. The fixture
   * PID here is arbitrary, i.e. it would otherwise be a guaranteed SUSPECT. */
  fix_new(&x, SP_BULBASAUR, 20); em_set_metloc(&x.e, 0xFE);
  R = fix_check_ex(&x, PK2_RUN_PIDIV);
  want_like(&R, "PID/IV not testable (in-game trade)", PK2_INFO, PK2_CAT_PID, "PIDIV trade exemption");
  want_no_row(&R, "No PID/IV RNG method matches", "an in-game trade is not called suspect");
}

static void exemptions(void) {
  Fix x;
  Pk2Report R;

  /* Smeargle SKETCHES anything: no move it holds is evidence. */
  fix_new(&x, SP_SMEARGLE, 20); em_set_move(&x.e, 1, MV_SYNTHESIS); em_set_move(&x.e, 2, MV_POUND);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "Smeargle is exempt from the level window");
  want_no_row(&R, "POUND", "Smeargle is exempt from the source check");

  /* Bred: BuildEggMoveset can hand a baby any move in its level-up list, whatever
   * the level (daycare.c:704-717) — so a hatched mon escapes C2. */
  fix_new(&x, SP_BULBASAUR, 5); em_set_move(&x.e, 1, MV_SYNTHESIS); em_set_metlevel(&x.e, 0);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "a hatched mon is exempt from the level window");
  fix_new(&x, SP_BULBASAUR, 5); em_set_move(&x.e, 1, MV_SYNTHESIS); em_set_egg(&x.e, true);
  em_set_metlevel(&x.e, 0);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "an egg is exempt from the level window");

  /* B567: without a Lax Incense the Day Care lays a WOBBUFFET egg (AlterEggSpeciesWithIncenseItem, src/daycare.c), so a
   * hatched one, and its egg, stand below Wynaut's L15; a wild-met one does not have that excuse. */
  for (int k = 0; k < 3; k++) {
    fix_new(&x, 202, k == 1 ? 14 : 5); em_set_metlevel(&x.e, 0);
    if (k == 2) em_set_egg(&x.e, true);
    R = fix_check(&x);
    want_no_row(&R, "Evolves at", k == 2 ? "a Wobbuffet egg has no evolution floor" : "a hatched Wobbuffet has no evolution floor");
  }
  fix_new(&x, 202, 5);
  R = fix_check(&x);
  want_like(&R, "Evolves at L15", PK2_SUSPECT, PK2_CAT_STRUCT, "a wild-met L5 Wobbuffet is still below the floor");
  fix_new(&x, SP_CHARIZARD, 5); em_set_metlevel(&x.e, 0);
  R = fix_check(&x);
  want_like(&R, "Evolves at L36", PK2_SUSPECT, PK2_CAT_STRUCT, "no other species is excused by being hatched");

  /* Event distribution (fateful bit 31), in-game trade (met 0xFE) and Colosseum/XD
   * (origin 15) all carry movesets no learnset table describes. */
  fix_new(&x, SP_BULBASAUR, 5); em_set_move(&x.e, 1, MV_SYNTHESIS); x.e.sub[3][11] = 0x80;
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "an event mon is exempt from the level window");
  fix_new(&x, SP_BULBASAUR, 5); em_set_move(&x.e, 1, MV_SYNTHESIS); em_set_metloc(&x.e, 0xFE);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "an in-game trade is exempt from the level window");
  fix_new(&x, SP_BULBASAUR, 5); em_set_move(&x.e, 1, MV_SYNTHESIS); em_set_metgame(&x.e, 15);
  R = fix_check(&x);
  want_no_row(&R, "SYNTHESIS", "a Colosseum/XD mon is exempt from the level window");

  /* The same four exemptions on the encounter side. */
  const struct { const char* what; int kind; } enc[] = {
    {"an event mon", 0}, {"an in-game trade", 1}, {"a Colosseum/XD mon", 2}, {"a hatched mon", 3},
  };
  for (unsigned i = 0; i < sizeof enc / sizeof enc[0]; i++) {
    fix_new(&x, SP_POOCHYENA, 30);
    em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 30);
    switch (enc[i].kind) {
      case 0: x.e.sub[3][11] = 0x80; break;
      case 1: em_set_metloc(&x.e, 0xFE); break;
      case 2: em_set_metgame(&x.e, 15); break;
      case 3: em_set_metlevel(&x.e, 0); break;
    }
    R = fix_check(&x);
    want_no_row(&R, "Met at L", enc[i].what);
  }

  /* THE TRI-STATE. A table that is not there must produce no verdict, ever: the
   * wrappers return PK_WILD_NO_DATA and the hook returns without a row. Origin 0
   * and 6..14 have no table by construction, which is the case a real build hits
   * when a save carries a corrupt origin byte. */
  g_checks += 3;
  if (pk2_line_wild_at(0, MAPSEC_R102, SP_POOCHYENA, 0, 0) != PK_WILD_NO_DATA ||
      pk2_line_wild_at(9, MAPSEC_R102, SP_POOCHYENA, 0, 0) != PK_WILD_NO_DATA ||
      pk2_line_wild_anywhere(9, SP_POOCHYENA) != PK_WILD_NO_DATA) {
    printf("  !! FAIL: an absent game table must answer PK_WILD_NO_DATA\n"); g_fail++;
  }
  for (uint8_t game = 6; game <= 14; game += 4) {
    fix_new(&x, SP_POOCHYENA, 30);
    em_set_metgame(&x.e, game); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 30);
    R = fix_check(&x);
    want_no_row(&R, "Met at L", "an unknown origin game yields no encounter verdict");
    want_no_row(&R, "Not found wild", "an unknown origin game yields no location verdict");
  }
}

/* ---- (F) the met location PokeDNA stamps on the mons it creates ------------
 *
 * gen3_build_mon used to write 255 = METLOC_FATEFUL_ENCOUNTER. Two things were wrong
 * with that. It is the marker the retail game puts on an event distribution
 * (data/scripts/gift_pichu.inc:33), so every Pokemon the tool made lied about where it
 * came from. And gen3_legality_hooks.c:195 and :300 exempt every met location >= 0xFD,
 * so the tool's output walked straight past the tool's own checker — part (E) proves
 * that exemption exists, and this part proves PokeDNA is no longer standing inside it.
 *
 * Every case below is asserted twice: once as gen3_build_mon leaves it, and once with
 * 255 put back. The second assertion is the load-bearing one — silence at 255 and a
 * verdict at the real stamp is the difference between "this fixture is clean" and "the
 * checker actually ran". */

/* A fixture EXACTLY as gen3_build_mon leaves it — deliberately no fix_new override. */
static void built(Fix* x, uint16_t species, uint8_t lvl, uint8_t metgame, uint16_t extra_move) {
  uint8_t base[80];
  gen3_build_mon(species, lvl, 0x1234ABCDu, 0x00010002u, "GUY", metgame, base);
  gen3_edit_load(base, false, &x->e);
  /* The met LOCATION — this part's whole subject — is left exactly as the builder wrote
   * it. The met LEVEL is pinned to the caught value because the builder now writes 0
   * (hatched) for any species with an egg route, and "was bred" legitimately exempts the
   * move and encounter hooks (gen3_legality2.c:409-415). That exemption is EARNED, not
   * the 0xFF lie this part exists to catch; without the pin, F3-F6 would go silent for
   * the right reason and stop testing the wrong one. The no-egg-route species — the
   * legendaries and Unown — still come out of the builder caught exactly like this.
   * Coverage of the hatched default lives in tests/host_legalbuild_test.c. */
  em_set_metlevel(&x->e, lvl);
  if (extra_move) em_set_move(&x->e, 1, extra_move);
}

/* ...and the same record with the old stamp back on it: what the checker used to see. */
static Pk2Report as_before(Fix* x, uint16_t species, uint8_t lvl, uint8_t metgame,
                           uint16_t extra_move) {
  built(x, species, lvl, metgame, extra_move);
  em_set_metloc(&x->e, METLOC_FATEFUL);
  return fix_check(x);
}

static void built_met_location(void) {
  Fix x;
  Pk2Report R;

  /* F1 — the byte itself follows the origin game's own region, and is never one of the
   * three non-places (0xFD special egg / 0xFE in-game trade / 0xFF fateful) that the
   * hooks exempt. The loop runs over every origin byte the record can hold, because a
   * default that fell through to 0 for an odd origin would be a silent regression. */
  const struct { uint8_t game; uint8_t want; const char* what; } stamp[] = {
    { 0, MAPSEC_R101, "origin 0 (defaults to Emerald) -> Route 101" },
    { 1, MAPSEC_R101, "Sapphire  -> Route 101" },
    { 2, MAPSEC_R101, "Ruby      -> Route 101" },
    { 3, MAPSEC_R101, "Emerald   -> Route 101" },
    { 4, MAPSEC_R1,   "FireRed   -> Route 1"   },
    { 5, MAPSEC_R1,   "LeafGreen -> Route 1"   },
  };
  for (unsigned i = 0; i < sizeof stamp / sizeof stamp[0]; i++) {
    built(&x, SP_POOCHYENA, 3, stamp[i].game, 0);
    fix_check(&x);
    g_checks++;
    if (x.m.metLocation != stamp[i].want)
      printf("  !! FAIL: %s, got 0x%02X\n", stamp[i].what, x.m.metLocation), g_fail++;
  }
  for (uint8_t game = 0; game <= 15; game++) {
    built(&x, SP_POOCHYENA, 3, game, 0);
    fix_check(&x);
    g_checks++;
    if (x.m.metLocation >= 0xFD) {
      printf("  !! FAIL: origin %u is stamped 0x%02X, a marker the hooks exempt\n",
             game, x.m.metLocation);
      g_fail++;
    }
  }

  /* Fixture assumptions, stated so a table regeneration that moved these rows fails
   * here instead of quietly hollowing out the assertions below. */
  uint8_t lo = 0, hi = 0;
  CHECK(pk2_line_wild_at(PK_ENC_EMERALD, MAPSEC_R101, SP_POOCHYENA, &lo, &hi) == PK_WILD_YES &&
        lo == 2 && hi == 3, "fixture: Emerald Route 101 has POOCHYENA L2-3");
  CHECK(pk2_line_wild_at(PK_ENC_FIRERED, MAPSEC_R1, SP_PIDGEY, &lo, &hi) == PK_WILD_YES &&
        lo == 2 && hi == 5, "fixture: FireRed Route 1 has PIDGEY L2-5");
  CHECK(pk2_line_wild_at(PK_ENC_EMERALD, MAPSEC_R101, SP_SKITTY, 0, 0) == PK_WILD_NO &&
        pk2_line_wild_anywhere(PK_ENC_EMERALD, SP_SKITTY) == PK_WILD_YES,
        "fixture: SKITTY is wild in Emerald but not on Route 101");
  CHECK(pk2_line_wild_at(PK_ENC_FIRERED, MAPSEC_R1, SP_CATERPIE, 0, 0) == PK_WILD_NO &&
        pk2_line_wild_anywhere(PK_ENC_FIRERED, SP_CATERPIE) == PK_WILD_YES,
        "fixture: CATERPIE is wild in FireRed but not on Route 1");

  /* F2 — a created mon whose story ADDS UP is still silent. The fix must not blanket-
   * flag everything the tool makes; a L3 POOCHYENA met at L3 on Route 101 is exactly
   * what that place produces. */
  built(&x, SP_POOCHYENA, 3, 3, 0);
  R = fix_check(&x);
  if (R.n) { printf("  !! FAIL: a coherent created mon raised %d row(s):\n", R.n); dump(&R); g_fail++; }
  g_checks++;
  CHECK(R.grade == PK2_LEGAL, "a coherent created mon still grades LEGAL");

  /* F3 — the level window, Hoenn. Route 101 tops out at L3, so a L30 build cannot have
   * been met there. This row can ONLY come from the encounter hook reading the stamp. */
  built(&x, SP_POOCHYENA, 30, 3, 0);
  R = fix_check(&x);
  want_like(&R, "Met at L30, wild there is L2-3", PK2_SUSPECT, PK2_CAT_MET,
            "F3 the encounter hook judges a created mon's met level");
  R = as_before(&x, SP_POOCHYENA, 30, 3, 0);
  want_no_row(&R, "Met at L", "F3 control: at the old stamp 255 the hook said nothing");

  /* F4 — the place, Hoenn. SKITTY is wild in Emerald but not on Route 101. */
  built(&x, SP_SKITTY, 5, 3, 0);
  R = fix_check(&x);
  want_like(&R, "Not found wild at its met location", PK2_SUSPECT, PK2_CAT_MET,
            "F4 the encounter hook judges a created mon's met place");
  R = as_before(&x, SP_SKITTY, 5, 3, 0);
  want_no_row(&R, "Not found wild", "F4 control: at the old stamp 255 the hook said nothing");

  /* F5 — the same two, for a Kanto origin. This also proves the stamp FOLLOWS the origin
   * game: these verdicts come from the FireRed table at Route 1, a mapsec that does not
   * even exist in the Hoenn games. */
  built(&x, SP_PIDGEY, 3, 4, 0);
  R = fix_check(&x);
  want_no_row(&R, "Met at L", "F5 a coherent Kanto build is silent");
  want_no_row(&R, "Not found wild", "F5 a coherent Kanto build is silent");
  built(&x, SP_PIDGEY, 30, 4, 0);
  R = fix_check(&x);
  want_like(&R, "Met at L30, wild there is L2-5", PK2_SUSPECT, PK2_CAT_MET,
            "F5 Kanto level window");
  R = as_before(&x, SP_PIDGEY, 30, 4, 0);
  want_no_row(&R, "Met at L", "F5 control: 255 muted the Kanto level window too");
  built(&x, SP_CATERPIE, 5, 4, 0);
  R = fix_check(&x);
  want_like(&R, "Not found wild at its met location", PK2_SUSPECT, PK2_CAT_MET,
            "F5 Kanto met place");
  R = as_before(&x, SP_CATERPIE, 5, 4, 0);
  want_no_row(&R, "Not found wild", "F5 control: 255 muted the Kanto place check too");

  /* F6 — the MOVES hook was muted by the same byte, and that is the defect that was
   * actually caught in the wild: a probe built with an impossible moveset came back
   * LEGAL. A L5 BULBASAUR cannot know SYNTHESIS (level-up only, L39 in every game
   * group) unless it was bred, traded or distributed — and a created mon is none of
   * those. INVALID, i.e. the whole mon grades ILLEGAL. */
  built(&x, SP_BULBASAUR, 5, 3, MV_SYNTHESIS);
  R = fix_check(&x);
  want_like(&R, "SYNTHESIS: needs L39", PK2_INVALID, PK2_CAT_MOVES,
            "F6 the moves hook judges a created mon's moveset");
  CHECK(R.grade == PK2_ILLEGAL, "F6 an impossible created moveset grades ILLEGAL");
  R = as_before(&x, SP_BULBASAUR, 5, 3, MV_SYNTHESIS);
  want_no_row(&R, "SYNTHESIS", "F6 control: at the old stamp 255 the moveset went unflagged");
  /* B560 A1: the old stamp 255 is met 0xFF, an event marker: no accusation, but grey. */
  CHECK(R.grade == PK2_CANNOT_TELL && R.n_suspect == 0 && R.n_invalid == 0,
        "F6 control: the old stamp graded that same mon CANNOT TELL, no accusation");
}


/* ---- (G) B560 A1: the verdict and the origin -------------------------------- */
static uint16_t species_named(const char* name) {
  for (uint16_t sp = 1; sp <= 411; sp++)
    if (pk_national_no(sp) && strcmp(pk_species_name(sp), name) == 0) return sp;
  return 0;
}
static int is_clean(const Pk2Report* R) { return R->n_suspect == 0 && R->n_invalid == 0; }

/* T1 summary: origins per save and the grade split. UNKNOWN is large until B2: that is a count, not a failure. */
static void t1_report(void) {
  printf("\n-- T1 (B560 A1): origin of every real Pokemon, per save (UNKNOWN stays large until B2) --\n");
  for (int i = 0; i < g_saves && i < T1_SAVES; i++) {
    printf("  %-14s", g_t1[i].name);
    for (int o = 0; o < 11; o++) if (g_t1[i].n[o]) printf(" %s=%d", k_org_name[o], g_t1[i].n[o]);
    printf("\n                 grades: LEGAL=%d QUESTIONABLE=%d ILLEGAL=%d CANNOT_TELL=%d\n",
           g_t1[i].grade[PK2_LEGAL], g_t1[i].grade[PK2_QUESTIONABLE], g_t1[i].grade[PK2_ILLEGAL],
           g_t1[i].grade[PK2_CANNOT_TELL]);
    if (g_t1[i].unk[0]) printf("                 UNKNOWN/NONE:%s\n", g_t1[i].unk);
  }
  printf("  SUSPECT/INVALID rows on the real set: %d (listed above as SUSPECTROW)\n", g_t1_susp);
  printf("  real Latias/Latios met at 0x49: %d clean, %d accused\n", g_real_latias_ok, g_real_latias_bad);
  printf("  real in-game trades matching a table PID: %d, TRADE %d, other %d; swap controls %d\n", g_trade_real, g_trade_ok, g_trade_bad, g_trade_ctl);
  CHECK(!pk_trades_have_data() || g_trade_ok == 4, "T9: the four real trades of the corpus are all TRADE");
  CHECK(g_real_latias_bad == 0, "T5 rows 7-8: a real Southern Island Latias/Latios is never accused");
}

static int srcs_of(uint16_t sp, uint16_t mv) { return pk2_line_sources(sp, mv); }

static void b560_a1(void) {
  Fix x;
  Pk2Report R;
  printf("-- T2 four words, in order --\n");
  fix_new(&x, SP_POOCHYENA, 3);                 /* Emerald Route 102, L3: wild there */
  R = fix_check(&x);
  CHECK(R.origin == PK2_ORG_WILD && is_clean(&R), "T2 Poochyena L3 R102: origin WILD, no odd row");
  CHECK(R.grade == PK2_LEGAL && pk2_grade_of(&R) == PK2_LEGAL, "T2 LEGAL needs a found origin and nothing odd");
  CHECK(strncmp(R.origin_text, "Wild, ", 6) == 0, "T2 the origin line names a wild place");
  printf("     origin line: \"%s\"\n", R.origin_text);
  want_origin_fits(R.origin_text, "origin line");

  x.e.sub[3][11] |= 0x80;                       /* + the event bit */
  R = fix_check(&x);
  CHECK(R.grade == PK2_CANNOT_TELL && R.origin == PK2_ORG_EVENT && is_clean(&R),
        "T2 event bit: CANNOT TELL, origin EVENT");
  want_origin_fits(R.origin_text, "event line");

  fix_new(&x, SP_POOCHYENA, 30);                /* + a level this place cannot give (L3-4) */
  R = fix_check(&x);
  CHECK(R.grade == PK2_QUESTIONABLE && R.origin == PK2_ORG_WILD,
        "T2 wrong level: QUESTIONABLE, and still known to be wild there");

  fix_new(&x, SP_POOCHYENA, 3);
  em_set_ev(&x.e, PK_HP, 255); em_set_ev(&x.e, PK_ATK, 255); em_set_ev(&x.e, PK_DEF, 1);   /* 511 */
  R = fix_check(&x);
  CHECK(R.grade == PK2_ILLEGAL, "T2 EV sum 511: ILLEGAL");

  CHECK(pk2_grade_rank(PK2_LEGAL) < pk2_grade_rank(PK2_CANNOT_TELL) &&
        pk2_grade_rank(PK2_CANNOT_TELL) < pk2_grade_rank(PK2_QUESTIONABLE) &&
        pk2_grade_rank(PK2_QUESTIONABLE) < pk2_grade_rank(PK2_ILLEGAL), "T2/T6 grade rank order");
  CHECK(strcmp(pk2_grade_name(PK2_CANNOT_TELL), "CANNOT TELL") == 0, "T2 the grey word");

  printf("-- T3 Colosseum and import are grey --\n");
  fix_new(&x, SP_POOCHYENA, 3); em_set_metgame(&x.e, 15);
  R = fix_check_ex(&x, PK2_RUN_PIDIV);
  CHECK(R.origin == PK2_ORG_GC && R.grade == PK2_CANNOT_TELL && is_clean(&R), "T3 origin 15: GC, CANNOT TELL");
  fix_new(&x, SP_BULBASAUR, 20); em_set_metloc(&x.e, 0xFE);
  R = fix_check(&x);
  CHECK(R.origin == PK2_ORG_MARKED_TRADE && R.grade == PK2_CANNOT_TELL && is_clean(&R),
        "T3 met 0xFE: MARKED_TRADE, CANNOT TELL");
  printf("     import line: \"%s\"\n", R.origin_text);
  want_origin_fits(R.origin_text, "import line");
  fix_new(&x, SP_BULBASAUR, 20); em_set_metlevel(&x.e, 0);
  R = fix_check(&x);
  CHECK(R.origin == PK2_ORG_HATCHED && R.grade == PK2_LEGAL && is_clean(&R), "hatched with a known line: HATCHED, LEGAL");

  printf("-- T5 known-real built records, RNG on --\n");
  {   /* row 1: FireRed roaming Raikou L50 on Route 1, IV word cut to its low 8 bits */
    uint32_t seed = 0x00BEEF01u, s = seed;
    uint16_t lo = lcrng(&s), hi = lcrng(&s), iv1 = lcrng(&s);
    uint32_t pid = (uint32_t)lo | ((uint32_t)hi << 16);
    uint8_t base[80];
    gen3_build_mon(243, 50, pid, 0x00010002u, "GUY", 4 /* FireRed */, base);
    Fix p; gen3_edit_load(base, false, &p.e);
    em_set_metloc(&p.e, MAPSEC_R1); em_set_metlevel(&p.e, 50);
    for (int i = 0; i < PK_NSTATS; i++) em_set_iv(&p.e, i, 0);
    em_set_iv(&p.e, PK_HP,  (uint8_t)(iv1 & 31));
    em_set_iv(&p.e, PK_ATK, (uint8_t)((iv1 >> 5) & 7));
    R = fix_check_ex(&p, PK2_RUN_PIDIV);
    CHECK(R.n_invalid == 0 && R.n_suspect == 0, "T5 row 1: FireRed roaming Raikou is not accused");
    if (R.n_suspect || R.n_invalid) dump(&R);
    want_like(&R, "PID/IV roamer match (weak evidence)", PK2_INFO, PK2_CAT_PID, "T5 row 1 beast retry");
    /* control: the same record in Emerald (not FRLG) gets no beast retry */
    em_set_metgame(&p.e, 3);
    R = fix_check_ex(&p, PK2_RUN_PIDIV);
    want_like(&R, "No PID/IV RNG method matches", PK2_SUSPECT, PK2_CAT_PID, "T5 row 1 control: no retry outside FRLG");
  }
  {   /* row 9: hatched Zigzagoon with Extreme Speed (an event egg move), and its control */
    uint16_t zz = species_named("ZIGZAGOON"), mt = species_named("MEWTWO");
    CHECK(zz != 0 && mt != 0, "species ids found by name");
    fix_new(&x, zz, 5); em_set_metlevel(&x.e, 0); em_set_move(&x.e, 1, 245);
    R = fix_check_ex(&x, PK2_RUN_PIDIV);
    want_like(&R, "may be an event egg move", PK2_INFO, PK2_CAT_MOVES, "T5 row 9");
    CHECK(is_clean(&R) && R.origin == PK2_ORG_EVENT_EGG && R.grade == PK2_CANNOT_TELL,
          "T5 row 9: hatched Zigzagoon + Extreme Speed: no accusation, EVENT_EGG, CANNOT TELL");
    if (!is_clean(&R)) dump(&R);
    want_fits(row_like(&R, "event egg move") ? row_like(&R, "event egg move")->text : "", "event egg row");
    /* control: a line that cannot breed keeps its SUSPECT */
    fix_new(&x, mt, 5); em_set_metlevel(&x.e, 0); em_set_move(&x.e, 1, 245);
    R = fix_check(&x);
    want_like(&R, "no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "T5 row 9 control: Mewtwo cannot breed");
    /* control: the same Zigzagoon caught (not hatched) keeps its SUSPECT too */
    fix_new(&x, zz, 5); em_set_move(&x.e, 1, 245);
    R = fix_check(&x);
    want_like(&R, "no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "T5 row 9 control: caught, not bred");
  }
  {   /* row 10: a gift met at 0xFF (or 0xFD) without the event bit, IVs unrelated to the PID */
    for (int k = 0; k < 2; k++) {
      fix_new(&x, SP_BULBASAUR, 5); em_set_metloc(&x.e, k ? 0xFD : 0xFF);
      for (int i = 0; i < PK_NSTATS; i++) em_set_iv(&x.e, i, 31);
      R = fix_check_ex(&x, PK2_RUN_PIDIV);
      CHECK(is_clean(&R), k ? "T5 row 10: gift met 0xFD, unrelated IVs: no accusation"
                            : "T5 row 10: gift met 0xFF, no event bit: no accusation");
      want_like(&R, "PID/IV not testable (event or gift)", PK2_INFO, PK2_CAT_PID, "row 10 says why");
      if (!k) CHECK(R.origin == PK2_ORG_EVENT && R.grade == PK2_CANNOT_TELL, "row 10: EVENT, CANNOT TELL");
    }
    want_fits("PID/IV not testable (event or gift)", "gift exemption row");
  }

  printf("-- encounter origins --\n");
  fix_new(&x, SP_POOCHYENA, 20); em_set_metloc(&x.e, MAPSEC_R105);   /* wild in Emerald, but not here */
  R = fix_check(&x);
  CHECK(R.origin != PK2_ORG_WILD, "a mon not wild at its place is not credited WILD");
  fix_new(&x, SP_KECLEON, 30); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R120); em_set_metlevel(&x.e, 30);
  R = fix_check(&x);
  CHECK(R.origin == PK2_ORG_PLACED && R.grade == PK2_LEGAL && is_clean(&R),
        "a script-placed species is PLACED since B2: green, not accused");
}

/* ---- (H) B560 B2: placed Pokemon and mass outbreaks ------------------------- */
static void b560_b2(void) {
  Fix x; Pk2Report R;
  printf("\n-- (H) B560 B2: placed Pokemon, outbreaks, the not-obtained-here rule --\n");
  /* outbreak rows: species, four moves, level, place; metGame 2 = Ruby, 3 = Emerald. Every move is
   * set, so a lookup that only reaches one move branch is caught. */
  static const struct { uint16_t sp; uint16_t mv[4]; uint8_t lv, place, game; const char* what; } ob[] = {
    {311, {145, 98, 0, 0},      3, 0x11, 2, "T5 row 2: Ruby SURSKIT L3 R102 outbreak"},
    {298, {106, 74, 267, 73}, 13, 0x20, 3, "T5 row 3: Emerald SEEDOT L13 outbreak, all four moves"},
    {311, {145, 98, 0, 0},     15, 0x1D, 3, "T5 row 4: Emerald SURSKIT L15 outbreak"},
    {315, {45, 33, 0, 0},      15, 0x1F, 2, "T5 row 5: Ruby SKITTY L15 outbreak"},
  };
  for (unsigned i = 0; i < sizeof ob / sizeof ob[0]; i++) {
    fix_new(&x, ob[i].sp, ob[i].lv);
    em_set_metgame(&x.e, ob[i].game); em_set_metloc(&x.e, ob[i].place); em_set_metlevel(&x.e, ob[i].lv);
    for (int k = 0; k < 4; k++) em_set_move(&x.e, k, ob[i].mv[k]);
    R = fix_check(&x);
    CHECK(is_clean(&R) && R.origin == PK2_ORG_WILD && strstr(R.origin_text, "Mass outbreak"), ob[i].what);
    want_no_row(&R, "needs L", "outbreak moves are not level-accused");
    want_no_row(&R, "no way to learn it", "outbreak moves are not source-accused");
    want_no_row(&R, "egg move", "outbreak moves are not egg-accused");
  }
  /* control: the same SKITTY with a move the outbreak does not give keeps the move rules */
  fix_new(&x, 315, 15); em_set_metgame(&x.e, 2); em_set_metloc(&x.e, 0x1F); em_set_metlevel(&x.e, 15);
  em_set_move(&x.e, 1, MV_POUND); em_set_move(&x.e, 2, 0); em_set_move(&x.e, 3, 0);
  R = fix_check(&x);
  want_like(&R, "POUND: no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "T5 row 5 control: a non-outbreak move is still judged");
  want_origin_fits("Mass outbreak, Route 102", "outbreak origin line");

  /* row 6: Kecleon at both places, Latias roamer, row 7: event Latias keeps PLACED, row 11: prize */
  const uint8_t kp[2] = {0x22, 0x23};
  for (int k = 0; k < 2; k++) {
    fix_new(&x, SP_KECLEON, 30); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, kp[k]); em_set_metlevel(&x.e, 30);
    R = fix_check(&x);
    CHECK(is_clean(&R) && R.origin == PK2_ORG_PLACED && R.grade == PK2_LEGAL && strstr(R.origin_text, "Special battle"),
          "T5 row 6: KECLEON L30 is PLACED at both places");
  }
  fix_new(&x, SP_LATIAS, 50); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0x49); em_set_metlevel(&x.e, 50);
  x.e.sub[3][11] = 0x80;
  R = fix_check(&x);
  CHECK(is_clean(&R) && R.origin == PK2_ORG_PLACED, "T5 row 7: Emerald LATIAS L50 with the event bit is PLACED, not EVENT");
  fix_new(&x, 147, 18); em_set_metgame(&x.e, 4); em_set_metloc(&x.e, 0x5E); em_set_metlevel(&x.e, 18);
  R = fix_check(&x);
  CHECK(is_clean(&R) && R.origin == PK2_ORG_PLACED && strstr(R.origin_text, "Gift"), "T5 row 11: FireRed DRATINI L18 prize is PLACED");

  /* T9: a species wild nowhere, with rows that do not fit, is doubted; and a level-window case */
  fix_new(&x, 406, 70); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 70);
  R = fix_check(&x);
  want_like(&R, "Not obtained here at this level", PK2_SUSPECT, PK2_CAT_MET, "T9: RAYQUAZA L70 met on Route 102");
  want_fits("Not obtained here at this level", "B2 row");
  fix_new(&x, 311, 5); em_set_metgame(&x.e, 2); em_set_metloc(&x.e, MAPSEC_R101); em_set_metlevel(&x.e, 5);
  em_set_move(&x.e, 1, 98);
  R = fix_check(&x);
  want_like(&R, "needs L7", PK2_INVALID, PK2_CAT_MOVES, "T9: Ruby SURSKIT QUICK ATTACK met on R101 (no outbreak there) is still judged");
}

/* ---- (I) B560 fix: real records the checker used to accuse ------------------ */
static void four_moves(Fix* x, uint16_t first) {
  em_set_move(&x->e, 0, first);
  for (int i = 1; i < 4; i++) em_set_move(&x->e, i, 0);
}
static void b560_fix(void) {
  Fix x; Pk2Report R;
  printf("\n-- (I) B560 fix: real Pokemon are not accused --\n");

  /* Shedinja keeps what Ninjask learned */
  fix_new(&x, 303, 30); four_moves(&x, 14);                  /* SWORDS DANCE */
  R = fix_check(&x);
  want_no_row(&R, "SWORDS DANCE", "Shedinja L30 with Swords Dance");
  fix_new(&x, 303, 30); four_moves(&x, MV_POUND);
  R = fix_check(&x);
  want_like(&R, "POUND: no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "control: Shedinja with Pound");
  fix_new(&x, 303, 20); four_moves(&x, 97);                  /* AGILITY */
  R = fix_check(&x);
  want_like(&R, "needs L38", PK2_INVALID, PK2_CAT_MOVES, "control: Shedinja L20 with Agility");

  /* the three moves only an XD tutor teaches: a wild FireRed Pidgey grown into Pidgeot */
  static const uint16_t xd[3] = {143 /* SKY ATTACK */, 120 /* SELFDESTRUCT */, 171 /* NIGHTMARE */};
  for (int i = 0; i < 4; i++) {
    uint16_t mv = i < 3 ? xd[i] : MV_POUND;
    fix_new(&x, 18, 40); em_set_metgame(&x.e, 4); em_set_metloc(&x.e, MAPSEC_R1); em_set_metlevel(&x.e, 3);
    four_moves(&x, mv);
    R = fix_check(&x);
    if (i > 0) {   /* the XD tutors give a Pidgeot Sky Attack only */
      want_like(&R, "no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "control: FireRed Pidgeot with a move no tutor gives it");
    } else if (!srcs_of(18, mv)) {
      want_like(&R, "only taught in XD", PK2_INFO, PK2_CAT_MOVES, "FireRed Pidgeot with an XD tutor move");
      CHECK(R.n == 1 && R.grade == PK2_CANNOT_TELL, "XD tutor move: one info row, CANNOT TELL");
      if (R.n != 1) dump(&R);
    }
  }
  /* the XD tutor also explains a move the GBA games give only later, or only to a hatchling */
  static const uint16_t early[3][3] = {{146, 50, 143}, {76, 20, 120}, {22, 30, 143}};
  for (int i = 0; i < 3; i++) {
    fix_new(&x, early[i][0], (uint8_t)early[i][1]); em_set_metgame(&x.e, 4); em_set_metlevel(&x.e, 3);
    four_moves(&x, early[i][2]);
    R = fix_check(&x);
    want_like(&R, "only taught in XD", PK2_INFO, PK2_CAT_MOVES, "Moltres / Golem / Fearow with an XD tutor move");
    want_no_row(&R, "needs L", "Moltres / Golem / Fearow with an XD tutor move");
    want_no_row(&R, "was not bred", "Moltres / Golem / Fearow with an XD tutor move");
  }
  fix_new(&x, 129, 20); em_set_metgame(&x.e, 4); em_set_metlevel(&x.e, 3); four_moves(&x, 143);
  R = fix_check(&x);
  want_like(&R, "no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "control: Magikarp with Sky Attack");

  /* only Ninjask's level-up moves reach Shedinja */
  fix_new(&x, 303, 30); four_moves(&x, 129);                 /* SWIFT, a Ninjask tutor move */
  R = fix_check(&x);
  want_like(&R, "SWIFT: no way to learn it", PK2_SUSPECT, PK2_CAT_MOVES, "control: Shedinja with Swift");
  fix_new(&x, 303, 24); four_moves(&x, 14);                  /* SWORDS DANCE, Ninjask L25 */
  R = fix_check(&x);
  want_like(&R, "needs L25", PK2_INVALID, PK2_CAT_MOVES, "control: Shedinja L24 with Swords Dance");

  /* New Mauville's Voltorb: placed, but the game never sets its event bit */
  fix_new(&x, 100, 25); em_set_metgame(&x.e, 1); em_set_metloc(&x.e, 0x3E); em_set_metlevel(&x.e, 25);
  R = fix_check(&x);
  CHECK(R.grade == PK2_LEGAL, "New Mauville Voltorb: LEGAL");
  if (R.grade != PK2_LEGAL) dump(&R);
  x.e.sub[3][11] |= 0x80;
  R = fix_check(&x);
  CHECK(R.grade == PK2_CANNOT_TELL, "the same with the event bit: CANNOT TELL");
  if (R.grade != PK2_CANNOT_TELL) dump(&R);

  CHECK(!srcs_of(18, 143) && !srcs_of(18, 120), "fixture: no GBA source teaches Pidgeot Sky Attack or Selfdestruct");

  /* Channel Jirachi: met level 0 at 0xFF, no event bit */
  fix_new(&x, 409, 5); em_set_metgame(&x.e, 2); em_set_metloc(&x.e, METLOC_FATEFUL); em_set_metlevel(&x.e, 0);
  R = fix_check(&x);
  want_no_row(&R, "cannot breed", "Ruby Jirachi met level 0 at 0xFF");
  CHECK(R.grade == PK2_CANNOT_TELL, "Ruby Jirachi met 0xFF: CANNOT TELL");
  if (R.grade != PK2_CANNOT_TELL) dump(&R);
  fix_new(&x, 132, 5); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 0); four_moves(&x, 144);
  R = fix_check(&x);
  want_like(&R, "Hatched, but it cannot breed.", PK2_SUSPECT, PK2_CAT_EGG, "control: a hatched Ditto");

  /* the event bit alone also marks a gift at level 0 */
  fix_new(&x, 409, 5); em_set_metgame(&x.e, 2); em_set_metloc(&x.e, MAPSEC_R102); em_set_metlevel(&x.e, 0);
  x.e.sub[3][11] = 0x80;                                     /* ribbons bit 31 = the event bit */
  R = fix_check(&x);
  want_no_row(&R, "cannot breed", "Jirachi with the event bit, met level 0 on a route");

  /* Mew at the fateful place without the event bit */
  fix_new(&x, 151, 30); em_set_metloc(&x.e, METLOC_FATEFUL);
  R = fix_check(&x);
  CHECK(R.grade == PK2_CANNOT_TELL, "Mew met 0xFF without the event bit: CANNOT TELL");
  if (R.grade != PK2_CANNOT_TELL) dump(&R);
  fix_new(&x, 151, 30); em_set_metloc(&x.e, MAPSEC_R102);
  R = fix_check(&x);
  want_like(&R, "Mew/Deoxys lacks the event flag", PK2_SUSPECT, PK2_CAT_FLAGS, "control: Mew on a route without it");

  /* Kecleon on Route 119 at a level the grass does not give: it has a script row */
  fix_new(&x, SP_KECLEON, 27); em_set_metgame(&x.e, 3); em_set_metloc(&x.e, 0x22); em_set_metlevel(&x.e, 27);
  four_moves(&x, 39);                                        /* TAIL WHIP */
  R = fix_check(&x);
  want_no_row(&R, "Met at L", "Emerald Kecleon met L27 on Route 119");
  CHECK(R.grade == PK2_CANNOT_TELL, "Emerald Kecleon met L27 on Route 119: CANNOT TELL");
  if (R.grade != PK2_CANNOT_TELL) dump(&R);
}

/* ---- (A) the pre-evolution table ------------------------------------------- */
static void preevo_table(void) {
  int links = 0;
  uint16_t prev = 0;
  for (uint16_t sp = 1; sp <= 411; sp++) {
    uint16_t pre = pk2_preevo(sp);
    if (!pre) continue;
    links++;
    g_checks++;
    if (pre > 411 || pre == sp || pk_national_no(pre) == 0) {
      printf("  !! FAIL: bad pre-evolution link %u -> %u\n", sp, pre); g_fail++;
    }
    /* Walking up must terminate (a cycle would hang the chain walk on hardware) AND
     * must fit the module's CHAIN_MAX of 4 — a chain the walk truncates would lose
     * an ancestor's earlier learn level, which is exactly how a false INVALID is
     * born. Longest real Gen-3 line is 3 (Azurill/Marill/Azumarill). */
    uint16_t cur = pre;
    int depth = 1;
    for (int guard = 0; guard < 8 && cur; guard++) { cur = pk2_preevo(cur); if (cur) depth++; }
    if (cur) { printf("  !! FAIL: pre-evolution chain from %u does not terminate\n", sp); g_fail++; }
    if (depth + 1 > 4) {
      printf("  !! FAIL: %s has a chain of %d, deeper than CHAIN_MAX\n", pk_species_name(sp), depth + 1);
      g_fail++;
    }
    prev = sp;
  }
  (void)prev;
  CHECK(links == 184, "the pre-evolution table has all 184 Gen-3 links");

  /* Spot-checks by NAME, so a transposed id cannot hide. The last three are the
   * cases a naive parse gets wrong: one pre-evolution with two evolutions, a baby
   * form introduced in Gen 2, and an evolution that is not adjacent by id. */
  const struct { uint16_t evo; const char* evo_name; const char* pre_name; } want[] = {
    {  3, "VENUSAUR",   "IVYSAUR"   },
    {  6, "CHARIZARD",  "CHARMELEON"},
    { 26, "RAICHU",     "PIKACHU"   },
    { 25, "PIKACHU",    "PICHU"     },
    {303, "SHEDINJA",   "NINCADA"   },
    {302, "NINJASK",    "NINCADA"   },
    {169, "CROBAT",     "GOLBAT"    },
    {184, "AZUMARILL",  "MARILL"    },
    {183, "MARILL",     "AZURILL"   },
    {242, "BLISSEY",    "CHANSEY"   },
    {202, "WOBBUFFET",  "WYNAUT"    },
    {287, "MIGHTYENA",  "POOCHYENA" },
  };
  for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) {
    g_checks++;
    uint16_t pre = pk2_preevo(want[i].evo);
    if (strcmp(pk_species_name(want[i].evo), want[i].evo_name) ||
        strcmp(pk_species_name(pre), want[i].pre_name)) {
      printf("  !! FAIL: %s(%u) <- %s, wanted %s <- %s\n", pk_species_name(want[i].evo),
             want[i].evo, pk_species_name(pre), want[i].evo_name, want[i].pre_name);
      g_fail++;
    }
  }
  CHECK(pk2_preevo(SP_BULBASAUR) == 0, "a base form has no pre-evolution");
  CHECK(pk2_preevo(0) == 0 && pk2_preevo(9999) == 0, "out-of-range species are safe");
}

/* ---- (B) every message the hooks can build --------------------------------- */
static void text_fits(void) {
  /* The widest move name in the table decides the worst case for all three move
   * rows, and the widest level pair ("needs L100, mon is L100") the rest. */
  uint16_t widest = 1;
  for (uint16_t mv = 1; mv <= 354; mv++)
    if (pwidth(pk_move_name(mv)) > pwidth(pk_move_name(widest))) widest = mv;
  printf("  widest move name: \"%s\" (%d px)\n", pk_move_name(widest), pwidth(pk_move_name(widest)));

  char t[PK2_TEXT_LEN * 2];
  snprintf(t, sizeof t, "%s: no way to learn it", pk_move_name(widest));       want_fits(t, "C3/4/5 row");
  snprintf(t, sizeof t, "%s: needs L100, mon is L100", pk_move_name(widest));  want_fits(t, "C2 row");
  snprintf(t, sizeof t, "%s: egg move, was not bred", pk_move_name(widest));   want_fits(t, "C5 row");
  snprintf(t, sizeof t, "%s: may be an event egg move", pk_move_name(widest)); want_fits(t, "A1 event egg row");
  snprintf(t, sizeof t, "%s: known from event eggs", pk_move_name(widest)); want_fits(t, "B577 T11 event egg row");
  want_fits("PID/IV not testable (event or gift)", "A1 gift exemption row");
  {   /* origin lines are shown over 232 px; the buffer holds 39 chars: the longest wild place must fit both */
    int worst = 0;
    for (int loc = 0; loc < 256; loc++) {
      const char* nmx = pk_location_name((uint16_t)loc);
      if (!nmx || !nmx[0]) continue;
      snprintf(t, sizeof t, "Wild, %s", nmx);
      int w = pwidth(t);
      if (w > worst) worst = w;
      g_checks++;
      if ((int)strlen(t) >= PK2_ORIGIN_TEXT_LEN || w > 232) {
        printf("  !! FAIL: origin line \"%s\" is %d chars / %d px (max %d / 232)\n", t, (int)strlen(t), w, PK2_ORIGIN_TEXT_LEN - 1);
        g_fail++;
      }
    }
    printf("  widest \"Wild, <place>\" origin line: %d px\n", worst);
  }
  want_origin_fits("PokeDNA does not know this origin", "UNKNOWN line");
  want_origin_fits("From Colosseum or XD: not checked", "GC line");
  want_origin_fits("Event Pokemon: not checked", "EVENT line");
  want_origin_fits("May be from an event egg", "EVENT_EGG line");
  want_origin_fits("Hatched from an egg", "HATCHED line");
  want_fits("Met at L100, wild there is L100-100", "E2 level row");
  want_fits("Not found wild at its met location", "E2 place row");
  want_fits("No PID/IV RNG method matches", "PIDIV mismatch row");
  want_fits("PID/IV roamer match (weak evidence)", "PIDIV roamer row");
  for (uint8_t i = 0; i < PK_PIDIV_NMETHOD; i++) {
    snprintf(t, sizeof t, "%s, seed 0xFFFFFFFF", pk_pidiv_method_name(i));
    want_fits(t, "PIDIV match row");
  }
  for (uint8_t i = 0; i <= PK_PIDIV_EX_TRADE; i++) {
    snprintf(t, sizeof t, "PID/IV not testable (%s)", pk_pidiv_exempt_name(i));
    want_fits(t, "PIDIV exemption row");
  }
}

int main(int argc, char** argv) {
  printf("== legality V2 hooks ==\n");
  printf("  learnsets2: %s (exact RS=0x%02X E=0x%02X FRLG=0x%02X)   moves hook %s\n",
         lg2_have_data() ? "generated" : "ABSENT", lg2_exact_sources(PK_RS),
         lg2_exact_sources(PK_EMERALD), lg2_exact_sources(PK_FRLG),
         pk2_moves_data_ok() ? "armed" : "DISARMED");
  printf("  encounters: %s (S %d / R %d / E %d / FR %d / LG %d rows)   encounter hook %s\n",
         pk_wild_have_data() ? "generated" : "ABSENT",
         pk_wild_count(PK_ENC_SAPPHIRE), pk_wild_count(PK_ENC_RUBY), pk_wild_count(PK_ENC_EMERALD),
         pk_wild_count(PK_ENC_FIRERED), pk_wild_count(PK_ENC_LEAFGREEN),
         pk2_encounter_data_ok() ? "armed" : "DISARMED");
  if (!pk2_moves_data_ok() || !pk2_encounter_data_ok()) {
    printf("\n  !! the generated tables are missing — run tools/gen_learnsets2.py and\n"
           "     tools/gen_encounters.py --from-rom. Refusing to pretend this test ran.\n");
    return 1;
  }

  printf("\n-- (A) pre-evolution table --\n");
  preevo_table();

  printf("\n-- (B) every hook message fits a %d px row --\n", ROW_BUDGET);
  text_fits();

  printf("\n-- (C) golden gate: the hooked catalogue over the real saves --\n");
  if (argc > 1) for (int i = 1; i < argc; i++) run_save(argv[i]);
  else run_save("tests/fixtures/POKEMON_EMER_BPEE00.sav");

  printf("  %d mons from %d save(s); %d excluded (garbage slots + editor-built mons)\n",
         g_tested, g_saves, g_excluded);
  printf("  coverage: %d evolved, %d matched a wild row, %d bred, %d reached the PIDIV hook\n",
         g_cov_evolved, g_cov_wildmatch, g_cov_bred, g_cov_pidiv_ran);
  CHECK(g_tested > 0, "the corpus produced mons to check");
  CHECK(g_cov_evolved > 0, "the corpus exercises the pre-evolution chain");
  CHECK(g_cov_wildmatch > 0, "the corpus exercises the wild-encounter match");
  CHECK(g_cov_pidiv_ran > 0, "the corpus reaches the PIDIV hook");
  CHECK(g_invalid == 0, "NO hook calls a real Pokemon INVALID");

  printf("\n-- P5 calibration: what the hooks say about %d real Pokemon --\n", g_tested);
  printf("   %-38s %8s %8s %8s\n", "check", "INVALID", "suspect", "info");
  for (int c = 0; c < CK_OTHER; c++)
    printf("   %-38s %8d %8d %8d\n", ck_name[c],
           g_ck[c].n[PK2_INVALID], g_ck[c].n[PK2_SUSPECT], g_ck[c].n[PK2_INFO]);
  printf("   %-38s %8d %8d %8d\n", "(rows from the core, not the hooks)",
         g_ck[CK_OTHER].n[PK2_INVALID], g_ck[CK_OTHER].n[PK2_SUSPECT], g_ck[CK_OTHER].n[PK2_INFO]);
  printf("\n   examples (up to 3 per check):\n");
  for (int c = 0; c < CK_OTHER; c++)
    for (int i = 0; i < g_ck[c].nex; i++)
      printf("     %-14.14s %s\n", ck_name[c], g_ck[c].ex[i]);

  t1_report();

  printf("\n-- (G) B560 A1: verdict and origin --\n");
  b560_a1();
  b560_b2();
  b560_fix();

  printf("\n-- (D) negative tests --\n");
  negatives();
  printf("\n-- (E) exemptions and the tri-state --\n");
  exemptions();
  printf("\n-- (F) the checker judges PokeDNA's own creations --\n");
  built_met_location();

  printf("\n%s: %d checks, %d failure(s)\n", g_fail ? "FAIL" : "OK", g_checks, g_fail);
  return g_fail ? 1 : 0;
}

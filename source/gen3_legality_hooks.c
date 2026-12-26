#include "gen3_legality_hooks.h"
#include "learnsets2.h"
#include "encounters.h"
#include "statics.h"
#include "evolutions.h"
#include "gen3_pidiv.h"
#include "data_tables.h"
#include "ingame_trades.h"
#include "gift_check.h"

/* Legality V2 hooks — see gen3_legality_hooks.h for the contract and the severity
 * policy. Decomp citations are to the checkouts under `daycare map/pokeemerald`
 * and `reference/pokeemerald_data` (line numbers as of 2026-08-09).
 * The XD tutor lists come from PKHeX; see k_xd_selfdestruct.
 *
 * Reading order: the pre-evolution chain, then the two small pure helpers each hook
 * needs, then the three hooks (moves / encounter / PIDIV) in check-catalogue order.
 */

/* Internal species ids that get their own rule. NOT National Dex numbers: the
 * Hoenn-ordered internal index is what a record stores (gen3_mon.h:20). */
#define SP_NINJASK 302
#define SP_SHEDINJA 303
#define MV_SELFDESTRUCT 120
#define MV_SKY_ATTACK 143
#define MV_NIGHTMARE 171
#define SP_WOBBUFFET 202  /* laid as itself without a Lax Incense: no evolution floor when bred   */
#define SP_SMEARGLE  235   /* Sketch copies ANY move — no move check can apply     */
#define SP_LATIAS    407   /* the two RSE roamers, whose IVs are truncated in the  */
#define SP_LATIOS    408   /* save by the roamer glitch (gen3_pidiv.h:122-132)     */
#define SP_RAIKOU    243   /* FRLG roaming beasts: Raikou, Entei (244), Suicune    */
#define SP_SUICUNE   245
#define G3_MAX_MOVE  354   /* MOVES_COUNT-1; the core already flags anything above */

/* The three met-location values that are not places (gen3_legality2.c:220-222). */
#define MET_SPECIAL_EGG   0xFD
#define MET_INGAME_TRADE  0xFE
#define TRADE_LANG_EN     2   /* LANGUAGE_ENGLISH, include/constants/global.h */
#define TRADE_BALL_POKE   4   /* ITEM_POKE_BALL */
#define MET_FATEFUL       0xFF

#define CHAIN_MAX  4       /* longest Gen-3 line is 3 (Azurill/Marill/Azumarill);
                            * 4 gives the walk a termination guard with slack     */

/* ---- pre-evolution table ---------------------------------------------------
 * {evolved species, its immediate pre-evolution}, ascending by the first field so
 * the lookup is a binary search. Read out of the decomps' evolution.h — the same
 * file, and the same parse, tools/gen_legality.py:153-172 already uses to build the
 * shipped learnset bitset; every one of the 184 links is a plain numeric fact.
 *
 * Cross-checked in tests/host_legality_hooks_test.c against the species names in
 * data_tables.c (so a mistyped id shows up as "SHEDINJA <- PIKACHU" rather than
 * silently widening a legality check). */
typedef struct { uint16_t evo, pre; } Pk2Evo;

static const Pk2Evo s_preevo[184] = {
  {  2,  1}, {  3,  2}, {  5,  4}, {  6,  5}, {  8,  7}, {  9,  8},
  { 11, 10}, { 12, 11}, { 14, 13}, { 15, 14}, { 17, 16}, { 18, 17},
  { 20, 19}, { 22, 21}, { 24, 23}, { 25,172}, { 26, 25}, { 28, 27},
  { 30, 29}, { 31, 30}, { 33, 32}, { 34, 33}, { 35,173}, { 36, 35},
  { 38, 37}, { 39,174}, { 40, 39}, { 42, 41}, { 44, 43}, { 45, 44},
  { 47, 46}, { 49, 48}, { 51, 50}, { 53, 52}, { 55, 54}, { 57, 56},
  { 59, 58}, { 61, 60}, { 62, 61}, { 64, 63}, { 65, 64}, { 67, 66},
  { 68, 67}, { 70, 69}, { 71, 70}, { 73, 72}, { 75, 74}, { 76, 75},
  { 78, 77}, { 80, 79}, { 82, 81}, { 85, 84}, { 87, 86}, { 89, 88},
  { 91, 90}, { 93, 92}, { 94, 93}, { 97, 96}, { 99, 98}, {101,100},
  {103,102}, {105,104}, {106,236}, {107,236}, {110,109}, {112,111},
  {117,116}, {119,118}, {121,120}, {124,238}, {125,239}, {126,240},
  {130,129}, {134,133}, {135,133}, {136,133}, {139,138}, {141,140},
  {148,147}, {149,148}, {153,152}, {154,153}, {156,155}, {157,156},
  {159,158}, {160,159}, {162,161}, {164,163}, {166,165}, {168,167},
  {169, 42}, {171,170}, {176,175}, {178,177}, {180,179}, {181,180},
  {182, 44}, {183,350}, {184,183}, {186, 61}, {188,187}, {189,188},
  {192,191}, {195,194}, {196,133}, {197,133}, {199, 79}, {202,360},
  {205,204}, {208, 95}, {210,209}, {212,123}, {217,216}, {219,218},
  {221,220}, {224,223}, {229,228}, {230,117}, {232,231}, {233,137},
  {237,236}, {242,113}, {247,246}, {248,247}, {278,277}, {279,278},
  {281,280}, {282,281}, {284,283}, {285,284}, {287,286}, {289,288},
  {291,290}, {292,291}, {293,290}, {294,293}, {296,295}, {297,296},
  {299,298}, {300,299}, {302,301}, {303,301}, {305,304}, {307,306},
  {310,309}, {312,311}, {314,313}, {316,315}, {319,318}, {324,323},
  {327,326}, {329,328}, {331,330}, {333,332}, {334,333}, {336,335},
  {338,337}, {340,339}, {342,341}, {343,342}, {345,344}, {347,346},
  {352,351}, {357,356}, {359,358}, {362,361}, {365,364}, {366,365},
  {368,367}, {371,370}, {372,371}, {374,373}, {375,373}, {378,377},
  {383,382}, {384,383}, {389,388}, {391,390}, {393,392}, {394,393},
  {396,395}, {397,396}, {399,398}, {400,399},
};

uint16_t pk2_preevo(uint16_t species) {
  int lo = 0, hi = (int)(sizeof s_preevo / sizeof s_preevo[0]);
  while (lo < hi) {
    int mid = (lo + hi) >> 1;
    if (s_preevo[mid].evo < species) lo = mid + 1;
    else hi = mid;
  }
  if (lo < (int)(sizeof s_preevo / sizeof s_preevo[0]) && s_preevo[lo].evo == species)
    return s_preevo[lo].pre;
  return 0;
}

/* Fill `out` with the species and every pre-evolution; returns how many. The guard
 * is not paranoia about the table (it is acyclic) but about a caller passing a
 * species id the table does not know. */
static int line_of(uint16_t species, uint16_t out[CHAIN_MAX]) {
  int n = 0;
  uint16_t cur = species;
  while (cur && n < CHAIN_MAX) {
    out[n++] = cur;
    cur = pk2_preevo(cur);
  }
  return n;
}

/* The outbreak row a Pokemon was met in (any member of its line), or NULL. */
static const PkOutbreak* line_outbreak(const PkMon* m, const uint16_t* line, int n) {
  for (int i = 0; i < n; i++) {
    const PkOutbreak* o = pk_outbreak_match(line[i], m->metLevel, m->metLocation);
    if (o) return o;
  }
  return 0;
}

/* ---- tiny text builder ----------------------------------------------------
 * The rows want the move name and the level in them ("SOLAR BEAM: needs L46" tells
 * the player what to fix; "Move learned too early" does not). snprintf is not an
 * option: newlib's printf family allocates its buffer on the heap, and this code
 * runs on a build with ~1.5 KiB of EWRAM left. These three append to a fixed buffer
 * and simply stop at the end — the row is truncated on screen, never overrun. */
typedef struct { char* p; int cap, n; } Fmt;

static void fmt_init(Fmt* f, char* buf, int cap) { f->p = buf; f->cap = cap; f->n = 0; buf[0] = 0; }
static void fmt_s(Fmt* f, const char* s) {
  while (*s && f->n < f->cap - 1) f->p[f->n++] = *s++;
  f->p[f->n] = 0;
}
static void fmt_u(Fmt* f, uint32_t v) {
  char t[12];
  int k = 0;
  do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < (int)sizeof t);
  while (k && f->n < f->cap - 1) f->p[f->n++] = t[--k];
  f->p[f->n] = 0;
}
static void fmt_hex32(Fmt* f, uint32_t v) {
  static const char hx[] = "0123456789ABCDEF";
  fmt_s(f, "0x");
  for (int sh = 28; sh >= 0; sh -= 4)
    if (f->n < f->cap - 1) { f->p[f->n++] = hx[(v >> sh) & 0xF]; f->p[f->n] = 0; }
}

/* ================================ MOVES =====================================
 * docs/research-legality-v2.md §3 C2-C5. */

bool pk2_moves_data_ok(void) {
  if (!lg2_have_data()) return false;
  /* Every one of the four source families must be backed by REAL data in at least
   * one game group. If, say, no egg-move table had been generated, an egg move
   * would look sourceless and C3/C4/C5 would invent a SUSPECT out of a build step
   * somebody skipped. (learnsets2.h:101-110 — RS's TM/tutor rows are approximated
   * from E+FRLG, which only ever over-accepts, so those still count as backed.) */
  uint8_t any = (uint8_t)(lg2_exact_sources(PK_RS) | lg2_exact_sources(PK_EMERALD) |
                          lg2_exact_sources(PK_FRLG));
  return (any & LG2_SRC_ALL) == LG2_SRC_ALL;
}

/* Shedinja appears as a copy of the Pokemon that just became Ninjask, so it keeps Ninjask's moves. */
static int move_line_of(uint16_t species, uint16_t* line) {
  int n = line_of(species, line);
  if (species == SP_SHEDINJA && n < CHAIN_MAX) line[n++] = SP_NINJASK;
  return n;
}

int pk2_line_min_levelup(uint16_t species, uint16_t move) {
  uint16_t line[CHAIN_MAX];
  int n = move_line_of(species, line), best = -1;
  for (int i = 0; i < n; i++)
    for (int g = 0; g < 3; g++) {
      int L = lg2_min_levelup_level((PkGame)g, line[i], move);
      if (L >= 0 && (best < 0 || L < best)) best = L;
    }
  return best;
}

uint8_t pk2_line_sources(uint16_t species, uint16_t move) {
  uint16_t line[CHAIN_MAX];
  int n = move_line_of(species, line);
  uint8_t srcs = 0;
  for (int i = 0; i < n; i++)
    for (int g = 0; g < 3; g++) {
      /* level 0 = "ignore the level window" (learnsets2.h:73-75): C2 wants the
       * level as a number, not as a source bit that has already been judged. */
      uint8_t got = (uint8_t)lg2_move_sources((PkGame)g, line[i], move, 0, 0);
      /* Shedinja splits off in the evolution scene: only Ninjask's level-up moves get across. */
      if (species == SP_SHEDINJA && line[i] == SP_NINJASK) got &= LG2_SRC_LEVELUP;
      srcs |= got;
    }
  return srcs;
}

/* National Dex numbers of the species each Pokemon XD tutor move can be taught to, 0-terminated.
 * Source: PKHeX (https://github.com/kwsch/PKHeX), Copyright Kaphotics, GPL-3.0-or-later:
 * PKHeX.Core/Legality/LearnSource/Sources/LearnSource3RS.cs, the three SpecialTutors_XD lists, as
 * at commit 64cacb530903be80f5048c866e042cd58bc814ba. Modified 2026-12-22: reformatted as C arrays.
 * Numbers only; no PKHeX program code. They agree with PokeAPI (data/v2/csv/pokemon_moves.csv at
 * commit acf7a9d3a061c6865648e8dc6ce970ae664962fc) and with Smogon's Third Generation Move Tutor
 * List. NOT checked against the game. */
static const uint16_t k_xd_selfdestruct[] = { 74,75,76,88,89,90,91,92,93,94,95,100,101,102,103,109,110,143,150,151,185,204,205,208,211,218,219,222,273,274,275,299,316,317,320,321,323,324,337,338,343,344,362,375,376,377,378,379, 0 };
static const uint16_t k_xd_sky_attack[] = { 16,17,18,21,22,84,85,142,144,145,146,151,163,164,176,177,178,198,225,227,250,276,277,278,279,333,334, 0 };
static const uint16_t k_xd_nightmare[] = { 12,35,36,39,40,52,53,63,64,65,79,80,92,93,94,96,97,102,103,108,121,122,124,131,137,150,151,163,164,173,174,177,178,190,196,197,198,199,200,203,206,215,228,229,233,234,238,248,249,250,251,280,281,282,284,292,302,315,316,317,327,353,354,355,356,358,359,385,386, 0 };

bool pk2_xd_tutor(uint16_t species, uint16_t move) {
  const uint16_t* list = move == MV_SELFDESTRUCT ? k_xd_selfdestruct
                       : move == MV_SKY_ATTACK   ? k_xd_sky_attack
                       : move == MV_NIGHTMARE    ? k_xd_nightmare : 0;
  if (!list) return false;
  uint16_t line[CHAIN_MAX];
  int n = line_of(species, line);
  for (; *list; list++)
    for (int i = 0; i < n; i++)
      if (pk_national_no(line[i]) == *list) return true;
  return false;
}

void pk2_hook_moves(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (!m || !f || !R) return;
  if (!pk2_moves_data_ok()) { R->hooks_absent |= PK2_HOOK_MOVES; return; }

  /* Whole-mon exemptions, cheapest first.
   *  - Smeargle SKETCHES any move in the game, so no move it holds is evidence of
   *    anything (its own learnset is Sketch and nothing else).
   *  - Colosseum/XD build movesets with their own code (Shadow moves, purification
   *    rewards), which no GBA learnset models. */
  if (m->species == SP_SMEARGLE || f->is_gc) return;

  /* THE breeding exemption, and the reason C2 is safe to call INVALID at all.
   * A hatched Pokemon can legitimately know a level-up move far above its level:
   * BuildEggMoveset gives the baby any move BOTH parents know that appears
   * ANYWHERE in the baby's level-up learnset — GetLevelUpMovesBySpecies returns the
   * whole list with the levels stripped (src/daycare.c:651,704-717 and
   * src/pokemon.c:6328-6336). So the level window simply does not apply to anything
   * that came out of an egg. metLevel == 0 is how the save records that. */
  bool bred = f->is_egg || f->is_hatched;
  /* Movesets that no learnset table describes. The ribbon bit is the usual event
   * marker, but it is NOT reliable on its own: real distributions that reached
   * players WITHOUT it are documented (the FRLG disobeying-Mew reports, research doc
   * §11). The met location is the second, independent marker — the game stamps
   * METLOC_FATEFUL_ENCOUNTER 0xFF on event mons (data/scripts/gift_pichu.inc:33,
   * displayed as "fateful encounter", src/pokemon_summary_screen.c:3149),
   * METLOC_IN_GAME_TRADE 0xFE on NPC trades whose moves come from a fixed template
   * (src/trade.c:4570) and METLOC_SPECIAL_EGG 0xFD on the gift eggs. None of the
   * three is an ordinary encounter, and judging one by ordinary rules is how a real
   * event Pokemon gets called illegal — the one mistake this checker must not make. */
  bool templated = f->fateful || m->metLocation >= MET_SPECIAL_EGG;

  /* B560 B2: a mon met in a mass outbreak holds the outbreak row's moves, whatever its level or
   * learnset. Looked up ONCE; a move in that row skips all three branches below. */
  const PkOutbreak* ob = 0;
  if (m->metGame >= 1 && m->metGame <= 3 && m->metLevel > 0 && m->metLocation < MET_SPECIAL_EGG) {
    uint16_t oline[CHAIN_MAX];
    ob = line_outbreak(m, oline, line_of(m->species, oline));
  }

  for (int i = 0; i < 4; i++) {
    uint16_t mv = m->moves[i];
    if (mv == 0 || mv > G3_MAX_MOVE) continue;   /* range is the core's row */
    if (ob && (mv == ob->moves[0] || mv == ob->moves[1] || mv == ob->moves[2] || mv == ob->moves[3])) continue;

    uint8_t srcs = pk2_line_sources(m->species, mv);
    char t[PK2_TEXT_LEN];
    Fmt fb;

    /* An XD move tutor teaches three moves no GBA tutor has. When the GBA games cannot explain the
     * move at this level, that visit can: INFO, and the origin grey (CANNOT TELL). */
    int xd_need = (srcs == LG2_SRC_LEVELUP) ? pk2_line_min_levelup(m->species, mv) : 0;
    if (!bred && !templated && (srcs == 0 || srcs == LG2_SRC_EGG || xd_need > (int)f->level) &&
        pk2_xd_tutor(m->species, mv)) {
      fmt_init(&fb, t, sizeof t);
      fmt_s(&fb, pk_move_name(mv));
      fmt_s(&fb, ": only taught in XD");
      pk2_add(R, PK2_CAT_MOVES, PK2_INFO, t);
      pk2_set_origin(R, PK2_ORG_GC, "Has an XD tutor move: not checked");
      continue;
    }

    /* C3/C4/C5 catch-all — nothing in Gen 3 teaches this move to this line: not
     * level-up, not a TM/HM it is compatible with, not a tutor, not an egg move.
     * SUSPECT, never INVALID: the tables are wide but not omniscient (RS TM/tutor
     * rows are approximated, and event movesets exist). */
    if (srcs == 0) {
      /* some event eggs carried a move no table lists: said as information, whatever else is decided */
      bool egg_move = bred && pk2_gift_egg_move(m->species, mv);
      if (templated && !egg_move) continue;
      fmt_init(&fb, t, sizeof t);
      fmt_s(&fb, pk_move_name(mv));
      if (templated) {
        fmt_s(&fb, ": known from event eggs");
        pk2_add(R, PK2_CAT_MOVES, PK2_INFO, t);
        continue;
      }
      if (bred && !pk2_cannot_breed(m->species)) {
        /* A hatched Pokemon whose line can breed: some egg distributions carried a move no
         * table lists (Pokemon Box eggs, event eggs). Not evidence of a fake, and not proof of
         * legitimacy either: INFO, and the origin goes grey (EVENT_EGG). */
        fmt_s(&fb, egg_move ? ": known from event eggs" : ": may be an event egg move");
        pk2_add(R, PK2_CAT_MOVES, PK2_INFO, t);
        pk2_set_origin(R, PK2_ORG_EVENT_EGG, "May be from an event egg");
        continue;
      }
      fmt_s(&fb, ": no way to learn it");
      pk2_add(R, PK2_CAT_MOVES, PK2_SUSPECT, t);
      continue;
    }

    /* C2 — the level window. Only a move that the line can get from NOTHING but
     * level-up is testable this way; if a TM, a tutor or an egg could have supplied
     * it, the level says nothing. The minimum is taken over the whole chain and all
     * three game groups because a mon may have visited every cart and the Move
     * Reminder reteaches from the current game's list (research doc §2.2, §3 C2). */
    if (srcs == LG2_SRC_LEVELUP && !bred && !templated) {
      int need = pk2_line_min_levelup(m->species, mv);
      if (need > 0 && need > (int)f->level) {
        fmt_init(&fb, t, sizeof t);
        fmt_s(&fb, pk_move_name(mv));
        fmt_s(&fb, ": needs L");
        fmt_u(&fb, (uint32_t)need);
        fmt_s(&fb, ", mon is L");
        fmt_u(&fb, f->level);
        pk2_add(R, PK2_CAT_MOVES, PK2_INVALID, t);
        continue;
      }
    }

    /* C5 — an egg-ONLY move on a Pokemon that was never an egg. The move reminder
     * cannot teach egg moves in Gen 3 (it reteaches level-up moves), so the only
     * door is breeding, and metLevel > 0 says this one came through another. */
    if (srcs == LG2_SRC_EGG && !bred && !templated) {
      fmt_init(&fb, t, sizeof t);
      fmt_s(&fb, pk_move_name(mv));
      fmt_s(&fb, ": egg move, was not bred");
      pk2_add(R, PK2_CAT_MOVES, PK2_SUSPECT, t);
    }
  }
}

/* ============================== ENCOUNTERS ==================================
 * docs/research-legality-v2.md §3 E2 + the flat "wild anywhere" gate. */

/* BOTH tables, deliberately. The wild table alone is half a picture: it says where a
 * species can be met in the grass and at what level, and says nothing about the species
 * a map script places or hands over. Reasoning from half of it is exactly what flagged
 * three Devon-Scope Kecleon that Guy caught in normal play (statics.h). A build that has
 * encounters.c but not statics.c cannot tell those apart from forgeries, so it reports
 * this whole family ABSENT rather than guessing — hooks_absent is displayed, a wrong
 * SUSPECT is not retractable. */
bool pk2_encounter_data_ok(void) { return pk_wild_have_data() && pk_static_have_data(); }

int pk2_line_scripted(uint8_t game, uint16_t species) {
  uint16_t line[CHAIN_MAX];
  int n = line_of(species, line), found = PK_STATIC_NO;
  for (int i = 0; i < n; i++) {
    /* The whole CHAIN, for the same reason pk2_line_wild_at walks it: New Mauville's
     * static VOLTORB is met at L25 and its owner may be showing you an ELECTRODE. The
     * met data belongs to whatever form was actually obtained. */
    int r = pk_static_any(game, line[i]);
    if (r == PK_STATIC_NO_DATA) return PK_STATIC_NO_DATA;   /* absent table wins */
    if (r == PK_STATIC_YES) found = PK_STATIC_YES;
  }
  return found;
}

int pk2_line_wild_at(uint8_t game, uint8_t mapsec, uint16_t species,
                     uint8_t* lo, uint8_t* hi) {
  uint16_t line[CHAIN_MAX];
  int n = line_of(species, line), found = PK_WILD_NO;
  uint8_t l = 255, h = 0;
  for (int i = 0; i < n; i++) {
    PkWildEntry e;
    int r = pk_wild_at((PkEncGame)game, mapsec, line[i], &e);
    if (r == PK_WILD_NO_DATA) return PK_WILD_NO_DATA;   /* absent table wins */
    if (r != PK_WILD_YES) continue;
    found = PK_WILD_YES;
    /* Widest window over the chain: a Mightyena's met level belongs to whichever
     * form was actually caught, and we do not know which — so accept either. */
    if (e.minlvl < l) l = e.minlvl;
    if (e.maxlvl > h) h = e.maxlvl;
  }
  if (found == PK_WILD_YES) { if (lo) *lo = l; if (hi) *hi = h; }
  return found;
}

int pk2_line_wild_anywhere(uint8_t game, uint16_t species) {
  uint16_t line[CHAIN_MAX];
  int n = line_of(species, line), found = PK_WILD_NO;
  for (int i = 0; i < n; i++) {
    int r = pk_wild_anywhere((PkEncGame)game, line[i]);
    if (r == PK_WILD_NO_DATA) return PK_WILD_NO_DATA;
    if (r == PK_WILD_YES) found = PK_WILD_YES;
  }
  return found;
}

/* B560 A1/B2: say where the Pokemon is from. A placed row, an outbreak row or a wild window
 * names it (PLACED / WILD); UNKNOWN is the honest answer for a silent return that none of them
 * covers: the hook looked, and nothing it holds can say. */
static void enc_unknown(Pk2Report* R) {
  pk2_set_origin(R, PK2_ORG_UNKNOWN, "PokeDNA does not know this origin");
}

static void enc_wild(const PkMon* m, Pk2Report* R) {
  char t[PK2_ORIGIN_TEXT_LEN];
  Fmt fb;
  fmt_init(&fb, t, sizeof t);
  fmt_s(&fb, "Wild, ");
  fmt_s(&fb, pk_location_name(m->metLocation));
  pk2_set_origin(R, PK2_ORG_WILD, t);
}

/* B560 B2: the placed rows and the outbreak table, read for every member of the line (a Pokemon
 * keeps the met data of the form it was caught as). */
static int line_static_kind(uint8_t game, const uint16_t* line, int n, uint8_t level, uint8_t place) {
  int best = 0;
  for (int i = 0; i < n; i++) {
    int k = pk_static_match(game, line[i], level, place);
    if (k == PK_STATIC_NO_DATA) return PK_STATIC_NO_DATA;
    if (k > 0 && (best == 0 || k < best)) best = k;
  }
  return best;
}

static int line_has_rows(uint8_t game, const uint16_t* line, int n) {
  int found = PK_STATIC_NO;
  for (int i = 0; i < n; i++) {
    int r = pk_static_has_rows(game, line[i]);
    if (r == PK_STATIC_NO_DATA) return PK_STATIC_NO_DATA;
    if (r == PK_STATIC_YES) found = PK_STATIC_YES;
  }
  return found;
}

static void enc_placed(const PkMon* m, uint8_t kind, Pk2Report* R) {
  if (kind == PK_STATIC_FEEBAS) { enc_wild(m, R); return; }   /* a Feebas tile is a wild catch */
  char t[PK2_ORIGIN_TEXT_LEN];
  Fmt fb;
  fmt_init(&fb, t, sizeof t);
  fmt_s(&fb, (kind == PK_STATIC_BATTLE || kind == PK_STATIC_EVENT) ? "Special battle, "
              : kind == PK_STATIC_ROAM ? "Roaming, " : "Gift, ");
  fmt_s(&fb, pk_location_name(m->metLocation));
  pk2_set_origin(R, PK2_ORG_PLACED, t);
}

static void enc_outbreak(const PkMon* m, Pk2Report* R) {
  char t[PK2_ORIGIN_TEXT_LEN];
  Fmt fb;
  fmt_init(&fb, t, sizeof t);
  fmt_s(&fb, "Mass outbreak, ");
  fmt_s(&fb, pk_location_name(m->metLocation));
  pk2_set_origin(R, PK2_ORG_WILD, t);
}

/* B560 C2: a Pokemon met at 0xFE, read against the in-game trade table (checking only; the table
 * is never used to make a Pokemon). The core has already written the interim origin line, which
 * stays when there is no table. The nickname is never compared: the player renames a trade. The
 * table holds its IVs in ROM stat order, which is this save's own order; the map is spelled out
 * so a reorder on either side shows in a test. */
static bool line_has(const uint16_t* line, int n, uint16_t sp) {
  for (int i = 0; i < n; i++) if (line[i] == sp) return true;
  return false;
}

static void enc_trade(const PkMon* m, const uint16_t* line, int nl, Pk2Report* R) {
  if (!pk_trades_have_data()) return;   /* (1) no table: the core's interim line stands */
  static const uint8_t rom_to_save[6] = { PK_HP, PK_ATK, PK_DEF, PK_SPE, PK_SPA, PK_SPD };
  const PkTradeRow* t = pk_trade_by_pid(m->personality);
  if (t) {
    bool same = (t->otid == m->otId) && line_has(line, nl, t->species);
    for (int k = 0; k < 6 && same; k++) if (t->iv[k] != m->ivs[rom_to_save[k]]) same = false;
    if (same) { pk2_set_origin(R, PK2_ORG_TRADE, "In-game trade"); return; }          /* (2) */
    if (m->language == TRADE_LANG_EN) {                                             /* (3) */
      pk2_add(R, PK2_CAT_MET, PK2_SUSPECT, "Trade Pokemon was changed");
      return;
    }
    pk2_set_origin(R, PK2_ORG_MARKED_TRADE, "In-game trade, other language");
    return;
  }
  if ((m->otId >> 16) == 0 && m->pokeball == TRADE_BALL_POKE) {                    /* (4) */
    bool in_row = false;
    for (int i = 0; i < pk_trades_count() && !in_row; i++) {
      const PkTradeRow* r = pk_trade_at(i);
      if (r && line_has(line, nl, r->species)) in_row = true;
    }
    if (m->language == TRADE_LANG_EN || !in_row)
      pk2_set_origin(R, PK2_ORG_MARKED_TRADE, "From a Game Boy game");
    return;                       /* else the interim line "Traded in game, or from a Game Boy game" */
  }
  pk2_set_origin(R, PK2_ORG_MARKED_TRADE, "Traded in game: not checked");           /* (5) */
}

void pk2_hook_encounter(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (!m || !f || !R) return;
  if (!pk2_encounter_data_ok()) { R->hooks_absent |= PK2_HOOK_ENCOUNTER; return; }

  /* Exemptions. Each one is a case where the met fields legitimately describe
   * something other than a wild encounter, so comparing them to a wild table would
   * be judging the wrong thing:
   *  - an egg's met location is where it HATCHED and its met level is 0
   *    (src/daycare.c:837-840); nothing about that is an encounter;
   *  - Colosseum/XD met data is nonstandard (the core already skips it too). */
  if (f->is_egg || f->is_hatched || f->is_gc) return;
  if (m->metGame < PK_ENC_SAPPHIRE || m->metGame > PK_ENC_LEAFGREEN) return;

  uint16_t line[CHAIN_MAX];
  int nl = line_of(m->species, line);

  /* B560 B2, step 1: a Pokemon a script places, hands over or roams, matched on species, level
   * AND place. It comes BEFORE the event return, so a Latias with the event bit met on Southern
   * Island is named PLACED (a real Pokemon the plan promised never to leave grey). A hit says
   * where it is from and ends the check: the wild level window below has nothing to add. */
  if (m->metLocation < MET_SPECIAL_EGG) {
    int kind = line_static_kind(m->metGame, line, nl, m->metLevel, m->metLocation);
    /* The games set the event bit on event-island Pokemon only: any other row + the bit is grey. */
    if (kind > 0 && (!f->fateful || kind == PK_STATIC_EVENT)) { enc_placed(m, (uint8_t)kind, R); return; }
  }

  /* The rest are markers, not places: the fateful bit marks an event distribution (PokeDNA ships
   * no event table to check one against), and 0xFD special egg / 0xFE in-game trade / 0xFF
   * fateful encounter are not met places, so no wild table can speak for them. */
  if (f->fateful) return;
  if (m->metLocation == MET_INGAME_TRADE) { enc_trade(m, line, nl, R); return; }
  if (m->metLocation >= MET_SPECIAL_EGG) return;

  /* Step 2: a mass outbreak. Record mixing copies outbreaks between players, so a Ruby row can
   * be met in an Emerald save: one list for origins 1 to 3. The match returns, so the level
   * window below stays silent for it (an outbreak Seedot is L3 where the grass says L13). */
  if (m->metGame <= PK_ENC_EMERALD && line_outbreak(m, line, nl)) { enc_outbreak(m, R); return; }

  /* Step 3 and 4 reason from the WILD TABLE ("the grass here holds these species at these
   * levels") and from the placed rows. The wild table alone cannot speak for a species a map
   * script places: Routes 119/120 carry a wild KECLEON row at L25-25, but the Kecleon a player
   * catches there is the invisible one the Devon Scope reveals, `setwildbattle` at L30 -- judging
   * the second against the first accused five legitimate Kecleon. Step 1 now names those by
   * place and level. A species that HAS rows but matched none of them is still not judged by the
   * wild table alone, because the rows are not proven complete over every way the games hand a
   * Pokemon out: that answer is UNKNOWN, the cheap error. Only a species with NO row at all, or
   * one with rows in a game where it matches nothing and is wild nowhere, can be doubted. */
  int rows = line_has_rows(m->metGame, line, nl);
  uint8_t lo = 0, hi = 0;
  int at = pk2_line_wild_at(m->metGame, m->metLocation, m->species, &lo, &hi);
  if (at == PK_WILD_NO_DATA || rows == PK_STATIC_NO_DATA) { enc_unknown(R); return; }   /* tri-state */

  if (at == PK_WILD_YES) {
    if (m->metLevel >= lo && m->metLevel <= hi) { enc_wild(m, R); return; }
    if (rows == PK_STATIC_YES) { enc_unknown(R); return; }     /* it has a script row: no accusation */
    enc_wild(m, R);   /* it IS wild here, only the level is off */
    char t[PK2_TEXT_LEN];
    Fmt fb;
    fmt_init(&fb, t, sizeof t);
    fmt_s(&fb, "Met at L");
    fmt_u(&fb, m->metLevel);
    fmt_s(&fb, ", wild there is L");
    fmt_u(&fb, lo);
    fmt_s(&fb, "-");
    fmt_u(&fb, hi);
    pk2_add(R, PK2_CAT_MET, PK2_SUSPECT, t);
    return;
  }

  /* Not in that section's wild table. That is only evidence if the species is wild SOMEWHERE in
   * the origin game (the flat bitmap fast path), or has no row of any kind. */
  int anywhere = pk2_line_wild_anywhere(m->metGame, m->species);
  if (anywhere == PK_WILD_NO_DATA) { enc_unknown(R); return; }
  if (anywhere == PK_WILD_YES) {
    /* ...and the section itself must HAVE wild encounters. A mapsec with no slots at all (Silph
     * Co, most towns) tells us nothing by omission: everything obtained there is a gift, a trade
     * or a prize. Guy's FireRed gift Lapras, met in Silph Co, is exactly this case. */
    if (rows == PK_STATIC_YES || pk_wild_mapsec_list((PkEncGame)m->metGame, m->metLocation, 0) == 0) {
      enc_unknown(R);
      return;
    }
    pk2_add(R, PK2_CAT_MET, PK2_SUSPECT, "Not found wild at its met location");
    return;
  }
  /* Wild nowhere in its game. No row either: nothing here can say (starters of other games, fossils
   * made by other means). A row that matched neither place nor level: not obtained here. */
  if (rows != PK_STATIC_YES) { enc_unknown(R); return; }
  pk2_add(R, PK2_CAT_MET, PK2_SUSPECT, "Not obtained here at this level");
}

/* ============================== EVOLUTION ===================================
 * docs/research-legal-generator.md §3 T_evo, and §1's measured hole: "a level-5
 * Charizard grades LEGAL — no evolution-level rule exists". This is that rule.
 *
 * The claim is narrow on purpose: a Pokemon cannot be BELOW the lowest level its own
 * species can occupy. Everything else about evolution (did it have the stone, was the
 * friendship high enough, was it traded) leaves no trace in the save and is not
 * checkable. */

bool pk2_evolution_data_ok(void) { return pk_evo_have_data(); }

int pk2_evo_floor(uint16_t species) { return pk_evo_floor(species); }

void pk2_hook_evolution(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (!m || !f || !R) return;
  if (!pk2_evolution_data_ok()) { R->hooks_absent |= PK2_HOOK_EVO; return; }
  if (!f->species_ok) return;      /* the core already has a row for a bad species */

  /* Exemptions. Two of them are not shared with the other hooks, and both are real:
   *
   *  - AN IN-GAME TRADE HANDS YOU A POKEMON AT THE LEVEL OF THE ONE YOU GAVE AWAY.
   *    CreateInGameTradePokemonInternal reads `u8 level = GetMonData(&gPlayerParty[
   *    whichPlayerMon], MON_DATA_LEVEL)` and passes it straight to CreateMon
   *    (src/trade.c:4552,4559). So FireRed's Poliwhirl-for-Jynx trade really does
   *    produce a Jynx below L30, which is where Smoochum evolves. Without this
   *    exemption the rule would call a stock in-game trade illegal. Met 0xFE is how
   *    the game marks them (src/trade.c:4555).
   *  - Colosseum/XD build their rosters with their own code; no GBA table describes
   *    the levels they hand out, so judging them here is judging the wrong thing.
   *
   * 0xFD (special egg) and 0xFF (fateful/event) join them for the same reason they do
   * in every other hook: they are markers, not places, and PokeDNA ships no event
   * table to check an event distribution against. */
  if (f->is_gc || f->fateful) return;
  if (m->metLocation >= MET_SPECIAL_EGG) return;

  /* B567: the Day Care lays a WOBBUFFET egg without a Lax Incense (AlterEggSpeciesWithIncenseItem, src/daycare.c), so a
   * bred one stands below Wynaut's L15. */
  if ((f->is_egg || f->is_hatched) && m->species == SP_WOBBUFFET) return;

  int need = pk2_evo_floor(m->species);
  if (need <= 1) return;                     /* base form, or PK_EVO_NO_DATA (-1) */
  if ((int)f->level >= need) return;

  /* SUSPECT, not INVALID. source/statics.h now enumerates the script placements instead
   * of leaving them to memory, and it agrees with what this comment used to only assert:
   * of the 71 rows across the five carts, exactly three species are not base forms —
   * ELECTRODE (L30 in RSE, L34 in FRLG, floor 26), HYPNO (L30, floor 26) and MAROWAK
   * (L30, floor 28) — and every one of them is placed at or above its own floor, so none
   * is a counterexample. That is still not the
   * measured-zero calibration the INVALID bar asks for: the table now carries the script
   * commands AND the C-code gift routes (statics.h, B560 B1), but the wild relaxation inside
   * pk_evo_floor already had to absorb 23 species the naive rule would have called
   * illegal (evolutions.h) — exactly the kind of surprise that argues for caution.
   * Promoting this needs a re-run of the corpus gate in
   * tests/host_legality_hooks_test.c part (C). */
  char t[PK2_TEXT_LEN];
  Fmt fb;
  fmt_init(&fb, t, sizeof t);
  fmt_s(&fb, "Evolves at L");
  fmt_u(&fb, (uint32_t)need);
  fmt_s(&fb, ", this one is L");
  fmt_u(&fb, f->level);
  pk2_add(R, PK2_CAT_STRUCT, PK2_SUSPECT, t);
}

/* ================================ PIDIV =====================================
 * docs/research-legality-v2.md §3 B1/B2. On demand only: pk_check_legality2_ex
 * calls this hook solely under PK2_RUN_PIDIV, because 30 x a 65,536-iteration
 * LCRNG search is a visible stall in a box sweep (OVERNIGHT-DECISIONS.md §3). */

uint8_t pk2_pidiv_report_method(uint8_t method) {
  switch (method) {
    case PK_PIDIV_M1: return 1;
    case PK_PIDIV_M2: return 2;
    case PK_PIDIV_M4: return 4;
    case PK_PIDIV_M1_REV:
    case PK_PIDIV_M2_REV:
    case PK_PIDIV_M4_REV: return 5;   /* "reversed order", gen3_legality2.h:79-80 */
    default: return 0;
  }
}

void pk2_hook_pidiv(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (!m || !f || !R) return;
  char t[PK2_TEXT_LEN];
  Fmt fb;

  PkPidiv r;
  pk_pidiv_check(m, &r);      /* applies egg / hatched / fateful / GC itself */
  R->pidiv_ran = 1;
  R->pidiv_method = 0;
  R->pidiv_seed = 0;

  /* B3, the one exemption gen3_pidiv.c cannot apply itself (gen3_pidiv.h:140-143):
   * an in-game trade's PID is FIXED in the trade template, so it has no relation to
   * any RNG stream. The game stamps METLOC_IN_GAME_TRADE on them (src/trade.c:4577),
   * which is all the identification this needs — the fixed-PID table is not required
   * to know that a traded mon must not be searched. Measured over Guy's five saves:
   * four of the five mons that failed the search were NPC trades (SEEDOT, PLUSLE,
   * FARFETCH'D, ...), so this exemption removes four false SUSPECTs. The fifth is a
   * SANDSHREW. It sits on the edited LeafGreen bench, not in a real Emerald save: its PID low
   * half 0000 is PokeDNA's own shiny edit (gen3_edit.c em_reroll, the want_shiny loop), so
   * "no method matches" is the right answer for it. Method 3 is still not searched
   * (gen3_pidiv.h:56-61); a genuine Method 3 mon would also land here. (B560 plan, measured.) */
  if (r.exempt == PK_PIDIV_EX_NONE && m->metLocation == MET_INGAME_TRADE)
    r.exempt = PK_PIDIV_EX_TRADE;

  /* B560 A1: 0xFD (gift egg) and 0xFF (met at "fateful encounter") are gifts and events: their
   * PID comes from a script or a distribution, not from a wild roll. Without the event bit the
   * search above would run on them and accuse a real gift. Saying why, as for the others. */
  if (r.exempt == PK_PIDIV_EX_NONE &&
      (m->metLocation == MET_SPECIAL_EGG || m->metLocation == MET_FATEFUL)) {
    pk2_add(R, PK2_CAT_PID, PK2_INFO, "PID/IV not testable (event or gift)");
    return;
  }

  if (r.exempt != PK_PIDIV_EX_NONE) {
    /* Say WHY rather than showing nothing: "not testable (hatched)" is a different
     * statement from "tested and passed", and the screen must not blur them. */
    fmt_init(&fb, t, sizeof t);
    fmt_s(&fb, "PID/IV not testable (");
    fmt_s(&fb, pk_pidiv_exempt_name(r.exempt));
    fmt_s(&fb, ")");
    pk2_add(R, PK2_CAT_PID, PK2_INFO, t);
    return;
  }

  if (r.method != PK_PIDIV_NONE) {
    R->pidiv_method = pk2_pidiv_report_method(r.method);
    R->pidiv_seed = r.seed;
    fmt_init(&fb, t, sizeof t);
    fmt_s(&fb, pk_pidiv_method_name(r.method));
    fmt_s(&fb, ", seed ");
    fmt_hex32(&fb, r.seed);
    pk2_add(R, PK2_CAT_PID, PK2_INFO, t);
    return;
  }

  /* The RSE roaming Latias/Latios store only the low 8 bits of the first IV word
   * (gen3_pidiv.h:122-132), so the normal 30-bit compare cannot match them. Both of
   * Guy's Ruby roamers are exactly this case and would otherwise be the only
   * legitimately-caught mons in the corpus flagged here. The retry is deliberately
   * INFO, not a pass: an 8-bit match is close to no evidence at all. */
  /* The FRLG roaming beasts (Raikou/Entei/Suicune, 243-245) are roamers too (pokefirered
   * roamer.c): same truncated IV word, so the same 8-bit retry. */
  bool rse_roamer = (m->species == SP_LATIAS || m->species == SP_LATIOS) && m->metGame <= PK_ENC_EMERALD;
  bool frlg_beast = m->species >= SP_RAIKOU && m->species <= SP_SUICUNE &&
                    (m->metGame == PK_ENC_FIRERED || m->metGame == PK_ENC_LEAFGREEN);
  if (rse_roamer || frlg_beast) {
    PkPidiv rr;
    pk_pidiv_search(m->personality, m->ivs, PK_PIDIV_OPT_ROAMER, &rr);
    if (rr.method != PK_PIDIV_NONE) {
      R->pidiv_method = pk2_pidiv_report_method(rr.method);
      R->pidiv_seed = rr.seed;
      pk2_add(R, PK2_CAT_PID, PK2_INFO, "PID/IV roamer match (weak evidence)");
      return;
    }
  }

  /* SUSPECT and never worse: a non-match is a negative filter (gen3_pidiv.h:62-67).
   * Unmodelled distributions, Method 3, and honest oddities all land here. */
  pk2_add(R, PK2_CAT_PID, PK2_SUSPECT, "No PID/IV RNG method matches");
}

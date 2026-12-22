/* Availability checks for the Legality V2 catalogue (pure C, no tonc/FatFs).
 *
 *  E7  hatched coherence: Pk2Facts.is_hatched, but every species of the evolution
 *      family is egg group 15 Undiscovered in both groups, so nothing could have
 *      laid the egg. The family is walked to its base first: a baby (Pichu) or a
 *      middle stage (Nidorina) is Undiscovered on its own and still hatches.
 *  E8  obtainable in the origin game: for a whole-family-Undiscovered species
 *      (legendaries, Unown), metGame must be a game that wild-encounters or script-places
 *      it. Only judged where the ROM-generated tables hold positive evidence for the
 *      species in SOME retail game: Mew, Celebi, Jirachi, Deoxys, Lugia, Ho-oh and the
 *      Raikou trio have no wild or script row anywhere (events / C-code roamers).
 *      Latias / Latios roam in Ruby, Sapphire and Emerald by CreateRoamerMon, which no
 *      table lists, so they are never accused there; FRLG roams only the Raikou trio, so a
 *      FireRed / LeafGreen Latias or Latios IS judged. */
#include "gen3_legality2.h"
#include "gen3_daycare.h"
#include "evolutions.h"
#include "encounters.h"
#include "statics.h"
#include "data_tables.h"

#define AV_FAMILY_MAX   16   /* largest real family is 9 (Eevee); the cap bounds every loop */
#define AV_EGG_UNDISC   15
#define AV_MET_MARKER   0xFD /* 0xFD special egg, 0xFE in-game trade, 0xFF fateful */
#define AV_MAX_SPECIES  411  /* internal index; 412 entries incl. slot 0 */
#define AV_GAME_FIRST   1
#define AV_GAME_LAST    5
#define AV_GAME_EMERALD 3    /* origin bytes 1 Sapphire, 2 Ruby, 3 Emerald */
#define AV_NAT_LATIAS   380
#define AV_NAT_LATIOS   381
#define AV_NAT_DITTO    132

static bool av_undisc(uint16_t sp) {
  return pk_egg_group(sp, 0) == AV_EGG_UNDISC && pk_egg_group(sp, 1) == AV_EGG_UNDISC;
}

/* Base form of `sp`: follow links that evolve INTO the species, at most 8 hops. */
static uint16_t av_base(uint16_t sp) {
  const int n = pk_evo_count();
  for (int hop = 0; hop < 8; hop++) {
    uint16_t up = 0;
    for (int i = 0; i < n; i++) {
      const PkEvoLink* r = pk_evo_row(i);
      if (r && r->into == sp) { up = r->from; break; }
    }
    if (!up) return sp;
    sp = up;
  }
  return sp;
}

/* True iff every species descending from `base` (inclusive) is Undiscovered. Iterative
 * walk over a fixed stack; a family larger than the cap answers false (never accuse). */
static bool av_family_undisc(uint16_t base) {
  uint16_t stack[AV_FAMILY_MAX];
  int top = 0;
  int seen = 0;
  stack[top++] = base;
  while (top > 0) {
    uint16_t sp = stack[--top];
    if (++seen > AV_FAMILY_MAX) return false;
    if (!av_undisc(sp)) return false;
    const PkEvoLink* out = 0;
    int k = pk_evo_list(sp, &out);
    for (int i = 0; i < k; i++) {
      if (top >= AV_FAMILY_MAX) return false;
      stack[top++] = out[i].into;
    }
  }
  return true;
}

#ifdef PDNA_HOST_TEST
/* host test seams (the GBA build never defines PDNA_HOST_TEST): bit (g-1) simulates "game g's
 * wild table / static table was not generated". Two switches so each half of the unknown
 * guard is pinned alone. */
uint8_t g_av_test_hide_wild;
uint8_t g_av_test_hide_static;
#endif

/* The table queries, as one place so the host test can simulate a missing game table. */
static uint8_t av_wild(uint16_t sp, uint8_t* unk) {
  uint8_t w = pk_wild_games(sp, unk);
#ifdef PDNA_HOST_TEST
  w = (uint8_t)(w & ~g_av_test_hide_wild);
  if (unk) *unk = (uint8_t)(*unk | g_av_test_hide_wild);
#endif
  return w;
}
static int av_static(uint8_t g, uint16_t sp) {
#ifdef PDNA_HOST_TEST
  if ((g_av_test_hide_static >> (g - 1)) & 1u) return PK_STATIC_NO_DATA;
#endif
  return pk_static_any(g, sp);
}

static bool av_game_has(uint8_t g, uint16_t sp) {
  uint8_t unk = 0;
  uint8_t w = av_wild(sp, &unk);
  return ((w >> (g - 1)) & 1u) || av_static(g, sp) == PK_STATIC_YES;
}

/* True when game g's wild or static table is absent: a clear bit then proves nothing
 * (encounters.h: callers MUST NOT read a clear bit as "not obtainable" while unknown). */
static bool av_game_unknown(uint8_t g, uint16_t sp) {
  uint8_t unk = 0;
  (void)av_wild(sp, &unk);
  return ((unk >> (g - 1)) & 1u) || av_static(g, sp) == PK_STATIC_NO_DATA;
}

static bool av_any_evidence(uint16_t sp) {
  for (uint8_t g = AV_GAME_FIRST; g <= AV_GAME_LAST; g++)
    if (av_game_has(g, sp)) return true;
  return false;
}

static void av_hatched(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (!f->is_hatched) return;   /* Colosseum/XD (metGame 15) falls to the 1..5 range test below */
  if (m->metGame < AV_GAME_FIRST || m->metGame > AV_GAME_LAST) return;
  if (f->fateful || m->metLocation == 0xFF) return;   /* a gift or event at level 0 */
  /* Ditto is in egg group Ditto, not Undiscovered, yet no egg ever holds one: breeding it makes
   * the other parent's species. */
  if (pk_national_no(m->species) == AV_NAT_DITTO || av_family_undisc(av_base(m->species)))
    pk2_add(R, PK2_CAT_EGG, PK2_SUSPECT, "Hatched, but it cannot breed.");
}

/* Can this line not breed at all (whole family Undiscovered)? False when the tables cannot say. */
bool pk2_cannot_breed(uint16_t species) {
  if (species == 0 || species > AV_MAX_SPECIES) return false;
  if (!pk_evo_have_data()) return false;
  return av_family_undisc(av_base(species));
}

/* Would E8 accuse a CAUGHT, non-fateful mon of `sp` whose origin game is `game`? One answer
 * for the check below and for the create-a-mon warning (pdna_main.c app_create_mon), so the
 * warning is shown exactly when the legality screen would later say "Not found in its origin game." */
bool pk2_avail_missing(uint16_t sp, uint8_t game) {
  if (sp == 0 || sp > AV_MAX_SPECIES) return false;
  if (game < AV_GAME_FIRST || game > AV_GAME_LAST) return false;
  if (!pk_evo_have_data() || !pk_wild_have_data() || !pk_static_have_data()) return false;
  if (!av_family_undisc(av_base(sp))) return false;
  uint16_t nat = pk_national_no(sp);
  if ((nat == AV_NAT_LATIAS || nat == AV_NAT_LATIOS) && game <= AV_GAME_EMERALD)
    return false;                                             /* RSE roamers: C code */
  if (!av_any_evidence(sp)) return false;                     /* event-only: no data */
  if (av_game_unknown(game, sp)) return false;                /* table absent: no verdict */
  return !av_game_has(game, sp);
}

static void av_origin(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (f->is_egg || f->is_hatched || f->fateful) return;   /* origin 15 is outside 1..5 in the helper */
  if (m->metLocation >= AV_MET_MARKER) return;
  if (pk2_avail_missing(m->species, m->metGame))
    pk2_add(R, PK2_CAT_MET, PK2_SUSPECT, "Not found in its origin game.");
}

void pk2_hook_avail(const PkMon* m, const Pk2Facts* f, Pk2Report* R) {
  if (!m || !f || !R) return;
  if (!f->species_ok || !pk_evo_have_data()) return;
  av_hatched(m, f, R);
  av_origin(m, f, R);
}

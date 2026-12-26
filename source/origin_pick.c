/* "Where is it from?" words, lists and checks (B560 A2). Pure C: see origin_pick.h. */
#include "ingame_trades.h"
#include "origin_pick.h"
#include "gift_check.h"
#include "gb_legality.h"
#include "gb_legal_tbl.h"
#include "data_tables.h"
#include <string.h>

#define BLOCKING_HOOKS (PK2_HOOK_MOVES | PK2_HOOK_ENCOUNTER | PK2_HOOK_EVO)
#define GB_LAST_NATIONAL 251
#define DEX_PIKACHU 25
#define DEX_RAICHU  26
#define DEX_MEW     151
#define DEX_CELEBI  251
#define MV_SURF     57
/* Event OT ids. Source: PKHeX (https://github.com/kwsch/PKHeX), Copyright Kaphotics, GPL-3.0-or-later,
 * PKHeX.Core/Legality/Encounters/Templates/Gen1/EncounterGift1.cs and Gen2/EncounterGift2.cs, as at
 * commit 64cacb530903be80f5048c866e042cd58bc814ba. Numbers only; no PKHeX program code. 2000 and 22796
 * agree with other public event lists; 2001 has no second source. NOT checked against a game. */
#define STADIUM_OTID_A 2000      /* Stadium 2 gifts, English; Stadium 1 gifts outside Japan */
#define STADIUM_OTID_B 2001      /* Stadium 2 gifts, the other western languages */
#define VC_MEW_OTID    22796     /* the Virtual Console Mew */
#define VC_CELEBI_MIN  30

const char* origin_pick_word(uint8_t id) {
  switch (id) {
    case OP_COLOSSEUM:      return "Colosseum";
    case OP_XD:             return "XD";
    case OP_OFFICIAL_EVENT: return "Official event";
    case OP_BONUS_DISC:     return "GameCube bonus disc";
    case OP_BOX_EGG:        return "Pokemon Box egg";
    case OP_GB_GAME:        return "Game Boy game";
    case OP_INGAME_TRADE:   return "In-game trade";
    case OP_GIFT_BATTLE:    return "Gift or special battle";
    case OP_DONT_KNOW:      return "I don't know";
    case OP_GB_STADIUM:     return "Pokemon Stadium";
    case OP_GB_GLITCH:      return "Glitch in the game";
    case OP_GB_VC:          return "Virtual Console";
    default:                return NULL;
  }
}

/* The two options of each origin (plan 2.1); 0,0 = no list. */
static bool origin_options(uint8_t origin, uint8_t* a, uint8_t* b) {
  switch (origin) {
    case PK2_ORG_GC:           *a = OP_COLOSSEUM;      *b = OP_XD;               return true;
    case PK2_ORG_EVENT:        *a = OP_OFFICIAL_EVENT; *b = OP_BONUS_DISC;       return true;
    case PK2_ORG_EVENT_EGG:    *a = OP_BOX_EGG;        *b = OP_OFFICIAL_EVENT;   return true;
    case PK2_ORG_MARKED_TRADE: *a = OP_GB_GAME;        *b = OP_INGAME_TRADE;     return true;
    case PK2_ORG_NONE:
    case PK2_ORG_UNKNOWN:      *a = OP_OFFICIAL_EVENT; *b = OP_GIFT_BATTLE;      return true;
    default:                   *a = 0; *b = 0;                                   return false;
  }
}

int origin_pick_list(const PkMon* m, const Pk2Report* R, uint8_t out[OP_MAX_LIST]) {
  if (!m || !R || !out) return 0;
  if (R->grade != PK2_CANNOT_TELL || (R->hooks_absent & BLOCKING_HOOKS)) return 0;
  uint8_t a, b;
  if (!origin_options(R->origin, &a, &b)) return 0;
  out[0] = a; out[1] = b; out[2] = OP_DONT_KNOW; out[3] = 0;
  return 3;
}

/* The listed events and GameCube Pokemon answer first (source/gift_check.c, B577). `none` is what a
 * link without the lists says: the Pokemon is on none. */
static const char* gift_line(const PkMon* m, const Pk2Report* R, uint8_t id, const char* none) {
  const char* l = pk2_gift_pick_line(m, id, R);
  return l ? l : none;
}

static const char* check_line(const PkMon* m, const Pk2Report* R, uint8_t id) {
  const uint8_t origin = R->origin;
  const bool from_egg = m->isEgg || m->metLevel == 0;
  switch (id) {
    case OP_COLOSSEUM:
      return from_egg ? "Does not fit: no eggs in that game." : gift_line(m, R, id, "Not on the Colosseum list.");
    case OP_XD:
      return from_egg ? "Does not fit: no eggs in that game." : gift_line(m, R, id, "Not on the XD list.");
    case OP_BONUS_DISC:
      return gift_line(m, R, id, "Not a GameCube gift PokeDNA knows.");
    case OP_BOX_EGG:
      return gift_line(m, R, id, "Hatched, so it can fit. Eggs are not listed.");
    case OP_GB_GAME:
      return pk_national_no(m->species) > GB_LAST_NATIONAL ? "Does not fit: too new for Game Boy."
                                                           : "Fits: this Pokemon is in those games.";
    case OP_INGAME_TRADE:
      return origin_pick_trade_pid_known(m->personality) ? "Fits: same PID as a known trade."
                                                         : "Not a trade PokeDNA knows.";
    case OP_GIFT_BATTLE:
      return "Not a gift PokeDNA knows.";
    case OP_OFFICIAL_EVENT:
      if (origin == PK2_ORG_EVENT_EGG) return "Hatched, so it can fit. Eggs are not listed.";
      return gift_line(m, R, id, origin == PK2_ORG_EVENT ? "Event mark found. Not on the list."
                                                      : "No event mark found. Not on the list.");
    default:
      return NULL;
  }
}

static bool offered(const uint8_t* list, int n, uint8_t id) {
  for (int i = 0; i < n; i++) if (list[i] == id) return true;
  return false;
}

/* The two rows of a pick. grade is the report's own: a pick never proves, never accuses. */
static bool fill_pick(const Pk2Report* R, uint8_t id, const char* l, OriginPick* out) {
  const char* w = origin_pick_word(id);
  if (!w || !l) return false;
  out->grade = R->grade;
  out->line = l;
  const char* pre = "You say: ";
  const char* suf = " (not proven)";
  size_t k = 0;
  for (size_t i = 0; pre[i] && k < OP_SAY_LEN - 1; i++) out->say[k++] = pre[i];
  for (size_t i = 0; w[i] && k < OP_SAY_LEN - 1; i++) out->say[k++] = w[i];
  for (size_t i = 0; suf[i] && k < OP_SAY_LEN - 1; i++) out->say[k++] = suf[i];
  out->say[k] = 0;
  return true;
}

bool origin_pick_check(const PkMon* m, const Pk2Report* R, uint8_t id, OriginPick* out) {
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!m || !R || id == OP_DONT_KNOW) return false;
  uint8_t list[OP_MAX_LIST];
  int n = origin_pick_list(m, R, list);
  if (!offered(list, n, id)) return false;
  return fill_pick(R, id, check_line(m, R, id), out);
}

/* ---- Game Boy (B562) ---------------------------------------------------- */

int origin_pick_list_gb(const GbEditMon* e, const Pk2Report* R, uint8_t out[OP_MAX_LIST]) {
  if (!e || !R || !out) return 0;
  if (R->grade != PK2_CANNOT_TELL || (R->hooks_absent & BLOCKING_HOOKS)) return 0;
  const uint16_t dex = gb_get_species_dex(e);
  int n = 0;
  if (R->origin == PK2_ORG_EVENT && (dex == DEX_MEW || dex == DEX_CELEBI)) {
    out[n++] = OP_OFFICIAL_EVENT;
    if (dex == DEX_MEW) out[n++] = OP_GB_GLITCH;
    out[n++] = OP_GB_VC;
  } else if (R->origin == PK2_ORG_UNKNOWN) {
    /* a legendary below its lowest level, whatever its moves; otherwise one foreign move */
    if (!(gb_legality_placed(dex) && gb_get_level(e) < gbl_floor(dex))) out[n++] = OP_GB_STADIUM;
    out[n++] = OP_OFFICIAL_EVENT;
  } else {
    return 0;
  }
  out[n++] = OP_DONT_KNOW;
  for (int i = n; i < OP_MAX_LIST; i++) out[i] = 0;
  return n;
}

static bool stadium_gift(const GbEditMon* e) {
  const uint16_t id = gb_get_otid(e), dex = gb_get_species_dex(e);
  if (id == STADIUM_OTID_A || id == STADIUM_OTID_B) return true;
  if (dex != DEX_PIKACHU && dex != DEX_RAICHU) return false;
  for (int i = 0; i < 4; i++) if (gb_get_move(e, i) == MV_SURF) return true;
  return false;
}

static const char* check_line_gb(const GbEditMon* e, uint8_t id) {
  switch (id) {
    case OP_OFFICIAL_EVENT: return "No event list yet. Nothing to compare.";
    case OP_GB_GLITCH:      return "Fits: a known trick makes this one.";
    case OP_GB_STADIUM:
      return stadium_gift(e) ? "Fits: a known Stadium gift." : "Not a Stadium gift PokeDNA knows.";
    case OP_GB_VC:
      if (gb_get_species_dex(e) == DEX_MEW)
        return gb_get_otid(e) == VC_MEW_OTID ? "Fits: OT id 22796."
                                             : "Does not fit: that one has OT id 22796.";
      return gb_get_level(e) >= VC_CELEBI_MIN ? "Fits: level 30 or more, as in Crystal."
                                              : "Does not fit: it starts at level 30.";
    default:                return NULL;
  }
}

bool origin_pick_check_gb(const GbEditMon* e, const Pk2Report* R, uint8_t id, OriginPick* out) {
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!e || !R || id == OP_DONT_KNOW) return false;
  uint8_t list[OP_MAX_LIST];
  int n = origin_pick_list_gb(e, R, list);
  if (!offered(list, n, id)) return false;
  return fill_pick(R, id, check_line_gb(e, id), out);
}

bool origin_pick_trade_pid_known(uint32_t pid) { return pk_trades_have_data() && pk_trade_by_pid(pid) != 0; }

const char* origin_sub_text(const Pk2Report* R) {
  if (!R) return "";
  if (R->hooks_absent & BLOCKING_HOOKS) return "Some checks are missing in this build";
  return R->origin_text[0] ? R->origin_text : "PokeDNA does not know this origin";
}

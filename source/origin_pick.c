/* "Where is it from?" words, lists and checks (B560 A2). Pure C: see origin_pick.h. */
#include "ingame_trades.h"
#include "origin_pick.h"
#include "data_tables.h"
#include <string.h>

#define BLOCKING_HOOKS (PK2_HOOK_MOVES | PK2_HOOK_ENCOUNTER | PK2_HOOK_EVO)
#define GB_LAST_NATIONAL 251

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

static const char* check_line(const PkMon* m, uint8_t origin, uint8_t id) {
  switch (id) {
    case OP_COLOSSEUM: case OP_XD:
      return (m->isEgg || m->metLevel == 0) ? "Does not fit: no eggs in that game."
                                            : "No list yet. Nothing to compare.";
    case OP_BONUS_DISC:
      return "Event mark found. No event list yet.";
    case OP_BOX_EGG:
      return "Hatched, so it can fit. No event list yet.";
    case OP_GB_GAME:
      return pk_national_no(m->species) > GB_LAST_NATIONAL ? "Does not fit: too new for Game Boy."
                                                           : "Fits: this Pokemon is in those games.";
    case OP_INGAME_TRADE:
      return origin_pick_trade_pid_known(m->personality) ? "Fits: same PID as a known trade."
                                                         : "Not a trade PokeDNA knows.";
    case OP_GIFT_BATTLE:
      return "Not a gift PokeDNA knows.";
    case OP_OFFICIAL_EVENT:
      if (origin == PK2_ORG_EVENT_EGG) return "Hatched, so it can fit. No event list yet.";
      if (origin == PK2_ORG_EVENT)     return "Event mark found. No event list yet.";
      return "No event mark found. No event list yet.";
    default:
      return NULL;
  }
}

bool origin_pick_check(const PkMon* m, const Pk2Report* R, uint8_t id, OriginPick* out) {
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!m || !R || id == OP_DONT_KNOW) return false;
  uint8_t list[OP_MAX_LIST];
  int n = origin_pick_list(m, R, list);
  bool offered = false;
  for (int i = 0; i < n; i++) offered = offered || list[i] == id;
  if (!offered) return false;
  const char* w = origin_pick_word(id);
  const char* l = check_line(m, R->origin, id);
  if (!w || !l) return false;
  out->grade = R->grade;                 /* never proves, never accuses */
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

bool origin_pick_trade_pid_known(uint32_t pid) { return pk_trades_have_data() && pk_trade_by_pid(pid) != 0; }

const char* origin_sub_text(const Pk2Report* R) {
  if (!R) return "";
  if (R->hooks_absent & BLOCKING_HOOKS) return "Some checks are missing in this build";
  return R->origin_text[0] ? R->origin_text : "PokeDNA does not know this origin";
}

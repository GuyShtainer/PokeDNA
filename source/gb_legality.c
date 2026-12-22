/* gb_legality.c -- the Game Boy legitimacy checker (B562 S2). Pure C, see gb_legality.h.
 * Row words are the plan's (section 3); severities map ILLEGAL = PK2_INVALID,
 * QUESTIONABLE = PK2_SUSPECT, INFO = PK2_INFO. A missing table only ever means grey. */
#include <string.h>
#include "gb_legality.h"
#include "gb_legal_tbl.h"
#include "data_tables.h"

#define MV_SURF      57
#define DEX_PIKACHU  25
#define DEX_RAICHU   26
#define DEX_DITTO    132
#define DEX_MEW      151
#define DEX_SMEARGLE 235
#define DEX_CELEBI   251
#define GEN1_MOVE_MAX 165
#define OLD_DEX_MAX  151
#define R1_CATCH_OFF 7        /* Gen-1 record byte 0x07, read raw (gb_edit.c keeps it private) */
#define TRADE_OT0    0x5D

typedef struct {
  const GbEditMon* e;
  Pk2Report* R;
  uint16_t dex;
  uint8_t  level;
  uint8_t  mv[4];
  bool     egg, tables, old_line, changer;
  bool     unk_r7, unk_r8, trade;
} Ctx;

/* ---- tiny bounded formatter: one %s and up to two %d, nothing else ---- */
static void fmt_put(char* out, int* n, const char* s) {
  for (; *s && *n < PK2_TEXT_LEN - 1; s++) out[(*n)++] = *s;
  out[*n] = 0;
}
static void fmt_num(char* out, int* n, int v) {
  char t[6]; int k = 0;
  if (v < 0) v = 0;
  do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 5);
  while (k) { if (*n < PK2_TEXT_LEN - 1) out[(*n)++] = t[--k]; else k--; }
  out[*n] = 0;
}
static void addf(Pk2Report* R, uint8_t cat, uint8_t sev, const char* f, const char* s, int a, int b) {
  char t[PK2_TEXT_LEN]; int n = 0, which = 0;
  t[0] = 0;
  for (; *f; f++) {
    if (f[0] == '%' && f[1] == 's') { fmt_put(t, &n, s ? s : ""); f++; }
    else if (f[0] == '%' && f[1] == 'd') { fmt_num(t, &n, which++ ? b : a); f++; }
    else if (n < PK2_TEXT_LEN - 1) { t[n++] = *f; t[n] = 0; }
  }
  pk2_add(R, cat, sev, t);
}
static void set_origin(Pk2Report* R, uint8_t org, const char* text) {
  int i = 0;
  R->origin = org;
  for (; text[i] && i < PK2_ORIGIN_TEXT_LEN - 1; i++) R->origin_text[i] = text[i];
  R->origin_text[i] = 0;
}

/* ---- derived facts ---- */
static bool in_line_old(uint16_t dex) {
  for (int i = 0; i < 5 && dex; i++) {          /* a line is at most 4 stages deep */
    if (dex <= OLD_DEX_MAX) return true;
    dex = gbl_prevo(dex);
  }
  return false;
}
static bool is_placed(uint16_t d) {
  return d == 144 || d == 145 || d == 146 || d == 150 || d == 243 || d == 244 || d == 245 ||
         d == 249 || d == 250;
}
static uint8_t gen_max_move(const GbEditMon* e) { return gb_max_move(e->gen); }

/* ---- rules ---- */
static void r2_r3_moves(Ctx* c) {
  const GbEditMon* e = c->e;
  for (int i = 0; i < 4; i++) {
    uint8_t m = c->mv[i];
    if (m == 0) continue;                                    /* an empty slot has no PP check */
    if (m > gen_max_move(e)) {
      addf(c->R, PK2_CAT_MOVES, PK2_INVALID, "Not a move of this game: id %d", 0, m, 0);
      continue;                                              /* R2 only: not also R3 or R7 */
    }
    if (gb_get_pp(e, i) > gb_max_pp(e->gen, m, gb_get_ppup(e, i))) {
      if (m <= GEN1_MOVE_MAX && c->old_line)
        addf(c->R, PK2_CAT_MOVES, PK2_INFO, "%s: PP from a battle glitch?", pk_move_name(m), 0, 0);
      else
        addf(c->R, PK2_CAT_MOVES, PK2_SUSPECT, "%s: PP above the maximum", pk_move_name(m), 0, 0);
    }
  }
}
static void r4_r5_level(Ctx* c) {
  if (c->level < 2 || c->level > 100) {
    pk2_add(c->R, PK2_CAT_STRUCT, PK2_SUSPECT, "Level 1 or over 100: a game glitch");
  } else if (gb_level_from_exp(c->dex, gb_get_exp(c->e)) != c->level) {
    addf(c->R, PK2_CAT_STRUCT, PK2_INVALID, "Level %d does not fit its EXP", 0, c->level, 0);
  }
}
static void r6_gaps(Ctx* c) {
  bool dup = false, gap = false, any = false;
  for (int i = 0; i < 4; i++) {
    if (c->mv[i]) { any = true; continue; }
    for (int j = i + 1; j < 4; j++) if (c->mv[j]) gap = true;
  }
  for (int i = 0; i < 4; i++)
    for (int j = i + 1; j < 4; j++) if (c->mv[i] && c->mv[i] == c->mv[j]) dup = true;
  if (dup) {
    if (c->changer) pk2_add(c->R, PK2_CAT_MOVES, PK2_INFO, "The same move twice: a battle glitch?");
    else pk2_add(c->R, PK2_CAT_MOVES, PK2_SUSPECT, "The same move twice");
  }
  if (gap) {
    if (c->old_line || c->dex == DEX_SMEARGLE)
      pk2_add(c->R, PK2_CAT_MOVES, PK2_INFO, "An empty move slot: a battle glitch?");
    else pk2_add(c->R, PK2_CAT_MOVES, PK2_SUSPECT, "An empty slot before a move");
  }
  if (!any) pk2_add(c->R, PK2_CAT_MOVES, PK2_SUSPECT, "It knows no moves");
}
static bool surf_gift(uint16_t dex, uint8_t m) {
  return m == MV_SURF && (dex == DEX_PIKACHU || dex == DEX_RAICHU);
}
static void r7_sources(Ctx* c) {
  bool nosrc[4] = {false, false, false, false};
  int n = 0;
  if (c->changer) return;
  for (int i = 0; i < 4; i++) {
    uint8_t m = c->mv[i];
    if (m == 0 || m > gen_max_move(c->e) || gbl_can_learn(c->dex, m)) continue;
    if (surf_gift(c->dex, m)) {                              /* shown, never counted */
      addf(c->R, PK2_CAT_MOVES, PK2_INFO, "%s: may be an event move", pk_move_name(m), 0, 0);
      c->unk_r7 = true;
    } else { nosrc[i] = true; n++; }
  }
  for (int i = 0; i < 4; i++) {
    if (!nosrc[i]) continue;
    if (n >= 2) {
      addf(c->R, PK2_CAT_MOVES, PK2_SUSPECT, "%s: no way to learn it", pk_move_name(c->mv[i]), 0, 0);
    } else {
      addf(c->R, PK2_CAT_MOVES, PK2_INFO, "%s: may be an event move", pk_move_name(c->mv[i]), 0, 0);
      c->unk_r7 = true;
    }
  }
}
static void r9_catch(Ctx* c) {
  if (c->e->gen == GB_GEN1 && !gbl_catch_ok(c->dex, c->e->rec[R1_CATCH_OFF]))
    pk2_add(c->R, PK2_CAT_MET, PK2_SUSPECT, "Catch rate byte fits no game");
}
static void r10_r11_egg(Ctx* c) {
  if (!c->egg) return;
  if (c->level != 5) pk2_add(c->R, PK2_CAT_EGG, PK2_SUSPECT, "An egg that is not level 5");
  if (c->tables && (gbl_prevo(c->dex) != 0 || !gbl_can_breed(c->dex)))
    pk2_add(c->R, PK2_CAT_EGG, PK2_SUSPECT, "An egg this species cannot come from");
}
static void r12_r13_caught(Ctx* c) {
  uint8_t cl;
  if (!c->e->has_caught || c->e->gen != GB_GEN2) return;     /* Crystal records only */
  cl = gb_get_caught_level(c->e);
  if (cl > c->level) addf(c->R, PK2_CAT_MET, PK2_SUSPECT, "Met at level %d, above its level now", 0, cl, 0);
  if (c->tables && cl == 1 && !gbl_can_breed(c->dex))
    pk2_add(c->R, PK2_CAT_EGG, PK2_SUSPECT, "Hatched, but it cannot breed.");
}
static void r14_dvs(Ctx* c) {
  if (gb_get_dv(c->e, GB_ATK) == 15 && gb_get_dv(c->e, GB_DEF) == 15 &&
      gb_get_dv(c->e, GB_SPE) == 15 && gb_get_dv(c->e, GB_SPC) == 15)
    pk2_add(c->R, PK2_CAT_STRUCT, PK2_INFO, "All four DVs are 15 (1 in 65,536)");
}
static void rule_t(Ctx* c) {
  uint16_t dvs = (uint16_t)((gb_get_dv(c->e, GB_ATK) << 12) | (gb_get_dv(c->e, GB_DEF) << 8) |
                            (gb_get_dv(c->e, GB_SPE) << 4) | gb_get_dv(c->e, GB_SPC));
  c->trade = gbl_is_trade(c->dex, c->e->otname[0], dvs, gb_get_otid(c->e));
}
static void r8_floor(Ctx* c) {
  uint8_t fl;
  if (c->trade || c->dex == DEX_MEW || c->dex == DEX_CELEBI) return;
  fl = gbl_floor(c->dex);
  if (fl == 0 || c->level >= fl) return;
  if (is_placed(c->dex)) {
    addf(c->R, PK2_CAT_MET, PK2_INFO, "Level %d is below %d, the lowest found", 0, c->level, fl);
    c->unk_r8 = true;
  } else {
    addf(c->R, PK2_CAT_MET, PK2_SUSPECT, "Level %d is below %d, the lowest found", 0, c->level, fl);
  }
}
static void pick_origin(Ctx* c) {
  Pk2Report* R = c->R;
  if (!c->tables) set_origin(R, PK2_ORG_NONE, "Some checks are missing in this build");
  else if (c->dex == DEX_MEW || c->dex == DEX_CELEBI) set_origin(R, PK2_ORG_EVENT, "Event Pokemon: not checked");
  else if (c->unk_r7) set_origin(R, PK2_ORG_UNKNOWN, "One move may come from an event");
  else if (c->unk_r8) set_origin(R, PK2_ORG_UNKNOWN, "Lower level than the games give it");
  else if (c->egg) set_origin(R, PK2_ORG_EGG, "Still an egg");
  else if (c->trade) set_origin(R, PK2_ORG_TRADE, "In-game trade");
  else if (c->e->has_caught && c->e->gen == GB_GEN2 && gb_get_caught_level(c->e) == 1 && gbl_can_breed(c->dex))
    set_origin(R, PK2_ORG_HATCHED, "Hatched from an egg");
  else if (is_placed(c->dex)) set_origin(R, PK2_ORG_PLACED, "Special battle");
  else set_origin(R, PK2_ORG_WILD, "Caught, bred or given in the games");
}

void gb_legality_check(const GbEditMon* e, Pk2Report* R) {
  Ctx c;
  if (!R) return;
  memset(R, 0, sizeof *R);
  memset(&c, 0, sizeof c);
  c.tables = gbl_have();
  R->hooks_absent = c.tables ? 0 : (uint8_t)(PK2_HOOK_MOVES | PK2_HOOK_ENCOUNTER);
  if (!e || (e->gen != GB_GEN1 && e->gen != GB_GEN2)) {
    set_origin(R, PK2_ORG_NONE, "Some checks are missing in this build");
    R->grade = pk2_grade_of(R);
    return;
  }
  c.e = e; c.R = R;
  c.dex = gb_get_species_dex(e);
  c.level = gb_get_level(e);
  c.egg = gb_is_egg(e);
  for (int i = 0; i < 4; i++) c.mv[i] = gb_get_move(e, i);
  c.old_line = in_line_old(c.dex);
  c.changer = c.dex == DEX_DITTO || c.dex == DEX_MEW || c.dex == DEX_SMEARGLE;
  if (c.dex == 0) {                                          /* R1: stop here */
    pk2_add(R, PK2_CAT_STRUCT, PK2_SUSPECT, "Not a real Pokemon (a glitch number)");
    R->grade = pk2_grade_of(R);
    return;
  }
  r2_r3_moves(&c);
  r4_r5_level(&c);
  r6_gaps(&c);
  if (c.tables) { r7_sources(&c); r9_catch(&c); }
  r10_r11_egg(&c);
  r12_r13_caught(&c);
  r14_dvs(&c);
  if (c.tables) { rule_t(&c); r8_floor(&c); }
  pick_origin(&c);
  R->grade = pk2_grade_of(R);
}

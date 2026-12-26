/* Does this Pokemon fit a listed event, GameCube gift or Colosseum/XD Pokemon? (B577, plan sections 3, 4, 4a)
 *
 * A row fits on identity first (species or its line, ids, name, language, level met, game, event bit,
 * gender, place or ball); then its random-number method must reproduce the PID and IVs; then every other
 * thing we can read must be explained. Only then does the Pokemon read LEGAL. Every miss is an INFO row:
 * a gap in our facts looks the same as a fake, so nothing here ever accuses.
 *
 * The tables are static and only text and yes/no leave this file, so nothing that makes a Pokemon can use
 * them. RNG call order as described in PKHeX's CommonEvent3.cs, MethodCXD.cs and XDRNG.cs
 * (GPL-3.0-or-later): written fresh, nothing ported.
 *
 * Pure C. No heap, no static buffers. */
#define PK_GIFT_IMPL
#if defined(__GNUC__) && !defined(__clang__)
#define SMALL_FRAME __attribute__((optimize("Os")))
#else
#define SMALL_FRAME
#endif
#include "gift_check.h"
#include "gen3_legality2.h"
#include "gen3_legality_hooks.h"
#include "learnsets2.h"
#include "evolutions.h"
#include "data_tables.h"
#include "origin_pick.h"
#include <string.h>
#include "gift_rows.inc"

/* 1 = a full fit reads LEGAL. 0 = the origin stays EVENT or GC, so the banner is always CANNOT TELL. */
#ifndef GIFT_FIT_IS_LEGAL
#define GIFT_FIT_IS_LEGAL   1
#endif
#ifndef SHADOW_FIT_IS_LEGAL
#define SHADOW_FIT_IS_LEGAL 1
#endif

#define COUNT(a)    ((int)(sizeof(a) / sizeof((a)[0])))
#define LINE_MAX    4        /* longest Gen-3 line is 3; the same bound as gen3_legality_hooks.c */
#define MET_EVENT   0xFFu
#define BALL_POKE   4u
#define SP_SMEARGLE 235u
#define RIBBON_NATIONAL (1u << 24)
#define RIBBONS_NONE    0x78700000u   /* bits 20-22 were never given, 27-30 mean nothing          */
#define SP_METANG_NAT   375u          /* its event rows carry the National Ribbon                  */
#define BALL_SAFARI     5u
#define LANG_EN         2u

/* ---- random numbers -------------------------------------------------------- */
#define G_A    0x41C64E6Du   /* the handheld generator                    */
#define G_C    0x6073u
#define G_AI   0xEEB9EB65u   /* one step back                             */
#define G_CI   0x0A3561A1u
#define X_A    0x000343FDu   /* the GameCube generator                    */
#define X_C    0x00269EC3u
#define X_AI   0xB9B33155u
#define X_CI   0xA170F641u
#define BERRY_SEED_MAX 213u
#define REROLL_MAX 8         /* the kept PID and up to 7 thrown away      */

/* What the Pokemon shows. iv1 = HP/Atk/Def, iv2 = Spe/SpA/SpD, 5 bits each. */
typedef struct { uint32_t pid; uint16_t idx, iv1, iv2; } Want;

static bool shiny(uint32_t pid, uint16_t idx) {
  return ((pid >> 16) ^ (pid & 0xFFFFu) ^ idx) < 8u;
}

static bool ivs_after(uint32_t s, const Want* w) {
  s = s * G_A + G_C;
  if (((s >> 16) & 0x7FFFu) != w->iv1) return false;
  s = s * G_A + G_C;
  return ((s >> 16) & 0x7FFFu) == w->iv2;
}

/* One pass over 65,536: the next state whose high half is `second`, right after a call that returned
 * `first`. Start a pass with .x = a * (first << 16) + c, .left = 0x10000. */
typedef struct { uint32_t x, left; } Pass;

static bool next_state(Pass* p, uint32_t a, uint16_t second, uint32_t* state) {
  while (p->left) {
    uint32_t x = p->x;
    p->x = x + a;
    p->left--;
    if ((x >> 16) == second) { *state = x; return true; }
  }
  return false;
}

/* 16-bit seeds, the PID high half first, after `skip` calls. anti: add 8 when the PID would be shiny. */
static bool __attribute__((noinline)) short_seed(const Want* w, int skip, bool anti, uint32_t* seed) {
  uint32_t a = G_A, c = G_C;
  for (int i = 0; i < skip; i++) { c = c * G_A + G_C; a *= G_A; }
  uint32_t x1 = c, a2 = a * G_A, x2 = c * G_A + G_C;
  for (uint32_t s = 0; s < 0x10000u; s++, x1 += a, x2 += a2) {
    uint32_t p = ((x1 >> 16) << 16) | (x2 >> 16), d = w->pid - p;
    if (d > 8u) continue;
    if (anti && shiny(p, w->idx) ? ((p + 8u) & ~7u) != w->pid : d != 0u) continue;
    if (ivs_after(x2, w)) { *seed = s; return true; }
  }
  return false;
}

/* The gift that is always shiny: seeds 0-213, the low PID half built from the ids. */
static bool __attribute__((noinline)) forced_shiny_seed(const Want* w, uint32_t* seed) {
  for (uint32_t s = 0; s <= BERRY_SEED_MAX; s++) {
    uint32_t x = s * G_A + G_C, hi = x >> 16;
    x = x * G_A + G_C;
    x = x * G_A + G_C;
    uint32_t p = (hi << 16) | ((w->idx ^ hi) & 0xFFF8u) | ((x >> 16) & 7u);
    if (p == w->pid && ivs_after(x, w)) { *seed = s; return true; }
  }
  return false;
}

/* 32-bit seed: the PID high half is mixed with the ids and the low half; the first call is above 7. */
static bool __attribute__((noinline)) xor_seed(const Want* w, uint32_t* seed) {
  uint16_t lo = (uint16_t)w->pid, a = (uint16_t)((w->pid >> 16) ^ lo ^ w->idx);
  if (a < 8u) return false;
  Pass p = { G_A * ((uint32_t)a << 16) + G_C, 0x10000u };
  for (uint32_t c; next_state(&p, G_A, lo, &c);) {
    if (!ivs_after(c, w)) continue;
    *seed = (c * G_AI + G_CI) * G_AI + G_CI;
    return true;
  }
  return false;
}

/* GameCube order: IV, IV, ability, then the PID high then low, with shiny PIDs rolled again when `reroll`. */
static bool __attribute__((noinline)) gc_seed(const Want* w, bool reroll, uint32_t* seed, uint8_t* ability) {
  Pass p = { X_A * (w->pid & 0xFFFF0000u) + X_C, 0x10000u };
  for (uint32_t c; next_state(&p, X_A, (uint16_t)w->pid, &c);) {
    uint32_t s = c * X_AI + X_CI;                          /* state after the PID-high call */
    for (int k = 0; k < REROLL_MAX; k++) {
      uint32_t ab = s * X_AI + X_CI, i2 = ab * X_AI + X_CI, i1 = i2 * X_AI + X_CI;
      if (((i2 >> 16) & 0x7FFFu) == w->iv2 && ((i1 >> 16) & 0x7FFFu) == w->iv1) {
        *seed = i1 * X_AI + X_CI;
        *ability = (uint8_t)((ab >> 16) & 1u);
        return true;
      }
      uint32_t before = ((i2 >> 16) << 16) | (ab >> 16);   /* the pair before, if it was thrown away */
      if (!reroll || !shiny(before, w->idx)) break;
      s = i2;
    }
  }
  return false;
}

/* ---- identity: which compared fields differ -------------------------------- */
enum {
  F_ID = 1 << 0, F_NAME = 1 << 1, F_LANG = 1 << 2, F_LEVEL = 1 << 3, F_GAME = 1 << 4,
  F_EVENT = 1 << 5, F_BALL = 1 << 6, F_GENDER = 1 << 7, F_PLACE = 1 << 8
};

static bool is_disc(const GiftEv* r) {
  return GR_METHOD(r->rule) == GM_GC || GR_METHOD(r->rule) == GM_GC_JP;
}

/* The trainer-name bytes against one listed name, both ending at 0xFF or after 7. */
static bool name_is(const uint8_t* raw, const uint8_t code[7]) {
  for (int i = 0; i < 7; i++) {
    if (raw[i] != code[i]) return false;
    if (code[i] == 0xFFu) return true;
  }
  return true;
}

static uint16_t name_misses(const PkMon* m, const GiftEv* r) {
  uint8_t lang = m->language < 8u ? (uint8_t)(1u << m->language) : 0u;
  if (r->group == GN_NONE)
    return (GR_METHOD(r->rule) == GM_GC_JP && lang != GL_JP) ? F_LANG : 0u;
  bool named = false, both = false, group_lang = false;
  for (int i = 0; i < COUNT(k_gift_names); i++) {
    const GiftName* n = &k_gift_names[i];
    if (n->group != r->group) continue;
    if (n->lang & lang) group_lang = true;
    if (!m->raw || !name_is(m->raw + 0x14, n->code)) continue;
    named = true;
    if (n->lang & lang) both = true;
  }
  if (both) return 0u;
  if (named) return F_LANG;
  return (uint16_t)(F_NAME | (group_lang ? 0u : F_LANG));
}

/* A Pokemon Center New York id: secret id 0 and a trainer id of 1-2999 (PKHeX's range). */
static bool pcny_id(uint32_t ot_id) {
  return ot_id >= 1u && ot_id < 3000u;
}

static inline __attribute__((always_inline)) uint16_t event_misses(const PkMon* m, const GiftEv* r) {
  uint16_t tid = (uint16_t)m->otId, sid = (uint16_t)(m->otId >> 16), miss = name_misses(m, r);
  uint8_t gender = GR_GENDER(r->rule), origin = GR_ORIGIN(r->rule);
  bool game_ok = origin == 0u ? m->metGame == 2u : origin == 1u ? m->metGame == 1u
                 : (m->metGame == 1u || m->metGame == 2u);
  if (r->rule & GR_TIDRANGE) {
    if (!pcny_id(m->otId)) miss |= F_ID;
  } else if (tid != r->tid || (!(r->rule & GR_SIDFREE) && sid != 0u)) {
    miss |= F_ID;
  }
  if (m->metLevel != r->level) miss |= F_LEVEL;
  if (!game_ok) miss |= F_GAME;
  if (((m->ribbons >> 31) != 0u) != ((r->rule & GR_EVENT) != 0u)) miss |= F_EVENT;
  if (gender && m->otGender != gender - 1u) miss |= F_GENDER;
  if (m->pokeball != BALL_POKE) miss |= F_BALL;
  return miss;
}

static bool place_fits(const PkMon* m, const GiftGc* r, uint8_t flags) {
  for (int i = 0; i < 4; i++)
    if (r->place[i] != 0xFFu && r->place[i] == m->metLocation) return true;
  if (flags & GK_MIROR)
    for (int i = 0; i < COUNT(k_gift_miror); i++)
      if (k_gift_miror[i] == m->metLocation) return true;
  return false;
}

static uint16_t gc_misses(const PkMon* m, const GiftGc* r) {
  const GiftKind* k = &k_gift_kinds[r->kind];
  bool level_ok = (k->flags & GK_SPOT) ? (m->metLevel >= 10u && m->metLevel <= r->level)
                                       : m->metLevel == r->level;
  uint16_t miss = 0;
  if (k->tid && (uint16_t)m->otId != k->tid) miss |= F_ID;
  if (!level_ok) miss |= F_LEVEL;
  if ((k->flags & GK_JP) && m->language != 1u) miss |= F_LANG;
  if (((m->ribbons >> 31) != 0u) != ((k->flags & GK_XD) != 0u)) miss |= F_EVENT;
  if (m->otGender != 0u) miss |= F_GENDER;
  if (!place_fits(m, r, k->flags)) miss |= F_PLACE;
  return miss;
}

/* ---- one row that fits on identity ----------------------------------------- */
enum { R_NONE, R_NO_FIT, R_UNREAD, R_UNEXPLAINED, R_FIT };
typedef struct { uint16_t species; uint8_t step, i; } Walk;   /* where the row search stands */

enum { W_ABILITY = 1, W_MOVE = 2, W_LEVEL = 4, W_RIBBON = 8, W_BALL = 16, W_NICK = 32 };

typedef struct {
  uint16_t row_species;      /* internal id of the step of the mon's line that the row names */
  uint16_t national;         /* the row's species                                           */
  uint16_t rule;             /* event rows: GiftEv.rule; GameCube rows: 1 = a trade          */
  uint8_t  flags;            /* GameCube rows: the kind's GK_ bits                          */
  bool     gc;
} Cand;

typedef struct {
  uint32_t seed;
  uint16_t move;             /* first move with no source                                   */
  uint8_t  rank;             /* R_*                                                         */
  uint8_t  why;              /* W_* of an R_UNEXPLAINED row                                 */
  Cand     c;
} Verdict;

/* The hook's working state, in one place so each step below takes one pointer: the steps are called
 * side by side from the hook, which keeps the deepest stack path short. */
typedef struct {
  const PkMon* m;
  const Pk2Facts* f;
  Walk at;
  uint8_t ability;           /* the slot the row's method picks, before the one-ability rule   */
  Verdict now, best;
} Job;

static const uint16_t k_special[5] = { 0, 19 /* Fly */, 57 /* Surf */, 287 /* Refresh */, 180 /* Spite */ };

static bool gc_listed(uint16_t national, bool xd, uint16_t move) {
  uint16_t key = (uint16_t)(national | (xd ? GX : 0u));
  for (int i = 0; i < COUNT(k_gift_moves); i++)
    if (k_gift_moves[i].species == key && k_gift_moves[i].move == move) return true;
  return false;
}

static inline __attribute__((always_inline)) bool move_explained(const PkMon* m, const Pk2Facts* f, const Cand* c, uint16_t mv) {
  uint8_t src = pk2_line_sources(m->species, mv);
  if (src & (LG2_SRC_TMHM | LG2_SRC_TUTOR)) return true;
  if (src & LG2_SRC_LEVELUP) {
    int need = pk2_line_min_levelup(m->species, mv);
    if (need >= 0 && need <= (int)f->level) return true;
  }
  if (c->gc) return pk2_xd_tutor(m->species, mv) || gc_listed(c->national, (c->flags & GK_XD) != 0, mv);
  return GR_SPECIAL(c->rule) && mv == k_special[GR_SPECIAL(c->rule)];
}

/* L5: the first move nothing explains (0 = none). */
static inline __attribute__((always_inline)) uint16_t first_unexplained(const Job* j) {
  const PkMon* m = j->m;
  for (int i = 0; i < 4 && m->species != SP_SMEARGLE; i++)
    if (m->moves[i] && !move_explained(m, j->f, &j->now.c, m->moves[i])) return m->moves[i];
  return 0;
}

/* A gift's trainer is never the player, so no game renames it: an English one shows the name of its own
 * species or of one it evolved from. Other languages have no name table here. */
static bool __attribute__((noinline)) nick_fits(const PkMon* m) {
  uint16_t sp = m->species;
  for (int step = 0; step < LINE_MAX && sp; step++, sp = pk2_preevo(sp)) {
    const char* a = pk_species_name(sp);
    const char* b = m->nickname;
    while (*a && *b == (*a >= 'a' && *a <= 'z' ? *a - 32 : *a)) { a++; b++; }
    if (!*a && !*b) return true;
  }
  return false;
}

/* L4-L8, asked only after the search returned. */
static void __attribute__((noinline)) unexplained(Job* j, uint16_t move) {
  const PkMon* m = j->m;
  const Cand* c = &j->now.c;
  uint8_t why = move ? W_MOVE : 0u;
  uint8_t slot = pk_species_ability(c->row_species, 1) ? j->ability : 0u;
  if (m->abilityNum != slot) why |= W_ABILITY;
  if (c->national != pk_national_no(m->species)) {
    int floor = pk2_evo_floor(m->species);
    if (floor == PK_EVO_NO_DATA || (int)j->f->level < floor) why |= W_LEVEL;
  }
  bool national = c->gc ? (c->flags & GK_SHADOW) != 0 : c->national == SP_METANG_NAT;
  if ((m->ribbons & (RIBBON_NATIONAL | RIBBONS_NONE)) != (national ? RIBBON_NATIONAL : 0u)) why |= W_RIBBON;
  if ((c->flags & GK_BALL) ? m->pokeball != BALL_POKE : c->gc && m->pokeball == BALL_SAFARI) why |= W_BALL;
  if (!c->gc && m->language == LANG_EN && !nick_fits(m)) why |= W_NICK;
  j->now.move = move;
  j->now.why = why;
  j->now.rank = why ? R_UNEXPLAINED : R_FIT;
}

/* L2 and L3: can the row's method have made this PID and these IVs? Fills j->now.seed and j->ability. */
static bool __attribute__((noinline)) rng_fits(Job* j) {
  const PkMon* m = j->m;
  const Pk2Facts* f = j->f;
  Verdict* v = &j->now;
  const Cand* c = &v->c;
  Want w;
  uint8_t method = c->gc ? (uint8_t)GM_GC : (uint8_t)GR_METHOD(c->rule);
  bool gc = c->gc || method == GM_GC_JP;                       /* the GameCube generator          */
  bool reroll = c->gc ? (c->flags & GK_THROW) != 0 : gc || method == GM_GC;
  bool never = c->gc ? reroll : reroll || method == GM_GC || method == GM_ANTI || method == GM_TABLE ||
                                method == GM_XOR;

  w.pid = m->personality;
  w.idx = (uint16_t)(f->tid ^ f->sid);
  w.iv1 = (uint16_t)(m->ivs[0] | (m->ivs[1] << 5) | (m->ivs[2] << 10));
  w.iv2 = (uint16_t)(m->ivs[3] | (m->ivs[4] << 5) | (m->ivs[5] << 10));
  j->ability = (uint8_t)(w.pid & 1u);

  if (never && shiny(w.pid, w.idx)) return false;              /* L2: a PID the game throws away  */
  if (gc || method == GM_GC) return gc_seed(&w, reroll, &v->seed, &j->ability);
  if (method == GM_BERRY) return forced_shiny_seed(&w, &v->seed);
  if (method == GM_XOR) return xor_seed(&w, &v->seed);
  return short_seed(&w, method == GM_TABLE ? 2 : 0, method != GM_KEPT, &v->seed);
}

_Static_assert(COUNT(k_gift_events) < 256 && COUNT(k_gift_gc) < 256, "Walk.i is a byte");

/* The next row of the mon's line that fits on identity, starting after (*step, *i). */
static bool __attribute__((noinline)) next_fit(const PkMon* m, bool gc, Walk* at, Cand* c) {
  int n = gc ? COUNT(k_gift_gc) : COUNT(k_gift_events);
  while (at->species && at->step < LINE_MAX) {
    uint16_t nat = pk_national_no(at->species);
    while (at->i < n) {
      int i = at->i++;
      if ((gc ? k_gift_gc[i].species : k_gift_events[i].species) != nat) continue;
      if (gc ? gc_misses(m, &k_gift_gc[i]) : event_misses(m, &k_gift_events[i])) continue;
      c->row_species = at->species;
      c->national = nat;
      c->rule = gc ? (uint16_t)(k_gift_kinds[k_gift_gc[i].kind].tid != 0u) : k_gift_events[i].rule;
      c->flags = gc ? k_gift_kinds[k_gift_gc[i].kind].flags : 0u;
      c->gc = gc;
      return true;
    }
    at->species = pk2_preevo(at->species);
    at->step++;
    at->i = 0;
  }
  return false;
}

/* ---- the words ------------------------------------------------------------- */
typedef struct { char t[PK2_TEXT_LEN]; int n; } Line;

static void put_c(Line* l, char ch) {
  if (l->n < PK2_TEXT_LEN - 1) l->t[l->n++] = ch;
  l->t[l->n] = 0;
}

static void put_s(Line* l, const char* s) {
  while (*s) put_c(l, *s++);
}

static void put_id(Line* l, uint16_t v) {
  unsigned place = 10000u;
  while (place > 1u && v < place) place /= 10u;
  for (; place; place /= 10u) put_c(l, (char)('0' + (v / place) % 10u));
}

static void put_hex32(Line* l, uint32_t v) {
  for (int sh = 28; sh >= 0; sh -= 4) put_c(l, "0123456789ABCDEF"[(v >> sh) & 0xFu]);
}

/* A trainer name we can draw as it stands. Japanese names never: they decode with loss. */
static bool plain_name(const PkMon* m) {
  if (m->language == 1u || !m->otName[0]) return false;
  for (const char* p = m->otName; *p; p++)
    if (*p < 0x20 || *p > 0x7E) return false;
  return true;
}

static inline __attribute__((always_inline)) void say_origin(const PkMon* m, const Cand* c, uint8_t org, Pk2Report* R) {
  Line l;
  uint8_t method = (uint8_t)GR_METHOD(c->rule);
  l.n = 0;
  if (c->gc) {
    put_s(&l, (c->flags & GK_XD) ? "Fits an XD Pokemon" : "Fits a Colosseum Pokemon");
  } else {
    if (method == GM_GC || method == GM_GC_JP) put_s(&l, "Fits a GameCube gift, id ");
    else {
      put_s(&l, "Fits event: ");
      put_s(&l, plain_name(m) ? m->otName : "Japan");
      put_s(&l, ", id ");
    }
    put_id(&l, (uint16_t)m->otId);
  }
  pk2_set_origin(R, org, l.t);
}

static inline __attribute__((always_inline)) void say_rng(const Verdict* v, Pk2Report* R) {
  Line l;
  l.n = 0;
  if (v->rank == R_UNREAD) {
    put_s(&l, v->c.gc ? "This Pokemon's RNG is not checked" : "This event's RNG is not checked");
  } else {
    put_s(&l, v->c.gc ? "GameCube RNG " : "Event RNG ");
    if (v->rank == R_NO_FIT) put_s(&l, "does not fit");
    else { put_s(&l, "fits, seed "); put_hex32(&l, v->seed); }
  }
  pk2_add(R, PK2_CAT_PID, PK2_INFO, l.t);
}

static inline __attribute__((always_inline)) void say_why(const Verdict* v, uint8_t lang, Pk2Report* R) {
  if (v->why & W_ABILITY) pk2_add(R, PK2_CAT_STRUCT, PK2_INFO, "Ability slot not explained");
  if (v->why & W_MOVE) {
    Line l;
    l.n = 0;
    put_s(&l, "Move not checked: ");
    put_s(&l, pk_move_name(v->move));
    pk2_add(R, PK2_CAT_MOVES, PK2_INFO, l.t);
  }
  if (v->why & W_LEVEL) pk2_add(R, PK2_CAT_MET, PK2_INFO, "Level is low for this evolution");
  if (v->why & W_RIBBON) pk2_add(R, PK2_CAT_FLAGS, PK2_INFO, "Ribbons not explained");
  if (v->why & W_BALL) pk2_add(R, PK2_CAT_MET, PK2_INFO, "Ball not explained");
  if (v->why & W_NICK) pk2_add(R, PK2_CAT_STRUCT, PK2_INFO, "Nickname not explained");
  if (v->rank != R_FIT) return;
  pk2_add(R, PK2_CAT_MET, PK2_INFO, "Fits the list. This is not proof.");
  if (v->c.flags & GK_SHADOW) pk2_add(R, PK2_CAT_MET, PK2_INFO, "Not checked: trainer's other Pokemon");
  if (v->c.gc ? v->c.rule != 0u : GR_METHOD(v->c.rule) == GM_GC || GR_METHOD(v->c.rule) == GM_GC_JP)
    pk2_add(R, PK2_CAT_MET, PK2_INFO, "Not checked: trainer name");
  if (!v->c.gc && lang != LANG_EN) pk2_add(R, PK2_CAT_MET, PK2_INFO, "Not checked: nickname");
}

/* ---- the hook -------------------------------------------------------------- */
/* Writes what the best row says. Without the search only the origin line, and false. */
SMALL_FRAME static bool __attribute__((noinline)) report(const Job* j, uint8_t flags, Pk2Report* R) {
  const Verdict* v = &j->best;
  uint8_t unproven = j->f->is_gc ? PK2_ORG_GC : PK2_ORG_EVENT;
  if (!(flags & PK2_RUN_PIDIV)) { say_origin(j->m, &j->now.c, unproven, R); return false; }
  bool legal = v->rank == R_FIT && ((v->c.flags & GK_SHADOW) ? SHADOW_FIT_IS_LEGAL : GIFT_FIT_IS_LEGAL);
  say_origin(j->m, &v->c, legal ? (uint8_t)PK2_ORG_GIFT_FIT : unproven, R);
  say_rng(v, R);
  say_why(v, j->m->language, R);
  R->pidiv_ran = 1;
  return true;
}

/* The New York rule row: a gift trainer's id and name on a species the list has no New York row for. It
 * names the fit and no more; the species is not checked, so the origin stays EVENT (never PK2_ORG_GIFT_FIT). */
static void __attribute__((noinline)) pcny_rule(const PkMon* m, Pk2Report* R) {
  if (!m->raw || !pcny_id(m->otId) || m->language != 2u || (m->metGame != 1u && m->metGame != 2u)) return;
  bool named = false;
  for (int i = 0; i < COUNT(k_gift_names); i++)
    if (k_gift_names[i].group == GN_PCNY_BCD && name_is(m->raw + 0x14, k_gift_names[i].code)) named = true;
  if (!named) return;
  uint16_t sp = m->species;
  for (int step = 0; step < LINE_MAX && sp; step++, sp = pk2_preevo(sp)) {
    uint16_t nat = pk_national_no(sp);
    for (int i = 0; i < COUNT(k_gift_events); i++)
      if (k_gift_events[i].species == nat && (k_gift_events[i].rule & GR_TIDRANGE)) return;
  }
  pk2_set_origin(R, PK2_ORG_EVENT, "PCNY id and name. Species not checked");
}

/* Kept small: the move check is inlined here, so hook + move lookup is no deeper than it must be. */
SMALL_FRAME bool pk2_hook_gift(const PkMon* m, const Pk2Facts* f, uint8_t flags, Pk2Report* R) {
  if (f->is_egg || (!f->is_gc && m->metLocation != MET_EVENT)) return false;
  Job j = { m, f, { m->species, 0, 0 }, 0, { 0 }, { 0 } };
  bool any = false;
  while (j.best.rank != R_FIT && next_fit(m, f->is_gc, &j.at, &j.now.c)) {  /* every row, best kept */
    any = true;
    if (!(flags & PK2_RUN_PIDIV)) break;
    bool unread = j.now.c.gc ? (j.now.c.flags & GK_UNREAD) != 0
                             : GR_METHOD(j.now.c.rule) == GM_UNREAD || GR_METHOD(j.now.c.rule) == GM_UNREAD_NS;
    j.now.rank = unread ? R_UNREAD : R_NO_FIT;
    j.now.why = 0;
    if (!unread && rng_fits(&j)) unexplained(&j, first_unexplained(&j));    /* L4-L8 after the search */
    if (j.now.rank > j.best.rank) j.best = j.now;
  }
  if (!any) {                                  /* only after every listed row failed on its fields */
    pcny_rule(m, R);
    return false;
  }
  return report(&j, flags, R);
}

/* ---- event-egg moves ------------------------------------------------------- */
bool pk2_gift_egg_move(uint16_t species, uint16_t move) {
  for (int step = 0; step < LINE_MAX && species; step++, species = pk2_preevo(species)) {
    uint16_t nat = pk_national_no(species);
    for (int i = 0; i < COUNT(k_gift_egg); i++)
      if (k_gift_egg[i].species == nat && k_gift_egg[i].move == move) return true;
  }
  return false;
}

/* ---- the pick lines -------------------------------------------------------- */
#define FIELD_LINES(f) { f " does not fit that event.", f " does not fit that gift." }

/* The line naming the single field that keeps an event row of this species from fitting; NULL if the
 * miss is not one such field. */
static const char* field_line(uint16_t miss, bool disc) {
  static const struct { uint16_t bit; const char* text[2]; } k_field[] = {
    { F_ID,     FIELD_LINES("Trainer id") },     { F_NAME,   FIELD_LINES("Trainer name") },
    { F_LEVEL,  FIELD_LINES("Level") },          { F_LANG,   FIELD_LINES("Language") },
    { F_GAME,   FIELD_LINES("Game") },           { F_EVENT,  FIELD_LINES("Event mark") },
    { F_BALL,   FIELD_LINES("Ball") },           { F_GENDER, FIELD_LINES("Trainer gender") },
  };
  for (int i = 0; i < COUNT(k_field); i++)
    if (miss == k_field[i].bit) return k_field[i].text[disc ? 1 : 0];
  return 0;
}

/* Did the report's own search refuse the listed row? (The words are say_rng's.) */
static bool rng_refused(const Pk2Report* R) {
  for (int i = 0; R && i < R->n; i++)
    if (!strcmp(R->row[i].text, "Event RNG does not fit") ||
        !strcmp(R->row[i].text, "GameCube RNG does not fit")) return true;
  return false;
}

static const char* event_pick_line(const PkMon* m, bool disc, const Pk2Report* R) {
  const char* off = 0;
  bool gift = false;        /* "Official event" picked on a Pokemon that fits a GameCube gift */
  uint16_t sp = m->species;
  for (int step = 0; step < LINE_MAX && sp && m->metLocation == MET_EVENT; step++, sp = pk2_preevo(sp)) {
    uint16_t nat = pk_national_no(sp);
    for (int i = 0; i < COUNT(k_gift_events); i++) {
      const GiftEv* r = &k_gift_events[i];
      if (r->species != nat) continue;
      if (is_disc(r) != disc) {
        if (!disc && !event_misses(m, r)) gift = true;
        continue;
      }
      uint16_t miss = event_misses(m, r);
      if (!miss && rng_refused(R))
        return disc ? "Fits a listed gift, but not its RNG." : "Fits a listed event, but not its RNG.";
      if (!miss) return disc ? "Fits a GameCube gift." : "Fits an event on the list.";
      if (!off) off = field_line(miss, disc);
    }
  }
  if (gift) return rng_refused(R) ? "On the gift list, not an event." : "Fits a GameCube gift, not an event.";
  if (off) return off;
  if (disc) return "Not a GameCube gift PokeDNA knows.";
  return (m->ribbons >> 31) ? "Event mark found. Not on the list." : "No event mark found. Not on the list.";
}

static const char* gc_pick_line(const PkMon* m, bool xd, const Pk2Report* R) {
  Walk at = { m->species, 0, 0 };
  Cand c;
  bool other = false;
  while (m->metGame == 15u && next_fit(m, true, &at, &c)) {
    if (((c.flags & GK_XD) != 0) == xd) {
      if (rng_refused(R)) return xd ? "Fits an XD Pokemon, but not its RNG." : "Fits a Colosseum Pokemon, not its RNG.";
      return xd ? "Fits an XD Pokemon." : "Fits a Colosseum Pokemon.";
    }
    other = true;
  }
  if (other && rng_refused(R)) return xd ? "On the Colosseum list, not XD." : "On the XD list, not Colosseum.";
  if (other) return xd ? "Fits Colosseum, not XD." : "Fits XD, not Colosseum.";
  return xd ? "Not on the XD list." : "Not on the Colosseum list.";
}

const char* pk2_gift_pick_line(const PkMon* m, uint8_t pick, const Pk2Report* R) {
  if (!m || m->isEgg) return 0;
  switch (pick) {
    case OP_COLOSSEUM:      return gc_pick_line(m, false, R);
    case OP_XD:             return gc_pick_line(m, true, R);
    case OP_OFFICIAL_EVENT: return event_pick_line(m, false, R);
    case OP_BONUS_DISC:     return event_pick_line(m, true, R);
    case OP_BOX_EGG:        return m->metLevel == 0 ? "Hatched, so it can fit. Eggs are not listed." : 0;
    default:                return 0;
  }
}

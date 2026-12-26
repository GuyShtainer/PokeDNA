/* Host test for the listed event and Colosseum/XD check (source/gift_check.c, B577).
 *   cc -std=c11 -O2 -I source tests/host_gift_check_test.c source/gen3_legality_hooks.c source/gen3_legality2.c source/learnsets2.c source/encounters.c source/statics.c source/evolutions.c source/ingame_trades.c source/gen3_pidiv.c source/gen3_legality_avail.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_edit.c source/gen3_daycare.c source/data_tables.c source/ui_font.c -o /tmp/hgc && /tmp/hgc
 *
 * gift_check.c is #included to see its static rows; it is not on the link line. The Pokemon are made by
 * forward generators written here from plan section 4 (not by the searches under test), with fixed seeds.
 * Proven: T1 every row is found and every checked method finds its own Pokemon; T3 one wrong field stops
 * the fit and the pick names it; T3b each LEGAL condition stops LEGAL alone; T4 one flipped IV bit does.
 * T2 no listed Pokemon is accused by the whole checker; T7 the RNG row is written once; T12 the conditions
 * one wrong token would drop; T13 the typed rows against pinned sums.
 * A second build with -DGIFT_FIT_IS_LEGAL=0 -DSHADOW_FIT_IS_LEGAL=0 must pass too (run by hand).
 * Not proven here: that the rows or the methods match a game. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../source/gift_check.c"
#include "gen3_edit.h"
#include "gen3_box.h"

static int g_fail, g_checks;
#define CHECK(x, ...) do { g_checks++; if (!(x)) { g_fail++; if (g_fail < 40) { printf("FAIL line %d: ", __LINE__); \
  printf(__VA_ARGS__); printf("\n"); } } } while (0)

static uint16_t internal_of(uint16_t nat) {
  for (uint16_t s = 1; s <= 411; s++)
    if (pk_national_no(s) == nat) return s;
  printf("no internal id for %u\n", nat);
  exit(2);
}

/* ---- a Pokemon under construction ------------------------------------------ */
typedef struct {
  uint16_t species, tid, sid;               /* species = internal */
  uint8_t  level, met_level, met_game, met_loc, ball, gender, lang, ability;
  uint8_t  name[7];
  uint32_t pid, seed, ribbons;
  uint8_t  iv[6];
  uint16_t moves[4];
} Spec;

typedef struct {
  uint8_t rec[80];
  PkMon m;
  Pk2Facts f;
  Pk2Report r;
  bool said;
} Mon;

static void build(const Spec* s, Mon* o) {
  uint8_t base[80];
  char nick[11] = { 0 };                 /* as a gift comes: its species name in capitals */
  const char* sn = pk_species_name(s->species);
  for (int i = 0; i < 10 && sn[i]; i++) nick[i] = (sn[i] >= 'a' && sn[i] <= 'z') ? (char)(sn[i] - 32) : sn[i];
  gen3_build_mon(s->species, s->level, s->pid, ((uint32_t)s->sid << 16) | s->tid, nick, 3, base);
  EditMon e;
  gen3_edit_load(base, false, &e);
  em_set_pid(&e, s->pid);
  for (int i = 0; i < 6; i++) em_set_iv(&e, i, s->iv[i]);
  for (int i = 0; i < 4; i++) em_set_move(&e, i, s->moves[i]);
  em_set_ability(&e, s->ability);
  em_set_ball(&e, s->ball);
  em_set_metloc(&e, s->met_loc);
  em_set_metlevel(&e, s->met_level);
  em_set_metgame(&e, s->met_game);
  em_set_level(&e, s->level);
  gen3_edit_commit(&e, o->rec);
  o->rec[0x12] = s->lang;
  memcpy(o->rec + 0x14, s->name, 7);
  memset(&o->m, 0, sizeof o->m);
  if (!pk_decode_mon(o->rec, false, &o->m)) { printf("decode failed\n"); exit(2); }
  o->m.otGender = s->gender;          /* no setter for these two: set on the decoded record */
  o->m.ribbons = s->ribbons;
  o->said = false;
}

/* Facts exactly as pk_check_legality2_ex fills them. */
static void facts(Mon* o) {
  const PkMon* m = &o->m;
  o->f.growth = pk_species_growth(m->species);
  o->f.level = m->isParty ? m->level : pk_level_from_exp(o->f.growth, m->experience);
  o->f.tid = (uint16_t)m->otId;
  o->f.sid = (uint16_t)(m->otId >> 16);
  o->f.language = m->language;
  o->f.species_ok = true;
  o->f.is_egg = m->isEgg;
  o->f.is_hatched = !m->isEgg && m->metLevel == 0;
  o->f.is_gc = m->metGame == 15;
  o->f.fateful = (m->ribbons >> 31) & 1;
  o->f.pidiv_exempt = o->f.is_egg || o->f.is_hatched || o->f.is_gc;
}

static void hook(Mon* o, uint8_t flags) {
  facts(o);
  memset(&o->r, 0, sizeof o->r);
  o->said = pk2_hook_gift(&o->m, &o->f, flags, &o->r);
}

static void run(const Spec* s, Mon* o) { build(s, o); hook(o, PK2_RUN_PIDIV); }

static const char* row_of(const Pk2Report* r, int cat) {
  for (int i = 0; i < r->n; i++)
    if (r->row[i].cat == cat) return r->row[i].text;
  return "";
}

static bool has_row(const Pk2Report* r, const char* text) {
  for (int i = 0; i < r->n; i++)
    if (!strcmp(r->row[i].text, text)) return true;
  return false;
}

static int pid_rows(const Pk2Report* r) {
  int n = 0;
  for (int i = 0; i < r->n; i++) n += r->row[i].cat == PK2_CAT_PID;
  return n;
}

static int pid_rows(const Pk2Report* r);
static bool has_row(const Pk2Report* r, const char* text);

/* "Fits" = the full fit (plan 4a). Its origin and grade follow the two switches: with a switch 0 the
 * Pokemon stays at EVENT or GC, and the banner reads CANNOT TELL. */
static bool is_legal(const Mon* o) {
  bool fits = has_row(&o->r, "Fits the list. This is not proof.");
  bool on = has_row(&o->r, "Not checked: trainer's other Pokemon") ? SHADOW_FIT_IS_LEGAL : GIFT_FIT_IS_LEGAL;
  uint8_t unproven = o->f.is_gc ? PK2_ORG_GC : PK2_ORG_EVENT;
  if ((o->r.origin == PK2_ORG_GIFT_FIT) != (fits && on)) {
    g_checks++;
    g_fail++;
    printf("FAIL origin %d against fits %d, switch %d, unproven %d\n", o->r.origin, fits, on, unproven);
  }
  return fits;
}

/* ---- forward generators (plan section 4) ----------------------------------- */
static uint16_t g_next(uint32_t* s) { *s = *s * 0x41C64E6Du + 0x6073u; return (uint16_t)(*s >> 16); }
static uint16_t x_next(uint32_t* s) { *s = *s * 0x000343FDu + 0x00269EC3u; return (uint16_t)(*s >> 16); }
static bool gen_shiny(uint32_t pid, uint16_t idx) { return ((pid >> 16) ^ (pid & 0xFFFF) ^ idx) < 8; }

static void ivs_into(uint16_t a, uint16_t b, uint8_t iv[6]) {
  for (int i = 0; i < 3; i++) { iv[i] = (a >> (5 * i)) & 31; iv[3 + i] = (b >> (5 * i)) & 31; }
}

static uint32_t gen_short(uint32_t seed, int skip, bool anti, uint16_t idx, uint8_t iv[6], bool* plus8) {
  uint32_t s = seed;
  for (int i = 0; i < skip; i++) g_next(&s);
  uint32_t pid = (uint32_t)g_next(&s) << 16;
  pid |= g_next(&s);
  *plus8 = anti && gen_shiny(pid, idx);
  if (*plus8) pid = (pid + 8) & ~7u;
  uint16_t a = g_next(&s) & 0x7FFF, b = g_next(&s) & 0x7FFF;
  ivs_into(a, b, iv);
  return pid;
}

static uint32_t gen_forced(uint32_t seed, uint16_t idx, uint8_t iv[6]) {
  uint32_t s = seed;
  uint16_t a = g_next(&s);
  g_next(&s);
  uint16_t b = g_next(&s);
  uint32_t pid = ((uint32_t)a << 16) | ((idx ^ a) & 0xFFF8) | (b & 7);
  uint16_t i1 = g_next(&s) & 0x7FFF, i2 = g_next(&s) & 0x7FFF;
  ivs_into(i1, i2, iv);
  return pid;
}

/* The first call must be above 7; `shown` is the state right before it. */
static uint32_t gen_xor(uint32_t seed, uint16_t idx, uint8_t iv[6], uint32_t* shown) {
  uint32_t s = seed, before;
  uint16_t a;
  do { before = s; a = g_next(&s); } while (a < 8);
  uint16_t b = g_next(&s);
  uint32_t pid = ((uint32_t)(a ^ b ^ idx) << 16) | b;
  uint16_t i1 = g_next(&s) & 0x7FFF, i2 = g_next(&s) & 0x7FFF;
  ivs_into(i1, i2, iv);
  *shown = before;
  return pid;
}

static uint32_t gen_gc(uint32_t seed, bool reroll, uint16_t idx, uint8_t iv[6], uint8_t* ability, int* thrown) {
  uint32_t s = seed;
  uint16_t i1 = x_next(&s) & 0x7FFF, i2 = x_next(&s) & 0x7FFF;
  *ability = x_next(&s) & 1;
  uint32_t pid;
  *thrown = 0;
  for (;;) {
    pid = (uint32_t)x_next(&s) << 16;
    pid |= x_next(&s);
    if (!reroll || !gen_shiny(pid, idx)) break;
    ++*thrown;
  }
  ivs_into(i1, i2, iv);
  return pid;
}

/* A seed whose first `want` PIDs are all shiny for one trainer id (idx is chosen from the first one).
 * want == 0: any seed. Every further shiny PID costs about 8,192 times more, so 3 is the most asked. */
static uint32_t gc_seed_with(int want, uint32_t from, uint16_t* idx) {
  for (uint32_t seed = from;; seed++) {
    uint32_t s = seed, pid = 0;
    x_next(&s); x_next(&s); x_next(&s);
    int n = 0;
    for (;; n++) {
      pid = (uint32_t)x_next(&s) << 16;
      pid |= x_next(&s);
      if (n == 0) *idx = want ? (uint16_t)((pid >> 16) ^ pid) : (uint16_t)0x1234;
      if (!gen_shiny(pid, *idx) || n > want) break;
    }
    if (n == want) return seed;
  }
}

/* Same with the trainer ids fixed (the disc gifts). */
static uint32_t gc_seed_fixed(int want, uint32_t from, uint16_t idx) {
  for (uint32_t seed = from;; seed++) {
    uint32_t s = seed;
    x_next(&s); x_next(&s); x_next(&s);
    int n = 0;
    for (; n <= want; n++) {
      uint32_t pid = (uint32_t)x_next(&s) << 16;
      pid |= x_next(&s);
      if (!gen_shiny(pid, idx)) break;
    }
    if (n == want) return seed;
  }
}

/* ---- a Pokemon that fits a row --------------------------------------------- */
typedef struct { bool plus8, kept_shiny; int thrown; uint32_t shown; bool checked, gc; } Gen;

static int lang_of(uint8_t bits) {
  for (int i = 0; i < 8; i++)
    if (bits & (1u << i)) return i;
  return 2;
}

static void text_name(Spec* s, const char* txt) {
  memset(s->name, 0xFF, 7);
  for (int i = 0; txt[i] && i < 7; i++) s->name[i] = gen3_encode_char(txt[i]);
}

/* `name_i`: which of the group's listed names to use (0 = the first). `seed` steers the generator. */
static Gen fit_event(const GiftEv* r, uint32_t seed, int want_thrown, Spec* s) {
  Gen g = { 0 };
  uint8_t method = GR_METHOD(r->rule);
  memset(s, 0, sizeof *s);
  s->species = internal_of(r->species);
  s->tid = (r->rule & GR_TIDRANGE) ? (uint16_t)(1u + seed % 2999u) : r->tid;
  s->sid = (r->rule & GR_SIDFREE) ? 0x5A5A : 0;
  text_name(s, "ASH");
  s->lang = method == GM_GC_JP ? 1 : 2;
  for (int i = 0; i < COUNT(k_gift_names) && r->group != GN_NONE; i++) {
    if (k_gift_names[i].group != r->group) continue;
    memcpy(s->name, k_gift_names[i].code, 7);
    s->lang = (uint8_t)lang_of(k_gift_names[i].lang);
    break;
  }
  s->level = r->level ? r->level : 5;
  s->met_level = r->level;
  s->met_game = GR_ORIGIN(r->rule) == 1 ? 1 : 2;
  s->met_loc = MET_EVENT;
  s->ball = BALL_POKE;
  s->gender = GR_GENDER(r->rule) == 2 ? 1 : 0;
  s->ribbons = ((r->rule & GR_EVENT) ? 0x80000000u : 0) | (r->species == 375 ? RIBBON_NATIONAL : 0);
  uint16_t idx = (uint16_t)(s->tid ^ s->sid);
  g.checked = method != GM_UNREAD && method != GM_UNREAD_NS;
  g.shown = seed & 0xFFFF;
  bool anti = method == GM_ANTI || method == GM_TABLE;
  if (method == GM_GC || method == GM_GC_JP) {
    uint32_t sd = want_thrown ? gc_seed_fixed(want_thrown, seed, idx) : seed;
    uint8_t ab;
    s->pid = gen_gc(sd, true, idx, s->iv, &ab, &g.thrown);
    g.shown = sd;
  } else if (method == GM_BERRY) {
    g.shown = seed % 214;
    s->pid = gen_forced(g.shown, idx, s->iv);
    g.kept_shiny = gen_shiny(s->pid, idx);
  } else if (method == GM_XOR) {
    s->pid = gen_xor(seed * 0x9E3779B1u, idx, s->iv, &g.shown);
  } else {
    s->pid = gen_short(g.shown, method == GM_TABLE ? 2 : 0, anti, idx, s->iv, &g.plus8);
    g.kept_shiny = gen_shiny(s->pid, idx);
  }
  s->ability = pk_species_ability(s->species, 1) ? (uint8_t)(s->pid & 1) : 0;
  if (method == GM_GC || method == GM_GC_JP) {
    uint8_t ab;
    uint8_t scratch[6];
    int th;
    (void)gen_gc(g.shown, true, idx, scratch, &ab, &th);
    s->ability = pk_species_ability(s->species, 1) ? ab : 0;
  }
  return g;
}

static Gen fit_gc(const GiftGc* r, uint32_t seed, int want_thrown, Spec* s) {
  const GiftKind* k = &k_gift_kinds[r->kind];
  Gen g = { 0 };
  g.gc = true;
  memset(s, 0, sizeof *s);
  s->species = internal_of(r->species);
  bool reroll = (k->flags & GK_THROW) != 0;
  uint16_t idx = 0;
  uint32_t sd = seed;
  if (want_thrown) sd = gc_seed_with(want_thrown, seed, &idx);
  s->sid = 0x2222;
  s->tid = k->tid ? k->tid : (uint16_t)(want_thrown ? idx ^ s->sid : 0x1357);
  if (want_thrown) s->sid = (uint16_t)(idx ^ s->tid);
  idx = (uint16_t)(s->tid ^ s->sid);
  text_name(s, "WES");
  s->lang = (k->flags & GK_JP) ? 1 : 2;
  s->level = r->level;
  s->met_level = r->level;
  s->met_game = 15;
  s->met_loc = r->place[0];
  s->ball = BALL_POKE;
  s->ribbons = ((k->flags & GK_XD) ? 0x80000000u : 0) | ((k->flags & GK_SHADOW) ? RIBBON_NATIONAL : 0);
  g.checked = !(k->flags & GK_UNREAD);
  g.shown = sd;
  uint8_t ab;
  s->pid = gen_gc(sd, reroll, idx, s->iv, &ab, &g.thrown);
  g.kept_shiny = gen_shiny(s->pid, idx);
  s->ability = pk_species_ability(s->species, 1) ? ab : 0;
  return g;
}

/* The seed printed on the PID row. */
static uint32_t row_seed(const Pk2Report* r) {
  const char* t = row_of(r, PK2_CAT_PID);
  const char* p = strstr(t, "seed ");
  return p ? (uint32_t)strtoul(p + 5, NULL, 16) : 0xDEADBEEFu;
}

/* ---- T1 -------------------------------------------------------------------- */
static int t_plus8, t_thrown1, t_thrown2, t_thrown3, t_forced, t_kept_shiny, t_checked, t_unread, t_seed_same;

static void t1_one(const Spec* s, const Gen* g, uint8_t unproven, const char* what, int i) {
  Mon o;
  run(s, &o);
  CHECK(o.said, "%s %d: no row found (species %u)", what, i, s->species);
  if (!o.said) return;
  CHECK(pid_rows(&o.r) == 1 && o.r.pidiv_ran == 1, "%s %d: one PID row and pidiv_ran", what, i);
  if (g->checked) {
    t_checked++;
    CHECK(is_legal(&o), "%s %d sp %u tid %u pid %08X: not LEGAL: '%s' / '%s' / '%s'", what, i, s->species, s->tid,
          s->pid, o.r.origin_text, row_of(&o.r, PK2_CAT_PID), o.r.n > 1 ? o.r.row[1].text : "");
    CHECK(has_row(&o.r, "Fits the list. This is not proof."), "%s %d: no 'not proof' row", what, i);
    if (row_seed(&o.r) == g->shown) t_seed_same++;
    else {                              /* another seed can give the same Pokemon; it must still be rare */
      printf("note %s %d: seed %08X, generator %08X\n", what, i, row_seed(&o.r), g->shown);
    }
  } else {
    t_unread++;
    CHECK(o.r.origin == unproven, "%s %d: an unchecked method must not be LEGAL", what, i);
    CHECK(strstr(row_of(&o.r, PK2_CAT_PID), "RNG is not checked") != NULL, "%s %d: '%s'", what, i,
          row_of(&o.r, PK2_CAT_PID));
  }
  for (int k = 0; k < o.r.n; k++) CHECK(o.r.row[k].sev == PK2_INFO, "%s %d: row '%s' is not INFO", what, i, o.r.row[k].text);

  /* without the search: false, no PID row, the origin line at the unproven rank */
  Mon q;
  build(s, &q);
  hook(&q, 0);
  CHECK(!q.said && q.r.n == 0 && q.r.origin == unproven && q.r.origin_text[0] == 'F', "%s %d: quick pass '%s'", what, i,
        q.r.origin_text);
}

static void t1(void) {
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    const GiftEv* r = &k_gift_events[i];
    uint8_t method = GR_METHOD(r->rule);
    Spec s;
    Gen g;
    uint32_t seed = 0x1234u + (uint32_t)i * 37u;
    int want = (method == GM_GC || method == GM_GC_JP) && i % 2 == 0 ? 1 : 0;
    g = fit_event(r, seed, want, &s);
    if ((method == GM_ANTI || method == GM_TABLE) && i % 4 == 0) {   /* go looking for a "+8" Pokemon */
      for (uint32_t n = 0; n < 0x10000u && !g.plus8; n++) g = fit_event(r, seed + n, 0, &s);
    }
    if (method == GM_KEPT)                                         /* and for a shiny one that is kept */
      for (uint32_t n = 0; n < 0x10000u && !g.kept_shiny; n++) g = fit_event(r, seed + n, 0, &s);
    t_plus8 += g.plus8;
    t_thrown1 += g.thrown == 1;
    t_forced += method == GM_BERRY && g.kept_shiny;
    t_kept_shiny += method == GM_KEPT && g.kept_shiny;
    t1_one(&s, &g, PK2_ORG_EVENT, "event", i);
  }
  for (int i = 0; i < COUNT(k_gift_gc); i++) {
    const GiftGc* r = &k_gift_gc[i];
    Spec s;
    bool throws = (k_gift_kinds[r->kind].flags & GK_THROW) != 0;
    int want = !throws ? 0 : i == 0 ? 3 : i == 1 || i == 3 ? 2 : i % 3 == 0 ? 1 : 0;
    Gen g = fit_gc(r, 0x0BADC0DEu + (uint32_t)i * 101u, want, &s);
    CHECK(g.thrown == want || !throws || want == 0, "gc %d: asked %d thrown away, got %d", i, want, g.thrown);
    t_thrown1 += g.thrown == 1;
    t_thrown2 += g.thrown == 2;
    t_thrown3 += g.thrown == 3;
    t1_one(&s, &g, PK2_ORG_GC, "gc", i);
  }
  printf("T1: %d rows (%d events, %d GameCube): %d checked and LEGAL paths, %d unchecked; '+8' %d, thrown away 1: %d,"
         " 2: %d, 3: %d, forced shiny %d, kept shiny %d; seed equal to the generator's %d\n",
         COUNT(k_gift_events) + COUNT(k_gift_gc), COUNT(k_gift_events), COUNT(k_gift_gc), t_checked, t_unread, t_plus8,
         t_thrown1, t_thrown2, t_thrown3, t_forced, t_kept_shiny, t_seed_same);
  CHECK(t_plus8 > 0 && t_kept_shiny > 0 && t_thrown1 > 0 && t_thrown2 > 0 && t_thrown3 > 0 && t_forced > 0, "a case did not occur");
}

/* ---- finding rows by property ---------------------------------------------- */
static int event_rows_of(uint16_t nat) {
  int n = 0;
  for (int i = 0; i < COUNT(k_gift_events); i++) n += k_gift_events[i].species == nat;
  return n;
}

static int gc_rows_of(uint16_t nat) {
  int n = 0;
  for (int i = 0; i < COUNT(k_gift_gc); i++) n += k_gift_gc[i].species == nat;
  return n;
}

static const GiftEv* ev_row(uint16_t nat, uint16_t tid) {
  for (int i = 0; i < COUNT(k_gift_events); i++)
    if (k_gift_events[i].species == nat && (!tid || k_gift_events[i].tid == tid)) return &k_gift_events[i];
  printf("no event row %u %u\n", nat, tid);
  exit(2);
}

static const GiftGc* gc_row(uint16_t nat, uint8_t kind) {
  for (int i = 0; i < COUNT(k_gift_gc); i++)
    if (k_gift_gc[i].species == nat && k_gift_gc[i].kind == kind) return &k_gift_gc[i];
  printf("no gc row %u %u\n", nat, kind);
  exit(2);
}

/* The only row of its species, not an unchecked method, with a listed name and a fixed gender. */
static const GiftEv* lone_event(bool gender, bool single_lang) {
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    const GiftEv* r = &k_gift_events[i];
    uint8_t method = GR_METHOD(r->rule);
    if (event_rows_of(r->species) != 1 || gc_rows_of(r->species) || method >= GM_GC) continue;
    if (GR_ORIGIN(r->rule) == 2 || (r->rule & GR_SIDFREE)) continue;
    if (gender && !GR_GENDER(r->rule)) continue;
    if (r->group == GN_NONE) continue;
    if (single_lang) {
      uint8_t all = 0;
      for (int k = 0; k < COUNT(k_gift_names); k++)
        if (k_gift_names[k].group == r->group) all |= k_gift_names[k].lang;
      if (all & (all - 1)) continue;
    }
    return r;
  }
  return NULL;
}

/* ---- T3: one wrong field --------------------------------------------------- */
static void t3_bad(const Spec* s, uint8_t pick, const char* want, const char* what) {
  Mon o;
  run(s, &o);
  CHECK(!o.said && o.r.origin == 0 && o.r.n == 0, "T3 %s: still fits: '%s'", what, o.r.origin_text);
  const char* line = pk2_gift_pick_line(&o.m, pick, &o.r);
  CHECK(line && !strcmp(line, want), "T3 %s: pick '%s', wanted '%s'", what, line ? line : "(null)", want);
}

static void t3(void) {
  const GiftEv* r = lone_event(false, true);
  const GiftEv* rg = ev_row(375, 2005);      /* both Metang rows are male */
  CHECK(r != NULL, "no lone row");
  if (!r) return;
  Spec ok, s;
  fit_event(r, 0x42, 0, &ok);
  Mon o;
  run(&ok, &o);
  CHECK(is_legal(&o), "T3 base event must fit: '%s'", row_of(&o.r, PK2_CAT_PID));
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_OFFICIAL_EVENT, &o.r), "Fits an event on the list."), "T3 base pick");
  s = ok; s.iv[0] ^= 1;                    /* the fields fit, the RNG does not: the pick must not read as a yes */
  run(&s, &o);
  CHECK(has_row(&o.r, "Event RNG does not fit") &&
        !strcmp(pk2_gift_pick_line(&o.m, OP_OFFICIAL_EVENT, &o.r), "Fits a listed event, but not its RNG."),
        "T3 pick with a refused RNG: '%s'", pk2_gift_pick_line(&o.m, OP_OFFICIAL_EVENT, &o.r));
  s = ok; s.tid ^= 1;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Trainer id does not fit that event.", "id");
  s = ok; s.sid = 1;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Trainer id does not fit that event.", "sid");
  s = ok; s.name[0] ^= 1;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Trainer name does not fit that event.", "name");
  s = ok;                                  /* one character longer, or shorter when it already has seven */
  {
    int k = 0;
    while (k < 7 && s.name[k] != 0xFF) k++;
    if (k == 7) s.name[6] = 0xFF;
    else {
      s.name[k] = 0xBB;
      if (k < 6) s.name[k + 1] = 0xFF;
    }
  }
  t3_bad(&s, OP_OFFICIAL_EVENT, "Trainer name does not fit that event.", "name length");
  s = ok; s.lang = ok.lang == 1 ? 2 : 1;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Language does not fit that event.", "language");
  s = ok; s.met_level++;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Level does not fit that event.", "level");
  s = ok; s.met_game = ok.met_game == 1 ? 2 : 1;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Game does not fit that event.", "game");
  s = ok; s.ribbons ^= 0x80000000u;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Event mark does not fit that event.", "event bit");
  s = ok; s.ball = 3;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Ball does not fit that event.", "ball");
  Spec okg;
  fit_event(rg, 0x43, 0, &okg);
  run(&okg, &o);
  CHECK(is_legal(&o), "T3 gender base must fit");
  s = okg; s.gender ^= 1;
  t3_bad(&s, OP_OFFICIAL_EVENT, "Trainer gender does not fit that event.", "gender");
  s = ok; s.species = internal_of(10);
  t3_bad(&s, OP_OFFICIAL_EVENT, (ok.ribbons >> 31) ? "Event mark found. Not on the list." : "No event mark found. Not on the list.",
         "species");

  /* the disc gift pick */
  const GiftEv* disc = ev_row(25, 31121);
  fit_event(disc, 0x99, 0, &ok);
  run(&ok, &o);
  CHECK(is_legal(&o) && !strcmp(o.r.origin_text, "Fits a GameCube gift, id 31121"), "disc: '%s'", o.r.origin_text);
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_BONUS_DISC, &o.r), "Fits a GameCube gift."), "disc pick");
  {
    Spec bad = ok;
    Mon q;
    bad.iv[0] ^= 1;
    run(&bad, &q);
    CHECK(has_row(&q.r, "Event RNG does not fit") &&
          !strcmp(pk2_gift_pick_line(&q.m, OP_BONUS_DISC, &q.r), "Fits a listed gift, but not its RNG."),
          "disc pick with a refused RNG: '%s'", pk2_gift_pick_line(&q.m, OP_BONUS_DISC, &q.r));
  }
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_OFFICIAL_EVENT, &o.r), "Fits a GameCube gift, not an event."),
        "disc under the event pick: '%s'", pk2_gift_pick_line(&o.m, OP_OFFICIAL_EVENT, &o.r));
  { Spec bad = ok;
    Mon q;
    bad.iv[0] ^= 1;
    run(&bad, &q);
    CHECK(!strcmp(pk2_gift_pick_line(&q.m, OP_OFFICIAL_EVENT, &q.r), "On the gift list, not an event."),
          "no fit word beside a refused RNG: '%s'", pk2_gift_pick_line(&q.m, OP_OFFICIAL_EVENT, &q.r)); }
  s = ok; s.gender ^= 1;
  run(&s, &o);
  CHECK(!is_legal(&o), "disc gender");
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_BONUS_DISC, &o.r), "Trainer gender does not fit that gift."), "disc gender pick '%s'",
        pk2_gift_pick_line(&o.m, OP_BONUS_DISC, &o.r));
  s = ok; s.species = internal_of(10);
  t3_bad(&s, OP_BONUS_DISC, "Not a GameCube gift PokeDNA knows.", "disc species");

  /* GameCube rows: an XD trade (fixed id), a lone XD shadow, the Japanese e-Reader */
  const GiftGc* tr = NULL;
  const GiftGc* sh = NULL;
  const GiftGc* co = NULL;
  const GiftGc* er = NULL;
  const GiftGc* spot = NULL;
  for (int i = 0; i < COUNT(k_gift_gc); i++) {
    const GiftGc* g = &k_gift_gc[i];
    bool lone = gc_rows_of(g->species) == 1;
    if (!tr && lone && g->kind == GC_XD_TRADE_H) tr = g;
    if (!sh && lone && g->kind == GC_XD_SHADOW) sh = g;
    if (!co && lone && g->kind == GC_COLO_SHADOW) co = g;
    if (!er && lone && g->kind == GC_COLO_EREADER) er = g;
    if (!spot && lone && g->kind == GC_XD_SPOT) spot = g;
  }
  CHECK(tr && sh && co && er && spot, "no lone GameCube rows");
  if (!(tr && sh && co && er && spot)) return;
  fit_gc(tr, 5, 0, &ok);
  s = ok; s.tid ^= 1;
  t3_bad(&s, OP_XD, "Not on the XD list.", "gc id");
  fit_gc(sh, 6, 0, &ok);
  run(&ok, &o);
  CHECK(is_legal(&o) && !strcmp(o.r.origin_text, "Fits an XD Pokemon"), "XD base '%s'", o.r.origin_text);
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_XD, &o.r), "Fits an XD Pokemon."), "XD pick");
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_COLOSSEUM, &o.r), "Fits XD, not Colosseum."), "XD under Colosseum");
  { Spec off = ok; Mon p; off.iv[0] ^= 1; run(&off, &p);
    CHECK(!strcmp(pk2_gift_pick_line(&p.m, OP_COLOSSEUM, &p.r), "On the XD list, not Colosseum."), "no fit word beside a refused RNG"); }
  s = ok; s.iv[0] ^= 1;                    /* the fields fit, the RNG does not */
  run(&s, &o);
  CHECK(has_row(&o.r, "GameCube RNG does not fit") && !strcmp(pk2_gift_pick_line(&o.m, OP_XD, &o.r), "Fits an XD Pokemon, but not its RNG."),
        "XD pick with a refused RNG: '%s'", pk2_gift_pick_line(&o.m, OP_XD, &o.r));
  s = ok; s.met_level++;
  t3_bad(&s, OP_XD, "Not on the XD list.", "gc level");
  s = ok; s.met_loc = 1;
  t3_bad(&s, OP_XD, "Not on the XD list.", "gc place");
  s = ok; s.gender = 1;
  t3_bad(&s, OP_XD, "Not on the XD list.", "gc gender");
  s = ok; s.ribbons &= ~0x80000000u;
  t3_bad(&s, OP_XD, "Not on the XD list.", "gc event bit");
  s = ok; s.species = internal_of(10);
  t3_bad(&s, OP_XD, "Not on the XD list.", "gc species");
  s = ok; s.met_loc = k_gift_miror[0];
  run(&s, &o);
  CHECK(is_legal(&o), "an XD shadow met at Miror B still fits");
  s.ribbons &= ~0x80000000u;
  t3_bad(&s, OP_XD, "Not on the XD list.", "miror without event bit");
  fit_gc(co, 7, 0, &ok);
  run(&ok, &o);
  CHECK(is_legal(&o) && !strcmp(o.r.origin_text, "Fits a Colosseum Pokemon"), "Colosseum base '%s'", o.r.origin_text);
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_COLOSSEUM, &o.r), "Fits a Colosseum Pokemon."), "Colosseum pick");
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_XD, &o.r), "Fits Colosseum, not XD."), "Colosseum under XD");
  s = ok; s.iv[0] ^= 1;                    /* the fields fit, the RNG does not */
  run(&s, &o);
  CHECK(has_row(&o.r, "GameCube RNG does not fit") && !strcmp(pk2_gift_pick_line(&o.m, OP_COLOSSEUM, &o.r), "Fits a Colosseum Pokemon, not its RNG."),
        "Colosseum pick with a refused RNG: '%s'", pk2_gift_pick_line(&o.m, OP_COLOSSEUM, &o.r));
  s = ok; s.ribbons |= 0x80000000u;
  t3_bad(&s, OP_COLOSSEUM, "Not on the Colosseum list.", "Colosseum species with the event bit");
  s = ok; s.met_loc = k_gift_miror[0];
  if (!place_fits(&(PkMon){ .metLocation = k_gift_miror[0] }, co, 0))
    t3_bad(&s, OP_COLOSSEUM, "Not on the Colosseum list.", "Colosseum at Miror B");
  fit_gc(er, 8, 0, &ok);
  s = ok; s.lang = 2;
  t3_bad(&s, OP_COLOSSEUM, "Not on the Colosseum list.", "e-Reader language");
  fit_gc(spot, 9, 0, &ok);
  s = ok; s.met_level = 10;
  run(&s, &o);
  CHECK(o.said, "a Poke Spot catch at level 10 is found");
  s = ok; s.met_level = 9;
  t3_bad(&s, OP_XD, "Not on the XD list.", "spot level low");
  s = ok; s.met_level = (uint8_t)(spot->level + 1);
  t3_bad(&s, OP_XD, "Not on the XD list.", "spot level high");

  /* the pick lines that need no row */
  fit_event(r, 0x42, 0, &ok);
  s = ok; s.met_level = 0;
  build(&s, &o);
  CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_BOX_EGG, &o.r), "Hatched, so it can fit. Eggs are not listed."), "box egg");
  build(&ok, &o);
  CHECK(!pk2_gift_pick_line(&o.m, OP_BOX_EGG, &o.r), "box egg, not hatched: the pick file says nothing");
  CHECK(!pk2_gift_pick_line(&o.m, OP_DONT_KNOW, &o.r) && !pk2_gift_pick_line(&o.m, OP_GB_GAME, &o.r), "other picks");
  o.m.isEgg = true;
  CHECK(!pk2_gift_pick_line(&o.m, OP_XD, &o.r), "an egg keeps its own line");
  facts(&o);
  memset(&o.r, 0, sizeof o.r);
  CHECK(!pk2_hook_gift(&o.m, &o.f, PK2_RUN_PIDIV, &o.r) && !o.r.origin, "an egg is never looked up");
  s = ok; s.met_loc = 16;
  run(&s, &o);
  CHECK(!o.said && !o.r.origin, "a met place that is not 0xFF is never an event");

  /* a row whose own name is missing from the record */
  build(&ok, &o);
  o.m.raw = NULL;
  hook(&o, PK2_RUN_PIDIV);
  CHECK(!o.said, "no raw record, no fit");
}

/* ---- T3b: what LEGAL needs ------------------------------------------------- */
static void t3b_want(const Spec* s, const char* info, const char* what) {
  Mon o;
  run(s, &o);
  CHECK(o.said && !is_legal(&o), "T3b %s: LEGAL or not found", what);
  CHECK(has_row(&o.r, info), "T3b %s: no '%s' (PID '%s', first '%s')", what, info, row_of(&o.r, PK2_CAT_PID),
        o.r.n ? o.r.row[0].text : "");
  int why = 0;
  for (int i = 0; i < o.r.n; i++) why += o.r.row[i].cat != PK2_CAT_PID;
  CHECK(why == (strstr(info, "RNG") ? 0 : 1), "T3b %s: %d rows besides the PID row", what, why);
}

static void t3b_legal(const Spec* s, const char* what) {
  Mon o;
  run(s, &o);
  CHECK(is_legal(&o), "T3b %s must stay LEGAL: '%s' '%s'", what, row_of(&o.r, PK2_CAT_PID),
        o.r.n > 1 ? o.r.row[1].text : "");
}

/* A move with only the wanted sources for this species (and a level-up minimum above `over`, when asked). */
static uint16_t a_move(uint16_t species, uint8_t srcs, int over) {
  for (uint16_t mv = 1; mv <= 354; mv++) {
    if (pk2_line_sources(species, mv) != srcs) continue;
    if (pk2_xd_tutor(species, mv)) continue;
    if (over >= 0 && pk2_line_min_levelup(species, mv) <= over) continue;
    return mv;
  }
  printf("no such move for %u (%u)\n", species, srcs);
  exit(2);
}

static void say_move(char out[40], uint16_t mv) { snprintf(out, 40, "Move not checked: %s", pk_move_name(mv)); }

static void t3b(void) {
  Spec s, ok;
  char t[40];
  Mon o;
  /* L2: a shiny PID on an XD shadow and on a disc gift */
  const GiftGc* xs = gc_row(216, GC_XD_SHADOW_BALL);
  uint16_t idx;
  uint32_t sd = gc_seed_with(1, 100, &idx);
  fit_gc(xs, 1, 0, &s);
  uint8_t ab;
  int th;
  s.pid = gen_gc(sd, false, idx, s.iv, &ab, &th);
  s.sid = (uint16_t)(idx ^ s.tid);
  s.ability = pk_species_ability(s.species, 1) ? ab : 0;
  t3b_want(&s, "GameCube RNG does not fit", "shiny XD shadow");
  const GiftEv* disc = ev_row(251, 31121);
  fit_event(disc, 1, 0, &s);
  sd = gc_seed_fixed(1, 100, 31121);
  s.pid = gen_gc(sd, false, 31121, s.iv, &ab, &th);
  CHECK(gen_shiny(s.pid, 31121), "disc pid not shiny");
  s.ability = pk_species_ability(s.species, 1) ? ab : 0;
  t3b_want(&s, "Event RNG does not fit", "shiny disc gift");

  /* L4: the other ability slot */
  const GiftEv* two = NULL;
  for (int i = 0; i < COUNT(k_gift_events) && !two; i++)
    if (GR_METHOD(k_gift_events[i].rule) == GM_ANTI && pk_species_ability(internal_of(k_gift_events[i].species), 1))
      two = &k_gift_events[i];
  fit_event(two, 3, 0, &s);
  s.ability ^= 1;
  t3b_want(&s, "Ability slot not explained", "event slot");
  const GiftGc* two_gc = NULL;
  for (int i = 0; i < COUNT(k_gift_gc) && !two_gc; i++)
    if (k_gift_gc[i].kind == GC_XD_SHADOW && pk_species_ability(internal_of(k_gift_gc[i].species), 1)) two_gc = &k_gift_gc[i];
  fit_gc(two_gc, 3, 0, &s);
  s.ability ^= 1;
  t3b_want(&s, "Ability slot not explained", "GameCube slot");

  /* L5 */
  const GiftEv* wish = ev_row(385, 20043);
  fit_event(wish, 0x5000, 0, &ok);
  run(&ok, &o);
  CHECK(is_legal(&o) && !strcmp(o.r.origin_text, "Fits event: WISHMKR, id 20043"), "WISHMKR '%s'", o.r.origin_text);
  CHECK(!strncmp(row_of(&o.r, PK2_CAT_PID), "Event RNG fits, seed 0000", 25), "WISHMKR row '%s'", row_of(&o.r, PK2_CAT_PID));
  s = ok; s.moves[0] = 147;                                    /* Spore */
  say_move(t, 147);
  t3b_want(&s, t, "WISHMKR Jirachi with Spore");
  s = ok; s.moves[0] = a_move(ok.species, LG2_SRC_LEVELUP, -1);
  s.level = 100;
  t3b_legal(&s, "a level-up move it has reached");
  uint16_t later = a_move(ok.species, LG2_SRC_LEVELUP, 5);
  s = ok; s.moves[2] = later;
  say_move(t, later);
  t3b_want(&s, t, "level-up move above its level");
  const GiftEv* bulba = NULL;
  uint16_t egg = 0;
  for (int i = 0; i < COUNT(k_gift_events) && !egg; i++) {
    uint16_t sp = internal_of(k_gift_events[i].species);
    for (uint16_t mv = 1; mv <= 354; mv++)
      if (pk2_line_sources(sp, mv) == LG2_SRC_EGG && GR_METHOD(k_gift_events[i].rule) == GM_ANTI &&
          !GR_SPECIAL(k_gift_events[i].rule)) { egg = mv; bulba = &k_gift_events[i]; break; }
  }
  CHECK(egg != 0, "no egg-only move in any event species");
  fit_event(bulba, 4, 0, &s);
  s.moves[0] = egg;
  say_move(t, egg);
  t3b_want(&s, t, "egg move");

  /* L5: the special move of a row, and only its own row's */
  const GiftEv* fly = NULL;
  for (int i = 0; i < COUNT(k_gift_events); i++)
    if (GR_SPECIAL(k_gift_events[i].rule) == 1 && k_gift_events[i].tid == 50701) fly = &k_gift_events[i];
  CHECK(fly != NULL, "no Fly row");
  if (fly) {
    fit_event(fly, 5, 0, &s);
    s.moves[1] = 19;
    t3b_legal(&s, "the row's Fly");
    const GiftEv* other = ev_row(25, 31121);
    fit_event(other, 5, 0, &s);
    s.moves[1] = 19;
    say_move(t, 19);
    t3b_want(&s, t, "Fly on a row without it");
  }
  if (COUNT(k_gift_moves)) {
    uint16_t key = k_gift_moves[COUNT(k_gift_moves) - 1].species;
    for (int i = 0; i < COUNT(k_gift_gc); i++) {
      const GiftGc* g = &k_gift_gc[i];
      bool xd = (k_gift_kinds[g->kind].flags & GK_XD) != 0;
      if ((uint16_t)(g->species | (xd ? GX : 0)) != key || (k_gift_kinds[g->kind].flags & GK_UNREAD)) continue;
      fit_gc(g, 10, 0, &s);
      s.moves[0] = k_gift_moves[COUNT(k_gift_moves) - 1].move;
      t3b_legal(&s, "a listed special move");
      break;
    }
  }
  fit_gc(two_gc, 11, 0, &s);
  uint16_t never = 165;                                          /* Struggle: in no table */
  s.moves[3] = never;
  say_move(t, never);
  t3b_want(&s, t, "a move nothing explains, GameCube");
  s.species = 235; /* Smeargle is exempt: no Smeargle row, so check the rule itself */
  build(&s, &o);
  facts(&o);
  { Job j = { &o.m, &o.f, { 0, 0, 0 }, 0, { 0 }, { 0 } };
    CHECK(first_unexplained(&j) == 0, "Smeargle may know anything"); }

  /* L6 */
  const GiftEv* zig = NULL;
  for (int i = 0; i < COUNT(k_gift_events); i++)
    if (GR_METHOD(k_gift_events[i].rule) == GM_BERRY && k_gift_events[i].species == 263) zig = &k_gift_events[i];
  CHECK(zig != NULL, "no Berry Zigzagoon");
  if (zig) {
    fit_event(zig, 7, 0, &s);
    s.species = internal_of(264);
    s.ability = pk_species_ability(internal_of(263), 1) ? (uint8_t)(s.pid & 1) : 0;
    t3b_want(&s, "Level is low for this evolution", "Linoone level 5");
    s.level = 20;
    t3b_legal(&s, "Linoone level 20");
  }
  const GiftEv* charm = ev_row(4, 60227);
  fit_event(charm, 7, 0, &s);
  s.species = internal_of(6);
  s.level = 10;
  t3b_want(&s, "Level is low for this evolution", "Charizard level 10");

  /* L7, L8 */
  fit_gc(two_gc, 12, 0, &s);
  s.ribbons &= ~RIBBON_NATIONAL;
  t3b_want(&s, "Ribbons not explained", "shadow without the ribbon");
  fit_gc(gc_row(175, GC_XD_SHADOW_BALL), 13, 0, &s);
  t3b_legal(&s, "Togepi in a Poke Ball");
  s.ball = 3;
  t3b_want(&s, "Ball not explained", "Togepi in a Great Ball");
  fit_gc(two_gc, 12, 0, &s);
  s.ball = 5;
  t3b_want(&s, "Ball not explained", "shadow in a Safari Ball");
  s.ball = 2;
  t3b_legal(&s, "shadow in an Ultra Ball");
  s = ok; s.ribbons |= RIBBON_NATIONAL;
  t3b_want(&s, "Ribbons not explained", "WISHMKR with the National Ribbon");
  s = ok; s.ribbons |= 1u << 27;
  t3b_want(&s, "Ribbons not explained", "WISHMKR with an unused ribbon bit");
  s = ok; s.ribbons |= 1u << 25;
  t3b_legal(&s, "WISHMKR with the Earth Ribbon");
  { const GiftEv* rocks = ev_row(375, 2005);
    fit_event(rocks, 9, 0, &s);
    s.ribbons &= ~RIBBON_NATIONAL;
    t3b_want(&s, "Ribbons not explained", "event Metang without its ribbon");
    s.ribbons |= RIBBON_NATIONAL;
    t3b_legal(&s, "event Metang with its ribbon"); }
  build(&ok, &o);                                               /* the name no game can change */
  strcpy(o.m.nickname, "GUY");
  hook(&o, PK2_RUN_PIDIV);
  CHECK(o.said && !is_legal(&o) && has_row(&o.r, "Nickname not explained"), "WISHMKR called GUY");
  fit_gc(gc_row(311, GC_COLO_TRADE), 12, 0, &s);
  run(&s, &o);
  CHECK(is_legal(&o) && has_row(&o.r, "Not checked: trainer name"), "a GameCube trade says the name is not read");

  /* not graded */
  fit_gc(gc_row(197, GC_COLO_STARTER), 14, 0, &s);
  t3b_want(&s, "This Pokemon's RNG is not checked", "Umbreon");
  fit_gc(gc_row(133, GC_XD_EEVEE), 15, 0, &s);
  t3b_want(&s, "This Pokemon's RNG is not checked", "Eevee");

  /* must stay LEGAL: shiny where the game keeps shiny PIDs */
  const GiftGc* gift = NULL;
  const GiftGc* colo = NULL;
  for (int i = 0; i < COUNT(k_gift_gc); i++) {
    if (!gift && k_gift_gc[i].kind == GC_XD_GIFT) gift = &k_gift_gc[i];
    if (!colo && k_gift_gc[i].kind == GC_COLO_SHADOW) colo = &k_gift_gc[i];
  }
  const GiftGc* both[2] = { gift, colo };
  for (int i = 0; i < 2; i++) {
    CHECK(both[i] != NULL, "no row for shiny %d", i);
    if (!both[i]) continue;
    fit_gc(both[i], 16, 0, &s);
    sd = gc_seed_with(1, 500, &idx);
    s.pid = gen_gc(sd, false, idx, s.iv, &ab, &th);
    s.sid = (uint16_t)(idx ^ s.tid);
    s.ability = pk_species_ability(s.species, 1) ? ab : 0;
    CHECK(gen_shiny(s.pid, idx), "not shiny");
    t3b_legal(&s, i ? "a shiny Colosseum shadow" : "a shiny XD gift");
  }
}

/* ---- T4: one flipped IV bit ------------------------------------------------ */
static void t4_row(const Spec* ok, const char* want, const char* what) {
  Mon o;
  run(ok, &o);
  CHECK(is_legal(&o), "T4 %s base must fit", what);
  Spec s = *ok;
  s.iv[0] ^= 1;
  run(&s, &o);
  CHECK(o.said && !is_legal(&o) && has_row(&o.r, want), "T4 %s iv1 bit: '%s'", what, row_of(&o.r, PK2_CAT_PID));
  s = *ok;
  s.iv[5] ^= 16;
  run(&s, &o);
  CHECK(o.said && !is_legal(&o) && has_row(&o.r, want), "T4 %s iv2 bit: '%s'", what, row_of(&o.r, PK2_CAT_PID));
}

static void t4(void) {
  bool done[GM_UNREAD + 1] = { false };
  Spec s;
  int methods = 0;
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    uint8_t method = GR_METHOD(k_gift_events[i].rule);
    if (done[method] || method >= GM_UNREAD_NS) continue;
    done[method] = true;
    fit_event(&k_gift_events[i], 21 + i, 0, &s);
    t4_row(&s, "Event RNG does not fit", method == GM_ANTI ? "anti" : method == GM_KEPT ? "kept" : method == GM_TABLE ? "table"
           : method == GM_XOR ? "xor" : method == GM_BERRY ? "berry" : "disc");
    methods++;
  }
  fit_gc(gc_row(216, GC_XD_SHADOW_BALL), 22, 0, &s);
  t4_row(&s, "GameCube RNG does not fit", "gc");
  printf("T4: %d event methods and the GameCube one\n", methods);
}

/* ---- T2 and T7: through the whole checker ----------------------------------- */
/* A listed Pokemon as a game would hold it: a move it can have (the row's special one first), and for a
 * Japanese record a nickname of five letters. */
static void dress(Spec* s, uint16_t special) {
  int n = 0;
  if (special) s->moves[n++] = special;
  for (uint16_t mv = 1; mv <= 354 && n < 1; mv++) {
    int need = (pk2_line_sources(s->species, mv) & LG2_SRC_LEVELUP) ? pk2_line_min_levelup(s->species, mv) : -1;
    if (need >= 0 && need <= s->level) s->moves[n++] = mv;
  }
}

static void whole(const Spec* s, uint8_t flags, Mon* o) {
  build(s, o);
  if (s->lang == 1) {
    memset(o->rec + 0x08, 0xFF, 10);
    for (int i = 0; i < 5; i++) o->rec[0x08 + i] = gen3_encode_char("MONJP"[i]);
    CHECK(pk_decode_mon(o->rec, false, &o->m), "decode");
    o->m.otGender = s->gender;
    o->m.ribbons = s->ribbons;
  }
  pk_resolve(&o->m);
  facts(o);
  pk_check_legality2_ex(&o->m, &o->r, flags);
}

static int t2_mons, t2_evolved, t2_legal, t2_grey;

static void t2_check(const Spec* s, bool checked, const char* what, int i) {
  Mon o;
  for (int pass = 0; pass < 2; pass++) {
    uint8_t flags = pass ? PK2_RUN_PIDIV : 0;
    whole(s, flags, &o);
    CHECK(o.r.n_suspect == 0 && o.r.n_invalid == 0, "T2 %s %d sp %u lv %u pass %d: accused", what, i, s->species,
          s->level, pass);
    for (int k = 0; k < o.r.n; k++)
      if (o.r.row[k].sev != PK2_INFO)
        printf("  T2 %s %d sp %u: %s\n", what, i, s->species, o.r.row[k].text);
    CHECK(o.r.origin_text[0] == 'F', "T2 %s %d: origin line '%s'", what, i, o.r.origin_text);
    if (!pass) {
      CHECK(o.r.grade == PK2_CANNOT_TELL, "T2 %s %d: the quick pass must be CANNOT TELL (%d)", what, i, o.r.grade);
      continue;
    }
    CHECK(pid_rows(&o.r) == 1 && o.r.pidiv_ran == 1, "T2 %s %d: %d PID rows, pidiv_ran %d", what, i, pid_rows(&o.r),
          o.r.pidiv_ran);
    bool shadow = has_row(&o.r, "Not checked: trainer's other Pokemon");
    uint8_t want = checked && (shadow ? SHADOW_FIT_IS_LEGAL : GIFT_FIT_IS_LEGAL) ? PK2_LEGAL : PK2_CANNOT_TELL;
    CHECK(o.r.grade == want, "T2 %s %d sp %u lv %u: grade %d, want %d ('%s' '%s')", what, i, s->species, s->level,
          o.r.grade, want, row_of(&o.r, PK2_CAT_PID), o.r.n > 1 ? o.r.row[1].text : "");
    t2_legal += o.r.grade == PK2_LEGAL;
    t2_grey += o.r.grade == PK2_CANNOT_TELL;
  }
  t2_mons++;
  if (!checked) return;                                /* one IV bit off: still never accused */
  Spec bad = *s;
  bad.iv[0] ^= 1;
  whole(&bad, PK2_RUN_PIDIV, &o);
  CHECK(o.r.n_suspect == 0 && o.r.n_invalid == 0 && o.r.grade == PK2_CANNOT_TELL, "T2 %s %d: an IV bit off: %d", what,
        i, o.r.grade);
}

/* The Pokemon and every later stage of its line that has a known floor level. */
static void t2_line(const Spec* s, bool checked, uint16_t special, const char* what, int i) {
  t2_check(s, checked, what, i);
  for (uint16_t ev = 1; ev <= 411; ev++) {
    int floor = pk2_evo_floor(ev);
    if (floor == PK_EVO_NO_DATA || !pk_national_no(ev)) continue;
    uint16_t back = pk2_preevo(ev);
    for (int step = 0; step < LINE_MAX && back && back != s->species; step++) back = pk2_preevo(back);
    if (back != s->species) continue;
    Spec e = *s;
    e.species = ev;
    if ((int)e.level < floor) e.level = (uint8_t)floor;
    memset(e.moves, 0, sizeof e.moves);
    dress(&e, special);
    t2_evolved++;
    t2_check(&e, checked, what, i);
  }
}

static void t2(void) {
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    const GiftEv* r = &k_gift_events[i];
    Spec s;
    Gen g = fit_event(r, 0x2000u + (uint32_t)i * 41u, 0, &s);
    uint16_t special = GR_SPECIAL(r->rule) ? k_special[GR_SPECIAL(r->rule)] : 0;
    if (pk_national_no(s.species) == 375 || pk_national_no(s.species) == 376) s.ribbons |= RIBBON_NATIONAL;
    dress(&s, special);
    t2_line(&s, g.checked, special, "event", i);
  }
  for (int i = 0; i < COUNT(k_gift_gc); i++) {
    const GiftGc* r = &k_gift_gc[i];
    Spec s;
    Gen g = fit_gc(r, 0x3000u + (uint32_t)i * 43u, 0, &s);
    uint16_t special = 0, key = (uint16_t)(r->species | ((k_gift_kinds[r->kind].flags & GK_XD) ? GX : 0));
    for (int k = 0; k < COUNT(k_gift_moves) && !special; k++)
      if (k_gift_moves[k].species == key) special = k_gift_moves[k].move;
    dress(&s, special);
    int n = 1;
    for (int k = 0; k < COUNT(k_gift_moves) && special; k++)
      if (k_gift_moves[k].species == key && k_gift_moves[k].move != special && n < 4) s.moves[n++] = k_gift_moves[k].move;
    t2_line(&s, g.checked, special, "gc", i);
  }
  /* Channel Jirachi: met level 0, and it must still read as an event, never as hatched */
  int channel = 0;
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    const GiftEv* r = &k_gift_events[i];
    if (!(r->rule & GR_SIDFREE)) continue;
    Spec s;
    fit_event(r, 0x77, 0, &s);
    dress(&s, 0);
    Mon o;
    whole(&s, PK2_RUN_PIDIV, &o);
    CHECK(r->level == 0 && o.r.origin == PK2_ORG_EVENT && o.r.origin_text[0] == 'F', "Channel: origin %d '%s'",
          o.r.origin, o.r.origin_text);
    channel++;
  }
  CHECK(channel > 0, "no Channel row");
  printf("T2: %d listed Pokemon through the checker (%d of them evolved stages): %d LEGAL, %d CANNOT TELL\n", t2_mons,
         t2_evolved, t2_legal, t2_grey);
}

static void t7_one(const Spec* s, bool shadow, const char* what) {
  Mon o;
  whole(s, PK2_RUN_PIDIV, &o);
  CHECK(pid_rows(&o.r) == 1 && o.r.pidiv_ran == 1, "T7 %s: %d PID rows, pidiv_ran %d", what, pid_rows(&o.r),
        o.r.pidiv_ran);
  CHECK(has_row(&o.r, "Fits the list. This is not proof."), "T7 %s: no 'not proof' row", what);
  CHECK(has_row(&o.r, "Not checked: trainer's other Pokemon") == shadow, "T7 %s: trainer row", what);
}

static void t7(void) {
  Spec s;
  fit_event(ev_row(385, 20043), 0x5000, 0, &s);
  dress(&s, 0);
  t7_one(&s, false, "WISHMKR Jirachi");
  fit_gc(gc_row(216, GC_XD_SHADOW_BALL), 22, 0, &s);
  dress(&s, 0);
  t7_one(&s, true, "XD shadow");
}

/* ---- T10: Pokemon Center New York, the 17 rows and the rule row --------------------------- */
#define PCNY_TEXT "PCNY id and name. Species not checked"

/* No New York row and no rule row may name this Pokemon. */
static void t10_none(const Spec* s, const char* what) {
  Mon o;
  whole(s, PK2_RUN_PIDIV, &o);
  CHECK(strcmp(o.r.origin_text, PCNY_TEXT) && strncmp(o.r.origin_text, "Fits event", 10) &&
            o.r.origin != PK2_ORG_GIFT_FIT && o.r.grade != PK2_LEGAL,
        "T10 %s: origin %d grade %d '%s'", what, o.r.origin, o.r.grade, o.r.origin_text);
}

/* The rule row: named, CANNOT TELL, only information, never a fit. */
static void t10_rule(const Spec* s, const char* what) {
  for (int pidiv = 0; pidiv < 2; pidiv++) {
    Mon o;
    whole(s, pidiv ? PK2_RUN_PIDIV : 0, &o);
    CHECK(!strcmp(o.r.origin_text, PCNY_TEXT) && o.r.origin == PK2_ORG_EVENT && o.r.grade == PK2_CANNOT_TELL,
          "T10 rule %s: origin %d grade %d '%s'", what, o.r.origin, o.r.grade, o.r.origin_text);
    CHECK(!has_row(&o.r, "Fits the list. This is not proof."), "T10 rule %s: a fit row", what);
  }
}

static void t10(void) {
  static const char* const k_code[3] = { "PCNYb", "PCNYc", "PCNYd" };
  for (int i = 0; i < COUNT(k_gift_names); i++) {
    const GiftName* n = &k_gift_names[i];
    if (n->group < GN_PCNY_BC || n->group > GN_PCNY_CD) continue;
    bool same = false;
    for (int k = 0; k < 3; k++) {
      Spec t;
      memset(&t, 0, sizeof t);
      text_name(&t, k_code[k]);
      same |= !memcmp(t.name, n->code, 5) && n->code[5] == 0xFF;
    }
    CHECK(same && n->lang == GL_EN, "T10 name entry %d is not PCNYb/c/d in English", i);
  }

  for (int i = 0; i < COUNT(k_gift_events); i++)                      /* no mask on the index in gift_check.c */
    CHECK(GR_SPECIAL(k_gift_events[i].rule) < COUNT(k_special), "T10 row %d: special move index", i);

  int rows = 0;
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    const GiftEv* r = &k_gift_events[i];
    if (!(r->rule & GR_TIDRANGE)) continue;
    rows++;
    CHECK(r->group >= GN_PCNY_BC && r->group <= GN_PCNY_CD && GR_METHOD(r->rule) == GM_XOR, "T10 row %d", i);
    static const uint16_t k_in[2] = { 1, 2999 }, k_out[3] = { 0, 3000, 65535 };
    Spec s;
    for (int e = 0; e < 2; e++) {
      GiftEv at = *r;
      at.tid = k_in[e];
      at.rule = (uint16_t)(at.rule & ~GR_TIDRANGE);                  /* the generator takes the id as it is */
      fit_event(&at, 0x4000u + (uint32_t)i, 0, &s);
      dress(&s, k_special[GR_SPECIAL(r->rule)]);
      Mon o;
      whole(&s, PK2_RUN_PIDIV, &o);
      CHECK(is_legal(&o), "T10 row %d sp %u id %u: grade %d '%s'", i, r->species, k_in[e], o.r.grade, o.r.origin_text);
    }
    for (int e = 0; e < 3; e++) {
      GiftEv at = *r;
      at.tid = k_out[e];
      at.rule = (uint16_t)(at.rule & ~GR_TIDRANGE);
      fit_event(&at, 0x4100u + (uint32_t)i, 0, &s);
      dress(&s, 0);
      t10_none(&s, "id outside 1-2999");
    }
    fit_event(r, 0x4200u + (uint32_t)i, 0, &s);
    dress(&s, 0);
    s.pid = ((0x1234u ^ s.tid) << 16) | 0x1234u;                     /* shiny: the method never makes one */
    s.ability = pk_species_ability(s.species, 1) ? (uint8_t)(s.pid & 1) : 0;
    Mon o;
    whole(&s, PK2_RUN_PIDIV, &o);
    CHECK(o.r.grade == PK2_CANNOT_TELL && has_row(&o.r, "Event RNG does not fit"), "T10 shiny %d: grade %d", i,
          o.r.grade);
  }
  CHECK(rows == 17, "T10: %d New York rows", rows);

  Spec base;                                                          /* Eevee has no New York row */
  int p = 0;
  while (p < COUNT(k_gift_events) && !(k_gift_events[p].species == 25 && (k_gift_events[p].rule & GR_TIDRANGE))) p++;
  CHECK(p < COUNT(k_gift_events), "T10: no Pikachu row");
  if (p == COUNT(k_gift_events)) return;
  fit_event(&k_gift_events[p], 0x4300u, 0, &base);
  base.species = internal_of(133);
  base.level = base.met_level = 20;
  base.ability = 0;
  dress(&base, 0);
  t10_rule(&base, "an unlisted species");
  Spec s = base;
  s.tid = 3000; t10_none(&s, "rule, id 3000");
  s = base; s.tid = 0; t10_none(&s, "rule, id 0");
  s = base; s.sid = 1; t10_none(&s, "rule, secret id");
  s = base; s.lang = 3; t10_none(&s, "rule, French");
  s = base; s.met_game = 3; t10_none(&s, "rule, Emerald");
  s = base; text_name(&s, "PCNYa"); t10_none(&s, "rule, PCNYa");
  s = base; text_name(&s, "PCNY"); t10_none(&s, "rule, no letter");
  s = base; s.met_loc = 16; t10_none(&s, "rule, not met as an event");

  static const struct { uint16_t nat; uint8_t level; } k_four[4] = { { 298, 5 }, { 360, 5 }, { 367, 20 }, { 368, 20 } };
  for (int i = 0; i < 4; i++) {
    s = base;
    s.species = internal_of(k_four[i].nat);
    s.level = s.met_level = k_four[i].level;
    text_name(&s, "PCNYd");
    memset(s.moves, 0, sizeof s.moves);
    dress(&s, 0);
    t10_rule(&s, "one of the four with no row");
  }

  s = base;                                                           /* a listed species that misses its row */
  s.species = internal_of(25);
  s.level = s.met_level = 20;
  memset(s.moves, 0, sizeof s.moves);
  dress(&s, 0);
  t10_none(&s, "Pikachu at the wrong level");
  s.species = internal_of(26);                                        /* Raichu: its line has a row */
  dress(&s, 0);
  t10_none(&s, "Raichu at the wrong level");
}

/* ---- T11: the event-egg move note ---------------------------------------------------------- */
enum { MV_WISH = 273, MV_SPORE = 147, MV_POUND = 1 };

static Spec t11_spec(uint16_t nat, uint16_t mv, bool event_bit) {
  Spec s;
  fit_event(ev_row(385, 20043), 0x5000, 0, &s);                    /* any well formed record, then re-dressed */
  s.species = internal_of(nat);
  s.level = 5;
  s.met_level = 0;                                                  /* hatched */
  s.met_loc = 16;
  s.ball = 4;
  s.ability = 0;
  s.ribbons = event_bit ? 0x80000000u : 0;
  text_name(&s, "ASH");
  memset(s.moves, 0, sizeof s.moves);
  s.moves[0] = mv;
  return s;
}

static void t11_mon(uint16_t nat, uint16_t mv, bool event_bit, Mon* o) {
  Spec s = t11_spec(nat, mv, event_bit);
  whole(&s, PK2_RUN_PIDIV, o);
}

static void t11(void) {
  Mon o, plain;
  t11_mon(102, MV_WISH, false, &o);
  CHECK(has_row(&o.r, "WISH: known from event eggs") && o.r.origin == PK2_ORG_EVENT_EGG &&
            o.r.grade == PK2_CANNOT_TELL, "T11 hatched Exeggcute, Wish: origin %d grade %d", o.r.origin, o.r.grade);
  t11_mon(102, MV_SPORE, false, &o);
  CHECK(has_row(&o.r, "SPORE: may be an event egg move") && o.r.origin == PK2_ORG_EVENT_EGG &&
            o.r.grade == PK2_CANNOT_TELL, "T11 hatched Exeggcute, Spore: origin %d grade %d", o.r.origin, o.r.grade);
  t11_mon(103, MV_WISH, false, &o);
  CHECK(has_row(&o.r, "WISH: known from event eggs"), "T11 Exeggutor: the line's egg move");

  t11_mon(102, MV_WISH, true, &o);                                  /* event bit: information only */
  t11_mon(102, MV_POUND, true, &plain);
  CHECK(has_row(&o.r, "WISH: known from event eggs"), "T11 event bit: no note");
  CHECK(o.r.grade == plain.r.grade && o.r.origin == plain.r.origin && o.r.n_suspect == 0 && o.r.n_invalid == 0,
        "T11 event bit: grade %d/%d origin %d/%d", o.r.grade, plain.r.grade, o.r.origin, plain.r.origin);
  for (int i = 0; i < o.r.n; i++)
    if (!strcmp(o.r.row[i].text, "WISH: known from event eggs")) CHECK(o.r.row[i].sev == PK2_INFO, "T11: severity");
  t11_mon(102, MV_SPORE, true, &o);
  CHECK(!has_row(&o.r, "SPORE: known from event eggs") && !has_row(&o.r, "SPORE: may be an event egg move"),
        "T11 event bit, a move on no event egg: a row appeared");
  CHECK(pk2_gift_egg_move(internal_of(102), MV_WISH) && !pk2_gift_egg_move(internal_of(102), MV_SPORE), "T11 lookup");
}

/* ---- T12: conditions a single wrong token would drop -------------------------------------- */
static void t12(void) {
  Spec s;
  Mon o;
  /* Miror B: only the XD shadows roam there. */
  const GiftGc* co = gc_row(296, GC_COLO_SHADOW);
  fit_gc(co, 30, 0, &s);
  run(&s, &o);
  CHECK(is_legal(&o), "T12 Colosseum shadow base: '%s'", row_of(&o.r, PK2_CAT_PID));
  s.met_loc = k_gift_miror[0];
  run(&s, &o);
  CHECK(!o.said && o.r.n == 0, "T12 a Colosseum shadow met where Miror B is fought");

  /* The XD tutor taught Colosseum and XD Pokemon, not event ones. */
  { uint16_t mv = 0;
    const GiftEv* r = NULL;
    for (int i = 0; i < COUNT(k_gift_events) && !mv; i++) {
      if (GR_METHOD(k_gift_events[i].rule) != GM_ANTI) continue;
      uint16_t sp = internal_of(k_gift_events[i].species);
      for (uint16_t m = 1; m <= 354; m++)
        if (pk2_line_sources(sp, m) == 0 && pk2_xd_tutor(sp, m)) { mv = m; r = &k_gift_events[i]; break; }
    }
    CHECK(mv != 0, "T12 no XD tutor move in an event species");
    if (mv) {
      char t[40];
      fit_event(r, 31, 0, &s);
      s.moves[0] = mv;
      say_move(t, mv);
      t3b_want(&s, t, "event row with an XD tutor move");
    } }

  /* A "Ruby or Sapphire" row is not an Emerald one. */
  { const GiftEv* r = NULL;
    for (int i = 0; i < COUNT(k_gift_events) && !r; i++)
      if (GR_ORIGIN(k_gift_events[i].rule) == 2 && GR_METHOD(k_gift_events[i].rule) < GM_GC) r = &k_gift_events[i];
    CHECK(r != NULL, "T12 no either-game row");
    if (r) {
      fit_event(r, 32, 0, &s);
      s.met_game = 1;
      run(&s, &o);
      CHECK(o.said, "T12 either-game row in Sapphire");
      s.met_game = 3;
      run(&s, &o);
      CHECK(!o.said && o.r.n == 0, "T12 either-game row in Emerald");
      CHECK(!strcmp(pk2_gift_pick_line(&o.m, OP_OFFICIAL_EVENT, &o.r), "Game does not fit that event."),
            "T12 either-game pick");
    } }

  /* A Colosseum shadow keeps a shiny roll, so a PID rolled after one does not fit. */
  { uint16_t idx;
    uint32_t sd = gc_seed_with(1, 500, &idx);
    uint8_t ab;
    int th;
    fit_gc(co, 33, 0, &s);
    s.sid = (uint16_t)(idx ^ s.tid);
    s.pid = gen_gc(sd, true, idx, s.iv, &ab, &th);
    s.ability = pk_species_ability(s.species, 1) ? ab : 0;
    CHECK(th == 1, "T12 asked one thrown roll, got %d", th);
    t3b_want(&s, "GameCube RNG does not fit", "re-rolled PID on a row without the re-roll"); }

  /* The Berry gift: seeds 0-213. */
  { const GiftEv* r = NULL;
    for (int i = 0; i < COUNT(k_gift_events) && !r; i++)
      if (GR_METHOD(k_gift_events[i].rule) == GM_BERRY) r = &k_gift_events[i];
    CHECK(r != NULL, "T12 no Berry row");
    if (r) {
      for (uint32_t seed = 213; seed <= 214; seed++) {
        fit_event(r, 34, 0, &s);
        s.pid = gen_forced(seed, (uint16_t)(s.tid ^ s.sid), s.iv);
        s.ability = pk_species_ability(s.species, 1) ? (uint8_t)(s.pid & 1) : 0;
        if (seed == 213) t3b_legal(&s, "Berry seed 213");
        else t3b_want(&s, "Event RNG does not fit", "Berry seed 214");
      }
    } }

  /* The ability slot is asked of the row species, not the evolved one. Today no evolution line differs in
   * having a second ability (a single one is stored twice, or with none from end to end), so the two cannot
   * answer differently. If a table ever changes that, this fails: add the case then. */
  for (uint16_t to = 1; to <= 411; to++) {
    uint16_t from = pk2_preevo(to);
    if (from) CHECK(!pk_species_ability(from, 1) == !pk_species_ability(to, 1), "T12 ability count %u -> %u", from, to);
  }
  /* Not here: a lower REROLL_MAX than 8 but 4 or more. No state of the generator gives four shiny rolls in a
   * row for any trainer id (all 2^32 checked, B577 review), so it cannot change an answer. */
}

/* ---- T13: the rows themselves -------------------------------------------------------------- */
/* The tests above read the tables they test, so a typo in a row passes them. These sums pin the typed
 * numbers. Change one only together with a new comparison of the rows against PKHeX (the private
 * check.py of B577). */
#define PIN_NAMES  0x6424B4DEu
#define PIN_EVENTS 0xCCEA10DBu
#define PIN_KINDS  0x2A61B519u
#define PIN_MIROR  0x02DD4E92u
#define PIN_GC     0xA0D236BEu
#define PIN_MOVES  0x191A9DE0u
#define PIN_EGG    0x05A4B5CAu
static uint32_t g_sum;
static void sum_new(void) { g_sum = 2166136261u; }
static void sum_add(uint32_t v) {
  for (int i = 0; i < 4; i++) g_sum = (g_sum ^ ((v >> (8 * i)) & 0xFFu)) * 16777619u;
}

static void sum_is(uint32_t want, const char* table) {
  CHECK(g_sum == want, "T13 %s changed: sum 0x%08Xu, pinned 0x%08Xu", table, g_sum, want);
}

static void t13(void) {
  sum_new();
  for (int i = 0; i < COUNT(k_gift_names); i++) {
    const GiftName* n = &k_gift_names[i];
    for (int k = 0; k < 7; k++) sum_add(n->code[k]);
    sum_add(n->lang); sum_add(n->group);
  }
  sum_is(PIN_NAMES, "k_gift_names");
  sum_new();
  for (int i = 0; i < COUNT(k_gift_events); i++) {
    const GiftEv* r = &k_gift_events[i];
    sum_add(r->species); sum_add(r->tid); sum_add(r->level); sum_add(r->group); sum_add(r->rule);
  }
  sum_is(PIN_EVENTS, "k_gift_events");
  sum_new();
  for (int i = 0; i < COUNT(k_gift_kinds); i++) { sum_add(k_gift_kinds[i].tid); sum_add(k_gift_kinds[i].flags); }
  sum_is(PIN_KINDS, "k_gift_kinds");
  sum_new();
  for (int i = 0; i < COUNT(k_gift_miror); i++) sum_add(k_gift_miror[i]);
  sum_is(PIN_MIROR, "k_gift_miror");
  sum_new();
  for (int i = 0; i < COUNT(k_gift_gc); i++) {
    const GiftGc* r = &k_gift_gc[i];
    sum_add(r->species); sum_add(r->level); sum_add(r->kind);
    for (int k = 0; k < 4; k++) sum_add(r->place[k]);
  }
  sum_is(PIN_GC, "k_gift_gc");
  sum_new();
  for (int i = 0; i < COUNT(k_gift_moves); i++) { sum_add(k_gift_moves[i].species); sum_add(k_gift_moves[i].move); }
  sum_is(PIN_MOVES, "k_gift_moves");
  sum_new();
  for (int i = 0; i < COUNT(k_gift_egg); i++) { sum_add(k_gift_egg[i].species); sum_add(k_gift_egg[i].move); }
  sum_is(PIN_EGG, "k_gift_egg");
}

/* ---- --emit FILE: the 80-byte box records of the emulator check (tools/b577_save.py) ------
 * The same builders as above, with the trainer gender, ribbons and Japanese nickname written into the
 * record itself. Each record is decoded again and judged before it is written. */
static void emit_one(FILE* f, const Spec* s, uint8_t want, const char* rng_row, const char* nick, const char* what) {
  Mon o;
  build(s, &o);
  EditMon e;
  gen3_edit_load(o.rec, false, &e);
  e.sub[3][3] = (uint8_t)((e.sub[3][3] & 0x7Fu) | (s->gender ? 0x80u : 0));
  for (int i = 0; i < 4; i++) e.sub[3][8 + i] = (uint8_t)(s->ribbons >> (8 * i));
  gen3_edit_commit(&e, o.rec);
  if (s->lang == 1) nick = "MONJP";           /* an English species name on a Japanese record is flagged */
  if (nick) {
    memset(o.rec + 0x08, 0xFF, 10);
    for (int i = 0; i < 10 && nick[i]; i++) o.rec[0x08 + i] = gen3_encode_char(nick[i]);
  }
  CHECK(pk_decode_mon(o.rec, false, &o.m), "emit %s: decode", what);
  pk_resolve(&o.m);
  memset(&o.r, 0, sizeof o.r);
  pk_check_legality2_ex(&o.m, &o.r, PK2_RUN_PIDIV);
  CHECK(o.r.grade == want && !strncmp(row_of(&o.r, PK2_CAT_PID), rng_row, strlen(rng_row)),
        "emit %s: grade %d want %d, PID row '%s'", what, o.r.grade, want, row_of(&o.r, PK2_CAT_PID));
  printf("emit %s: grade %d, '%s', '%s'\n", what, o.r.grade, o.r.origin_text, row_of(&o.r, PK2_CAT_PID));
  if (fwrite(o.rec, 1, 80, f) != 80) exit(2);
}

static int emit(const char* path) {
  FILE* f = fopen(path, "wb");
  if (!f) { printf("cannot write %s\n", path); return 2; }
  Spec s;
  fit_event(ev_row(385, 20043), 0x5000, 0, &s);
  dress(&s, 0);
  emit_one(f, &s, PK2_LEGAL, "Event RNG fits", 0, "WISHMKR Jirachi");
  fit_event(ev_row(385, 40707), 0x5000, 0, &s);
  dress(&s, 0);
  s.iv[0] ^= 1;
  emit_one(f, &s, PK2_CANNOT_TELL, "Event RNG does not fit", 0, "Tanabata Jirachi, one IV bit off");
  fit_gc(gc_row(216, GC_XD_SHADOW_BALL), 22, 0, &s);
  dress(&s, 0);
  emit_one(f, &s, PK2_LEGAL, "GameCube RNG fits", 0, "XD shadow Teddiursa");
  int u = -1;
  for (int i = 0; i < COUNT(k_gift_gc) && u < 0; i++)
    if (k_gift_gc[i].species == 197) u = i;
  CHECK(u >= 0, "emit: no Umbreon row");
  if (u >= 0) {
    fit_gc(&k_gift_gc[u], 0x6000, 0, &s);
    dress(&s, 0);
    emit_one(f, &s, PK2_CANNOT_TELL, "This Pokemon's RNG is not checked", 0, "Colosseum Umbreon");
  }
  int n = 0; /* slot 4: the slowest open, a Negai Jirachi both rows fit and neither RNG does */
  while (n < COUNT(k_gift_events) && !(k_gift_events[n].tid == 30719 && GR_METHOD(k_gift_events[n].rule) == GM_XOR)) n++;
  CHECK(n < COUNT(k_gift_events), "emit: no Negai xor row");
  if (n < COUNT(k_gift_events)) {
    fit_event(&k_gift_events[n], 0x5000, 0, &s);
    dress(&s, 0);
    s.gender = 0;
    s.iv[0] ^= 1;
    emit_one(f, &s, PK2_CANNOT_TELL, "Event RNG does not fit", 0, "Negai Jirachi, one IV bit off");
  }
  int a = 0; /* slot 5: a New York gift that fits, with its special move */
  while (a < COUNT(k_gift_events) && !(k_gift_events[a].species == 359 && (k_gift_events[a].rule & GR_TIDRANGE))) a++;
  CHECK(a < COUNT(k_gift_events), "emit: no New York Absol row");
  if (a < COUNT(k_gift_events)) {
    fit_event(&k_gift_events[a], 0x1233, 0, &s);
    dress(&s, k_special[GR_SPECIAL(k_gift_events[a].rule)]);
    emit_one(f, &s, PK2_LEGAL, "Event RNG fits", 0, "New York Absol");
  }
  s = t11_spec(102, MV_WISH, false); /* slot 6: a hatched Exeggcute with an event egg's move */
  emit_one(f, &s, PK2_CANNOT_TELL, "PID/IV not testable", 0, "hatched Exeggcute with Wish");
  fit_event(ev_row(385, 20043), 0x5000, 0, &s); /* slot 7: an event gift somebody renamed */
  dress(&s, 0);
  emit_one(f, &s, PK2_CANNOT_TELL, "Event RNG fits", "SPARKY", "renamed WISHMKR Jirachi");
  fit_event(ev_row(25, 31121), 0x5000, 0, &s); /* slot 8: a GameCube gift, whose trainer name is not read */
  dress(&s, 0);
  emit_one(f, &s, PK2_LEGAL, "Event RNG fits", 0, "GameCube gift Pikachu");
  s.moves[1] = 19;                                /* slot 9: the same gift with Fly, which it cannot explain */
  emit_one(f, &s, PK2_CANNOT_TELL, "Event RNG fits", 0, "GameCube gift Pikachu with Fly");
  fclose(f);
  printf("emit: %d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}

int main(int argc, char** argv) {
  if (argc == 3 && !strcmp(argv[1], "--emit")) return emit(argv[2]);
  t1();
  t3();
  t3b();
  t4();
  t2();
  t7();
  t10();
  t11();
  t12();
  t13();
  printf("host_gift_check_test: %d checks, %d failed\n", g_checks, g_fail);
  return g_fail ? 1 : 0;
}

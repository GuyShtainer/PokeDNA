/* P472-M1 part B: the Gen-2 map lists screen. See pdna_gbmaplist.h. Mode 3 (the shared UI): no drawing while a ROM
 * read is in flight -- every draw below happens between reads, and the lists screens themselves are pdna_maplist.c's.
 * ARENA TAIL: gml_close_commit (gbs_finish, then the persist inside gb_hold_commit) runs while the arena tail is still
 * lent to the lists (it is released after, in gbmaplist_run). Nothing in the write path may use the tail today; a
 * future write-path user of the tail must release it first (pdna_gbbag.c releases before it commits). */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_gbmaplist.h"
#include "pdna_maplist.h"      /* maplist_open / MlOps                         */
#include "gb_maplist2.h"       /* the row scanner (pure C)                     */
#include "gb_flags_rw.h"       /* gbfl_get / gbfl_set                          */
#include "gb_mlkeys.h"          /* B509-L2: gbml2_key_get / _set / _editable (list keys) */
#include "gb_fields.h"
#include "gb_item_names.h"     /* gb_item_label / GBIN_GEN2                    */
#include "obj_role.h"          /* B513-N or_gb_person_name                      */
#include "pdna_gen12.h"        /* gb12_arena_tail / gb_rollback / gb_hold_*    */
#include "pdna_app.h"          /* msg_wait / app_confirm / app_gb_readonly_why */
#include "pdna_layout.h"       /* PDNA_ML_*, PDNA_GBFLIP_*                     */
#include "ui.h"
#include "snd.h"
#include "log.h"

/* S0-MOVE: row text (widths pinned in tests/host_p472m1_sites_test.py). */
static const char k_gml_trainer_fmt[] = "Trainer %u-%u";   /* S0-MOVE: trainer class group - id (Gen 2 has no name table in the ROM we read) */
static const char k_gml_person_fmt[]  = "Person %u";       /* S0-MOVE */
static const char k_gml_item_fmt[]    = "ITEM-%u";         /* S0-MOVE: an item id outside the name table */
static const char k_gml_place_fmt[]   = "Map %u.%u";       /* S0-MOVE: group.number (no map-name table in the Gen-2 ROM path) */
static const char k_gml_edit_t[]      = "EDIT REFUSED";    /* S0-MOVE */
static const char k_gml_save_t[]      = "Save data changes?";            /* S0-MOVE */
static const char k_gml_save_l[]      = "Edits write immediately.";      /* S0-MOVE */
static const char k_gml_full_t[]      = "MAP LISTS";       /* S0-MOVE */
static const char k_gml_full_1[]      = "List full: too many";            /* S0-MOVE */
static const char k_gml_full_2[]      = "entries in this ROM.";           /* S0-MOVE */
static const char k_gml_log_flip[]    = "gbmaplist: flip flag %u -> %s (list %d row %d)";   /* S0-MOVE */

typedef struct {
  GbSession*    s;
  const RomGbMap2* g;
  GbGame        game;
  bool          can_edit;
  bool          region_ok;     /* the event-flag region reads: without it nothing flips */
  bool          daily_ok;      /* B509-L2: the daily region reads (a daily key flips only with it) */
  bool          fruit_ok;      /* B514-F: the fruit-tree field reads (a fruit key also needs daily_ok: bit 4 of wDailyFlags1 is part of its state) */
  int           nextra;        /* B509-L2: this map's FIXED extras written in the row tail rows[nrows ..] */
  bool          warned;        /* the CAUTION showed once this visit */
  GbMl2         L;
  int           ln;            /* length of the open list */
  int           this_map;      /* map table index of the map the player looks at, -1 if none */
  uint8_t       cur_group, cur_num;
  GbMlAim       aim;
  bool          flipped;       /* P472-PN1: a row flip happened since the host last asked */
  void*         host;          /* P472-PN1: the map view's own state, for the panel hooks (NULL in the full-screen lists) */
} Gml;

static void gml_progress(int done, int total, void* vp) {
  if ((done & 15) && done != total) return;   /* B567: a line printed for every map flickers */
  (void)vp;
  char l[48];
  siprintf(l, PDNA_ML_PROGRESS_FMT, done, total);
  ui_fill_rect(0, PDNA_ML_PROG_Y - 1, UI_SCR_W, 11, UI_BG);
  (void)ui_ptext_fit(PDNA_ML_TEXT_X, PDNA_ML_PROG_Y, PDNA_ML_TEXT_W, UI_TEXT, l);
}

/* The regions the flips write must read first: the event region, the daily one (key >= GBML2_FLAGS) and the fruit-tree one. */
static void gml_probe(Gml* c) {
  uint8_t probe = 0;
  uint32_t fo = gbf_off(c->game, GBF_EVENT_FLAGS_BASE_G2), dd = gbf_off(c->game, GBF_DAILY_FLAGS_G2), ft = gbf_off(c->game, GBF_FRUIT_TREES_G2);
  c->region_ok = fo && gbs_read_field(c->s, fo, &probe, 1) == GBS_OK;
  c->daily_ok = dd && gbs_read_field(c->s, dd, &probe, 1) == GBS_OK;
  c->fruit_ok = ft && gbs_read_field(c->s, ft, &probe, 1) == GBS_OK;
}

static bool gml_prepare(void* vc) {
  Gml* c = (Gml*)vc;
  if (c->L.nrows == 0) {                                  /* first open of the visit: scan */
    ui_clear();
    ui_text(4, 4, UI_TITLE, PDNA_ML_TITLE);
    ui_hline(0, 14, UI_SCR_W, UI_BORDER);
    int n = gbml2_scan(c->g, &c->L, gml_progress, 0);
    if (n < 0) {
      c->L.nrows = 0;
      msg_wait(k_gml_full_t, UI_WARN, k_gml_full_1, k_gml_full_2);
      return false;
    }
  }
  c->this_map = -1;
  for (int i = 0; i < c->L.nmaps; i++)
    if (c->L.maps[i].group == c->cur_group && c->L.maps[i].num == c->cur_num) { c->this_map = i; break; }
  c->nextra = c->this_map >= 0 && c->L.nrows > 0 ? gbml2_map_extras(c->g, &c->L, c->this_map, 0) : 0;
  return c->L.nrows > 0;
}

static int gml_count(void* vc, int list) { return gbml2_count(&((const Gml*)vc)->L, list); }

/* M5: a FIXED row never reads a flag (it is "always here"); every other row reads its KEY in its own region (event or daily). */
static bool gml_rowflag(const Gml* c, const MlRow* r) {
  if (ML_ROW_CLASS(r) == ML_C_FIXED) return false;
  return gbml2_key_get(c->s, c->game, r->flag);
}

static int gml_marked(void* vc, int list) {
  const Gml* c = (const Gml*)vc;
  int n = 0;
  for (int i = 0; i < c->L.nrows; i++)
    if (ML_ROW_LIST(&c->L.rows[i]) == list && gml_rowflag(c, &c->L.rows[i])) n++;
  return n;
}

static bool gml_flag(void* vc, uint16_t flag) { const Gml* c = (const Gml*)vc; return gbml2_key_get(c->s, c->game, flag); }

/* The row's name (the "!" marker is added by gml_row_text) and its place. Pure reads of the scanned rows. */
static void gml_name(const Gml* c, const MlRow* r, int list, char* dst, int cap) {
  if (cap <= 0) return;
  char t[24];                                    /* B520 fix: siprintf ignores the cap; format into t, copy at most cap - 1 (a 4-byte caller buffer smashed the panel's saved registers) */
  t[0] = 0;
  if (list == ML_LIST_ITEMS || list == ML_LIST_HIDDEN) {
    if (!gb_item_label(GBIN_GEN2, (uint8_t)r->id, dst, cap)) siprintf(t, k_gml_item_fmt, (unsigned)r->id);
  } else if (list == ML_LIST_TRAINERS) {
    siprintf(t, k_gml_trainer_fmt, (unsigned)(r->id >> 8), (unsigned)(r->id & 0xFFu));
  } else if (!c->L.gtab || !or_gb_person_name((int)c->L.gtab - 1, r->map < c->L.nmaps ? &c->L.maps[r->map] : NULL, r, dst, cap)) {
    siprintf(t, k_gml_person_fmt, (unsigned)r->idx + 1u);   /* B513-N: a role name when the row kept its sprite */
  }
  if (t[0]) { strncpy(dst, t, (size_t)cap - 1); }
  dst[cap - 1] = 0;
}

static void gml_place(const Gml* c, const MlRow* r, char* dst, int cap) {
  if (cap <= 0) return;
  dst[0] = 0;
  char t[24];                                    /* B520 fix: bounded copy (see gml_name) */
  t[0] = 0;
  if (r->map < c->L.nmaps) siprintf(t, k_gml_place_fmt, (unsigned)c->L.maps[r->map].group, (unsigned)c->L.maps[r->map].num);
  size_t n = strlen(t);                          /* memcpy with an explicit length: no -Wstringop-truncation */
  if (n > (size_t)cap - 1) n = (size_t)cap - 1;
  memcpy(dst, t, n);
  dst[n] = 0;
  dst[cap - 1] = 0;
}

static int gml_open_list(void* vc, int list, const MlFilter* f, const char* search) {
  Gml* c = (Gml*)vc;
  MlFilterEnv env = { gml_flag, c };
  /* B509: the People group is in MlRow.spare on Gen 2 (pack bits 5-7 are not a group here), so ml_filter runs with kind 0 and the
   * kind is applied after. The tail rows (this map's FIXED extras) join only when the filter is "this map". */
  MlFilter ff = *f;
  const int kind = ff.kind;
  ff.kind = 0;
  const int nrows = (int)c->L.nrows + (ff.where == ML_WHERE_MAP && c->this_map >= 0 ? c->nextra : 0);
  int n = ml_filter(c->L.rows, nrows, list, &ff, c->this_map, &env, c->L.lrows, c->L.lcap);
  if (kind > 0 && list == ML_LIST_PEOPLE && n > 0) {
    int kept = 0;
    for (int k = 0; k < n; k++)
      if (GBML2_ROW_GROUP(&c->L.rows[c->L.lrows[k]]) == kind - 1) c->L.lrows[kept++] = c->L.lrows[k];
    n = kept;
  }
  if (search && search[0] && n > 0) {                      /* the name search needs no ROM read: names come from the rows */
    int kept = 0;
    char nm[32], pl[16];
    for (int k = 0; k < n; k++) {
      const MlRow* r = &c->L.rows[c->L.lrows[k]];
      gml_name(c, r, list, nm, (int)sizeof nm);
      gml_place(c, r, pl, (int)sizeof pl);
      if (ml_ci_contains(nm, search) || ml_ci_contains(pl, search)) c->L.lrows[kept++] = c->L.lrows[k];
    }
    n = kept;
  }
  c->ln = n;
  return n;
}

static uint16_t* gml_idx_buf(void* vc, int* cap) { Gml* c = (Gml*)vc; *cap = c->L.lcap; return c->L.idx; }

static void gml_row_text(void* vc, int list, int k, char* name, int ncap, char* place, int pcap, char* state, int scap) {
  Gml* c = (Gml*)vc;
  if (k < 0 || k >= c->ln) return;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  gml_place(c, r, place, pcap);
  {   /* B533-B: a story / gated / object row's name leads with "!", as the Gen 3 list does (pdna_map.c ml3_row_text) */
    char nb[40];
    const int cl = ML_ROW_CLASS(r);
    gml_name(c, r, list, nb, (int)sizeof nb);
    ml_fit_name(name, ncap, nb, cl == ML_C_STORY || cl == ML_C_GATED || cl == ML_C_OBJECT);
  }
  const char* sw = ml_state_word(list, ML_ROW_CLASS(r), gml_rowflag(c, r));
  if (scap > 0) {
    if (r->shared) siprintf(state, "%s +%d", sw, (int)r->shared);
    else { strncpy(state, sw, (size_t)scap - 1); }
    state[scap - 1] = 0;
  }
}

/* The row's own cell: the one ROM read the lists make after the scan (the caller keeps the file open). */
static bool gml_target(const Gml* c, int list, int k, GbMlAim* out) {
  if (k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (r->map >= c->L.nmaps) return false;
  uint8_t grp = c->L.maps[r->map].group, num = c->L.maps[r->map].num;
  GbMap2Events ev;
  uint8_t b[ROM_GBMAP2_OBJ_LEN];
  int x, y;
  if (!rgm2_events(c->g, grp, num, &ev)) return false;
  if (list == ML_LIST_HIDDEN) {                            /* bg event: y, x (no border offset) */
    if (!rgm2_bg_event(c->g, &ev, r->idx, b)) return false;
    y = b[0]; x = b[1];
  } else {                                                 /* object event: y+4, x+4 */
    if (!rgm2_object_event(c->g, &ev, r->idx, b)) return false;
    y = (int)b[1] - 4; x = (int)b[2] - 4;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
  }
  out->set = true; out->group = grp; out->num = num;
  out->x = (uint8_t)x; out->y = (uint8_t)y;
  return true;
}

/* START: aim at the row's own cell. */
static bool gml_jump(void* vc, int list, int k) {
  Gml* c = (Gml*)vc;
  return gml_target(c, list, k, &c->aim);
}

/* P472-PN1: what the panel hooks (pdna_gbmap2.c) get from the ops context. */
void* gbmaplist_host(void* vc) { return ((Gml*)vc)->host; }
bool gbmaplist_take_flipped(void* vc) { Gml* c = (Gml*)vc; bool f = c->flipped; c->flipped = false; return f; }
bool gbmaplist_target(void* vc, int list, int k, GbMlAim* out) { return out && gml_target((const Gml*)vc, list, k, out); }

static bool gml_can_edit(void* vc) { const Gml* c = (const Gml*)vc; return c->can_edit; }
static const char* gml_why(void* vc) { (void)vc; return app_gb_readonly_why(); }

static int gml_sw_kind(void* vc, int list, int k, int* shared) {
  const Gml* c = (const Gml*)vc;
  if (k < 0 || k >= c->ln || !shared) return -1;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  *shared = (int)r->shared;
  /* a Gold/Silver DAILY row (only if the daily region's offset were unmeasured; Gold's is measured) only explains, like a FIXED row */
  if (ML_ROW_CLASS(r) == ML_C_GIFT && !gbml2_key_editable(c->game, r->flag)) return ML_SW_FIXED;
  if (ML_ROW_CLASS(r) == ML_C_GIFT) return gbml2_row_kind(c->g, &c->L, r);   /* B509-L5: daily, or a one-time gift re-walked from its script */
  return ml_sw_kind(list, ML_ROW_CLASS(r), gml_rowflag(c, r));
}

/* The ONE flag switch: the live session's bit through gbfl_set, and the same bit in the visit's mask (a switch and its
 * undo cancel; a net-zero visit writes nothing). Refused (false, nothing changed) without can_edit, on an unreadable
 * flag region, or when gbfl_set / the mask refuse. The save itself is finished and committed once, at close. */
static bool gml_flip(void* vc, int list, int k) {
  Gml* c = (Gml*)vc;
  if (!c->can_edit) return false;                          /* the gate sits here too, not only in the dialogs */
  if (k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (ML_ROW_CLASS(r) == ML_C_FIXED) return false;          /* B2: a FIXED row has no flag; nothing to switch (never flag 0xFFFF) */
  if (!gbml2_key_editable(c->game, r->flag)) return false;  /* a Gold/Silver daily key until its offset is measured */
  if (ML_ROW_CLASS(r) == ML_C_GIFT && gbml2_row_kind(c->g, &c->L, r) >= ML_SW_EXPLAIN_FROM) return false;   /* L5: the gift is re-checked here, not trusted from the dialog */
  if (!(r->flag >= GBML2_FRUIT_BASE ? (c->daily_ok && c->fruit_ok) : r->flag >= GBML2_FLAGS ? c->daily_ok : c->region_ok)) {
    msg_wait(k_gml_edit_t, UI_WARN, PDNA_GBFLIP_NOSAVE_L1, PDNA_GBFLIP_NOCHANGE_L2);
    return false;
  }
  if (!c->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T, UI_WARN, PDNA_GBFLIP_CAUTION_L1, PDNA_GBFLIP_CAUTION_L2); c->warned = true; }
  bool was = gbml2_key_get(c->s, c->game, r->flag);
  if (gbml2_key_set(c->s, c->game, r->flag, !was) != GBS_OK) { gb_rollback(); ml_mask_clear(c->L.mask); snd_deny(); return false; }
  if (!ml_mask_flip(c->L.mask, r->flag)) {                 /* cannot track it: put it back at once */
    (void)gbml2_key_set(c->s, c->game, r->flag, was);
    return false;
  }
  log_line(k_gml_log_flip, (unsigned)r->flag, was ? "clear" : "set", list, k);
  c->flipped = true;
  return true;
}

static int gml_count_kind(void* vc, int list, int kind) { return gbml2_count_kind(&((const Gml*)vc)->L, list, kind); }

/* B513-R: a Gen-2 fruit tree row (the tree key field, no name matching): its dialog and panel words say fruit, not gift. */
static bool gml_row_tree(void* vc, int list, int k) {
  const Gml* c = (const Gml*)vc;
  (void)list;
  if (!c || k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  return ML_ROW_CLASS(r) == ML_C_GIFT && gbml2_key_field(r->flag) == GBF_FRUIT_TREES_G2;
}

static const MlOps k_gml_ops = { gml_prepare, gml_count, gml_marked, gml_open_list, gml_idx_buf, gml_row_text, gml_jump,
                                 gml_can_edit, gml_why, gml_sw_kind, gml_flip, gml_count_kind, gml_row_tree };

/* The save's own flags are untouched until the first flip; every flip is in the image already. On close: ONE gbs_finish
 * for the whole visit; a refusal rolls the image back (gb_rollback) and says so; a decline of the plain-write confirm
 * also rolls back. A net-zero visit (mask empty) does nothing at all. */
static void __attribute__((noinline)) gml_close_commit(Gml* c) {
  if (!ml_mask_any(c->L.mask)) return;
  if (!gb_hold_live() && !app_confirm(k_gml_save_t, k_gml_save_l)) { gb_rollback(); ml_mask_clear(c->L.mask); return; }
  GbsStatus st = gbs_finish(c->s);
  if (st != GBS_OK) {
    gb_rollback();
    snd_error();
    msg_wait(k_gml_edit_t, UI_WARN, gbs_status_text(st), PDNA_GBFLIP_NOCHANGE_L2);
  } else {
    gb_hold_commit("map flags");
  }
  ml_mask_clear(c->L.mask);
}

bool gbmaplist_run(GbSession* s, bool can_edit, const RomGbMap2* g, uint8_t cur_group, uint8_t cur_num,
                   bool fresh, GbMlAim* aim) {
  if (aim) memset(aim, 0, sizeof *aim);
  if (!s || s->gen != GB_GEN2 || !g || !g->ok) return false;
  uint8_t* tail = gb12_arena_tail(GB12_ARENA_TAIL_SLACK);
  if (!tail) return false;
  Gml c;
  memset(&c, 0, sizeof c);
  c.s = s; c.g = g; c.can_edit = can_edit;
  c.game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  c.cur_group = cur_group; c.cur_num = cur_num;
  gml_probe(&c);
  bool jumped = false;
  if (gbml2_layout(&c.L, tail, GB12_ARENA_TAIL_SLACK)) {
    gbml2_set_game(&c.L, c.game == GBF_G_CRYSTAL);
    if (fresh) maplist_reset();
    jumped = maplist_open(&k_gml_ops, &c);
    gml_close_commit(&c);
  }
  gb12_arena_tail_release();
  if (jumped && aim && c.aim.set) *aim = c.aim; else jumped = false;
  return jumped;
}

/* P472-PN1: the same lists as the see-through panel over the map view. `mem` (memlen bytes, 4-aligned) is the part of the
 * view's arena tail the view lends while the panel is up; `g` is the view's own open ROM; `host` reaches the hooks' state. The
 * first scan draws its progress line in Mode 3 between env->leave and env->back. The flips go through gml_flip (can_edit AND the
 * write-site gate app_can_edit()). The save is NOT finished here (the view commits once, at its close, like its own marker
 * flips): flags[0..*nflags) are the visit's net-changed flags (up to cap); more than cap = committed here at once and *nflags
 * is -1. Returns MLP_*. */
int gbmaplist_panel(GbSession* s, bool can_edit, const RomGbMap2* g, uint8_t cur_group, uint8_t cur_num, bool fresh,
                    uint8_t* mem, uint32_t memlen, void* host, const MlPanelEnv* env,
                    uint16_t* flags, int cap, int* nflags, bool* warned) {
  if (nflags) *nflags = 0;
  if (!s || !warned || s->gen != GB_GEN2 || !g || !g->ok || !mem || !env || !flags || !nflags) return MLP_FAIL;
  Gml c;
  memset(&c, 0, sizeof c);
  c.s = s; c.g = g; c.can_edit = can_edit && app_can_edit();
  c.game = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  c.cur_group = cur_group; c.cur_num = cur_num;
  c.host = host; c.warned = *warned;      /* the CAUTION shows once per visit, shared with the view's own marker flips */
  gml_probe(&c);
  if (!gbml2_layout(&c.L, mem, memlen)) return MLP_FAIL;
  gbml2_set_game(&c.L, c.game == GBF_G_CRYSTAL);
  if (fresh) maplist_reset();
  if (c.L.nrows == 0) {                                    /* the first scan: its progress line is Mode 3 (as Gen 3's first open) */
    env->leave(&c);
    bool ok = gml_prepare(&c);
    env->back(&c);
    if (!ok) return MLP_FAIL;
  }
  int r = maplist_panel(&k_gml_ops, &c, env);
  *warned = c.warned;
  if (ml_mask_any(c.L.mask)) {
    int n = gbml2_mask_export(c.L.mask, flags, cap);        /* B1: over GBML2_KEYS, so a daily key is exported too */
    if (n <= cap) *nflags = n;
    else { gml_close_commit(&c); *nflags = -1; }
  }
  return r;
}

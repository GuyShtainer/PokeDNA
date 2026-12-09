/* P472-M2-B: the Gen-1 map lists screen. See pdna_gbmaplist1.h. Mode 3 (the shared UI): no drawing while a ROM read is in
 * flight -- every draw below happens between reads, and the lists screens themselves are pdna_maplist.c's.
 * The close runs gbs_finish + gb_persist while the arena tail is still lent (it holds the rows and the touched mask):
 * nothing in the write path may use the tail. */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_gbmaplist1.h"
#include "pdna_maplist.h"      /* maplist_open / MlOps                         */
#include "gb_maplist1.h"       /* the row scanner (pure C)                     */
#include "gb_flags_rw.h"       /* gbfl_get_in / gbfl_set_in                    */
#include "gb_fields.h"
#include "gb_item_names.h"     /* gb_item_label / GBIN_GEN1                    */
#include "pdna_gen12.h"        /* gb12_arena_tail / gb_rollback / gb_hold_*    */
#include "pdna_app.h"          /* msg_wait / app_confirm / app_gb_readonly_why */
#include "pdna_layout.h"       /* PDNA_ML_*, PDNA_GBFLIP_*                     */
#include "ui.h"
#include "snd.h"
#include "log.h"

/* S0-MOVE: row text (widths pinned in tests/host_p472m2_sites_test.py). */
static const char k_g1l_trainer_fmt[] = "Trainer %u-%u";   /* S0-MOVE: trainer class - set (no name table read here) */
static const char k_g1l_person_fmt[]  = "Person %u";       /* S0-MOVE */
static const char k_g1l_item_fmt[]    = "ITEM-%u";         /* S0-MOVE: an item id outside the name table */
static const char k_g1l_coins[]       = "Coins";           /* S0-MOVE: a hidden coin entry */
static const char k_g1l_place_fmt[]   = "Map %u";          /* S0-MOVE: the map id (no map-name table in the Gen-1 ROM path) */
static const char k_g1l_unknown[]     = "?";               /* S0-MOVE: a trainer whose flag did not locate */
static const char k_g1l_edit_t[]      = "EDIT REFUSED";    /* S0-MOVE */
static const char k_g1l_save_t[]      = "Save data changes?";            /* S0-MOVE */
static const char k_g1l_save_l[]      = "Edits write immediately.";      /* S0-MOVE */
static const char k_g1l_full_t[]      = "MAP LISTS";       /* S0-MOVE */
static const char k_g1l_full_1[]      = "List full: too many";            /* S0-MOVE */
static const char k_g1l_full_2[]      = "entries in this ROM.";           /* S0-MOVE */
static const char k_g1l_log_flip[]    = "gbmaplist1: flip region %u flag %u -> %s (list %d row %d)";   /* S0-MOVE */

/* Region (MlRow.pack bits 5-7) -> the save's bitfield, and the key of its first bit in the touched mask. The mask is the
 * pure-C ml_mask's 2,400 bits too small for the 2,560 event bits, so the Gen-1 lists keep their own, one bit per
 * (region, flag): event 0.., toggle 2560.., hidden items 2816.., hidden coins 2928.. (2,944 bits). */
#define G1L_HIDDEN_MAX 24u   /* the same cap gb_maplist1.c scans with */
#define G1L_XMASK_BYTES 368u
static const GbField k_fs_field[4] = { GBF_EVENT_FLAGS_BASE, GBF_TOGGLE_OBJ_FLAGS, GBF_HIDDEN_ITEM_FLAGS, GBF_HIDDEN_COIN_FLAGS };
static const uint16_t k_fs_base[4] = { 0, 2560, 2816, 2928 };
#define G1L_RAM_GAME GBF_G_RED   /* Red, Blue and Yellow share every offset used here */

typedef struct {
  GbSession*      s;
  const RomGbMap1* g;
  const RomGbMap1X* x;
  bool            can_edit;
  bool            warned;        /* the CAUTION showed once this visit */
  GbMl1           L;
  uint8_t*        xmask;         /* G1L_XMASK_BYTES, carved from the end of the arena tail */
  int             ln;            /* length of the open list */
  int             this_map;      /* map table index of the map the player looks at, -1 if none */
  uint8_t         cur_map;
  GbMlAim         aim;           /* P472-B1-B: the cell START jumped to (set only when it did) */
} G1l;

/* ---- the touched mask: one bit per (region, flag); a switch XORs it, so a switch and its undo cancel ---- */
static bool g1l_xm_flip(uint8_t* m, unsigned fs, uint16_t flag) {
  if (!m || fs > 3u) return false;
  unsigned k = (unsigned)k_fs_base[fs] + flag;
  if (k >= G1L_XMASK_BYTES * 8u) return false;
  m[k >> 3] = (uint8_t)(m[k >> 3] ^ (1u << (k & 7u)));
  return true;
}
static bool g1l_xm_any(const uint8_t* m) {
  for (uint32_t i = 0; i < G1L_XMASK_BYTES; i++) if (m[i]) return true;
  return false;
}
static void g1l_xm_clear(uint8_t* m) { memset(m, 0, G1L_XMASK_BYTES); }

static void g1l_progress(int done, int total, void* vp) {
  (void)vp;
  char l[48];
  siprintf(l, PDNA_ML_PROGRESS_FMT, done, total);
  ui_fill_rect(0, PDNA_ML_PROG_Y - 1, UI_SCR_W, 11, UI_BG);
  (void)ui_ptext_fit(PDNA_ML_TEXT_X, PDNA_ML_PROG_Y, PDNA_ML_TEXT_W, UI_TEXT, l);
}

static bool g1l_prepare(void* vc) {
  G1l* c = (G1l*)vc;
  if (c->L.nrows == 0) {                                  /* first open of the visit: scan */
    ui_clear();
    ui_text(4, 4, UI_TITLE, PDNA_ML_TITLE);
    ui_hline(0, 14, UI_SCR_W, UI_BORDER);
    int n = gbml1_scan(c->g, c->x, &c->L, g1l_progress, 0);
    if (n < 0) {
      c->L.nrows = 0;
      msg_wait(k_g1l_full_t, UI_WARN, k_g1l_full_1, k_g1l_full_2);
      return false;
    }
  }
  c->this_map = -1;
  for (int i = 0; i < c->L.nmaps; i++)
    if (c->L.maps[i].num == c->cur_map) { c->this_map = i; break; }
  return c->L.nrows > 0;
}

static int g1l_count(void* vc, int list) { return gbml1_count(&((const G1l*)vc)->L, list); }

static bool g1l_known(const MlRow* r) { return ML_ROW_FS(r) <= GBML1_FS_HIDDEN_COIN; }

/* The row's flag in its own region. A row with no located flag reads as not set. */
static bool g1l_rowflag(const G1l* c, const MlRow* r) {
  unsigned fs = ML_ROW_FS(r);
  if (fs > GBML1_FS_HIDDEN_COIN) return false;
  return gbfl_get_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag);
}

static int g1l_marked(void* vc, int list) {
  const G1l* c = (const G1l*)vc;
  int n = 0;
  for (int i = 0; i < c->L.nrows; i++)
    if (ML_ROW_LIST(&c->L.rows[i]) == list && g1l_rowflag(c, &c->L.rows[i])) n++;
  return n;
}

/* ml_filter hands its callback only the flag number, not the region: the Show line is applied here, per row, instead
 * (the filter itself runs with Show = all). So this callback is never asked anything that matters. */
static bool g1l_flag(void* vc, uint16_t flag) { (void)vc; (void)flag; return false; }

static void g1l_name(const MlRow* r, int list, char* dst, int cap) {
  if (cap <= 0) return;
  if (list == ML_LIST_ITEMS || list == ML_LIST_HIDDEN) {
    if (list == ML_LIST_HIDDEN && ML_ROW_FS(r) == GBML1_FS_HIDDEN_COIN) { strncpy(dst, k_g1l_coins, (size_t)cap - 1); dst[cap - 1] = 0; return; }
    if (!gb_item_label(GBIN_GEN1, (uint8_t)r->id, dst, cap)) siprintf(dst, k_g1l_item_fmt, (unsigned)r->id);
  } else if (list == ML_LIST_TRAINERS) {
    siprintf(dst, k_g1l_trainer_fmt, (unsigned)(r->id >> 8), (unsigned)(r->id & 0xFFu));
  } else {
    siprintf(dst, k_g1l_person_fmt, (unsigned)r->idx + 1u);
  }
  dst[cap - 1] = 0;
}

static void g1l_place(const G1l* c, const MlRow* r, char* dst, int cap) {
  if (cap <= 0) return;
  dst[0] = 0;
  if (r->map < c->L.nmaps) siprintf(dst, k_g1l_place_fmt, (unsigned)c->L.maps[r->map].num);
  dst[cap - 1] = 0;
}

static int g1l_open_list(void* vc, int list, const MlFilter* f, const char* search) {
  G1l* c = (G1l*)vc;
  MlFilter all = *f;
  all.show = ML_SHOW_ALL;                                  /* Show is applied below, with each row's own region */
  MlFilterEnv env = { g1l_flag, c };
  int n = ml_filter(c->L.rows, c->L.nrows, list, &all, c->this_map, &env, c->L.lrows, c->L.rowcap);
  int kept = 0;
  char nm[32], pl[16];
  for (int k = 0; k < n; k++) {
    const MlRow* r = &c->L.rows[c->L.lrows[k]];
    if (f->show != ML_SHOW_ALL && ((f->show == ML_SHOW_DONE) != g1l_rowflag(c, r))) continue;
    if (search && search[0]) {                              /* the name search needs no ROM read: names come from the rows */
      g1l_name(r, list, nm, (int)sizeof nm);
      g1l_place(c, r, pl, (int)sizeof pl);
      if (!ml_ci_contains(nm, search) && !ml_ci_contains(pl, search)) continue;
    }
    c->L.lrows[kept++] = c->L.lrows[k];
  }
  c->ln = kept;
  return kept;
}

static uint16_t* g1l_idx_buf(void* vc, int* cap) { G1l* c = (G1l*)vc; *cap = c->L.rowcap; return c->L.idx; }

static void g1l_row_text(void* vc, int list, int k, char* name, int ncap, char* place, int pcap, char* state, int scap) {
  G1l* c = (G1l*)vc;
  if (k < 0 || k >= c->ln) return;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  g1l_place(c, r, place, pcap);
  g1l_name(r, list, name, ncap);
  if (scap <= 0) return;
  if (!g1l_known(r)) { strncpy(state, k_g1l_unknown, (size_t)scap - 1); state[scap - 1] = 0; return; }
  const char* sw = ml_state_word(list, ML_ROW_CLASS(r), g1l_rowflag(c, r));
  if (r->shared) siprintf(state, "%s +%d", sw, (int)r->shared);
  else strncpy(state, sw, (size_t)scap - 1);
  state[scap - 1] = 0;
}

/* START: aim at the row's own cell, as Gen 2's gml_jump does. An object row: the object's y/x minus the game's +4 border. A hidden
 * row: the entry's own (y, x) from rgm1x_hidden (step coordinates, no border). The ROM is still open under the lists. A row whose
 * map or cell cannot be read refuses with the deny buzz and the lists stay up. */
static bool g1l_jump(void* vc, int list, int k) {
  G1l* c = (G1l*)vc;
  if (k < 0 || k >= c->ln) { snd_deny(); return false; }
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (r->map >= c->L.nmaps) { snd_deny(); return false; }
  uint8_t num = c->L.maps[r->map].num;
  GbMap1Header hdr;
  int x = -1, y = -1;
  if (!rgm1_header(c->g, num, &hdr)) { snd_deny(); return false; }
  if (list == ML_LIST_HIDDEN) {
    GbMap1Hidden hd[G1L_HIDDEN_MAX]; uint8_t nh = 0;
    if (!rgm1x_hidden(c->x, num, hd, G1L_HIDDEN_MAX, &nh)) { snd_deny(); return false; }
    for (uint8_t i = 0; i < nh; i++) if (hd[i].idx == r->idx) { y = hd[i].y; x = hd[i].x; break; }
  } else {
    GbMap1Objects ob;
    if (!rgm1_objects(c->g, &hdr, &ob) || r->idx >= ob.nobjs) { snd_deny(); return false; }
    y = (int)ob.obj[r->idx].raw[1] - 4; x = (int)ob.obj[r->idx].raw[2] - 4;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
  }
  if (x < 0 || y < 0) { snd_deny(); return false; }
  c->aim.set = true; c->aim.group = 0; c->aim.num = num;
  c->aim.x = (uint8_t)x; c->aim.y = (uint8_t)y;
  return true;
}

static bool g1l_can_edit(void* vc) { const G1l* c = (const G1l*)vc; return c->can_edit; }
static const char* g1l_why(void* vc) { (void)vc; return app_gb_readonly_why(); }

static int g1l_sw_kind(void* vc, int list, int k, int* shared) {
  const G1l* c = (const G1l*)vc;
  if (k < 0 || k >= c->ln || !shared) return -1;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  *shared = (int)r->shared;
  return ml_sw_kind(list, ML_ROW_CLASS(r), g1l_rowflag(c, r));
}

/* Can the row's region be read at all? One byte probe of its first byte. */
static bool g1l_region_ok(const G1l* c, unsigned fs) {
  uint8_t probe = 0;
  uint32_t fo = fs <= GBML1_FS_HIDDEN_COIN ? gbf_off(G1L_RAM_GAME, k_fs_field[fs]) : 0;
  return fo && gbs_read_field(c->s, fo, &probe, 1) == GBS_OK;
}

/* The ONE flag switch: the live session's bit through gbfl_set_in (the row's own region), and the same bit in the
 * visit's mask (a switch and its undo cancel; a net-zero visit writes nothing). Refused (false, nothing changed)
 * without can_edit, for a trainer whose flag is unknown, on an unreadable region, or when gbfl_set_in / the mask refuse.
 * The save itself is finished and committed once, at close. */
static bool g1l_flip(void* vc, int list, int k) {
  G1l* c = (G1l*)vc;
  if (!c->can_edit) return false;                          /* the gate sits here too, not only in the dialogs */
  if (k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (!g1l_known(r)) return false;                         /* "?": no flag was located, nothing to switch */
  unsigned fs = ML_ROW_FS(r);
  if (!g1l_region_ok(c, fs)) {
    msg_wait(k_g1l_edit_t, UI_WARN, PDNA_GBFLIP_NOSAVE_L1, PDNA_GBFLIP_NOCHANGE_L2);
    return false;
  }
  if (!c->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T, UI_WARN, PDNA_GBFLIP_CAUTION_L1, PDNA_GBFLIP_CAUTION_L2); c->warned = true; }
  bool was = g1l_rowflag(c, r);
  if (gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, !was) != GBS_OK) {
    gb_rollback(); g1l_xm_clear(c->xmask); snd_deny(); return false;
  }
  if (!g1l_xm_flip(c->xmask, fs, r->flag)) {               /* cannot track it: put it back at once */
    (void)gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, was);
    return false;
  }
  log_line(k_g1l_log_flip, fs, (unsigned)r->flag, was ? "clear" : "set", list, k);
  return true;
}

static const MlOps k_g1l_ops = { g1l_prepare, g1l_count, g1l_marked, g1l_open_list, g1l_idx_buf, g1l_row_text, g1l_jump,
                                 g1l_can_edit, g1l_why, g1l_sw_kind, g1l_flip };

/* The save's own flags are untouched until the first flip; every flip is in the image already. On close: ONE gbs_finish
 * for the whole visit; a refusal rolls the image back (gb_rollback) and says so; a decline of the plain-write confirm
 * also rolls back. A net-zero visit (mask empty) does nothing at all. */
static void __attribute__((noinline)) g1l_close_commit(G1l* c) {
  if (!g1l_xm_any(c->xmask)) return;
  if (!gb_hold_live() && !app_confirm(k_g1l_save_t, k_g1l_save_l)) { gb_rollback(); g1l_xm_clear(c->xmask); return; }
  GbsStatus st = gbs_finish(c->s);
  if (st != GBS_OK) {
    gb_rollback();
    snd_error();
    msg_wait(k_g1l_edit_t, UI_WARN, gbs_status_text(st), PDNA_GBFLIP_NOCHANGE_L2);
  } else {
    gb_hold_commit("map flags");
  }
  g1l_xm_clear(c->xmask);
}

bool gbmaplist1_run(GbSession* s, bool can_edit, const RomGbMap1* g, const RomGbMap1X* x, uint8_t cur_map,
                    bool fresh, GbMlAim* aim) {
  if (aim) memset(aim, 0, sizeof *aim);
  if (!s || s->gen != GB_GEN1 || !g || !g->ok || !x || !x->ok) return false;
  uint8_t* tail = gb12_arena_tail(GB12_ARENA_TAIL_SLACK);
  if (!tail) return false;
  G1l c;
  bool jumped = false;
  memset(&c, 0, sizeof c);
  c.s = s; c.g = g; c.x = x; c.can_edit = can_edit;
  c.cur_map = cur_map;
  c.xmask = tail + GB12_ARENA_TAIL_SLACK - G1L_XMASK_BYTES;   /* 4-aligned: the slack and 368 are both multiples of 4 */
  if (gbml1_layout(&c.L, tail, GB12_ARENA_TAIL_SLACK - G1L_XMASK_BYTES)) {
    g1l_xm_clear(c.xmask);
    if (fresh) maplist_reset();
    jumped = maplist_open(&k_g1l_ops, &c);   /* true = START took a row's jump: c.aim is the cell */
    g1l_close_commit(&c);                   /* the visit's switches commit before the view opens */
  }
  gb12_arena_tail_release();
  if (jumped && aim && c.aim.set) { *aim = c.aim; return true; }
  return false;
}

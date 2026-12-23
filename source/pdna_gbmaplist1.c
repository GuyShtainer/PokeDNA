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
#include "obj_role.h"          /* B513-N or_gb_person_name                      */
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
static const char k_g1l_log_rel[]     = "gbmaplist1: related %u -> %s (list %d row %d)";        /* S0-MOVE: B548-C */

/* Region (MlRow.pack bits 5-7) -> the save's bitfield, and the key of its first bit in the touched mask. The mask is the
 * pure-C ml_mask's 2,400 bits too small for the 2,560 event bits, so the Gen-1 lists keep their own, one bit per
 * (region, flag): event 0.., toggle 2560.., hidden items 2816.., hidden coins 2928.., map-script state bytes 2944.. (one bit per
 * byte index, 200 bits; 3,144 bits in all, B548-C1). */
#define G1L_HIDDEN_MAX 24u   /* the same cap gb_maplist1.c scans with */
#define G1L_XMASK_BYTES GBML1_XMASK_BYTES
#define G1L_NFS 7u           /* regions 0-3 are bitfields, region 4 (GBML1_FS_STATE) is the map-script byte array; B548-C: 5 = the badge byte, 6 = wBeatGymFlags (the related flags only, never a row's region) */
static const GbField k_fs_field[G1L_NFS] = { GBF_EVENT_FLAGS_BASE, GBF_TOGGLE_OBJ_FLAGS, GBF_HIDDEN_ITEM_FLAGS, GBF_HIDDEN_COIN_FLAGS, GBF_G1_MAP_SCRIPTS, GBF_BADGES, GBF_G1_BEAT_GYM };
static const uint16_t k_fs_base[G1L_NFS] = { 0, 2560, 2816, 2928, 2944, 3144, 3152 };
#define G1L_RAM_GAME GBF_G_RED   /* Red, Blue and Yellow share every offset used here */

typedef struct {
  GbSession*      s;
  const RomGbMap1* g;
  const RomGbMap1X* x;
  bool            can_edit;
  bool            warned;        /* the CAUTION showed once this visit */
  GbMl1           L;
  uint8_t*        xmask;         /* G1L_XMASK_BYTES, carved from the end of the arena tail */
  G1lRel*         rel;           /* B548-C: the related-flags scratch, carved just below the mask (never overlapping it) */
  uint8_t         nrel;          /* B548-C: entries of the last rel_text offer (0 = none) */
  int16_t         rel_list, rel_k; /* ... and the row it was made for */
  bool            rel_all;       /* the answer: A = write them too */
  int             nextra;        /* B509-L2: this map's FIXED extras written in the row tail rows[nrows ..] */
  int             ln;            /* length of the open list */
  int             this_map;      /* map table index of the map the player looks at, -1 if none */
  uint8_t         cur_map;
  GbMlAim         aim;           /* P472-B1-B: the cell START jumped to (set only when it did) */
  bool            flipped;       /* P472-PN1: a row flip happened since the host last asked */
  void*           host;          /* P472-PN1: the map view's own state, for the panel hooks (NULL in the full-screen lists) */
} G1l;

/* ---- the touched mask: one bit per (region, flag); a switch XORs it, so a switch and its undo cancel ---- */
static bool g1l_xm_flip(uint8_t* m, unsigned fs, uint16_t flag) {
  if (!m || fs >= G1L_NFS) return false;
  unsigned k = (unsigned)k_fs_base[fs] + flag;
  if (k >= G1L_XMASK_BYTES * 8u) return false;
  m[k >> 3] = (uint8_t)(m[k >> 3] ^ (1u << (k & 7u)));
  return true;
}
static bool g1l_xm_get(const uint8_t* m, unsigned fs, uint16_t flag) {
  if (!m || fs >= G1L_NFS) return false;
  unsigned k = (unsigned)k_fs_base[fs] + flag;
  return k < G1L_XMASK_BYTES * 8u && ((m[k >> 3] >> (k & 7u)) & 1u) != 0u;
}
static bool g1l_xm_any(const uint8_t* m) {
  for (uint32_t i = 0; i < G1L_XMASK_BYTES; i++) if (m[i]) return true;
  return false;
}
static void g1l_xm_clear(uint8_t* m) { memset(m, 0, G1L_XMASK_BYTES); }

static void g1l_progress(int done, int total, void* vp) {
  if ((done & 15) && done != total) return;   /* B567: a line printed for every map flickers */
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
  c->nextra = c->this_map >= 0 && c->L.nrows > 0 ? gbml1_map_extras(c->g, c->x, &c->L, c->this_map, 0) : 0;
  return c->L.nrows > 0;
}

static int g1l_count(void* vc, int list) { return gbml1_count(&((const G1l*)vc)->L, list); }

/* B548-C1: a FS_STATE row (flag = byte index | value << 8): beaten 1 / not beaten 0 / mid-way or unreadable -1 (gbml1_state_read). */
static int g1l_state(const G1l* c, const MlRow* r) {
  uint8_t b = 0;
  if (!gbfl_get_u8_in(c->s, G1L_RAM_GAME, GBF_G1_MAP_SCRIPTS, (uint16_t)(r->flag & 0xFFu), &b)) return -1;
  return gbml1_state_read(r->flag, b);
}

/* A located flag. A STATE row is known only while its byte reads 0 or its value; any other byte is the cutscene mid-way:
 * shown "?" and never switched. */
static bool g1l_known(const G1l* c, const MlRow* r) {
  unsigned fs = ML_ROW_FS(r);
  if (fs == GBML1_FS_STATE) return g1l_state(c, r) >= 0;
  return fs <= GBML1_FS_HIDDEN_COIN;
}

/* The row's flag in its own region. A row with no located flag reads as not set. */
static bool g1l_rowflag(const G1l* c, const MlRow* r) {
  unsigned fs = ML_ROW_FS(r);
  if (fs == GBML1_FS_STATE) return g1l_state(c, r) == 1;   /* beaten = the byte reached its value */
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

static void g1l_name(const G1l* c, const MlRow* r, int list, char* dst, int cap) {
  if (cap <= 0) return;
  char t[24];                                    /* B520 fix (as gml_name): siprintf ignores the cap; format into t, copy at most cap - 1 */
  t[0] = 0;
  if (list == ML_LIST_ITEMS || list == ML_LIST_HIDDEN) {
    if (list == ML_LIST_HIDDEN && ML_ROW_FS(r) == GBML1_FS_HIDDEN_COIN) { strncpy(dst, k_g1l_coins, (size_t)cap - 1); dst[cap - 1] = 0; return; }
    if (!gb_item_label(GBIN_GEN1, (uint8_t)r->id, dst, cap)) siprintf(t, k_g1l_item_fmt, (unsigned)r->id);
  } else if (list == ML_LIST_TRAINERS) {
    siprintf(t, k_g1l_trainer_fmt, (unsigned)(r->id >> 8), (unsigned)(r->id & 0xFFu));
  } else if (!c->L.gtab || !or_gb_person_name((int)c->L.gtab - 1, r->map < c->L.nmaps ? &c->L.maps[r->map] : NULL, r, dst, cap)) {
    siprintf(t, k_g1l_person_fmt, (unsigned)r->idx + 1u);   /* B513-N: a role name when the row kept its sprite */
  }
  if (t[0]) { strncpy(dst, t, (size_t)cap - 1); }
  dst[cap - 1] = 0;
}

static void g1l_place(const G1l* c, const MlRow* r, char* dst, int cap) {
  if (cap <= 0) return;
  dst[0] = 0;
  char t[24];                                    /* B520 fix: bounded copy ("Map 255" is 8 bytes; the panel passes 4) */
  t[0] = 0;
  if (r->map < c->L.nmaps) siprintf(t, k_g1l_place_fmt, (unsigned)c->L.maps[r->map].num);
  size_t n = strlen(t);                          /* memcpy with an explicit length: no -Wstringop-truncation */
  if (n > (size_t)cap - 1) n = (size_t)cap - 1;
  memcpy(dst, t, n);
  dst[n] = 0;
  dst[cap - 1] = 0;
}

static int g1l_open_list(void* vc, int list, const MlFilter* f, const char* search) {
  G1l* c = (G1l*)vc;
  MlFilter all = *f;
  all.show = ML_SHOW_ALL;                                  /* Show is applied below, with each row's own region */
  const int kind = all.kind;
  all.kind = 0;                                            /* B509: the group is MlRow.spare here (pack bits 5-7 are the flag region): applied below */
  MlFilterEnv env = { g1l_flag, c };
  /* the tail rows (this map's FIXED extras) join only when the filter is "this map" */
  const int nrows = (int)c->L.nrows + (all.where == ML_WHERE_MAP && c->this_map >= 0 ? c->nextra : 0);
  int n = ml_filter(c->L.rows, nrows, list, &all, c->this_map, &env, c->L.lrows, c->L.rowcap);
  int kept = 0;
  char nm[32], pl[16];
  for (int k = 0; k < n; k++) {
    const MlRow* r = &c->L.rows[c->L.lrows[k]];
    if (kind > 0 && list == ML_LIST_PEOPLE && GBML1_ROW_GROUP(r) != kind - 1) continue;
    if (f->show != ML_SHOW_ALL && ((f->show == ML_SHOW_DONE) != g1l_rowflag(c, r))) continue;
    if (search && search[0]) {                              /* the name search needs no ROM read: names come from the rows */
      g1l_name(c, r, list, nm, (int)sizeof nm);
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
  {   /* B533-A: a story / gated / object row's name leads with "!", as the Gen 3 list does (pdna_map.c ml3_row_text) */
    char nb[40];
    int cl = ML_ROW_CLASS(r);
    g1l_name(c, r, list, nb, (int)sizeof nb);
    ml_fit_name(name, ncap, nb, cl == ML_C_STORY || cl == ML_C_GATED || cl == ML_C_OBJECT);
  }
  if (scap <= 0) return;
  if (!g1l_known(c, r) && ML_ROW_CLASS(r) != ML_C_FIXED) { strncpy(state, k_g1l_unknown, (size_t)scap - 1); state[scap - 1] = 0; return; }
  const char* sw = ml_state_word(list, ML_ROW_CLASS(r), g1l_rowflag(c, r));
  if (r->shared) siprintf(state, "%s +%d", sw, (int)r->shared);
  else strncpy(state, sw, (size_t)scap - 1);
  state[scap - 1] = 0;
}

/* The row's own cell, as Gen 2's gml_target does: an object row: the object's y/x minus the game's +4 border. A hidden row: the entry's
 * own (y, x) from rgm1x_hidden (step coordinates, no border). The ROM is still open under the lists. A row whose map or cell cannot
 * be read gives false. */
static bool g1l_target(const G1l* c, int list, int k, GbMlAim* out) {
  if (k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (r->map >= c->L.nmaps) return false;
  uint8_t num = c->L.maps[r->map].num;
  GbMap1Header hdr;
  int x = -1, y = -1;
  if (!rgm1_header(c->g, num, &hdr)) return false;
  if (list == ML_LIST_HIDDEN) {
    GbMap1Hidden hd[G1L_HIDDEN_MAX]; uint8_t nh = 0;
    if (!rgm1x_hidden(c->x, num, hd, G1L_HIDDEN_MAX, &nh)) return false;
    for (uint8_t i = 0; i < nh; i++) if (hd[i].idx == r->idx) { y = hd[i].y; x = hd[i].x; break; }
  } else {
    GbMap1Objects ob;
    if (!rgm1_objects(c->g, &hdr, &ob) || r->idx >= ob.nobjs) return false;
    y = (int)ob.obj[r->idx].raw[1] - 4; x = (int)ob.obj[r->idx].raw[2] - 4;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
  }
  if (x < 0 || y < 0) return false;
  out->set = true; out->group = 0; out->num = num;
  out->x = (uint8_t)x; out->y = (uint8_t)y;
  return true;
}

/* START: aim at the row's own cell, refusing with the deny buzz (the lists stay up) when it cannot be read. */
static bool g1l_jump(void* vc, int list, int k) {
  G1l* c = (G1l*)vc;
  if (!g1l_target(c, list, k, &c->aim)) { snd_deny(); return false; }
  return true;
}

/* P472-PN1: what the panel hooks (pdna_gbmap.c) get from the ops context. */
void* gbmaplist1_host(void* vc) { return ((G1l*)vc)->host; }
bool gbmaplist1_take_flipped(void* vc) { G1l* c = (G1l*)vc; bool f = c->flipped; c->flipped = false; return f; }
bool gbmaplist1_target(void* vc, int list, int k, GbMlAim* out) { return out && g1l_target((const G1l*)vc, list, k, out); }

static bool g1l_can_edit(void* vc) { const G1l* c = (const G1l*)vc; return c->can_edit; }
static const char* g1l_why(void* vc) { (void)vc; return app_gb_readonly_why(); }

static int g1l_sw_kind(void* vc, int list, int k, int* shared) {
  const G1l* c = (const G1l*)vc;
  if (k < 0 || k >= c->ln || !shared) return -1;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  *shared = (int)r->shared;
  if (ML_ROW_CLASS(r) == ML_C_GIFT) return gbml1_row_kind(c->g, c->x, &c->L, r);   /* B514-G2: a giver row re-walks its script (Gen 2 twin: gml_sw_kind) */
  return ml_sw_kind(list, ML_ROW_CLASS(r), g1l_rowflag(c, r));
}

/* Can the row's region be read at all? One byte probe of its first byte. */
static bool g1l_region_ok(const G1l* c, unsigned fs) {
  uint8_t probe = 0;
  uint32_t fo = fs < G1L_NFS ? gbf_off(G1L_RAM_GAME, k_fs_field[fs]) : 0;
  return fo && gbs_read_field(c->s, fo, &probe, 1) == GBS_OK;
}

/* B548-C + B548f2-F2: the related flags of row k, as the flip will really write them. The walk's list is cut to the entries that CHANGE
 * (an entry already at its target is dropped, so the dialog's count is the flags that move); an un-beat of a row this visit's own
 * "beat with A" made keeps only what that beat changed (its mask bit), so beat + un-beat with A is the identity. Returns the entries
 * kept (c->rel->e[0..n)) and the totals over them, *walked = what the walk found before the cut (0 = it found or allowed nothing); 0 = no offer (not a story trainer, refused, or nothing would change). The walk window
 * is the carve's line area, free until the lines are written. */
static int g1l_rel_build(G1l* c, int k, GbRel1Sum* sum, uint8_t* walked) {
  *walked = 0;
  if (!c->rel || k < 0 || k >= c->ln) return 0;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (!gbml1_row_related(c->g, c->x, &c->L, r, (uint8_t*)(void*)c->rel->line, c->rel->e, GBREL1_CAP, sum)) return 0;
  *walked = sum->n;
  const bool was = g1l_rowflag(c, r);
  if (!was && gbml1_row_battled(&c->L, r)) {      /* Oak's Lab before its last script step: hiding the rival freezes the scene */
    uint8_t b = 0;
    if (!gbfl_get_u8_in(c->s, G1L_RAM_GAME, GBF_G1_MAP_SCRIPTS, 0u, &b) || b != (gbml1_is_yellow(c->g) ? 22u : 18u)) return 0;
  }
  const bool st = ML_ROW_FS(r) == GBML1_FS_STATE;
  const uint16_t fl = st ? (uint16_t)(r->flag & 0xFFu) : r->flag;
  const bool own = g1l_xm_get(c->xmask, ML_ROW_FS(r), fl);   /* beaten and touched this visit: it was unbeaten when the visit began */
  uint8_t nw = sum->n;
  if ((was || own) && ML_ROW_FS(r) == GBML1_FS_EVENT && ML_ROW_CLASS(r) == ML_C_STORY)     /* the trainer's own person: his talk script hides him, the walk does not see it */
    for (int i = 0; i < (int)c->L.nrows && nw < GBREL1_CAP; i++) {
      const MlRow* p = &c->L.rows[i];
      if (p == r || p->map != r->map || p->idx != r->idx || ML_ROW_FS(p) != GBML1_FS_TOGGLE) continue;
      bool have = false;
      for (uint8_t j = 0; j < nw; j++) have = have || (c->rel->e[j].fs == GBREL1_TOG && c->rel->e[j].bit == p->flag);
      if (!have) { c->rel->e[nw].fs = GBREL1_TOG; c->rel->e[nw].on = 1u; c->rel->e[nw].bit = p->flag; nw++; }
      break;
    }
  const uint8_t n = gbrel1_keep(c->s, G1L_RAM_GAME, k_fs_field, k_fs_base, G1L_NFS, c->xmask, G1L_XMASK_BYTES * 8u, c->rel->e, nw, !was, own);
  if (nw == 0) return 0;
  gbml1_rel_resum(&c->L, r, c->rel->e, n, sum);
  return n;
}

/* B548-C: the dialog lines of the related-flags offer of row k. 0 = no offer: nrel stays 0 and the flip is the own bit alone. */
static int g1l_rel_text(void* vc, int list, int k, const char** lines, int cap) {
  G1l* c = (G1l*)vc;
  GbRel1Sum sum;
  uint8_t walked;
  c->nrel = 0; c->rel_all = false;
  if (!c->rel || !lines || cap < (int)GBREL1_LINES || list < 0 || k < 0 || k >= c->ln) return 0;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (g1l_rel_build(c, k, &sum, &walked) == 0) return 0;
  int nl = gbrel1_lines(&sum, !g1l_rowflag(c, r), c->rel->line);
  if (nl <= 0 || nl > (int)GBREL1_LINES) return 0;
  for (int i = 0; i < nl; i++) lines[i] = c->rel->line[i];
  c->nrel = sum.n; c->rel_list = (int16_t)list; c->rel_k = (int16_t)k;
  return g1l_rowflag(c, r) && sum.tog_on ? -nl : nl;   /* negative = all or nothing: B on this box opens the "ONLY THIS ONE?" box (B556); its A flips the own flag alone (the people stay hidden, the game can freeze), its B writes nothing */
}
/* B548f2-F4: what the row's STORY TRAINER warning may name: bit 0 = a badge changes, bit 1 = a gym state changes; -1 = not known (no walk: the old words). */
static int g1l_rel_peek(void* vc, int list, int k) {
  G1l* c = (G1l*)vc;
  GbRel1Sum sum;
  uint8_t walked;
  if (!c->rel || list < 0 || k < 0 || k >= c->ln) return -1;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (ML_ROW_CLASS(r) != ML_C_STORY) return -1;
  (void)g1l_rel_build(c, k, &sum, &walked);
  c->nrel = 0; c->rel_all = false;                /* a peek makes no offer */
  if (walked == 0) return -1;                     /* the walk found / allowed nothing (refused, shared quiz flag): say nothing new */
  return (sum.badge ? 1 : 0) | (sum.gym ? 2 : 0);
}
/* B548f2-F4: the soft-lock CAUTION, once per visit, BEFORE the "A all / B only this one" ask (the player must not commit to "all" first).
 * Silent when the flip will refuse anyway (the flip's own NOSAVE message follows). g1l_flip keeps its own copy as the fallback. */
static void g1l_caution(void* vc, int list, int k) {
  G1l* c = (G1l*)vc;
  (void)list;
  if (c->warned || !c->can_edit || k < 0 || k >= c->ln) return;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (ML_ROW_CLASS(r) == ML_C_FIXED || !g1l_known(c, r) || !g1l_region_ok(c, ML_ROW_FS(r))) return;
  msg_wait(PDNA_GBFLIP_CAUTION_T, UI_WARN, PDNA_GBFLIP_CAUTION_L1, PDNA_GBFLIP_CAUTION_L2);
  c->warned = true;
}
static void g1l_rel_take(void* vc, bool all) { ((G1l*)vc)->rel_all = all; }
/* B548-C: only Oak's Lab rival (gbml1_row_battled); no ROM read. */
static bool g1l_row_battled(void* vc, int list, int k) {
  const G1l* c = (const G1l*)vc;
  (void)list;
  if (k < 0 || k >= c->ln) return false;
  return gbml1_row_battled(&c->L, &c->L.rows[c->L.lrows[k]]);
}

/* The ONE flag switch: the live session's bit through gbfl_set_in (the row's own region), and the same bit in the
 * visit's mask (a switch and its undo cancel; a net-zero visit writes nothing). Refused (false, nothing changed)
 * without can_edit, for a trainer whose flag is unknown, on an unreadable region, or when gbfl_set_in / the mask refuse.
 * The save itself is finished and committed once, at close. */
static bool g1l_flip(void* vc, int list, int k, bool rel) {
  G1l* c = (G1l*)vc;
  if (!c->can_edit) return false;                          /* the gate sits here too, not only in the dialogs */
  if (k < 0 || k >= c->ln) return false;
  const MlRow* r = &c->L.rows[c->L.lrows[k]];
  if (ML_ROW_CLASS(r) == ML_C_FIXED) return false;         /* B2: a FIXED row has no flag (region UNKNOWN, flag 0): never a toggle / event bit 0 */
  if (!g1l_known(c, r)) return false;                         /* "?": no flag was located, nothing to switch */
  if (ML_ROW_CLASS(r) == ML_C_GIFT && gbml1_row_kind(c->g, c->x, &c->L, r) >= ML_SW_EXPLAIN_FROM) return false;   /* B514-G2: the gift is re-checked here, not trusted from the dialog */
  unsigned fs = ML_ROW_FS(r);
  if (!g1l_region_ok(c, fs)) {
    msg_wait(k_g1l_edit_t, UI_WARN, PDNA_GBFLIP_NOSAVE_L1, PDNA_GBFLIP_NOCHANGE_L2);
    return false;
  }
  if (!c->warned) { msg_wait(PDNA_GBFLIP_CAUTION_T, UI_WARN, PDNA_GBFLIP_CAUTION_L1, PDNA_GBFLIP_CAUTION_L2); c->warned = true; }
  bool was = g1l_rowflag(c, r);
  const bool st = fs == GBML1_FS_STATE;                    /* B548-C1: a state byte: set = its value, clear = 0, mask bit = its index */
  const uint16_t fl = st ? (uint16_t)(r->flag & 0xFFu) : r->flag;
  const uint8_t  sv = (uint8_t)(r->flag >> 8);
  if ((st ? gbfl_put_u8_in(c->s, G1L_RAM_GAME, GBF_G1_MAP_SCRIPTS, fl, was ? 0u : sv) : gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, !was)) != GBS_OK) {
    gb_rollback(); g1l_xm_clear(c->xmask); snd_deny(); return false;
  }
  if (!g1l_xm_flip(c->xmask, fs, fl)) {                    /* cannot track it: put it back at once */
    if (st) (void)gbfl_put_u8_in(c->s, G1L_RAM_GAME, GBF_G1_MAP_SCRIPTS, fl, was ? sv : 0u);
    else (void)gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, was);
    return false;
  }
  if (rel && !gbrel1_apply(c->s, G1L_RAM_GAME, k_fs_field, k_fs_base, G1L_NFS, c->xmask, G1L_XMASK_BYTES * 8u, c->rel->e, c->nrel, !was)) {
    (void)g1l_xm_flip(c->xmask, fs, fl);                   /* B548-C: all or nothing: the own bit goes back exactly as above */
    if (st) (void)gbfl_put_u8_in(c->s, G1L_RAM_GAME, GBF_G1_MAP_SCRIPTS, fl, was ? sv : 0u);
    else (void)gbfl_set_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag, was);
    return false;
  }
  log_line(k_g1l_log_flip, fs, (unsigned)fl, was ? "clear" : "set", list, k);
  if (rel) log_line(k_g1l_log_rel, (unsigned)c->nrel, was ? "set back" : "set", list, k);
  c->flipped = true;
  return true;
}

/* The ONE entry: the related flags ride along only when the answer was A for THIS row (list and k match the offer). Every exit clears the offer. */
static bool g1l_flip_rel(void* vc, int list, int k) {
  G1l* c = (G1l*)vc;
  const bool rel = c->rel_all && c->nrel > 0 && c->rel_list == list && c->rel_k == k;
  const bool ok = g1l_flip(c, list, k, rel);
  c->nrel = 0; c->rel_all = false;
  return ok;
}

static int g1l_count_kind(void* vc, int list, int kind) { return gbml1_count_kind(&((const G1l*)vc)->L, list, kind); }

static const MlOps k_g1l_ops = { g1l_prepare, g1l_count, g1l_marked, g1l_open_list, g1l_idx_buf, g1l_row_text, g1l_jump,
                                 g1l_can_edit, g1l_why, g1l_sw_kind, g1l_flip_rel, g1l_count_kind, NULL, g1l_rel_text, g1l_rel_take, g1l_row_battled, g1l_rel_peek, g1l_caution };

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
  c.xmask = tail + GB12_ARENA_TAIL_SLACK - G1L_XMASK_BYTES;   /* a byte array: no alignment needed (395 is not a multiple of 4; gbml1_layout rounds its own offsets) */
  const uint32_t relo = (GB12_ARENA_TAIL_SLACK - G1L_XMASK_BYTES - GBML1_REL_BYTES) & ~3u;   /* B548-C: the related-flags scratch sits below the mask; the layout gets what is below it */
  c.rel = (G1lRel*)(void*)(tail + relo);
  if (gbml1_layout(&c.L, tail, relo)) {
    gbml1_set_game(&c.L, gbml1_is_yellow(g));
    g1l_xm_clear(c.xmask);
    if (fresh) maplist_reset();
    jumped = maplist_open(&k_g1l_ops, &c);   /* true = START took a row's jump: c.aim is the cell */
    g1l_close_commit(&c);                   /* the visit's switches commit before the view opens */
  }
  gb12_arena_tail_release();
  if (jumped && aim && c.aim.set) { *aim = c.aim; return true; }
  return false;
}

/* P472-PN1: a touched-mask key (the mask's own bit number) back to its region and flag. */
bool gbmaplist1_key_decode(uint16_t key, uint8_t* fs, uint16_t* flag) {
  if (!fs || !flag || key >= G1L_XMASK_BYTES * 8u) return false;
  unsigned r = G1L_NFS - 1u;
  while (r > 0 && key < k_fs_base[r]) r--;
  *fs = (uint8_t)r; *flag = (uint16_t)(key - k_fs_base[r]);
  return true;
}

/* P472-PN1: the same lists as the see-through panel over the map view. `mem` (memlen bytes, 4-aligned) is the part of the view's
 * arena tail the view lends while the panel is up; `g` and `x` are the view's own open ROM and located tables; `host` reaches the
 * hooks' state. The first scan draws its progress line in Mode 3 between env->leave and env->back. The flips go through g1l_flip
 * (can_edit AND the write-site gate app_can_edit()). The save is NOT finished here (the view commits once, at its close, like its
 * own marker flips): keys[0..*nkeys) are the visit's net-changed mask keys (up to cap; gbmaplist1_key_decode splits one); more than
 * cap = committed here at once and *nkeys is -1. Returns MLP_*. */
int gbmaplist1_panel(GbSession* s, bool can_edit, const RomGbMap1* g, const RomGbMap1X* x, uint8_t cur_map, bool fresh,
                     uint8_t* mem, uint32_t memlen, void* host, const MlPanelEnv* env,
                     uint16_t* keys, int cap, int* nkeys, bool* warned) {
  if (nkeys) *nkeys = 0;
  if (!s || !warned || s->gen != GB_GEN1 || !g || !g->ok || !x || !x->ok || !mem || !env || !keys || !nkeys) return MLP_FAIL;
  G1l c;
  memset(&c, 0, sizeof c);
  memlen &= ~3u;
  if (memlen <= G1L_XMASK_BYTES + GBML1_REL_BYTES) return MLP_FAIL;
  c.s = s; c.g = g; c.x = x; c.can_edit = can_edit && app_can_edit();
  c.cur_map = cur_map; c.host = host; c.warned = *warned;   /* the CAUTION shows once per visit, shared with the view's own marker flips */
  c.xmask = mem + memlen - G1L_XMASK_BYTES;
  const uint32_t relo = (memlen - G1L_XMASK_BYTES - GBML1_REL_BYTES) & ~3u;   /* B548-C: see gbmaplist1_run */
  c.rel = (G1lRel*)(void*)(mem + relo);
  if (!gbml1_layout(&c.L, mem, relo)) return MLP_FAIL;
  gbml1_set_game(&c.L, gbml1_is_yellow(g));
  g1l_xm_clear(c.xmask);
  if (fresh) maplist_reset();
  if (c.L.nrows == 0) {                                    /* the first scan: its progress line is Mode 3 (as Gen 3's first open) */
    env->leave(&c);
    bool ok = g1l_prepare(&c);
    env->back(&c);
    if (!ok) return MLP_FAIL;
  }
  int r = maplist_panel(&k_g1l_ops, &c, env);
  *warned = c.warned;
  if (g1l_xm_any(c.xmask)) {
    int n = 0;
    for (unsigned k = 0; k < G1L_XMASK_BYTES * 8u; k++)
      if (c.xmask[k >> 3] & (1u << (k & 7u))) { if (n < cap) keys[n] = (uint16_t)k; n++; }
    if (n <= cap) *nkeys = n;
    else { g1l_close_commit(&c); *nkeys = -1; }
  }
  return r;
}

/* P472-M2-A: Gen-1 whole-game map lists (see gb_maplist1.h). Pure C. */
#include <string.h>

#include "gb_maplist1.h"
#include "gb_bag.h"   /* gbb_is_g1_key_item (B514-G2) */

#define GBML1_CLASS_SHIFT 2u
#define GBML1_TOGGLES_MAX 32u    /* toggle entries of one map: the object list holds 16 */
#define GBML1_HIDDEN_MAX  24u    /* hidden events of one map: the real maximum is 12 coins + 5 items */

_Static_assert(GBML1_FS_BADGE == GBREL1_BADGE && GBML1_FS_GYM == GBREL1_GYM && GBML1_FS_EVENT == GBREL1_EV && GBML1_FS_TOGGLE == GBREL1_TOG,
               "the region numbers match the related-flags walk (rom_gbmap.h)");
_Static_assert(sizeof(MlRow) == 10, "MlRow is 10 bytes");
_Static_assert(sizeof(MlMap) == 3, "MlMap is 3 bytes");
_Static_assert(GBML1_MIN_ROWS * 4u >= GBML1_TALLY, "the tally fits the two index arrays");
_Static_assert(GBML1_MAX_MAPS * 4u <= GBML1_MIN_ROWS * 2u, "the header-offset table fits the lrows array");

int gbml1_state_read(uint16_t flag, uint8_t byte) {
  const uint8_t want = (uint8_t)(flag >> 8);
  if (want == 0u) return -1;                 /* add_row never makes such a row; refuse rather than call 0 "beaten" */
  if (byte == want) return 1;
  return byte == 0u ? 0 : -1;
}

bool gbml1_layout(GbMl1* L, uint8_t* buf, uint32_t cap) {
  if (!L || !buf) return false;
  memset(L, 0, sizeof *L);
  uintptr_t a = (uintptr_t)buf;
  if (a & 3u) return false;
  uint32_t fixed = ((GBML1_MAX_MAPS * 3u + 3u) & ~3u) + ML_MASK_BYTES;
  if (cap < fixed + GBML1_MIN_ROWS * 14u) return false;
  uint32_t rowcap = (cap - fixed) / 14u;          /* 10 B row + two u16 index entries */
  if (rowcap > 0xFFFFu) rowcap = 0xFFFFu;
  uint32_t off = 0;
  L->rows = (MlRow*)(void*)(buf + off);            off += rowcap * (uint32_t)sizeof(MlRow);
  off = (off + 3u) & ~3u;
  L->maps = (MlMap*)(void*)(buf + off);            off += (GBML1_MAX_MAPS * 3u + 3u) & ~3u;
  L->lrows = (uint16_t*)(void*)(buf + off);        off += rowcap * 2u;
  L->idx = (uint16_t*)(void*)(buf + off);          off += rowcap * 2u;
  off = (off + 3u) & ~3u;
  L->mask = buf + off;                             off += ML_MASK_BYTES;
  L->rowcap = (uint16_t)rowcap;
  L->mapcap = (uint16_t)GBML1_MAX_MAPS;
  L->laid = 1;
  if (off > cap) { memset(L, 0, sizeof *L); return false; }
  memset(L->mask, 0, ML_MASK_BYTES);
  return true;
}

static uint32_t region_bits(unsigned fs) {
  switch (fs) {
    case GBML1_FS_EVENT: return GBML1_TALLY_EVENT;
    case GBML1_FS_TOGGLE: return GBML1_TALLY_TOGGLE;
    case GBML1_FS_HIDDEN_ITEM: return ROM_GBMAP1_HIDDEN_ITEMS_MAX;
    case GBML1_FS_HIDDEN_COIN: return ROM_GBMAP1_HIDDEN_COINS_MAX;
    default: return 0;
  }
}

static bool add_row(GbMl1* L, uint16_t map, int list, unsigned fs, uint16_t flag, uint16_t id, uint8_t idx, uint8_t group, unsigned cls) {
  if (fs == GBML1_FS_STATE ? ((flag & 0xFFu) >= 200u || (flag >> 8) == 0u)
      : (fs != GBML1_FS_UNKNOWN && flag >= region_bits(fs))) { L->flag_oob++; return true; }   /* outside its region: dropped */
  if (L->nrows >= L->rowcap) return false;
  MlRow* r = &L->rows[L->nrows++];
  memset(r, 0, sizeof *r);
  r->map = map; r->flag = flag; r->id = id; r->idx = idx; r->spare = group;
  r->pack = (uint8_t)((uint32_t)list | ((uint32_t)cls << GBML1_CLASS_SHIFT) | ((uint32_t)fs << GBML1_FS_SHIFT));
  return true;
}

bool gbml1_is_yellow(const RomGbMap1* g) { return g && g->ok && g->num_maps == 249u; }

void gbml1_set_game(GbMl1* L, bool yellow) {
  if (L) L->gtab = (uint8_t)((yellow ? OG_T_YELLOW : OG_T_RB) + 1);
}

/* The People group of object sprite id `sprite` (OG_PEOPLE until gbml1_set_game picked a table). */
static uint8_t people_group(const GbMl1* L, uint8_t sprite) {
  return L->gtab ? (uint8_t)og_group((int)L->gtab - 1, sprite, false) : (uint8_t)OG_PEOPLE;
}

/* The toggle entry of object `i` (0-based; the toggle table counts from 1, sprite slot 0 is the player). */
static bool toggle_of(const GbMap1Toggle* t, uint8_t nt, uint8_t i, uint8_t* id) {
  for (uint8_t k = 0; k < nt; k++) if (t[k].obj == (uint8_t)(i + 1u)) { *id = t[k].toggle_id; return true; }
  return false;
}

/* B533-A: the whole-game vote for the item-ball sprite. 0 = no ball seen yet, 0xFF = two sprites disagree (no People row is a ball then). */
static void vote_ball(uint8_t* ball, uint8_t sprite) {
  if (*ball == 0u) *ball = sprite;
  else if (*ball != sprite) *ball = 0xFFu;
}

/* B533-A: a People row that shows the ball sprite is an object on the ground (OBJECT class), as Gen 3 marks it. */
static void classify_balls(GbMl1* L, uint8_t ball) {
  if (ball == 0u || ball == 0xFFu) return;
  for (uint16_t i = 0; i < L->nrows; i++) {
    MlRow* r = &L->rows[i];
    if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || r->id != (uint16_t)(0x100u | ball)) continue;
    r->pack = (uint8_t)((r->pack & ~(7u << GBML1_CLASS_SHIFT)) | ((uint32_t)ML_C_OBJECT << GBML1_CLASS_SHIFT));
  }
}

/* One map into rows. false = the rows overflowed. */
static bool scan_map(const RomGbMap1* g, const RomGbMap1X* x, GbMl1* L, uint16_t mi, uint8_t map_id,
                     const GbMap1Header* hdr, const GbMap1Objects* ob, uint8_t* ball) {
  GbMap1Toggle tg[GBML1_TOGGLES_MAX]; uint8_t nt = 0;
  GbMap1Hidden hd[GBML1_HIDDEN_MAX]; uint8_t nh = 0;
  (void)g;
  if (!rgm1x_toggles(x, map_id, tg, GBML1_TOGGLES_MAX, &nt)) nt = 0;
  for (uint8_t i = 0; i < ob->nobjs; i++) {
    uint8_t tid = 0;
    bool has = toggle_of(tg, nt, i, &tid);
    if (ob->obj[i].kind == GBMAP1_OBJ_ITEM && ob->obj[i].raw[6] != 0) {   /* item 0 = Daisy, the Town Map: people */
      vote_ball(ball, ob->obj[i].raw[0]);
      if (has && !add_row(L, mi, ML_LIST_ITEMS, GBML1_FS_TOGGLE, tid, ob->obj[i].raw[6], i, 0, ML_C_PLAIN)) return false;
      continue;
    }
    if (ob->obj[i].kind == GBMAP1_OBJ_TRAINER) {
      uint16_t f;
      uint16_t id = (uint16_t)(((uint16_t)ob->obj[i].raw[6] << 8) | ob->obj[i].raw[7]);
      uint8_t tx = (uint8_t)(ob->obj[i].raw[5] & 0x3Fu), story = 0;
      bool ok = rgm1x_trainer_flag(x, hdr, tx, &f);
      bool sc = !ok && rgm1x_script_trainer(x, hdr, tx, &f, &story, NULL);   /* B533-A: a gym leader's own flag + class */
      unsigned fs = GBML1_FS_EVENT;
      if (!ok && !sc) {                                        /* B548-B: a map-script trainer (rules G / S / T) */
        GbMs1 ms;
        if (rgm1x_mapscript_trainer(x, hdr, i, tx, &L->ms, &ms)) {
          sc = true; story = 1u; f = ms.flag;
          fs = ms.kind == GBMS1_S ? GBML1_FS_STATE : ms.kind == GBMS1_T ? GBML1_FS_TOGGLE : GBML1_FS_EVENT;
        }
      }
      ok = ok || sc;
      if (!add_row(L, mi, ML_LIST_TRAINERS, ok ? fs : GBML1_FS_UNKNOWN, ok ? f : 0, id, i, 0,
                   sc && story ? ML_C_STORY : ML_C_PLAIN)) return false;
    }
    if (has && !add_row(L, mi, ML_LIST_PEOPLE, GBML1_FS_TOGGLE, tid, (uint16_t)(0x100u | ob->obj[i].raw[0]), i, people_group(L, ob->obj[i].raw[0]), ML_C_PLAIN)) return false;   /* people, and a trainer's own hide flag */
  }
  if (rgm1x_hidden(x, map_id, hd, GBML1_HIDDEN_MAX, &nh)) {
    for (uint8_t k = 0; k < nh; k++)
      if (!add_row(L, mi, ML_LIST_HIDDEN, hd[k].region, hd[k].bit, hd[k].item, hd[k].idx, 0, ML_C_PLAIN)) return false;
  }
  return true;
}

/* shared = other rows carrying the same flag of the same region. The tally borrows lrows+idx (adjacent, >= GBML1_TALLY B). */
static void tally_shared(GbMl1* L) {
  uint8_t* cnt = (uint8_t*)(void*)L->lrows;
  const uint32_t base[4] = { 0, GBML1_TALLY_EVENT, GBML1_TALLY_EVENT + GBML1_TALLY_TOGGLE,
                             GBML1_TALLY_EVENT + GBML1_TALLY_TOGGLE + ROM_GBMAP1_HIDDEN_ITEMS_MAX };
  memset(cnt, 0, GBML1_TALLY);
  for (uint16_t i = 0; i < L->nrows; i++) {
    unsigned fs = ML_ROW_FS(&L->rows[i]);
    if (fs > 3u) continue;
    uint8_t* c = &cnt[base[fs] + L->rows[i].flag];
    if (*c < 255u) (*c)++;
  }
  for (uint16_t i = 0; i < L->nrows; i++) {
    unsigned fs = ML_ROW_FS(&L->rows[i]);
    L->rows[i].shared = (fs > 3u) ? 0u : (uint8_t)(cnt[base[fs] + L->rows[i].flag] - 1u);
  }
  memset(cnt, 0, GBML1_TALLY);
}

int gbml1_scan(const RomGbMap1* g, const RomGbMap1X* x, GbMl1* L, void (*progress)(int done, int total, void* ctx), void* pctx) {
  if (!g || !x || !L || !L->rows || !L->laid || !g->ok || !x->ok) return -1;
  L->nrows = 0; L->nmaps = 0; L->flag_oob = 0;
  uint32_t nm = g->num_maps > GBML1_MAX_MAPS ? GBML1_MAX_MAPS : g->num_maps;
  uint8_t ball = 0;                                         /* B533-A: the ball-sprite vote */
  uint32_t* hoff = (uint32_t*)(void*)L->lrows;              /* header offset per id; 0 = unreadable (borrowed, rewritten by the tally) */
  memset(&L->ms, 0, sizeof L->ms);
  {   /* B548-B: locate the map-script rules' facts once (the lrows scratch past the header-offset table is idle here) */
    GbGive1 gv;
    uint8_t* scr = (uint8_t*)(void*)L->lrows + GBML1_MAX_MAPS * sizeof(uint32_t);
    _Static_assert(GBML1_MIN_ROWS * 2u >= GBML1_MAX_MAPS * 4u + 64u, "the locator scratch fits behind the header offsets");
    if (rgm1x_give_locate(x, scr, 64u, &gv)) (void)rgm1x_ms_locate(x, scr, &gv, &L->ms);
  }
  for (uint32_t id = 0; id < nm; id++) {
    GbMap1Header h;
    hoff[id] = rgm1_header(g, (uint8_t)id, &h) ? h.hdr_off : 0u;
  }
  for (uint32_t id = 0; id < nm; id++) {
    GbMap1Header hdr; GbMap1Objects ob;
    bool real = hoff[id] != 0u;
    for (uint32_t j = 0; j < id && real; j++) if (hoff[j] == hoff[id]) real = false;   /* a later id on an earlier id's header is an unused alias (the warps name the first) */
    if (real && rgm1_header(g, (uint8_t)id, &hdr) && rgm1_objects(g, &hdr, &ob)) {
      uint16_t mi = L->nmaps++;
      L->maps[mi].group = 0; L->maps[mi].num = (uint8_t)id; L->maps[mi].section = 0;
      if (!scan_map(g, x, L, mi, (uint8_t)id, &hdr, &ob, &ball)) return -1;
    }
    if (progress) progress((int)id + 1, (int)nm, pctx);
  }
  classify_balls(L, ball);
  tally_shared(L);
  return (int)L->nrows;
}

int gbml1_count(const GbMl1* L, int list) {
  int n = 0;
  if (!L || !L->rows) return 0;
  for (uint16_t i = 0; i < L->nrows; i++) if (ML_ROW_LIST(&L->rows[i]) == list) n++;
  return n;
}

int gbml1_count_unknown(const GbMl1* L, int list) {
  int n = 0;
  if (!L || !L->rows) return 0;
  for (uint16_t i = 0; i < L->nrows; i++)
    if (ML_ROW_LIST(&L->rows[i]) == list && ML_ROW_FS(&L->rows[i]) == GBML1_FS_UNKNOWN) n++;
  return n;
}

int gbml1_count_kind(const GbMl1* L, int list, int kind) {
  int n = 0;
  if (!L || !L->rows) return 0;
  for (uint16_t i = 0; i < L->nrows; i++) {
    if (ML_ROW_LIST(&L->rows[i]) != list) continue;
    if (kind == 0 || (list == ML_LIST_PEOPLE && GBML1_ROW_GROUP(&L->rows[i]) == kind - 1)) n++;
  }
  return n;
}

/* B514-G2: the switch kind of a clean walk. A mon -> GIFT_MON; an HM, a key item or a walk that ran object-toggle predefs (a re-give
 * would leave the giver's objects as they are) -> NO_GIFT; any other item (TMs, plain items) -> GIFT_ONCE. */
int gbml1_gift_class(const GbGift1* gf) {
  if (!gf) return ML_SW_NO_GIFT;
  if (gf->toggles != 0u) return ML_SW_NO_GIFT;
  if (gf->kind == GBGIFT1_MON) return gf->item != 0u ? ML_SW_GIFT_MON : ML_SW_NO_GIFT;
  if (gf->kind != GBGIFT1_ITEM || gf->item == 0u) return ML_SW_NO_GIFT;
  if (gbb_is_g1_key_item(gf->item)) return ML_SW_NO_GIFT;   /* HM01..HM05 (0xC4..0xC8) are key items there */
  return ML_SW_GIFT_ONCE;
}

/* The clean one-time gift of object i (text id from the object, the located give routines of L), or false. */
static bool gift_walk(const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L, const GbMap1Header* hdr, uint8_t i, GbGift1* gf) {
  uint8_t tid;
  if (L->give.item == 0xFFFFu && L->give.mon == 0xFFFFu) return false;
  if (!rgm1_object_text(g, hdr, i, &tid)) return false;
  return rgm1x_gift(x, hdr, tid, &L->give, gf) && gf->flag < ROM_GBMAP1_EVENT_BITS;
}

int gbml1_row_kind(const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L, const MlRow* r) {
  GbMap1Header hdr;
  GbGift1 gf;
  if (!g || !x || !L || !r || !L->maps || ML_ROW_CLASS(r) != ML_C_GIFT || r->map >= L->nmaps) return ML_SW_NO_GIFT;
  if (!g->ok || !x->ok || !rgm1_header(g, L->maps[r->map].num, &hdr)) return ML_SW_NO_GIFT;
  if (!gift_walk(g, x, L, &hdr, (uint8_t)r->idx, &gf) || gf.flag != r->flag) return ML_SW_NO_GIFT;
  return gbml1_gift_class(&gf);
}

/* B548-C: does row q have the same map, the TRAINERS list and the event region? (the shared-sweep and the trainer-count scans) */
static bool rel_same_map_trainer(const MlRow* q, const MlRow* r) {
  return q->map == r->map && ML_ROW_LIST(q) == ML_LIST_TRAINERS && ML_ROW_FS(q) == GBML1_FS_EVENT;
}

/* The shared sweep: a bit the confirming instruction itself writes that is the flag of another STORY trainer row of this map
 * (the Cinnabar quiz: Blaine's OR store sets quiz 0-5). */
static bool rel_shared_story(const GbMl1* L, const MlRow* r, const GbRel1Info* info) {
  for (uint16_t i = 0; i < L->nrows; i++) {
    const MlRow* q = &L->rows[i];
    if (q == r || !rel_same_map_trainer(q, r) || ML_ROW_CLASS(q) != ML_C_STORY) continue;
    for (uint8_t k = 0; k < info->nshare; k++) if (info->share[k] == q->flag) return true;
  }
  return false;
}

static bool rel_is_trainer_flag(const GbMl1* L, const MlRow* r, uint16_t flag) {
  for (uint16_t i = 0; i < L->nrows; i++)
    if (rel_same_map_trainer(&L->rows[i], r) && L->rows[i].flag == flag) return true;
  return false;
}

/* B548-D: the totals of one entry list. Toggles count by polarity first (a hide is on = 1, a show on = 0) and are never badge/gym/trainer/other/res. */
static void rel_sum(const GbMl1* L, const MlRow* r, const GbRel1* out, uint8_t n, GbRel1Sum* sum) {
  for (uint8_t i = 0; i < n; i++) {
    if (out[i].fs == GBREL1_TOG) { if (out[i].on) sum->tog_on++; else sum->tog_off++; }
    else if (out[i].on == 0u) sum->res++;
    else if (out[i].fs == GBREL1_BADGE) sum->badge++;
    else if (out[i].fs == GBREL1_GYM) sum->gym++;
    else if (rel_is_trainer_flag(L, r, out[i].bit)) sum->trainers++;
    else sum->other++;
  }
  sum->n = n;
}

/* B548-D: a map-script story trainer (rule G or S): the objects its win hides / shows. The row's flag must be the walk's own. */
static bool row_ms_related(const RomGbMap1X* x, const GbMl1* L, const GbMap1Header* hdr, const MlRow* r, uint8_t tid, GbRel1* out, uint8_t cap, GbRel1Sum* sum) {
  GbMs1 ms;
  uint8_t n = 0;
  if (!rgm1x_mapscript_trainer(x, hdr, (uint8_t)r->idx, tid, &L->ms, &ms) || ms.kind == GBMS1_T || ms.flag != r->flag) return true;
  if ((ms.kind == GBMS1_S) != (ML_ROW_FS(r) == GBML1_FS_STATE)) return true;
  if (!rgm1x_ms_related(x, hdr, (uint8_t)r->idx, tid, &L->ms, out, cap, &n)) return false;
  rel_sum(L, r, out, n, sum);
  return true;
}

bool gbml1_row_related(const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L, const MlRow* r, uint8_t* buf, GbRel1* out, uint8_t cap, GbRel1Sum* sum) {
  GbMap1Header hdr;
  GbRel1Info info;
  uint16_t f, at;
  uint8_t tid, story, n = 0;
  if (!g || !x || !L || !L->maps || !L->rows || !r || !buf || !out || !sum) return false;
  memset(sum, 0, sizeof *sum);
  if (ML_ROW_LIST(r) != ML_LIST_TRAINERS || ML_ROW_CLASS(r) != ML_C_STORY || r->map >= L->nmaps) return true;
  if (ML_ROW_FS(r) != GBML1_FS_EVENT && ML_ROW_FS(r) != GBML1_FS_STATE) return true;
  if (!g->ok || !x->ok || !rgm1_header(g, L->maps[r->map].num, &hdr)) return true;
  if (!rgm1_object_text(g, &hdr, (uint8_t)r->idx, &tid)) return true;
  if (!rgm1x_script_trainer(x, &hdr, tid, &f, &story, &at)) return row_ms_related(x, L, &hdr, r, tid, out, cap, sum);
  if (ML_ROW_FS(r) != GBML1_FS_EVENT || f != r->flag) return true;
  if (!rgm1x_related(x, &hdr, &L->ms, at, r->flag, buf, out, cap, &n, &info)) return false;
  if (rel_shared_story(L, r, &info)) return true;
  rel_sum(L, r, out, n, sum);
  sum->gift = info.gift; sum->item = info.item;
  return true;
}

/* B548f2-F2: the totals again over the entries the caller kept (gbrel1_keep). gift / item stay as the walk saw them. */
void gbml1_rel_resum(const GbMl1* L, const MlRow* r, const GbRel1* e, uint8_t n, GbRel1Sum* sum) {
  if (!L || !r || !e || !sum) return;
  const uint8_t gift = sum->gift, item = sum->item;
  memset(sum, 0, sizeof *sum);
  rel_sum(L, r, e, n, sum);
  sum->gift = gift; sum->item = item;
}

bool gbml1_row_battled(const GbMl1* L, const MlRow* r) {
  if (!L || !L->maps || !r || r->map >= L->nmaps) return false;
  return ML_ROW_LIST(r) == ML_LIST_TRAINERS && ML_ROW_FS(r) == GBML1_FS_EVENT && r->flag == 35u && L->maps[r->map].num == 40u;
}

int gbml1_map_extras(const RomGbMap1* g, const RomGbMap1X* x, GbMl1* L, int map_index, int* more) {
  if (more) *more = 0;
  if (!g || !x || !L || !L->rows || !L->laid || !g->ok || !x->ok || map_index < 0 || map_index >= (int)L->nmaps) return 0;
  GbMap1Header hdr;
  uint8_t map_id = L->maps[map_index].num;
  if (L->give.item == 0u) {   /* B514-G1: locate the give routines once per visit; lrows is idle scratch here (see below) */
    _Static_assert(GBML1_MIN_ROWS * 2u >= 64u, "the locator chunk fits lrows");
    if (!rgm1x_give_locate(x, (uint8_t*)(void*)L->lrows, GBML1_MIN_ROWS * 2u, &L->give)) { L->give.item = 0xFFFFu; L->give.mon = 0xFFFFu; L->give.predef = 0xFFFFu; L->give.toggles = 0u; }
  }
  /* B514-G1: the object block and the toggle array live in the borrowed lrows scratch, not in this frame. Safe: the only
   * caller is g1l_prepare, run from ml_begin (pdna_maplist.c ops->prepare) before any open_list, so lrows/idx hold
   * nothing live (gbml1_layout sizes them >= GBML1_MIN_ROWS * 4 B whatever rowcap a caller lowers: L->laid). */
  _Static_assert(sizeof(GbMap1Objects) + GBML1_TOGGLES_MAX * sizeof(GbMap1Toggle) <= GBML1_MIN_ROWS * 4u, "extras scratch fits lrows+idx");
  GbMap1Objects* ob = (GbMap1Objects*)(void*)L->lrows;
  GbMap1Toggle* tg = (GbMap1Toggle*)(void*)((uint8_t*)(void*)L->lrows + sizeof(GbMap1Objects));
  if (!rgm1_header(g, map_id, &hdr) || !rgm1_objects(g, &hdr, ob)) return 0;
  uint8_t nt = 0;
  if (!rgm1x_toggles(x, map_id, tg, GBML1_TOGGLES_MAX, &nt)) nt = 0;
  int room = (int)L->rowcap - (int)L->nrows;
  if (room > ML_EXTRAS_MAX) room = ML_EXTRAS_MAX;
  int n = 0, left = 0;
  for (uint8_t i = 0; i < ob->nobjs; i++) {
    uint8_t tid;
    if (toggle_of(tg, nt, i, &tid)) continue;                                         /* a toggle: a scanned People (or item) row */
    if (ob->obj[i].kind == GBMAP1_OBJ_TRAINER) continue;
    if (ob->obj[i].kind == GBMAP1_OBJ_ITEM && ob->obj[i].raw[6] != 0) continue;          /* a real item ball (item 0 = a person) */
    if (n >= room) { left++; continue; }
    GbGift1 gf;
    bool gift = gift_walk(g, x, L, &hdr, i, &gf);                                     /* B514-G2: a clean one-time giver */
    MlRow* r = &L->rows[L->nrows + n++];
    memset(r, 0, sizeof *r);
    r->map = (uint16_t)map_index; r->flag = gift ? gf.flag : 0u; r->idx = i; r->spare = people_group(L, ob->obj[i].raw[0]);
    r->id = (uint16_t)(0x100u | ob->obj[i].raw[0]);       /* B513-N: bit 8 = the sprite is known (the person's role name) */
    if (gift) {   /* the GIFT class + the event region: the flag is the giver's own EVENT_GOT_* bit */
      r->pack = (uint8_t)((uint32_t)ML_LIST_PEOPLE | ((uint32_t)ML_C_GIFT << GBML1_CLASS_SHIFT) | ((uint32_t)GBML1_FS_EVENT << GBML1_FS_SHIFT));
      continue;
    }
    /* region UNKNOWN + the FIXED class: no reader or flip may touch flag 0 of any region */
    r->pack = (uint8_t)((uint32_t)ML_LIST_PEOPLE | ((uint32_t)ML_C_FIXED << GBML1_CLASS_SHIFT) | ((uint32_t)GBML1_FS_UNKNOWN << GBML1_FS_SHIFT));
  }
  if (more) *more = left;
  return n;
}

/* P472-M1 part B: Gen-2 whole-game map lists (see gb_maplist2.h). Pure C. */
#include <string.h>

#include "gb_maplist2.h"
#include "gb_bag.h"      /* B509-L5: gbb_pocket_of / gbb_tmhm_index_of (the gift class table) */

#define GBML2_MAX_GROUPS 64u
#define GBML2_MAX_PER_GROUP 200u

_Static_assert(GBML2_LIST_CAP * 4u >= GBML2_KEYS, "the shared tally fits lrows+idx");

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

bool gbml2_layout(GbMl2* L, uint8_t* buf, uint32_t cap) {
  if (!L || !buf) return false;
  memset(L, 0, sizeof *L);
  uintptr_t a = (uintptr_t)buf;
  if (a & 3u) return false;
  uint32_t fixed = ((GBML2_MAX_MAPS * 3u + 3u) & ~3u) + ML_MASK_BYTES + GBML2_LIST_CAP * 4u;
  if (cap < fixed + GBML2_MIN_ROWS * 10u) return false;
  uint32_t rowcap = (cap - fixed) / 10u;          /* B533 C1: 10 B per row; lrows+idx are a fixed GBML2_LIST_CAP each */
  if (rowcap > 0xFFFFu) rowcap = 0xFFFFu;
  uint32_t off = 0;
  L->rows = (MlRow*)(void*)(buf + off);            off += rowcap * (uint32_t)sizeof(MlRow);
  off = (off + 3u) & ~3u;
  L->maps = (MlMap*)(void*)(buf + off);            off += (GBML2_MAX_MAPS * 3u + 3u) & ~3u;
  L->lrows = (uint16_t*)(void*)(buf + off);        off += GBML2_LIST_CAP * 2u;
  L->idx = (uint16_t*)(void*)(buf + off);          off += GBML2_LIST_CAP * 2u;
  L->lcap = (uint16_t)GBML2_LIST_CAP;
  off = (off + 3u) & ~3u;
  L->mask = buf + off;                             off += ML_MASK_BYTES;
  L->rowcap = (uint16_t)rowcap;
  L->mapcap = (uint16_t)GBML2_MAX_MAPS;
  if (off > cap) { memset(L, 0, sizeof *L); return false; }
  memset(L->mask, 0, ML_MASK_BYTES);
  return true;
}

/* Maps in group `gi` (0-based): every group but the highest-addressed one ends where the next group's pointer begins
 * (9-byte records); the highest is counted by asking rgm2_map until it refuses. -1 = unreadable. */
static int group_maps(const RomGbMap2* g, const uint16_t* ptr, uint16_t n, uint16_t gi) {
  uint32_t gap = 0xFFFFFFFFu;
  for (uint16_t j = 0; j < n; j++)
    if (ptr[j] > ptr[gi] && (uint32_t)(ptr[j] - ptr[gi]) / 9u < gap) gap = (uint32_t)(ptr[j] - ptr[gi]) / 9u;
  if (gap != 0xFFFFFFFFu) return gap > GBML2_MAX_PER_GROUP ? (int)GBML2_MAX_PER_GROUP : (int)gap;
  GbMap2Map m;
  int c = 0;
  while (c < (int)GBML2_MAX_PER_GROUP && rgm2_map(g, (uint8_t)(gi + 1), (uint8_t)(c + 1), &m)) c++;
  return c;
}

static bool group_ptrs(const RomGbMap2* g, uint16_t* ptr, uint16_t* n) {
  uint8_t p2[2];
  uint16_t ng = g->n_groups > GBML2_MAX_GROUPS ? (uint16_t)GBML2_MAX_GROUPS : g->n_groups;
  if (!g->ok || !g->read || ng == 0) return false;
  for (uint16_t i = 0; i < ng; i++) {
    if (g->groups_off >= g->size || g->size - g->groups_off < (uint32_t)i * 2u + 2u) return false;
    if (!g->read(g->ctx, g->groups_off + (uint32_t)i * 2u, p2, 2)) return false;
    ptr[i] = rd16(p2);
  }
  *n = ng;
  return true;
}

int gbml2_map_total(const RomGbMap2* g) {
  uint16_t ptr[GBML2_MAX_GROUPS], n = 0;
  if (!g || !group_ptrs(g, ptr, &n)) return 0;
  int total = 0;
  for (uint16_t i = 0; i < n; i++) {
    int c = group_maps(g, ptr, n, i);
    if (c > 0) total += c;
  }
  return total;
}

static bool add_row_c(GbMl2* L, uint16_t map, int list, int cls, uint16_t flag, uint16_t id, uint8_t idx, uint8_t group) {
  if (flag >= (cls == ML_C_GIFT ? GBML2_KEYS : GBML2_FLAGS)) { L->flag_oob++; return true; }   /* the key is outside the save's regions: dropped */
  if (L->nrows >= L->rowcap) return false;
  MlRow* r = &L->rows[L->nrows++];
  memset(r, 0, sizeof *r);
  r->map = map; r->flag = flag; r->id = id; r->idx = idx; r->spare = group;
  r->pack = (uint8_t)((uint32_t)list | ((uint32_t)cls << 2));
  return true;
}

static bool add_row(GbMl2* L, uint16_t map, int list, uint16_t flag, uint16_t id, uint8_t idx, uint8_t group) {
  return add_row_c(L, map, list, ML_C_PLAIN, flag, id, idx, group);
}

void gbml2_set_game(GbMl2* L, bool crystal) {
  if (L) { L->gtab = (uint8_t)((crystal ? OG_T_CRYSTAL : OG_T_GS) + 1); L->crystal = crystal; }
}

/* The People group of object `i` (its sprite byte); one more 13-byte read, made only for the rows that become People.
 * B513-N: *pid = 0x100 | sprite (bit 8 = known) for the row's id, 0 when the sprite could not be read. */
static uint8_t people_group(const RomGbMap2* g, const GbMl2* L, const GbMap2Events* ev, uint8_t i, uint16_t* pid) {
  uint8_t b[ROM_GBMAP2_OBJ_LEN];
  *pid = 0;
  if (!L->gtab || !rgm2_object_event(g, ev, i, b)) return (uint8_t)OG_PEOPLE;
  *pid = (uint16_t)(0x100u | b[0]);
  return (uint8_t)og_group((int)L->gtab - 1, b[0], false);
}

/* B533-B: the whole-game vote for the item-ball sprite (the first byte of a ball object). 0 = none seen yet, 0xFF = two sprites disagree
 * (no People row is a ball then). One 13-byte read per ball object. */
static void vote_ball(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t* ball) {
  uint8_t b[ROM_GBMAP2_OBJ_LEN];
  if (!rgm2_object_event(g, ev, i, b)) return;
  if (*ball == 0u) *ball = b[0];
  else if (*ball != b[0]) *ball = 0xFFu;
}

/* B533-B: a People row that shows the ball sprite is an object on the ground (OBJECT class), as Gen 3 marks it. Only PLAIN rows move:
 * a GIFT row keeps its class. */
static void classify_balls(GbMl2* L, uint8_t ball) {
  if (ball == 0u || ball == 0xFFu) return;
  for (uint16_t i = 0; i < L->nrows; i++) {
    MlRow* r = &L->rows[i];
    if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || ML_ROW_CLASS(r) != ML_C_PLAIN || r->id != (uint16_t)(0x100u | ball)) continue;
    r->pack = (uint8_t)((r->pack & ~(7u << 2)) | ((uint32_t)ML_C_OBJECT << 2));
  }
}

/* One map's events into rows. false = the rows overflowed. */
static bool scan_map(const RomGbMap2* g, GbMl2* L, uint16_t mi, const GbMap2Events* ev, uint8_t* ball) {
  for (uint8_t i = 0; i < ev->n_objs; i++) {
    uint16_t flag, pid; uint8_t item, type, tg, ti, story;
    if (!rgm2_object_flag(g, ev, i, &flag, &type)) continue;
    const uint16_t own = flag;                             /* the object's own flag (the readers below clear *flag on a miss) */
    if (type == ROM_GBMAP2_TYPE_BALL) {
      vote_ball(g, ev, i, ball);
      if (rgm2_itemball(g, ev, i, &item, &flag) && !add_row(L, mi, ML_LIST_ITEMS, flag, item, i, 0)) return false;
    } else if (type == ROM_GBMAP2_TYPE_TRAINER) {
      if (rgm2_trainer(g, ev, i, &flag, &tg, &ti)) {
        if (!add_row(L, mi, ML_LIST_TRAINERS, flag, (uint16_t)(((uint16_t)tg << 8) | ti), i, 0)) return false;
        if (own != ROM_GBMAP2_NOFLAG) {
          const uint8_t pg = people_group(g, L, ev, i, &pid);
          if (!add_row(L, mi, ML_LIST_PEOPLE, own, pid, i, pg)) return false;
        }   /* the trainer's own hide flag, as Gen 3 lists it */
      } else if (own != ROM_GBMAP2_NOFLAG) {             /* a trainer-typed object with no header (home-bank script): a person */
        const uint8_t pg = people_group(g, L, ev, i, &pid);
        if (!add_row(L, mi, ML_LIST_PEOPLE, own, pid, i, pg)) return false;
      }
    } else if (own != ROM_GBMAP2_NOFLAG) {
      const uint8_t pg = people_group(g, L, ev, i, &pid);
      if (!add_row(L, mi, ML_LIST_PEOPLE, own, pid, i, pg)) return false;
    }
    /* B509-L2: a script whose first test is a daily flag also gets a GIFT row on that daily key -- with or without a hide flag of
     * its own (on Gold and Crystal all three such objects carry one: their People row stays, the daily row is a second row). */
    uint8_t bit, tree;
    if (type != ROM_GBMAP2_TYPE_BALL && type != ROM_GBMAP2_TYPE_TRAINER && rgm2_fruit_tree(g, ev, i, L->crystal, &tree)) {
      /* B514-F: a fruit tree is a GIFT row on its own key (FRUIT_BASE + N - 1); it is no daily gate, so the daily test is skipped. */
      const uint8_t pg = people_group(g, L, ev, i, &pid);
      if (!add_row_c(L, mi, ML_LIST_PEOPLE, ML_C_GIFT, (uint16_t)(GBML2_FRUIT_BASE + tree - 1u), pid, i, pg)) return false;
    } else if (L->eng.ok && type != ROM_GBMAP2_TYPE_BALL && type != ROM_GBMAP2_TYPE_TRAINER && rgm2_daily_gate(g, &L->eng, ev, i, L->crystal, &bit)) {
      const uint8_t pg = people_group(g, L, ev, i, &pid);
      if (!add_row_c(L, mi, ML_LIST_PEOPLE, ML_C_GIFT, (uint16_t)(GBML2_DAILY_BASE + bit), pid, i, pg)) return false;
    } else if (type != ROM_GBMAP2_TYPE_BALL && type != ROM_GBMAP2_TYPE_TRAINER && rgm2_script_trainer(g, ev, i, L->crystal, &flag, &tg, &ti, &story)) {
      /* B533-B: a script trainer (a gym leader, the Elite Four, a rival): a Trainers row on its beat flag, STORY when the script writes more
       * state. Its People row (if it has a hide flag) was added above, as Gen 3 lists it. */
      if (!add_row_c(L, mi, ML_LIST_TRAINERS, story ? ML_C_STORY : ML_C_PLAIN, flag, (uint16_t)(((uint16_t)tg << 8) | ti), i, 0)) return false;
    }
  }
  for (uint8_t i = 0; i < ev->n_bgs; i++) {
    uint16_t flag; uint8_t item;
    if (rgm2_hidden_item(g, ev, i, &item, &flag) && !add_row(L, mi, ML_LIST_HIDDEN, flag, item, i, 0)) return false;
  }
  return true;
}

/* B514-F: the tally needs one byte per key out of the two borrowed index arrays, and the visit mask one bit per key. */
_Static_assert(GBML2_MIN_ROWS * 4u >= GBML2_KEYS, "tally_shared: lrows+idx must hold GBML2_KEYS bytes");
_Static_assert(ML_MASK_BYTES * 8u >= GBML2_KEYS, "the visit mask must hold GBML2_KEYS bits");

/* shared = other rows carrying the same flag. The per-flag tally borrows the two index arrays (>= 2 KB for 512+ rows). */
static void tally_shared(GbMl2* L) {
  uint8_t* cnt = (uint8_t*)(void*)L->lrows;
  memset(cnt, 0, GBML2_KEYS);
  for (uint16_t i = 0; i < L->nrows; i++)
    if (cnt[L->rows[i].flag] < 255u) cnt[L->rows[i].flag]++;
  for (uint16_t i = 0; i < L->nrows; i++) L->rows[i].shared = (uint8_t)(cnt[L->rows[i].flag] - 1u);
  memset(cnt, 0, GBML2_KEYS);
}

int gbml2_scan(const RomGbMap2* g, GbMl2* L, void (*progress)(int done, int total, void* ctx), void* pctx) {
  uint16_t ptr[GBML2_MAX_GROUPS], ng = 0;
  if (!g || !L || !L->rows || L->rowcap < GBML2_MIN_ROWS || !group_ptrs(g, ptr, &ng)) return -1;
  L->nrows = 0; L->nmaps = 0; L->flag_oob = 0;
  uint8_t ball = 0;                                        /* B533-B: the ball-sprite vote */
  /* B509-L2: the engine-flag table, found once; B533 C1: the row area is the locator's scratch (rows are written only after it returns) */
  (void)rgm2_engine_open(g, (uint8_t*)(void*)L->rows, (uint32_t)L->rowcap * (uint32_t)sizeof(MlRow), &L->eng);
  int total = gbml2_map_total(g), done = 0;
  for (uint16_t gi = 0; gi < ng; gi++) {
    int cnt = group_maps(g, ptr, ng, gi);
    for (int n = 1; n <= cnt; n++) {
      GbMap2Events ev;
      if (L->nmaps >= L->mapcap) return -1;
      if (!rgm2_events(g, (uint8_t)(gi + 1), (uint8_t)n, &ev)) { done++; continue; }
      uint16_t mi = L->nmaps++;
      L->maps[mi].group = (uint8_t)(gi + 1); L->maps[mi].num = (uint8_t)n; L->maps[mi].section = 0;
      if (!scan_map(g, L, mi, &ev, &ball)) return -1;
      done++;
      if (progress) progress(done, total, pctx);
    }
  }
  for (int li = 0; li < ML_LISTS; li++) if (gbml2_count(L, li) > (int)GBML2_LIST_CAP - ML_EXTRAS_MAX) return -1;   /* B533 C1: fail closed */
  classify_balls(L, ball);
  tally_shared(L);
  return (int)L->nrows;
}

int gbml2_count(const GbMl2* L, int list) {
  int n = 0;
  if (!L || !L->rows) return 0;
  for (uint16_t i = 0; i < L->nrows; i++) if (ML_ROW_LIST(&L->rows[i]) == list) n++;
  return n;
}

int gbml2_count_kind(const GbMl2* L, int list, int kind) {
  int n = 0;
  if (!L || !L->rows) return 0;
  for (uint16_t i = 0; i < L->nrows; i++) {
    if (ML_ROW_LIST(&L->rows[i]) != list) continue;
    if (kind == 0 || (list == ML_LIST_PEOPLE && GBML2_ROW_GROUP(&L->rows[i]) == kind - 1)) n++;
  }
  return n;
}

/* B509-L5: what A does on a one-time gift row (the same class table as Gen 3's, with the Gen-2 key pocket and HMs). Pure: the walk
 * result in, a kind out. Refused (NO_GIFT, explain only): a path that writes anything but F, an item that cannot be resolved, a KEY-pocket
 * item (a second Bicycle or Rod has no use), an HM. A Pokemon or an egg is GIFT_MON (two confirms); every other item GIFT_ONCE. */
int gbml2_gift_class(const GbGift* gf, bool crystal) {
  if (!gf || !gf->kind || gf->dirty) return ML_SW_NO_GIFT;
  if (gf->kind != RGM2_GIFT_ITEM) return ML_SW_GIFT_MON;
  const GbGame game = crystal ? GBF_G_CRYSTAL : GBF_G_GS;
  const GbBagPocket pk = gbb_pocket_of(game, gf->item);
  if (!gf->item || pk == GBB_POCKET_COUNT || pk == GBB_POCKET_KEY) return ML_SW_NO_GIFT;
  if (pk == GBB_POCKET_TMHM && gbb_tmhm_index_of(game, gf->item) >= 50) return ML_SW_NO_GIFT;   /* HM01-07 */
  return ML_SW_GIFT_ONCE;
}

/* The kind of a ONE-TIME gift row (a GIFT row whose key is an event flag, not a daily key): the walk runs again from the object's script
 * and must still find the row's own flag; anything else is NO_GIFT. The flip calls this too, so a row can never be switched on a stale
 * answer. Daily keys answer GIFT_DAILY. */
int gbml2_row_kind(const RomGbMap2* g, const GbMl2* L, const MlRow* r) {
  if (!g || !L || !r || ML_ROW_CLASS(r) != ML_C_GIFT) return ML_SW_NO_GIFT;
  if (r->flag >= GBML2_FLAGS) return ML_SW_GIFT_DAILY;
  GbMap2Events ev; GbGift gf;
  if (r->map >= L->nmaps || !rgm2_events(g, L->maps[r->map].group, L->maps[r->map].num, &ev)) return ML_SW_NO_GIFT;
  if (!rgm2_gift_walk(g, &ev, (uint8_t)r->idx, L->crystal, &gf) || gf.flag != r->flag) return ML_SW_NO_GIFT;
  return gbml2_gift_class(&gf, L->crystal);
}

int gbml2_map_extras(const RomGbMap2* g, GbMl2* L, int map_index, int* more) {
  if (more) *more = 0;
  if (!g || !L || !L->rows || map_index < 0 || map_index >= (int)L->nmaps) return 0;
  GbMap2Events ev;
  if (!rgm2_events(g, L->maps[map_index].group, L->maps[map_index].num, &ev)) return 0;
  int room = (int)L->rowcap - (int)L->nrows;
  if (room > ML_EXTRAS_MAX) room = ML_EXTRAS_MAX;
  int n = 0, left = 0;
  for (uint8_t i = 0; i < ev.n_objs; i++) {
    uint16_t flag; uint8_t type, bit, tree;
    if (!rgm2_object_flag(g, &ev, i, &flag, &type)) continue;
    if (type == ROM_GBMAP2_TYPE_BALL || type == ROM_GBMAP2_TYPE_TRAINER) continue;
    if (rgm2_fruit_tree(g, &ev, i, L->crystal, &tree)) continue;   /* B514-F: a tree has its scanned GIFT row, never a FIXED/extras one */
    const bool hidable = flag != ROM_GBMAP2_NOFLAG;   /* a hide flag: a scanned People row already exists */
    if (!hidable && L->eng.ok && rgm2_daily_gate(g, &L->eng, &ev, i, L->crystal, &bit)) continue;   /* the whole-game GIFT row */
    /* B509-L5: a giver (checkevent F -> give -> setevent F) gets a one-time GIFT row keyed (object, F). A giver without a hide flag
     * gets it INSTEAD of the FIXED row; one with a hide flag keeps its scanned row and gains this second one. */
    GbGift gf;
    const bool gift = rgm2_gift_walk(g, &ev, i, L->crystal, &gf) && gf.flag < GBML2_FLAGS;
    if (hidable && !gift) continue;
    if (!gift) {   /* B533-B: a script trainer has its Trainers row; it loses only the FIXED row (a giver keeps its GIFT row) */
      uint16_t tf; uint8_t tg, ti, ts;
      if (rgm2_script_trainer(g, &ev, i, L->crystal, &tf, &tg, &ti, &ts)) continue;
    }
    if (n >= room) { left++; continue; }
    MlRow* r = &L->rows[L->nrows + n++];
    memset(r, 0, sizeof *r);
    r->map = (uint16_t)map_index; r->idx = i; r->spare = people_group(g, L, &ev, i, &r->id);
    r->flag = gift ? gf.flag : (uint16_t)ML_FIXED_FLAG;
    r->pack = (uint8_t)((uint32_t)ML_LIST_PEOPLE | ((uint32_t)(gift ? ML_C_GIFT : ML_C_FIXED) << 2));
  }
  if (more) *more = left;
  return n;
}

int gbml2_mask_export(const uint8_t* mask, uint16_t* out, int cap) {
  int n = 0;
  if (!mask) return 0;
  for (int f = 0; f < (int)GBML2_KEYS; f++)
    if (mask[f >> 3] & (1u << (f & 7))) { if (out && n < cap) out[n] = (uint16_t)f; n++; }
  return n;
}

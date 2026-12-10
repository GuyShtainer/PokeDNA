/* Host test for P472-M1 part B: the Gen-2 whole-game map lists (gb_maplist2) on the user's REAL Gold and Crystal
 * dumps, plus Gen 3's own ml_filter / ml_state_word / ml_sw_kind run unchanged on the rows. A missing ROM SKIPs.
 * Counts are pinned to the independent symbol-file oracle of host_romgbmap2_test.c (138 balls / 319 trainers /
 * 87 hidden / 250 people on Gold, 178 / 332 / 85 / 297 on Crystal; people +71 / +74 trainer own flags = 321 / 371).
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbmaplist2_test.c \
 *     source/gb_maplist2.c source/gb_mlkeys.c source/rom_gbmap2.c source/rom_gbmap.c source/rom_script.c \
 *     source/rom_map.c source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/data_tables.c \
 *     source/gen3_flags.c source/gen3_items.c source/gb_flags_rw.c source/gb_session.c source/gb_edit.c \
 *     source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/item_map_g2g3.c \
 *     source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gen3_to_gb.c source/gb_sidecar.c \
 *     source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c \
 *     source/gen3_daycare.c source/gb_fields.c source/gb_flags.c -o /tmp/hgbml2 && /tmp/hgbml2
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "gb_maplist2.h"
#include "gb_mlkeys.h"
#include "gb_flags_rw.h"
#include "gen2_save.h"

#define ROMS "/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms/gb"
#define ARENA 23712u   /* GB12_ARENA_TAIL_SLACK: the lists borrow the whole arena tail */

static int g_fail = 0, g_check = 0, g_ran = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct { uint8_t* buf; uint32_t len; } Mem;
static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Mem* m = (Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}
static Mem load_file(const char* path) {
  Mem m = { 0, 0 };
  FILE* f = fopen(path, "rb");
  if (!f) return m;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  m.buf = (uint8_t*)malloc((size_t)n);
  if (m.buf && fread(m.buf, 1, (size_t)n, f) == (size_t)n) m.len = (uint32_t)n; else { free(m.buf); m.buf = 0; }
  fclose(f);
  return m;
}

static int g_prog_calls, g_prog_last, g_prog_total;
static void prog(int done, int total, void* ctx) { (void)ctx; g_prog_calls++; g_prog_last = done; g_prog_total = total; }

static bool flag_env(void* ctx, uint16_t flag) { return ((const uint8_t*)ctx)[flag >> 3] >> (flag & 7) & 1; }

static void test_game(const char* rom_file, const char* name, int maps, int balls, int hidden, int trainers, int people, const int* grp, int want_daily, const int* dbits, int want_fixed) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] SKIP (corpus absent)\n", name); return; }
  g_ran = 1;
  static uint8_t scratch[4096];
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "open", 0); free(m.buf); return; }

  static uint8_t arena[ARENA + 64] __attribute__((aligned(4)));
  memset(arena, 0xA5, sizeof arena);
  GbMl2 L;
  chk(name, "layout", gbml2_layout(&L, arena, ARENA));
  const bool crystal = strcmp(name, "Crystal") == 0;
  gbml2_set_game(&L, crystal);
  chk(name, "map total", gbml2_map_total(&g) == maps);
  g_prog_calls = g_prog_last = g_prog_total = 0;
  int n = gbml2_scan(&g, &L, prog, 0);
  int used = (int)((uint8_t*)L.mask + ML_MASK_BYTES - arena);
  printf("  [%s] rows %d (items %d hidden %d trainers %d people %d)  maps %u  rowcap %u  arena used %d of %u B  min rows B %u\n", name, n,
         gbml2_count(&L, ML_LIST_ITEMS), gbml2_count(&L, ML_LIST_HIDDEN), gbml2_count(&L, ML_LIST_TRAINERS), gbml2_count(&L, ML_LIST_PEOPLE),
         L.nmaps, L.rowcap, used, ARENA, (unsigned)(n * 14));
  int ngift = 0;
  for (int i = 0; i < n; i++) if (ML_ROW_CLASS(&L.rows[i]) == ML_C_GIFT) ngift++;
  chk(name, "scan rows", n == balls + hidden + trainers + people + ngift && n == (int)L.nrows);
  chk(name, "DAILY (GIFT) row count pinned", ngift == want_daily);
  chk(name, "items == pin", gbml2_count(&L, ML_LIST_ITEMS) == balls);
  chk(name, "hidden == pin", gbml2_count(&L, ML_LIST_HIDDEN) == hidden);
  chk(name, "trainers == pin", gbml2_count(&L, ML_LIST_TRAINERS) == trainers);
  chk(name, "people == pin", gbml2_count(&L, ML_LIST_PEOPLE) == people + ngift);
  chk(name, "map table == total", (int)L.nmaps == maps);
  chk(name, "progress once per map, ends at total", g_prog_calls == maps && g_prog_last == maps && g_prog_total == maps);
  chk(name, "nothing flag-out-of-range", L.flag_oob == 0);
  chk(name, "arena guard untouched past the layout", memcmp(arena + used, "\xA5\xA5\xA5\xA5", 4) == 0 || used >= (int)ARENA);

  int bad_class = 0, bad_map = 0, bad_flag = 0, bad_shared = 0, shared_rows = 0;
  for (int i = 0; i < n; i++) {
    const MlRow* r = &L.rows[i];
    if (ML_ROW_CLASS(r) == ML_C_GIFT) { if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || r->flag < GBML2_DAILY_BASE || r->flag >= GBML2_KEYS) bad_class++; }
    else if (ML_ROW_CLASS(r) != ML_C_PLAIN) bad_class++;
    if (r->map >= L.nmaps) bad_map++;
    if (r->flag >= (ML_ROW_CLASS(r) == ML_C_GIFT ? GBML2_KEYS : GBML2_FLAGS)) bad_flag++;
    int same = 0;
    for (int j = 0; j < n; j++) if (L.rows[j].flag == r->flag) same++;
    if (r->shared != (same - 1 > 255 ? 255 : same - 1)) bad_shared++;
    if (r->shared) shared_rows++;
  }
  /* every PEOPLE row's flag is the object's OWN flag (rgm2_object_flag), not a trainer's defeat flag (FX2 D3) */
  int bad_people = 0, people_rows = 0;
  for (int i = 0; i < n; i++) {
    const MlRow* r = &L.rows[i];
    if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || ML_ROW_CLASS(r) == ML_C_GIFT) continue;
    people_rows++;
    GbMap2Events ev; uint16_t fl = 0; uint8_t ty = 0;
    const MlMap* mp = &L.maps[r->map];
    if (!rgm2_events(&g, mp->group, mp->num, &ev) || !rgm2_object_flag(&g, &ev, (uint8_t)r->idx, &fl, &ty) || fl != r->flag) bad_people++;
  }
  chk(name, "every PEOPLE row's flag == rgm2_object_flag of its object", bad_people == 0 && people_rows == people);
  /* B509: the People group rides in spare, from the object's own sprite byte through og_group (independent re-read), and the
   * other lists keep spare 0; count_kind adds up to the People list */
  int gc[OG_GROUPS] = { 0 }, bad_grp = 0, bad_spare0 = 0, boulders_trees = 0, boulders = 0;
  for (int i = 0; i < n; i++) {
    const MlRow* r = &L.rows[i];
    if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) { if (r->spare) bad_spare0++; continue; }
    GbMap2Events ev; uint8_t b[ROM_GBMAP2_OBJ_LEN];
    const MlMap* mp = &L.maps[r->map];
    int want = (rgm2_events(&g, mp->group, mp->num, &ev) && rgm2_object_event(&g, &ev, r->idx, b)) ? og_group(crystal ? OG_T_CRYSTAL : OG_T_GS, b[0], false) : -1;
    if (want != GBML2_ROW_GROUP(r)) bad_grp++;
    if (GBML2_ROW_GROUP(r) < OG_GROUPS) gc[GBML2_ROW_GROUP(r)]++;
    if (want >= 0 && b[0] == 0x5A) { boulders++; if (GBML2_ROW_GROUP(r) == OG_TREES) boulders_trees++; }   /* SPRITE_BOULDER 0x5a on Gold and Crystal */
  }
  printf("  [%s] people groups: people %d pokemon %d trees %d dolls %d other %d  (boulders %d)\n", name, gc[0], gc[1], gc[2], gc[3], gc[4], boulders);
  chk(name, "every People row's spare == og_group(its sprite)", bad_grp == 0);
  chk(name, "non-People rows keep spare 0", bad_spare0 == 0);
  chk(name, "a boulder object is in Trees, never People", boulders == boulders_trees);
  chk(name, "count_kind(0) == the list; the five groups add up", gbml2_count_kind(&L, ML_LIST_PEOPLE, 0) == people + ngift &&
      gbml2_count_kind(&L, ML_LIST_PEOPLE, 1) + gbml2_count_kind(&L, ML_LIST_PEOPLE, 2) + gbml2_count_kind(&L, ML_LIST_PEOPLE, 3) +
      gbml2_count_kind(&L, ML_LIST_PEOPLE, 4) + gbml2_count_kind(&L, ML_LIST_PEOPLE, 5) == people + ngift && gbml2_count_kind(&L, ML_LIST_ITEMS, 0) == balls);
  for (int k = 0; k < OG_GROUPS; k++) chk(name, "group count == pin", gc[k] == grp[k]);
  chk(name, "every row is PLAIN, or a People-list GIFT row on a daily key", bad_class == 0);
  { /* the daily rows: keys = 2048 + the bit the independent gate walk reports */
    int hit = 0, bits_ok = 0;
    for (int i = 0; i < n; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_CLASS(r) != ML_C_GIFT) continue;
      for (int k = 0; k < want_daily; k++) if (r->flag == GBML2_DAILY_BASE + dbits[k]) { bits_ok++; break; }
      hit++;
    }
    chk(name, "every daily key is one of the pinned bits", hit == want_daily && bits_ok == want_daily);
    GbEngineFlags e; static uint8_t sc[2048];
    chk(name, "engine locator ok in the scan", L.eng.ok && rgm2_engine_open(&g, sc, sizeof sc, &e) && e.daily_addr == L.eng.daily_addr);
  }
  chk(name, "every row's map is in the table", bad_map == 0);
  chk(name, "every flag inside the save's region", bad_flag == 0);
  chk(name, "shared == other rows with the same flag (brute force)", bad_shared == 0);
  printf("  [%s] rows that share a flag: %d\n", name, shared_rows);
  /* Route 29 (group 24, map 3): its Potion ball carries EVENT_ROUTE_29_POTION = bit 1709, the index
   * the retail gate's mlflip case flips (pinned from constants/event_flags.asm, const_next aware). */
  int r29 = 0;
  for (int i = 0; i < n; i++)
    if (L.maps[L.rows[i].map].group == 24 && L.maps[L.rows[i].map].num == 3 &&
        ML_ROW_LIST(&L.rows[i]) == ML_LIST_ITEMS && L.rows[i].flag == 1709) r29++;
  chk(name, "Route 29 has an item ball on flag 1709 (EVENT_ROUTE_29_POTION)", r29 == 1);
  int ordered = 1;
  for (int i = 1; i < (int)L.nmaps; i++)
    if (L.maps[i].group < L.maps[i - 1].group || (L.maps[i].group == L.maps[i - 1].group && L.maps[i].num <= L.maps[i - 1].num)) ordered = 0;
  chk(name, "map table ascending by group, number", ordered && L.maps[0].group == 1 && L.maps[0].num == 1);

  /* Gen 3's filter, state word and switch kind run unchanged on these rows */
  uint8_t flags[256]; memset(flags, 0, sizeof flags);
  const MlRow* ball = 0;
  for (int i = 0; i < n && !ball; i++) if (ML_ROW_LIST(&L.rows[i]) == ML_LIST_ITEMS) ball = &L.rows[i];
  chk(name, "a ball row", ball != 0);
  if (ball) flags[ball->flag >> 3] |= (uint8_t)(1u << (ball->flag & 7));
  MlFilter all = { 0, 0, 0, 0, 0 }, done = { ML_SHOW_DONE, 0, 0, 0, 0 }, open = { ML_SHOW_OPEN, 0, 0, 0, 0 };
  MlFilterEnv env = { flag_env, flags };
  int na = ml_filter(L.rows, n, ML_LIST_ITEMS, &all, -1, &env, L.lrows, L.rowcap);
  int nd = ml_filter(L.rows, n, ML_LIST_ITEMS, &done, -1, &env, L.lrows, L.rowcap);
  int no = ml_filter(L.rows, n, ML_LIST_ITEMS, &open, -1, &env, L.lrows, L.rowcap);
  chk(name, "ml_filter all/done/open on items", na == balls && nd >= 1 && nd + no == na);
  MlFilter here = { 0, 0, 0, ML_WHERE_MAP, 0 };
  int nm = ml_filter(L.rows, n, ML_LIST_ITEMS, &here, ball ? ball->map : 0, &env, L.lrows, L.rowcap);
  chk(name, "ml_filter Where this map", nm >= 1 && nm < na);
  chk(name, "ml_state_word items", ball && strcmp(ml_state_word(ML_LIST_ITEMS, ML_C_PLAIN, true), ml_state_word(ML_LIST_ITEMS, ML_C_PLAIN, false)) != 0);
  chk(name, "ml_sw_kind: items/hidden/trainers free, people warn",
      ml_sw_kind(ML_LIST_ITEMS, ML_C_PLAIN, false) == ML_SW_FREE && ml_sw_kind(ML_LIST_HIDDEN, ML_C_PLAIN, true) == ML_SW_FREE &&
      ml_sw_kind(ML_LIST_TRAINERS, ML_C_PLAIN, true) == ML_SW_FREE && ml_sw_kind(ML_LIST_PEOPLE, ML_C_PLAIN, false) == ML_SW_WARN_PEOPLE);

  /* the mask: a flip and its undo cancel */
  chk(name, "mask starts empty", !ml_mask_any(L.mask));
  chk(name, "mask flip", ball && ml_mask_flip(L.mask, ball->flag) && ml_mask_any(L.mask));
  chk(name, "mask flip undo", ball && ml_mask_flip(L.mask, ball->flag) && !ml_mask_any(L.mask));

  /* B509-L2: this map's extras (FIXED rows): every hide-flagless object that is neither a ball nor a trainer nor daily-gated, over every map */
  { int total = 0, bad = 0, more_all = 0, nrows0 = (int)L.nrows;
    for (int mi = 0; mi < (int)L.nmaps; mi++) {
      int more = -1, ne = gbml2_map_extras(&g, &L, mi, &more);
      if (ne < 0 || more < 0 || (int)L.nrows != nrows0) bad++;
      more_all += more;
      for (int k = 0; k < ne; k++) {
        const MlRow* r = &L.rows[nrows0 + k];
        GbMap2Events ev; uint16_t fl; uint8_t ty, b[ROM_GBMAP2_OBJ_LEN];
        if (r->map != mi || r->flag != ML_FIXED_FLAG || ML_ROW_CLASS(r) != ML_C_FIXED || ML_ROW_LIST(r) != ML_LIST_PEOPLE) bad++;
        if (!rgm2_events(&g, L.maps[mi].group, L.maps[mi].num, &ev) || !rgm2_object_flag(&g, &ev, r->idx, &fl, &ty) ||
            fl != 0xFFFFu || ty == 1 || ty == 2 || !rgm2_object_event(&g, &ev, r->idx, b) ||
            (int)r->spare != og_group(crystal ? OG_T_CRYSTAL : OG_T_GS, b[0], false)) bad++;
      }
      total += ne;
    }
    printf("  [%s] FIXED extras over all maps: %d (left out for room %d)\n", name, total, more_all);
    chk(name, "extras: every row is a hide-flagless script object on 0xFFFF, FIXED, group from its sprite; nrows untouched", bad == 0);
    chk(name, "extras total pinned", total == want_fixed);
    chk(name, "extras never overwrite the header's rows", (int)L.nrows == nrows0);
    /* a tiny row capacity: the extras stop at what is left and say so */
    GbMl2 Z = L; Z.rowcap = (uint16_t)(L.nrows + 1);
    int zm = -1, zn = 0, zmore = 0;
    for (int mi = 0; mi < (int)L.nmaps && zm < 0; mi++) { zn = gbml2_map_extras(&g, &Z, mi, &zmore); if (zn + zmore >= 2) zm = mi; }
    chk(name, "extras honour the remaining row capacity (+N more)", zm >= 0 && zn == 1 && zmore >= 1);
  }
  { uint8_t mk[ML_MASK_BYTES]; uint16_t out[8];
    memset(mk, 0, sizeof mk);
    mk[5 >> 3] |= 1u << (5 & 7); mk[2063 >> 3] |= 1u << (2063 & 7); mk[2048 >> 3] |= 1u << (2048 & 7); mk[2047 >> 3] |= 1u << (2047 & 7);
    int ne = gbml2_mask_export(mk, out, 8);
    chk(name, "mask export covers the daily keys (2048..2063)", ne == 4 && out[0] == 5 && out[1] == 2047 && out[2] == 2048 && out[3] == 2063);
    chk(name, "mask export counts past cap", gbml2_mask_export(mk, out, 2) == 4);
  }
  /* overflow: a buffer whose row capacity (512) is smaller than the ROM's rows says so and writes nothing past it */
  static uint8_t small[14u * 520u + 1500u + 64u] __attribute__((aligned(4)));
  uint32_t scap = 14u * 520u + 1200u + 300u + 8u;
  memset(small, 0xC3, sizeof small);
  GbMl2 S;
  chk(name, "small layout", gbml2_layout(&S, small, scap));
  int ns = gbml2_scan(&g, &S, 0, 0);
  chk(name, "overflow -> -1", ns == -1 && S.rowcap < n);
  chk(name, "overflow writes nothing past the buffer", small[scap] == 0xC3 && small[scap + 15] == 0xC3);
  GbMl2 T;
  chk(name, "a too-small buffer is refused", !gbml2_layout(&T, small, 2000u) && T.rows == 0);
  chk(name, "a misaligned buffer is refused", !gbml2_layout(&T, small + 1, scap));
  free(m.buf);
}


/* B509-L2 (B1): the key helpers over a REAL save. A daily key reads/writes the daily region (Crystal 0x27AC, Gold 0x27D0), an event
 * key the event region, a key past GBML2_KEYS nothing; a Gold/Silver daily write is refused until the offset is measured. */
static uint8_t k_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], k_orig[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], k_scr[GBS_SCRATCH_BYTES];
static void test_keys(const char* sav, const char* name, GbGame game, uint32_t daily_off) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, sav);
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  [%s] keys SKIP (no save)\n", name); return; }
  uint32_t n = (uint32_t)fread(k_img, 1, sizeof k_img, f); fclose(f);
  memcpy(k_orig, k_img, n);
  GbSession s;
  if (gbs_open(&s, k_img, n, k_scr, sizeof k_scr) != GBS_OK) { chk(name, "keys: gbs_open", 0); return; }
  const uint32_t ev_off = gbf_off(game, GBF_EVENT_FLAGS_BASE_G2);
  chk(name, "daily field offset", gbf_off(game, GBF_DAILY_FLAGS_G2) == daily_off && gbf_len(game, GBF_DAILY_FLAGS_G2) == 2);
  int bad = 0;
  for (int b = 0; b < GBML2_DAILY_BITS; b++)
    if (gbml2_key_get(&s, game, (uint16_t)(GBML2_DAILY_BASE + b)) != (bool)((k_img[daily_off + (b >> 3)] >> (b & 7)) & 1)) bad++;
  for (int k = 0; k < GBML2_FLAGS; k += 37)
    if (gbml2_key_get(&s, game, (uint16_t)k) != (bool)((k_img[ev_off + (k >> 3)] >> (k & 7)) & 1)) bad++;
  chk(name, "key get == a direct read of the right region (daily 0..15 and every 37th event key)", bad == 0);
  chk(name, "a key past GBML2_KEYS reads false and refuses a write", !gbml2_key_get(&s, game, GBML2_KEYS) && gbml2_key_set(&s, game, GBML2_KEYS, true) == GBS_ERR_ARG);
  /* an event key flips exactly one bit of the event region */
  bool was = gbml2_key_get(&s, game, 1000);
  chk(name, "event key set ok", gbml2_key_set(&s, game, 1000, !was) == GBS_OK && gbml2_key_get(&s, game, 1000) == !was);
  int diff = 0; uint32_t at = 0;
  /* the engine mirrors the written byte into the save's backup copy: the changed bytes are the primary one and (at most) its mirror,
   * both flipped by the same single bit */
  for (uint32_t i = 0; i < n; i++) if (k_img[i] != k_orig[i]) { if (i == ev_off + 125) at = i; diff++; if ((k_img[i] ^ k_orig[i]) != 1u) diff += 100; }
  chk(name, "event key 1000 changed its own byte (+ its mirror) by one bit, nothing else", diff >= 1 && diff <= 2 && at == ev_off + 125);
  (void)gbml2_key_set(&s, game, 1000, was);
  memcpy(k_img, k_orig, n);
  /* a daily key */
  bool dwas = gbml2_key_get(&s, game, GBML2_DAILY_BASE + 9);
  GbsStatus st = gbml2_key_set(&s, game, GBML2_DAILY_BASE + 9, !dwas);
  diff = 0; at = 0;
  for (uint32_t i = 0; i < n; i++) if (k_img[i] != k_orig[i]) { if (i == daily_off + 1) at = i; diff++; if ((k_img[i] ^ k_orig[i]) != 2u) diff += 100; }
  if (gbml2_key_editable(game, GBML2_DAILY_BASE + 9)) {
    chk(name, "daily key 9 set ok", st == GBS_OK && gbml2_key_get(&s, game, GBML2_DAILY_BASE + 9) == !dwas);
    chk(name, "daily key 9 changed exactly wDailyFlags2 bit 1, no event bit", diff >= 1 && diff <= 2 && at == daily_off + 1);
  } else {
    chk(name, "unmeasured Gold/Silver daily key: write refused, image untouched", st == GBS_ERR_ARG && diff == 0);
  }
  memcpy(k_img, k_orig, n);
  chk(name, "editable: every event key; daily keys on both (Gold measured 2026-12-10, Crystal earlier)", gbml2_key_editable(game, 5) && gbml2_key_editable(game, GBML2_DAILY_BASE));
}

int main(void) {
  static const int gg[OG_GROUPS] = { 275, 32, 12, 0, 5 }, gcry[OG_GROUPS] = { 328, 29, 12, 0, 5 };
  static const int gbits[3] = { 1, 1, 6 }, cbits[3] = { 1, 1, 6 };
  test_game("Gold.gbc", "Gold", 368, 138, 87, 319, 321, gg, 3, gbits, 636);
  test_game("Crystal.gbc", "Crystal", 388, 178, 85, 332, 371, gcry, 3, cbits, 659);
  test_keys("Gold.sav", "Gold", GBF_G_GS, 0x27D0);
  test_keys("Crystal.sav", "Crystal", GBF_G_CRYSTAL, 0x27AC);
  if (!g_ran) { printf("host_gbmaplist2_test: SKIP (no corpus)\n"); return 0; }
  printf("host_gbmaplist2_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

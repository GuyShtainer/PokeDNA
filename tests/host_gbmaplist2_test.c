/* Host test for P472-M1 part B: the Gen-2 whole-game map lists (gb_maplist2) on the user's REAL Gold and Crystal
 * dumps, plus Gen 3's own ml_filter / ml_state_word / ml_sw_kind run unchanged on the rows. A missing ROM SKIPs.
 * Counts are pinned to the independent symbol-file oracle of host_romgbmap2_test.c (138 balls / 319 trainers /
 * 87 hidden / 250 people on Gold, 178 / 332 / 85 / 297 on Crystal; people +71 / +74 trainer own flags = 321 / 371).
 * B514-F: +30 fruit-tree GIFT rows per game (People list, group Trees 12 -> 42; scan rows 868 -> 898 Gold, 969 -> 999 Crystal) and 30 fewer
 * FIXED extras (636 -> 606, 659 -> 629): a tree is a GIFT row now, never a FIXED one.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbmaplist2_test.c \
 *     source/gb_maplist2.c source/gb_mlkeys.c source/gb_shapescan.c source/rom_gbmap2.c source/rom_gbmap.c source/rom_script.c \
 *     source/rom_map.c source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/data_tables.c \
 *     source/gen3_flags.c source/gen3_items.c source/gb_flags_rw.c source/gb_session.c source/gb_edit.c \
 *     source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/item_map_g2g3.c \
 *     source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gen3_to_gb.c source/gb_sidecar.c \
 *     source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c \
 *     source/gen3_daycare.c source/gb_fields.c source/gb_flags.c -o /tmp/hgbml2 && /tmp/hgbml2
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "gb_maplist2.h"
#include "obj_role.h"
#include "gb_mlkeys.h"
#include "gb_flags_rw.h"
#include "gen2_save.h"

#define ROMS PDNA_ROMS "/gb"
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

static void test_game(const char* rom_file, const char* name, int maps, int balls, int hidden, int trainers, int people, const int* grp, int want_daily, const int* dbits, int want_fixed, const int* want_once) {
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
  { /* B514-F + B533 C1: the panel lends a smaller tail than the list's (minus the view's own struct): the floor GBML2_PANEL_MIN_CAP must hold the full scan */
    static uint8_t arena2[ARENA + 64] __attribute__((aligned(4)));
    GbMl2 P; gbml2_set_game(&P, crystal);
    chk(name, "layout at the panel floor", gbml2_layout(&P, arena2, GBML2_PANEL_MIN_CAP));
    gbml2_set_game(&P, crystal);
    int np = gbml2_scan(&g, &P, 0, 0);
    chk(name, "the scan fits the panel floor with room for the This-map extras",
        np > 0 && np == (int)P.nrows && P.rowcap >= P.nrows + ML_EXTRAS_MAX);
    for (int li = 0; li < ML_LISTS; li++) chk(name, "each list fits lcap with the extras", gbml2_count(&P, li) <= (int)GBML2_LIST_CAP - ML_EXTRAS_MAX);
  }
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
  chk(name, "GIFT row count pinned: the daily givers + 30 fruit trees (B514-F)", ngift == want_daily + (int)RGM2_FRUIT_TREES);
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
    /* B533-B: the allowed class per list: PLAIN anywhere; GIFT only a People row on a daily / fruit key; STORY only a Trainers row;
     * OBJECT only a People row (the ball sprite). Anything else (GATED, TEMP, RESET, FIXED in the scan) is bad. */
    if (ML_ROW_CLASS(r) == ML_C_GIFT) { if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || r->flag < GBML2_DAILY_BASE || r->flag >= GBML2_KEYS) bad_class++; }
    else if (ML_ROW_CLASS(r) == ML_C_STORY) { if (ML_ROW_LIST(r) != ML_LIST_TRAINERS) bad_class++; }
    else if (ML_ROW_CLASS(r) == ML_C_OBJECT) { if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) bad_class++; }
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
  /* B513-N: every People row keeps its sprite (bit 8 | the object's own byte, an independent re-read), so the list prints a
   * role name; a GIFT row on a daily key whose giver has a story name prints that name (S5). */
  { int bad_pid = 0, noname = 0, gift_named = 0, gift_rows = 0, newbark_rows = 0, newbark_rival = 0;
    const int tab = crystal ? OG_T_CRYSTAL : OG_T_GS;
    char nm[32];
    for (int i = 0; i < n; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) continue;
      GbMap2Events ev; uint8_t b[ROM_GBMAP2_OBJ_LEN];
      const MlMap* mp = &L.maps[r->map];
      if (!(rgm2_events(&g, mp->group, mp->num, &ev) && rgm2_object_event(&g, &ev, r->idx, b))) { bad_pid++; continue; }
      if (r->id != (uint16_t)(0x100u | b[0])) bad_pid++;
      if (!or_gb_person_name(tab, mp, r, nm, sizeof nm)) { noname++; printf("  [%s] no role: map %u.%u obj %u sprite %02X\n", name, (unsigned)mp->group, (unsigned)mp->num, (unsigned)r->idx, (unsigned)b[0]); }
      if (mp->group == 24 && mp->num == 4 && !strcmp(name, "Gold")) { newbark_rows++; if (!strcmp(nm, "Rival")) newbark_rival++; }
      if (ML_ROW_CLASS(r) == ML_C_GIFT && r->flag < GBML2_FRUIT_BASE) { gift_rows++; if (or_named(tab, mp->group, mp->num, r->idx)) gift_named++; }
      if (mp->group == 24 && mp->num == 4 && !strcmp(name, "Gold") && or_gb_person_name(tab, mp, r, nm, sizeof nm))
        printf("  [Gold] New Bark People row obj %u sprite %02X -> '%s'\n", (unsigned)r->idx, (unsigned)b[0], nm);
    }
    printf("  [%s] people rows without a role name %d; daily GIFT rows %d, with a story name %d\n", name, noname, gift_rows, gift_named);
    chk(name, "every People row's id == 0x100 | its object's sprite byte", bad_pid == 0);
    if (!strcmp(name, "Gold")) chk(name, "Gold New Bark Town's one People row prints \"Rival\"", newbark_rows == 1 && newbark_rival == 1);
    chk(name, "the daily givers all print a story name", gift_rows == want_daily && gift_named == want_daily);
  }
  chk(name, "count_kind(0) == the list; the five groups add up", gbml2_count_kind(&L, ML_LIST_PEOPLE, 0) == people + ngift &&
      gbml2_count_kind(&L, ML_LIST_PEOPLE, 1) + gbml2_count_kind(&L, ML_LIST_PEOPLE, 2) + gbml2_count_kind(&L, ML_LIST_PEOPLE, 3) +
      gbml2_count_kind(&L, ML_LIST_PEOPLE, 4) + gbml2_count_kind(&L, ML_LIST_PEOPLE, 5) == people + ngift && gbml2_count_kind(&L, ML_LIST_ITEMS, 0) == balls);
  for (int k = 0; k < OG_GROUPS; k++) chk(name, "group count == pin", gc[k] == grp[k]);
  chk(name, "every row is PLAIN, a People-list GIFT row on a daily key, a STORY Trainers row or an OBJECT People row (B533-B)", bad_class == 0);
  { /* the daily rows: keys = 2048 + the bit the independent gate walk reports */
    int hit = 0, bits_ok = 0;
    for (int i = 0; i < n; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_CLASS(r) != ML_C_GIFT || r->flag >= GBML2_FRUIT_BASE) continue;   /* fruit keys: the block below */
      for (int k = 0; k < want_daily; k++) if (r->flag == GBML2_DAILY_BASE + dbits[k]) { bits_ok++; break; }
      hit++;
    }
    chk(name, "every daily key is one of the pinned bits", hit == want_daily && bits_ok == want_daily);
    /* B514-F: exactly 30 fruit rows, keys FRUIT_BASE + 0..29 each once, People-list GIFT rows on sprite 0x5D (id 0x15D), kind GIFT_DAILY, named
     * "Fruit tree"; the object's script is re-read here with its own bank arithmetic (opcode 0x9A / 0x9B, then N == key - FRUIT_BASE + 1);
     * no row uses the daily key 2052 (bit 4: the day marker belongs to the trees, not to a giver). */
    { int nf = 0, bad_f = 0, seen_key[30] = { 0 }, key2052 = 0;
      for (int i = 0; i < n; i++) {
        const MlRow* r = &L.rows[i];
        if (r->flag == GBML2_DAILY_BASE + 4) key2052++;
        if (ML_ROW_CLASS(r) != ML_C_GIFT || r->flag < GBML2_FRUIT_BASE) continue;
        nf++;
        const int ti = (int)r->flag - GBML2_FRUIT_BASE;
        if (ti < 0 || ti >= 30) { bad_f++; continue; }
        seen_key[ti]++;
        GbMap2Events ev; uint8_t o[ROM_GBMAP2_OBJ_LEN], sb[2]; char nm[32];
        const MlMap* mp = &L.maps[r->map];
        if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || r->id != 0x15Du || gbml2_row_kind(&g, &L, r) != ML_SW_GIFT_DAILY) bad_f++;
        if (!or_gb_person_name(crystal ? OG_T_CRYSTAL : OG_T_GS, mp, r, nm, sizeof nm) || strcmp(nm, "Fruit tree")) bad_f++;
        if (!rgm2_events(&g, mp->group, mp->num, &ev) || !rgm2_object_event(&g, &ev, r->idx, o) || o[0] != 0x5Du || (o[7] & 0x0Fu) != 0) { bad_f++; continue; }
        uint32_t sp = (uint32_t)o[9] | (uint32_t)o[10] << 8;
        uint32_t at = (uint32_t)ev.obj_bank * 0x4000u + (sp - 0x4000u);
        if (sp < 0x4000u || sp > 0x7FFFu || !rd_mem(&m, at, sb, 2) || sb[0] != (crystal ? 0x9Bu : 0x9Au) || sb[1] != (uint8_t)(ti + 1)) bad_f++;
      }
      int distinct = 0; for (int k = 0; k < 30; k++) if (seen_key[k] == 1) distinct++;
      chk(name, "exactly 30 fruit rows, keys FRUIT_BASE+0..29 each once", nf == 30 && distinct == 30);
      chk(name, "every fruit row: People GIFT, id 0x15D, GIFT_DAILY, named Fruit tree, script 0x9A/0x9B N == key", bad_f == 0);
      chk(name, "no row uses the daily key 2052", key2052 == 0);
    }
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

  /* B509-L2: this map's extras (FIXED rows): every hide-flagless object that is neither a ball nor a trainer nor daily-gated, over every map.
   * B509-L5: a one-time giver (checkevent F -> give -> setevent F) is a GIFT row on event key F: in place of the FIXED row (no hide flag) or
   * as a second row (an object with a hide flag). */
  { int total = 0, bad = 0, more_all = 0, nrows0 = (int)L.nrows;
    int nfixed = 0, gift_nohide = 0, gift_hide = 0, kinds[13] = { 0 }, dirty_rows = 0;
    for (int mi = 0; mi < (int)L.nmaps; mi++) {
      int more = -1, ne = gbml2_map_extras(&g, &L, mi, &more);
      if (ne < 0 || more < 0 || (int)L.nrows != nrows0) bad++;
      more_all += more;
      for (int k = 0; k < ne; k++) {
        const MlRow* r = &L.rows[nrows0 + k];
        GbMap2Events ev; uint16_t fl; uint8_t ty, b[ROM_GBMAP2_OBJ_LEN], tn = 0; bool is_tree = false;   /* B514-F: a tree never gets an extras row */
        (void)is_tree;
        const bool is_gift = ML_ROW_CLASS(r) == ML_C_GIFT;
        if (r->map != mi || ML_ROW_LIST(r) != ML_LIST_PEOPLE) bad++;
        if (is_gift ? r->flag >= GBML2_FLAGS : (r->flag != ML_FIXED_FLAG || ML_ROW_CLASS(r) != ML_C_FIXED)) bad++;
        if (!rgm2_events(&g, L.maps[mi].group, L.maps[mi].num, &ev) || !rgm2_object_flag(&g, &ev, r->idx, &fl, &ty) ||
            ty == 1 || ty == 2 || !rgm2_object_event(&g, &ev, r->idx, b) || (is_tree = rgm2_fruit_tree(&g, &ev, (uint8_t)r->idx, crystal, &tn)) ||
            (int)r->spare != og_group(crystal ? OG_T_CRYSTAL : OG_T_GS, b[0], false)) bad++;
        if (is_gift) {
          if (fl == 0xFFFFu) gift_nohide++; else gift_hide++;
          int kd = gbml2_row_kind(&g, &L, r);
          if (kd < 0 || kd > 12) bad++; else kinds[kd]++;
          GbGift gf; if (rgm2_gift_walk(&g, &ev, (uint8_t)r->idx, crystal, &gf) && gf.dirty) dirty_rows++;
          MlRow forged = *r; forged.flag = (uint16_t)(r->flag ^ 1u);   /* the flip's re-check must see the row's OWN flag in the script */
          if (gbml2_row_kind(&g, &L, &forged) != ML_SW_NO_GIFT) bad++;
        } else { nfixed++; if (fl != 0xFFFFu) bad++; }
      }
      total += ne;
    }
    printf("  [%s] extras over all maps: %d (FIXED %d, one-time GIFT %d no-hide + %d hide; ONCE %d MON %d NO_GIFT %d, dirty paths %d; left out for room %d)\n",
           name, total, nfixed, gift_nohide, gift_hide, kinds[ML_SW_GIFT_ONCE], kinds[ML_SW_GIFT_MON], kinds[ML_SW_NO_GIFT], dirty_rows, more_all);
    chk(name, "extras: every row is FIXED on 0xFFFF or a one-time GIFT on an event key, group from its sprite; nrows untouched", bad == 0);
    chk(name, "extras: FIXED + hide-flagless GIFT rows == the pinned total (a giver replaces its FIXED row; B533-B: a script trainer drops its FIXED row, see test_b533)", nfixed + gift_nohide == want_fixed);
    chk(name, "one-time GIFT rows pinned by kind", gift_nohide + gift_hide == want_once[0] && kinds[ML_SW_GIFT_ONCE] == want_once[1] &&
        kinds[ML_SW_GIFT_MON] == want_once[2] && kinds[ML_SW_NO_GIFT] == want_once[3]);
    /* named one-time givers, found by their (map, object) in the real ROM */
    { GbMap2Events ev; GbGift gf; int kd;
      /* Elm's lab, three starter balls: a give on the flag EVENT_GOT_A_POKEMON_FROM_ELM that also writes the ball's hide flag and a scene -> explain only */
      int elm_ok = rgm2_events(&g, 24, 5, &ev);
      for (uint8_t o = 2; o <= 4 && elm_ok; o++) elm_ok = rgm2_gift_walk(&g, &ev, o, crystal, &gf) && gf.flag == 26 && gf.kind == RGM2_GIFT_MON && gf.dirty &&
                                                         gbml2_gift_class(&gf, crystal) == ML_SW_NO_GIFT;
      chk(name, "Elm's lab starter balls (24.5 objects 2-4) are NO_GIFT: they write more than their gate flag", elm_ok);
      /* a plain TM giver: Violet gym leader's TM (flag 15, item 0xD7) -> GIFT_ONCE */
      kd = (rgm2_events(&g, 5, 1, &ev) && rgm2_gift_walk(&g, &ev, 0, crystal, &gf) && gf.flag == 15 && gf.item == 0xD7 && !gf.dirty) ? gbml2_gift_class(&gf, crystal) : -1;
      chk(name, "a plain TM giver (5.1 object 0, flag 15) is GIFT_ONCE", kd == ML_SW_GIFT_ONCE);
      /* a clean givepoke path -> GIFT_MON (11.6 object 0, flag 79) */
      kd = (rgm2_events(&g, 11, 6, &ev) && rgm2_gift_walk(&g, &ev, 0, crystal, &gf) && gf.flag == 79 && gf.kind == RGM2_GIFT_MON && !gf.dirty) ? gbml2_gift_class(&gf, crystal) : -1;
      chk(name, "a clean give-Pokemon path (11.6 object 0, flag 79) is GIFT_MON, never the plain kind", kd == ML_SW_GIFT_MON);
      /* a key item and an HM on real paths are refused (22.7 object 0 gives item 0x43; 22.3 object 9 gives 0xF4 = HM02) */
      kd = (rgm2_events(&g, 22, 7, &ev) && rgm2_gift_walk(&g, &ev, 0, crystal, &gf) && gf.item == 0x43 && !gf.dirty) ? gbml2_gift_class(&gf, crystal) : -1;
      chk(name, "a key-item giver (22.7 object 0, item 0x43) is NO_GIFT", kd == ML_SW_NO_GIFT);
      kd = (rgm2_events(&g, 22, 3, &ev) && rgm2_gift_walk(&g, &ev, 9, crystal, &gf) && gf.item == 0xF4 && !gf.dirty) ? gbml2_gift_class(&gf, crystal) : -1;
      chk(name, "an HM giver (22.3 object 9, item 0xF4) is NO_GIFT", kd == ML_SW_NO_GIFT);
    }
    chk(name, "every NO_GIFT row of a dirty path is NO_GIFT (a dirty walk never classes as a gift)", kinds[ML_SW_NO_GIFT] >= dirty_rows);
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
  static uint8_t small[10u * GBML2_MIN_ROWS + 1500u + 4u * GBML2_LIST_CAP + 64u] __attribute__((aligned(4)));
  uint32_t scap = 10u * GBML2_MIN_ROWS + 1200u + 300u + 4u * GBML2_LIST_CAP + 8u;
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
  /* B509-L5: a one-time gift row's key (event flag 15, the 5.1 TM giver on both ROMs) flips in the EVENT region, never the daily one */
  { bool w15 = gbml2_key_get(&s, game, 15);
    chk(name, "one-time key 15 set ok", gbml2_key_set(&s, game, 15, !w15) == GBS_OK && gbml2_key_get(&s, game, 15) == !w15);
    int ev_hit = 0, other = 0, daily_hit = 0;
    for (uint32_t i = 0; i < n; i++) if (k_img[i] != k_orig[i]) {
      if (i == ev_off + 1 && (k_img[i] ^ k_orig[i]) == 0x80u) ev_hit++; else if (i >= daily_off && i < daily_off + 2) daily_hit++; else other++;
    }
    chk(name, "a one-time (event) key lands in the event region: bit 7 of event byte 1 changed, the daily region untouched", ev_hit == 1 && daily_hit == 0 && other <= 1);
    memcpy(k_img, k_orig, n);
  }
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

/* B514-F: the fruit-tree keys (2064..2095) over a REAL save. get = tree bit AND wDailyFlags1 bit 4; set true resets first when bit 4 is
 * clear (zero the 4 tree bytes, set bit 4); set false clears the tree bit only. Measured offsets: Gold 0x27D9, Crystal 0x27B5. */
static void fk_state(uint32_t daily_off, uint32_t tree_off, bool bit4, uint32_t tree) {
  k_img[daily_off] = (uint8_t)(bit4 ? (k_img[daily_off] | 0x10u) : (k_img[daily_off] & ~0x10u));
  for (int i = 0; i < 4; i++) k_img[tree_off + i] = (uint8_t)(tree >> (8 * i));
}
static uint32_t fk_tree(uint32_t tree_off) {
  return (uint32_t)k_img[tree_off] | (uint32_t)k_img[tree_off + 1] << 8 | (uint32_t)k_img[tree_off + 2] << 16 | (uint32_t)k_img[tree_off + 3] << 24;
}
static void test_fruit_keys(const char* sav, const char* name, GbGame game, uint32_t daily_off, uint32_t tree_off) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, sav);
  FILE* f = fopen(path, "rb");
  if (!f) { printf("  [%s] fruit keys SKIP (no save)\n", name); return; }
  uint32_t n = (uint32_t)fread(k_img, 1, sizeof k_img, f); fclose(f);
  memcpy(k_orig, k_img, n);
  GbSession s;
  if (gbs_open(&s, k_img, n, k_scr, sizeof k_scr) != GBS_OK) { chk(name, "fruit keys: gbs_open", 0); return; }
  chk(name, "fruit field offset/len (measured 2026-12-14)", gbf_off(game, GBF_FRUIT_TREES_G2) == tree_off && gbf_len(game, GBF_FRUIT_TREES_G2) == 4);
  chk(name, "key_field per range", gbml2_key_field(0) == GBF_EVENT_FLAGS_BASE_G2 && gbml2_key_field(2047) == GBF_EVENT_FLAGS_BASE_G2 &&
      gbml2_key_field(2048) == GBF_DAILY_FLAGS_G2 && gbml2_key_field(2063) == GBF_DAILY_FLAGS_G2 &&
      gbml2_key_field(2064) == GBF_FRUIT_TREES_G2 && gbml2_key_field(2095) == GBF_FRUIT_TREES_G2 &&
      gbml2_key_field(GBML2_KEYS) == GBF_FIELD_COUNT && gbml2_key_field(0xFFFF) == GBF_FIELD_COUNT);
  chk(name, "fruit key space is 2064..2095, 32 keys", GBML2_FRUIT_BASE == 2064 && GBML2_FRUIT_BITS == 32 && GBML2_KEYS == 2096);
  const uint16_t K = (uint16_t)(GBML2_FRUIT_BASE + 5);   /* tree 6 */
  /* truth table of get over (bit 4) x (tree bit) */
  fk_state(daily_off, tree_off, true, 1u << 5);
  chk(name, "get: bit4 set, tree bit set -> true", gbml2_key_get(&s, game, K));
  fk_state(daily_off, tree_off, true, 0);
  chk(name, "get: bit4 set, tree bit clear -> false", !gbml2_key_get(&s, game, K));
  fk_state(daily_off, tree_off, false, 1u << 5);
  chk(name, "get: bit4 clear, tree bit set (stale) -> false", !gbml2_key_get(&s, game, K));
  fk_state(daily_off, tree_off, false, 0);
  chk(name, "get: bit4 clear, tree bit clear -> false", !gbml2_key_get(&s, game, K));
  /* set over the 4 start states x {true,false} */
  for (int b4 = 0; b4 < 2; b4++) for (int tb = 0; tb < 2; tb++) for (int v = 0; v < 2; v++) {
    memcpy(k_img, k_orig, n);
    fk_state(daily_off, tree_off, b4, tb ? (1u << 5) : 0);
    uint32_t t0 = fk_tree(tree_off);
    (void)t0;
    GbsStatus st = gbml2_key_set(&s, game, K, v);
    char what[96]; snprintf(what, sizeof what, "set(%d) from bit4=%d tree=%d ok and reads back", v, b4, tb);
    chk(name, what, st == GBS_OK && gbml2_key_get(&s, game, K) == (bool)v);
    if (v) {
      snprintf(what, sizeof what, "set(true) from bit4=%d tree=%d leaves bit 4 set and only tree 6 picked", b4, tb);
      chk(name, what, (k_img[daily_off] & 0x10u) && fk_tree(tree_off) == (b4 ? ((tb ? 1u << 5 : 0) | (1u << 5)) : (1u << 5)));
    } else {
      snprintf(what, sizeof what, "set(false) from bit4=%d tree=%d clears the tree bit and leaves bit 4 alone", b4, tb);
      chk(name, what, fk_tree(tree_off) == 0 && ((k_img[daily_off] & 0x10u) != 0) == (bool)b4);
    }
  }
  /* today's picks survive: bit 4 set, tree 3 picked -> picking tree 6 keeps tree 3 picked (no reset when the day marker is set) */
  memcpy(k_img, k_orig, n);
  fk_state(daily_off, tree_off, true, 1u << 2);
  chk(name, "today: set tree 6 true with bit 4 set ok", gbml2_key_set(&s, game, K, true) == GBS_OK);
  chk(name, "today: tree 3 stays picked, tree 6 now picked, no reset", fk_tree(tree_off) == ((1u << 2) | (1u << 5)) && gbml2_key_get(&s, game, (uint16_t)(GBML2_FRUIT_BASE + 2)));
  /* the stale case: bit 4 clear, other trees nonzero -> set true zeroes the other 31, every other fruit key reads false afterwards */
  memcpy(k_img, k_orig, n);
  fk_state(daily_off, tree_off, false, 0xFFFFFFFFu);
  chk(name, "stale: every fruit key reads false before the set", !gbml2_key_get(&s, game, GBML2_FRUIT_BASE) && !gbml2_key_get(&s, game, GBML2_FRUIT_BASE + 31));
  chk(name, "stale: set true ok", gbml2_key_set(&s, game, K, true) == GBS_OK);
  int others = 0;
  for (int b = 0; b < GBML2_FRUIT_BITS; b++) if (b != 5 && gbml2_key_get(&s, game, (uint16_t)(GBML2_FRUIT_BASE + b))) others++;
  chk(name, "stale: the other 31 tree bits are zeroed, every other fruit key reads false", others == 0 && fk_tree(tree_off) == (1u << 5) && gbml2_key_get(&s, game, K));
  /* a fruit set changes only the 4 tree bytes + the daily byte (+ their mirrors: same bytes in the backup copy, found by value) */
  memcpy(k_img, k_orig, n);
  fk_state(daily_off, tree_off, false, 0);
  uint8_t pre[G2_SAVE_SIZE + G2_MAX_RTC_TAIL]; memcpy(pre, k_img, n);
  (void)gbml2_key_set(&s, game, K, true);
  uint32_t changed = 0, outside = 0;
  for (uint32_t i = 0; i < n; i++) if (k_img[i] != pre[i]) {
    changed++;
    if (!((i >= tree_off && i < tree_off + 4) || i == daily_off)) outside++;
  }
  chk(name, "a fruit set changes the tree byte + the daily byte (and the engine's mirrors), nothing else", changed >= 2 && changed <= 4 && outside <= 2);
  /* editable: both ways */
  chk(name, "editable_m(false) refuses every fruit key", !gbml2_key_editable_m(game, GBML2_FRUIT_BASE, false) && !gbml2_key_editable_m(game, GBML2_KEYS - 1, false));
  chk(name, "editable_m(true) accepts every fruit key", gbml2_key_editable_m(game, GBML2_FRUIT_BASE, true) && gbml2_key_editable_m(game, GBML2_KEYS - 1, true));
  chk(name, "editable_m: event and daily keys ignore the fruit switch", gbml2_key_editable_m(game, 5, false) && gbml2_key_editable_m(game, GBML2_DAILY_BASE, false));
  chk(name, "editable_m: a key at GBML2_KEYS refuses either way", !gbml2_key_editable_m(game, GBML2_KEYS, true) && !gbml2_key_editable_m(game, GBML2_KEYS, false));
  chk(name, "the build switch is on and gbml2_key_editable follows it", GBML2_FRUIT_MEASURED == 1 && gbml2_key_editable(game, GBML2_FRUIT_BASE));
  /* a key at GBML2_KEYS still reads false and refuses */
  chk(name, "a key at GBML2_KEYS reads false and refuses a write", !gbml2_key_get(&s, game, GBML2_KEYS) && gbml2_key_set(&s, game, GBML2_KEYS, true) == GBS_ERR_ARG);
  memcpy(k_img, k_orig, n);
}

static const int g_once_gold[4] = { 71, 34, 1, 36 }, g_once_cry[4] = { 72, 35, 1, 36 };   /* one-time GIFT rows: total, ONCE, MON, NO_GIFT (measured 2026-12-10) */


/* B509-L5: the class table on synthetic walk results (pure), and source-text pins on the ARM-side ops that call it. */
static void test_gift_class(void) {
  GbGift it = { 100, RGM2_GIFT_ITEM, 0x01, 0 };       /* MASTER_BALL */
  for (int cr = 0; cr < 2; cr++) {
    const char* nm = cr ? "Crystal" : "Gold";
    chk(nm, "class: a plain ball is GIFT_ONCE", gbml2_gift_class(&it, cr) == ML_SW_GIFT_ONCE);
    GbGift t = it; t.item = 0xBF;                     /* TM01 */
    chk(nm, "class: a TM is GIFT_ONCE", gbml2_gift_class(&t, cr) == ML_SW_GIFT_ONCE);
    t.item = 0xF3;                                    /* HM01 */
    chk(nm, "class: an HM is NO_GIFT", gbml2_gift_class(&t, cr) == ML_SW_NO_GIFT);
    t.item = 0xF2;                                    /* TM50: the last TM, still a plain gift */
    chk(nm, "class: TM50 (the id before HM01) is GIFT_ONCE", gbml2_gift_class(&t, cr) == ML_SW_GIFT_ONCE);
    t.item = 0x07;                                    /* BICYCLE: key pocket */
    chk(nm, "class: a key item (Bicycle) is NO_GIFT", gbml2_gift_class(&t, cr) == ML_SW_NO_GIFT);
    t.item = 0;
    chk(nm, "class: an unresolved item is NO_GIFT", gbml2_gift_class(&t, cr) == ML_SW_NO_GIFT);
    t = it; t.dirty = 1;
    chk(nm, "class: a dirty path is NO_GIFT", gbml2_gift_class(&t, cr) == ML_SW_NO_GIFT);
    GbGift m = { 100, RGM2_GIFT_MON, 0, 0 };
    chk(nm, "class: a clean givepoke is GIFT_MON", gbml2_gift_class(&m, cr) == ML_SW_GIFT_MON);
    m.kind = RGM2_GIFT_EGG;
    chk(nm, "class: a clean giveegg is GIFT_MON", gbml2_gift_class(&m, cr) == ML_SW_GIFT_MON);
    m.dirty = 1;
    chk(nm, "class: a dirty givepoke is NO_GIFT", gbml2_gift_class(&m, cr) == ML_SW_NO_GIFT);
    GbGift z = { 100, 0, 0, 0 };
    chk(nm, "class: no gift is NO_GIFT", gbml2_gift_class(&z, cr) == ML_SW_NO_GIFT);
  }
  chk("class", "a NULL walk result is NO_GIFT", gbml2_gift_class(0, 0) == ML_SW_NO_GIFT);
  /* the ARM-side ops cannot link on the host: pin their source text */
  FILE* f = fopen("source/pdna_gbmaplist.c", "rb");
  if (!f) { printf("  [ops] sites SKIP (source not found)\n"); return; }
  static char src[40000]; size_t n = fread(src, 1, sizeof src - 1, f); src[n] = 0; fclose(f);
  const char* sk = strstr(src, "static int gml_sw_kind(");
  const char* fl = strstr(src, "static bool gml_flip(");
  const char* ops = strstr(src, "static const MlOps k_gml_ops");
  chk("ops", "gml_sw_kind answers a GIFT row through gbml2_row_kind", sk && fl && sk < fl && strstr(sk, "gbml2_row_kind(") && strstr(sk, "gbml2_row_kind(") < fl);
  const char* rc = fl ? strstr(fl, "gbml2_row_kind(") : 0;
  chk("ops", "gml_flip re-checks the gift class itself and refuses NO_GIFT/explain kinds", rc && ops && rc < ops && strstr(rc, ">= ML_SW_EXPLAIN_FROM") && strstr(rc, ">= ML_SW_EXPLAIN_FROM") < ops);
  const char* set = fl ? strstr(fl, "gbml2_key_set(") : 0;
  chk("ops", "the re-check comes before the first write", rc && set && rc < set);
}

/* ===================== B533-B: script-trainer rows, ball-sprite OBJECT rows, the dropped FIXED rows ===================== */
static int flag_num(const char* asmpath, const char* want) {   /* a separate copy of host_romgbmap2_test.c's: const +1, const_skip +1, const_next N = N */
  FILE* f = fopen(asmpath, "r");
  char line[256];
  int v = 0, hit = -1;
  if (!f) return -1;
  size_t wl = strlen(want);
  while (fgets(line, sizeof line, f)) {
    const char* p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (!strncmp(p, "const_skip", 10)) { v++; continue; }
    if (!strncmp(p, "const_next ", 11)) { v = atoi(p + 11); continue; }
    if (strncmp(p, "const ", 6)) continue;
    p += 6;
    if (!strncmp(p, want, wl) && (p[wl] == 0 || p[wl] == '\n' || p[wl] == ' ' || p[wl] == ';' || p[wl] == '\r')) hit = v;
    v++;
  }
  fclose(f);
  return hit;
}

static const char* const k_b533_names[] = {
  "EVENT_BEAT_JASMINE", "EVENT_BEAT_PRYCE", "EVENT_BEAT_BLACKBELT_KIYO", "EVENT_BEAT_MORTY", "EVENT_BEAT_CLAIR", "EVENT_BEAT_BLAINE",
  "EVENT_BEAT_MISTY", "EVENT_BEAT_BUGSY", "EVENT_BEAT_OFFICER_DIRK", "EVENT_BEAT_FALKNER", "EVENT_BEAT_OFFICER_KEITH", "EVENT_BEAT_WHITNEY",
  "EVENT_BEAT_LTSURGE", "EVENT_BEAT_BROCK", "EVENT_BEAT_SAILOR_STANLY", "EVENT_BEAT_ELITE_4_WILL", "EVENT_BEAT_ELITE_4_KOGA",
  "EVENT_BEAT_ELITE_4_BRUNO", "EVENT_BEAT_ELITE_4_KAREN", "EVENT_BEAT_CHAMPION_LANCE", "EVENT_BEAT_JANINE", "EVENT_BEAT_LASS_ALICE",
  "EVENT_BEAT_LASS_LINDA", "EVENT_BEAT_PICNICKER_CINDY", "EVENT_BEAT_CAMPER_BARRY", "EVENT_BEAT_ERIKA", "EVENT_BEAT_CHUCK", "EVENT_BEAT_BLUE",
  "EVENT_BEAT_SABRINA", "EVENT_BEAT_POKEFANF_JAIME", "EVENT_BEAT_CAMPER_QUENTIN",
};
/* the PLAIN ones (no story state after the beat flag): the two officers, Janine's four gym trainers, and Crystal's two */
static const char* const k_b533_plain[] = {
  "EVENT_BEAT_OFFICER_DIRK", "EVENT_BEAT_OFFICER_KEITH", "EVENT_BEAT_LASS_ALICE", "EVENT_BEAT_LASS_LINDA", "EVENT_BEAT_PICNICKER_CINDY",
  "EVENT_BEAT_CAMPER_BARRY", "EVENT_BEAT_POKEFANF_JAIME", "EVENT_BEAT_CAMPER_QUENTIN",
};

static void test_b533(const char* rom_file, const char* name, const char* flagasm, bool crystal, int want_acc, int want_dropped, int old_fixed) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, rom_file);
  Mem m = load_file(path);
  if (!m.buf) { printf("  [%s] B533 SKIP (corpus absent)\n", name); return; }
  g_ran = 1;
  if (flag_num(flagasm, "EVENT_BEAT_FALKNER") < 0) { printf("  [%s] B533 SKIP (no assets/upstream oracle)\n", name); free(m.buf); return; }
  static uint8_t scratch[4096];
  RomGbMap2 g;
  if (!rgm2_open(&g, rd_mem, &m, m.len, scratch, sizeof scratch)) { chk(name, "B533 open", 0); free(m.buf); return; }
  static uint8_t arena[ARENA + 64] __attribute__((aligned(4)));
  GbMl2 L;
  gbml2_layout(&L, arena, ARENA);
  gbml2_set_game(&L, crystal);
  int n = gbml2_scan(&g, &L, 0, 0);
  const int nnames = (int)(sizeof k_b533_names / sizeof k_b533_names[0]), nplain = (int)(sizeof k_b533_plain / sizeof k_b533_plain[0]);
  /* (1) script-trainer rows: Trainers rows whose object is not trainer-typed */
  int nrow = 0, story = 0, named[40] = { 0 }, plain_ok = 0, bad_id = 0, sage = 0, bad_people = 0, ahead_ok = 1;
  for (int i = 0; i < n; i++) {
    const MlRow* r = &L.rows[i];
    if (ML_ROW_LIST(r) != ML_LIST_TRAINERS) continue;
    GbMap2Events ev; uint16_t fl; uint8_t ty;
    const MlMap* mp = &L.maps[r->map];
    if (!rgm2_events(&g, mp->group, mp->num, &ev) || !rgm2_object_flag(&g, &ev, (uint8_t)r->idx, &fl, &ty)) { bad_id++; continue; }
    if (ty == ROM_GBMAP2_TYPE_TRAINER) continue;
    nrow++;
    if (ML_ROW_CLASS(r) == ML_C_STORY) story++;
    else if (ML_ROW_CLASS(r) != ML_C_PLAIN) bad_id++;
    for (int k = 0; k < nnames; k++) if (flag_num(flagasm, k_b533_names[k]) == (int)r->flag) { named[k]++; }
    for (int k = 0; k < nplain; k++) if (flag_num(flagasm, k_b533_plain[k]) == (int)r->flag && ML_ROW_CLASS(r) == ML_C_PLAIN) plain_ok++;
    if (mp->group == 3 && mp->num == 3 && r->idx == 2) sage++;
    if ((uint8_t)(r->id >> 8) == 0u || (uint8_t)r->id == 0u) bad_id++;
    if (fl != ROM_GBMAP2_NOFLAG) {   /* a hide flag keeps its People row, as Gen 3 lists it (F3) */
      int has = 0;
      for (int j = 0; j < n; j++) if (ML_ROW_LIST(&L.rows[j]) == ML_LIST_PEOPLE && L.rows[j].map == r->map && L.rows[j].idx == r->idx && L.rows[j].flag == fl) has = 1;
      if (!has) bad_people++;
    }
  }
  int each = 1;
  for (int k = 0; k < nnames; k++) {
    const int want = (k < 29 || crystal) ? 1 : 0;
    if (named[k] != want) { each = 0; printf("  [%s] script trainer %s: rows %d (want %d)\n", name, k_b533_names[k], named[k], want); }
  }
  printf("  [%s] script-trainer rows %d (STORY %d, PLAIN %d)\n", name, nrow, story, nrow - story);
  chk(name, "B533 script-trainer rows: exactly the named EVENT_BEAT_* leaders, E4, rivals and gym trainers, one row each", nrow == want_acc && each);
  chk(name, "B533 STORY on 23 (every leader, the E4, Lance, Blue, Stanly, Kiyo); the named PLAIN ones read PLAIN", story == 23 && plain_ok == nplain - (crystal ? 0 : 2));
  chk(name, "B533 every script-trainer row has a trainer id (group, id both non-zero) and a class STORY or PLAIN", bad_id == 0);
  chk(name, "B533 a script trainer with a hide flag keeps its People row (Jasmine, Misty, Stanly, Blue)", bad_people == 0);
  chk(name, "B533 Sprout Tower 3.3 object 2 (Sage Li) has no Trainers row (a give before its flag)", sage == 0);
  { /* Falkner and Lance by number: the flip's bit */
    int fk = 0, ln = 0, fk_story = 0;
    for (int i = 0; i < n; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_TRAINERS) continue;
      if (r->flag == 1213u && r->id == 0x0101u) { fk++; if (ML_ROW_CLASS(r) == ML_C_STORY) fk_story++; }
      if (r->flag == (uint16_t)flag_num(flagasm, "EVENT_BEAT_CHAMPION_LANCE") && r->id == 0x1001u && ML_ROW_CLASS(r) == ML_C_STORY) ln++;
    }
    chk(name, "B533 Falkner: flag 1213 (EVENT_BEAT_FALKNER), trainer (1,1), STORY; Lance: his EVENT_BEAT_* flag, trainer (16,1), STORY", fk == 1 && fk_story == 1 && ln == 1 && flag_num(flagasm, "EVENT_BEAT_FALKNER") == 1213);
    (void)ahead_ok;
  }
  /* (2) the OBJECT rows: the ball sprite from an independent vote over every ball-typed object, then the People rows that wear it */
  { int ball = 0, conflict = 0, nballs = 0, nobj = 0, want_obj = 0, bad_o = 0, key_ok = 0;
    for (unsigned gi = 1; gi <= g.n_groups; gi++)
      for (unsigned nu = 1; nu <= 200; nu++) {
        GbMap2Events ev;
        if (!rgm2_events(&g, (uint8_t)gi, (uint8_t)nu, &ev)) continue;
        for (uint8_t i = 0; i < ev.n_objs; i++) {
          uint16_t fl; uint8_t ty, o[ROM_GBMAP2_OBJ_LEN];
          if (!rgm2_object_flag(&g, &ev, i, &fl, &ty) || ty != ROM_GBMAP2_TYPE_BALL || !rgm2_object_event(&g, &ev, i, o)) continue;
          nballs++;
          if (!ball) ball = o[0]; else if (ball != o[0]) conflict = 1;
        }
      }
    for (int i = 0; i < n; i++) {
      const MlRow* r = &L.rows[i];
      const int wears = ML_ROW_LIST(r) == ML_LIST_PEOPLE && ML_ROW_CLASS(r) != ML_C_GIFT && r->id == (uint16_t)(0x100u | ball);
      if (wears) want_obj++;
      if (ML_ROW_CLASS(r) == ML_C_OBJECT) {
        nobj++;
        if (!wears || ML_ROW_LIST(r) != ML_LIST_PEOPLE) bad_o++;
        const MlMap* mp = &L.maps[r->map];
        if ((mp->group == 3 && r->idx == 0 && r->flag == 1704u && mp->num == (crystal ? 81u : 73u)) || (mp->group == 24 && mp->num == 5 && r->idx >= 2 && r->idx <= 4 && r->flag == 1598u + r->idx)) key_ok++;
      }
    }
    printf("  [%s] ball objects %d, sprite 0x%02X (conflict %d); OBJECT rows %d\n", name, nballs, (unsigned)ball, conflict, nobj);
    chk(name, "B533 the ball vote: every ball object wears one sprite (0x54), no conflict", ball == 0x54 && !conflict && nballs == (crystal ? 178 : 138));
    chk(name, "B533 OBJECT rows == the People rows that wear that sprite == 4 (Route 3x flag 1704; Elm's lab 1600-1602)", nobj == 4 && want_obj == 4 && bad_o == 0 && key_ok == 4);
  }
  { /* a conflicting vote classes nothing: patch ONE ball object's sprite byte in the in-memory copy (the ROM file is never written) */
    uint32_t at = 0;
    for (unsigned gi = 1; gi <= g.n_groups && !at; gi++)
      for (unsigned nu = 1; nu <= 200 && !at; nu++) {
        GbMap2Events ev;
        if (!rgm2_events(&g, (uint8_t)gi, (uint8_t)nu, &ev)) continue;
        for (uint8_t i = 0; i < ev.n_objs && !at; i++) {
          uint16_t fl; uint8_t ty;
          if (rgm2_object_flag(&g, &ev, i, &fl, &ty) && ty == ROM_GBMAP2_TYPE_BALL) at = ev.objs_off + (uint32_t)i * ROM_GBMAP2_OBJ_LEN;
        }
      }
    const uint8_t keep = at ? m.buf[at] : 0;
    int nobj2 = -1;
    if (at) {
      m.buf[at] = 0x01;
      static uint8_t arena2[ARENA + 64] __attribute__((aligned(4)));
      GbMl2 L2;
      gbml2_layout(&L2, arena2, ARENA);
      gbml2_set_game(&L2, crystal);
      int n2 = gbml2_scan(&g, &L2, 0, 0);
      nobj2 = 0;
      for (int i = 0; i < n2; i++) if (ML_ROW_CLASS(&L2.rows[i]) == ML_C_OBJECT) nobj2++;
      m.buf[at] = keep;
    }
    chk(name, "B533 two ball sprites that disagree: the vote is void and no row is OBJECT", at != 0 && nobj2 == 0);
  }
  /* (3) the dropped FIXED rows, re-derived: every hide-flagless, ball-free, trainer-free, daily-free, tree-free object WITHOUT a gift was
   * a FIXED row; an accepted script trainer among them is dropped, and only those. */
  { int old = 0, dropped = 0, bad_x = 0, nfixed = 0, nrows0 = (int)L.nrows;
    for (int mi = 0; mi < (int)L.nmaps; mi++) {
      GbMap2Events ev; int more = 0;
      if (!rgm2_events(&g, L.maps[mi].group, L.maps[mi].num, &ev)) continue;
      for (uint8_t i = 0; i < ev.n_objs; i++) {
        uint16_t fl, tf; uint8_t ty, bit, tree, tg, ti, ts; GbGift gf;
        if (!rgm2_object_flag(&g, &ev, i, &fl, &ty) || ty == ROM_GBMAP2_TYPE_BALL || ty == ROM_GBMAP2_TYPE_TRAINER) continue;
        if (rgm2_fruit_tree(&g, &ev, i, crystal, &tree)) continue;
        if (fl == ROM_GBMAP2_NOFLAG && L.eng.ok && rgm2_daily_gate(&g, &L.eng, &ev, i, crystal, &bit)) continue;
        if (fl != ROM_GBMAP2_NOFLAG) continue;
        if (rgm2_gift_walk(&g, &ev, i, crystal, &gf) && gf.flag < GBML2_FLAGS) continue;   /* a giver: GIFT row in place of the FIXED one */
        old++;
        if (rgm2_script_trainer(&g, &ev, i, crystal, &tf, &tg, &ti, &ts)) dropped++;
      }
      int ne = gbml2_map_extras(&g, &L, mi, &more);
      for (int k = 0; k < ne; k++) {
        const MlRow* r = &L.rows[nrows0 + k];
        if (ML_ROW_CLASS(r) != ML_C_FIXED) continue;
        nfixed++;
        uint16_t tf; uint8_t tg, ti, ts;
        if (rgm2_script_trainer(&g, &ev, (uint8_t)r->idx, crystal, &tf, &tg, &ti, &ts)) bad_x++;
      }
    }
    printf("  [%s] FIXED extras: before B533 %d, dropped (script trainers without hide flag or gift) %d, now %d\n", name, old, dropped, nfixed);
    chk(name, "B533 the dropped FIXED rows: pinned count, and no FIXED row is left on an accepted script trainer", dropped == want_dropped && bad_x == 0 && nfixed == old - dropped);
    chk(name, "B533 the re-derived pre-B533 FIXED set + the hide-flagless gift rows (52 Gold / 50 Crystal) == the old pinned total (606 / 629)", old + (crystal ? 50 : 52) == old_fixed);
  }
  free(m.buf);
}

int main(void) {
  static const int gg[OG_GROUPS] = { 275, 32, 42, 0, 5 }, gcry[OG_GROUPS] = { 328, 29, 42, 0, 5 };   /* Trees +30: the fruit-tree rows (B514-F) */
  static const int gbits[3] = { 1, 1, 6 }, cbits[3] = { 1, 1, 6 };
  test_game("Gold.gbc", "Gold", 368, 138, 87, 348, 321, gg, 3, gbits, 591, g_once_gold);   /* B533-B: trainers 319 + 29 script trainers; FIXED 606 - 15 */
  test_game("Crystal.gbc", "Crystal", 388, 178, 85, 363, 371, gcry, 3, cbits, 612, g_once_cry);   /* B533-B: trainers 332 + 31; FIXED 629 - 17 */
  test_b533("Gold.gbc", "Gold", "assets/upstream/pokegold/constants/event_flags.asm", false, 29, 15, 606);
  test_b533("Crystal.gbc", "Crystal", "assets/upstream/pokecrystal/constants/event_flags.asm", true, 31, 17, 629);
  test_gift_class();
  test_keys("Gold.sav", "Gold", GBF_G_GS, 0x27D0);
  test_keys("Crystal.sav", "Crystal", GBF_G_CRYSTAL, 0x27AC);
  test_fruit_keys("Gold.sav", "Gold", GBF_G_GS, 0x27D0, 0x27D9);
  test_fruit_keys("Crystal.sav", "Crystal", GBF_G_CRYSTAL, 0x27AC, 0x27B5);
  if (!g_ran) { printf("host_gbmaplist2_test: SKIP (no corpus)\n"); return 0; }
  printf("host_gbmaplist2_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

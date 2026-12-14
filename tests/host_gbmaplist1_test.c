/* Host test for P472-M2-A step 4: the Gen-1 whole-game map lists (gb_maplist1) on the user's REAL Red and Yellow
 * dumps. A missing ROM SKIPs. The counts are pinned to an independent Python oracle that reads the same objects,
 * toggle table and trainer scripts through the pokered / pokeyellow symbol files (valid map = its header has a
 * `_h` label): items 104 / 108 (the item-0 objects, Daisy and the Town Map, are people), people 122 / 125 (53 / 49 of them a trainer's own hide flag), trainers 346 / 341
 * (322 / 317 located, 24 / 24 unknown; the text_asm prologue match, P472 FX3A), hidden 65 / 66 (53 + 12 / 54 + 12: the oracle's 54 / 55 items less the one on the unused map 111).
 * Besides the corpus: patched copies of the dump (a trainer script unlocated, the hidden shape broken), the row
 * region bits, an independent brute-force recount of `shared`, the overflow guard and the layout guards.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbmaplist1_test.c source/gb_maplist1.c source/rom_gbmap.c source/obj_group.c source/obj_role.c \
 *      -o /tmp/hgbml1 && /tmp/hgbml1
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "gb_maplist1.h"
#include "obj_group.h"
#include "obj_role.h"

#define ROMS "/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms/gb"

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

typedef struct {
  const char* file;
  int maps, items, hidden, hitems, hcoins, people, people_tr, trainers, located, unknown;
  int grp[OG_GROUPS];   /* B509: People rows per group */
  int fixed;            /* B509-L2: FIXED extras over every map */
  uint16_t give_item, give_mon;   /* B514-G1: the .sym addresses of GiveItem / GivePokemon (pokered.sym 3e2e/3e48, pokeyellow.sym 3e3f/3e59) */
  uint32_t xhash;       /* B514-G1: FNV-1a of every extras row (all maps), captured at a014e366 before the frame change */
} Want;
static const Want WANT[] = {
  { "Red.gb",    223, 104, 65, 53, 12, 122, 53, 346, 322, 24, { 80, 8, 14, 0, 20 }, 399, 0x3e2e, 0x3e48, 0x978d260cu },
  { "Yellow.gb", 224, 108, 66, 54, 12, 125, 49, 341, 317, 24, { 84, 9, 14, 0, 18 }, 418, 0x3e3f, 0x3e59, 0x5e05b33du },
};
#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static uint8_t g_scratch[ROM_GBMAP_SCRATCH_MIN];
static uint8_t g_arena[40000] __attribute__((aligned(4)));

typedef struct { int maps, items, hidden, hitems, hcoins, people, people_tr, trainers, located, unknown, nrows; } Got;

static int scan(const Mem* m, GbMl1* L, RomGbMap1* g, RomGbMap1X* x, bool yellow) {
  if (!rgm1_open(g, rd_mem, (void*)m, m->len, g_scratch, sizeof g_scratch)) return -2;
  if (!rgm1x_open(x, g, g_scratch, sizeof g_scratch)) return -2;
  if (!gbml1_layout(L, g_arena, sizeof g_arena)) return -2;
  gbml1_set_game(L, yellow);
  return gbml1_scan(g, x, L, NULL, NULL);
}

static Got tally(const GbMl1* L) {
  Got t; memset(&t, 0, sizeof t);
  t.nrows = L->nrows; t.maps = L->nmaps;
  for (int i = 0; i < L->nrows; i++) {
    const MlRow* r = &L->rows[i];
    switch (ML_ROW_LIST(r)) {
      case ML_LIST_ITEMS: t.items++; break;
      case ML_LIST_HIDDEN:
        t.hidden++;
        if (ML_ROW_FS(r) == GBML1_FS_HIDDEN_ITEM) t.hitems++; else if (ML_ROW_FS(r) == GBML1_FS_HIDDEN_COIN) t.hcoins++;
        break;
      case ML_LIST_PEOPLE:
        t.people++;
        for (int j = 0; j < L->nrows; j++)
          if (ML_ROW_LIST(&L->rows[j]) == ML_LIST_TRAINERS && L->rows[j].map == r->map && L->rows[j].idx == r->idx) { t.people_tr++; break; }
        break;
      case ML_LIST_TRAINERS:
        t.trainers++;
        if (ML_ROW_FS(r) == GBML1_FS_UNKNOWN) t.unknown++; else if (ML_ROW_FS(r) == GBML1_FS_EVENT) t.located++;
        break;
    }
  }
  return t;
}

static void test_game(const Want* w) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, w->file);
  Mem m = load_file(path);
  if (!m.buf) { printf("SKIP (no %s)\n", path); return; }
  g_ran++;
  const char* who = w->file;
  GbMl1 L; RomGbMap1 g; RomGbMap1X x;
  const bool yellow = strcmp(w->file, "Yellow.gb") == 0;
  int n = scan(&m, &L, &g, &x, yellow);
  chk(who, "gbml1_is_yellow tells the two ROMs apart (the map-table length)", gbml1_is_yellow(&g) == yellow && !gbml1_is_yellow(NULL));
  chk(who, "scan ok", n > 0);
  Got t = tally(&L);
  chk(who, "row count = sum of the lists", n == t.nrows && n == w->items + w->hidden + w->people + w->trainers);
  chk(who, "maps", t.maps == w->maps);
  chk(who, "items", t.items == w->items && gbml1_count(&L, ML_LIST_ITEMS) == w->items);
  chk(who, "hidden", t.hidden == w->hidden && gbml1_count(&L, ML_LIST_HIDDEN) == w->hidden);
  chk(who, "hidden items (region 2) and coins (region 3)", t.hitems == w->hitems && t.hcoins == w->hcoins);
  chk(who, "people", t.people == w->people && gbml1_count(&L, ML_LIST_PEOPLE) == w->people);
  chk(who, "people that are a trainer's own hide flag", t.people_tr == w->people_tr);
  chk(who, "trainers", t.trainers == w->trainers && gbml1_count(&L, ML_LIST_TRAINERS) == w->trainers);
  chk(who, "trainers located", t.located == w->located);
  chk(who, "trainers unknown", t.unknown == w->unknown && gbml1_count_unknown(&L, ML_LIST_TRAINERS) == w->unknown);
  chk(who, "nothing dropped out of its region", L.flag_oob == 0);
  printf("  [%s] rows %d maps %d items %d hidden %d (items %d coins %d) people %d (trainer toggles %d) trainers %d (located %d unknown %d)\n",
         who, n, t.maps, t.items, t.hidden, t.hitems, t.hcoins, t.people, t.people_tr, t.trainers, t.located, t.unknown);

  /* row invariants + an independent brute-force recount of `shared` */
  int bad_region = 0, bad_flag = 0, bad_shared = 0, bad_unknown = 0, bad_class = 0, bad_map = 0;
  for (int i = 0; i < L.nrows; i++) {
    const MlRow* r = &L.rows[i];
    unsigned fs = ML_ROW_FS(r), list = (unsigned)ML_ROW_LIST(r);
    if (ML_ROW_CLASS(r) != ML_C_PLAIN) bad_class++;
    if (r->map >= L.nmaps) bad_map++;
    if (list == ML_LIST_ITEMS && fs != GBML1_FS_TOGGLE) bad_region++;
    if (list == ML_LIST_PEOPLE && fs != GBML1_FS_TOGGLE) bad_region++;
    if (list == ML_LIST_HIDDEN && fs != GBML1_FS_HIDDEN_ITEM && fs != GBML1_FS_HIDDEN_COIN) bad_region++;
    if (list == ML_LIST_TRAINERS && fs != GBML1_FS_EVENT && fs != GBML1_FS_UNKNOWN) bad_region++;
    if (fs == GBML1_FS_UNKNOWN) { if (r->flag != 0) bad_unknown++; if (r->shared != 0) bad_shared++; continue; }
    unsigned lim = fs == GBML1_FS_EVENT ? 2560u : fs == GBML1_FS_TOGGLE ? 256u : fs == GBML1_FS_HIDDEN_ITEM ? 112u : 16u;
    if (r->flag >= lim) bad_flag++;
    int same = 0;
    for (int j = 0; j < L.nrows; j++) if (j != i && ML_ROW_FS(&L.rows[j]) == fs && L.rows[j].flag == r->flag) same++;
    if (r->shared != (uint8_t)(same > 255 ? 255 : same)) bad_shared++;
  }
  /* B509: the People group rides in spare (never in pack bits 5-7: that is the flag region), from the object's own sprite
   * byte through og_group, re-read here independently; the other lists keep spare 0; boulders are Trees */
  {
    int gc[OG_GROUPS] = { 0 }, bad_grp = 0, bad_spare0 = 0, bad_fs = 0, boulders = 0, boulders_trees = 0, nonpeople_grp = 0;
    const int tab = yellow ? OG_T_YELLOW : OG_T_RB;
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) { if (r->spare) bad_spare0++; continue; }
      GbMap1Header h; GbMap1Objects ob;
      int want = (rgm1_header(&g, L.maps[r->map].num, &h) && rgm1_objects(&g, &h, &ob) && r->idx < ob.nobjs) ? og_group(tab, ob.obj[r->idx].raw[0], false) : -1;
      if (want != GBML1_ROW_GROUP(r)) bad_grp++;
      if (ML_ROW_FS(r) != GBML1_FS_TOGGLE) bad_fs++;                 /* the group left the flag region alone */
      if (GBML1_ROW_GROUP(r) < OG_GROUPS) gc[GBML1_ROW_GROUP(r)]++;
      if (want >= 0 && ob.obj[r->idx].raw[0] == (yellow ? 0x49 : 0x3F)) { boulders++; if (GBML1_ROW_GROUP(r) == OG_TREES) boulders_trees++; }
      if (GBML1_ROW_GROUP(r) != OG_PEOPLE) nonpeople_grp++;
    }
    printf("  [%s] people groups: people %d pokemon %d trees %d dolls %d other %d (boulders %d)\n", who, gc[0], gc[1], gc[2], gc[3], gc[4], boulders);
    chk(who, "every People row's spare == og_group(its sprite)", bad_grp == 0);
    chk(who, "a People row's flag region stays FS_TOGGLE whatever its group", bad_fs == 0 && nonpeople_grp > 0);
    chk(who, "non-People rows keep spare 0", bad_spare0 == 0);
    chk(who, "boulders are Trees, not People", boulders > 0 && boulders == boulders_trees);
    chk(who, "count_kind adds up", gbml1_count_kind(&L, ML_LIST_PEOPLE, 0) == w->people &&
        gbml1_count_kind(&L, ML_LIST_PEOPLE, 1) + gbml1_count_kind(&L, ML_LIST_PEOPLE, 2) + gbml1_count_kind(&L, ML_LIST_PEOPLE, 3) +
        gbml1_count_kind(&L, ML_LIST_PEOPLE, 4) + gbml1_count_kind(&L, ML_LIST_PEOPLE, 5) == w->people);
    for (int k = 0; k < OG_GROUPS; k++) chk(who, "group count == pin", gc[k] == w->grp[k]);
  }
  /* B513-N: every People row keeps its sprite (bit 8 | the object's own byte, re-read independently), so the list prints a role
   * name instead of "Person N"; the Viridian City rows are recorded below. */
  {
    int bad_pid = 0, noname = 0, viridian = 0, viridian_named = 0;
    const int tab = yellow ? OG_T_YELLOW : OG_T_RB;
    char nm[32];
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) continue;
      GbMap1Header h; GbMap1Objects ob;
      if (!(rgm1_header(&g, L.maps[r->map].num, &h) && rgm1_objects(&g, &h, &ob) && r->idx < ob.nobjs)) { bad_pid++; continue; }
      if (r->id != (uint16_t)(0x100u | ob.obj[r->idx].raw[0])) bad_pid++;
      const bool ok = or_gb_person_name(tab, &L.maps[r->map], r, nm, sizeof nm);
      if (!ok) { noname++; printf("  [%s] no role: map %u obj %u sprite %02X\n", who, (unsigned)L.maps[r->map].num, (unsigned)r->idx, (unsigned)ob.obj[r->idx].raw[0]); }
      if (L.maps[r->map].num == 1) { viridian++; if (ok) viridian_named++; printf("  [%s] Viridian People row obj %u sprite %02X -> '%s'\n", who, (unsigned)r->idx, (unsigned)ob.obj[r->idx].raw[0], ok ? nm : "(Person N)"); }
    }
    printf("  [%s] people rows without a role name %d; Viridian rows %d (named %d)\n", who, noname, viridian, viridian_named);
    chk(who, "every People row's id == 0x100 | its object's sprite byte", bad_pid == 0);
    chk(who, "Viridian City People rows all print a role name", viridian > 0 && viridian == viridian_named);
  }
  chk(who, "regions per list", bad_region == 0);
  chk(who, "flags inside their region", bad_flag == 0);
  chk(who, "unknown trainers carry flag 0 and shared 0", bad_unknown == 0);
  chk(who, "shared = the other rows with the same region+flag", bad_shared == 0);
  chk(who, "class plain, map index in the table", bad_class == 0 && bad_map == 0);
  {
    int prev = -1, up = 1, g0 = 1;
    for (int i = 0; i < L.nmaps; i++) { if ((int)L.maps[i].num <= prev) up = 0; prev = L.maps[i].num; if (L.maps[i].group != 0 || L.maps[i].section != 0) g0 = 0; }
    chk(who, "map table: ascending ids, group 0", up && g0);
    int has62 = 0, has69 = 0;
    for (int i = 0; i < L.nmaps; i++) { if (L.maps[i].num == 62) has62 = 1; if (L.maps[i].num == 69) has69 = 1; }
    chk(who, "an alias id keeps the lowest id only", has62 && !has69);
  }
  {
    int ok = 1;
    for (uint32_t i = 0; i < ML_MASK_BYTES; i++) if (L.mask[i]) ok = 0;
    chk(who, "mask zeroed", ok);
  }

  /* B509-L2: this map's extras: a toggle-less object that is no trainer and no real item ball -> a FIXED row, region UNKNOWN, flag 0 */
  {
    int total = 0, bad = 0, more_all = 0, nrows0 = (int)L.nrows;
    uint32_t xh = 2166136261u;
    for (int mi = 0; mi < (int)L.nmaps; mi++) {
      int more = -1, ne = gbml1_map_extras(&g, &x, &L, mi, &more);
      if (ne < 0 || more < 0 || (int)L.nrows != nrows0) bad++;
      more_all += more;
      GbMap1Header h; GbMap1Objects ob;
      bool have = rgm1_header(&g, L.maps[mi].num, &h) && rgm1_objects(&g, &h, &ob);
      for (int k = 0; k < ne; k++) {
        const MlRow* r = &L.rows[nrows0 + k];
        if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || ML_ROW_CLASS(r) != ML_C_FIXED || ML_ROW_FS(r) != GBML1_FS_UNKNOWN || r->flag != 0 || r->map != mi) bad++;
        if (!have || r->idx >= ob.nobjs || ob.obj[r->idx].kind == GBMAP1_OBJ_TRAINER ||
            (ob.obj[r->idx].kind == GBMAP1_OBJ_ITEM && ob.obj[r->idx].raw[6] != 0) ||
            (int)r->spare != og_group(yellow ? OG_T_YELLOW : OG_T_RB, ob.obj[r->idx].raw[0], false) ||
            r->id != (uint16_t)(0x100u | ob.obj[r->idx].raw[0])) bad++;   /* B513-N: the extras row keeps its sprite too */
      }
      /* none of them is a scanned row of the same (map, idx) */
      for (int k = 0; k < ne; k++)
        for (int j = 0; j < nrows0; j++)
          if (L.rows[j].map == mi && L.rows[j].idx == L.rows[nrows0 + k].idx && ML_ROW_LIST(&L.rows[j]) != ML_LIST_HIDDEN &&
              ML_ROW_LIST(&L.rows[j]) != ML_LIST_TRAINERS) bad++;
      for (int k = 0; k < ne; k++) {
        const uint8_t* rb = (const uint8_t*)&L.rows[nrows0 + k];
        for (unsigned q = 0; q < sizeof(MlRow); q++) { xh ^= rb[q]; xh *= 16777619u; }
      }
      xh ^= (uint32_t)(more + 1); xh *= 16777619u;
      total += ne;
    }
    printf("  [%s] extras hash 0x%08x\n", who, (unsigned)xh);
    chk(who, "extras rows + left-out counts identical to the a014e366 baseline (hash)", xh == w->xhash);
    printf("  [%s] FIXED extras over all maps: %d (left out %d)\n", who, total, more_all);
    chk(who, "extras: FIXED, region UNKNOWN, flag 0, no toggle, no trainer, no ball, group from the sprite", bad == 0);
    chk(who, "extras total pinned", total == w->fixed);
    chk(who, "extras leave the header's rows alone", (int)L.nrows == nrows0);
  }

  /* B514-G1 (S3): the give routines, located lazily by the first gbml1_map_extras call, exactly once in bank 0 */
  {
    static const uint8_t PI[15] = { 0x78, 0xEA, 0, 0, 0xEA, 0, 0, 0x79, 0xEA, 0, 0, 0x21, 0, 0, 0xCD };
    static const uint8_t PM[10] = { 0x78, 0xEA, 0, 0, 0x79, 0xEA, 0, 0, 0xAF, 0xEA };
    static const uint8_t WI[15] = { 1, 1, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1 }, WM[10] = { 1, 1, 0, 0, 1, 1, 0, 0, 1, 1 };
    int hi0 = 0, hm0 = 0, hmall = 0;                         /* independent brute-force hit counts: bank 0 / whole ROM */
    for (uint32_t o = 0; o + 10u <= m.len; o++) {
      int mi2 = 1, mm = 1;
      for (int k = 0; k < 10 && mm; k++) if (WM[k] && m.buf[o + k] != PM[k]) mm = 0;
      for (int k = 0; k < 15 && mi2; k++) if (o + 15u > m.len || (WI[k] && m.buf[o + k] != PI[k])) mi2 = 0;
      if (mm) { hmall++; if (o < 0x4000u) hm0++; }
      if (mi2 && o < 0x4000u) hi0++;
    }
    chk(who, "give shapes: GiveItem once in bank 0, GivePokemon once in bank 0 but 3x in the ROM (the bank limit matters)", hi0 == 1 && hm0 == 1 && hmall == 3);
    GbMl1 L9; RomGbMap1 g9; RomGbMap1X x9;
    chk(who, "give: relayout", scan(&m, &L9, &g9, &x9, yellow) > 0 && L9.give_item == 0 && L9.give_mon == 0);
    (void)gbml1_map_extras(&g9, &x9, &L9, 0, NULL);
    printf("  [%s] GiveItem 0x%04x GivePokemon 0x%04x\n", who, L9.give_item, L9.give_mon);
    chk(who, "give: located = the .sym addresses, bank 0", L9.give_item == w->give_item && L9.give_mon == w->give_mon);
    uint16_t gi = 1, gm = 1; uint8_t sc[64];
    chk(who, "give: any chunk size >= 30 finds the same (the overlap)", rgm1x_give_locate(&x9, sc, 30, &gi, &gm) && gi == w->give_item && gm == w->give_mon);
    chk(who, "give: guards", !rgm1x_give_locate(&x9, sc, 29, &gi, &gm) && !rgm1x_give_locate(NULL, sc, 64, &gi, &gm) && !rgm1x_give_locate(&x9, NULL, 64, &gi, &gm));
    for (uint32_t ln = 31; ln <= 63; ln += 3) { gi = gm = 1; if (!rgm1x_give_locate(&x9, sc, ln, &gi, &gm) || gi != w->give_item || gm != w->give_mon) chk(who, "give: chunk sweep", 0); }
    chk(who, "give: the located pair is not 0xFFFF / 0", L9.give_item != 0xFFFFu && L9.give_mon != 0xFFFFu && L9.give_item && L9.give_mon);
  }

  /* the progress callback fires once per map id */
  {
    GbMl1 L2; int dummy = 0;
    chk(who, "relayout ok", gbml1_layout(&L2, g_arena, sizeof g_arena));
    int rows2 = gbml1_scan(&g, &x, &L2, NULL, &dummy);
    chk(who, "a second scan gives the same rows", rows2 == n);
  }

  /* overflow: a row cap lower than the real count -> -1, nothing past the cap written */
  {
    GbMl1 L3;
    gbml1_layout(&L3, g_arena, sizeof g_arena);
    L3.rowcap = 100;
    memset(&L3.rows[100], 0xA5, sizeof(MlRow));
    int r = gbml1_scan(&g, &x, &L3, NULL, NULL);
    const uint8_t* canary = (const uint8_t*)&L3.rows[100];
    int intact = 1;
    for (unsigned i = 0; i < sizeof(MlRow); i++) if (canary[i] != 0xA5) intact = 0;
    chk(who, "overflow returns -1", r == -1);
    chk(who, "nothing written past the cap", intact && L3.nrows <= 100);
  }

  /* guards */
  {
    GbMl1 L4;
    uint8_t tiny[2048] __attribute__((aligned(4)));
    chk(who, "layout: too small", !gbml1_layout(&L4, tiny, sizeof tiny));
    chk(who, "layout: misaligned", !gbml1_layout(&L4, g_arena + 1, sizeof g_arena - 1));
    chk(who, "layout: null", !gbml1_layout(&L4, NULL, 0));
    memset(&L4, 0, sizeof L4);
    chk(who, "scan: not laid out", gbml1_scan(&g, &x, &L4, NULL, NULL) == -1);
    GbMl1 L5; gbml1_layout(&L5, g_arena, sizeof g_arena);
    RomGbMap1X xbad = x; xbad.ok = 0;
    chk(who, "scan: locators down", gbml1_scan(&g, &xbad, &L5, NULL, NULL) == -1);
    chk(who, "count of null", gbml1_count(NULL, ML_LIST_ITEMS) == 0 && gbml1_count_unknown(NULL, ML_LIST_TRAINERS) == 0);
  }

  /* patched copies of the dump */
  uint8_t* orig = (uint8_t*)malloc(m.len);
  memcpy(orig, m.buf, m.len);
  {
    /* (1) hidden shape broken (the item routine's `call`): scan still runs, Hidden empty, every trainer unknown */
    m.buf[x.hitem_fn + 3u] ^= 0x01;
    GbMl1 L6; RomGbMap1 g6; RomGbMap1X x6;
    int r = scan(&m, &L6, &g6, &x6, yellow);
    Got t6 = tally(&L6);
    chk(who, "no hidden tables: scan ok", r > 0 && x6.ok && !x6.hid_ok);
    chk(who, "no hidden tables: Hidden empty, all trainers unknown, the rest unchanged",
        t6.hidden == 0 && t6.unknown == w->trainers && t6.located == 0 && t6.items == w->items && t6.people == w->people && t6.trainers == w->trainers);
    memcpy(m.buf, orig, m.len);
  }
  {
    /* (2) one trainer's header load removed: that trainer alone becomes unknown */
    int done = 0;
    for (uint32_t id = 0; id < g.num_maps && !done; id++) {
      GbMap1Header hdr; GbMap1Objects ob;
      if (!rgm1_header(&g, (uint8_t)id, &hdr) || !rgm1_objects(&g, &hdr, &ob)) continue;
      uint8_t p[2];
      if (!rd_mem(&m, hdr.hdr_off + 5u, p, 2)) continue;
      uint32_t tp = (hdr.bank * 0x4000u) + (uint32_t)((p[0] | (p[1] << 8)) - 0x4000u);
      for (uint8_t k = 0; k < ob.nobjs && !done; k++) {
        if (ob.obj[k].kind != GBMAP1_OBJ_TRAINER) continue;
        uint8_t tid = (uint8_t)(ob.obj[k].raw[5] & 0x3F);
        uint16_t f;
        if (!rgm1x_trainer_flag(&x, &hdr, tid, &f)) continue;
        uint8_t sp2[2];
        rd_mem(&m, tp + 2u * (uint32_t)(tid - 1u), sp2, 2);
        uint32_t so = hdr.bank * 0x4000u + (uint32_t)((sp2[0] | (sp2[1] << 8)) - 0x4000u);
        m.buf[so + 1u] = 0x00;                     /* the prologue's `ld hl` opcode */
        done = 1;
      }
    }
    chk(who, "found a trainer script with a single header load", done);
    GbMl1 L7; RomGbMap1 g7; RomGbMap1X x7;
    int r = scan(&m, &L7, &g7, &x7, yellow);
    Got t7 = tally(&L7);
    chk(who, "one trainer unlocated: exactly one more unknown, rows unchanged",
        r == n && t7.unknown == w->unknown + 1 && t7.located == w->located - 1 && t7.trainers == w->trainers && t7.people == w->people);
    memcpy(m.buf, orig, m.len);
  }
  {
    /* (3) a toggle entry's map byte moved to another map: that item ball loses its flag (its row goes) */
    uint32_t to = x.toggle_off;
    int moved = 0;
    for (uint32_t i = 0; i < 255 && !moved; i++) {
      if (orig[to + i * 3u] == 0xFF) break;
      if (orig[to + i * 3u] == 1) { m.buf[to + i * 3u] = 0xFE; moved = 1; }     /* map 1 (Route 2... ): some object loses its hide flag */
    }
    GbMl1 L8; RomGbMap1 g8; RomGbMap1X x8;
    int r = scan(&m, &L8, &g8, &x8, yellow);
    chk(who, "a toggle entry removed: one row fewer", moved && r == n - 1);
    memcpy(m.buf, orig, m.len);
  }
  free(orig);
  free(m.buf);
}

int main(void) {
  for (int i = 0; i < N(WANT); i++) test_game(&WANT[i]);
  printf("host_gbmaplist1_test: %d checks, %d failed, %d ROM(s) exercised\n", g_check, g_fail, g_ran);
  if (g_ran == 0) { printf("(no corpus found -- SKIPPED, not a pass)\n"); return 0; }
  return g_fail ? 1 : 0;
}

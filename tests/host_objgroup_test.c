/* B509-L1 pins: object groups, daily GIFT rows, FIXED class, ml_map_extras, the ML_SW kinds, ml_tab_next.
 * Pure checks always run; the ROM checks run on each ROM given (a missing ROM SKIPs them).
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_objgroup_test.c source/rom_script.c source/rom_map.c \
 *      source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/ml_tabs.c source/data_tables.c \
 *      source/gen3_flags.c source/gen3_items.c -o /tmp/hog && /tmp/hog <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "rom_maplist.h"
#include "pdna_maplist.h"
#include "gen3_flags.h"
#include "rom_gift.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}
static bool flag_none(void* ctx, uint16_t flag) { (void)ctx; (void)flag; return false; }
static bool flag_all(void* ctx, uint16_t flag) { (void)ctx; (void)flag; return true; }

/* ---- pure: the id tables ---- */
static void test_tables(void) {
  /* a person id, an invisible object, and the ends of the id space of every family */
  for (int t = 0; t < OG_TABLES; t++) {
    CHECK(og_gfx_count(t) > 0, "table %d has a size", t);
    CHECK(og_group(t, 0, false) == OG_PEOPLE, "table %d: id 0 is a person", t);
    CHECK(og_group(t, 0, true) == OG_OTHER, "table %d: invisible gives Other", t);
    CHECK(og_group(t, 100000u, false) == OG_PEOPLE, "table %d: an id past the table is a person", t);
  }
  CHECK(og_gfx_count(OG_T_EMERALD) == 239 && og_gfx_count(OG_T_RUBY) == 218 && og_gfx_count(OG_T_FRLG) == 152 &&
        og_gfx_count(OG_T_RB) == 73 && og_gfx_count(OG_T_YELLOW) == 83 && og_gfx_count(OG_T_GS) == 146 &&
        og_gfx_count(OG_T_CRYSTAL) == 153, "og_gfx_count sizes");
  CHECK(og_gfx_count(-1) == 0 && og_gfx_count(OG_TABLES) == 0, "og_gfx_count unknown table");
  CHECK(og_group(-1, 5, false) == OG_PEOPLE && og_group(OG_TABLES, 5, false) == OG_PEOPLE, "unknown table: person");
  CHECK(og_group_inanimate(true) == OG_OTHER && og_group_inanimate(false) == OG_PEOPLE, "hack fallback");
  CHECK(!strcmp(og_group_name(OG_TREES), "trees") && !strcmp(og_group_name(OG_GROUPS), "?") && !strcmp(og_group_name(-1), "?"), "names");
  /* every group appears somewhere in every family (a table that lost a group would fail here) */
  for (int t = 0; t < OG_TABLES; t++) {
    int seen[OG_GROUPS] = {0};
    for (unsigned g = 0; g < og_gfx_count(t); g++) seen[og_group(t, g, false)]++;
    CHECK(seen[OG_PEOPLE] > 0 && seen[OG_POKEMON] > 0, "table %d lists people and pokemon (%d/%d)", t, seen[0], seen[1]);
    if (t != OG_T_RB && t != OG_T_YELLOW) CHECK(seen[OG_TREES] > 0, "table %d lists trees", t);
  }
}

/* ---- pure: the tab ring ---- */
static void test_tabs(void) {
  uint16_t all[PDNA_ML_TABS], some[PDNA_ML_TABS] = {0}, none[PDNA_ML_TABS] = {0};
  for (int i = 0; i < PDNA_ML_TABS; i++) all[i] = 5;
  CHECK(PDNA_ML_TABS == 8, "eight tabs");
  CHECK(ml_tab_list(0) == 0 && ml_tab_list(1) == 1 && ml_tab_list(2) == 2 && ml_tab_list(3) == 3 && ml_tab_list(7) == 3, "tab lists");
  CHECK(ml_tab_kind(0) == 0 && ml_tab_kind(2) == 0 && ml_tab_kind(3) == 1 && ml_tab_kind(7) == 5, "tab kinds");
  CHECK(ml_tab_list(-1) == -1 && ml_tab_list(8) == -1 && ml_tab_kind(-1) == 0 && ml_tab_kind(8) == 0, "tab bounds");
  CHECK(ml_tab_next(0, 1, all) == 1 && ml_tab_next(7, 1, all) == 0 && ml_tab_next(0, -1, all) == 7 && ml_tab_next(3, -1, all) == 2, "ring wraps");
  some[0] = 3; some[3] = 4; some[6] = 1;
  CHECK(ml_tab_next(0, 1, some) == 3 && ml_tab_next(3, 1, some) == 6 && ml_tab_next(6, 1, some) == 0, "empty tabs skipped forward");
  CHECK(ml_tab_next(0, -1, some) == 6 && ml_tab_next(6, -1, some) == 3 && ml_tab_next(3, -1, some) == 0, "empty tabs skipped back");
  CHECK(ml_tab_next(3, 1, none) == 3 && ml_tab_next(3, -1, none) == 3, "all empty stays");
  CHECK(ml_tab_next(-1, 1, all) == 0 && ml_tab_next(8, 1, all) == 0 && ml_tab_next(0, 0, all) == 0 && ml_tab_next(0, 2, all) == 0 &&
        ml_tab_next(0, 1, 0) == 0, "bad input gives 0");
}

/* ---- pure: rom_script_daily_gate on a synthetic script image ---- */
static uint8_t g_img[0x1000];
static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  (void)ctx; if (off + len > sizeof g_img) return false; memcpy(dst, g_img + off, len); return true;
}
static void put_cf(uint32_t at, uint16_t f) { g_img[at] = 0x2B; g_img[at + 1] = (uint8_t)f; g_img[at + 2] = (uint8_t)(f >> 8); }
static void put_ptr(uint32_t at, uint8_t op, uint32_t target) {
  g_img[at] = op; uint32_t a = 0x08000000u + target; for (int i = 0; i < 4; i++) g_img[at + 1 + i] = (uint8_t)(a >> (8 * i));
}
static void test_gate(void) {
  RomCtx c; memset(&c, 0, sizeof c); c.read = mem_read; c.size = sizeof g_img; c.kind = ROM_EMERALD;
  RomScriptWin w; uint16_t fl = 0;
#define GATE(at) (memset(&w, 0, sizeof w), fl = 0, rom_script_daily_gate(&c, &w, 0x08000000u + (at), &fl))
  memset(g_img, 0, sizeof g_img); put_cf(0x100, 0x92D);
  CHECK(GATE(0x100) && fl == 0x92D, "gate: checkflag first");
  CHECK(!rom_script_daily_gate(0, &w, 0x08000100u, &fl) && !rom_script_daily_gate(&c, 0, 0x08000100u, &fl) && !rom_script_daily_gate(&c, &w, 0x08000100u, 0) &&
        !rom_script_daily_gate(&c, &w, 0x08002000u, &fl) && !rom_script_daily_gate(&c, &w, 0x100u, &fl), "gate: bad arguments / pointers");
  static const struct { uint8_t op; uint8_t len; } k_cond[] = { {0x1B,3},{0x1C,3},{0x1D,6},{0x1E,6},{0x1F,6},{0x20,9},{0x21,5},{0x22,5},
                                                                {0x46,5},{0x47,5},{0x48,3},{0x4A,5},{0x60,3},{0x7C,3} };
  for (unsigned i = 0; i < sizeof k_cond / sizeof k_cond[0]; i++) {
    memset(g_img, 0, sizeof g_img); g_img[0x100] = k_cond[i].op; put_cf(0x100 + k_cond[i].len, 0x92E);
    CHECK(!GATE(0x100), "gate: conditional 0x%02X before the checkflag gives false", k_cond[i].op);
  }
  memset(g_img, 0, sizeof g_img); put_cf(0x102, 0x930);                         /* two nops, then checkflag */
  CHECK(GATE(0x100) && fl == 0x930, "gate: walks past plain commands");
  memset(g_img, 0, sizeof g_img); put_cf(0x100 + 23, 0x931);
  CHECK(GATE(0x100) && fl == 0x931, "gate: the 24th command still counts");
  memset(g_img, 0, sizeof g_img); put_cf(0x100 + 24, 0x931);
  CHECK(!GATE(0x100), "gate: the 25th command is out of reach");
  memset(g_img, 0, sizeof g_img); put_ptr(0x100, 0x05, 0x200); put_cf(0x200, 0x92B);
  CHECK(GATE(0x100) && fl == 0x92B, "gate: follows goto");
  memset(g_img, 0, sizeof g_img); put_ptr(0x100, 0x04, 0x300); put_cf(0x105, 0xBBB); put_cf(0x300, 0xAAA);
  CHECK(GATE(0x100) && fl == 0xAAA, "gate: follows call into the callee");
  memset(g_img, 0, sizeof g_img); put_ptr(0x100, 0x04, 0x300); g_img[0x300] = 0x03; put_cf(0x105, 0x92C); g_img[0x301] = 0x02;
  CHECK(GATE(0x100) && fl == 0x92C, "gate: return resumes after the call");
  memset(g_img, 0, sizeof g_img); g_img[0x100] = 0x03;
  CHECK(!GATE(0x100), "gate: return with an empty stack");
  memset(g_img, 0, sizeof g_img); g_img[0x100] = 0x02; put_cf(0x101, 0x92C);
  CHECK(!GATE(0x100), "gate: end stops the walk");
  memset(g_img, 0, sizeof g_img); g_img[0x100] = 0x06; put_cf(0x101, 0x92C);
  CHECK(!GATE(0x100), "gate: goto_if stops the walk");
  for (int depth = 4; depth <= 5; depth++) {                                    /* call chain of `depth` calls, then a checkflag */
    memset(g_img, 0, sizeof g_img);
    for (int i = 0; i < depth; i++) put_ptr(0x100 + 0x10 * (unsigned)i, 0x04, 0x100 + 0x10 * (unsigned)(i + 1));
    put_cf(0x100 + 0x10 * (unsigned)depth, 0x92F);
    CHECK(GATE(0x100) == (depth == 4), "gate: a chain of %d calls", depth);
  }
#undef GATE
}

/* ---- pure: classes, kinds, switch words ---- */
static void test_kinds(void) {
  CHECK(ML_CLASSES == 8 && ML_C_GIFT == 6 && ML_C_FIXED == 7, "classes");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_GIFT, false) == ML_SW_GIFT_DAILY, "gift -> GIFT_DAILY");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_FIXED, false) == ML_SW_FIXED && ml_sw_kind(ML_LIST_PEOPLE, ML_C_FIXED, true) == ML_SW_FIXED, "fixed -> FIXED");
  CHECK(ML_SW_EXPLAIN_FROM == 8 && ML_SW_NO_TEMP == 8 && ML_SW_FIXED > ML_SW_NO_GATE && ML_SW_NO_GIFT == 12 &&
        ML_SW_GIFT_DAILY < ML_SW_EXPLAIN_FROM && ML_SW_GIFT_MON == 7 && ML_SW_FREE == 0, "renumbered kinds");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_TEMP, false) == ML_SW_NO_TEMP && ml_sw_kind(ML_LIST_PEOPLE, ML_C_RESET, false) == ML_SW_NO_RESET, "temp/reset still refused");
  CHECK(ml_state_word(ML_LIST_PEOPLE, ML_C_FIXED, false) == ml_state_word(ML_LIST_PEOPLE, ML_C_FIXED, true), "fixed word ignores the flag");
  CHECK(ml_state_word(ML_LIST_PEOPLE, ML_C_GIFT, true) != ml_state_word(ML_LIST_PEOPLE, ML_C_GIFT, false), "gift word follows the flag");
  CHECK(ml_state_word(ML_LIST_PEOPLE, ML_C_FIXED, false) != ml_state_word(ML_LIST_PEOPLE, ML_C_PLAIN, true), "fixed word is not 'hidden'");
  /* daily ranges: both bounds and the first value outside, per game */
  CHECK(ml_is_daily(ROM_EMERALD, 0x920) && ml_is_daily(ROM_EMERALD, 0x95F) && !ml_is_daily(ROM_EMERALD, 0x91F) && !ml_is_daily(ROM_EMERALD, 0x960), "Emerald daily bounds");
  CHECK(ml_is_daily(ROM_RUBY, 0x8C0) && ml_is_daily(ROM_RUBY, 0x8FF) && !ml_is_daily(ROM_RUBY, 0x8BF) && !ml_is_daily(ROM_RUBY, 0x900), "Ruby daily bounds");
  CHECK(ml_is_daily(ROM_SAPPHIRE, 0x8C0) && ml_is_daily(ROM_SAPPHIRE, 0x8FF) && !ml_is_daily(ROM_SAPPHIRE, 0x900), "Sapphire daily bounds");
  CHECK(!ml_is_daily(ROM_EMERALD, 0x8C0) && !ml_is_daily(ROM_RUBY, 0x920), "ranges are per game");
  CHECK(!ml_is_daily(ROM_FIRERED, 0x920) && !ml_is_daily(ROM_FIRERED, 0x8C0) && !ml_is_daily(ROM_LEAFGREEN, 0x930), "FRLG has no daily range");
  CHECK(ml_group_table(ROM_EMERALD) == OG_T_EMERALD && ml_group_table(ROM_RUBY) == OG_T_RUBY && ml_group_table(ROM_SAPPHIRE) == OG_T_RUBY &&
        ml_group_table(ROM_FIRERED) == OG_T_FRLG && ml_group_table(ROM_LEAFGREEN) == OG_T_FRLG, "group tables per ROM");
  /* the filter's kind */
  MlRow rw[6]; memset(rw, 0, sizeof rw);
  for (int i = 0; i < 6; i++) { rw[i].pack = (uint8_t)(ML_LIST_PEOPLE | (ML_C_PLAIN << 2) | ((i % 5) << 5)); rw[i].flag = (uint16_t)(0x100 + i); }
  MlFilterEnv env = { flag_none, 0 };
  MlFilter f; memset(&f, 0, sizeof f);
  uint16_t out[8];
  CHECK(ml_filter(rw, 6, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 6, "kind 0 keeps every group");
  f.kind = ML_KIND_PEOPLE;  CHECK(ml_filter(rw, 6, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 2, "kind People keeps groups 0 (rows 0,5)");
  f.kind = ML_KIND_TREES;   CHECK(ml_filter(rw, 6, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 1 && out[0] == 2, "kind Trees keeps row 2");
  f.kind = ML_KIND_OTHER;   CHECK(ml_filter(rw, 6, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 1 && out[0] == 4, "kind Other keeps row 4");
  CHECK(ml_count_kind(rw, 6, ML_LIST_PEOPLE, ML_KIND_ANY) == 6 && ml_count_kind(rw, 6, ML_LIST_PEOPLE, ML_KIND_PEOPLE) == 2 &&
        ml_count_kind(rw, 6, ML_LIST_PEOPLE, ML_KIND_DOLLS) == 1 && ml_count_kind(rw, 6, ML_LIST_ITEMS, ML_KIND_ANY) == 0, "ml_count_kind");
  /* a FIXED row is never "done", always "open"; its flag is inert */
  MlRow fx; memset(&fx, 0, sizeof fx);
  fx.pack = (uint8_t)(ML_LIST_PEOPLE | (ML_C_FIXED << 2)); fx.flag = ML_FIXED_FLAG;
  f.kind = 0; f.show = ML_SHOW_DONE; CHECK(ml_filter(&fx, 1, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 0, "FIXED never matches Done");
  { MlFilterEnv all = { flag_all, 0 };
    f.show = ML_SHOW_DONE; CHECK(ml_filter(&fx, 1, ML_LIST_PEOPLE, &f, -1, &all, out, 8) == 0, "FIXED is not Done even when its flag reads set");
    f.show = ML_SHOW_OPEN; CHECK(ml_filter(&fx, 1, ML_LIST_PEOPLE, &f, -1, &all, out, 8) == 1, "FIXED stays Open when its flag reads set"); }
  { static uint8_t sb1[16000]; memset(sb1, 0xFF, sizeof sb1);                   /* every real flag set: the FIXED flag still reads clear */
    CHECK(ML_FIXED_FLAG >= 2400 && !pk_flag_get(sb1, PK_EMERALD, ML_FIXED_FLAG) && !pk_flag_get(sb1, PK_RS, ML_FIXED_FLAG) &&
          !pk_flag_get(sb1, PK_FRLG, ML_FIXED_FLAG), "FIXED flag is outside every flag table");
    memset(sb1, 0, sizeof sb1); pk_flag_set(sb1, PK_EMERALD, ML_FIXED_FLAG, true);
    int any = 0; for (unsigned i = 0; i < sizeof sb1; i++) any |= sb1[i];
    CHECK(!any, "pk_flag_set ignores the FIXED flag"); }
  f.show = ML_SHOW_OPEN;             CHECK(ml_filter(&fx, 1, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 1, "FIXED matches Open");
  f.show = 0; f.opt = 2;             CHECK(ml_filter(&fx, 1, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 1, "FIXED counts as 'fixed'");
  f.opt = 1;                         CHECK(ml_filter(&fx, 1, ML_LIST_PEOPLE, &f, -1, &env, out, 8) == 0, "FIXED is not 'switchable'");
}

/* ---- ROM checks ---- */
typedef struct { int g[OG_GROUPS]; } Gc;
static const Gc k_groups[5] = {   /* Emerald, Ruby, Sapphire, FireRed, LeafGreen: People-list rows per group */
  {{224, 29, 137, 2, 37}}, {{170, 13, 137, 1, 29}}, {{170, 13, 137, 1, 29}}, {{116, 16, 162, 1, 24}}, {{116, 16, 162, 1, 24}} };
typedef struct { int map_g, map_n, idx; uint16_t flag; } Daily;
static const Daily k_daily_E[7] = {   /* Emerald whole-game daily rows, in scan order */
  {0,5,15,0x92F}, {0,26,16,0x92C}, {0,29,13,0x92B}, {0,35,22,0x92E}, {17,1,2,0x930}, {31,0,0,0x92D}, {31,0,1,0x931} };
static const Daily k_daily_R[7] = {
  {0,5,15,0x8CF}, {0,26,16,0x8CC}, {0,29,13,0x8CB}, {0,35,22,0x8CE}, {17,1,2,0x8D0}, {31,0,0,0x8CD}, {31,0,1,0x8D1} };

static int map_index(const MlMap* m, int nm, int g, int n) {
  for (int i = 0; i < nm; i++) if (m[i].group == g && m[i].num == n) return i;
  return -1;
}

static void test_rom(const char* path, int which, uint8_t* buf) {
  FILE* f = fopen(path, "rb"); if (!f) return;
  RomCtx c; fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  if (!rom_open(&c, file_read, f, sz)) { fclose(f); return; }
  const char* nm = which == 0 ? "Emerald" : which == 1 ? "Ruby" : which == 2 ? "Sapphire" : which == 3 ? "FireRed" : "LeafGreen";
  printf("%s\n", nm);
  CHECK(ml_scan(&c, buf, ML_BORROW_BYTES, 0, 0) > 0, "%s scan", nm);
  int n = 0, nmap = 0;
  const MlRow* r = ml_rows(&c, buf, &n); const MlMap* m = ml_maps(&c, buf, &nmap);
  int cnt[OG_GROUPS] = {0}, gifts = 0, fixed = 0, bad = 0;
  for (int i = 0; i < n; i++) {
    int g = ML_ROW_GROUP(&r[i]);
    if (g >= OG_GROUPS) bad++;
    if (ML_ROW_LIST(&r[i]) == ML_LIST_PEOPLE) cnt[g]++; else if (g) bad++;
    if (ML_ROW_CLASS(&r[i]) == ML_C_GIFT) gifts++;
    if (ML_ROW_CLASS(&r[i]) == ML_C_FIXED) fixed++;
  }
  CHECK(bad == 0, "%s: %d rows with a bad group", nm, bad);
  CHECK(!memcmp(cnt, k_groups[which].g, sizeof cnt), "%s groups %d/%d/%d/%d/%d want %d/%d/%d/%d/%d", nm, cnt[0], cnt[1], cnt[2], cnt[3], cnt[4],
        k_groups[which].g[0], k_groups[which].g[1], k_groups[which].g[2], k_groups[which].g[3], k_groups[which].g[4]);
  CHECK(fixed == 0, "%s: the whole-game scan has no FIXED rows (%d)", nm, fixed);
  /* the daily table */
  if (which <= 2) {
    const Daily* d = which == 0 ? k_daily_E : k_daily_R;
    CHECK(gifts == 7, "%s: %d daily rows want 7", nm, gifts);
    int k = 0;
    for (int i = 0; i < n; i++) if (ML_ROW_CLASS(&r[i]) == ML_C_GIFT && k < 7) {
      const MlMap* mm = &m[r[i].map];
      CHECK(mm->group == d[k].map_g && mm->num == d[k].map_n && r[i].idx == d[k].idx && r[i].flag == d[k].flag &&
            ml_is_daily(c.kind, r[i].flag) && ML_ROW_LIST(&r[i]) == ML_LIST_PEOPLE,
            "%s daily row %d: %d.%d idx %d flag 0x%X", nm, k, mm->group, mm->num, r[i].idx, r[i].flag);
      k++;
    }
    CHECK(k == 7, "%s walked %d daily rows", nm, k);
  } else CHECK(gifts == 0, "%s: FRLG has no daily rows (%d)", nm, gifts);

  /* extras */
  static uint8_t b2[20000] __attribute__((aligned(4)));
  memcpy(b2, buf, 20000);
  int tot_fixed = 0, tot_gift = 0, tot_more = 0, maxn = 0, groupbad = 0;
  for (int mi = 0; mi < nmap; mi++) {
    int more = -1;
    int k = ml_map_extras(&c, b2, mi, &more);
    CHECK(k >= 0 && k <= ML_EXTRAS_MAX && more >= 0, "%s map %d: extras %d more %d", nm, mi, k, more);
    const MlRow* er = ml_rows(&c, b2, &n);
    for (int j = 0; j < k; j++) {
      const MlRow* e = &er[n + j];
      if (ML_ROW_LIST(e) != ML_LIST_PEOPLE || e->map != mi || ML_ROW_GROUP(e) >= OG_GROUPS) groupbad++;
      if (ML_ROW_CLASS(e) == ML_C_FIXED) { tot_fixed++; if (e->flag != ML_FIXED_FLAG) groupbad++; }
      else if (ML_ROW_CLASS(e) == ML_C_GIFT) { tot_gift++; if (!ml_is_daily(c.kind, e->flag) && !rom_gift_flag_ok(c.kind, e->flag, 0)) groupbad++; }   /* B509-L4: a daily lock or a one-time gift's flag */
      else groupbad++;
    }
    if (k > maxn) maxn = k;
    tot_more += more;
  }
  printf("  extras: fixed %d gift %d more %d max-per-map %d\n", tot_fixed, tot_gift, tot_more, maxn);
  { static const int k_xf[5] = {1185, 895, 895, 625, 625}, k_xm[5] = {32, 32, 32, 11, 11};   /* measured: fixed extras over every map (B509-L4: the always-here objects that are one-time givers became GIFT rows), worst map */
    CHECK(tot_fixed == k_xf[which] && maxn == k_xm[which] && tot_more == 0, "%s extras totals fixed %d max %d more %d", nm, tot_fixed, maxn, tot_more); }
  CHECK(groupbad == 0, "%s: %d malformed extras rows", nm, groupbad);
  CHECK(tot_fixed > 0, "%s has FIXED extras", nm);
  CHECK(ml_map_extras(&c, b2, -1, 0) == 0 && ml_map_extras(&c, b2, nmap, 0) == 0 && ml_map_extras(&c, b2, 0, 0) >= 0, "%s extras bounds", nm);
  CHECK(!memcmp(ml_rows(&c, b2, &n), r, (size_t)ml_header(b2)->nrows * sizeof *r) && ml_header(b2)->nrows == ml_header(buf)->nrows, "%s extras leave the scanned rows alone", nm);
  { /* the cap: a header that leaves 3 rows of room gets 3 extras and a "more" for the rest; room is also capped at ML_EXTRAS_MAX */
    MlLayout L; int mi = map_index(m, nmap, which <= 2 ? 31 : 3, 0);
    int big = 0, bigmap = 0;
    for (int q = 0; q < nmap; q++) { int mo = -1, kk = ml_map_extras(&c, b2, q, &mo); if (kk > big) { big = kk; bigmap = q; } }
    (void)mi;
    if (ml_layout(&c, &L) && big >= 5) {
      memcpy(b2, buf, 20000);
      ((MlHeader*)(void*)b2)->nrows = (uint16_t)(L.rowcap - 3);
      int mo = -1, kk = ml_map_extras(&c, b2, bigmap, &mo);
      CHECK(kk == 3 && mo == big - 3, "%s cap: %d written %d more, want 3 / %d", nm, kk, mo, big - 3);
      ((MlHeader*)(void*)b2)->nrows = (uint16_t)L.rowcap;
      kk = ml_map_extras(&c, b2, bigmap, &mo);
      CHECK(kk == 0 && mo == big, "%s cap: no room gives 0 / %d more (%d/%d)", nm, big, kk, mo);
      memcpy(b2, buf, 20000);
      ((MlHeader*)(void*)b2)->nrows = 0;
      kk = ml_map_extras(&c, b2, bigmap, &mo);
      CHECK(kk == big && mo == 0, "%s cap: plenty of room %d/%d", nm, kk, mo);
      CHECK(L.rowcap > ML_EXTRAS_MAX + 100, "%s rowcap %d", nm, (int)L.rowcap);
      memcpy(b2, buf, 20000);
    }
  }
  if (which == 0) {
    int mi = map_index(m, nmap, 31, 0);
    int more = -1, k = ml_map_extras(&c, b2, mi, &more);
    const MlRow* er = ml_rows(&c, b2, &n);
    int gg = 0, ff = 0, both_dup = 0;
    for (int j = 0; j < k; j++) { if (ML_ROW_CLASS(&er[n + j]) == ML_C_GIFT) gg++; if (ML_ROW_CLASS(&er[n + j]) == ML_C_FIXED) ff++; }
    for (int j = 0; j < k; j++) for (int i = 0; i < n; i++)
      if (ML_ROW_CLASS(&er[n + j]) == ML_C_GIFT && er[i].map == er[n + j].map && er[i].idx == er[n + j].idx) both_dup++;
    CHECK(k >= 2 && gg == 2 && both_dup == 2 && more == 0, "Emerald 31.0 extras %d (gift %d fixed %d dup %d more %d)", k, gg, ff, both_dup, more);
    printf("  E 31.0: %d extras (%d gift, %d fixed)\n", k, gg, ff);
  }
  /* the hack fallback: ident forced to non-retail, the graphics-info bit decides */
  if (which == 0 || which == 3) {
    RomCtx h = c; h.ident = ROM_ID_HACK;
    static uint8_t b3[20000] __attribute__((aligned(4)));
    CHECK(ml_scan(&h, b3, ML_BORROW_BYTES, 0, 0) > 0, "%s hack scan", nm);
    int hn = 0; const MlRow* hr = ml_rows(&h, b3, &hn);
    int hc[OG_GROUPS] = {0};
    for (int i = 0; i < hn; i++) if (ML_ROW_LIST(&hr[i]) == ML_LIST_PEOPLE) hc[ML_ROW_GROUP(&hr[i])]++;
    printf("  hack groups %d/%d/%d/%d/%d (rows %d vs %d)\n", hc[0], hc[1], hc[2], hc[3], hc[4], hn, n);
    CHECK(hc[OG_POKEMON] == 0 && hc[OG_TREES] == 0 && hc[OG_DOLLS] == 0 && hc[OG_PEOPLE] + hc[OG_OTHER] == cnt[0] + cnt[1] + cnt[2] + cnt[3] + cnt[4],
          "%s hack: only People/Other", nm);
    CHECK(hc[OG_PEOPLE] == (which == 0 ? 252 : 134) && hc[OG_OTHER] == (which == 0 ? 177 : 185), "%s hack split %d/%d", nm, hc[0], hc[4]);
    { int xr[OG_GROUPS] = {0}, xh[OG_GROUPS] = {0};                            /* extras of every map: retail vs hack */
      memcpy(b2, buf, 20000); memcpy(b3, b3, 1);
      for (int q = 0; q < nmap; q++) {
        int kk = ml_map_extras(&c, b2, q, 0); const MlRow* er = ml_rows(&c, b2, &n);
        for (int j = 0; j < kk; j++) xr[ML_ROW_GROUP(&er[n + j])]++;
        kk = ml_map_extras(&h, b3, q, 0); er = ml_rows(&h, b3, &hn);
        for (int j = 0; j < kk; j++) xh[ML_ROW_GROUP(&er[hn + j])]++;
      }
      printf("  extras groups retail %d/%d/%d/%d/%d hack %d/%d/%d/%d/%d\n", xr[0], xr[1], xr[2], xr[3], xr[4], xh[0], xh[1], xh[2], xh[3], xh[4]);
      CHECK(xr[OG_POKEMON] + xr[OG_TREES] > 0 && xh[OG_POKEMON] + xh[OG_TREES] + xh[OG_DOLLS] == 0 && xh[OG_OTHER] > 0, "%s extras follow the hack fallback", nm); }
    CHECK(hc[OG_OTHER] > 0 && hc[OG_PEOPLE] > 0 && hn == n, "%s hack: both groups used, same rows", nm);
  }
  fclose(f);
}

int main(int argc, char** argv) {
  test_tables(); test_tabs(); test_gate(); test_kinds();
  static uint8_t buf[20000] __attribute__((aligned(4)));
  int tested = 0;
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb"); if (!f) continue;
    RomCtx c; fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
    bool ok = rom_open(&c, file_read, f, sz); fclose(f);
    if (!ok) continue;
    int which = c.kind == ROM_EMERALD ? 0 : c.kind == ROM_RUBY ? 1 : c.kind == ROM_SAPPHIRE ? 2 : c.kind == ROM_FIRERED ? 3 : c.kind == ROM_LEAFGREEN ? 4 : -1;
    if (which < 0) continue;
    tested++; test_rom(argv[i], which, buf);
  }
  if (!tested) printf("SKIP (no ROM supplied/found) -- pure checks only\n");
  printf("\n%d checks, %d failed\n", g_ran, g_fail);
  if (!g_fail) printf("OK: host_objgroup_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

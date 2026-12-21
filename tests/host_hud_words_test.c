/* Host test: the Game Boy map HUD's "ready / beaten" word against the lists' own row, and the one-person-per-block pick (D1).
 * B543 + B546 as-built review (docs/next-wave/lanes/hud-review.md), HUD fix round.
 *
 * It #includes the REAL source/pdna_gbmap.c (-DHUD_GEN=1) or source/pdna_gbmap2.c (-DHUD_GEN=2) so the code under test is the
 * shipped gbmk_build / gbmk_at / gbmk_hud_sync (and the Gen-2 twins, the lazy script-trainer probe included). tonc is a shim
 * (tests/hudshim/tonc.h); nothing is painted and the unresolved painting symbols are never called.
 *
 * For every real map of Red + Yellow (Gen 1) or Gold + Crystal (Gen 2), over the save as it is and over three seeded mixed flag
 * states (event flags and toggle bits each set at random, never all clear / all set), every trainer marker is run through the real
 * HUD function with only that marker in the buffer, and the word on the screen must equal the word its list row (gb_maplist1 /
 * gb_maplist2, read through the list's own flag accessor) would show: "ready" / "beaten", "!" before a story trainer, "Gone" on Gen 2
 * when the person's own hide flag is set, the id the row carries. Then the block pick: no drawn person may lose to a gone one that
 * shares its 16-px block (a HUD, the 1/4 zoom and START all use gbmk_at / gbmk2_at); the real Red/Yellow blocks and the Gen-2 westbound
 * Fast Ship state (flags 1849, 1850 set, 1851 clear) must contain such shared blocks, so the check is never vacuous.
 *
 *   cc -std=c11 -O1 -w -DHUD_GEN=1 -I tests/hudshim -I source -I lib tests/host_hud_words_test.c <sources, see tests/host_hud_words_test.py>
 * Exit 0 = every check passed; the python wrapper builds both, runs both, and runs the mutants (R4 R5 R6, D1, D2). */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if HUD_GEN == 1
#include "../source/pdna_gbmap.c"
#else
#include "../source/pdna_gbmap2.c"
#endif

/* link-time stubs for the shell the test never runs (everything else of the shell links as unresolved and is never called) */
uint8_t gb_scale_mode;
void VBlankIntrWait(void) {}
void key_poll(void) {}
u16 key_curr_state(void) { return 0; }
u16 key_hit(u16 k) { (void)k; return 0; }
void m3_plot(int x, int y, COLOR c) { (void)x; (void)y; (void)c; }
void m3_frame(int l, int t, int r, int b, COLOR c) { (void)l; (void)t; (void)r; (void)b; (void)c; }
void tte_set_ink(int c) { (void)c; }
void tte_set_pos(int x, int y) { (void)x; (void)y; }
void tte_write(const char* s) { (void)s; }

#define ROMS PDNA_ROMS "/gb"
static int g_fail = 0, g_checks = 0;
static void chk(const char* who, const char* what, int ok) {
  g_checks++;
  if (!ok) { g_fail++; if (g_fail <= 40) printf("  !! FAIL [%s] %s\n", who, what); }
}

typedef struct { uint8_t* buf; uint32_t len; } Mem;
static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Mem* m = (const Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}
static Mem load_file(const char* name) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, name);
  Mem m = { 0, 0 };
  FILE* f = fopen(path, "rb");
  if (!f) return m;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  m.buf = (uint8_t*)malloc((size_t)n + 64u);
  if (m.buf && fread(m.buf, 1, (size_t)n, f) == (size_t)n) m.len = (uint32_t)n; else { free(m.buf); m.buf = 0; }
  fclose(f);
  return m;
}

static uint32_t g_rng;
static uint32_t rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

static uint8_t g_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], g_scr[GBS_SCRATCH_BYTES];
static uint8_t g_arena[70000] __attribute__((aligned(4)));
static uint8_t g_rscr[8192] __attribute__((aligned(4)));
static uint32_t g_img_len;
static bool open_sess(GbSession* s, const Mem* sav) {
  memset(g_img, 0, sizeof g_img);
  memcpy(g_img, sav->buf, sav->len < sizeof g_img ? sav->len : sizeof g_img);
  g_img_len = sav->len < sizeof g_img ? sav->len : (uint32_t)sizeof g_img;
  return gbs_open(s, g_img, g_img_len, g_scr, sizeof g_scr) == GBS_OK;
}

static int ends_with(const char* s, const char* tail) {
  size_t a = strlen(s), b = strlen(tail);
  return a >= b && strcmp(s + a - b, tail) == 0;
}
static int has_word(const char* s) { return strstr(s, "ready") || strstr(s, "beaten"); }

/* the word a list row shows: Gen 3's own, '!' before a STORY row (the HUD's documented composition) */
static void row_word(char* out, int story, bool beaten) {
  siprintf(out, "%s%s", story ? "!" : "", ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, beaten));
}

static int g_words = 0, g_mixed_blocks = 0;

#if HUD_GEN == 1
/* ------------------------------------------------------------------ Gen 1 */
static GbMapState g_st;
static GbMkBuf g_b, g_one;
static GbMl1 g_L;
static RomGbMap1 g_g;
static RomGbMap1X g_x;

static bool fget_row(GbSession* s, const MlRow* r) { return gbmap1_fget(s, (uint8_t)ML_ROW_FS(r), r->flag); }

static void check_map(const char* who, GbSession* s, uint16_t mi, uint8_t map_id, int scn) {
  memset(&g_st, 0, sizeof g_st);
  g_st.g = g_g;
  if (!rgm1_header(&g_g, map_id, &g_st.hdr)) return;
  g_b.x_ok = rgm1x_open(&g_b.x, &g_g, g_rscr, sizeof g_rscr);
  gbmk_build(s, &g_st, &g_b);
  /* markers 0.. are the unskipped objects in order */
  uint8_t objidx[ROM_GBMAP1_MAX_OBJECTS]; uint8_t no = 0;
  for (uint8_t i = 0; i < g_b.ob.nobjs && i < ROM_GBMAP1_MAX_OBJECTS; i++) {
    const uint8_t* r = g_b.ob.obj[i].raw;
    if (r[1] < 4u || r[2] < 4u) continue;
    objidx[no++] = i;
  }
  for (uint8_t k = 0; k < g_b.n; k++) {
    const GbMk* m = &g_b.mk[k];
    if (m->kind != GBMK_TRAINER) continue;
    char what[160];
    const MlRow* row = 0;
    if (k < no) for (uint16_t q = 0; q < g_L.nrows; q++) {
      const MlRow* r = &g_L.rows[q];
      if (r->map == mi && ML_ROW_LIST(r) == ML_LIST_TRAINERS && r->idx == objidx[k]) { row = r; break; }
    }
    snprintf(what, sizeof what, "map %u scn %d obj %u: trainer marker has its list row", map_id, scn, k < no ? objidx[k] : 255);
    chk(who, what, row != 0);
    if (!row) continue;
    g_one.n = 1; g_one.mk[0] = *m;
    g_st.ed = (k & 1u) != 0u;
    (void)gbmk_hud_sync(&g_st, &g_one, m->sx >> 1, m->sy >> 1);
    char want[16];
    if (m->flag == 0xFFFFu) {   /* not located: no word, whatever the list says */
      snprintf(what, sizeof what, "map %u scn %d: unlocated trainer shows no word (a='%s' c='%s')", map_id, scn, g_st.hud_a, g_st.hud_b);
      chk(who, what, !has_word(g_st.hud_a) && !has_word(g_st.hud_b));
      continue;
    }
    snprintf(what, sizeof what, "map %u scn %d: located trainer's row is an event row of the same flag", map_id, scn);
    chk(who, what, ML_ROW_FS(row) == GBML1_FS_EVENT && row->flag == (uint16_t)(m->flag & GBMK_FL_NUM));
    row_word(want, ML_ROW_CLASS(row) == ML_C_STORY, fget_row(s, row));
    char ide[24]; siprintf(ide, "%u-%u", (unsigned)(row->id >> 8), (unsigned)(row->id & 0xFFu));
    int shown = m->tid != GBMK_NONE ? ends_with(g_st.hud_a, want) && strlen(g_st.hud_a) <= GBMK_HUD_W : strcmp(g_st.hud_b, want) == 0;
    snprintf(what, sizeof what, "map %u scn %d obj %u: word '%s' on screen (a='%s' c='%s')", map_id, scn, objidx[k], want, g_st.hud_a, g_st.hud_b);
    chk(who, what, shown);
    snprintf(what, sizeof what, "map %u scn %d: the id %s of the row is on the HUD (a='%s')", map_id, scn, ide, g_st.hud_a);
    chk(who, what, strstr(g_st.hud_a, ide) != 0);
    g_words++;
  }
}

/* D1: no drawn person/trainer loses a block to a gone one; the blocks that mix both really exist. */
static void check_blocks(const char* who, uint8_t map_id, int scn) {
  for (uint8_t k = 0; k < g_b.n; k++) {
    const GbMk* m = &g_b.mk[k];
    if (m->kind != GBMK_PERSON && m->kind != GBMK_TRAINER) continue;
    const int bx = m->sx >> 1, by = m->sy >> 1;
    const GbMk* pick = gbmk_at(&g_b, bx, by);
    int drawn_person = 0, gone_person = 0;
    for (uint8_t q = 0; q < g_b.n; q++) {
      const GbMk* o = &g_b.mk[q];
      if ((o->kind != GBMK_PERSON && o->kind != GBMK_TRAINER) || (o->sx >> 1) != bx || (o->sy >> 1) != by) continue;
      if (gbmk_drawn(o)) drawn_person++; else gone_person++;
    }
    if (!drawn_person || !gone_person) continue;
    if (k == 0 || 1) {   /* count each mixed block once, at its first person */
      int first = 1;
      for (uint8_t q = 0; q < k; q++) { const GbMk* o = &g_b.mk[q]; if ((o->kind == GBMK_PERSON || o->kind == GBMK_TRAINER) && (o->sx >> 1) == bx && (o->sy >> 1) == by) first = 0; }
      if (!first) continue;
    }
    g_mixed_blocks++;
    char what[120];
    snprintf(what, sizeof what, "map %u scn %d block %d,%d: a drawn person beats the gone one (HUD, 1/4 zoom, START)", map_id, scn, bx, by);
    chk(who, what, pick && gbmk_drawn(pick));
  }
}

static void run_game(const char* rom, const char* sav, bool yellow) {
  Mem r = load_file(rom), sv = load_file(sav);
  if (!r.buf || !sv.buf) { printf("SKIP %s (corpus absent)\n", rom); return; }
  const char* who = rom;
  chk(who, "rgm1_open", rgm1_open(&g_g, rd_mem, &r, r.len, g_rscr, sizeof g_rscr));
  chk(who, "rgm1x_open", rgm1x_open(&g_x, &g_g, g_rscr, sizeof g_rscr));
  chk(who, "layout", gbml1_layout(&g_L, g_arena, sizeof g_arena));
  gbml1_set_game(&g_L, yellow);
  chk(who, "scan", gbml1_scan(&g_g, &g_x, &g_L, 0, 0) > 0);
  /* rgm1x_open keeps a pointer into g_rscr; gbmk_build re-opens its own x over the same scratch each map */
  static const uint32_t seeds[4] = { 0, 0x1badf00du, 0x2545f491u, 0x9e3779b9u };
  for (int scn = 0; scn < 4; scn++) {
    GbSession s;
    chk(who, "session", open_sess(&s, &sv));
    if (scn > 0) {   /* mixed flags: each event bit and toggle bit set at random (density 1/2, 1/3, 3/4), the save's other bytes untouched */
      g_rng = seeds[scn];
      const unsigned den = scn == 1 ? 2u : scn == 2 ? 3u : 4u;
      for (unsigned f = 0; f < ROM_GBMAP1_EVENT_BITS; f++) (void)gbfl_set_in(&s, GBF_G_RED, GBF_EVENT_FLAGS_BASE, (uint16_t)f, scn == 3 ? (rnd() % den) != 0u : (rnd() % den) == 0u);
      for (unsigned f = 0; f < 256u; f++) (void)gbfl_set_in(&s, GBF_G_RED, GBF_TOGGLE_OBJ_FLAGS, (uint16_t)f, scn == 3 ? (rnd() % den) != 0u : (rnd() % den) == 0u);
    }
    for (uint16_t mi = 0; mi < g_L.nmaps; mi++) {
      check_map(who, &s, mi, g_L.maps[mi].num, scn);
      if (scn == 0) check_blocks(who, g_L.maps[mi].num, scn);
    }
  }
  free(r.buf); free(sv.buf);
}

int main(void) {
  run_game("Red.gb", "Red.sav", false);
  int red_mixed = g_mixed_blocks, red_words = g_words;
  run_game("Yellow.gb", "Yellow.sav", true);
  printf("host_hud_words gen1: %d words compared (%d on Red), %d shared drawn+gone blocks (%d on Red), %d checks, %d failed\n",
         g_words, red_words, g_mixed_blocks, red_mixed, g_checks, g_fail);
  chk("gen1", "the words compared are many (Red + Yellow, 4 flag states)", g_words > 2000);
  chk("gen1", "Red.sav as it is has the review's shared blocks (maps 40, 88, 161: >= 3)", red_mixed >= 3);
  chk("gen1", "Yellow.sav as it is has them too (>= 4 in all)", g_mixed_blocks - red_mixed >= 4);
  return g_fail ? 1 : 0;
}

#else
/* ------------------------------------------------------------------ Gen 2 */
static GbMap2State g_st;
static GbMk2Buf g_b, g_one;
static GbMl2 g_L;
static RomGbMap2 g_g;

static void check_map(const char* who, GbSession* s, GbGame game, uint16_t mi, int scn) {
  memset(&g_st, 0, sizeof g_st);
  g_st.g = g_g;
  g_st.map.group = g_L.maps[mi].group; g_st.map.number = g_L.maps[mi].num;
  gbmk2_build(s, game, &g_st, &g_b);
  char what[200];
  for (uint8_t k = 0; k < g_b.n; k++) {
    const GbMk2* m = &g_b.mk[k];
    if (m->kind != GBMK2_TRAINER && m->kind != GBMK2_PERSON) continue;
    const MlRow* row = 0;
    for (uint16_t q = 0; q < g_L.nrows; q++) {
      const MlRow* r = &g_L.rows[q];
      if (r->map == mi && ML_ROW_LIST(r) == ML_LIST_TRAINERS && r->idx == m->i) { row = r; break; }
    }
    g_one.n = 1; g_one.mk[0] = *m; g_one.mk[0].c &= (uint8_t)~GBMK2_C_TRIED;
    if (m->kind == GBMK2_PERSON) { g_one.mk[0].a = g_one.mk[0].b = 0; g_one.mk[0].c = 0; }   /* a person starts unprobed: the HUD must find the trainer by itself */
    g_st.ed = (k & 1u) != 0u;
    (void)gbmk2_hud_sync(&g_st, &g_one, s, game, m->sx >> 1, m->sy >> 1);
    const char* ha = g_st.hud_a; const char* hc = g_st.hud_b;
    if (!row) {   /* no list row: no id, no word */
      snprintf(what, sizeof what, "%u.%u obj %u scn %d: no trainer row -> no word (a='%s' c='%s')", g_st.map.group, g_st.map.number, m->i, scn, ha, hc);
      chk(who, what, !has_word(ha) && !has_word(hc) && strncmp(ha, "Trainer ", 8) != 0 ? 1 : (m->kind == GBMK2_TRAINER));
      continue;
    }
    char ide[24]; siprintf(ide, "Trainer %u-%u", (unsigned)(row->id >> 8), (unsigned)(row->id & 0xFFu));
    snprintf(what, sizeof what, "%u.%u obj %u scn %d: the row's id '%s' is the HUD line (a='%s')", g_st.map.group, g_st.map.number, m->i, scn, ide, ha);
    chk(who, what, strcmp(ha, ide) == 0);
    char want[16];
    if (m->gone) strcpy(want, "Gone"); else row_word(want, ML_ROW_CLASS(row) == ML_C_STORY, gbml2_key_get(s, game, row->flag));
    snprintf(what, sizeof what, "%u.%u obj %u scn %d: word '%s' on screen (a='%s' c='%s')", g_st.map.group, g_st.map.number, m->i, scn, want, ha, hc);
    chk(who, what, strcmp(hc, want) == 0);
    g_words++;
  }
  /* D1 */
  for (uint8_t k = 0; k < g_b.n; k++) {
    const GbMk2* m = &g_b.mk[k];
    if (m->kind != GBMK2_PERSON && m->kind != GBMK2_TRAINER) continue;
    const int bx = m->sx >> 1, by = m->sy >> 1;
    int drawn_p = 0, gone_p = 0, first = 1;
    for (uint8_t q = 0; q < g_b.n; q++) {
      const GbMk2* o = &g_b.mk[q];
      if ((o->kind != GBMK2_PERSON && o->kind != GBMK2_TRAINER) || (o->sx >> 1) != bx || (o->sy >> 1) != by) continue;
      if (q < k) first = 0;
      if (gbmk2_drawn(o)) drawn_p++; else gone_p++;
    }
    if (!first || !drawn_p || !gone_p) continue;
    g_mixed_blocks++;
    const GbMk2* pick = gbmk2_at(&g_b, bx, by);
    snprintf(what, sizeof what, "%u.%u block %d,%d scn %d: a drawn person beats the gone one", g_st.map.group, g_st.map.number, bx, by, scn);
    chk(who, what, pick && gbmk2_drawn(pick));
  }
}

static void run_game(const char* rom, const char* sav, GbGame game) {
  Mem r = load_file(rom), sv = load_file(sav);
  if (!r.buf || !sv.buf) { printf("SKIP %s (corpus absent)\n", rom); return; }
  const char* who = rom;
  chk(who, "rgm2_open", rgm2_open(&g_g, rd_mem, &r, r.len, g_rscr, sizeof g_rscr));
  chk(who, "layout", gbml2_layout(&g_L, g_arena, sizeof g_arena));
  gbml2_set_game(&g_L, game == GBF_G_CRYSTAL);
  chk(who, "scan", gbml2_scan(&g_g, &g_L, 0, 0) > 0);
  static const uint32_t seeds[5] = { 0, 0x1badf00du, 0x2545f491u, 0x9e3779b9u, 0 };
  int fast_mixed = 0;
  for (int scn = 0; scn < 5; scn++) {
    GbSession s;
    chk(who, "session", open_sess(&s, &sv));
    if (scn >= 1 && scn <= 3) {
      g_rng = seeds[scn];
      const unsigned den = scn == 1 ? 2u : scn == 2 ? 3u : 4u;
      for (unsigned f = 0; f < (unsigned)GBML2_FLAGS; f++) (void)gbfl_set(&s, game, (uint16_t)f, scn == 3 ? (rnd() % den) != 0u : (rnd() % den) == 0u);
    }
    if (scn == 4) {   /* the westbound Fast Ship: the ROM scripts set 1850 and clear 1851 together (flags 1849 and 1850 set, 1851 clear) */
      (void)gbfl_set(&s, game, 1849, true); (void)gbfl_set(&s, game, 1850, true); (void)gbfl_set(&s, game, 1851, false);
    }
    const int before = g_mixed_blocks;
    for (uint16_t mi = 0; mi < g_L.nmaps; mi++) check_map(who, &s, game, mi, scn);
    if (scn == 4) fast_mixed = g_mixed_blocks - before;
  }
  chk(who, "the Fast Ship state has shared drawn+gone blocks (review: 4 each)", fast_mixed >= 4);
  free(r.buf); free(sv.buf);
}

int main(void) {
  run_game("Gold.gbc", "Gold.sav", GBF_G_GS);
  run_game("Crystal.gbc", "Crystal.sav", GBF_G_CRYSTAL);
  printf("host_hud_words gen2: %d words compared, %d shared drawn+gone blocks, %d checks, %d failed\n", g_words, g_mixed_blocks, g_checks, g_fail);
  chk("gen2", "the words compared are many (Gold + Crystal, 5 flag states)", g_words > 2000);
  return g_fail ? 1 : 0;
}
#endif

/* source/gb2_warp.c cross-map writer (gb2xwarp_*) -- P472 lane X4-A (item 472).
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gb2xwarp_test.c source/gb2_warp.c source/gb_riskymap.c source/gb_flags_rw.c source/gb_flags.c source/gb_shapescan.c source/rom_gbmap2.c source/rom_gbmap.c source/gb_session.c source/gb_edit.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c source/data_tables.c source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_daycare.c -o /tmp/hgb2xw && /tmp/hgb2xw
 *
 * The expected numbers are an INDEPENDENT witness: every file offset below is a literal
 * (SRAM = WRAM symbol - the game's save-region delta, taken from the pinned .sym files), the
 * 16-byte map_object layout is spelled out, nothing is read back from gb2_warp.c. A missing
 * corpus SKIPS; a present one must pass. Needs the generated source/gb_fields.c.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_session.h"
#include "gb2_warp.h"
#include "gb_fields.h"
#include "gb_flags_rw.h"
#include "gb_riskymap.h"
#include "rom_gbmap2.h"
#include "gen2_save.h"
#include "gen2_write.h"
#include <stdlib.h>

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0;
#define CHECK(c, msg) do { g_check++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

/* {MAP_OBJECTS, MASKS, STRUCTS_1_12, COUNT, PTR, SCENE_PLURAL, SCENE_SINGULAR, CMD_QUEUE, STATUS_FLAGS2, PLAYER_STATE} */
typedef struct { const char* name; GbGame g; uint32_t off[10]; } FieldCase;
static const FieldCase k_fc[2] = {
  { "Gold", GBF_G_GS,
    { 0x22BD, 0x23AD, 0x208D, 0x27B6, 0x27B7, 0x27BA, 0x27A9, 0x226D, 0x23DA, 0x24EA } },
  { "Crystal", GBF_G_CRYSTAL,
    { 0x22BC, 0x23AC, 0x208C, 0x2792, 0x2793, 0x2796, 0x2785, 0x226C, 0x23DB, 0x24EB } },
};
static const GbField k_ids[10] = {
  GBF_G2_MAP_OBJECTS, GBF_G2_OBJECT_MASKS, GBF_G2_OBJECT_STRUCTS_1_12, GBF_G2_OBJ_EVENT_COUNT,
  GBF_G2_OBJ_EVENT_PTR, GBF_G2_SCENE_SCRIPT_PTR, GBF_G2_SCENE_SCRIPT_PTR1, GBF_G2_CMD_QUEUE,
  GBF_G2_STATUS_FLAGS2, GBF_G2_PLAYER_STATE };
static const uint32_t k_len[10] = { 240, 16, 480, 1, 2, 2, 2, 64, 1, 1 };

static void test_fields(void) {
  for (int c = 0; c < 2; c++) {
    const FieldCase* f = &k_fc[c];
    for (int i = 0; i < 10; i++) {
      CHECK(gbf_off(f->g, k_ids[i]) == f->off[i], "write-set field offset equals the independent literal");
      CHECK(gbf_len(f->g, k_ids[i]) == k_len[i], "write-set field length equals the independent literal");
      CHECK(gbf_off(GBF_G_RED, k_ids[i]) == 0 && gbf_off(GBF_G_YELLOW, k_ids[i]) == 0, "Gen 1 has none of them");
    }
    /* 15 map objects x 16 B end where the masks begin (wMap15Object + 16 == wObjectMasks) */
    CHECK(f->off[0] + 240 == f->off[1], "MAP_OBJECTS 240 B (15 x 16) ends exactly at OBJECT_MASKS");
    CHECK(f->off[2] + 480 == f->off[7], "STRUCTS_1_12 (12 x 40) ends exactly at CMD_QUEUE");
    CHECK(f->off[7] + 64 == f->off[0] - 16, "CMD_QUEUE 64 B ends at wMapObjects (the player slot, 16 B before wMap1Object)");
    CHECK(f->off[4] == f->off[3] + 1 && f->off[6] < f->off[5], "count/ptr adjacent; singular scene pointer is a different cell");
  }
}


/* ------------------------------------------------------------------ ROM + save plumbing */
typedef struct { uint8_t* buf; uint32_t len; } Mem;
static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Mem* m = (Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}

static bool load_file(const char* file, uint8_t* dst, uint32_t cap, uint32_t* len) {
  char p[512];
  snprintf(p, sizeof p, "%s/%s", ROMS, file);
  FILE* f = fopen(p, "rb");
  if (!f) return false;
  *len = (uint32_t)fread(dst, 1, cap, f);
  fclose(f);
  return *len > 0;
}

static uint8_t g_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], g_orig[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_after[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_allow[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_scr[GBS_SCRATCH_BYTES];
static uint8_t g_rscratch[2048];

typedef struct { const char* rom; const char* sav; bool crystal; GbGame g; G2Version ver; } Game;
static const Game k_games[2] = {
  { "Gold.gbc", "Gold.sav", false, GBF_G_GS, G2_VER_GS },
  { "Crystal.gbc", "Crystal.sav", true, GBF_G_CRYSTAL, G2_VER_CRYSTAL },
};
/* position cells {group, number, Y, X, structX, structY, lastX, lastY, objY, objX, spawn} per game */
static const uint32_t k_pos[2][11] = {
  { 0x2868, 0x2869, 0x286A, 0x286B, 0x2075, 0x2076, 0x2077, 0x2078, 0x22AF, 0x22B0, 0x2043 },
  { 0x2843, 0x2844, 0x2845, 0x2846, 0x2074, 0x2075, 0x2076, 0x2077, 0x22AE, 0x22AF, 0x2043 },
};

/* --------------------------------------------------------------------- build tests */
static void test_build_pure(const RomGbMap2* g, const Game* gm) {
  GbMap2Map m;
  CHECK(rgm2_map(g, 26, 1, &m), "Route 29 resolves");
  Gb2XBuild b;
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, (int16_t)m.width, 0, &b) == GB2W_OUT_OF_BOUNDS && !b.valid, "bx == width refused");
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, 0, (int16_t)m.height, &b) == GB2W_OUT_OF_BOUNDS && !b.valid, "by == height refused");
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, -1, 0, &b) == GB2W_OUT_OF_BOUNDS && !b.valid, "negative bx refused");
  CHECK(gb2xwarp_build(g, gm->g, 99, 1, 0, 0, &b) == GB2W_BAD_MAP && !b.valid, "unknown group refused");
  CHECK(gb2xwarp_build(g, gm->g, 26, 200, 0, 0, &b) == GB2W_BAD_MAP && !b.valid, "unknown number refused");
  CHECK(gb2xwarp_build(g, GBF_G_RED, 26, 1, 0, 0, &b) == GB2W_BAD_MAP && !b.valid, "a Gen-1 game id refused");
  CHECK(gb2xwarp_build(NULL, gm->g, 26, 1, 0, 0, &b) == GB2W_BAD_MAP, "NULL rom refused");
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, 0, 0, NULL) == GB2W_BAD_MAP, "NULL out refused");

  CHECK(gb2xwarp_build(g, gm->g, 26, 1, 5, 6, &b) == GB2W_OK && b.valid, "Route 29 (5,6) builds");
  static const uint8_t want_pos[10] = { 26, 1, 12, 10, 14, 16, 14, 16, 16, 14 };
  CHECK(memcmp(b.pos, want_pos, 10) == 0, "pos = group, number, Y 12, X 10, struct/last X 14 Y 16, obj Y 16 X 14");
  CHECK(b.group == 26 && b.number == 1 && b.game == (uint8_t)gm->g && b.accept == 0, "identity fields");
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, 0, 0, &b) == GB2W_OK && b.pos[2] == 0 && b.pos[3] == 0 &&
        b.pos[8] == 4 && b.pos[9] == 4, "block (0,0) -> coord 0, object 4");
  CHECK(sizeof(Gb2XBuild) == 366 && sizeof(Gb2XSnap) == 816, "struct sizes: build 366 B, snapshot 816 B");
  printf("  sizeof(Gb2XBuild)=%u sizeof(Gb2XSnap)=%u\n", (unsigned)sizeof(Gb2XBuild), (unsigned)sizeof(Gb2XSnap));
}

/* P472-FX3B: GetMapSceneID -- the independent literals are the WRAM scene-variable addresses the
 * game wrote into saved wCurMapSceneScriptPointer in the corpus (Gold d6cb / Crystal d986 for New Bark). */
static void test_scene(const RomGbMap2* g, const Game* gm) {
  struct { uint8_t grp, num; uint16_t gold, crys; } k[3] = {
    { 24, 4, 0xd6cb, 0xd986 }, { 26, 3, 0xd6cf, 0xd98a }, { 24, 3, 0xd6ce, 0xd989 } };
  Gb2XBuild b;
  for (int i = 0; i < 3; i++) {
    uint16_t want = gm->crystal ? k[i].crys : k[i].gold;
    CHECK(gb2xwarp_build(g, gm->g, k[i].grp, k[i].num, 0, 0, &b) == GB2W_OK, "scene map builds");
    CHECK((uint16_t)(b.scene[0] | (b.scene[1] << 8)) == want, "MapScenes row: New Bark / Cherrygrove / Route 29 scene variable");
  }
  int none = 0, some = 0;
  for (int gp = 1; gp <= 60; gp++)
    for (int nm = 1; nm <= 255; nm++) {
      GbMap2Map m;
      uint8_t sc[2];
      if (!rgm2_map(g, gp, nm, &m)) continue;
      CHECK(rgm2_scene_ptr(g, gp, nm, sc), "scene lookup never fails on a real map");
      if (sc[0] | sc[1]) some++; else none++;
    }
  printf("  scenes: %d maps with a row, %d without\n", some, none);
  CHECK(some > 40 && none > 100, "most maps have no scene, a few dozen do");
  /* SpriteMovementData rows, read raw from the corpus ROM: id 0 = 00 01 02 00 00, id 1 (STILL) = 00 01 0c 00 00;
   * an id past the table (0xFF) is row 0, as GetSpriteMovementFunction treats it */
  uint8_t mv[5];
  static const uint8_t r0[5] = { 0, 1, 2, 0, 0 }, r1[5] = { 0, 1, 0x0c, 0, 0 };
  CHECK(rgm2_sprite_move(g, 1, mv) && memcmp(mv, r1, 5) == 0, "SpriteMovementData row 1 (STILL)");
  CHECK(rgm2_sprite_move(g, 0, mv) && memcmp(mv, r0, 5) == 0, "SpriteMovementData row 0");
  CHECK(rgm2_sprite_move(g, 0xFF, mv) && memcmp(mv, r0, 5) == 0, "an id past the table reads row 0");
  CHECK(g->n_sprmove == 0x25 && g->scenes_off != 0, "37 movement rows; MapScenes located");
}

/* Every map the tables define: slot bytes against the RAW ROM object events. */
static void test_sweep(const RomGbMap2* g, const Game* gm, const Mem* rom) {
  int maps = 0, bad = 0, with_obj = 0;
  Gb2XBuild b;
  for (int grp = 1; grp <= 60; grp++)
    for (int num = 1; num <= 255; num++) {
      GbMap2Map m;
      GbMap2Events ev;
      if (!rgm2_map(g, grp, num, &m)) continue;
      maps++;
      if (!rgm2_events(g, grp, num, &ev)) { bad++; continue; }
      if (gb2xwarp_build(g, gm->g, grp, num, 0, 0, &b) != GB2W_OK || !b.valid) { bad++; continue; }
      uint16_t ptr = (uint16_t)(0x4000u + ev.objs_off % 0x4000u);
      if (b.nobj != ev.n_objs || b.ptr[0] != (uint8_t)(ptr & 0xFFu) || b.ptr[1] != (uint8_t)(ptr >> 8)) bad++;
      if (ev.n_objs) with_obj++;
      for (uint32_t i = 0; i < GB2X_MAX_OBJ; i++) {
        uint8_t want[16] = { 0xFF, 0, 0xFF };
        if (i < ev.n_objs) {
          memset(want, 0, sizeof want);
          want[0] = 0xFF;
          memcpy(want + 1, rom->buf + ev.objs_off + 13u * i, 13);
        }
        if (memcmp(&b.objs[i * 16], want, 16) != 0) bad++;
      }
    }
  printf("  sweep: %d maps, %d with people\n", maps, with_obj);
  CHECK(maps >= 360, "the sweep reaches the corpus' maps (Gold 368, Crystal 388)");
  CHECK(bad == 0, "every map builds; slots equal the raw ROM events (or the unused pattern); count/ptr derive");
  CHECK(with_obj > 200, "most maps carry people");
}

/* --------------------------------------------------------------------- apply tests */
typedef struct { uint32_t a, n; } XRange;

/* Mark every byte the write set may touch, its backup-mirror twin, and the checksum cells. */
static void build_allow(const Game* gm, const FieldCase* fc, const uint32_t* pos) {
  memset(g_allow, 0, sizeof g_allow);
  XRange r[16];
  int n = 0;
  for (int i = 0; i < 10; i++) { r[n].a = pos[i]; r[n].n = 1; n++; }
  r[n].a = fc->off[0]; r[n].n = 240; n++;   /* MAP_OBJECTS */
  r[n].a = fc->off[1]; r[n].n = 16; n++;    /* MASKS       */
  r[n].a = fc->off[2]; r[n].n = 480; n++;   /* STRUCTS     */
  r[n].a = fc->off[3]; r[n].n = 3; n++;     /* COUNT + PTR */
  r[n].a = fc->off[6]; r[n].n = 2; n++;     /* SCENE singular */
  r[n].a = fc->off[7]; r[n].n = 64; n++;    /* CMD_QUEUE   */
  for (int i = 0; i < n; i++)
    for (uint32_t d = 0; d < r[i].n; d++) {
      uint32_t mo;
      g_allow[r[i].a + d] = 1;
      if (g2w_mirror_of(gm->ver, r[i].a + d, &mo)) g_allow[mo] = 1;
    }
  uint32_t c1 = g2_checksum_primary_off(gm->ver), c2 = g2_checksum_backup_off(gm->ver);
  g_allow[c1] = g_allow[c1 + 1] = g_allow[c2] = g_allow[c2 + 1] = 1;
}

/* Bytes that differ and are not in the allowed set: the "untouched" check over the WHOLE image. */
static int stray(uint32_t len) {
  int n = 0;
  for (uint32_t i = 0; i < len; i++)
    if (g_img[i] != g_orig[i] && !g_allow[i]) n++;
  return n;
}

static bool event_flag(const Game* gm, uint16_t n) {   /* independent read of the event-flag bit */
  uint32_t base = gbf_off(gm->g, GBF_EVENT_FLAGS_BASE_G2);
  return (g_img[base + n / 8u] >> (n & 7u)) & 1u;
}

static int check_applied(const Game* gm, const FieldCase* fc, const uint32_t* pos, const Gb2XBuild* b,
                          uint32_t len) {
  for (int i = 0; i < 10; i++) CHECK(g_img[pos[i]] == b->pos[i], "position cell written");
  /* the 16-byte slots equal the build except byte 0 (the struct id: $ff, or the struct that was made) */
  uint8_t structs[480], want_st[480];
  memcpy(structs, &g_img[fc->off[2]], 480);
  memset(want_st, 0, sizeof want_st);
  int k = 0;
  for (uint32_t i = 0; i < 15; i++) {
    const uint8_t* sl = &b->objs[i * 16];
    const uint8_t* im = &g_img[fc->off[0] + i * 16];
    CHECK(memcmp(sl + 1, im + 1, 15) == 0, "wMap1..15Object slot (bytes 1-15) == the build");
    /* independent window test, signed ints: the game's (X + 1 - wXCoord) in [0,12) and (Y + 1 - wYCoord) in [0,11) */
    int dx = (int)sl[3] + 1 - (int)b->pos[3], dy = (int)sl[2] + 1 - (int)b->pos[2];
    bool shown = sl[1] != 0 && g_img[fc->off[1] + 1 + i] == 0 && dx >= 0 && dx < 12 && dy >= 0 && dy < 11;
    if (shown && k < 12) {
      k++;
      CHECK(im[0] == k, "an in-window, unmasked person's slot names struct k (first free, slot order)");
      uint8_t* st = &want_st[(k - 1) * 40];
      st[0] = sl[1]; st[1] = (uint8_t)(i + 1); st[0x10] = sl[3]; st[0x11] = sl[2]; st[0x14] = sl[3]; st[0x15] = sl[2];
      st[3] = sl[4];
      CHECK(structs[(k - 1) * 40 + 0] == sl[1] && structs[(k - 1) * 40 + 1] == i + 1, "struct k: sprite + map-object index");
      CHECK(structs[(k - 1) * 40 + 0x10] == sl[3] && structs[(k - 1) * 40 + 0x11] == sl[2] &&
            structs[(k - 1) * 40 + 0x14] == sl[3] && structs[(k - 1) * 40 + 0x15] == sl[2], "struct k: MAP and INIT X,Y");
      CHECK(structs[(k - 1) * 40 + 3] == sl[4] && structs[(k - 1) * 40 + 0x0D] == 0xFF, "struct k: movement type, facing STANDING");
    } else {
      CHECK(im[0] == 0xFF, "any other slot keeps struct id $ff");
    }
  }
  for (int j = 0; j < 12; j++)
    if (j >= k) CHECK(memcmp(&structs[j * 40], want_st + j * 40, 40) == 0, "structs past the made ones are zero");
  CHECK(g_img[fc->off[3]] == b->nobj && g_img[fc->off[4]] == b->ptr[0] && g_img[fc->off[4] + 1] == b->ptr[1],
        "object count + pointer written");
  uint8_t zero[480];
  memset(zero, 0, sizeof zero);
  CHECK(memcmp(&g_img[fc->off[7]], zero, 64) == 0, "wCmdQueue is zero");
  CHECK(g_img[fc->off[6]] == b->scene[0] && g_img[fc->off[6] + 1] == b->scene[1], "the singular scene pointer == the build's");
  CHECK(g_img[fc->off[0] - 16 + 0] == g_orig[fc->off[0] - 16 + 0], "the player's map-object slot is not written");
  CHECK(g_img[fc->off[1]] == 0, "mask 0 (the player slot) is 0");
  for (uint32_t i = 0; i < 15; i++) {
    uint8_t sprite = b->objs[i * 16 + 1];
    uint16_t f = b->flag[i];
    uint8_t want = sprite == 0 ? 0xFF : (f == 0xFFFF ? 0 : (event_flag(gm, f) ? 0xFF : 0));
    CHECK(g_img[fc->off[1] + 1 + i] == want, "mask byte = sprite 0 -> masked; flag set -> masked; else shown");
  }
  CHECK(stray(len) == 0, "no byte outside the write set (and its mirror/checksums) changed");
  CHECK(g_img[fc->off[8]] == 0x04 && g_img[fc->off[9]] == 0x04 && g_img[pos[10]] == 0x00,
        "STATUS_FLAGS2 (contest), PLAYER_STATE (surf) and the spawn flag are untouched");
  return k;
}

static void test_risk_state(GbSession* s, const FieldCase* fc, const uint32_t* pos) {
  uint8_t mask = 0xEE;
  uint8_t v = 0x04;
  CHECK(gbs_write_field(s, fc->off[8], &v, 1) == GBS_OK && gbs_finish(s) == GBS_OK, "set the contest bit");
  CHECK(gbrisky_state(s, &mask) == GBS_OK && (mask & GBRISK_ST_CONTEST) && (mask & GBRISK_ST_SURF),
        "gbrisky_state: Bug Contest bit -> GBRISK_ST_CONTEST (surf state 4 -> SURF)");
  CHECK(!(mask & (GBRISK_ST_SPAWN | GBRISK_ST_SAFARI)), "no spawn/safari bits from those bytes");
  v = 0x02;
  CHECK(gbs_write_field(s, fc->off[8], &v, 1) == GBS_OK && gbs_finish(s) == GBS_OK, "set the safari bit");
  CHECK(gbrisky_state(s, &mask) == GBS_OK && (mask & GBRISK_ST_SAFARI) && !(mask & GBRISK_ST_CONTEST),
        "gbrisky_state: bit 1 -> SAFARI only");
  v = 0x04;
  CHECK(gbs_write_field(s, fc->off[8], &v, 1) == GBS_OK && gbs_finish(s) == GBS_OK, "contest bit back");
  (void)pos;
}

static bool find_flagged_object(const RomGbMap2* g, uint8_t* grp, uint8_t* num, uint8_t* idx, uint16_t* flag) {
  for (int gp = 1; gp <= 60; gp++)
    for (int nm = 1; nm <= 255; nm++) {
      GbMap2Events ev;
      GbMap2Map m;
      if (!rgm2_map(g, gp, nm, &m) || !rgm2_events(g, gp, nm, &ev)) continue;
      for (uint8_t i = 0; i < ev.n_objs; i++) {
        uint16_t f; uint8_t t, o[13];
        if (!rgm2_object_flag(g, &ev, i, &f, &t) || f == 0xFFFF || (f >> 8) == 0xFF || f >= 0x0800) continue;
        if (!rgm2_object_event(g, &ev, i, o) || o[0] == 0) continue;   /* a drawn sprite */
        *grp = gp; *num = nm; *idx = i; *flag = f;
        return true;
      }
    }
  return false;
}

static void test_apply(const RomGbMap2* g, const Game* gm, const FieldCase* fc, const uint32_t* pos) {
  uint32_t len = 0;
  if (!load_file(gm->sav, g_img, sizeof g_img, &len)) { printf("  SKIP %s\n", gm->sav); return; }
  GbSession s;
  Gb2XBuild b;
  Gb2XSnap snap;
  GbsStatus st = GBS_OK;
  CHECK(gbs_open(&s, g_img, len, g_scr, sizeof g_scr) == GBS_OK, "session opens");
  CHECK(gb_session_is_crystal(&s) == gm->crystal, "session version matches");
  /* the corpus save: no spawn flag; seed the two bytes the writer must never touch */
  uint8_t seed[2] = { 0x04, 0x04 };
  CHECK(g_img[pos[10]] == 0, "corpus save has no spawn-after-champion flag");
  CHECK(gbs_write_field(&s, fc->off[8], &seed[0], 1) == GBS_OK && gbs_write_field(&s, fc->off[9], &seed[1], 1) == GBS_OK &&
        gbs_finish(&s) == GBS_OK, "seed STATUS_FLAGS2 = contest, PLAYER_STATE = surf");
  /* normalise: a stale-mirror quirk of the corpus must not read as a stray byte */
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, 5, 6, &b) == GB2W_OK, "build for the normalising pass");
  CHECK(gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_OK && gb2xwarp_restore(&s, &snap) == GBS_OK, "normalising apply+restore");
  memcpy(g_orig, g_img, len);
  build_allow(gm, fc, pos);

  CHECK(gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_OK && snap.valid, "apply (26,1) at block (5,6)");
  (void)check_applied(gm, fc, pos, &b, len);
  GbSession s2;
  memcpy(g_after, g_img, len);
  CHECK(gbs_open(&s2, g_after, len, g_scr, sizeof g_scr) == GBS_OK, "edited image re-parses (checksums good)");
  CHECK(gbs_open(&s, g_img, len, g_scr, sizeof g_scr) == GBS_OK, "reopen the live session");
  CHECK(gb2xwarp_restore(&s, &snap) == GBS_OK, "restore");
  CHECK(memcmp(g_img, g_orig, len) == 0, "restore returns the image bit-identical");

  /* Cherrygrove at block (10,4): people inside the window get structs (the youngster is one of them) */
  CHECK(gb2xwarp_build(g, gm->g, 26, 3, 10, 4, &b) == GB2W_OK && gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_OK, "apply Cherrygrove (10,4)");
  int made = check_applied(gm, fc, pos, &b, len);
  CHECK(made >= 1, "Cherrygrove (10,4): at least one person got an object struct");
  printf("  Cherrygrove (10,4): %d structs made\n", made);
  CHECK(gb2xwarp_restore(&s, &snap) == GBS_OK && memcmp(g_img, g_orig, len) == 0, "restore after Cherrygrove");

  /* every map of the sweep applies cleanly and restores bit-identical */
  int bad = 0, n = 0;
  for (int gp = 1; gp <= 60; gp++)
    for (int nm = 1; nm <= 255; nm++) {
      GbMap2Map m;
      if (!rgm2_map(g, gp, nm, &m)) continue;
      if (gb2xwarp_build(g, gm->g, gp, nm, (int16_t)(m.width - 1), (int16_t)(m.height - 1), &b) != GB2W_OK) { bad++; continue; }
      n++;
      if (gb2xwarp_apply(&s, &b, &snap, &st) != GB2W_OK || stray(len) != 0) bad++;
      if (gb2xwarp_restore(&s, &snap) != GBS_OK || memcmp(g_img, g_orig, len) != 0) bad++;
    }
  CHECK(bad == 0 && n >= 360, "every map: apply (last block) has no stray byte and restore is bit-identical");

  test_risk_state(&s, fc, pos);

  /* hidden stays hidden: a flagged object is masked exactly when its event flag is set */
  uint8_t gp = 0, nm = 0, idx = 0;
  uint16_t flag = 0;
  CHECK(find_flagged_object(g, &gp, &nm, &idx, &flag), "corpus has a flagged object with a sprite");
  CHECK(gb2xwarp_build(g, gm->g, gp, nm, 0, 0, &b) == GB2W_OK && b.flag[idx] == flag, "flagged map builds");
  for (int v = 0; v < 2; v++) {
    CHECK(gbfl_set(&s, gm->g, flag, v != 0) == GBS_OK && gbs_finish(&s) == GBS_OK, "set the object's event flag");
    memcpy(g_orig, g_img, len);
    CHECK(gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_OK, "apply on the flagged map");
    CHECK(g_img[fc->off[1] + 1 + idx] == (v ? 0xFF : 0x00), "event flag set -> object masked; clear -> shown");
    CHECK(gb2xwarp_restore(&s, &snap) == GBS_OK && memcmp(g_img, g_orig, len) == 0, "restore after the flagged apply");
  }

  /* spawn flag: refused untouched, accepted writes the place but never the flag */
  memcpy(g_orig, g_img, len);
  uint8_t sp = 2;
  CHECK(gbs_write_field(&s, pos[10], &sp, 1) == GBS_OK && gbs_finish(&s) == GBS_OK, "set the spawn flag");
  memcpy(g_orig, g_img, len);
  CHECK(gb2xwarp_build(g, gm->g, 26, 1, 5, 6, &b) == GB2W_OK, "rebuild");
  CHECK(gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_SPAWN_FLAG && !snap.valid && memcmp(g_img, g_orig, len) == 0,
        "spawn flag set, not accepted: refused, nothing written");
  b.accept = 0x02;
  CHECK(gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_SPAWN_FLAG && memcmp(g_img, g_orig, len) == 0,
        "an unrelated accept bit does not accept");
  b.accept = GB2W_ACCEPT_SPAWN;
  CHECK(gb2xwarp_apply(&s, &b, &snap, &st) == GB2W_OK && g_img[pos[10]] == 2 && g_img[pos[0]] == 26,
        "accepted: the place is written, the flag byte is not");
  CHECK(stray(len) == 0, "accepted write: still no stray byte");
  CHECK(gb2xwarp_restore(&s, &snap) == GBS_OK && memcmp(g_img, g_orig, len) == 0, "restore after the accepted write");
  sp = 0;
  CHECK(gbs_write_field(&s, pos[10], &sp, 1) == GBS_OK && gbs_finish(&s) == GBS_OK, "clear the spawn flag");
  memcpy(g_orig, g_img, len);

  /* argument validation: nothing written */
  Gb2XBuild bad_b;
  memset(&bad_b, 0, sizeof bad_b);
  CHECK(gb2xwarp_apply(&s, &bad_b, &snap, &st) == GB2W_BAD_MAP && !snap.valid, "an un-built (valid 0) build is refused");
  CHECK(gb2xwarp_apply(NULL, &b, &snap, &st) == GB2W_BAD_MAP && gb2xwarp_apply(&s, NULL, &snap, &st) == GB2W_BAD_MAP &&
        gb2xwarp_apply(&s, &b, NULL, &st) == GB2W_BAD_MAP, "NULL arguments refused");
  Gb2XBuild other = b;
  other.game = gm->crystal ? GBF_G_GS : GBF_G_CRYSTAL;
  CHECK(gb2xwarp_apply(&s, &other, &snap, &st) == GB2W_BAD_MAP && memcmp(g_img, g_orig, len) == 0,
        "a build made for the other game is refused");
  Gb2XSnap inv;
  memset(&inv, 0, sizeof inv);
  CHECK(gb2xwarp_restore(&s, &inv) == GBS_ERR_ARG && gb2xwarp_restore(NULL, &snap) == GBS_ERR_ARG, "restore refuses an invalid snapshot / NULL");
  CHECK(memcmp(g_img, g_orig, len) == 0, "refusals wrote nothing");
}

static void run_game(const Game* gm, const FieldCase* fc, const uint32_t* pos) {
  static uint8_t rom[0x200000 + 0x100];
  Mem m = { rom, 0 };
  RomGbMap2 g;
  printf("  -- %s\n", gm->rom);
  if (!load_file(gm->rom, rom, sizeof rom, &m.len)) { printf("  SKIP %s (not present)\n", gm->rom); return; }
  CHECK(rgm2_open(&g, rd_mem, &m, m.len, g_rscratch, sizeof g_rscratch), "ROM map tables locate");
  test_build_pure(&g, gm);
  test_scene(&g, gm);
  test_sweep(&g, gm, &m);
  test_apply(&g, gm, fc, pos);
}

int main(void) {
  printf("host_gb2xwarp_test\n");
  test_fields();
  for (int i = 0; i < 2; i++) run_game(&k_games[i], &k_fc[i], k_pos[i]);
  printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_check, g_fail);
  return g_fail ? 1 : 0;
}

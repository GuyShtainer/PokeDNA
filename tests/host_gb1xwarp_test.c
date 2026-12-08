/* Host (PC) test for the Gen-1 CROSS-MAP write (gb1xwarp_build / _apply / _restore, P472-X3)
 * on the corpus Red and Yellow saves + ROMs. Skips (exit 0) without the corpus.
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gb1xwarp_test.c \
 *      source/gb1_warp.c source/rom_gbmap.c source/gb_session.c source/gb_fields.c \
 *      source/gb_editor.c source/gb_edit.c source/gen1_save.c source/gen1_write.c \
 *      source/gen2_save.c source/gen2_write.c source/data_tables.c source/gb_sprite_codec.c \
 *      source/rom_gbsprite.c source/rom_gbbase.c source/rom_gblearn.c source/gb_new_mon.c \
 *      source/gb_trainer.c source/gb_bag.c source/gb_daycare.c source/gb_clock.c source/gb_fly.c \
 *      source/gb_boxnames.c source/gb_flags.c source/gb_flags_rw.c source/gb_hof.c source/gb_dex.c \
 *      source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gen3_to_gb.c \
 *      source/gb_moves_legal.c source/gen3_mon.c source/gen3_box.c source/evolutions.c \
 *      source/gen3_save.c source/gen3_edit.c source/gen3_daycare.c \
 *      -o /tmp/hgb1xw && /tmp/hgb1xw
 *
 * ORACLE: every expected byte below is computed HERE from the ROM readers (rgm1_header_raw,
 * rgm1_objects, rgm1x_song, rgm1x_wild, rgm1x_sprite_set, rgm1_tileset_row) and the game's own
 * rules (pokered home/overworld.asm LoadMapHeader, numbers only), never by calling
 * gb1xwarp_build. The build is also checked against the one map state the game itself wrote:
 * the corpus save's own saved map, rebuilt at its own position.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "gb1_warp.h"
#include "gb_fields.h"
#include "gen1_save.h"

#define ROMS "/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms/gb"

static int g_fail = 0, g_check = 0, g_ran = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct { const uint8_t* buf; uint32_t size; uint32_t fail_at; uint32_t calls; } MemCtx;
static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  MemCtx* m = (MemCtx*)ctx;
  m->calls++;
  if (m->fail_at && m->calls >= m->fail_at) return false;   /* injected reader failure */
  if (off >= m->size || len > m->size - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}

static uint8_t* load(const char* name, long* n) {
  char p[512]; snprintf(p, sizeof p, "%s/%s", ROMS, name);
  FILE* f = fopen(p, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t* b = (uint8_t*)malloc((size_t)*n);
  if (!b || fread(b, 1, (size_t)*n, f) != (size_t)*n) { free(b); fclose(f); return NULL; }
  fclose(f);
  return b;
}

typedef struct {
  const char* name; const char* rom; const char* sav; int yellow;
  uint8_t save_map;       /* the corpus save's own map (indoors) */
} Game;
static const Game GAMES[] = {
  { "Red",    "Red.gb",    "Red.sav",    0, 0x29 },
  { "Yellow", "Yellow.gb", "Yellow.sav", 1, 0x82 },
};

/* ---- the declared write set ---- */
#define OFF_CHECKSUM 0x3523u
static uint32_t F(GbField f) { return gbf_off(GBF_G_RED, f); }
static int declared(uint32_t o) {
  if (o == OFF_CHECKSUM) return 1;
  if (o >= F(GBF_G1_MAPHDR_CACHE) && o < F(GBF_G1_MAPHDR_CACHE) + 475u) return 1;
  if (o >= F(GBF_G1_WILD_GRASS) && o < F(GBF_G1_WILD_GRASS) + 21u) return 1;
  if (o >= F(GBF_G1_WILD_WATER) && o < F(GBF_G1_WILD_WATER) + 21u) return 1;
  if (o >= F(GBF_G1_SPRITE_STATE) && o < F(GBF_G1_SPRITE_STATE) + 512u) return 1;
  return 0;
}

typedef struct {
  const Game* g;
  uint8_t* rom; long rn; MemCtx mc;
  RomGbMap1 g1; RomGbMap1X x1;
  uint8_t* sav; long sn;
} Env;

static uint8_t sc_rom[ROM_GBMAP_SCRATCH_MIN];

static int env_open(Env* e, const Game* g) {
  memset(e, 0, sizeof *e);
  e->g = g;
  e->rom = load(g->rom, &e->rn);
  e->sav = load(g->sav, &e->sn);
  if (!e->rom || !e->sav) { free(e->rom); free(e->sav); return 0; }
  e->mc.buf = e->rom; e->mc.size = (uint32_t)e->rn;
  chk(g->name, "rgm1_open", rgm1_open(&e->g1, mem_read, &e->mc, (uint32_t)e->rn, sc_rom, sizeof sc_rom));
  chk(g->name, "rgm1x_open", rgm1x_open(&e->x1, &e->g1, sc_rom, sizeof sc_rom));
  return 1;
}

/* One working copy of the save plus its session. */
typedef struct { uint8_t* img; uint8_t scratch[GBS_SCRATCH_BYTES]; GbSession s; } Work;
static int work_open(Work* w, const Env* e) {
  w->img = (uint8_t*)malloc((size_t)e->sn);
  if (!w->img) return 0;
  memcpy(w->img, e->sav, (size_t)e->sn);
  return gbs_open(&w->s, w->img, (uint32_t)e->sn, w->scratch, sizeof w->scratch) == GBS_OK && w->s.gen == GB_GEN1;
}

/* ---- independent expectation, field by field, from the readers ---- */
static int cmp(const uint8_t* img, uint32_t off, const uint8_t* want, uint32_t n) { return memcmp(img + off, want, n) == 0; }

static void verify_state(const Env* e, const uint8_t* img, const uint8_t* before, uint8_t map, int bx, int by, const char* tag) {
  const char* who = e->g->name;
  char m[160];
  const RomGbMap1* g = &e->g1; const RomGbMap1X* x = &e->x1;
  GbMap1Header h; uint8_t raw[ROM_GBMAP1_HDR_MAX]; int len = 0; GbMap1Objects o;
  chk(who, "reader: header", rgm1_header(g, map, &h) && rgm1_header_raw(g, map, raw, &len) && rgm1_objects(g, &h, &o));
  uint32_t c = F(GBF_G1_MAPHDR_CACHE);   /* 0x2607 */

  /* music */
  uint8_t mus = 0, bank = 0;
  chk(who, "reader: song", rgm1x_song(x, map, &mus, &bank));
  snprintf(m, sizeof m, "%s: music id/bank", tag); chk(who, m, img[c] == mus && img[c + 1] == bank);
  /* position: map, viewptr = 0xC6E8 + 7 + W + (W+6)*by + bx, coords, block coords */
  uint32_t vp = 0xC6E8u + 7u + h.width + (uint32_t)(h.width + 6u) * (uint32_t)by + (uint32_t)bx;
  snprintf(m, sizeof m, "%s: wCurMap", tag); chk(who, m, img[F(GBF_MAP_ID)] == map);
  snprintf(m, sizeof m, "%s: view pointer", tag); chk(who, m, img[F(GBF_POS_VIEWPTR)] == (vp & 0xFF) && img[F(GBF_POS_VIEWPTR) + 1] == (vp >> 8));
  snprintf(m, sizeof m, "%s: Y/X coords", tag); chk(who, m, img[F(GBF_POS_Y)] == by * 2 && img[F(GBF_POS_X)] == bx * 2);
  snprintf(m, sizeof m, "%s: block coords 0", tag); chk(who, m, img[F(GBF_POS_YBLOCK)] == 0 && img[F(GBF_POS_XBLOCK)] == 0);
  /* header: tileset (bit 7 clear), h, w, pointers, mask */
  snprintf(m, sizeof m, "%s: tileset byte plain (bit 7 clear)", tag); chk(who, m, img[0x2613] == raw[0] && (img[0x2613] & 0x80) == 0);
  snprintf(m, sizeof m, "%s: height/width", tag); chk(who, m, img[0x2614] == raw[1] && img[0x2615] == raw[2]);
  snprintf(m, sizeof m, "%s: block/text/script pointers", tag); chk(who, m, cmp(img, 0x2616, raw + 3, 6));
  snprintf(m, sizeof m, "%s: connection mask", tag); chk(who, m, img[0x261c] == raw[9]);
  /* connection slots N,S,W,E at 0x261d + 11*d; present ones in ROM order, absent 0xFF */
  {
    int used = 0, ok = 1;
    for (int d = 0; d < 4; d++) {
      int bit = 3 - d;
      uint32_t so = 0x261dU + 11U * (uint32_t)d;
      if (raw[9] & (1 << bit)) { ok &= cmp(img, so, raw + 10 + 11 * used, 11); used++; }
      else ok &= (img[so] == 0xFF);
    }
    snprintf(m, sizeof m, "%s: four connection headers", tag); chk(who, m, ok);
  }
  /* border block, warps */
  snprintf(m, sizeof m, "%s: border block", tag); chk(who, m, img[0x2659] == o.border_block);
  snprintf(m, sizeof m, "%s: warp count", tag); chk(who, m, img[0x265a] == o.nwarps);
  { int ok = 1; for (unsigned i = 0; i < o.nwarps; i++) ok &= cmp(img, 0x265bU + 4U * i, o.warps[i], 4);
    snprintf(m, sizeof m, "%s: every warp entry", tag); chk(who, m, ok);
    ok = 1; for (unsigned i = o.nwarps * 4u; i < 128u; i++) ok &= (img[0x265bU + i] == 0);
    snprintf(m, sizeof m, "%s: unused warp bytes zero", tag); chk(who, m, ok); }
  snprintf(m, sizeof m, "%s: wDestinationWarpID", tag); chk(who, m, img[0x26db] == 0xFF);
  /* signs */
  snprintf(m, sizeof m, "%s: sign count", tag); chk(who, m, img[0x275c] == o.nsigns);
  { int ok = 1; for (unsigned i = 0; i < o.nsigns; i++)
      ok &= img[0x275dU + 2U * i] == o.signs[i][0] && img[0x275eU + 2U * i] == o.signs[i][1] && img[0x277dU + i] == o.signs[i][2];
    snprintf(m, sizeof m, "%s: sign coords + text ids", tag); chk(who, m, ok); }
  /* people */
  snprintf(m, sizeof m, "%s: wNumSprites, offsets 0", tag); chk(who, m, img[0x278d] == o.nobjs && img[0x278e] == 0 && img[0x278f] == 0);
  { int ok = 1; unsigned i;
    for (i = 0; i < o.nobjs; i++) {
      const uint8_t* r = o.obj[i].raw;
      ok &= img[0x2790U + 2U * i] == r[4] && img[0x2791U + 2U * i] == (r[5] & 0x3F);
      if (o.obj[i].kind == GBMAP1_OBJ_TRAINER) ok &= img[0x27b0U + 2U * i] == r[6] && img[0x27b1U + 2U * i] == r[7];
      else if (o.obj[i].kind == GBMAP1_OBJ_ITEM) ok &= img[0x27b0U + 2U * i] == r[6] && img[0x27b1U + 2U * i] == 0;
      else ok &= img[0x27b0U + 2U * i] == 0 && img[0x27b1U + 2U * i] == 0;
    }
    snprintf(m, sizeof m, "%s: wMapSpriteData + extra", tag); chk(who, m, ok);
    ok = 1; for (i = o.nobjs * 2u; i < 32u; i++) ok &= img[0x2790U + i] == 0 && img[0x27b0U + i] == 0;
    snprintf(m, sizeof m, "%s: unused sprite-data bytes zero", tag); chk(who, m, ok); }
  snprintf(m, sizeof m, "%s: Height2/Width2", tag); chk(who, m, img[0x27d0] == 2 * h.height && img[0x27d1] == 2 * h.width);
  /* tileset row */
  { uint8_t row[ROM_GBMAP1_TSROW];
    chk(who, "reader: tileset row", rgm1_tileset_row(g, h.tileset_id, row));
    snprintf(m, sizeof m, "%s: tileset row 0x27d7", tag); chk(who, m, cmp(img, 0x27d7, row, 11)); }
  /* wild */
  { GbMap1Wild w; uint8_t gw[21] = {0}, ww[21] = {0};
    chk(who, "reader: wild", rgm1x_wild(x, map, &w));
    if (w.grass_n) { gw[0] = w.grass_rate; memcpy(gw + 1, w.grass, 20); }
    if (w.water_n) { ww[0] = w.water_rate; memcpy(ww + 1, w.water, 20); }
    snprintf(m, sizeof m, "%s: wild grass block", tag); chk(who, m, cmp(img, 0x2b33, gw, 21));
    snprintf(m, sizeof m, "%s: wild water block", tag); chk(who, m, cmp(img, 0x2b50, ww, 21)); }
  /* sprite set: outdoor from the reader at the written coordinates; indoor kept */
  if (map < x->outdoor_maps) {
    uint8_t set[11], id = 0;
    chk(who, "reader: sprite set", rgm1x_sprite_set(x, map, (uint8_t)(bx * 2), (uint8_t)(by * 2), set, &id));
    snprintf(m, sizeof m, "%s: wSpriteSet + id (outdoor)", tag); chk(who, m, cmp(img, 0x2649, set, 11) && img[0x2654] == id);
  } else {
    snprintf(m, sizeof m, "%s: wSpriteSet kept (indoor)", tag); chk(who, m, memcmp(img + 0x2649, before + 0x2649, 12) == 0);
  }
  /* sprite state: slot 0 kept; slots 1..n: picture/Y/X/move; image index 0xFF; the rest zero but image 0xFF */
  { int ok = 1; unsigned i;
    ok &= memcmp(img + 0x2d2c, before + 0x2d2c, 16) == 0 && memcmp(img + 0x2d2c + 256, before + 0x2d2c + 256, 16) == 0;
    snprintf(m, sizeof m, "%s: player slot 0 kept", tag); chk(who, m, ok);
    ok = 1;
    for (i = 0; i < o.nobjs; i++) {
      const uint8_t* d1 = img + 0x2d2c + 16u * (i + 1u); const uint8_t* d2 = img + 0x2d2c + 256u + 16u * (i + 1u);
      ok &= d1[0] == o.obj[i].raw[0] && d2[4] == o.obj[i].raw[1] && d2[5] == o.obj[i].raw[2] && d2[6] == o.obj[i].raw[3];
    }
    snprintf(m, sizeof m, "%s: each person's slot (picture, Y, X, movement)", tag); chk(who, m, ok);
    ok = 1;
    for (i = 1; i < 16; i++) ok &= img[0x2d2c + 16u * i + 2u] == 0xFF;
    snprintf(m, sizeof m, "%s: image index 0xFF in slots 1..15 (hidden objects included)", tag); chk(who, m, ok);
    ok = 1;
    for (i = o.nobjs + 1u; i < 16; i++) {
      const uint8_t* d1 = img + 0x2d2c + 16u * i; const uint8_t* d2 = img + 0x2d2c + 256u + 16u * i;
      for (unsigned k = 0; k < 16; k++) { if (k != 2) ok &= d1[k] == 0; ok &= d2[k] == 0; }
    }
    snprintf(m, sizeof m, "%s: unused slots otherwise zero", tag); chk(who, m, ok); }
}

static void check_subset(const Env* e, const uint8_t* before, const uint8_t* after, const char* tag) {
  int bad = 0; unsigned changed = 0;
  for (uint32_t i = 0; i < (uint32_t)e->sn; i++) if (before[i] != after[i]) { changed++; if (!declared(i)) { bad++; if (bad < 4) printf("    outside set: 0x%04x\n", i); } }
  char m[160]; snprintf(m, sizeof m, "%s: every changed byte inside the declared set (%u changed)", tag, changed);
  chk(e->g->name, m, bad == 0 && changed > 0);
  printf("    [%s %s] changed bytes: %u\n", e->g->name, tag, changed);
}

/* one build+apply from `base` image; returns the written image (malloc'd) */
static uint8_t* place(const Env* e, const uint8_t* base_img, uint8_t map, int bx, int by, int expect_rc, const char* tag, GbSession** keep, Work* wk) {
  (void)keep;
  memcpy(wk->img, base_img, (size_t)e->sn);
  static Gb1XBuild b; static Gb1XSnap sn;
  int rc = gb1xwarp_build(&e->g1, &e->x1, map, (int16_t)bx, (int16_t)by, wk->img + F(GBF_G1_SPRITE_STATE), &b);
  char m[160]; snprintf(m, sizeof m, "%s: build rc %d == %d", tag, rc, expect_rc); chk(e->g->name, m, rc == expect_rc);
  if (rc != GB1XW_OK) return NULL;
  GbsStatus st = GBS_OK;
  rc = gb1xwarp_apply(&wk->s, &b, &sn, &st);
  snprintf(m, sizeof m, "%s: apply OK (rc %d st %d)", tag, rc, (int)st); chk(e->g->name, m, rc == GB1XW_OK);
  uint8_t* out = (uint8_t*)malloc((size_t)e->sn);
  memcpy(out, wk->img, (size_t)e->sn);
  return out;
}

static void case_target(const Env* e, uint8_t map, int bx, int by, const char* tag) {
  Work w; if (!work_open(&w, e)) { chk(e->g->name, "work_open", 0); return; }
  const uint8_t* before = e->sav;
  uint8_t* after = place(e, before, map, bx, by, GB1XW_OK, tag, NULL, &w);
  if (!after) { free(w.img); return; }
  check_subset(e, before, after, tag);
  verify_state(e, after, before, map, bx, by, tag);
  if (e->g->yellow) {
    char m[96]; snprintf(m, sizeof m, "%s: Yellow Pikachu flag bit 4 and spawn 2", tag);
    chk(e->g->name, m, (after[0x26dc] & 0x10) && after[0x26dd] == 2);
    snprintf(m, sizeof m, "%s: Yellow happiness/mood untouched", tag);
    chk(e->g->name, m, after[0x271c] == before[0x271c] && after[0x271d] == before[0x271d]);
  } else {
    char m[96]; snprintf(m, sizeof m, "%s: Red 0x26dc/0x26dd untouched", tag);
    chk(e->g->name, m, after[0x26dc] == before[0x26dc] && after[0x26dd] == before[0x26dd]);
  }
  { char m[96]; snprintf(m, sizeof m, "%s: surf state, toggle flags untouched", tag);
    chk(e->g->name, m, after[0x29ac] == before[0x29ac] && memcmp(after + F(GBF_TOGGLE_OBJ_FLAGS), before + F(GBF_TOGGLE_OBJ_FLAGS), 32) == 0); }
  /* (c) restore: byte for byte */
  { static Gb1XBuild b2; static Gb1XSnap sn2; GbsStatus st = GBS_OK;
    memcpy(w.img, before, (size_t)e->sn);
    int rc = gb1xwarp_build(&e->g1, &e->x1, map, (int16_t)bx, (int16_t)by, w.img + F(GBF_G1_SPRITE_STATE), &b2);
    rc |= gb1xwarp_apply(&w.s, &b2, &sn2, &st);
    char m[96]; snprintf(m, sizeof m, "%s: apply again", tag); chk(e->g->name, m, rc == 0);
    chk(e->g->name, "restore ok", gb1xwarp_restore(&w.s, &sn2) == GBS_OK);
    snprintf(m, sizeof m, "%s: restore gives the original bytes back (whole file)", tag);
    chk(e->g->name, m, memcmp(w.img, before, (size_t)e->sn) == 0); }
  free(after); free(w.img);
}

/* the build for the save's OWN map at its OWN position vs what the game wrote */
static void case_self(const Env* e) {
  const char* who = e->g->name;
  static Gb1XBuild b;
  uint8_t map = e->sav[F(GBF_MAP_ID)];
  chk(who, "save map is the expected indoor map", map == e->g->save_map);
  int bx = e->sav[F(GBF_POS_X)] >> 1, by = e->sav[F(GBF_POS_Y)] >> 1;
  int rc = gb1xwarp_build(&e->g1, &e->x1, map, (int16_t)bx, (int16_t)by, e->sav + F(GBF_G1_SPRITE_STATE), &b);
  chk(who, "self: build ok", rc == GB1XW_OK);
  if (rc) return;
  /* fields the game itself filled; bytes the game leaves stale (unused warps...) are not compared */
  chk(who, "self: tileset/h/w/pointers/mask == the game's", memcmp(b.hdr, e->sav + 0x2613, 10) == 0);
  chk(who, "self: music == the game's", b.music[0] == e->sav[0x2607] && b.music[1] == e->sav[0x2608]);
  chk(who, "self: tileset row == the game's", memcmp(b.tsrow, e->sav + 0x27d7, 11) == 0);
  int ok = b.bgwarp[0] == e->sav[0x2659] && b.bgwarp[1] == e->sav[0x265a] && memcmp(b.bgwarp + 2, e->sav + 0x265b, 4u * b.bgwarp[1]) == 0;
  chk(who, "self: border block + warps == the game's", ok);
  ok = b.objs[0] == e->sav[0x275c] && b.objs[49] == e->sav[0x278d] && b.objs[116] == e->sav[0x27d0] && b.objs[117] == e->sav[0x27d1];
  chk(who, "self: sign/sprite counts + Height2/Width2 == the game's", ok);
  ok = memcmp(b.objs + 52, e->sav + 0x2790, 2u * b.objs[49]) == 0 && memcmp(b.objs + 84, e->sav + 0x27b0, 2u * b.objs[49]) == 0;
  chk(who, "self: wMapSpriteData + extra == the game's", ok);
  ok = b.pos[0] == e->sav[0x260a] && b.pos[1] == e->sav[0x260b] && b.pos[2] == e->sav[0x260c];
  chk(who, "self: map id + view pointer == the game's", ok);
  { int cn = 0; for (int d = 0; d < 4; d++) { uint8_t* so = b.hdr + 10 + 11 * d; if (so[0] != 0xFF) cn += memcmp(so, e->sav + 0x261d + 11 * d, 11) != 0; else cn += e->sav[0x261d + 11 * d] != 0xFF; }
    chk(who, "self: connection slots == the game's", cn == 0); }
  { int pic = 1; for (unsigned i = 0; i < b.objs[49]; i++) pic &= b.sprites[16 * (i + 1)] == e->sav[0x2d2c + 16 * (i + 1)];
    chk(who, "self: people's picture ids == the game's slots", pic); }
}

/* synthetic cases */
static void case_synth(const Env* e) {
  const char* who = e->g->name;
  static Gb1XBuild b; Work w; if (!work_open(&w, e)) { chk(who, "synth work_open", 0); return; }
  uint8_t* spr = w.img + F(GBF_G1_SPRITE_STATE);
  GbMap1Header h; chk(who, "Route 1 header", rgm1_header(&e->g1, 0x0C, &h));
  chk(who, "bx == width refused", gb1xwarp_build(&e->g1, &e->x1, 0x0C, h.width, 0, spr, &b) == GB1XW_OUT_OF_BOUNDS && !b.valid);
  chk(who, "by == height refused", gb1xwarp_build(&e->g1, &e->x1, 0x0C, 0, h.height, spr, &b) == GB1XW_OUT_OF_BOUNDS && !b.valid);
  chk(who, "negative block refused", gb1xwarp_build(&e->g1, &e->x1, 0x0C, -1, 0, spr, &b) == GB1XW_OUT_OF_BOUNDS);
  chk(who, "map id past the table refused", gb1xwarp_build(&e->g1, &e->x1, 0xF9, 0, 0, spr, &b) == GB1XW_BAD_MAP);
  chk(who, "NULL old sprite state refused", gb1xwarp_build(&e->g1, &e->x1, 0x0C, 0, 0, NULL, &b) == GB1XW_ARG);
  RomGbMap1X bad = e->x1; bad.ok = 0;
  chk(who, "reader table not ok refused", gb1xwarp_build(&e->g1, &bad, 0x0C, 0, 0, spr, &b) == GB1XW_ARG);
  /* a failing reader at every position of the sequence: nothing built, save untouched */
  { MemCtx mc = e->mc; RomGbMap1 g = e->g1; RomGbMap1X x = e->x1; g.read = mem_read; g.ctx = &mc; x.read = mem_read; x.ctx = &mc;
    mc.fail_at = 0; mc.calls = 0;
    int rc = gb1xwarp_build(&g, &x, 0x01, 5, 5, spr, &b);
    chk(who, "reference build for the reader sweep", rc == GB1XW_OK);
    uint32_t total = mc.calls; int allrefused = 1, valid_left = 0;
    for (uint32_t k = 1; k <= total; k++) {
      mc.calls = 0; mc.fail_at = k;
      int r = gb1xwarp_build(&g, &x, 0x01, 5, 5, spr, &b);
      if (r == GB1XW_OK) allrefused = 0;
      if (r != GB1XW_OK && b.valid) valid_left = 1;
    }
    printf("    [%s] reader-failure sweep over %u ROM reads\n", who, total);
    chk(who, "every injected reader failure refused the build", allrefused);
    chk(who, "a refused build leaves valid == 0", !valid_left);
    uint8_t keep[64]; memcpy(keep, w.img + 0x2607, 64);
    GbsStatus st = GBS_OK; static Gb1XSnap sn; memset(&b, 0, sizeof b);
    chk(who, "apply of a never-built (invalid) build refused", gb1xwarp_apply(&w.s, &b, &sn, &st) == GB1XW_ARG);
    chk(who, "save untouched after the refusal", memcmp(w.img, e->sav, (size_t)e->sn) == 0 && memcmp(keep, w.img + 0x2607, 64) == 0); }
  /* an indoor target keeps wSpriteSet (hidden-object slots: image 0xFF is asserted per target) */
  free(w.img);
}

/* Route 1 (outdoor) then Oak's Lab (indoor): wLastMap rule; then indoor -> indoor keeps it */
static void case_chain(const Env* e) {
  const char* who = e->g->name;
  Work w; if (!work_open(&w, e)) { chk(who, "chain work_open", 0); return; }
  uint8_t* a = place(e, e->sav, 0x0C, 5, 10, GB1XW_OK, "chain route1", NULL, &w);
  if (!a) { free(w.img); return; }
  uint8_t* b = place(e, a, 0x28, 2, 3, GB1XW_OK, "chain lab", NULL, &w);
  if (b) {
    chk(who, "outdoor -> indoor: wLastMap = the old (outdoor) map", b[F(GBF_LAST_MAP)] == 0x0C);
    uint8_t* c = place(e, b, 0x29, 3, 3, GB1XW_OK, "chain indoor-indoor", NULL, &w);
    if (c) { chk(who, "indoor -> indoor: wLastMap unchanged", c[F(GBF_LAST_MAP)] == b[F(GBF_LAST_MAP)]); free(c); }
    uint8_t* d = place(e, b, 0x01, 10, 9, GB1XW_OK, "chain to outdoor", NULL, &w);
    if (d) { chk(who, "indoor -> outdoor: wLastMap unchanged", d[F(GBF_LAST_MAP)] == b[F(GBF_LAST_MAP)]); free(d); }
    free(b);
  }
  chk(who, "outdoor target from indoor save: wLastMap unchanged", a[F(GBF_LAST_MAP)] == e->sav[F(GBF_LAST_MAP)]);
  /* outdoor -> outdoor keeps wLastMap too (kills "set for any target") */
  uint8_t* oo = place(e, a, 0x01, 10, 9, GB1XW_OK, "chain outdoor-outdoor", NULL, &w);
  if (oo) { chk(who, "outdoor -> outdoor: wLastMap unchanged", oo[F(GBF_LAST_MAP)] == a[F(GBF_LAST_MAP)]); free(oo); }
  /* a map with wild WATER data: the water block must be written (the grass-only maps above cannot tell) */
  { uint8_t wm = 0xFF;
    for (unsigned m = 0; m < e->x1.outdoor_maps && wm == 0xFF; m++) {
      GbMap1Wild ww; if (rgm1x_wild(&e->x1, (uint8_t)m, &ww) && ww.water_n) wm = (uint8_t)m;
    }
    chk(who, "found an outdoor map with water encounters", wm != 0xFF);
    if (wm != 0xFF) { uint8_t* wr = place(e, e->sav, wm, 0, 0, GB1XW_OK, "chain water map", NULL, &w);
      if (wr) { verify_state(e, wr, e->sav, wm, 0, 0, "chain water map"); free(wr); } } }
  free(a); free(w.img);
}

/* a person with a toggleable flag: the slot is built like any other; the save's flags stay */
static void case_toggle(const Env* e) {
  const char* who = e->g->name;
  Work w; if (!work_open(&w, e)) { chk(who, "toggle work_open", 0); return; }
  /* Route 2? find a map with a toggleable object and a person to compare against */
  uint8_t tmap = 0xFF; GbMap1Toggle tg[16]; uint8_t tn = 0;
  for (unsigned m = 0; m < 0x25 && tmap == 0xFF; m++) {
    if (rgm1x_toggles(&e->x1, (uint8_t)m, tg, 16, &tn) && tn > 0) tmap = (uint8_t)m;
  }
  if (tmap == 0xFF) {
    for (unsigned m = 0x25; m < e->g1.num_maps && tmap == 0xFF; m++)
      if (rgm1x_toggles(&e->x1, (uint8_t)m, tg, 16, &tn) && tn > 0) tmap = (uint8_t)m;
  }
  chk(who, "found a map with a toggleable object", tmap != 0xFF);
  if (tmap == 0xFF) { free(w.img); return; }
  GbMap1Header h; chk(who, "toggle map header", rgm1_header(&e->g1, tmap, &h));
  /* mark every toggleable object of that map hidden in the save (flag set = hidden), then place */
  uint32_t fo = F(GBF_TOGGLE_OBJ_FLAGS);
  for (unsigned i = 0; i < tn; i++) w.img[fo + (tg[i].toggle_id >> 3)] |= (uint8_t)(1u << (tg[i].toggle_id & 7));
  uint8_t* hid_before = (uint8_t*)malloc((size_t)e->sn); memcpy(hid_before, w.img, (size_t)e->sn);
  uint8_t* r = place(e, hid_before, tmap, 0, 0, GB1XW_OK, "toggle (flags set)", NULL, &w);
  if (r) {
    GbMap1Objects o; chk(who, "toggle objects", rgm1_objects(&e->g1, &h, &o));
    int ok = 1;
    for (unsigned i = 0; i < tn; i++) {
      unsigned slot = tg[i].obj;      /* the game's toggle list uses the map-local sprite id (1-based) */
      if (slot >= 1 && slot <= 15) ok &= r[0x2d2c + 16u * slot + 2u] == 0xFF;
    }
    chk(who, "hidden objects: slot image index stays 0xFF (the game hides them each frame)", ok);
    chk(who, "toggle flags untouched by the write", memcmp(r + fo, hid_before + fo, 32) == 0);
    printf("    [%s] toggle map 0x%02x, %u toggleable objects\n", who, tmap, tn);
    free(r);
  }
  free(hid_before); free(w.img);
}

int main(void) {
  for (unsigned gi = 0; gi < sizeof GAMES / sizeof GAMES[0]; gi++) {
    Env e;
    if (!env_open(&e, &GAMES[gi])) { printf("  [%s] SKIP (corpus absent)\n", GAMES[gi].name); continue; }
    g_ran++;
    printf("  [%s] sizeof(Gb1XBuild)=%zu sizeof(Gb1XSnap)=%zu\n", GAMES[gi].name, sizeof(Gb1XBuild), sizeof(Gb1XSnap));
    case_self(&e);
    case_target(&e, 0x0C, 5, 10, "Route 1 (5,10)");
    case_target(&e, 0x01, 10, 9, "Viridian City (10,9)");
    case_target(&e, 0x28, 2, 3, "Oak's Lab (2,3)");
    case_target(&e, 0x00, 5, 5, "Pallet Town (5,5)");
    case_chain(&e);
    case_toggle(&e);
    case_synth(&e);
    free(e.rom); free(e.sav);
  }
  if (!g_ran) { printf("host_gb1xwarp_test: SKIP (no corpus)\n"); return 0; }
  printf("host_gb1xwarp_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

/* P472-Z1-C: the region view of the Game Boy map screens; see pdna_gbregion.h. The pure half comes first and compiles on the PC
 * (-DPDNA_GBREGION_HOST_TEST); the screen half is GBA-only. Clean-room: the decomps gave table shapes, every number below was
 * measured on the corpus ROMs (tests/host_gbtown_test.c pins them). */
#include "pdna_gbregion.h"

#include <string.h>

#ifndef PDNA_GBREGION_HOST_TEST
#include <tonc.h>
#include "gb_lz.h"
#include "snd.h"
#include "ui.h"
#endif

/* ----------------------------------------------------------------- the ladder -- */
uint8_t gbrgn_next_level(uint8_t level, bool zoom_in) {
  if (level > GBRGN_LEVEL_REGION) level = GBRGN_LEVEL_REGION;
  if (zoom_in) return level > 0u ? (uint8_t)(level - 1u) : 0u;
  return level < GBRGN_LEVEL_REGION ? (uint8_t)(level + 1u) : GBRGN_LEVEL_REGION;
}

/* ----------------------------------------------------------------- nodes -- */
/* Gen 1: the cell (x, y) of RomGbTown is the 16 x 16 pixel cursor's top-left at pixel (x*8 + 16, y*8 + 8) of the 160 x 144 screen:
 * tile column x + 2, row y + 1 (measured on the rendered map, see the lane report). */
#define G1_TILE_DX 2u
#define G1_TILE_DY 1u

static bool add_node(GbRgnNode* out, uint8_t* n, uint8_t max, uint8_t cx, uint8_t cy, uint8_t key, uint16_t name_ptr) {
  for (uint8_t i = 0; i < *n; i++)
    if (out[i].cx == cx && out[i].cy == cy) return true;   /* one place per cell: the first (lowest id / row) keeps it */
  if (*n >= max) return false;
  out[*n].cx = cx; out[*n].cy = cy; out[*n].key = key; out[*n].pad = 0; out[*n].name_ptr = name_ptr;
  (*n)++;
  return true;
}

uint8_t gbrgn1_nodes(const RomGbTown* t, GbRgnNode* out, uint8_t max) {
  uint8_t n = 0;
  if (!t || !out || t->gen != 1u) return 0;
  for (uint8_t id = 0; id < RGT1_FIRST_INDOOR; id++) {
    uint8_t x, y; uint16_t np;
    if (id == 11u) continue;   /* the unused row (cell 0,0) */
    if (!rgt1_entry(t, id, &x, &y, &np)) return 0;
    if (!add_node(out, &n, max, (uint8_t)(x + G1_TILE_DX), (uint8_t)(y + G1_TILE_DY), id, np)) return n;
  }
  /* the indoor groups: the first id of group i is the previous row's ceiling (row 0 starts at the first indoor id) */
  uint8_t first = RGT1_FIRST_INDOOR;
  for (uint8_t i = 0; i < t->int_n; i++) {
    uint8_t x, y; uint16_t np;
    if (!rgt1_entry(t, first, &x, &y, &np)) break;
    if (!add_node(out, &n, max, (uint8_t)(x + G1_TILE_DX), (uint8_t)(y + G1_TILE_DY), first, np)) return n;
    uint8_t ceil_id = 0;
    if (!t->read || !t->read(t->ctx, t->int_off + (uint32_t)i * 4u, &ceil_id, 1) || ceil_id <= first) break;
    first = ceil_id;
  }
  return n;
}

bool gbrgn1_node_of_map(const RomGbTown* t, const GbRgnNode* nodes, uint8_t n, uint8_t map_id, uint8_t* idx) {
  uint8_t x, y; uint16_t np;
  if (!t || !nodes || !idx || !rgt1_entry(t, map_id, &x, &y, &np)) return false;
  for (uint8_t i = 0; i < n; i++)
    if (nodes[i].cx == x + G1_TILE_DX && nodes[i].cy == y + G1_TILE_DY) { *idx = i; return true; }
  return false;
}

/* Gold/Silver have one Johto landmark fewer than Crystal, so every Kanto row sits one lower (Pallet Town is row 46, not 47). The
 * rom_gbtown split (47..94) is Crystal's; the shift is read from the ROM: row 46 named PALLET (8F 80 8B 8B 84 93) = a GS image. */
static uint8_t g2_shift(const RomGbTown* t) {
  int16_t px, py; uint16_t np; uint8_t nm[8];
  if (!rgt2_landmark(t, 46u, &px, &py, &np) || rgt_name_raw(t, np, nm, sizeof nm) < 6u) return 0;
  static const uint8_t pallet[6] = { 0x8Fu, 0x80u, 0x8Bu, 0x8Bu, 0x84u, 0x93u };
  return memcmp(nm, pallet, 6) == 0 ? 1u : 0u;
}

uint8_t gbrgn2_region_of(const RomGbTown* t, uint8_t row) {
  uint8_t sh = g2_shift(t);
  return (row >= RGT2_KANTO_FIRST - sh && row <= RGT2_KANTO_LAST - sh) ? 1u : 0u;
}

uint8_t gbrgn2_nodes(const RomGbTown* t, uint8_t region, GbRgnNode* out, uint8_t max) {
  uint8_t n = 0;
  if (!t || !out || t->gen != 2u || region > 1u) return 0;
  const uint8_t sh = g2_shift(t);
  for (uint8_t row = 1; row <= RGT2_KANTO_LAST - sh; row++) {
    int16_t px, py; uint16_t np;
    if ((row >= RGT2_KANTO_FIRST - sh ? 1u : 0u) != region) continue;
    if (!rgt2_landmark(t, row, &px, &py, &np)) return 0;
    if (px < 0 || py < 0 || px >= 160 || py >= 144) continue;
    uint8_t cx = (uint8_t)(px / 8), cy = (uint8_t)(py / 8);
    if (n >= max) return n;
    out[n].cx = cx; out[n].cy = cy; out[n].key = row; out[n].pad = 0; out[n].name_ptr = np;   /* two landmarks may share a tile: both stay */
    n++;
  }
  return n;
}

/* ----------------------------------------------------------------- Gen 2 landmark <-> map -- */
#define G2_REC 9u
#define G2_BANK 0x4000u
#define G2_GROUPS_MAX 64u

static uint32_t g2_fileoff(uint32_t bank, uint16_t addr) { return addr < G2_BANK ? addr : bank * G2_BANK + (uint32_t)(addr - G2_BANK); }

static bool g2_rd(const RomGbMap2* g, uint32_t off, void* dst, uint32_t len) {
  if (!g->read || off >= g->size || len > g->size - off) return false;
  return g->read(g->ctx, off, dst, len);
}

static bool g2_group_base(const RomGbMap2* g, uint8_t group, uint16_t* ptr, uint32_t* base) {
  uint8_t p[2];
  if (group < 1u || group > g->n_groups || !g2_rd(g, g->groups_off + (uint32_t)(group - 1u) * 2u, p, 2)) return false;
  *ptr = (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
  *base = g2_fileoff(g->groups_bank, *ptr);
  return true;
}

bool gbrgn2_landmark_of_map(const RomGbMap2* g, uint8_t group, uint8_t number, uint8_t* landmark) {
  GbMap2Map m; uint16_t ptr; uint32_t base; uint8_t rec[G2_REC];
  if (!g || !g->ok || !landmark || number < 1u) return false;
  if (!rgm2_map(g, group, number, &m)) return false;   /* the map exists (its group count, its attributes) */
  if (!g2_group_base(g, group, &ptr, &base) || !g2_rd(g, base + (uint32_t)(number - 1u) * G2_REC, rec, sizeof rec)) return false;
  *landmark = rec[5];
  return true;
}

/* How many maps `group` holds: the gap to the next higher group pointer / 9; the highest-addressed group is counted by asking
 * rgm2_map (the same rule pdna_gbmap2.c's map total uses). */
static uint16_t g2_group_count(const RomGbMap2* g, const uint16_t* ptrs, uint8_t group) {
  uint16_t me = ptrs[group - 1u], gap = 0xFFFFu;
  for (uint8_t j = 0; j < g->n_groups; j++)
    if (ptrs[j] > me && (uint16_t)((ptrs[j] - me) / G2_REC) < gap) gap = (uint16_t)((ptrs[j] - me) / G2_REC);
  if (gap != 0xFFFFu) return gap;
  GbMap2Map m;
  uint16_t c = 0;
  while (c < 200u && rgm2_map(g, group, (uint8_t)(c + 1u), &m)) c++;
  return c;
}

bool gbrgn2_map_of_landmark(const RomGbMap2* g, uint8_t landmark, uint8_t* group, uint8_t* number) {
  uint16_t ptrs[G2_GROUPS_MAX];
  if (!g || !g->ok || !group || !number || g->n_groups < 1u || g->n_groups > G2_GROUPS_MAX) return false;
  for (uint8_t i = 0; i < g->n_groups; i++) {
    uint16_t p; uint32_t b;
    if (!g2_group_base(g, (uint8_t)(i + 1u), &p, &b)) return false;
    ptrs[i] = p;
  }
  bool any = false;
  uint8_t fg = 0, fn = 0;
  for (uint8_t gr = 1; gr <= g->n_groups; gr++) {
    uint16_t cnt = g2_group_count(g, ptrs, gr);
    uint32_t base = g2_fileoff(g->groups_bank, ptrs[gr - 1u]);
    for (uint16_t k = 0; k < cnt && k < 255u; k++) {
      uint8_t rec[G2_REC];
      if (!g2_rd(g, base + (uint32_t)k * G2_REC, rec, sizeof rec)) break;
      if (rec[5] != landmark) continue;
      if (!any) { any = true; fg = gr; fn = (uint8_t)(k + 1u); }
      if (rec[2] == 1u || rec[2] == 2u) { *group = gr; *number = (uint8_t)(k + 1u); return true; }   /* TOWN or ROUTE: the place itself */
    }
  }
  if (!any) return false;
  *group = fg; *number = fn;
  return true;
}

/* ----------------------------------------------------------------- the step -- */
#ifndef GBRGN_SIDE_W
#define GBRGN_SIDE_W 2u   /* sideways distance counts this much against a candidate */
#endif
uint8_t gbrgn_step(const GbRgnNode* nodes, uint8_t n, uint8_t cur, uint8_t dir) {
  if (!nodes || cur >= n || dir > GBRGN_DIR_RIGHT) return cur;
  /* Places that share one tile (Gen 2: a tower beside its town) form a chain along the node order: DOWN / RIGHT walk to the next
   * of them, UP / LEFT to the previous one, before the cursor leaves the tile; otherwise they could never be reached. */
  {
    const bool fwd = (dir == GBRGN_DIR_DOWN || dir == GBRGN_DIR_RIGHT);
    for (int step = 1; step < (int)n; step++) {
      int j = fwd ? (int)cur + step : (int)cur - step;
      if (j < 0 || j >= (int)n) break;
      if (nodes[j].cx == nodes[cur].cx && nodes[j].cy == nodes[cur].cy) return (uint8_t)j;
    }
  }
  int best = -1; uint32_t best_score = 0xFFFFFFFFu;
  for (uint8_t i = 0; i < n; i++) {
    int dx = (int)nodes[i].cx - (int)nodes[cur].cx, dy = (int)nodes[i].cy - (int)nodes[cur].cy;
    int prim, side;
    switch (dir) {
      case GBRGN_DIR_UP:    prim = -dy; side = dx < 0 ? -dx : dx; break;
      case GBRGN_DIR_DOWN:  prim = dy;  side = dx < 0 ? -dx : dx; break;
      case GBRGN_DIR_LEFT:  prim = -dx; side = dy < 0 ? -dy : dy; break;
      default:              prim = dx;  side = dy < 0 ? -dy : dy; break;
    }
    if (prim <= 0) continue;
    uint32_t score = (uint32_t)prim + GBRGN_SIDE_W * (uint32_t)side;
    if (score < best_score) { best_score = score; best = (int)i; }
  }
  return best < 0 ? cur : (uint8_t)best;
}

/* ================================================================= the screen == */
#ifndef PDNA_GBREGION_HOST_TEST

/* The buffer (the caller's zoom-cache bytes, GBRGN_BUF_BYTES): tile graphics, then the 360 cells, then the nodes; the locate scan
 * borrows the rest before any of them is filled. */
#define B_TILES    0u      /* up to 48 tiles (Gen 2), 768 B */
#define B_CELLS    1024u   /* 360 B */
#define B_NODES    1392u   /* GBRGN_NODES_MAX x 8 B = 1024 B */
#define B_SCRATCH  2560u
#define B_SCRATCH_LEN (GBRGN_BUF_BYTES - B_SCRATCH)
_Static_assert(B_CELLS + RGT1_MAP_CELLS <= B_NODES, "cells overlap nodes");
_Static_assert(B_NODES + GBRGN_NODES_MAX * sizeof(GbRgnNode) <= B_SCRATCH, "nodes overlap the scratch");
_Static_assert(B_SCRATCH_LEN >= RGT_SCRATCH_MIN, "the locate scratch is too small");
_Static_assert(sizeof(GbRgnNode) == 6u || sizeof(GbRgnNode) == 8u, "node size assumed by the layout");

static const char k_rg_go[]      = "GO";        /* S0-MOVE: legend words, 36 px each side bar */
static const char k_rg_back[]    = "BACK";      /* S0-MOVE */
static const char k_rg_places[]  = "PLACES";    /* S0-MOVE */
static const char k_rg_switch[]  = "SWITCH";    /* S0-MOVE */
static const char k_rg_loading[] = "TOWN MAP";  /* S0-MOVE: shown while the ROM is scanned */
static const char k_rg_places_t[] = "PLACES";   /* S0-MOVE: the list's title row */

static void rg_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }

/* The key wait: a fresh press returns at once, a held D-pad repeats after 10 frames. */
static u16 rg_wait(u16 mask, int* hold) {
  const u16 dpad = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT;
  for (int guard = 0; guard < 0x7FFFFFFF; guard++) {
    rg_vsync();
    u16 k = key_hit(mask);
    if (k) { *hold = 0; return k; }
    u16 down = (u16)(key_curr_state() & dpad & mask);
    if (!down) { *hold = 0; continue; }
    if (++*hold > 10) { *hold = 9; return down; }
  }
  return 0;
}

typedef struct {
  RomGbTown t;
  uint8_t   gen, region;
  uint8_t   n, cur, here;     /* nodes, the cursor's node, the node the save stands on (0xFF = none in this region) */
  uint16_t  ntiles;
} RgState;

static GbRgnNode* rg_nodes(uint8_t* buf) { return (GbRgnNode*)(void*)(buf + B_NODES); }

/* The tile ids of the shown region into the cells and the nodes of its places. False when a table cannot be read. */
static bool rg_load_region(RgState* r, uint8_t* buf, GbReadFn read, void* ctx, uint32_t size) {
  uint8_t* cells = buf + B_CELLS;
  if (r->gen == 1u) {
    if (!rgt1_map(&r->t, cells) || !r->t.read) return false;
    uint8_t tb[RGT1_TILES_BYTES];
    if (!read(ctx, r->t.tiles_off, tb, sizeof tb)) return false;
    memcpy(buf + B_TILES, tb, sizeof tb);
    r->ntiles = 16u;
    r->n = gbrgn1_nodes(&r->t, rg_nodes(buf), (uint8_t)GBRGN_NODES_MAX);
  } else {
    if (!rgt2_map(&r->t, r->region, cells)) return false;
    r->n = gbrgn2_nodes(&r->t, r->region, rg_nodes(buf), (uint8_t)GBRGN_NODES_MAX);
  }
  (void)size;
  return r->n > 0u;
}

static void rg_name(const RgState* r, const GbRgnNode* nd, uint8_t* out, uint8_t cap) {
  uint8_t len = rgt_name_raw(&r->t, nd->name_ptr, out, cap);
  if (len == 0u) out[0] = 0x50u;
  for (uint8_t i = 0; i < len && i < cap; i++)
    if (out[i] == 0x1Fu) out[i] = 0x7Fu;   /* Gold/Silver "NEW BARK<1F>TOWN": 1F is the name's word gap (measured), drawn as a space */
}

/* Paint the whole screen: the 20 x 18 map cells, then the cursor place's name over the last row. */
static void rg_paint(GbScreen* gs, const RgState* r, const uint8_t* buf) {
  const uint8_t* cells = buf + B_CELLS;
  for (int y = 0; y < GBSCR_ROWS; y++)
    for (int x = 0; x < GBSCR_COLS; x++) gbscr_cell(gs, x, y, GBSCR_SRC_MAPTILES, cells[y * GBSCR_COLS + x]);
  uint8_t nm[24];
  rg_name(r, &((const GbRgnNode*)(const void*)(buf + B_NODES))[r->cur], nm, (uint8_t)sizeof nm);
  gbscr_raw(gs, 0, GBSCR_ROWS - 1, nm, GBSCR_COLS);
  gbscr_mark_all_dirty(gs);
}

static void rg_frame(const GbRgnNode* nd, u16 colour) {
  int cx = nd->cx, cy = nd->cy;
  if (cx > GBSCR_COLS - 1) cx = GBSCR_COLS - 1;
  if (cy > GBSCR_ROWS - 1) cy = GBSCR_ROWS - 1;
  int x0, y0, x1, y1;
  gbscr_cell_rect(cx, cy, 1, 1, &x0, &y0, &x1, &y1);   /* the place's own tile: the Town Map draws one square per place */
  m3_frame(x0, y0, x1, y1, colour);
}

/* The places list: a page of names over the map, UP/DOWN move, LEFT/RIGHT page, A picks (returns the node), B backs out (0xFF). */
static uint8_t rg_places(GbScreen* gs, const RgState* r, const uint8_t* buf, uint8_t start) {
  const GbRgnNode* nodes = (const GbRgnNode*)(const void*)(buf + B_NODES);
  const int rows = GBSCR_ROWS - 2;   /* the page: row 0 = title, rows 1..16 = 16 names, row 17 = blank */
  int cur = start, hold = 0;
  for (int pass = 0; pass < 0x7FFFFFFF; pass++) {
    int top = cur - cur % rows;
    for (int y = 0; y < GBSCR_ROWS; y++)
      for (int x = 0; x < GBSCR_COLS; x++) gbscr_cell(gs, x, y, GBSCR_SRC_BLANK, 0);
    gbscr_text(gs, 1, 0, k_rg_places_t);
    for (int i = 0; i < rows && top + i < r->n; i++) {
      uint8_t nm[24];
      rg_name(r, &nodes[top + i], nm, (uint8_t)sizeof nm);
      gbscr_raw(gs, 2, 1 + i, nm, GBSCR_COLS - 2);
      if (top + i == cur) gbscr_cell(gs, 1, 1 + i, GBSCR_SRC_FONT, 0xEDu);   /* the game's own right-pointing cursor glyph */
    }
    gbscr_mark_all_dirty(gs);
    gbscr_flush(gs, 0);
    u16 k = rg_wait(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A | KEY_B, &hold);
    if (k & KEY_B) { snd_back(); return 0xFFu; }
    if (k & KEY_A) return (uint8_t)cur;
    if ((k & KEY_UP) && cur > 0) { cur--; snd_move(); }
    else if ((k & KEY_DOWN) && cur + 1 < r->n) { cur++; snd_move(); }
    else if ((k & KEY_LEFT) && cur > 0) { cur = cur - rows > 0 ? cur - rows : 0; snd_move(); }
    else if ((k & KEY_RIGHT) && cur + 1 < r->n) { cur = cur + rows < r->n ? cur + rows : r->n - 1; snd_move(); }
  }
  return 0xFFu;
}

static bool rg_open(RgState* r, GbReadFn read, void* ctx, uint32_t size, uint8_t gen, uint8_t* buf) {
  memset(r, 0, sizeof *r);
  r->gen = gen;
  if (!rgt_open(&r->t, read, ctx, size, gen, buf + B_SCRATCH, B_SCRATCH_LEN)) return false;
  if (gen == 2u) {
    uint8_t* gfx = buf + B_TILES;
    uint32_t len = gb_lz_decode(read, ctx, r->t.gfx_off, size - r->t.gfx_off, gfx, 1024u);
    if (len < 16u || len > 1024u) return false;
    r->ntiles = (uint16_t)(len / 16u);
  }
  return true;
}

/* Start on the save's own map: Gen 1 the node of its cell; Gen 2 the node of its landmark, in the region it is drawn on. */
static void rg_start(RgState* r, uint8_t* buf, GbReadFn read, void* ctx, uint32_t size, const RomGbMap2* g2, uint8_t cur_a, uint8_t cur_b) {
  r->here = 0xFFu; r->cur = 0;
  if (r->gen == 1u) {
    if (rg_load_region(r, buf, read, ctx, size) && gbrgn1_node_of_map(&r->t, rg_nodes(buf), r->n, cur_a, &r->here)) r->cur = r->here;
    return;
  }
  uint8_t lm = 0;
  r->region = 0;
  bool have = g2 && gbrgn2_landmark_of_map(g2, cur_a, cur_b, &lm);
  if (have) r->region = gbrgn2_region_of(&r->t, lm);
  if (!rg_load_region(r, buf, read, ctx, size)) return;
  if (!have) return;
  for (uint8_t i = 0; i < r->n; i++)
    if (rg_nodes(buf)[i].key == lm) { r->here = i; r->cur = i; break; }
}

static bool rg_switch(RgState* r, uint8_t* buf, GbReadFn read, void* ctx, uint32_t size) {
  uint8_t was = r->region;
  r->region = (uint8_t)(r->region ^ 1u);
  if (!rg_load_region(r, buf, read, ctx, size)) { r->region = was; (void)rg_load_region(r, buf, read, ctx, size); return false; }
  r->here = 0xFFu; r->cur = 0;
  return true;
}

int gbregion_run(GbScreen* gs, uint8_t gen, GbReadFn read, void* ctx, uint32_t size, const RomGbMap2* g2,
                 uint8_t cur_a, uint8_t cur_b, uint8_t* buf, GbRgnPick* pick) {
  if (!gs || !gs->ok || !read || !buf || !pick || (gen != 1u && gen != 2u) || (gen == 2u && !g2)) return GBRGN_FAIL;
  /* The ROM scan goes first and on its own: nothing is drawn while a transfer is under way. */
  gbscr_text(gs, 6, 8, k_rg_loading);
  gbscr_flush(gs, 0);
  RgState r;
  if (!rg_open(&r, read, ctx, size, gen, buf)) return GBRGN_FAIL;
  rg_start(&r, buf, read, ctx, size, g2, cur_a, cur_b);
  if (r.n == 0u) return GBRGN_FAIL;

  const uint8_t* save_maptiles = gs->cache.maptiles; const uint16_t save_n = gs->cache.maptiles_n;
  const uint16_t* save_pal = gs->cache.maptiles_pal; const uint8_t* save_idx = gs->cache.maptiles_palidx;
  const char* save_legend[4] = { gs->legend[0], gs->legend[1], gs->legend[2], gs->legend[3] };
  gs->cache.maptiles = buf + B_TILES; gs->cache.maptiles_n = r.ntiles;
  gs->cache.maptiles_pal = 0; gs->cache.maptiles_palidx = 0;   /* the Town Map is drawn in the shell's own grey ramp */
  const char* const legend[4] = { k_rg_go, k_rg_back, gen == 2u ? k_rg_switch : 0, k_rg_places };
  gbscr_set_legend(gs, legend);

  int result = GBRGN_LEAVE, hold = 0;
  rg_paint(gs, &r, buf);
  for (int pass = 0; pass < 0x7FFFFFFF; pass++) {
    gbscr_flush(gs, 0);
    const GbRgnNode* nodes = rg_nodes(buf);
    if (r.here != 0xFFu && r.here != r.cur) rg_frame(&nodes[r.here], RGB15(31, 4, 4));   /* where the save stands */
    rg_frame(&nodes[r.cur], r.here == r.cur ? RGB15(31, 4, 4) : RGB15(31, 29, 4));        /* the cursor */
    u16 k = rg_wait(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A | KEY_B | KEY_L | KEY_R | KEY_SELECT | KEY_START, &hold);
    uint8_t pickn = 0xFFu;
    if (k & (KEY_B | KEY_R)) { snd_back(); break; }
    if (k & KEY_A) pickn = r.cur;
    else if ((k & KEY_START) || (gen == 1u && (k & KEY_L))) {
      pickn = rg_places(gs, &r, buf, r.cur);
      if (pickn == 0xFFu) { rg_paint(gs, &r, buf); continue; }
    } else if (gen == 2u && (k & (KEY_L | KEY_SELECT))) {
      if (rg_switch(&r, buf, read, ctx, size)) { snd_tab(); } else snd_deny();
      rg_paint(gs, &r, buf);
      continue;
    } else if (k & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) {
      uint8_t d = (k & KEY_UP) ? GBRGN_DIR_UP : (k & KEY_DOWN) ? GBRGN_DIR_DOWN : (k & KEY_LEFT) ? GBRGN_DIR_LEFT : GBRGN_DIR_RIGHT;
      uint8_t nx = gbrgn_step(nodes, r.n, r.cur, d);
      if (nx != r.cur) { r.cur = nx; snd_move(); rg_paint(gs, &r, buf); }
      continue;
    } else continue;
    /* a pick: Gen 1 reports the node's map id; Gen 2 resolves the landmark to a map first */
    if (pickn >= r.n) continue;
    r.cur = pickn;
    if (gen == 1u) { pick->a = nodes[pickn].key; pick->b = 0; }
    else if (!gbrgn2_map_of_landmark(g2, nodes[pickn].key, &pick->a, &pick->b)) { snd_deny(); rg_paint(gs, &r, buf); continue; }
    snd_ok();
    result = GBRGN_JUMP;
    break;
  }

  gs->cache.maptiles = save_maptiles; gs->cache.maptiles_n = save_n;
  gs->cache.maptiles_pal = save_pal; gs->cache.maptiles_palidx = save_idx;
  gbscr_set_legend(gs, save_legend);
  return result;
}

#endif /* !PDNA_GBREGION_HOST_TEST */

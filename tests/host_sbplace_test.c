/* Host test for the secret-base placement core (B566 S2a, gen3_sbplace.c). argv = the .gba files; the saves come from the
 * folder in PDNA_ROMS. Hand-made checks always run; without an RSE ROM the ROM checks print SKIP.
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_sbplace_test.c source/gen3_sbplace.c source/gen3_sbdecor.c source/rom_map.c source/gen3_sbmap.c source/gen3_save.c source/gen3_mon.c source/data_tables.c -o /tmp/hb566_sbplace && /tmp/hb566_sbplace <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gen3_sbplace.h"
#include "gen3_sbdecor.h"
#include "gen3_sbmap.h"
#include "gen3_save.h"
#include "rom_map.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

#define MAX_CELLS 1024
#define PACK(x, y) ((uint8_t)(((x) << 4) | (y)))

typedef struct { uint8_t ids[SBP_SLOTS], pos[SBP_SLOTS]; } Items;

static void put(Items* it, int slot, uint8_t id, int x, int y) { it->ids[slot] = id; it->pos[slot] = PACK(x, y); }

/* ---- hand-made checks (no ROM) ---------------------------------------------- */

/* A 10 x 10 room of plain floor with single cells overridden. */
typedef struct { uint16_t v[10][10]; } Grid;
static uint16_t grid_cell(void* ctx, int x, int y) {
  CHECK(x >= 0 && x < 10 && y >= 0 && y < 10, "cell asked outside the room (%d,%d)", x, y);
  return (x >= 0 && x < 10 && y >= 0 && y < 10) ? ((Grid*)ctx)->v[y][x] : 0xB9;
}
static SbpRoom grid_room(Grid* g) {
  SbpRoom r = { grid_cell, g, 10, 10, -1, -1, -1, -1 };
  return r;
}

static void table_edges(void) {
  int w = 9, h = 9;
  sbp_dims(0, &w, &h);
  CHECK(w == 0 && h == 0 && sbp_perm(0) == -1 && sbp_perm(121) == -1 && sbp_own_mask(121) == 0, "bad ids");
  Grid g; memset(&g, 0, sizeof g);
  SbpRoom r = grid_room(&g);
  Items it; memset(&it, 0, sizeof it);
  CHECK(sbp_can_place(&r, it.ids, it.pos, 0, 1, 1) == SBP_BAD_ID, "id 0");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 121, 1, 1) == SBP_BAD_ID, "id 121");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 1, -1, 1) == SBP_OFF_ROOM, "x -1");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 1, 1, 10) == SBP_OFF_ROOM, "y below the room");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 19, 1, 0) == SBP_OFF_ROOM, "top above the room");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 37, 8, 9) == SBP_OK, "2-wide at the right edge");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 37, 9, 9) == SBP_OFF_ROOM, "2-wide past the right edge");
  r.w = 20; r.h = 10;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 1, 16, 1) == SBP_OFF_ROOM, "x 16 cannot be stored");
}

static void wall_rules(void) {
  Grid g; memset(&g, 0, sizeof g);
  SbpRoom r = grid_room(&g);
  Items it; memset(&it, 0, sizeof it);
  g.v[2][2] = 0xB7; g.v[2][3] = 0xB7;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 66, 2, 2) == SBP_OK, "poster on the north wall");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 71, 2, 2) == SBP_OK, "2-wide poster on the north wall");
  g.v[3][3] = SBP_CELL_BROKEN_SAND;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 71, 2, 2) == SBP_NEED_WALL, "broken sand ornament below the wall");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 66, 2, 2) == SBP_OK, "the sand is under the other cell");
  g.v[9][0] = 0xB7;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 66, 0, 9) == SBP_OK, "bottom row: no cell below to read");
  g.v[5][5] = 0xB9;                           /* a painted poster's own cell */
  put(&it, 0, 66, 5, 5);
  CHECK(sbp_can_place(&r, it.ids, it.pos, 67, 5, 5) == SBP_TAKEN, "a poster is there");
  memset(&it, 0, sizeof it);
  put(&it, 0, 1, 5, 5);
  CHECK(sbp_can_place(&r, it.ids, it.pos, 67, 5, 5) == SBP_NEED_WALL, "a desk under the cell is not a wall item");
  g.v[6][6] = 0xB3;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 66, 6, 6) == SBP_TRAINER, "poster on the owner's spot");
}

static void floor_rules(void) {
  Grid g; memset(&g, 0, sizeof g);
  SbpRoom r = grid_room(&g);
  Items it; memset(&it, 0, sizeof it);
  /* permission 2, plant 19 (1x2): the top row may be the north wall, the lower row may not */
  g.v[1][1] = 0xB7;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 19, 1, 2) == SBP_OK, "top row on the wall");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 19, 1, 1) == SBP_NOT_FLOOR, "lower row on the wall");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 1, 1, 1) == SBP_NOT_FLOOR, "permission 0 on the wall");
  g.v[2][4] = 0xB3;                           /* its lower tile is raised: never on the owner */
  CHECK(sbp_can_place(&r, it.ids, it.pos, 19, 4, 2) == SBP_TRAINER, "plant over the owner's spot");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 19, 4, 3) == SBP_TRAINER, "plant's top row over the owner's spot");
  g.v[5][5] = 0xC2;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 33, 5, 5) == SBP_OK, "the board covers a hole");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 1, 5, 5) == SBP_NOT_FLOOR, "a desk does not");
  put(&it, 3, 1, 7, 7); g.v[7][7] = 0xB9;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 2, 7, 7) == SBP_TAKEN, "another item's cell");
  put(&it, 3, 96, 8, 8); g.v[8][8] = 0xB9;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 2, 8, 8) == SBP_TAKEN, "a doll's cell");
}

static void sprite_rules(void) {
  Grid g; memset(&g, 0, sizeof g);
  SbpRoom r = grid_room(&g);
  Items it; memset(&it, 0, sizeof it);
  g.v[4][4] = 0xB5; g.v[4][5] = 0xC3;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 96, 4, 4) == SBP_OK, "doll on a small holder");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 117, 4, 4) == SBP_NEED_HOLDER, "big doll on a small holder");
  CHECK(sbp_can_place(&r, it.ids, it.pos, 117, 5, 4) == SBP_OK, "big doll on a large holder");
  put(&it, 0, 96, 5, 4);
  CHECK(sbp_can_place(&r, it.ids, it.pos, 89, 5, 4) == SBP_TAKEN, "one doll per position");
  r.pc_x = 4; r.pc_y = 3;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 96, 4, 4) == SBP_OK, "the PC rule is not for dolls");
  r.pc_x = -1; r.me_x = 4; r.me_y = 3;
  CHECK(sbp_can_place(&r, it.ids, it.pos, 117, 4, 4) == SBP_ME, "a big doll's upper cell is its footprint");
}

static void slot_edits(void) {
  Items it; memset(&it, 0, sizeof it);
  put(&it, 2, 60, 2, 5);                      /* mat 3x3: x 2..4, y 3..5 */
  put(&it, 7, 1, 3, 4);
  CHECK(sbp_at(it.ids, it.pos, 3, 4) == 2, "overlap: the lowest covering slot (got %d)", sbp_at(it.ids, it.pos, 3, 4));
  CHECK(sbp_at(it.ids, it.pos, 4, 3) == 2 && sbp_at(it.ids, it.pos, 5, 3) == -1 && sbp_at(it.ids, it.pos, 2, 6) == -1 &&
        sbp_at(it.ids, it.pos, 2, 2) == -1, "footprint edges");
  put(&it, 9, 96, 3, 4);
  CHECK(sbp_at(it.ids, it.pos, 3, 4) == 9, "a doll comes first");
  put(&it, 11, 117, 2, 5);
  CHECK(sbp_at(it.ids, it.pos, 2, 4) == 11, "a big doll answers on its upper cell");
  put(&it, 12, 96, 2, 4);
  CHECK(sbp_at(it.ids, it.pos, 2, 4) == 12, "a doll at the cell beats a big doll's upper cell");
  CHECK(sbp_dolls_on(it.ids, it.pos, 2) == ((1u << 9) | (1u << 11) | (1u << 12)), "dolls on the mat");
  CHECK(sbp_dolls_on(it.ids, it.pos, 11) == 0 && sbp_dolls_on(it.ids, it.pos, 0) == 0 &&
        sbp_dolls_on(it.ids, it.pos, -1) == 0 && sbp_dolls_on(it.ids, it.pos, 16) == 0, "no dolls on a doll or nothing");

  memset(&it, 0, sizeof it);
  put(&it, 0, 1, 1, 1);
  CHECK(sbp_insert(it.ids, it.pos, 2, 15, 3) == 1 && it.ids[1] == 2 && it.pos[1] == 0xF3, "first empty slot");
  CHECK(sbp_insert(it.ids, it.pos, 0, 1, 1) == -1 && sbp_insert(it.ids, it.pos, 121, 1, 1) == -1 &&
        sbp_insert(it.ids, it.pos, 2, 16, 1) == -1 && sbp_insert(it.ids, it.pos, 2, 1, -1) == -1, "bad insert");
  for (int i = 2; i < SBP_SLOTS; i++) CHECK(sbp_insert(it.ids, it.pos, 3, 1, 1) == i, "fill %d", i);
  CHECK(sbp_insert(it.ids, it.pos, 3, 1, 1) == -1, "full");
  sbp_remove(it.ids, it.pos, (1u << 1) | (1u << 15));
  CHECK(it.ids[1] == 0 && it.pos[1] == 0 && it.ids[15] == 0 && it.pos[15] == 0 && it.ids[0] == 1 &&
        it.pos[0] == 0x11 && it.ids[2] == 3 && it.pos[2] == 0x11, "remove by mask");
}

/* Plan row 14: the corpus Emerald's desk 3 with dolls 96 and 89. */
static void shift_desk(void) {
  Items it; memset(&it, 0, sizeof it);
  put(&it, 15, 3, 8, 3); put(&it, 10, 96, 8, 2); put(&it, 13, 89, 9, 2); put(&it, 12, 76, 1, 8);
  uint16_t m = sbp_dolls_on(it.ids, it.pos, 15);
  CHECK(m == ((1u << 10) | (1u << 13)), "desk 3 carries dolls 96 and 89 (mask %04x)", m);
  m |= 1u << 15;
  CHECK(sbp_shift(it.pos, m, -1, 1), "shift (-1,+1)");
  CHECK(it.pos[15] == 0x74 && it.pos[10] == 0x73 && it.pos[13] == 0x83 && it.pos[12] == 0x18, "all three moved, only them");
  Items was = it;
  CHECK(!sbp_shift(it.pos, m, -8, 0) && !sbp_shift(it.pos, m, 0, 12) && !sbp_shift(it.pos, m, 0, -4), "off 0..15");
  CHECK(!sbp_shift(it.pos, m, 8, 0), "one doll alone would leave (x 8+8)");
  CHECK(memcmp(&was, &it, sizeof it) == 0, "a refused shift changes nothing");
}

/* ---- ROM checks -------------------------------------------------------------- */

typedef struct {
  const RomCtx* c;
  RomLayout lay;
  uint16_t cells[MAX_CELLS];
  SbpRoom r;
} Room;

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}

static uint16_t rom_cell(void* ctx, int x, int y) {
  Room* m = (Room*)ctx;
  CHECK(x >= 0 && y >= 0 && x < m->lay.width && y < m->lay.height, "cell asked outside the room (%d,%d)", x, y);
  if (x < 0 || y < 0 || x >= m->lay.width || y >= m->lay.height) return 0xB9;
  uint16_t mt = ROM_CELL_METATILE(m->cells[y * m->lay.width + x]);
  RomMetatileAttr a = { 0 };
  CHECK(rom_metatile_attr(m->c, &m->lay, mt, &a), "attr of metatile %03x", mt);
  return (uint16_t)((a.behavior & 0xFF) | (mt == 0x28C ? SBP_CELL_BROKEN_SAND : 0));
}

static bool room_layout(const RomCtx* c, int num, RomLayout* lay) {
  RomMapHeader h;
  return rom_map_header(c, SB_INTERIOR_GROUP, num, &h) && rom_layout(c, h.layout, lay) &&
         lay->width > 0 && lay->height > 0 && lay->width * lay->height <= MAX_CELLS;
}

/* Interior `num` with `it` drawn on it, as record slot `slot` sees it. */
static bool draw(Room* m, const RomCtx* c, int num, int slot, const Items* it) {
  uint8_t rec[160]; memset(rec, 0, sizeof rec);
  memcpy(rec + 0x12, it->ids, SBP_SLOTS); memcpy(rec + 0x22, it->pos, SBP_SLOTS);
  m->c = c;
  SbDecorStat st;
  if (!room_layout(c, num, &m->lay) || !rom_blocks(c, &m->lay, 0, m->cells, (uint32_t)(m->lay.width * m->lay.height)) ||
      !sbdecor_apply(c, &m->lay, rec, slot, m->cells, &st) || st.bad) {
    CHECK(false, "cannot draw room 25.%d", num);
    return false;
  }
  SbpRoom r = { rom_cell, m, m->lay.width, m->lay.height, -1, -1, -1, -1 };
  for (int y = 0; y < r.h; y++)
    for (int x = 0; x < r.w; x++) {
      uint16_t mt = ROM_CELL_METATILE(m->cells[y * r.w + x]);
      if (mt == 0x220 || mt == 0x221) { r.pc_x = x; r.pc_y = y; }
    }
  m->r = r;
  return true;
}

static uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The shipped 120 permission/shape bytes and own-layer masks against the ROM's, in all 24 rooms. */
static void rom_table(const RomCtx* c, const char* path) {
  static const uint8_t w[10] = { 1, 2, 3, 4, 2, 1, 1, 2, 3, 3 }, h[10] = { 1, 1, 1, 2, 2, 2, 3, 4, 3, 2 };
  uint32_t table = sbdecor_table(c);
  CHECK(table != 0, "%s: no decoration table", path);
  if (!table) return;
  RomLayout lay[24];
  for (int n = 0; n < 24; n++)
    if (!room_layout(c, n, &lay[n])) { CHECK(false, "%s: room 25.%d", path, n); return; }
  int bad_shape = 0, bad_mask = 0;
  for (int id = 1; id <= SBP_MAX_ID; id++) {
    uint8_t ent[32];
    if (!rom_read_at(c, table + 32u * (uint32_t)id, ent, sizeof ent)) { CHECK(false, "%s: entry %d", path, id); return; }
    int perm = ent[17], shape = ent[18], dw, dh;
    sbp_dims((uint8_t)id, &dw, &dh);
    if (shape >= 10 || sbp_perm((uint8_t)id) != perm || dw != w[shape] || dh != h[shape]) {
      bad_shape++;
      printf("    id %d: rom perm %d shape %d, shipped perm %d %dx%d\n", id, perm, shape, sbp_perm((uint8_t)id), dw, dh);
      continue;
    }
    for (int n = 0; n < 24; n++) {
      uint16_t mask = 0;
      for (int k = 0; perm != SBP_PERM_SPRITE && k < w[shape] * h[shape]; k++) {
        uint8_t tb[2];
        RomMetatileAttr a = { 0 };
        bool ok = rom_read_at(c, le32(ent + 28) + 2u * (uint32_t)k, tb, 2) &&
                  rom_metatile_attr(c, &lay[n], (uint16_t)(512 + (tb[0] | (tb[1] << 8))), &a);
        if (!ok) { CHECK(false, "%s: id %d tile %d", path, id, k); return; }
        if (a.layer_type != ROM_LAYER_NORMAL) mask |= (uint16_t)(1u << k);
      }
      if (mask != sbp_own_mask((uint8_t)id)) {
        bad_mask++;
        printf("    id %d room %d: rom mask %04x, shipped %04x\n", id, n, mask, sbp_own_mask((uint8_t)id));
        break;
      }
    }
  }
  CHECK(bad_shape == 0, "%s: %d ids differ in permission/shape", path, bad_shape);
  CHECK(bad_mask == 0, "%s: %d ids differ in the own-layer mask", path, bad_mask);
}

/* Plan row 13, rooms 25.17 and 25.18. */
#define ASK(m, it, id, x, y, want) do { SbpWhy got_ = sbp_can_place(&(m)->r, (it)->ids, (it)->pos, (id), (x), (y)); \
  CHECK(got_ == (want), "%s: id %d at (%d,%d) -> %d, want %d (%s)", path, (id), (x), (y), (int)got_, (int)(want), #want); } while (0)

static void rom_room17(const RomCtx* c, const char* path) {
  static Room m;
  Items none; memset(&none, 0, sizeof none);
  if (!draw(&m, c, 17, 0, &none)) return;
  CHECK(m.r.w == 13 && m.r.h == 11 && m.r.pc_x == 7 && m.r.pc_y == 7 && (rom_cell(&m, 5, 7) & 0xFF) == 0xB3,
        "%s: 25.17 is 13x11, PC (7,7), owner (5,7)", path);
  ASK(&m, &none, 1, 3, 8, SBP_OK);
  ASK(&m, &none, 1, 5, 7, SBP_TRAINER);
  ASK(&m, &none, 1, 7, 8, SBP_PC);
  ASK(&m, &none, 19, 7, 9, SBP_OK);
  ASK(&m, &none, 40, 7, 9, SBP_OK);
  ASK(&m, &none, 66, 2, 6, SBP_OK);
  ASK(&m, &none, 66, 3, 8, SBP_NEED_WALL);
  ASK(&m, &none, 96, 3, 8, SBP_NEED_HOLDER);
  ASK(&m, &none, 37, 12, 8, SBP_OFF_ROOM);
  m.r.me_x = 3; m.r.me_y = 8;
  ASK(&m, &none, 1, 3, 8, SBP_ME);
  ASK(&m, &none, 37, 2, 9, SBP_ME);                 /* any footprint cell */
  m.r.me_x = 2; m.r.me_y = 6;
  ASK(&m, &none, 66, 2, 6, SBP_OK);                 /* a wall item hangs above the player */
  m.r.me_x = -1; m.r.me_y = -1;

  Items full; memset(&full, 0, sizeof full);
  for (int i = 0; i < SBP_SLOTS; i++) put(&full, i, 1, 0, 0);
  ASK(&m, &full, 1, 3, 8, SBP_FULL);
  Items dolls; memset(&dolls, 0, sizeof dolls);
  for (int i = 0; i < 13; i++) put(&dolls, i, 96, i % 13, 0);
  ASK(&m, &dolls, 96, 3, 8, SBP_NEED_HOLDER);       /* 13 dolls: a 14th is still counted in */
  put(&dolls, 13, 96, 0, 1);
  ASK(&m, &dolls, 96, 3, 8, SBP_DOLLS_FULL);
  ASK(&m, &dolls, 1, 3, 8, SBP_OK);                 /* the limit is for dolls only */

  Items desk; memset(&desk, 0, sizeof desk);
  put(&desk, 0, 3, 1, 9);
  ASK(&m, &none, 3, 1, 9, SBP_OK);
  if (!draw(&m, c, 17, 0, &desk)) return;
  int small = 0, large = 0;
  for (int y = 8; y <= 9; y++)
    for (int x = 1; x <= 3; x++) {
      int b = rom_cell(&m, x, y) & 0xFF;
      if (b == 0xB5) { small++; ASK(&m, &desk, 117, x, y, SBP_NEED_HOLDER); ASK(&m, &desk, 96, x, y, SBP_OK); }
      if (b == 0xC3) { large++; ASK(&m, &desk, 117, x, y, SBP_OK); }
    }
  CHECK(small > 0 && large > 0, "%s: desk 3 has both holders (%d small, %d large)", path, small, large);
}

static void rom_room18(const RomCtx* c, const char* path) {
  static Room m;
  Items none; memset(&none, 0, sizeof none);
  if (!draw(&m, c, 18, 0, &none)) return;
  CHECK(m.r.w == 9 && m.r.h == 15 && (rom_cell(&m, 6, 5) & 0xFF) == 0xC2 && (rom_cell(&m, 6, 6) & 0xFF) == 0xC2,
        "%s: 25.18 is 9x15 with holes at (6,5), (6,6)", path);
  ASK(&m, &none, 33, 6, 6, SBP_OK);
  ASK(&m, &none, 37, 5, 6, SBP_NOT_FLOOR);
  CHECK((rom_cell(&m, 2, 7) & 0xFF) == 0xB7, "%s: (2,7) is the north wall", path);
  ASK(&m, &none, 19, 2, 8, SBP_OK);                 /* against the wall */
  ASK(&m, &none, 3, 4, 11, SBP_OK);
  Items desk; memset(&desk, 0, sizeof desk);
  put(&desk, 0, 3, 4, 11);
  if (!draw(&m, c, 18, 0, &desk)) return;
  ASK(&m, &desk, 117, 5, 10, SBP_OK);
}

/* Plan row 12: every placed item of the corpus bases, lifted out (with the dolls on it) and asked back at its own spot. */
static int lift_all(const RomCtx* c, const char* path, const uint8_t* rec, int slot) {
  static Room m;
  Items it; memcpy(it.ids, rec + 0x12, SBP_SLOTS); memcpy(it.pos, rec + 0x22, SBP_SLOTS);
  int num = sbmap_interior(rec[0]), asked = 0;
  CHECK(num >= 0, "%s: slot %d id %u has no room", path, slot, rec[0]);
  if (num < 0) return 0;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (!it.ids[i]) continue;
    Items rest = it;
    sbp_remove(rest.ids, rest.pos, (uint16_t)((1u << i) | sbp_dolls_on(it.ids, it.pos, i)));
    if (!draw(&m, c, num, slot, &rest)) return asked;
    CHECK(m.r.pc_x >= 0, "%s: no PC in 25.%d", path, num);
    SbpWhy why = sbp_can_place(&m.r, rest.ids, rest.pos, it.ids[i], it.pos[i] >> 4, it.pos[i] & 0x0F);
    CHECK(why == SBP_OK, "%s: slot %d item %d (id %u at %d,%d) -> %d", path, slot, i, it.ids[i],
          it.pos[i] >> 4, it.pos[i] & 0x0F, (int)why);
    asked++;
  }
  return asked;
}

static void rom_corpus(const RomCtx* c, const char* path) {
  static uint8_t save[G3_SAVE_FILE_SIZE], sb1[G3_SAVEBLOCK1_BYTES];
  bool em = c->kind == ROM_EMERALD;
  if (!em && c->kind != ROM_RUBY) return;           /* the corpus Sapphire save has no base */
  const char* dir = getenv("PDNA_ROMS");
  char sp[1024];
  snprintf(sp, sizeof sp, "%s/%s.sav", dir ? dir : "", em ? "Emerald" : "Ruby");
  FILE* f = dir ? fopen(sp, "rb") : 0;
  if (!f) { printf("SKIP (corpus placements: PDNA_ROMS unset or %s missing)\n", sp); return; }
  size_t n = fread(save, 1, sizeof save, f); fclose(f);
  Gen3SaveInfo info;
  if (!gen3_parse(save, (uint32_t)n, &info)) { CHECK(false, "parse %s", sp); return; }
  gen3_read_saveblock1(save, info.slot, sb1);
  uint32_t base = em ? SB1_OFF_SECRET_BASES_EMERALD : SB1_OFF_SECRET_BASES_RS;
  int asked = 0;
  for (int slot = 0; slot < (em ? 3 : 2); slot++)
    asked += lift_all(c, path, sb1 + base + (uint32_t)slot * G3_SECRET_BASE_SIZE, slot);
  CHECK(asked == (em ? 48 : 32), "%s: %d corpus placements asked, want %d", path, asked, em ? 48 : 32);
  printf("  %s: %d corpus placements asked back\n", em ? "Emerald" : "Ruby", asked);
}

int main(int argc, char** argv) {
  table_edges();
  wall_rules();
  floor_rules();
  sprite_rules();
  slot_edits();
  shift_desk();
  int tested = 0;
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) continue;
    fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
    RomCtx c;
    if (rom_open(&c, file_read, f, sz) && (c.kind == ROM_EMERALD || c.kind == ROM_RUBY || c.kind == ROM_SAPPHIRE)) {
      tested++;
      rom_table(&c, argv[i]);
      rom_room17(&c, argv[i]);
      rom_room18(&c, argv[i]);
      rom_corpus(&c, argv[i]);
    }
    fclose(f);
  }
  printf("host_sbplace: %d checks, %d failed, %d ROMs\n", g_ran, g_fail, tested);
  if (!tested && !g_fail) printf("SKIP (no Ruby / Sapphire / Emerald ROM: hand-made checks only)\n");
  else if (!g_fail) printf("OK: host_sbplace_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

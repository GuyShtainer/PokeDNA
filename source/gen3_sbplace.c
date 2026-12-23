/* Secret-base decoration placement (B566 S2a). See gen3_sbplace.h. */
#include "gen3_sbplace.h"

#define MB_FLOOR       0x00
#define MB_OWNER_SPOT  0xB3
#define MB_HOLDS_SMALL 0xB5
#define MB_NORTH_WALL  0xB7
#define MB_HOLE        0xC2
#define MB_HOLDS_LARGE 0xC3

#define ID_SOLID_BOARD 33   /* may also cover a hole                       */
#define SHAPE_BIG_DOLL  5   /* a sprite item of this shape needs a large holder */

/* permission << 4 | shape, ids 1..120 (identical in Ruby, Sapphire and Emerald). */
static const uint8_t k_perm_shape[SBP_MAX_ID] = {
  0x00,0x00,0x09,0x09,0x09,0x08,0x08,0x08,0x08,0x10,   /* 1   */
  0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x25,0x25,   /* 11  */
  0x25,0x24,0x24,0x24,0x05,0x05,0x05,0x10,0x10,0x10,   /* 21  */
  0x18,0x18,0x15,0x17,0x00,0x00,0x04,0x13,0x10,0x15,   /* 31  */
  0x25,0x25,0x25,0x25,0x00,0x00,0x00,0x10,0x10,0x10,   /* 41  */
  0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x10,0x18,0x18,   /* 51  */
  0x18,0x18,0x18,0x18,0x18,0x30,0x30,0x30,0x30,0x30,   /* 61  */
  0x31,0x31,0x31,0x31,0x31,0x40,0x40,0x40,0x40,0x40,   /* 71  */
  0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,   /* 81  */
  0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,   /* 91  */
  0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,0x40,   /* 101 */
  0x45,0x45,0x45,0x45,0x45,0x45,0x45,0x45,0x45,0x45,   /* 111 */
};

/* DECORSHAPE_*, indexed by the low nibble above. */
static const uint8_t k_w[10] = { 1, 2, 3, 4, 2, 1, 1, 2, 3, 3 };
static const uint8_t k_h[10] = { 1, 1, 1, 2, 2, 2, 3, 4, 3, 2 };

static bool id_ok(uint8_t id) { return id >= 1 && id <= SBP_MAX_ID; }
static int  shape_of(uint8_t id) { return k_perm_shape[id - 1] & 0x0F; }

int sbp_perm(uint8_t id) { return id_ok(id) ? (k_perm_shape[id - 1] >> 4) : -1; }

void sbp_dims(uint8_t id, int* w, int* h) {
  if (!w || !h) return;
  *w = id_ok(id) ? k_w[shape_of(id)] : 0;
  *h = id_ok(id) ? k_h[shape_of(id)] : 0;
}

uint16_t sbp_own_mask(uint8_t id) {
  if (!id_ok(id) || sbp_perm(id) == SBP_PERM_SPRITE) return 0;
  if (id >= 19 && id <= 21) return 0x2;
  if (id >= 22 && id <= 24) return 0xC;
  if (id == 31 || id == 32) return 0x168;
  if (id >= 40 && id <= 44) return 0x2;
  int w, h;
  sbp_dims(id, &w, &h);
  return (uint16_t)((1u << (w * h)) - 1u);
}

/* Does the valid item (id, packed position p) cover room cell (x, y)? */
static bool covers(uint8_t id, uint8_t p, int x, int y) {
  int w, h;
  sbp_dims(id, &w, &h);
  int ix = p >> 4, iy = p & 0x0F;
  return x >= ix && x < ix + w && y <= iy && y > iy - h;
}

int sbp_at(const uint8_t ids[SBP_SLOTS], const uint8_t pos[SBP_SLOTS], int x, int y) {
  if (!ids || !pos) return -1;
  /* a sprite item at exactly that position, then a big doll's upper cell */
  for (int up = 0; up < 2; up++) {
    for (int i = 0; i < SBP_SLOTS; i++) {
      if (sbp_perm(ids[i]) != SBP_PERM_SPRITE) continue;
      if (up && shape_of(ids[i]) != SHAPE_BIG_DOLL) continue;
      if ((pos[i] >> 4) == x && (pos[i] & 0x0F) - up == y) return i;
    }
  }
  for (int i = 0; i < SBP_SLOTS; i++)
    if (id_ok(ids[i]) && covers(ids[i], pos[i], x, y)) return i;
  return -1;
}

uint16_t sbp_dolls_on(const uint8_t ids[SBP_SLOTS], const uint8_t pos[SBP_SLOTS], int slot) {
  if (!ids || !pos || slot < 0 || slot >= SBP_SLOTS) return 0;
  if (!id_ok(ids[slot]) || sbp_perm(ids[slot]) == SBP_PERM_SPRITE) return 0;
  uint16_t mask = 0;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (sbp_perm(ids[i]) != SBP_PERM_SPRITE) continue;
    if (covers(ids[slot], pos[slot], pos[i] >> 4, pos[i] & 0x0F)) mask |= (uint16_t)(1u << i);
  }
  return mask;
}

int sbp_insert(uint8_t ids[SBP_SLOTS], uint8_t pos[SBP_SLOTS], uint8_t id, int x, int y) {
  if (!ids || !pos || !id_ok(id) || x < 0 || x > 15 || y < 0 || y > 15) return -1;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (ids[i]) continue;
    ids[i] = id;
    pos[i] = (uint8_t)((x << 4) | y);
    return i;
  }
  return -1;
}

void sbp_remove(uint8_t ids[SBP_SLOTS], uint8_t pos[SBP_SLOTS], uint16_t mask) {
  if (!ids || !pos) return;
  for (int i = 0; i < SBP_SLOTS; i++)
    if (mask & (1u << i)) { ids[i] = 0; pos[i] = 0; }
}

bool sbp_shift(uint8_t pos[SBP_SLOTS], uint16_t mask, int dx, int dy) {
  if (!pos) return false;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (!(mask & (1u << i))) continue;
    int x = (pos[i] >> 4) + dx, y = (pos[i] & 0x0F) + dy;
    if (x < 0 || x > 15 || y < 0 || y > 15) return false;
  }
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (!(mask & (1u << i))) continue;
    int x = (pos[i] >> 4) + dx, y = (pos[i] & 0x0F) + dy;
    pos[i] = (uint8_t)((x << 4) | y);
  }
  return true;
}

/* ---- the placement rule ------------------------------------------------------ */

typedef struct {
  const SbpRoom* r;
  const uint8_t* ids;
  const uint8_t* pos;
  uint8_t id;
  int perm, x, y0, w, h;    /* x = left column, y0 = top row */
} Ask;

/* A wall item (permission 3) already hanging over (x, y). */
static bool wall_item_at(const Ask* a, int x, int y) {
  for (int i = 0; i < SBP_SLOTS; i++)
    if (sbp_perm(a->ids[i]) == SBP_PERM_WALL && covers(a->ids[i], a->pos[i], x, y)) return true;
  return false;
}

static bool doll_has_position(const Ask* a, int x, int y) {
  for (int i = 0; i < SBP_SLOTS; i++)
    if (sbp_perm(a->ids[i]) == SBP_PERM_SPRITE && (a->pos[i] >> 4) == x && (a->pos[i] & 0x0F) == y)
      return true;
  return false;
}

/* Permissions 0, 1, 2: one footprint tile (row, tile index k). */
static SbpWhy floor_cell(const Ask* a, int cx, int cy, int beh, int row, int k) {
  bool ok = (beh == MB_FLOOR);
  if (a->perm == SBP_PERM_AT_WALL) {
    if (row == 0) ok = ok || beh == MB_NORTH_WALL;
    else          ok = ok || (beh == MB_OWNER_SPOT && !(sbp_own_mask(a->id) & (1u << k)));
  } else {
    ok = ok || (a->id == ID_SOLID_BOARD && beh == MB_HOLE);
  }
  if (ok) return SBP_OK;
  if (beh == MB_OWNER_SPOT) return SBP_TRAINER;
  return (sbp_at(a->ids, a->pos, cx, cy) >= 0) ? SBP_TAKEN : SBP_NOT_FLOOR;
}

static SbpWhy wall_cell(const Ask* a, int cx, int cy, int beh) {
  bool sand_below = cy + 1 < a->r->h &&
                    (a->r->cell(a->r->ctx, cx, cy + 1) & SBP_CELL_BROKEN_SAND);
  if (beh == MB_NORTH_WALL && !sand_below) return SBP_OK;
  if (beh == MB_OWNER_SPOT) return SBP_TRAINER;
  return wall_item_at(a, cx, cy) ? SBP_TAKEN : SBP_NEED_WALL;
}

/* Permission 4: only the position cell counts. */
static SbpWhy sprite_cell(const Ask* a, int cx, int cy, int beh) {
  bool holds = beh == MB_HOLDS_LARGE || (beh == MB_HOLDS_SMALL && shape_of(a->id) != SHAPE_BIG_DOLL);
  bool taken = doll_has_position(a, cx, cy);
  if (holds && !taken) return SBP_OK;
  if (beh == MB_OWNER_SPOT) return SBP_TRAINER;
  return taken ? SBP_TAKEN : SBP_NEED_HOLDER;
}

static SbpWhy cells_why(const Ask* a) {
  const SbpRoom* r = a->r;
  if (a->perm == SBP_PERM_SPRITE) {
    int cy = a->y0 + a->h - 1;
    return sprite_cell(a, a->x, cy, r->cell(r->ctx, a->x, cy) & 0xFF);
  }
  for (int row = 0; row < a->h; row++) {
    for (int col = 0; col < a->w; col++) {
      int cx = a->x + col, cy = a->y0 + row;
      int beh = r->cell(r->ctx, cx, cy) & 0xFF;
      SbpWhy why = (a->perm == SBP_PERM_WALL) ? wall_cell(a, cx, cy, beh)
                                              : floor_cell(a, cx, cy, beh, row, row * a->w + col);
      if (why != SBP_OK) return why;
    }
  }
  return SBP_OK;
}

/* No footprint on the player's tile (not for wall items), no raised tile below the PC. */
static SbpWhy people_why(const Ask* a) {
  const SbpRoom* r = a->r;
  if (a->perm == SBP_PERM_WALL) return SBP_OK;
  bool pc = false;
  for (int row = 0; row < a->h; row++) {
    for (int col = 0; col < a->w; col++) {
      int cx = a->x + col, cy = a->y0 + row;
      if (cx == r->me_x && cy == r->me_y) return SBP_ME;
      if (a->perm != SBP_PERM_SPRITE && r->pc_x >= 0 && cx == r->pc_x && cy == r->pc_y + 1 &&
          (sbp_own_mask(a->id) & (1u << (row * a->w + col))))
        pc = true;
    }
  }
  return pc ? SBP_PC : SBP_OK;
}

static SbpWhy room_left(const uint8_t ids[SBP_SLOTS], int perm) {
  int used = 0, sprites = 0;
  for (int i = 0; i < SBP_SLOTS; i++) {
    if (ids[i]) used++;
    if (sbp_perm(ids[i]) == SBP_PERM_SPRITE) sprites++;
  }
  if (used >= SBP_SLOTS) return SBP_FULL;
  if (perm == SBP_PERM_SPRITE && sprites >= SBP_MAX_SPRITES) return SBP_DOLLS_FULL;
  return SBP_OK;
}

SbpWhy sbp_can_place(const SbpRoom* r, const uint8_t ids[SBP_SLOTS], const uint8_t pos[SBP_SLOTS],
                     uint8_t id, int x, int y) {
  if (!id_ok(id)) return SBP_BAD_ID;
  if (!r || !r->cell || !ids || !pos) return SBP_OFF_ROOM;
  SbpWhy why = room_left(ids, sbp_perm(id));
  if (why != SBP_OK) return why;

  Ask a = { r, ids, pos, id, sbp_perm(id), x, 0, 0, 0 };
  sbp_dims(id, &a.w, &a.h);
  a.y0 = y - a.h + 1;
  if (x < 0 || x > 15 || y < 0 || y > 15 || x + a.w > r->w || a.y0 < 0 || y >= r->h)
    return SBP_OFF_ROOM;

  why = people_why(&a);
  return (why != SBP_OK) ? why : cells_why(&a);
}

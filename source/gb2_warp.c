/* Gen-2 in-map teleport -- see gb2_warp.h. Pure C, no tonc, no GBA headers. */
#include "gb2_warp.h"
#include "gb_fields.h"
#include <string.h>

#define GB2W_NFIELDS 10
#define GB2W_STRUCT_BIAS 4u   /* RefreshPlayerCoords stores coord + 4 */

/* The ten written bytes, in snapshot order. */
static const GbField k_fields[GB2W_NFIELDS] = {
  GBF_MAP_GROUP, GBF_MAP_NUMBER, GBF_POS_Y, GBF_POS_X,
  GBF_PLAYER_MAP_X, GBF_PLAYER_MAP_Y, GBF_PLAYER_LAST_MAP_X, GBF_PLAYER_LAST_MAP_Y,
  GBF_PLAYER_OBJ_Y, GBF_PLAYER_OBJ_X
};

uint8_t gb2warp_coord(int16_t block) {
  if (block < 0) block = 0;
  if (block > 127) block = 127;
  return (uint8_t)(block * 2);
}

int gb2warp_check(const Gb2MapBounds* b, const Gb2Warp* w,
                  uint8_t cur_group, uint8_t cur_number, uint8_t spawn_flag) {
  if (!b || !w) return GB2W_BAD_MAP;
  if (!b->known || b->width == 0 || b->height == 0) return GB2W_BAD_MAP;
  if (b->group != w->group || b->number != w->number) return GB2W_BAD_MAP;
  if (spawn_flag != 0) return GB2W_SPAWN_FLAG;
  if (w->group != cur_group || w->number != cur_number) return GB2W_CROSS_MAP;
  if (w->bx < 0 || w->by < 0) return GB2W_OUT_OF_BOUNDS;
  if ((uint16_t)w->bx >= b->width || (uint16_t)w->by >= b->height) return GB2W_OUT_OF_BOUNDS;
  /* coord + 4 must fit a byte: block*2 + 4 <= 255 */
  if (w->bx > 125 || w->by > 125) return GB2W_OUT_OF_BOUNDS;
  return GB2W_OK;
}

static GbGame game_of(const GbSession* s) {
  return gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
}

/* Resolve every offset; false (nothing usable) if any is absent on this game. */
static bool resolve(const GbSession* s, uint32_t off[GB2W_NFIELDS]) {
  GbGame g = game_of(s);
  for (int i = 0; i < GB2W_NFIELDS; i++) {
    off[i] = gbf_off(g, k_fields[i]);
    if (off[i] == 0) return false;
  }
  return true;
}

static int fail_st(GbsStatus st, GbsStatus* st_out) {
  if (st_out) *st_out = st;
  return GB2W_WRITE_FAIL;
}

static int write_all(GbSession* s, const uint32_t off[GB2W_NFIELDS],
                     const uint8_t val[GB2W_NFIELDS], GbsStatus* st_out) {
  for (int i = 0; i < GB2W_NFIELDS; i++) {
    GbsStatus st = gbs_write_field(s, off[i], &val[i], 1);
    if (st != GBS_OK) return fail_st(st, st_out);
  }
  GbsStatus st = gbs_finish(s);
  return st == GBS_OK ? GB2W_OK : fail_st(st, st_out);
}

static int read_all(GbSession* s, const uint32_t off[GB2W_NFIELDS], uint8_t val[GB2W_NFIELDS],
                    GbsStatus* st_out) {
  for (int i = 0; i < GB2W_NFIELDS; i++) {
    GbsStatus st = gbs_read_field(s, off[i], &val[i], 1);
    if (st != GBS_OK) return fail_st(st, st_out);
  }
  return GB2W_OK;
}

int gb2warp_apply(GbSession* s, const Gb2MapBounds* b, const Gb2Warp* w,
                  uint8_t accept, Gb2WarpSnap* snap, GbsStatus* st_out) {
  uint32_t off[GB2W_NFIELDS];
  uint8_t cur[GB2W_NFIELDS], val[GB2W_NFIELDS];
  if (!s || !snap || !b || !w) return GB2W_BAD_MAP;
  snap->valid = false;
  if (!s->open || s->gen != GB_GEN2) return GB2W_BAD_MAP;
  uint32_t spawn_off = gbf_off(game_of(s), GBF_SPAWN_AFTER_CHAMPION);
  if (spawn_off == 0 || !resolve(s, off)) return GB2W_NO_FIELD;

  uint8_t spawn = 0;
  GbsStatus rst = gbs_read_field(s, spawn_off, &spawn, 1);
  if (rst != GBS_OK) return fail_st(rst, st_out);
  int rc = read_all(s, off, cur, st_out);   /* the raw snapshot, before any write */
  if (rc != GB2W_OK) return rc;
  rc = gb2warp_check(b, w, cur[0], cur[1], (accept & GB2W_ACCEPT_SPAWN) ? 0 : spawn);
  if (rc != GB2W_OK) return rc;

  uint8_t y = gb2warp_coord(w->by), x = gb2warp_coord(w->bx);
  uint8_t y4 = (uint8_t)(y + GB2W_STRUCT_BIAS), x4 = (uint8_t)(x + GB2W_STRUCT_BIAS);
  val[0] = w->group; val[1] = w->number; val[2] = y; val[3] = x;
  val[4] = x4; val[5] = y4; val[6] = x4; val[7] = y4;   /* struct MAP_X/Y, LAST_MAP_X/Y */
  val[8] = y4; val[9] = x4;                             /* map object Y, X             */
  for (int i = 0; i < GB2W_NFIELDS; i++) snap->raw[i] = cur[i];
  snap->valid = true;
  return write_all(s, off, val, st_out);
}

int gb2warp_restore(GbSession* s, const Gb2WarpSnap* snap, GbsStatus* st_out) {
  uint32_t off[GB2W_NFIELDS];
  if (!s || !snap || !snap->valid) return GB2W_BAD_MAP;
  if (!s->open || s->gen != GB_GEN2) return GB2W_BAD_MAP;
  if (!resolve(s, off)) return GB2W_NO_FIELD;
  return write_all(s, off, snap->raw, st_out);
}

int gb2warp_spawn_flag(GbSession* s, uint8_t* out) {
  if (!s || !out) return GB2W_BAD_MAP;
  if (!s->open || s->gen != GB_GEN2) return GB2W_BAD_MAP;
  uint32_t off = gbf_off(game_of(s), GBF_SPAWN_AFTER_CHAMPION);
  if (off == 0) return GB2W_NO_FIELD;
  uint8_t v = 0;
  if (gbs_read_field(s, off, &v, 1) != GBS_OK) return GB2W_WRITE_FAIL;
  *out = v;
  return GB2W_OK;
}

/* ====================================================================== cross-map */

_Static_assert(sizeof(Gb2XBuild) == 366u, "Gb2XBuild size is pinned: B2 finds it in the arena tail");
_Static_assert(sizeof(Gb2XSnap) == 816u, "Gb2XSnap size is pinned: B2 finds it in the arena tail");

#define GB2X_FILL_SPRITE_OFF 1u   /* map_object byte 1 = sprite; 0 = an unused slot */

static bool game_ok(uint8_t game) { return game == GBF_G_GS || game == GBF_G_CRYSTAL; }

/* One landing-map object slot, laid out the way CopyMapObjectEvents does: struct id $ff,
 * the 13 event bytes, two pad bytes. */
static void fill_slot(uint8_t* slot, const uint8_t ev[ROM_GBMAP2_OBJ_LEN]) {
  slot[0] = 0xFFu;
  memcpy(slot + 1, ev, ROM_GBMAP2_OBJ_LEN);
  slot[14] = 0; slot[15] = 0;
}

/* An unused slot as ReadObjectEvents leaves it: sprite 0, Y $ff. */
static void fill_empty(uint8_t* slot) {
  memset(slot, 0, GB2X_OBJ_LEN);
  slot[0] = 0xFFu;
  slot[2] = 0xFFu;
}

static int build_objects(const RomGbMap2* g, const GbMap2Events* ev, Gb2XBuild* out) {
  uint8_t o[ROM_GBMAP2_OBJ_LEN];
  if (ev->n_objs > GB2X_MAX_OBJ) return GB2W_BAD_MAP;
  for (uint8_t i = 0; i < GB2X_MAX_OBJ; i++) {
    uint8_t* slot = &out->objs[i * GB2X_OBJ_LEN];
    if (i >= ev->n_objs) { fill_empty(slot); out->flag[i] = ROM_GBMAP2_NOFLAG; continue; }
    uint16_t f = 0;
    uint8_t type = 0;
    if (!rgm2_object_event(g, ev, i, o) || !rgm2_object_flag(g, ev, i, &f, &type)) return GB2W_BAD_MAP;
    fill_slot(slot, o);
    out->flag[i] = f;
    if (!rgm2_sprite_move(g, o[3], out->mv[i])) return GB2W_BAD_MAP;   /* o[3] = the movement id */
  }
  out->nobj = ev->n_objs;
  out->ptr[0] = (uint8_t)(ev->obj_ptr & 0xFFu);
  out->ptr[1] = (uint8_t)(ev->obj_ptr >> 8);
  return GB2W_OK;
}

int gb2xwarp_build(const RomGbMap2* g, uint8_t game, uint8_t group, uint8_t number,
                   int16_t bx, int16_t by, Gb2XBuild* out) {
  if (!out) return GB2W_BAD_MAP;
  memset(out, 0, sizeof *out);
  if (!g || !g->ok || !game_ok(game)) return GB2W_BAD_MAP;
  GbMap2Map m;
  if (!rgm2_map(g, group, number, &m)) return GB2W_BAD_MAP;
  Gb2MapBounds bd = { group, number, m.width, m.height, true };
  Gb2Warp w = { group, number, bx, by };
  int rc = gb2warp_check(&bd, &w, group, number, 0);   /* identity + bounds + coord + 4 fits a byte */
  if (rc != GB2W_OK) return rc;
  GbMap2Events ev;
  if (!rgm2_events(g, group, number, &ev)) return GB2W_BAD_MAP;
  rc = build_objects(g, &ev, out);
  if (rc != GB2W_OK) { memset(out, 0, sizeof *out); return rc; }
  if (!rgm2_scene_ptr(g, group, number, out->scene)) { memset(out, 0, sizeof *out); return GB2W_BAD_MAP; }

  uint8_t y = gb2warp_coord(by), x = gb2warp_coord(bx);
  uint8_t y4 = (uint8_t)(y + GB2W_STRUCT_BIAS), x4 = (uint8_t)(x + GB2W_STRUCT_BIAS);
  out->pos[0] = group; out->pos[1] = number; out->pos[2] = y; out->pos[3] = x;
  out->pos[4] = x4; out->pos[5] = y4; out->pos[6] = x4; out->pos[7] = y4;
  out->pos[8] = y4; out->pos[9] = x4;
  out->game = game; out->group = group; out->number = number;
  out->valid = 1;
  return GB2W_OK;
}

/* Event flag `n` of the open Gen-2 save (the same bit addressing as gbfl_get: byte base + n/8, bit n&7),
 * read straight through the session so this core links nothing beyond gb_fields. False when out of range. */
static bool event_flag_set(GbSession* s, GbGame g, uint16_t n) {
  uint32_t base = gbf_off(g, GBF_EVENT_FLAGS_BASE_G2);
  uint8_t v = 0;
  if (base == 0 || (uint32_t)n >= (uint32_t)gbf_len(g, GBF_EVENT_FLAGS_BASE_G2) * 8u) return false;
  if (gbs_read_field(s, base + (uint32_t)(n >> 3), &v, 1) != GBS_OK) return false;
  return ((v >> (n & 7u)) & 1u) != 0;
}

/* LoadObjectMasks, per slot: sprite 0 -> masked; event flag $ffff -> shown; a flag whose high byte is
 * $ff but low byte is not -> masked (the game's own compare); else masked exactly when the flag is set. */
static uint8_t mask_of(GbSession* s, uint8_t sprite, uint16_t flag) {
  if (sprite == 0) return 0xFFu;
  if ((flag >> 8) == 0xFFu) return (flag & 0xFFu) == 0xFFu ? 0u : 0xFFu;
  return event_flag_set(s, game_of(s), flag) ? 0xFFu : 0u;
}

typedef struct { uint32_t pos[GB2W_NFIELDS], objs, masks, structs, count, ptr, scene, cmdq; } XOff;

static bool resolve_x(const GbSession* s, XOff* o) {
  GbGame g = game_of(s);
  if (!resolve(s, o->pos)) return false;
  o->objs = gbf_off(g, GBF_G2_MAP_OBJECTS);
  o->masks = gbf_off(g, GBF_G2_OBJECT_MASKS);
  o->structs = gbf_off(g, GBF_G2_OBJECT_STRUCTS_1_12);
  o->count = gbf_off(g, GBF_G2_OBJ_EVENT_COUNT);
  o->ptr = gbf_off(g, GBF_G2_OBJ_EVENT_PTR);
  o->scene = gbf_off(g, GBF_G2_SCENE_SCRIPT_PTR1);
  o->cmdq = gbf_off(g, GBF_G2_CMD_QUEUE);
  return o->objs && o->masks && o->structs && o->count && o->ptr && o->scene && o->cmdq &&
         gbf_len(g, GBF_G2_MAP_OBJECTS) == GB2X_OBJS_LEN && gbf_len(g, GBF_G2_OBJECT_MASKS) == GB2X_MASKS_LEN &&
         gbf_len(g, GBF_G2_OBJECT_STRUCTS_1_12) == GB2X_STRUCTS_LEN && gbf_len(g, GBF_G2_CMD_QUEUE) == GB2X_CMDQ_LEN;
}

/* Zero `n` bytes at `off` in 64-byte pieces (the zeros live in one 64-byte local). */
static GbsStatus put_zeros(GbSession* s, uint32_t off, uint32_t n) {
  uint8_t z[GB2X_CMDQ_LEN];
  memset(z, 0, sizeof z);
  for (uint32_t d = 0; d < n; d += sizeof z) {
    uint32_t c = n - d < sizeof z ? n - d : (uint32_t)sizeof z;
    GbsStatus st = gbs_write_field(s, off + d, z, c);
    if (st != GBS_OK) return st;
  }
  return GBS_OK;
}

/* The written set, with the zeroed ranges (structs/scene/cmdq) given as NULL. */
typedef struct {
  const uint8_t *pos, *objs, *masks, *ptr, *structs, *scene, *cmdq;
  uint8_t count;
} XVals;

static GbsStatus put_ranges(GbSession* s, const XOff* o, const XVals* v) {
  GbsStatus st = GBS_OK;
  for (int i = 0; i < GB2W_NFIELDS && st == GBS_OK; i++) st = gbs_write_field(s, o->pos[i], &v->pos[i], 1);
  if (st == GBS_OK) st = gbs_write_field(s, o->objs, v->objs, GB2X_OBJS_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, o->masks, v->masks, GB2X_MASKS_LEN);
  if (st == GBS_OK) st = v->structs ? gbs_write_field(s, o->structs, v->structs, GB2X_STRUCTS_LEN)
                                    : put_zeros(s, o->structs, GB2X_STRUCTS_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, o->count, &v->count, 1);
  if (st == GBS_OK) st = gbs_write_field(s, o->ptr, v->ptr, 2);
  if (st == GBS_OK) st = v->scene ? gbs_write_field(s, o->scene, v->scene, 2) : put_zeros(s, o->scene, 2);
  if (st == GBS_OK) st = v->cmdq ? gbs_write_field(s, o->cmdq, v->cmdq, GB2X_CMDQ_LEN)
                                 : put_zeros(s, o->cmdq, GB2X_CMDQ_LEN);
  return st;
}

static GbsStatus take_snap(GbSession* s, const XOff* o, Gb2XSnap* sn) {
  GbsStatus st = GBS_OK;
  for (int i = 0; i < GB2W_NFIELDS && st == GBS_OK; i++) st = gbs_read_field(s, o->pos[i], &sn->pos[i], 1);
  if (st == GBS_OK) st = gbs_read_field(s, o->objs, sn->objs, GB2X_OBJS_LEN);
  if (st == GBS_OK) st = gbs_read_field(s, o->masks, sn->masks, GB2X_MASKS_LEN);
  if (st == GBS_OK) st = gbs_read_field(s, o->structs, sn->structs, GB2X_STRUCTS_LEN);
  if (st == GBS_OK) st = gbs_read_field(s, o->count, &sn->count, 1);
  if (st == GBS_OK) st = gbs_read_field(s, o->ptr, sn->ptr, 2);
  if (st == GBS_OK) st = gbs_read_field(s, o->scene, sn->scene, 2);
  if (st == GBS_OK) st = gbs_read_field(s, o->cmdq, sn->cmdq, GB2X_CMDQ_LEN);
  return st;
}

/* ---- the in-window people (InitializeVisibleSprites + CopyObjectStruct) ------------------ */
#define GB2X_STRUCT_LEN   40u   /* OBJECT_LENGTH */
#define GB2X_NSTRUCTS     12u   /* wObject1..12Struct */
#define GB2X_WIN_W        12u   /* MAPOBJECT_SCREEN_WIDTH  = SCREEN_WIDTH / 2 + 2 */
#define GB2X_WIN_H        11u   /* MAPOBJECT_SCREEN_HEIGHT = SCREEN_HEIGHT / 2 + 2 */

/* The game's own test: (coord + 1 - player coord) must not borrow and must be under the window size. */
static bool in_window(uint8_t c, uint8_t player, uint8_t size) {
  uint8_t a = (uint8_t)(c + 1u);
  return a >= player && (uint8_t)(a - player) < size;
}

/* One object struct, as CopyMapObjectToObjectStruct + CopyTempObjectToObjectStruct leave it.
 * `slot` is the 16-byte map object, `mv` its SpriteMovementData row. */
static void make_struct(uint8_t st[GB2X_STRUCT_LEN], const uint8_t* slot, uint8_t idx,
                        const uint8_t mv[5], uint8_t xc, uint8_t yc) {
  uint8_t ov = (uint8_t)((slot[8] >> 4) & 7u);   /* the event's palette override, if any */
  uint8_t rad = slot[5];
  memset(st, 0, GB2X_STRUCT_LEN);
  st[0x00] = slot[1];                              /* sprite                           */
  st[0x01] = idx;                                  /* map object index                 */
  st[0x03] = slot[4];                              /* movement type                    */
  st[0x04] = mv[2]; st[0x05] = mv[3];              /* flags 1, 2                       */
  st[0x06] = (uint8_t)(mv[4] | ov);                /* palette flags | override         */
  st[0x08] = (uint8_t)((mv[0] << 2) & 0x0Cu);      /* direction                        */
  st[0x0B] = mv[1];                                /* action                           */
  st[0x0D] = 0xFFu;                                /* facing = STANDING                */
  st[0x10] = slot[3]; st[0x11] = slot[2];          /* MAP X, Y                         */
  st[0x14] = slot[3]; st[0x15] = slot[2];          /* INIT X, Y                        */
  st[0x16] = (uint8_t)(((rad + 0x10u) & 0xF0u) | ((rad + 1u) & 0x0Fu));   /* InitRadius */
  st[0x17] = (uint8_t)(((slot[3] - xc) & 0x0Fu) << 4);   /* sprite X, Y on screen (BG offset 0) */
  st[0x18] = (uint8_t)(((slot[2] - yc) & 0x0Fu) << 4);
  st[0x20] = slot[9];                              /* sight range                      */
}

/* After the zeroed structs are down: struct k for each visible, unmasked person, in slot order. */
static GbsStatus put_people(GbSession* s, const XOff* o, const Gb2XBuild* b, const uint8_t masks[GB2X_MASKS_LEN]) {
  uint8_t st[GB2X_STRUCT_LEN];
  uint8_t xc = b->pos[3], yc = b->pos[2];
  uint32_t k = 1;
  for (uint32_t i = 0; i < GB2X_MAX_OBJ && k <= GB2X_NSTRUCTS; i++) {
    const uint8_t* slot = &b->objs[i * GB2X_OBJ_LEN];
    if (slot[GB2X_FILL_SPRITE_OFF] == 0 || masks[i + 1u] != 0 || slot[0] != 0xFFu) continue;
    if (!in_window(slot[3], xc, GB2X_WIN_W) || !in_window(slot[2], yc, GB2X_WIN_H)) continue;
    make_struct(st, slot, (uint8_t)(i + 1u), b->mv[i], xc, yc);
    uint8_t id = (uint8_t)k;
    GbsStatus w = gbs_write_field(s, o->structs + (k - 1u) * GB2X_STRUCT_LEN, st, GB2X_STRUCT_LEN);
    if (w == GBS_OK) w = gbs_write_field(s, o->objs + i * GB2X_OBJ_LEN, &id, 1);   /* the slot's struct id */
    if (w != GBS_OK) return w;
    k++;
  }
  return GBS_OK;
}

int gb2xwarp_apply(GbSession* s, const Gb2XBuild* b, Gb2XSnap* snap, GbsStatus* st_out) {
  XOff o;
  uint8_t masks[GB2X_MASKS_LEN];
  if (st_out) *st_out = GBS_OK;
  if (!s || !b || !snap) return GB2W_BAD_MAP;
  snap->valid = 0;
  if (!b->valid || !game_ok(b->game) || !s->open || s->gen != GB_GEN2) return GB2W_BAD_MAP;
  if (b->game != (uint8_t)game_of(s) || b->nobj > GB2X_MAX_OBJ) return GB2W_BAD_MAP;
  uint32_t spawn_off = gbf_off(game_of(s), GBF_SPAWN_AFTER_CHAMPION);
  if (spawn_off == 0 || !resolve_x(s, &o)) return GB2W_NO_FIELD;

  uint8_t spawn = 0;
  GbsStatus st = gbs_read_field(s, spawn_off, &spawn, 1);
  if (st != GBS_OK) return fail_st(st, st_out);
  if (spawn != 0 && !(b->accept & GB2W_ACCEPT_SPAWN)) return GB2W_SPAWN_FLAG;
  st = take_snap(s, &o, snap);
  if (st != GBS_OK) return fail_st(st, st_out);

  masks[0] = 0;   /* the player's own slot */
  for (uint32_t i = 0; i < GB2X_MAX_OBJ; i++)
    masks[i + 1u] = mask_of(s, b->objs[i * GB2X_OBJ_LEN + GB2X_FILL_SPRITE_OFF], b->flag[i]);
  snap->valid = 1;
  XVals v = { b->pos, b->objs, masks, b->ptr, NULL, b->scene, NULL, b->nobj };
  st = put_ranges(s, &o, &v);
  if (st == GBS_OK) st = put_people(s, &o, b, masks);
  if (st == GBS_OK) st = gbs_finish(s);
  return st == GBS_OK ? GB2W_OK : fail_st(st, st_out);
}

GbsStatus gb2xwarp_restore(GbSession* s, const Gb2XSnap* snap) {
  XOff o;
  if (!s || !snap || !snap->valid || !s->open || s->gen != GB_GEN2) return GBS_ERR_ARG;
  if (!resolve_x(s, &o)) return GBS_ERR_ARG;
  XVals v = { snap->pos, snap->objs, snap->masks, snap->ptr, snap->structs, snap->scene, snap->cmdq, snap->count };
  GbsStatus st = put_ranges(s, &o, &v);
  return st == GBS_OK ? gbs_finish(s) : st;
}

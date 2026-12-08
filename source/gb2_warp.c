/* Gen-2 in-map teleport -- see gb2_warp.h. Pure C, no tonc, no GBA headers. */
#include "gb2_warp.h"
#include "gb_fields.h"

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

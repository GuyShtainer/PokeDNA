/* Gen-1 in-map teleport -- see gb1_warp.h for why this has no continueGameWarp-style
 * indirection layer and why its scope stops at the current map. Pure C, no tonc, no
 * GBA headers -- tests/host_gb1warp_test.c runs this exact code on the PC. */
#include "gb1_warp.h"

int gb1warp_check(const Gb1MapBounds* b, const Gb1Warp* w) {
  if (!b || !w) return GB1W_BAD_MAP;
  if (!b->known || b->map_id != w->map_id) return GB1W_BAD_MAP;
  if (b->width == 0 || b->height == 0) return GB1W_BAD_MAP;
  if (w->bx < 0 || w->by < 0) return GB1W_OUT_OF_BOUNDS;
  if ((uint16_t)w->bx >= b->width || (uint16_t)w->by >= b->height) return GB1W_OUT_OF_BOUNDS;
  return GB1W_OK;
}

uint8_t gb1warp_coord(int16_t block) {
  if (block < 0) block = 0;
  if (block > 127) block = 127;   /* *2 stays <= 254 -- never wraps, never hits 0xFF */
  return (uint8_t)(block * 2);
}

#define GB1W_OVERWORLD_MAP  0xC6E8u
#define GB1W_OVERWORLD_END  0xCBFCu   /* one past the game's own wOverworldMap buffer */

bool gb1warp_viewptr(uint16_t width, int16_t bx, int16_t by, uint16_t* out) {
  if (!out) return false;
  if (width == 0 || width > 128) return false;   /* rgm1_header() itself never returns
                                                    * a wider map (m1 review D2) -- an
                                                    * independent re-check anyway,
                                                    * never trusting the caller alone */
  if (bx < 0 || by < 0 || bx > 127 || by > 127) return false;

  /* viewptr = wOverworldMap + 7 + W + (W+6)*by + bx -- see this function's own
   * doc comment (gb1_warp.h) for the citation. All arithmetic in uint32_t: the
   * widest possible term is (128+6)*127 + 128 + 7 + 127, comfortably inside a
   * uint32_t, so this never wraps before the bounds check below sees it. */
  uint32_t off = 7u + (uint32_t)width + (uint32_t)(width + 6u) * (uint32_t)by + (uint32_t)bx;
  uint32_t vp = GB1W_OVERWORLD_MAP + off;
  if (vp < GB1W_OVERWORLD_MAP || vp >= GB1W_OVERWORLD_END) return false;   /* fail closed:
                                                                             * outside the
                                                                             * game's own
                                                                             * buffer */
  *out = (uint16_t)vp;
  return true;
}

/* ======================================================================
 * P472-X3: Gen-1 cross-map write. Offsets inside the 475-byte header cache are RELATIVE to
 * the cache base (gbf_off(GBF_G1_MAPHDR_CACHE) = 0x2607); every absolute address comes from
 * gb_fields.c, never a literal here. Layout and rules: docs/P472-lanes/tr/trace-xmap.md,
 * pokered home/overworld.asm LoadMapHeader (reference only, numbers and behaviour).
 * ====================================================================== */
#include <string.h>
#include "gb_fields.h"

#define XW_FLAG_YELLOW   GB1X_FLAG_YELLOW
#define XW_FLAG_OUTDOOR  GB1X_FLAG_OUTDOOR
#define XW_FLAG_LASTMAP  GB1X_FLAG_LASTMAP
#define XW_FLAG_LASTMAP_UNKNOWN GB1X_FLAG_LASTMAP_UNKNOWN

/* sTileAnimations (pokered engine/menus/save.asm, in the saved main-data span 0x2598..0x3522 the
 * checksum at 0x3523 covers): Continue loads hTileAnimations from it, and LoadPlayerSpriteGraphics
 * resets a saved surf state when it is 0. gb_fields.c has no id for it, so it is the one literal
 * here. Value = byte 12 of the target tileset's header row. */
#define XW_TILE_ANIM_OFF 0x3522u
#define XW_TSROW_ANIM    11u   /* index inside the 12-byte tileset row */

/* cache-relative offsets (save address - 0x2607) */
#define XW_O_MUSIC   0x00u   /* 0x2607 */
#define XW_O_CURMAP  0x03u   /* 0x260a */
#define XW_O_LASTMAP 0x0Au   /* 0x2611 */
#define XW_O_HDR     0x0Cu   /* 0x2613 */
#define XW_O_SPSET   0x42u   /* 0x2649 */
#define XW_O_BGW     0x52u   /* 0x2659 */
#define XW_O_OBJ     0x155u  /* 0x275c */
#define XW_O_TSROW   0x1D0u  /* 0x27d7 */

#define XW_MAX_PEOPLE 15u    /* sprite slots 1..15 (slot 0 is the player) */
#define XW_DIR_COUNT  4u

static void xw_zero(uint8_t* p, uint32_t n) { memset(p, 0, n); }

/* The 54 header bytes: the 10 fixed header bytes verbatim, then four 11-byte connection
 * headers placed by direction (N,S,W,E). The ROM lists only the present ones, in that order;
 * an absent one is 0xFF in its first byte (the game's own "no connection" marker), the rest
 * zero. */
static int xw_fill_hdr(const RomGbMap1* g, const GbMap1Header* hdr, uint8_t map, uint8_t out[GB1X_HDR_LEN]) {
  uint8_t raw[ROM_GBMAP1_HDR_MAX];
  int len = 0;
  if (!rgm1_header_raw(g, map, raw, &len)) return GB1XW_HEADER;
  if (len != 10 + 11 * (int)hdr->nconn + 2 || raw[0] != hdr->tileset_id || raw[1] != hdr->height ||
      raw[2] != hdr->width || raw[9] != hdr->conn_mask) return GB1XW_HEADER;
  xw_zero(out, GB1X_HDR_LEN);
  memcpy(out, raw, 10);
  static const uint8_t dir_bit[XW_DIR_COUNT] = { 3, 2, 1, 0 };   /* N, S, W, E bit numbers */
  uint32_t used = 0;
  for (uint32_t d = 0; d < XW_DIR_COUNT; d++) {
    uint8_t* slot = out + 10 + 11u * d;
    if (hdr->conn_mask & (1u << dir_bit[d])) {
      if (used >= hdr->nconn) return GB1XW_HEADER;
      memcpy(slot, raw + 10 + 11u * used, 11);
      used++;
    } else {
      slot[0] = 0xFF;
    }
  }
  return used == hdr->nconn ? GB1XW_OK : GB1XW_HEADER;
}

/* One person's sprite slot, the way the game's map load fills it: both 16-byte halves zero,
 * image index 0xFF (the game's UpdateSprites sets the real one, and hides an object the
 * toggleable flags hide -- the flags are the save's own and are NOT touched here), then
 * picture id, Y, X and movement byte 1 from the object. Slot 0 (the player) is the old one. */
static void xw_fill_sprites(const GbMap1Objects* o, const uint8_t* old, uint8_t sp[GB1X_SPR_LEN]) {
  xw_zero(sp, GB1X_SPR_LEN);
  memcpy(sp, old, 16);
  memcpy(sp + 256, old + 256, 16);
  for (uint32_t slot = 1; slot <= XW_MAX_PEOPLE; slot++) sp[16u * slot + 2u] = 0xFF;
  for (uint32_t i = 0; i < o->nobjs && i < XW_MAX_PEOPLE; i++) {
    uint32_t slot = i + 1u;
    sp[16u * slot] = o->obj[i].raw[0];
    sp[256u + 16u * slot + 4u] = o->obj[i].raw[1];
    sp[256u + 16u * slot + 5u] = o->obj[i].raw[2];
    sp[256u + 16u * slot + 6u] = o->obj[i].raw[3];
  }
}

/* 0x275c run: signs, wNumSprites + 2 zero offsets, wMapSpriteData (movement byte 2, text id
 * & 0x3f), wMapSpriteExtraData (trainer: class, set; item: id, 0; else 0, 0), Height2, Width2. */
static void xw_fill_objs(const GbMap1Objects* o, const GbMap1Header* hdr, uint8_t out[GB1X_OBJ_LEN]) {
  xw_zero(out, GB1X_OBJ_LEN);
  out[0] = o->nsigns;
  for (uint32_t i = 0; i < o->nsigns; i++) {
    out[1u + 2u * i] = o->signs[i][0];
    out[2u + 2u * i] = o->signs[i][1];
    out[33u + i] = o->signs[i][2];
  }
  out[49] = o->nobjs;
  for (uint32_t i = 0; i < o->nobjs; i++) {
    out[52u + 2u * i] = o->obj[i].raw[4];
    out[53u + 2u * i] = (uint8_t)(o->obj[i].raw[5] & 0x3Fu);
    if (o->obj[i].kind == GBMAP1_OBJ_TRAINER) {
      out[84u + 2u * i] = o->obj[i].raw[6];
      out[85u + 2u * i] = o->obj[i].raw[7];
    } else if (o->obj[i].kind == GBMAP1_OBJ_ITEM) {
      out[84u + 2u * i] = o->obj[i].raw[6];
    }
  }
  out[116] = (uint8_t)(2u * hdr->height);
  out[117] = (uint8_t)(2u * hdr->width);
}

/* Everything that comes from the object block: warps, signs, people, the border block. */
static int xw_build_objects(const RomGbMap1* g, const GbMap1Header* hdr, const uint8_t* old_sprites,
                            Gb1XBuild* out) {
  GbMap1Objects o;
  if (!rgm1_objects(g, hdr, &o)) return GB1XW_OBJECTS;
  if (o.nobjs > XW_MAX_PEOPLE || o.nwarps > ROM_GBMAP1_MAX_WARPS || o.nsigns > ROM_GBMAP1_MAX_SIGNS)
    return GB1XW_OBJECTS;
  xw_zero(out->bgwarp, GB1X_BGW_LEN);
  out->bgwarp[0] = o.border_block;
  out->bgwarp[1] = o.nwarps;
  for (uint32_t i = 0; i < o.nwarps; i++) memcpy(out->bgwarp + 2u + 4u * i, o.warps[i], 4);
  out->bgwarp[GB1X_BGW_LEN - 1u] = 0xFF;                 /* wDestinationWarpID: none pending */
  xw_fill_objs(&o, hdr, out->objs);
  xw_fill_sprites(&o, old_sprites, out->sprites);
  return GB1XW_OK;
}

static int xw_build_wild(const RomGbMap1X* x, uint8_t map, Gb1XBuild* out) {
  GbMap1Wild w;
  if (!rgm1x_wild(x, map, &w)) return GB1XW_WILD;
  xw_zero(out->wild_grass, GB1X_WILD_LEN);
  xw_zero(out->wild_water, GB1X_WILD_LEN);
  if (w.grass_n == ROM_GBMAP1_WILD_MAX) {
    out->wild_grass[0] = w.grass_rate;
    memcpy(out->wild_grass + 1, w.grass, ROM_GBMAP1_WILD_MAX);
  } else if (w.grass_n != 0) return GB1XW_WILD;
  if (w.water_n == ROM_GBMAP1_WILD_MAX) {
    out->wild_water[0] = w.water_rate;
    memcpy(out->wild_water + 1, w.water, ROM_GBMAP1_WILD_MAX);
  } else if (w.water_n != 0) return GB1XW_WILD;
  return GB1XW_OK;
}

/* wSpriteSet + wSpriteSetID: only an OUTDOOR target gets one (an indoor map's pictures come
 * from the sprite slots, and the game's InitMapSprites leaves the old 12 bytes alone). */
static int xw_build_spriteset(const RomGbMap1X* x, uint8_t map, uint8_t xc, uint8_t yc, Gb1XBuild* out) {
  xw_zero(out->spriteset, sizeof out->spriteset);
  if (map >= x->outdoor_maps) return GB1XW_OK;
  uint8_t set_id = 0;
  if (!rgm1x_sprite_set(x, map, xc, yc, out->spriteset, &set_id)) return GB1XW_SPRITESET;
  out->spriteset[11] = set_id;
  out->flags |= XW_FLAG_OUTDOOR;
  return GB1XW_OK;
}

static int xw_build_head(const RomGbMap1* g, const RomGbMap1X* x, const GbMap1Header* hdr,
                         uint8_t map, int16_t bx, int16_t by, Gb1XBuild* out) {
  uint16_t vp = 0;
  uint8_t music = 0, bank = 0;
  if (!gb1warp_viewptr(hdr->width, bx, by, &vp)) return GB1XW_VIEWPTR;
  if (!rgm1x_song(x, map, &music, &bank)) return GB1XW_SONG;
  out->music[0] = music;
  out->music[1] = bank;
  out->pos[0] = map;
  out->pos[1] = (uint8_t)(vp & 0xFFu);
  out->pos[2] = (uint8_t)(vp >> 8);
  out->pos[3] = gb1warp_coord(by);
  out->pos[4] = gb1warp_coord(bx);   /* pos[5], pos[6] (the in-block offsets) stay 0 */
  if (!rgm1_tileset_row(g, hdr->tileset_id, out->tsrow)) return GB1XW_HEADER;
  return xw_fill_hdr(g, hdr, map, out->hdr);
}

/* Tileset animation byte: byte 12 of the target tileset's own header row. */
static int xw_build_tileanim(const RomGbMap1* g, const GbMap1Header* hdr, Gb1XBuild* out) {
  if (!g->read || g->tilesets_off >= g->size) return GB1XW_HEADER;
  uint32_t off = g->tilesets_off + (uint32_t)hdr->tileset_id * 12u + XW_TSROW_ANIM;
  if (off >= g->size) return GB1XW_HEADER;
  uint8_t b = 0;
  if (!g->read(g->ctx, off, &b, 1)) return GB1XW_HEADER;
  out->tile_anim = b;
  return GB1XW_OK;
}

#define XW_MAP_WORDS 32u  /* bytes of a 256-bit map bitmap */
static int xw_bit(const uint8_t* bm, uint32_t i) { return (bm[i >> 3] >> (i & 7u)) & 1; }

/* wLastMap for an INDOOR target T: the outdoor map whose door leads in. The game's LAST_MAP exit
 * warps of T (dest map 0xFF, dest id k) land on warp k of wLastMap, so M is consistent when every
 * such k is < M's warp count and M's warp k leads back to T. Candidates are found by reverse
 * search: pass 0 = maps with a warp straight into T (consistency-checked), each later pass = maps
 * with a warp into a map reached before (so nested rooms find the building's town; Silph Co 11F's
 * own LAST_MAP id 9 indexes nothing in Saffron, so no check there). The first pass that holds an
 * eligible OUTDOOR map decides: old_map if it is among them, else the lowest id. No recursion,
 * a 32-byte bitmap, one GbMap1Objects live at a time, at most num_maps passes. */
static int xw_find_lastmap(const RomGbMap1* g, const RomGbMap1X* x, uint8_t T, uint8_t old_map,
                           uint8_t* found) {
  uint8_t reached[XW_MAP_WORDS], fresh[XW_MAP_WORDS];
  uint8_t ks[ROM_GBMAP1_MAX_WARPS];
  uint32_t nk = 0;
  GbMap1Header h;
  GbMap1Objects o;
  memset(reached, 0, sizeof reached);
  reached[T >> 3] |= (uint8_t)(1u << (T & 7u));
  if (!rgm1_header(g, T, &h) || !rgm1_objects(g, &h, &o)) return GB1XW_OBJECTS;
  for (uint32_t i = 0; i < o.nwarps && i < ROM_GBMAP1_MAX_WARPS; i++)
    if (o.warps[i][3] == 0xFFu) ks[nk++] = o.warps[i][2];
  for (uint32_t pass = 0; pass < g->num_maps; pass++) {
    int best = -1, old_ok = 0;
    memset(fresh, 0, sizeof fresh);
    for (uint32_t m = 0; m < g->num_maps && m < 256u; m++) {
      if (xw_bit(reached, m)) continue;
      if (!rgm1_header(g, (uint8_t)m, &h)) continue;           /* not a real map row */
      if (!rgm1_objects(g, &h, &o)) continue;   /* Red 0xE7: a map whose object block the reader refuses cannot be a door map */
      int hit = 0;
      for (uint32_t i = 0; i < o.nwarps && i < ROM_GBMAP1_MAX_WARPS; i++)
        if (o.warps[i][3] != 0xFFu && xw_bit(reached, o.warps[i][3])) hit = 1;
      if (!hit) continue;
      if (m >= x->outdoor_maps) { fresh[m >> 3] |= (uint8_t)(1u << (m & 7u)); continue; }
      int ok = 1;
      if (pass == 0)   /* a nested room's own LAST_MAP ids index its building, so only direct doors are checked */
        for (uint32_t i = 0; i < nk; i++)
          if (ks[i] >= o.nwarps || o.warps[ks[i]][3] != T) ok = 0;
      if (!ok) continue;
      if (best < 0) best = (int)m;
      if (m == old_map) old_ok = 1;
    }
    if (best >= 0) { *found = old_ok ? old_map : (uint8_t)best; return GB1XW_OK; }
    int grew = 0;
    for (uint32_t i = 0; i < XW_MAP_WORDS; i++) { if (fresh[i]) grew = 1; reached[i] |= fresh[i]; }
    if (!grew) break;
  }
  return GB1XW_NO_LASTMAP;
}

int gb1xwarp_build(const RomGbMap1* g, const RomGbMap1X* x, uint8_t target_map,
                   int16_t bx, int16_t by, const uint8_t* old_sprite_state, uint8_t old_map,
                   Gb1XBuild* out) {
  if (!out) return GB1XW_ARG;
  xw_zero((uint8_t*)out, sizeof *out);
  if (!g || !x || !old_sprite_state || !g->ok || !x->ok) return GB1XW_ARG;
  if (target_map >= g->num_maps) return GB1XW_BAD_MAP;
  GbMap1Header hdr;
  if (!rgm1_header(g, target_map, &hdr)) return GB1XW_BAD_MAP;
  Gb1MapBounds bd = { target_map, hdr.width, hdr.height, true };
  Gb1Warp w = { target_map, bx, by };
  int rc = gb1warp_check(&bd, &w);
  if (rc == GB1W_OUT_OF_BOUNDS) return GB1XW_OUT_OF_BOUNDS;
  if (rc != GB1W_OK) return GB1XW_BAD_MAP;

  out->target_map = target_map;
  out->outdoor_maps = x->outdoor_maps;
  if (g->num_maps == 249u) out->flags |= XW_FLAG_YELLOW;   /* Yellow's table is 249 long, Red/Blue's 248 */
  rc = xw_build_head(g, x, &hdr, target_map, bx, by, out);
  if (rc == GB1XW_OK) rc = xw_build_spriteset(x, target_map, out->pos[4], out->pos[3], out);
  if (rc == GB1XW_OK) rc = xw_build_objects(g, &hdr, old_sprite_state, out);
  if (rc == GB1XW_OK) rc = xw_build_wild(x, target_map, out);
  if (rc == GB1XW_OK) rc = xw_build_tileanim(g, &hdr, out);
  if (rc == GB1XW_OK && target_map >= x->outdoor_maps) {
    uint8_t lm = 0;
    int lr = xw_find_lastmap(g, x, target_map, old_map, &lm);
    if (lr == GB1XW_OK) { out->last_map = lm; out->flags |= XW_FLAG_LASTMAP; }
    else if (lr == GB1XW_NO_LASTMAP) out->flags |= XW_FLAG_LASTMAP_UNKNOWN;
    else rc = lr;
  }
  if (rc != GB1XW_OK) { xw_zero((uint8_t*)out, sizeof *out); return rc; }
  out->valid = 1;
  return GB1XW_OK;
}

/* ---- apply / restore ---- */

static bool xw_is_gen1(const GbSession* s) { return s && s->open && s->img && s->gen == GB_GEN1; }

static GbsStatus xw_put(GbSession* s, uint32_t base, uint32_t rel, const uint8_t* p, uint32_t n) {
  return gbs_write_field(s, base + rel, p, n);
}

static int xw_snapshot(GbSession* s, Gb1XSnap* snap) {
  uint32_t c = gbf_off(GBF_G_RED, GBF_G1_MAPHDR_CACHE);
  if (gbf_len(GBF_G_RED, GBF_G1_MAPHDR_CACHE) != GB1X_CACHE_LEN || gbf_len(GBF_G_RED, GBF_G1_SPRITE_STATE) != GB1X_SPR_LEN)
    return GB1XW_ARG;
  if (gbs_read_field(s, c, snap->cache, GB1X_CACHE_LEN) != GBS_OK) return GB1XW_SNAPSHOT;
  if (gbs_read_field(s, gbf_off(GBF_G_RED, GBF_G1_WILD_GRASS), snap->wild_grass, GB1X_WILD_LEN) != GBS_OK) return GB1XW_SNAPSHOT;
  if (gbs_read_field(s, gbf_off(GBF_G_RED, GBF_G1_WILD_WATER), snap->wild_water, GB1X_WILD_LEN) != GBS_OK) return GB1XW_SNAPSHOT;
  if (gbs_read_field(s, gbf_off(GBF_G_RED, GBF_G1_SPRITE_STATE), snap->sprites, GB1X_SPR_LEN) != GBS_OK) return GB1XW_SNAPSHOT;
  if (gbs_read_field(s, XW_TILE_ANIM_OFF, &snap->tile_anim, 1) != GBS_OK) return GB1XW_SNAPSHOT;
  snap->valid = 1;
  return GB1XW_OK;
}

/* The header-cache runs, in address order. */
static GbsStatus xw_write_cache(GbSession* s, const Gb1XBuild* b, const Gb1XSnap* snap) {
  uint32_t c = gbf_off(GBF_G_RED, GBF_G1_MAPHDR_CACHE);
  GbsStatus st = xw_put(s, c, XW_O_MUSIC, b->music, sizeof b->music);
  if (st == GBS_OK) st = xw_put(s, c, XW_O_CURMAP, b->pos, sizeof b->pos);
  (void)snap;
  if (st == GBS_OK && (b->flags & XW_FLAG_LASTMAP))
    st = xw_put(s, c, XW_O_LASTMAP, &b->last_map, 1);   /* the outdoor map whose door leads in */
  if (st == GBS_OK) st = xw_put(s, c, XW_O_HDR, b->hdr, GB1X_HDR_LEN);
  if (st == GBS_OK && (b->flags & XW_FLAG_OUTDOOR)) st = xw_put(s, c, XW_O_SPSET, b->spriteset, sizeof b->spriteset);
  if (st == GBS_OK) st = xw_put(s, c, XW_O_BGW, b->bgwarp, GB1X_BGW_LEN);
  if (st == GBS_OK) st = xw_put(s, c, XW_O_OBJ, b->objs, GB1X_OBJ_LEN);
  if (st == GBS_OK) st = xw_put(s, c, XW_O_TSROW, b->tsrow, sizeof b->tsrow);
  return st;
}

/* Yellow only: wPikachuOverworldStateFlags bit 4 and wPikachuSpawnState = 2 (what the game's
 * own connection code sets on entering a connected map). */
static GbsStatus xw_write_pika(GbSession* s, const Gb1XSnap* snap) {
  uint32_t fo = gbf_off(GBF_G_YELLOW, GBF_Y_PIKA_FLAGS), so = gbf_off(GBF_G_YELLOW, GBF_Y_PIKA_SPAWN);
  uint32_t c = gbf_off(GBF_G_RED, GBF_G1_MAPHDR_CACHE);
  if (!fo || !so || fo < c || fo >= c + GB1X_CACHE_LEN) return GBS_ERR_ARG;
  uint8_t flags = (uint8_t)(snap->cache[fo - c] | 0x10u), spawn = 2;
  GbsStatus st = gbs_write_field(s, fo, &flags, 1);
  if (st == GBS_OK) st = gbs_write_field(s, so, &spawn, 1);
  return st;
}

int gb1xwarp_apply(GbSession* s, const Gb1XBuild* b, Gb1XSnap* snap, GbsStatus* st_out) {
  if (st_out) *st_out = GBS_OK;
  if (!xw_is_gen1(s) || !b || !snap || !b->valid) return GB1XW_ARG;
  snap->valid = 0;
  int rc = xw_snapshot(s, snap);
  if (rc != GB1XW_OK) return rc;

  GbsStatus st = xw_write_cache(s, b, snap);
  if (st == GBS_OK) st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_WILD_GRASS), b->wild_grass, GB1X_WILD_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_WILD_WATER), b->wild_water, GB1X_WILD_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_SPRITE_STATE), b->sprites, GB1X_SPR_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, XW_TILE_ANIM_OFF, &b->tile_anim, 1);
  if (st == GBS_OK && (b->flags & XW_FLAG_YELLOW)) st = xw_write_pika(s, snap);
  if (st == GBS_OK) st = gbs_finish(s);
  if (st == GBS_OK) return GB1XW_OK;
  if (st_out) *st_out = st;
  (void)gb1xwarp_restore(s, snap);   /* best effort: the caller still discards a failed image */
  return GB1XW_WRITE;
}

GbsStatus gb1xwarp_restore(GbSession* s, const Gb1XSnap* snap) {
  if (!xw_is_gen1(s) || !snap || !snap->valid) return GBS_ERR_ARG;
  GbsStatus st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_MAPHDR_CACHE), snap->cache, GB1X_CACHE_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_WILD_GRASS), snap->wild_grass, GB1X_WILD_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_WILD_WATER), snap->wild_water, GB1X_WILD_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, gbf_off(GBF_G_RED, GBF_G1_SPRITE_STATE), snap->sprites, GB1X_SPR_LEN);
  if (st == GBS_OK) st = gbs_write_field(s, XW_TILE_ANIM_OFF, &snap->tile_anim, 1);
  if (st == GBS_OK) st = gbs_finish(s);
  return st;
}

/* P472-Z1-B: Game Boy Town Map data located BY SHAPE; see rom_gbtown.h. Pure C. */
#include "rom_gbtown.h"

#include <string.h>

#define GB_BANK 0x4000u

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static bool win_ptr(uint16_t p) { return p >= 0x4000u && p < 0x8000u; }

static bool rd(const RomGbTown* t, uint32_t off, void* dst, uint32_t len) {
  if (!t->read || !dst || len == 0 || off >= t->size || len > t->size - off) return false;
  return t->read(t->ctx, off, dst, len);
}

/* ------------------------------------------------------------------ scan -- */
typedef bool (*ScanCb)(const uint8_t* w);

/* Every file offset whose `look` bytes satisfy cb, windowed through the scratch. Stores the first `cap` hits, returns how many
 * there are in all (so a caller can demand exactly one). */
static uint32_t scan(const RomGbTown* t, uint8_t* sc, uint32_t sc_len, ScanCb cb, uint32_t look, uint32_t* out, uint32_t cap) {
  uint32_t n = 0;
  if (!sc || sc_len < look + 16u || t->size < look) return 0;
  const uint32_t step = sc_len - look + 1u;
  for (uint32_t base = 0; base + look <= t->size; base += step) {
    uint32_t take = t->size - base;
    if (take > sc_len) take = sc_len;
    if (!rd(t, base, sc, take)) return n;
    for (uint32_t i = 0; i + look <= take; i++) {
      if (!cb(sc + i)) continue;
      if (n < cap) out[n] = base + i;
      n++;
    }
  }
  return n;
}

/* Exactly one hit, else 0 (offset 0 is never a table here). */
static uint32_t scan_one(const RomGbTown* t, uint8_t* sc, uint32_t sc_len, ScanCb cb, uint32_t look) {
  uint32_t hit[2] = { 0, 0 };
  return scan(t, sc, sc_len, cb, look, hit, 2) == 1u ? hit[0] : 0u;
}

/* ----------------------------------------------------------------- Gen 1 -- */
#define G1_INT_LOOK (RGT1_EXT_N * 3u + RGT1_INT_MAX * 4u + 1u)

/* ExternalMapEntries: 37 rows of (coord, ptr into the bank window), all names within one small span, row 11 (the unused row)
 * at cell 0,0; InternalMapEntries right behind: rows (group ceiling ascending, coord, ptr) ending in 0xFF. */
static bool cb_g1_ext(const uint8_t* w) {
  uint16_t lo = 0xFFFFu, hi = 0;
  for (uint32_t i = 0; i < RGT1_EXT_N; i++) {
    uint16_t p = rd16(w + i * 3u + 1u);
    if (!win_ptr(p)) return false;
    if (p < lo) lo = p;
    if (p > hi) hi = p;
  }
  if (hi - lo > 0x0800u || w[11 * 3] != 0x00u) return false;
  const uint8_t* r = w + RGT1_EXT_N * 3u;
  uint8_t prev = 0;
  for (uint32_t i = 0; i < RGT1_INT_MAX; i++, r += 4) {
    if (r[0] == 0xFFu) return i >= 20u;
    if (r[0] <= prev || !win_ptr(rd16(r + 2))) return false;
    prev = r[0];
  }
  return false;
}

/* The loader's idiom for CompressedMap: LD HL,wTileMap(screen origin)  LD DE,imm16  then LD A,(DE) / AND A / JR Z. The run-length
 * data (nonzero run bytes, low nibble = run, 0-terminated) lives in the bank the loader's code sits in; its runs must fill
 * exactly 360 cells. (A scan for the stream's own shape alone finds four false streams in Red.) */
static bool cb_g1_rle(const uint8_t* w) {
  return w[0] == 0x21u && w[1] == 0xA0u && w[2] == 0xC3u && w[3] == 0x11u && win_ptr(rd16(w + 4)) &&
         w[6] == 0x1Au && w[7] == 0xA7u && w[8] == 0x28u;
}

/* Decode the stream at `off` into out (may be NULL: only validate). True iff it fills exactly 360 cells. */
static bool g1_rle(const RomGbTown* t, uint32_t off, uint8_t* out) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < 255u; i++) {
    uint8_t b;
    if (!rd(t, off + i, &b, 1)) return false;
    if (b == 0) return n == RGT1_MAP_CELLS;
    uint8_t run = b & 0x0Fu;
    if (run == 0 || n + run > RGT1_MAP_CELLS) return false;
    for (; run; run--, n++) if (out) out[n] = (uint8_t)(b >> 4);
  }
  return false;
}

/* The loader's own idiom: LD HL,imm16  LD DE,$9600  LD BC,$0100  LD A,bank (the 16 tiles go to VRAM tile $60). */
static bool cb_g1_tiles(const uint8_t* w) {
  return w[0] == 0x21u && win_ptr(rd16(w + 1)) && w[3] == 0x11u && w[4] == 0x00u && w[5] == 0x96u &&
         w[6] == 0x01u && w[7] == 0x00u && w[8] == 0x01u && w[9] == 0x3Eu && w[10] < 0x40u;
}

static bool open1(RomGbTown* t, uint8_t* sc, uint32_t sc_len) {
  t->ext_off = scan_one(t, sc, sc_len, cb_g1_ext, G1_INT_LOOK);
  uint32_t rcode = scan_one(t, sc, sc_len, cb_g1_rle, 9u);
  uint32_t code = scan_one(t, sc, sc_len, cb_g1_tiles, 11u);
  if (!t->ext_off || !rcode || !code) return false;
  uint8_t rp[6];
  if (!rd(t, rcode, rp, sizeof rp)) return false;
  t->rle_off = (rcode / GB_BANK) * GB_BANK + (uint32_t)(rd16(rp + 4) - GB_BANK);
  if (!g1_rle(t, t->rle_off, 0)) return false;
  uint8_t w[11];
  if (!rd(t, code, w, sizeof w)) return false;
  t->tiles_off = (uint32_t)w[10] * GB_BANK + (uint32_t)(rd16(w + 1) - GB_BANK);   /* w[10] = the LD A,bank operand */
  t->bank_base = (t->ext_off / GB_BANK) * GB_BANK;
  t->int_off = t->ext_off + RGT1_EXT_N * 3u;
  uint8_t row[4];
  t->int_n = 0;
  for (uint32_t i = 0; i < RGT1_INT_MAX; i++) {
    if (!rd(t, t->int_off + i * 4u, row, 1) || row[0] == 0xFFu) break;
    t->int_n++;
  }
  return t->tiles_off + RGT1_TILES_BYTES <= t->size && t->int_n >= 20u;
}

bool rgt1_entry(const RomGbTown* t, uint8_t map_id, uint8_t* x, uint8_t* y, uint16_t* name_ptr) {
  if (!t || t->gen != 1 || !x || !y || !name_ptr) return false;
  uint8_t r[4];
  if (map_id < RGT1_FIRST_INDOOR) {
    if (!rd(t, t->ext_off + (uint32_t)map_id * 3u, r, 3)) return false;
    *x = r[0] & 0x0Fu; *y = (uint8_t)(r[0] >> 4); *name_ptr = rd16(r + 1);
    return true;
  }
  for (uint32_t i = 0; i < t->int_n; i++) {
    if (!rd(t, t->int_off + i * 4u, r, 4)) return false;
    if (map_id >= r[0]) continue;
    *x = r[1] & 0x0Fu; *y = (uint8_t)(r[1] >> 4); *name_ptr = rd16(r + 2);
    return true;
  }
  return false;
}

bool rgt1_map(const RomGbTown* t, uint8_t* out) {
  if (!t || t->gen != 1 || !out) return false;
  return g1_rle(t, t->rle_off, out);
}

/* ----------------------------------------------------------------- Gen 2 -- */
#define G2_LM_LOOK (RGT2_LM_N * 4u)

/* Landmarks: row 0 at 0,0 (the "special" place), 96 rows of (x, y, ptr into the bank window), each inside the 160 x 144 screen
 * plus the table's 8/16 bias. */
static bool cb_g2_lm(const uint8_t* w) {
  if (w[0] != 0 || w[1] != 0) return false;
  for (uint32_t i = 0; i < RGT2_LM_N; i++) {
    const uint8_t* r = w + i * 4u;
    if (r[0] > 168u || r[1] > 160u || !win_ptr(rd16(r + 2))) return false;
  }
  return true;
}

/* JohtoMap then KantoMap: 2 x (360 tile ids, a 0xFF), ids small, a plausible number of distinct tiles in each. */
static bool plausible_map(const uint8_t* m) {
  uint8_t seen[16];
  uint32_t distinct = 0;
  memset(seen, 0, sizeof seen);
  for (uint32_t i = 0; i < RGT2_MAP_CELLS; i++) {
    if (m[i] > 0x7Fu) return false;
    if (!(seen[m[i] >> 3] & (1u << (m[i] & 7u)))) { seen[m[i] >> 3] |= (uint8_t)(1u << (m[i] & 7u)); distinct++; }
  }
  return distinct >= 15u && distinct <= 64u;
}
static bool cb_g2_maps(const uint8_t* w) {
  return w[RGT2_MAP_CELLS] == 0xFFu && w[2u * RGT2_MAP_CELLS + 1u] == 0xFFu &&
         plausible_map(w) && plausible_map(w + RGT2_MAP_CELLS + 1u);
}

/* The loader's idiom: LD HL,imm16  LD DE,$9000  LD BC,(bank<<8 | 48 tiles)  CALL. */
static bool cb_g2_gfx(const uint8_t* w) {
  return w[0] == 0x21u && win_ptr(rd16(w + 1)) && w[3] == 0x11u && w[4] == 0x00u && w[5] == 0x90u &&
         w[6] == 0x01u && w[7] == 0x30u && w[9] == 0xCDu;
}

/* Kanto's first landmark row is the one named PALLET TOWN (charmap 8F 80 8B 8B 84 93 ..). Look in rows 44..49 (Crystal 47, Gold/Silver
 * 46); it must be found exactly once there, else the table is refused. */
static uint8_t g2_find_kanto(const RomGbTown* t) {
  static const uint8_t pallet[6] = { 0x8Fu, 0x80u, 0x8Bu, 0x8Bu, 0x84u, 0x93u };
  uint8_t found = 0, hits = 0;
  for (uint8_t row = 44u; row <= 49u; row++) {
    uint8_t r[4], nm[6];
    if (!rd(t, t->lm_off + (uint32_t)row * 4u, r, 4)) return 0;
    uint16_t np = rd16(r + 2);
    if (!win_ptr(np) || !rd(t, t->bank_base + (uint32_t)(np - GB_BANK), nm, sizeof nm)) continue;
    if (memcmp(nm, pallet, sizeof pallet) == 0) { found = row; hits++; }
  }
  return hits == 1u ? found : 0u;
}

static bool open2(RomGbTown* t, uint8_t* sc, uint32_t sc_len) {
  t->lm_off = scan_one(t, sc, sc_len, cb_g2_lm, G2_LM_LOOK);
  t->map_off[0] = scan_one(t, sc, sc_len, cb_g2_maps, 2u * RGT2_MAP_CELLS + 2u);
  uint32_t code = scan_one(t, sc, sc_len, cb_g2_gfx, 10u);
  if (!t->lm_off || !t->map_off[0] || !code) return false;
  t->map_off[1] = t->map_off[0] + RGT2_MAP_CELLS + 1u;
  uint8_t w[10];
  if (!rd(t, code, w, sizeof w)) return false;
  t->gfx_off = (uint32_t)w[8] * GB_BANK + (uint32_t)(rd16(w + 1) - GB_BANK);
  t->bank_base = (t->lm_off / GB_BANK) * GB_BANK;
  t->kanto_first = g2_find_kanto(t);
  return t->kanto_first != 0u && t->gfx_off < t->size;
}

bool rgt2_landmark(const RomGbTown* t, uint8_t idx, int16_t* px, int16_t* py, uint16_t* name_ptr) {
  uint8_t r[4];
  if (!t || t->gen != 2 || idx >= RGT2_LM_N || !px || !py || !name_ptr || !rd(t, t->lm_off + (uint32_t)idx * 4u, r, 4)) return false;
  *px = (int16_t)((int16_t)r[0] - 8); *py = (int16_t)((int16_t)r[1] - 16); *name_ptr = rd16(r + 2);
  return true;
}

uint8_t rgt2_region_of(const RomGbTown* t, uint8_t idx) {
  if (!t || t->gen != 2 || t->kanto_first == 0u) return 0u;
  return (idx >= t->kanto_first && idx < t->kanto_first + RGT2_KANTO_ROWS) ? 1u : 0u;
}

bool rgt2_map(const RomGbTown* t, uint8_t region, uint8_t* out) {
  if (!t || t->gen != 2 || region > 1u || !out) return false;
  return rd(t, t->map_off[region], out, RGT2_MAP_CELLS);
}

/* ---------------------------------------------------------------- shared -- */
bool rgt_open(RomGbTown* t, GbReadFn read, void* ctx, uint32_t size, uint8_t gen, uint8_t* scratch, uint32_t scratch_len) {
  if (!t) return false;
  memset(t, 0, sizeof *t);
  t->read = read; t->ctx = ctx; t->size = size;
  if (!read || size == 0 || !scratch || scratch_len < RGT_SCRATCH_MIN || (gen != 1u && gen != 2u)) return false;
  bool ok = gen == 1u ? open1(t, scratch, scratch_len) : open2(t, scratch, scratch_len);
  if (!ok) {
    GbReadFn r = t->read; void* c = t->ctx; uint32_t s = t->size;
    memset(t, 0, sizeof *t);
    t->read = r; t->ctx = c; t->size = s;
    return false;
  }
  t->gen = gen;
  return true;
}

uint8_t rgt_name_raw(const RomGbTown* t, uint16_t name_ptr, uint8_t* out, uint8_t cap) {
  if (!t || t->gen == 0 || !out || cap < 2u || !win_ptr(name_ptr)) return 0;
  uint8_t n = 0;
  for (uint8_t i = 0; i + 1u < cap; i++) {
    uint8_t b;
    if (!rd(t, t->bank_base + (uint32_t)(name_ptr - GB_BANK) + i, &b, 1)) break;
    if (b == 0x50u) { out[n] = 0x50u; return n; }
    out[n++] = b;
  }
  out[n] = 0x50u;
  return n;
}

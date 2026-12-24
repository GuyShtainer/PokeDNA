/* Gen-2 overworld map data, located BY SHAPE -- see rom_gbmap2.h for the
 * design and the exact anchor bytes. Pure C: no tonc, no FatFs, no GBA
 * headers. Mirrors rom_gbmap.c's SHAPE only (the pass in gb_shapescan, fileoff(),
 * rd()/rdg(), fail_closed()) -- Gen 1 and Gen 2 share no table. */
#include "rom_gbmap2.h"

#include <string.h>

#define GB_BANK   0x4000u
#define GB_WIN_LO 0x4000u
#define GB_WIN_HI 0x8000u

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

static uint32_t fileoff(uint32_t bank, uint16_t addr) {
  if (addr < GB_WIN_LO) return addr;          /* home bank, bank byte ignored */
  return bank * GB_BANK + (uint32_t)(addr - GB_WIN_LO);
}

typedef struct {
  GbReadFn read;
  void*    ctx;
  uint32_t size;
} Scan;

static int rd(const Scan* s, uint32_t off, void* dst, uint32_t len) {
  if (!s->read || len == 0) return 0;
  if (off >= s->size || len > s->size - off) return 0;
  return s->read(s->ctx, off, dst, len) ? 1 : 0;
}

static int rdg(const RomGbMap2* g, uint32_t off, void* dst, uint32_t len) {
  if (!g->read || len == 0) return 0;
  if (off >= g->size || len > g->size - off) return 0;
  return g->read(g->ctx, off, dst, len) ? 1 : 0;
}

/* ---- Anchor 1: GetAnyMapPointer -> MapGroupPointers ADDRESS (offset 6-7).
 * C5 05 48 06 00 21 lo hi 09 09 2A 66 6F C1 0D 06 00 3E 09 CD ?? ?? C9
 * The literal 3E 09 embeds MAP_LENGTH=9, self-validating. 23 bytes. */
static int cb_a1(const uint8_t* w) {
  return w[0]==0xC5 && w[1]==0x05 && w[2]==0x48 && w[3]==0x06 && w[4]==0x00 &&
         w[5]==0x21 && w[8]==0x09 && w[9]==0x09 && w[10]==0x2A && w[11]==0x66 &&
         w[12]==0x6F && w[13]==0xC1 && w[14]==0x0D && w[15]==0x06 && w[16]==0x00 &&
         w[17]==0x3E && w[18]==0x09 && w[19]==0xCD && w[22]==0xC9;
}
#define A1_LOOK 23

/* ---- Anchor 2: GetAnyMapField -> MapGroupPointers BANK (offset 4).
 * F0 ?? F5 3E bb ?? CD ll hh 19 4E 23 46 F1 ?? C9
 * Accepted only when its CD ll hh call target equals anchor 1's own hit
 * (file offset), i.e. GetAnyMapField really does call GetAnyMapPointer. */
static int cb_a2(const uint8_t* w) {
  return w[0]==0xF0 && w[2]==0xF5 && w[3]==0x3E && w[6]==0xCD && w[9]==0x19 &&
         w[10]==0x4E && w[11]==0x23 && w[12]==0x46 && w[13]==0xF1 && w[15]==0xC9;
}
#define A2_LOOK 16

/* ---- Anchor 3: LoadMapTileset -> Tilesets ADDRESS (offset 3-4) and BANK
 * (offset 21), together. E5 C5 21 lo hi 01 0F 00 FA ?? ?? CD ?? ?? 11 ?? ??
 * 01 0F 00 3E bb CD ?? ?? C1 E1 C9. "01 0F 00" (ld bc,TILESET_LENGTH=15)
 * appears twice -- self-validating. Extra filter: the FA operand (offset
 * 9-10, wMapTileset) and the 11 operand (offset 15-16, wTilesetBank) must
 * both be WRAM (0xC000-0xDFFF). */
static int cb_a3(const uint8_t* w) {
  if (!(w[0]==0xE5 && w[1]==0xC5 && w[2]==0x21 && w[5]==0x01 && w[6]==0x0F &&
        w[7]==0x00 && w[8]==0xFA && w[11]==0xCD && w[14]==0x11 &&
        w[17]==0x01 && w[18]==0x0F && w[19]==0x00 && w[20]==0x3E &&
        w[22]==0xCD && w[25]==0xC1 && w[26]==0xE1 && w[27]==0xC9))
    return 0;
  uint16_t fa = rd16(w + 9);
  uint16_t l11 = rd16(w + 15);
  return fa >= 0xC000u && fa < 0xE000u && l11 >= 0xC000u && l11 < 0xE000u;
}
#define A3_LOOK 28

/* ---- P472-FX3B anchor 4: GetMapSceneID -> MapScenes (bank at offset 1, address at 4-5).
 * 3E bb D7 21 lo hi | E5 2A FE FF 28 10 B8 20 06 2A B9 20 02 18 0A E1 11 04 00 19 18 EA 37 18 03 5E 23 56 E1 C1
 * (ld a,BANK; rst Bankswitch; ld hl,MapScenes; the row loop: $ff terminator, group, number, de 4). 36 bytes. */
static int cb_scene(const uint8_t* w) {
  static const uint8_t tail[30] = { 0xE5,0x2A,0xFE,0xFF,0x28,0x10,0xB8,0x20,0x06,0x2A,0xB9,0x20,0x02,0x18,0x0A,
                                    0xE1,0x11,0x04,0x00,0x19,0x18,0xEA,0x37,0x18,0x03,0x5E,0x23,0x56,0xE1,0xC1 };
  return w[0]==0x3E && w[2]==0xD7 && w[3]==0x21 && memcmp(w + 6, tail, sizeof tail) == 0;
}
#define SCENE_LOOK 36

/* ---- P472-FX3B anchor 5: CopySpriteMovementData -> SpriteMovementData BANK (offset 5) and
 * the row-1 address (offset 26-27 = table + 1, the FACING column); GetSpriteMovementFunction
 * (anchor 6) gives the table address (offset 6-7) and the row count (offset 1) and must agree.
 * 6F F0 ?? F5 3E bb D7 7D C5 CD ?? ?? C1 F1 D7 C9 21 03 00 19 77 D5 5F 16 00 21 lo hi 19 x6
 * FE nn 38 01 AF 21 lo hi 5F 16 00 19 x6 7E C9 */
static int cb_spr_copy(const uint8_t* w) {
  static const uint8_t mid[4] = { 0xD7,0x7D,0xC5,0xCD };
  if (!(w[0]==0x6F && w[1]==0xF0 && w[3]==0xF5 && w[4]==0x3E && memcmp(w + 6, mid, 4) == 0)) return 0;
  if (!(w[12]==0xC1 && w[13]==0xF1 && w[14]==0xD7 && w[15]==0xC9 && w[16]==0x21 && w[17]==0x03 &&
        w[18]==0x00 && w[19]==0x19 && w[20]==0x77 && w[21]==0xD5 && w[22]==0x5F && w[23]==0x16 &&
        w[24]==0x00 && w[25]==0x21)) return 0;
  for (int i = 28; i < 34; i++) if (w[i] != 0x19) return 0;
  return 1;
}
#define SPR_COPY_LOOK 34

static int cb_spr_fn(const uint8_t* w) {
  if (!(w[0]==0xFE && w[2]==0x38 && w[3]==0x01 && w[4]==0xAF && w[5]==0x21 && w[8]==0x5F &&
        w[9]==0x16 && w[10]==0x00 && w[17]==0x7E && w[18]==0xC9)) return 0;
  for (int i = 11; i < 17; i++) if (w[i] != 0x19) return 0;
  return 1;
}
#define SPR_FN_LOOK 19

/* Fail-closed contract (matches rom_gbmap.c's own): every `return false`
 * path zeroes every DERIVED field; read/ctx/size (the caller's own inputs)
 * are preserved. */
static bool fail_closed(RomGbMap2* g) {
  GbReadFn read = g->read; void* ctx = g->ctx; uint32_t size = g->size;
  memset(g, 0, sizeof *g);
  g->read = read; g->ctx = ctx; g->size = size;
  return false;
}

/* Tileset row (15 B) plausibility -- design §3.4: the three dba pointers
 * (GFX, Meta, Coll) must be in the banked window (0x4000-0x7FFF), the three
 * bank bytes must be within the ROM's own bank count, and the reserved
 * dw at row offset 0x0B must be zero (the table's own length terminator). */
static int tileset_row_ok(const uint8_t row[15], uint32_t n_banks) {
  uint8_t gfx_bank = row[0], meta_bank = row[3], coll_bank = row[6];
  uint16_t gfx_a = rd16(row + 1), meta_a = rd16(row + 4), coll_a = rd16(row + 7);
  uint16_t reserved = rd16(row + 11);
  if (!(gfx_a >= GB_WIN_LO && gfx_a < GB_WIN_HI)) return 0;
  if (!(meta_a >= GB_WIN_LO && meta_a < GB_WIN_HI)) return 0;
  if (!(coll_a >= GB_WIN_LO && coll_a < GB_WIN_HI)) return 0;
  if (gfx_bank >= n_banks || meta_bank >= n_banks || coll_bank >= n_banks) return 0;
  if (reserved != 0) return 0;
  return 1;
}

/* P472-FX3B: locate MapScenes and SpriteMovementData. Each needs EXACTLY one hit; the sprite table
 * needs its two anchors (bank + FACING column, count + base) to agree. Any miss leaves both fields 0
 * so the cross-map writer refuses rather than guessing; the map viewer itself never needs them. */
static void locate_cross_map(RomGbMap2* g, const Scan* s, const GbShapeJob* jobs) {
  const uint32_t* h = jobs[3].off;
  uint8_t w[SCENE_LOOK];
  g->scenes_off = 0; g->sprmove_off = 0; g->n_sprmove = 0;
  if (jobs[3].n == 1 && rd(s, h[0], w, SCENE_LOOK)) {
    uint32_t off = fileoff(w[1], rd16(w + 4));
    if (off < g->size) g->scenes_off = off;
  }
  const uint32_t* hc = jobs[4].off;
  const uint32_t* hf = jobs[5].off;
  if (jobs[4].n != 1 || jobs[5].n != 1) return;
  uint8_t wc[SPR_COPY_LOOK], wf[SPR_FN_LOOK];
  if (!rd(s, hc[0], wc, sizeof wc) || !rd(s, hf[0], wf, sizeof wf)) return;
  uint16_t base = rd16(wf + 6);
  if (rd16(wc + 26) != (uint16_t)(base + 1u) || wf[1] == 0 || wf[1] > 128u) return;
  uint32_t off = fileoff(wc[5], base);
  if (off >= g->size || (uint64_t)off + (uint64_t)wf[1] * 6u > g->size) return;
  g->sprmove_off = off; g->n_sprmove = wf[1];
}

const GbShapeRule rgm2_rules[RGM2_JOBS] = {   /* each gate is bytes its matcher demands */
  { cb_a1,       A1_LOOK,       0, 0xC5, 0xC5, { { 1, 0x05, 0x05 }, { 2, 0x48, 0x48 } }, 0 },
  { cb_a2,       A2_LOOK,       0, 0xF0, 0xF0, { { 2, 0xF5, 0xF5 }, { 3, 0x3E, 0x3E } }, 0 },
  { cb_a3,       A3_LOOK,       0, 0xE5, 0xE5, { { 1, 0xC5, 0xC5 }, { 2, 0x21, 0x21 } }, 0 },
  { cb_scene,    SCENE_LOOK,    0, 0x3E, 0x3E, { { 2, 0xD7, 0xD7 }, { 3, 0x21, 0x21 } }, 0 },
  { cb_spr_copy, SPR_COPY_LOOK, 0, 0x6F, 0x6F, { { 1, 0xF0, 0xF0 }, { 3, 0xF5, 0xF5 } }, 0 },
  { cb_spr_fn,   SPR_FN_LOOK,   0, 0xFE, 0xFE, { { 4, 0xAF, 0xAF }, { 5, 0x21, 0x21 } }, 0 },
};

void rgm2_jobs(GbShapeJob* jobs, Rgm2Hits* h) {
  jobs[0] = (GbShapeJob){ &rgm2_rules[0], h->a1, 2, 0 };
  jobs[1] = (GbShapeJob){ &rgm2_rules[1], h->a2, 8, 0 };
  jobs[2] = (GbShapeJob){ &rgm2_rules[2], h->a3, 2, 0 };
  jobs[3] = (GbShapeJob){ &rgm2_rules[3], h->scene, 2, 0 };
  jobs[4] = (GbShapeJob){ &rgm2_rules[4], h->spr_copy, 2, 0 };
  jobs[5] = (GbShapeJob){ &rgm2_rules[5], h->spr_fn, 2, 0 };
}

bool rgm2_decide(RomGbMap2* g, const GbShapeJob* jobs) {
  const uint32_t size = g->size;
  Scan s = { g->read, g->ctx, g->size };

  /* Anchor 1: MapGroupPointers address, exactly 1 hit required. */
  const uint32_t* h1 = jobs[0].off;
  if (jobs[0].n != 1) return fail_closed(g);
  uint8_t w1[A1_LOOK];
  if (!rd(&s, h1[0], w1, sizeof w1)) return fail_closed(g);
  uint16_t groups_addr = rd16(w1 + 6);

  /* Anchor 2: MapGroupPointers bank, exactly 1 CROSS-VALIDATED hit required. */
  const uint32_t* h2raw = jobs[1].off;
  const uint32_t n2raw = jobs[1].n;
  uint32_t h2good[2]; uint32_t n2 = 0;
  if (n2raw > 8) return fail_closed(g);   /* only 8 are kept: "exactly one" must be decided on all of them */
  for (uint32_t i = 0; i < n2raw; i++) {
    uint8_t w2[A2_LOOK];
    if (!rd(&s, h2raw[i], w2, sizeof w2)) continue;
    uint16_t call_target = rd16(w2 + 7);
    if (call_target == h1[0]) { if (n2 < 2) h2good[n2] = h2raw[i]; n2++; }
  }
  if (n2 != 1) return fail_closed(g);
  uint8_t w2[A2_LOOK];
  if (!rd(&s, h2good[0], w2, sizeof w2)) return fail_closed(g);
  uint8_t groups_bank = w2[4];
  uint32_t groups_off = fileoff(groups_bank, groups_addr);

  /* Anchor 3: Tilesets address + bank together, exactly 1 hit required. */
  const uint32_t* h3 = jobs[2].off;
  if (jobs[2].n != 1) return fail_closed(g);
  uint8_t w3[A3_LOOK];
  if (!rd(&s, h3[0], w3, sizeof w3)) return fail_closed(g);
  uint16_t tilesets_addr = rd16(w3 + 3);
  uint8_t  tilesets_bank = w3[21];
  uint32_t tilesets_off = fileoff(tilesets_bank, tilesets_addr);

  /* Group table length -- derived, never compiled in (design §3.4/§1(2)):
   * N = (entry[0] - table_addr) / 2, cross-checked by requiring all N
   * entries in $4000-$7FFF and entry [N] to fail that test. */
  if (groups_off >= size || size - groups_off < 2) return fail_closed(g);
  uint16_t entry0;
  { uint8_t tmp[2]; if (!rd(&s, groups_off, tmp, 2)) return fail_closed(g); entry0 = rd16(tmp); }
  if (entry0 < groups_addr) return fail_closed(g);
  uint32_t n_groups = (uint32_t)(entry0 - groups_addr) / 2u;
  if (n_groups < 1 || n_groups > 64) return fail_closed(g);
  {
    int all_in = 1;
    for (uint32_t i = 0; i < n_groups; i++) {
      uint8_t tmp[2];
      if (!rd(&s, groups_off + i * 2u, tmp, 2)) return fail_closed(g);
      uint16_t e = rd16(tmp);
      if (!(e >= GB_WIN_LO && e < GB_WIN_HI)) { all_in = 0; break; }
    }
    if (!all_in) return fail_closed(g);
    uint8_t tmp[2];
    if (!rd(&s, groups_off + n_groups * 2u, tmp, 2)) return fail_closed(g);
    uint16_t e_extra = rd16(tmp);
    if (e_extra >= GB_WIN_LO && e_extra < GB_WIN_HI) return fail_closed(g);  /* must FAIL the in-window test */
  }

  /* Tileset row count -- derived by walking rows until one is implausible. */
  uint32_t n_banks = size / GB_BANK;
  uint32_t n_tilesets = 0;
  for (;;) {
    uint32_t base = tilesets_off + n_tilesets * 15u;
    uint8_t row[15];
    if (!rd(&s, base, row, sizeof row)) break;
    if (!tileset_row_ok(row, n_banks)) break;
    n_tilesets++;
    if (n_tilesets > 255) return fail_closed(g);  /* runaway, never happens on real data */
  }
  if (n_tilesets < 1) return fail_closed(g);

  g->groups_off = groups_off;
  g->groups_bank = groups_bank;
  g->n_groups = (uint16_t)n_groups;
  g->tilesets_off = tilesets_off;
  g->n_tilesets = (uint8_t)n_tilesets;
  g->ok = 1;

  /* Structural cross-check (design's own "validate group 1/map 1" rule):
   * resolve group 1 / map 1 through the full two-hop chain and its
   * tileset; fail closed if either fails. */
  GbMap2Map m0;
  if (!rgm2_map(g, 1, 1, &m0)) return fail_closed(g);
  GbMap2Tileset ts0;
  if (!rgm2_tileset(g, m0.tileset_id, &ts0)) return fail_closed(g);

  locate_cross_map(g, &s, jobs);   /* optional: leaves scenes_off / sprmove_off 0 when absent */
  return true;
}

bool rgm2_open(RomGbMap2* g, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  g->read = read; g->ctx = ctx; g->size = size;
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;

  Rgm2Hits h;
  GbShapeJob jobs[RGM2_JOBS];
  rgm2_jobs(jobs, &h);
  GbReadGuard q = { read, ctx, 0 };
  if (!gb_shapescan(gb_readguard_read, &q, size, scratch, scratch_len, jobs, RGM2_JOBS)) return fail_closed(g);
  g->read = gb_readguard_read; g->ctx = &q;
  const bool ok = rgm2_decide(g, jobs);
  g->read = read; g->ctx = ctx;
  if (q.failed) return fail_closed(g);
  return ok;
}

/* review-opus non-blocking (a): rgm2_map() had no upper bound on `number`
 * -- a garbage/out-of-range number would happily read whatever 9-byte
 * record sat past the real per-group array, in the worst case an entry
 * that still coincidentally passes the MapAttributes plausibility checks
 * below. Derived, never compiled in, same "derive from ROM structure"
 * posture as the group/tileset table lengths in rgm2_open(): for all but
 * the group whose own pointer is the LARGEST (in address terms), the
 * count is the address gap to the next group's own pointer divided by the
 * 9-byte Map record size. The highest-address group has no next-pointer
 * boundary, so it is walked sequentially until a record fails the same
 * plausibility test rgm2_map() itself applies below (capped at 200, well
 * past the largest retail group). */
static uint32_t group_map_count(const RomGbMap2* g, uint8_t group) {
  if (group < 1 || group > g->n_groups) return 0;
  uint16_t this_ptr;
  {
    uint8_t p2[2];
    if (!rdg(g, g->groups_off + (uint32_t)(group - 1) * 2u, p2, 2)) return 0;
    this_ptr = rd16(p2);
  }

  uint32_t best_gap = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < g->n_groups; i++) {
    if (i == (uint32_t)(group - 1)) continue;
    uint8_t p2[2];
    if (!rdg(g, g->groups_off + i * 2u, p2, 2)) continue;
    uint16_t other_ptr = rd16(p2);
    if (other_ptr > this_ptr) {
      uint32_t gap = (uint32_t)(other_ptr - this_ptr) / 9u;
      if (gap < best_gap) best_gap = gap;
    }
  }
  if (best_gap != 0xFFFFFFFFu) return best_gap;

  uint32_t group_base = fileoff(g->groups_bank, this_ptr);
  uint32_t count = 0;
  for (; count < 200u; count++) {
    uint32_t map_off = group_base + count * 9u;
    uint8_t rec[9];
    if (!rdg(g, map_off, rec, sizeof rec)) break;
    uint16_t attr_ptr = rd16(rec + 3);
    uint32_t attr_off = fileoff(rec[0], attr_ptr);
    uint8_t attr[6];
    if (!rdg(g, attr_off, attr, sizeof attr)) break;
    uint8_t height = attr[1], width = attr[2];
    if (height < 1 || height > 64 || width < 1 || width > 64) break;
    uint32_t blocks_off = fileoff(attr[3], rd16(attr + 4));
    uint32_t need = (uint32_t)height * (uint32_t)width;
    if (blocks_off >= g->size || need > g->size - blocks_off) break;
  }
  return count;
}

bool rgm2_map(const RomGbMap2* g, uint8_t group, uint8_t number, GbMap2Map* out) {
  memset(out, 0, sizeof *out);
  if (!g->ok) return false;
  if (group < 1 || group > g->n_groups) return false;

  uint8_t ptr2[2];
  if (!rdg(g, g->groups_off + (uint32_t)(group - 1) * 2u, ptr2, 2)) return false;
  uint16_t group_ptr = rd16(ptr2);
  /* The group's own map array lives in the SAME bank as MapGroupPointers
   * (GetAnyMapPointer derefs it with no intervening bankswitch). */
  uint32_t group_base = fileoff(g->groups_bank, group_ptr);

  if (number < 1) return false;
  if ((uint32_t)number > group_map_count(g, group)) return false;   /* review-opus (a) */
  uint32_t map_off = group_base + (uint32_t)(number - 1) * 9u;
  uint8_t rec[9];
  if (!rdg(g, map_off, rec, sizeof rec)) return false;

  uint8_t attr_bank = rec[0];
  uint8_t tileset_id = rec[1];
  uint8_t environment = rec[2];
  uint16_t attr_ptr = rd16(rec + 3);
  uint8_t tod_pal = rec[7] & 0x0Fu;   /* dn-packed nibble pair -- MUST mask */

  uint32_t attr_off = fileoff(attr_bank, attr_ptr);
  uint8_t attr[12];
  if (!rdg(g, attr_off, attr, sizeof attr)) return false;

  uint8_t border = attr[0], height = attr[1], width = attr[2];
  if (height < 1 || height > 64 || width < 1 || width > 64) return false;
  uint8_t blocks_bank = attr[3];
  uint16_t blocks_ptr = rd16(attr + 4);
  uint8_t conn_mask = attr[11];

  uint32_t blocks_off = fileoff(blocks_bank, blocks_ptr);
  uint32_t blocks_need = (uint32_t)height * (uint32_t)width;
  if (blocks_off >= g->size || blocks_need > g->size - blocks_off) return false;

  uint8_t nconn = 0;
  for (int b = 0; b < 4; b++) if (conn_mask & (1u << b)) nconn++;
  if (nconn > 4) return false;   /* cannot happen (4 bits), belt */

  /* Connection records: 12 B each, N,S,W,E SOURCE order (design §2.3),
   * bitmask bit order is E/W/S/N (design §1(4)) -- these two orders differ. */
  static const uint8_t src_order_bits[4] = { 3u, 2u, 1u, 0u };  /* N,S,W,E -> bit index */
  uint32_t p = attr_off + 12u;
  uint8_t idx = 0;
  for (int k = 0; k < 4; k++) {
    if (!(conn_mask & (1u << src_order_bits[k]))) continue;
    uint8_t rec12[12];
    if (!rdg(g, p, rec12, sizeof rec12)) return false;
    out->conn[idx].group  = rec12[0];
    out->conn[idx].number = rec12[1];
    out->conn[idx].len    = rec12[6];
    out->conn[idx].width  = rec12[7];
    out->conn[idx].y      = rec12[8];
    out->conn[idx].x      = rec12[9];
    idx++;
    p += 12u;
  }

  out->group = group;
  out->number = number;
  out->tileset_id = tileset_id;
  out->environment = environment;
  out->tod_palette = tod_pal;
  out->border_block = border;
  out->height = height;
  out->width = width;
  out->blocks_off = blocks_off;
  out->conn_mask = conn_mask;
  out->nconn = nconn;
  return true;
}

bool rgm2_tileset(const RomGbMap2* g, uint8_t tileset_id, GbMap2Tileset* out) {
  memset(out, 0, sizeof *out);
  if (!g->ok) return false;
  if (tileset_id >= g->n_tilesets) return false;

  uint8_t row[15];
  uint32_t off = g->tilesets_off + (uint32_t)tileset_id * 15u;
  if (!rdg(g, off, row, sizeof row)) return false;

  uint8_t  gfx_bank = row[0], meta_bank = row[3], coll_bank = row[6];
  uint16_t gfx_a = rd16(row + 1), meta_a = rd16(row + 4), coll_a = rd16(row + 7);
  uint16_t pal_a = rd16(row + 13);   /* bare dw, no bank byte (design §7.2) */

  uint32_t gfx_off = fileoff(gfx_bank, gfx_a);
  uint32_t meta_off = fileoff(meta_bank, meta_a);
  uint32_t coll_off = fileoff(coll_bank, coll_a);
  if (gfx_off >= g->size || meta_off >= g->size || coll_off >= g->size) return false;

  /* meta_len is derived from Coll-Meta (design §4: Coll-Meta is $400 or
   * $800 for every same-bank row, an independent confirmation of the 16
   * B/block stride) when Meta and Coll share a bank -- true for all but a
   * handful of rows in each ROM (measured: 1 in Gold, 5 in Crystal; the
   * design doc's own corpus sweep did not flag these because they still
   * decode/parse fine, they just cannot use the Coll-Meta subtraction).
   * For those, fall back to a boundary scan: the smallest OTHER row's own
   * Meta address in the SAME bank that is greater than this row's Meta
   * address, capped at 2048 (the retail max).
   *
   * review-opus correction: an earlier version of this comment claimed the
   * boundary scan "reproduces the Coll-Meta figure EXACTLY on all 61 rows
   * (0 mismatches)". That claim was FALSE -- independently re-measured by
   * running the SAME scan against every SAME-bank row (where the Coll-Meta
   * subtraction is the ground truth) and comparing: 24/28 mismatches on
   * Gold, 27/32 on Crystal. The scan is only ever REACHED by this `else`
   * branch on the 6 rows where Meta and Coll do NOT share a bank (1 Gold,
   * 5 Crystal) -- it is never applied to a same-bank row in shipped code,
   * so this mismatch count does not affect production behaviour, but the
   * comment's own accuracy claim was wrong and is corrected here. On the 6
   * rows it IS reached for, the scan is CONSERVATIVE, not exact: it lands
   * each on a valid retail size (1024 or 2048, never a third, implausible
   * value, never a crash), but is not independently verified byte-exact
   * there -- no ground truth exists for a cross-bank row's true length.
   * Never trusts data outside the located table. */
  uint32_t meta_len = 0;
  if (meta_bank == coll_bank && coll_off > meta_off) {
    meta_len = coll_off - meta_off;
  } else {
    uint32_t best = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < g->n_tilesets; i++) {
      if (i == tileset_id) continue;
      uint8_t orow[15];
      if (!rdg(g, g->tilesets_off + i * 15u, orow, sizeof orow)) return false;
      if (orow[3] != meta_bank) continue;
      uint16_t oaddr = rd16(orow + 4);
      if (oaddr > meta_a && (uint32_t)(oaddr - meta_a) < best) best = (uint32_t)(oaddr - meta_a);
    }
    meta_len = (best <= 2048u) ? best : 2048u;
  }
  if (meta_len == 0 || meta_len > 2048u) return false;
  if (meta_off >= g->size || meta_len > g->size - meta_off) return false;

  out->gfx_off = gfx_off;
  out->meta_off = meta_off;
  out->coll_off = coll_off;
  out->meta_len = meta_len;
  /* pal_off is resolved by the caller's own bank (discovered separately by
   * the colour anchor in step 7) -- store the raw address's file offset
   * assuming home bank as a harmless default; the colour path never trusts
   * this field without its own anchor-derived bank. */
  out->pal_off = pal_a;
  return true;
}

/* ------------------------------------------------------------ colour ---- */

/* PalMap consumer: 21 ?? ?? 86 6F FA ?? ?? CE 00 67 7E E6 0F -- expect
 * EXACTLY 2 hits (two genuine call sites), both resolving to the same bank
 * (design §7.7). */
static int cb_palmap(const uint8_t* w) {
  return w[0]==0x21 && w[3]==0x86 && w[4]==0x6F && w[5]==0xFA && w[8]==0xCE &&
         w[9]==0x00 && w[10]==0x67 && w[11]==0x7E && w[12]==0xE6 && w[13]==0x0F;
}
#define CB_PALMAP_LOOK 14

/* Environment/palette idiom 1 (NOT unique alone -- 59/90 hits): 21 ?? ?? 19
 * 19 2A 66 6F. */
static int cb_env1(const uint8_t* w) {
  return w[0]==0x21 && w[3]==0x19 && w[4]==0x19 && w[5]==0x2A && w[6]==0x66 && w[7]==0x6F;
}
#define CB_ENV1_LOOK 8

/* Idiom 2 (NOT unique alone -- 10/9 hits): 29 29 29 11 ?? ?? 19. */
static int cb_env2(const uint8_t* w) {
  return w[0]==0x29 && w[1]==0x29 && w[2]==0x29 && w[3]==0x11 && w[6]==0x19;
}
#define CB_ENV2_LOOK 7

static bool fail_closed_colour(RomGbMap2Colour* c) {
  memset(c, 0, sizeof *c);
  return false;
}

const GbShapeRule rgm2c_rules[RGM2C_JOBS] = {   /* each gate is bytes its matcher demands */
  { cb_palmap, CB_PALMAP_LOOK, 0, 0x21, 0x21, { { 3, 0x86, 0x86 }, { 4, 0x6F, 0x6F } }, 0 },
  { cb_env1,   CB_ENV1_LOOK,   0, 0x21, 0x21, { { 3, 0x19, 0x19 }, { 4, 0x19, 0x19 } }, 0 },
  { cb_env2,   CB_ENV2_LOOK,   0, 0x29, 0x29, { { 1, 0x29, 0x29 }, { 2, 0x29, 0x29 } }, 0 },
};

void rgm2c_jobs(GbShapeJob* jobs, Rgm2cHits* h) {
  jobs[0] = (GbShapeJob){ &rgm2c_rules[0], h->palmap, 4, 0 };
  jobs[1] = (GbShapeJob){ &rgm2c_rules[1], h->env1, 128, 0 };
  jobs[2] = (GbShapeJob){ &rgm2c_rules[2], h->env2, 32, 0 };
}

bool rgm2c_decide(RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size, const GbShapeJob* jobs) {
  memset(c, 0, sizeof *c);
  Scan s = { read, ctx, size };

  /* PalMap consumer: exactly 2 hits, both the SAME bank. */
  const uint32_t* hp = jobs[0].off;
  if (jobs[0].n != 2) return fail_closed_colour(c);
  uint32_t bank0 = hp[0] / GB_BANK, bank1 = hp[1] / GB_BANK;
  if (bank0 != bank1) return fail_closed_colour(c);

  /* Env/palette idiom: proximity-gated pair, exactly 1 combined hit. */
  const uint32_t* h1 = jobs[1].off;
  const uint32_t n1 = jobs[1].n;
  const uint32_t* h2 = jobs[2].off;
  const uint32_t n2 = jobs[2].n;
  if (n1 == 0 || n1 > 128 || n2 == 0 || n2 > 32) return fail_closed_colour(c);

  uint32_t combined_a = 0, combined_b = 0, n_combined = 0;
  for (uint32_t i = 0; i < n1; i++) {
    for (uint32_t j = 0; j < n2; j++) {
      if (h2[j] >= h1[i] && h2[j] - h1[i] <= 60u) {
        combined_a = h1[i]; combined_b = h2[j]; n_combined++;
      }
    }
  }
  if (n_combined != 1) return fail_closed_colour(c);

  uint8_t wa[CB_ENV1_LOOK];
  if (!rd(&s, combined_a, wa, sizeof wa)) return fail_closed_colour(c);
  uint8_t wb[CB_ENV2_LOOK];
  if (!rd(&s, combined_b, wb, sizeof wb)) return fail_closed_colour(c);

  uint16_t env_addr = rd16(wa + 1);
  uint16_t bgp_addr = rd16(wb + 4);
  uint32_t routine_bank = combined_a / GB_BANK;
  uint32_t env_off = fileoff(routine_bank, env_addr);
  uint32_t bgp_off = fileoff(routine_bank, bgp_addr);
  if (env_off >= size || bgp_off >= size) return fail_closed_colour(c);

  /* RoofPals: the SECOND occurrence of the cb_env2 idiom within the same
   * routine's own window (~60-70 bytes further, design §7.7) -- no
   * separate search. */
  uint8_t win[128];
  uint32_t wlen = 128;
  if (combined_b + wlen > size) wlen = size - combined_b;
  if (wlen < CB_ENV2_LOOK + 8u || !rd(&s, combined_b, win, wlen)) return fail_closed_colour(c);
  uint32_t roof_off = 0; int have_roof = 0;
  for (uint32_t off = 1; off + CB_ENV2_LOOK <= wlen; off++) {
    if (cb_env2(win + off)) {
      uint16_t roof_addr = rd16(win + off + 4);
      roof_off = fileoff(routine_bank, roof_addr);
      have_roof = roof_off < size;
      break;
    }
  }
  if (!have_roof) return fail_closed_colour(c);

  c->env_ptrs_off = env_off;
  c->bg_pal_off = bgp_off;
  c->roof_pals_off = roof_off;
  c->palmap_bank = (uint8_t)bank0;
  c->ok = 1;
  return true;
}

bool rgm2_colour_open(RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                       uint8_t* scratch, uint32_t scratch_len) {
  memset(c, 0, sizeof *c);
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;

  Rgm2cHits h;
  GbShapeJob jobs[RGM2C_JOBS];
  rgm2c_jobs(jobs, &h);
  GbReadGuard q = { read, ctx, 0 };
  if (!gb_shapescan(gb_readguard_read, &q, size, scratch, scratch_len, jobs, RGM2C_JOBS)) return false;
  const bool ok = rgm2c_decide(c, gb_readguard_read, &q, size, jobs);
  if (q.failed) return fail_closed_colour(c);
  return ok;
}

bool rgm2_colour_nibble(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                         uint32_t pal_off, uint8_t raw_tile_id, uint8_t* out_nibble) {
  *out_nibble = 0;
  if (!c->ok || !read) return false;
  /* pal_off is the tileset row's own RAW GB address (GbMap2Tileset.pal_off,
   * a bare dw with no bank byte -- design §7.2); dereferenced in c's own
   * palmap_bank, the SAME "bank discovered from the anchor, never
   * hard-coded" rule every other table in this file follows. */
  uint16_t raw_addr = (uint16_t)(pal_off + (uint32_t)(raw_tile_id >> 1));
  uint32_t byte_off = fileoff(c->palmap_bank, raw_addr);
  if (byte_off >= size) return false;
  uint8_t b;
  if (!read(ctx, byte_off, &b, 1)) return false;
  *out_nibble = (raw_tile_id & 1u) ? (uint8_t)((b >> 4) & 0x0Fu) : (uint8_t)(b & 0x0Fu);
  return true;
}

bool rgm2_colour_palmap(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                         uint32_t pal_off, uint8_t out128[128]) {
  memset(out128, 0, 128);
  if (!c->ok || !read) return false;
  uint32_t byte_off = fileoff(c->palmap_bank, (uint16_t)pal_off);
  if (byte_off >= size || size - byte_off < 128u) return false;
  return read(ctx, byte_off, out128, 128) ? true : false;
}

bool rgm2_colour_palette(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                          uint8_t environment, uint8_t palette_index,
                          uint16_t out4[4], uint8_t* out_bg_idx) {
  if (out_bg_idx) *out_bg_idx = 0;
  out4[0] = out4[1] = out4[2] = out4[3] = 0;
  if (!c->ok || !read) return false;

  uint32_t sub_ptr_off = c->env_ptrs_off + 2u * (uint32_t)(environment & 0x07u);
  uint8_t p2[2];
  if (sub_ptr_off >= size || size - sub_ptr_off < 2u || !read(ctx, sub_ptr_off, p2, 2)) return false;
  uint16_t subtable = rd16(p2);
  /* subtable is a raw address in the SAME bank family as env_ptrs_off's own
   * routine -- resolved via the SAME fileoff() rule (home bank if <0x4000,
   * else the routine's own bank, which env_ptrs_off/bg_pal_off already
   * baked into their own file offsets, so we reuse their bank here too). */
  uint32_t routine_bank = c->env_ptrs_off / GB_BANK;
  uint32_t row_off = fileoff(routine_bank, (uint16_t)(subtable + 8u * 1u));  /* DAY = row 1 */
  if (row_off >= size) return false;
  uint8_t bg_idx;
  uint32_t idx_off = row_off + (uint32_t)(palette_index & 0x07u);
  if (idx_off >= size || !read(ctx, idx_off, &bg_idx, 1)) return false;

  uint32_t pal_addr_off = c->bg_pal_off + 8u * (uint32_t)bg_idx;
  uint8_t pal8[8];
  if (pal_addr_off >= size || size - pal_addr_off < 8u || !read(ctx, pal_addr_off, pal8, 8)) return false;
  for (int i = 0; i < 4; i++) out4[i] = rd16(pal8 + i * 2);
  if (out_bg_idx) *out_bg_idx = bg_idx;
  return true;
}

bool rgm2_colour_roof(const RomGbMap2Colour* c, GbReadFn read, void* ctx, uint32_t size,
                       uint8_t environment, uint8_t group, uint16_t out_day[2]) {
  out_day[0] = 0; out_day[1] = 0;
  if (!c->ok || !read) return false;
  if (!(environment == 1u || environment == 2u)) return false;   /* TOWN(1)/ROUTE(2) only */

  uint32_t entry_off = c->roof_pals_off + 8u * (uint32_t)group;   /* 1-based, NO decrement */
  uint8_t e8[8];
  if (entry_off >= size || size - entry_off < 8u || !read(ctx, entry_off, e8, 8)) return false;
  /* LoadMapPals (engine/gfx/color.asm) copies TWO RGB15 words (`ld bc, 4`)
   * unconditionally into palette slot PAL_BG_ROOF's own colours 1 and 2 --
   * word0 (morn) -> colour 1, word1 (day) -> colour 2. Dropping word0 was
   * review-opus D2's own catch: the first colour is NOT the same as the
   * second, and both are real, both get written. */
  out_day[0] = rd16(e8 + 0);
  out_day[1] = rd16(e8 + 2);
  return true;
}

/* P472-T1 (F12). The player stands on the block*2 coordinate, i.e. the NW tile of the
 * block, so collision byte 0 of the block's 4 decides. Only the floor and grass families
 * count as walkable (COLL_FLOOR $00 and its unused alias $10, COLL_LONG_GRASS $14 and
 * $1c, COLL_TALL_GRASS $18); water, wall, warp/door, ledge, counter, hop, ice, the
 * garbage $01.. and everything else are "not walkable" (a warning, not a refusal). */
bool rgm2_block_walkable(const RomGbMap2* g, const GbMap2Tileset* ts, uint8_t block_id,
                          bool* out) {
  if (!out) return false;
  *out = false;
  if (!g || !ts || !g->ok) return false;
  if ((uint32_t)block_id * 16u >= ts->meta_len) return false;   /* not a block of this set */
  uint8_t nw;
  if (!rdg(g, ts->coll_off + (uint32_t)block_id * 4u, &nw, 1)) return false;
  *out = (nw == 0x00 || nw == 0x10 || nw == 0x14 || nw == 0x18 || nw == 0x1c);
  return true;
}

/* ---- P472-X2: events block ------------------------------------------ */
bool rgm2_events(const RomGbMap2* g, uint8_t group, uint8_t number, GbMap2Events* out) {
  GbMap2Map mp;
  uint8_t ptr2[2], rec[9], attr[12];
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!rgm2_map(g, group, number, &mp)) return false;   /* validates group/number/attributes */
  if (!rdg(g, g->groups_off + (uint32_t)(group - 1) * 2u, ptr2, 2)) return false;
  uint32_t map_off = fileoff(g->groups_bank, rd16(ptr2)) + (uint32_t)(number - 1) * 9u;
  if (!rdg(g, map_off, rec, sizeof rec)) return false;
  if (!rdg(g, fileoff(rec[0], rd16(rec + 3)), attr, sizeof attr)) return false;
  uint16_t ep = rd16(attr + 9);
  if (ep < GB_WIN_LO) return false;
  uint32_t p = fileoff(attr[6], ep);   /* the events live in the script bank */
  out->events_off = p;
  p += 2u;
  uint8_t n;
  if (!rdg(g, p++, &n, 1)) return false;
  out->n_warps = n; out->warps_off = p; p += (uint32_t)n * ROM_GBMAP2_WARP_LEN;
  if (!rdg(g, p++, &n, 1)) return false;
  out->n_coords = n; out->coords_off = p; p += (uint32_t)n * ROM_GBMAP2_COORD_LEN;
  if (!rdg(g, p++, &n, 1)) return false;
  out->n_bgs = n; out->bgs_off = p; p += (uint32_t)n * ROM_GBMAP2_BG_LEN;
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP2_MAX_OBJECTS) { memset(out, 0, sizeof *out); return false; }
  out->n_objs = n; out->objs_off = p;
  uint32_t end = p + (uint32_t)n * ROM_GBMAP2_OBJ_LEN;
  if (end > g->size || p >= g->size) { memset(out, 0, sizeof *out); return false; }
  out->obj_ptr = (uint16_t)(GB_WIN_LO + (p % GB_BANK));
  out->obj_bank = (uint8_t)(p / GB_BANK);
  return true;
}

bool rgm2_object_event(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t out13[ROM_GBMAP2_OBJ_LEN]) {
  if (!ev || !out13 || i >= ev->n_objs) return false;
  return rdg(g, ev->objs_off + (uint32_t)i * ROM_GBMAP2_OBJ_LEN, out13, ROM_GBMAP2_OBJ_LEN);
}

bool rgm2_bg_event(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t out5[ROM_GBMAP2_BG_LEN]) {
  if (!ev || !out5 || i >= ev->n_bgs) return false;
  return rdg(g, ev->bgs_off + (uint32_t)i * ROM_GBMAP2_BG_LEN, out5, ROM_GBMAP2_BG_LEN);
}

/* ---- P472-M1 part B: the save-flag readers ---------------------------------- */
bool rgm2_object_flag(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint16_t* flag, uint8_t* type) {
  uint8_t o[ROM_GBMAP2_OBJ_LEN];
  if (flag) *flag = 0;
  if (type) *type = 0;
  if (!g || !flag || !type || !rgm2_object_event(g, ev, i, o)) return false;
  *flag = rd16(o + 11);
  *type = (uint8_t)(o[7] & 0x0Fu);
  return true;
}

bool rgm2_itemball(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t* item, uint16_t* flag) {
  uint8_t o[ROM_GBMAP2_OBJ_LEN], it;
  if (item) *item = 0;
  if (flag) *flag = 0;
  if (!g || !ev || !item || !flag || !rgm2_object_event(g, ev, i, o)) return false;
  if ((o[7] & 0x0Fu) != ROM_GBMAP2_TYPE_BALL) return false;
  uint16_t f = rd16(o + 11);
  if (f == ROM_GBMAP2_NOFLAG) return false;                 /* nothing hides it */
  if (!rdg(g, fileoff(ev->obj_bank, rd16(o + 9)), &it, 1)) return false;
  *item = it; *flag = f;
  return true;
}

bool rgm2_trainer(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint16_t* flag, uint8_t* tgroup, uint8_t* tid) {
  uint8_t o[ROM_GBMAP2_OBJ_LEN], h[4];
  if (flag) *flag = 0;
  if (tgroup) *tgroup = 0;
  if (tid) *tid = 0;
  if (!g || !ev || !flag || !tgroup || !tid || !rgm2_object_event(g, ev, i, o)) return false;
  if ((o[7] & 0x0Fu) != ROM_GBMAP2_TYPE_TRAINER) return false;
  /* A trainer-typed object whose script is a home-bank routine (the Burned Tower rival's generic ObjectEvent) has no
   * trainer header: refused, so the caller can treat it as a person. */
  if (rd16(o + 9) < GB_WIN_LO) return false;
  if (!rdg(g, fileoff(ev->obj_bank, rd16(o + 9)), h, sizeof h)) return false;
  uint16_t f = rd16(h);
  if (f == ROM_GBMAP2_NOFLAG) return false;
  *flag = f; *tgroup = h[2]; *tid = h[3];
  return true;
}

bool rgm2_trainer_flag(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint16_t* flag) {
  uint8_t tg, ti;
  return rgm2_trainer(g, ev, i, flag, &tg, &ti);
}

bool rgm2_hidden_item(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, uint8_t* item, uint16_t* flag) {
  uint8_t b[ROM_GBMAP2_BG_LEN], d[3];
  if (item) *item = 0;
  if (flag) *flag = 0;
  if (!g || !ev || !item || !flag || !rgm2_bg_event(g, ev, i, b)) return false;
  if (b[2] != ROM_GBMAP2_BG_ITEM) return false;
  if (!rdg(g, fileoff(ev->obj_bank, rd16(b + 3)), d, sizeof d)) return false;
  *flag = rd16(d); *item = d[2];
  return true;
}

/* ---- P472-FX3B: the two readers --------------------------------------------- */
#define SCENE_ROWS_MAX 512u   /* the retail table has ~80 rows; a hard cap so the walk always ends */

bool rgm2_scene_ptr(const RomGbMap2* g, uint8_t group, uint8_t number, uint8_t out[2]) {
  if (!out) return false;
  out[0] = 0; out[1] = 0;
  if (!g || !g->ok || g->scenes_off == 0) return false;
  for (uint32_t i = 0; i < SCENE_ROWS_MAX; i++) {
    uint8_t row[4];
    if (!rdg(g, g->scenes_off + i * 4u, row, 4)) return false;
    if (row[0] == 0xFFu) return true;                 /* terminator: not in the table -> 0000 */
    if (row[0] == group && row[1] == number) { out[0] = row[2]; out[1] = row[3]; return true; }
  }
  out[0] = 0; out[1] = 0;
  return false;                                       /* no terminator inside the cap: refuse */
}

bool rgm2_sprite_move(const RomGbMap2* g, uint8_t mv, uint8_t out5[ROM_GBMAP2_SPRMOVE_LEN]) {
  if (!out5) return false;
  memset(out5, 0, ROM_GBMAP2_SPRMOVE_LEN);
  if (!g || !g->ok || g->sprmove_off == 0 || g->n_sprmove == 0) return false;
  if (mv >= g->n_sprmove) mv = 0;
  return rdg(g, g->sprmove_off + (uint32_t)mv * 6u + 1u, out5, ROM_GBMAP2_SPRMOVE_LEN) != 0;
}

/* ---- B509-L2: engine flags and the daily gate ------------------------------------------------------------------ */
#define ENG_LOOK 11u        /* the longer anchor */
#define ENG_ROWS_MAX 512u   /* a hard cap on the table walk */

static int is_wram(uint16_t a) { return a >= 0xC000u && a < 0xE000u; }

bool rgm2_engine_open(const RomGbMap2* g, uint8_t* scratch, uint32_t scratch_len, GbEngineFlags* e) {
  if (e) memset(e, 0, sizeof *e);
  if (!g || !g->ok || !e || !scratch || scratch_len < ROM_GBMAP2_SCRATCH_MIN) return false;
  uint32_t nreset = 0, ntab = 0, off_reset = 0, off_tab = 0;
  uint32_t step = scratch_len - ENG_LOOK + 1u;
  for (uint32_t base = 0; base + 6u <= g->size; base += step) {
    uint32_t take = g->size - base; if (take > scratch_len) take = scratch_len;
    if (!rdg(g, base, scratch, take)) return false;
    for (uint32_t i = 0; i + 6u <= take && i < step; i++) {
      const uint8_t* w = scratch + i;
      if (w[0] == 0xD0 && w[1] == 0xAF && w[2] == 0x21 && w[5] == 0x22) { if (nreset++ == 0) off_reset = base + i; }
      if (i + ENG_LOOK <= take && w[0] == 0x21 && w[3] == 0x19 && w[4] == 0x19 && w[5] == 0x19 && w[6] == 0x5E && w[7] == 0x23 &&
          w[8] == 0x56 && w[9] == 0x23 && w[10] == 0x4E) { if (ntab++ == 0) off_tab = base + i; }
    }
  }
  if (nreset != 1 || ntab != 1) return false;
  uint8_t a[6];
  if (!rdg(g, off_reset, a, sizeof a)) return false;
  uint16_t daily = rd16(a + 3);
  if (!is_wram(daily)) return false;
  if (!rdg(g, off_tab, a, 3)) return false;
  uint16_t taddr = rd16(a + 1);
  uint32_t tab = (taddr < GB_WIN_LO) ? taddr : (off_tab / GB_BANK) * GB_BANK + (uint32_t)(taddr - GB_WIN_LO);
  /* rows that look like engine flags: a WRAM address and a one-bit mask */
  uint32_t n = 0;
  int daily_run = -1;
  for (; n < ENG_ROWS_MAX; n++) {
    uint8_t r[3];
    if (!rdg(g, tab + n * 3u, r, 3)) break;
    uint16_t ra = rd16(r);
    if (!is_wram(ra) || r[2] == 0 || (r[2] & (r[2] - 1u)) != 0) break;
    if (daily_run < 0 && ra == daily && r[2] == 1u) daily_run = (int)n;
  }
  if (daily_run < 0 || n < (uint32_t)daily_run + 8u) return false;
  for (int k = 0; k < 8; k++) {                 /* wDailyFlags1's own eight rows, masks 01..80 in order */
    uint8_t r[3];
    if (!rdg(g, tab + (uint32_t)(daily_run + k) * 3u, r, 3) || rd16(r) != daily || r[2] != (uint8_t)(1u << k)) return false;
  }
  e->tab_off = tab; e->daily_addr = daily; e->n_rows = (uint16_t)n; e->ok = 1;
  return true;
}

int rgm2_engine_daily_bit(const RomGbMap2* g, const GbEngineFlags* e, uint16_t index) {
  uint8_t r[3];
  if (!g || !e || !e->ok || index >= e->n_rows || !rdg(g, e->tab_off + (uint32_t)index * 3u, r, 3)) return -1;
  uint16_t ra = rd16(r);
  if (ra != e->daily_addr && ra != (uint16_t)(e->daily_addr + 1u)) return -1;
  int b = 0;
  while (b < 8 && r[2] != (uint8_t)(1u << b)) b++;
  if (b == 8) return -1;
  return (int)(ra - e->daily_addr) * 8 + b;
}

bool rgm2_daily_gate(const RomGbMap2* g, const GbEngineFlags* e, const GbMap2Events* ev, uint8_t i, bool crystal, uint8_t* bit) {
  uint8_t o[ROM_GBMAP2_OBJ_LEN], w[24];
  if (bit) *bit = 0;
  if (!g || !e || !e->ok || !ev || !bit || !rgm2_object_event(g, ev, i, o)) return false;
  if ((o[7] & 0x0Fu) != 0u) return false;                                   /* a plain script object */
  uint16_t sp = rd16(o + 9);
  if (sp < GB_WIN_LO) return false;                                         /* a home-bank routine: no walk */
  uint32_t at = fileoff(ev->obj_bank, sp);
  uint32_t take = sizeof w;
  if (at >= g->size) return false;
  if (take > g->size - at) take = g->size - at;
  if (!rdg(g, at, w, take)) return false;
  const uint8_t face = crystal ? 0x6Bu : 0x6Au;
  uint32_t p = 0;
  while (p < take) {
    uint8_t op = w[p];
    if (op == face || op == 0x47u || op == 0x49u) { p += 1u; continue; }   /* faceplayer, opentext, closetext */
    if (op == 0x4Cu) { p += 3u; continue; }                                 /* writetext <ptr> */
    if (op == 0x34u && p + 4u <= take && (w[p + 3u] == 0x09u || w[p + 3u] == 0x08u)) {
      int b = rgm2_engine_daily_bit(g, e, rd16(w + p + 1u));
      if (b < 0) return false;
      *bit = (uint8_t)b;
      return true;
    }
    return false;                                                           /* any other first command: not a daily gate */
  }
  return false;
}

/* B514-F: is object `i` a fruit tree? A plain script object (type 0) whose script is one `fruittree N` command (0x9A Gold/Silver, 0x9B
 * Crystal; N = 1..30). *n = N on true, 0 otherwise. Same read pattern as rgm2_daily_gate: no walk, a home-bank routine is refused. */
bool rgm2_fruit_tree(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, uint8_t* n) {
  uint8_t o[ROM_GBMAP2_OBJ_LEN], w[2];
  if (n) *n = 0;
  if (!g || !ev || !n || !rgm2_object_event(g, ev, i, o)) return false;
  if ((o[7] & 0x0Fu) != 0u) return false;
  uint16_t sp = rd16(o + 9);
  if (sp < GB_WIN_LO) return false;
  uint32_t at = fileoff(ev->obj_bank, sp);
  if (at >= g->size || g->size - at < sizeof w || !rdg(g, at, w, sizeof w)) return false;
  if (w[0] != (crystal ? 0x9Bu : 0x9Au) || w[1] < 1u || w[1] > RGM2_FRUIT_TREES) return false;
  *n = w[1];
  return true;
}

/* ---- B509-L5: the one-time gift walk (checkevent F -> give -> setevent F) ------------------------------------------ */
/* Per-opcode byte: high nibble = class (GW_*), low nibble = argument bytes; 0xFF = not a command of this game. Measured from the two
 * games' script-command lists (opcode numbers and argument sizes only, no code): Gold/Silver have no farjumptext, so every opcode
 * from 0x52 up differs from Crystal's. givepoke's size here is its fixed part; the walk adds 4 for the trainer-data form. */
enum { GW_NEUT = 0, GW_TAINT = 1, GW_END = 2, GW_GIVE_ITEM = 3, GW_GIVE_MON = 4, GW_GIVE_EGG = 5, GW_CHKEV = 6, GW_SETEV = 7,
       GW_IFTRUE = 8, GW_IFFALSE = 9, GW_SJUMP = 10, GW_GIVE_UNRES = 11, GW_GIVEPOKE = 12, GW_ENDU = 13,
       GW_LOADTR = 14, GW_BATTLE = 15 };   /* B533-B: loadtrainer / startbattle (gift mode reads both as TAINT, as before) */
static const uint8_t k_gw_gs[162] = {
  0x12, 0x13, 0x12, 0xA2, 0xD3, 0xD2, 0x03, 0x03, 0x92, 0x82, 0x03, 0x03,
  0xD2, 0x02, 0x13, 0x12, 0x12, 0x02, 0x13, 0x00, 0x11, 0x01, 0x01, 0x01,
  0x00, 0x02, 0x12, 0x13, 0x01, 0x11, 0x12, 0x32, 0x12, 0x01, 0x11, 0x11,
  0x01, 0x12, 0x12, 0x02, 0x11, 0x11, 0x01, 0x01, 0x01, 0xC4, 0x52, 0x42,
  0x02, 0x62, 0x12, 0x72, 0x02, 0x12, 0x12, 0x00, 0x00, 0x02, 0x03, 0x02,
  0x04, 0x02, 0x01, 0x01, 0x02, 0x02, 0x01, 0x03, 0x03, 0x00, 0x00, 0x00,
  0x01, 0x00, 0x01, 0x03, 0x02, 0x02, 0x00, 0x02, 0x00, 0x22, 0x22, 0x00,
  0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x12, 0xE2, 0xF0, 0x00,
  0x01, 0x01, 0x01, 0x04, 0x00, 0x00, 0x00, 0x01, 0x03, 0x02, 0x00, 0x02,
  0x02, 0x11, 0x11, 0x02, 0x00, 0x03, 0x01, 0x01, 0x03, 0x02, 0x02, 0x01,
  0x03, 0x03, 0x00, 0x00, 0x02, 0x01, 0x02, 0x00, 0x03, 0x00, 0x00, 0x02,
  0x02, 0x00, 0x00, 0x00, 0x03, 0x01, 0x01, 0x01, 0x02, 0x00, 0xD2, 0x20,
  0x20, 0x21, 0x20, 0x13, 0x12, 0x11, 0x11, 0x02, 0x10, 0x01, 0x11, 0x02,
  0x00, 0x32, 0x12, 0x10, 0x10, 0x05,
};
static const uint8_t k_gw_cr[170] = {
  0x12, 0x13, 0x12, 0xA2, 0xD3, 0xD2, 0x03, 0x03, 0x92, 0x82, 0x03, 0x03,
  0xD2, 0x02, 0x13, 0x12, 0x12, 0x02, 0x13, 0x00, 0x11, 0x01, 0x01, 0x01,
  0x00, 0x02, 0x12, 0x13, 0x01, 0x11, 0x12, 0x32, 0x12, 0x01, 0x11, 0x11,
  0x01, 0x12, 0x12, 0x02, 0x11, 0x11, 0x01, 0x01, 0x01, 0xC4, 0x52, 0x42,
  0x02, 0x62, 0x12, 0x72, 0x02, 0x12, 0x12, 0x00, 0x00, 0x02, 0x03, 0x02,
  0x04, 0x02, 0x01, 0x01, 0x02, 0x02, 0x01, 0x03, 0x03, 0x00, 0x00, 0x00,
  0x01, 0x00, 0x01, 0x03, 0x02, 0x02, 0x00, 0x02, 0x00, 0x22, 0x23, 0x22,
  0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x12, 0xE2, 0xF0,
  0x00, 0x01, 0x01, 0x01, 0x04, 0x00, 0x00, 0x00, 0x01, 0x03, 0x02, 0x00,
  0x02, 0x02, 0x11, 0x11, 0x02, 0x00, 0x03, 0x01, 0x01, 0x03, 0x02, 0x02,
  0x01, 0x03, 0x03, 0x00, 0x00, 0x02, 0x01, 0x02, 0x00, 0x03, 0x00, 0x00,
  0x02, 0x02, 0x00, 0x00, 0x00, 0x03, 0x01, 0x01, 0x01, 0x02, 0x00, 0xD2,
  0x20, 0x20, 0x21, 0x20, 0x13, 0x12, 0x11, 0x11, 0x02, 0x10, 0x01, 0x11,
  0x02, 0x00, 0x32, 0xB2, 0x13, 0x10, 0x10, 0x05, 0x01, 0x02, 0x02, 0x03,
  0x01, 0x00,
};

#define GW_STEPS  72u   /* ops decoded across every path of one script: a hard cap so the walk always ends */
#define GW_TSTEPS 128u  /* B533-B: the trainer walk's cap (Whitney's and Lance's scripts run past 72) */
#define GW_PEND   4u    /* untaken branches held at once */
#define GW_NONE   0xFFFFu

/* B533-B: a trainer path's phase, in `tph`: how far loadtrainer -> startbattle -> setevent F has got; TPH_PRE = a setevent before loadtrainer. */
enum { TPH_LOAD = 1, TPH_BATTLE = 2, TPH_FLAG = 3, TPH_MASK = 3, TPH_PRE = 4 };

typedef struct {
  uint16_t pc, u0, u1;     /* script address; up to two flags known CLEAR on this path (a checkevent that fell on its "not yet" side) */
  uint16_t hit, lastf;     /* the clear flag a setevent set (trainer mode: the flag F set after the battle); the flag of the checkevent just before */
  uint8_t  gave, item;     /* RGM2_GIFT_* of the give op seen, its item (0 = none / unresolved) */
  uint8_t  dirty, last;    /* other state written or unknown; 1 = last op was a checkevent, 2 = a give (its iftrue/iffalse tests the result) */
  uint8_t  tg, ti, tph;    /* B533-B trainer mode: the loadtrainer group and id, the phase (TPH_*) */
} GwPath;

/* B533-B: what a trainer walk found, over every path. bad = the object is refused (a setevent before startbattle, a give between
 * startbattle and F, a second loadtrainer, two paths that disagree). */
typedef struct { uint16_t flag; uint8_t tg, ti, story, found, bad; } GwTr;

static void gw_clear_add(GwPath* p, uint16_t f) {
  if (p->u0 == f || p->u1 == f) return;
  if (p->u0 == GW_NONE) p->u0 = f; else p->u1 = f;
}

/* A finished path: a candidate gift iff it gave something and set a flag it had seen clear. The first candidate wins. */
static void gw_finish(const GwPath* p, GbGift* out) {
  if (out->kind || !p->gave || p->hit == GW_NONE) return;
  out->flag = p->hit; out->kind = p->gave; out->item = p->item; out->dirty = p->dirty;
}

/* B533-B: a finished trainer path is a candidate iff it reached its setevent F after the battle. Two candidates must agree on F and
 * the trainer; STORY is kept if any of them wrote more state after F. */
static void gw_tr_finish(const GwPath* p, GwTr* t) {
  if ((p->tph & TPH_MASK) != TPH_FLAG) return;
  if (!t->found) { t->found = 1; t->flag = p->hit; t->tg = p->tg; t->ti = p->ti; t->story = p->dirty ? 1u : 0u; return; }
  if (t->flag != p->hit || t->tg != p->tg || t->ti != p->ti) { t->bad = 1; return; }
  if (p->dirty) t->story = 1;
}

static bool gw_is_give(unsigned cls) {
  return cls == GW_GIVE_ITEM || cls == GW_GIVE_MON || cls == GW_GIVE_EGG || cls == GW_GIVE_UNRES || cls == GW_GIVEPOKE;
}

/* B533-B: the classes a trainer walk reads for itself; checkevent, the jumps and the branches stay the shared code. */
static bool gw_tr_class(unsigned cls) {
  return gw_is_give(cls) || cls == GW_TAINT || cls == GW_ENDU || cls == GW_LOADTR || cls == GW_BATTLE || cls == GW_SETEV;
}

/* B533-B: one op of a trainer walk (the classes whose meaning differs from the gift walk). */
static void gw_tr_op(GwPath* c, GwTr* t, unsigned cls, const uint8_t* b) {
  const unsigned ph = c->tph & TPH_MASK;
  switch (cls) {
    case GW_LOADTR:
      if (ph != 0u || (c->tph & TPH_PRE)) t->bad = 1;                       /* a second battle, or an event written before it */
      else { c->tg = b[1]; c->ti = b[2]; c->tph = (uint8_t)(c->tph | TPH_LOAD); }
      break;
    case GW_BATTLE:
      if (ph == TPH_LOAD) c->tph = (uint8_t)((c->tph & ~TPH_MASK) | TPH_BATTLE);
      else if (ph == TPH_FLAG) c->dirty = 1;
      break;
    case GW_SETEV:
      if (ph == TPH_BATTLE) { c->hit = rd16(b + 1); c->tph = (uint8_t)((c->tph & ~TPH_MASK) | TPH_FLAG); }
      else if (ph == TPH_FLAG) c->dirty = 1;                                /* another event after F: more than the beat flag */
      else if (ph == TPH_LOAD) t->bad = 1;                                  /* setevent between loadtrainer and startbattle */
      else c->tph = (uint8_t)(c->tph | TPH_PRE);
      break;
    case GW_GIVE_ITEM: case GW_GIVE_UNRES: case GW_GIVE_MON: case GW_GIVEPOKE: case GW_GIVE_EGG:
      if (ph == TPH_BATTLE) t->bad = 1;                                     /* a give before F: F would be the gift's flag */
      else if (ph == TPH_FLAG) c->dirty = 1;
      break;
    default:                                                                /* GW_TAINT, GW_ENDU */
      if (ph == TPH_FLAG) c->dirty = 1;
      break;
  }
}

/* The one path walker. Gift mode (t == NULL): the B509-L5 walk. Trainer mode (t != NULL, B533-B): loadtrainer -> startbattle -> F. */
static bool gw_walk(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, GbGift* out, GwTr* t) {
  uint8_t b[ROM_GBMAP2_OBJ_LEN];   /* the object record first, then one op window (9 B) of it */
  if (!g || !ev || !rgm2_object_event(g, ev, i, b)) return false;
  if ((b[7] & 0x0Fu) != 0u) return false;                                   /* a plain script object */
  const uint8_t* tab = crystal ? k_gw_cr : k_gw_gs;
  const unsigned ntab = crystal ? (unsigned)sizeof k_gw_cr : (unsigned)sizeof k_gw_gs;
  const unsigned cap = t ? GW_TSTEPS : GW_STEPS;
  GwPath st[GW_PEND], c;
  unsigned sp = 0, steps = 0;
  memset(&c, 0, sizeof c);
  c.pc = rd16(b + 9); memset(b, 0, sizeof b); c.u0 = c.u1 = c.hit = c.lastf = GW_NONE;
  for (;;) {
    bool done = false;
    if (steps++ >= cap) { c.dirty = 1; done = true; }
    else {
      uint32_t at = fileoff(ev->obj_bank, c.pc);
      unsigned take = 9u;
      if (at >= g->size) { c.dirty = 1; done = true; }
      else {
        if (take > g->size - at) take = g->size - at;
        if (!rdg(g, at, b, take)) { c.dirty = 1; done = true; }
      }
      uint8_t tb = (!done && b[0] < ntab) ? tab[b[0]] : 0xFFu;
      if (!done && tb == 0xFFu) { c.dirty = 1; done = true; }               /* an opcode the table does not know: stop and call it unclean */
      if (!done) {
        unsigned cls = tb >> 4, sz = tb & 7u;
        if (cls == GW_GIVEPOKE && b[4] != 0u) sz = 8u;                      /* the trainer-data form carries two more pointers */
        if (1u + sz > take) { c.dirty = 1; done = true; }
        else {
          const uint16_t arg = (sz >= 2u) ? rd16(b + 1) : 0u;
          uint8_t last = 0;
          bool jumped = false;
          if (t && gw_tr_class(cls)) {
            gw_tr_op(&c, t, cls, b);
            if (cls == GW_ENDU) { c.dirty = 1; done = true; }
            if (gw_is_give(cls)) last = 2;
            if (t->bad) return false;                                       /* a refusal ends the walk at once */
          } else switch (cls) {
            case GW_TAINT: case GW_LOADTR: case GW_BATTLE: c.dirty = 1; break;
            case GW_END: done = true; break;
            case GW_ENDU: c.dirty = 1; done = true; break;
            case GW_GIVE_ITEM: case GW_GIVE_UNRES: case GW_GIVE_MON: case GW_GIVEPOKE: case GW_GIVE_EGG: {
              uint8_t k = (cls == GW_GIVE_ITEM || cls == GW_GIVE_UNRES) ? RGM2_GIFT_ITEM : (cls == GW_GIVE_EGG ? RGM2_GIFT_EGG : RGM2_GIFT_MON);
              if (c.gave) c.dirty = 1; else { c.gave = k; c.item = (cls == GW_GIVE_ITEM) ? b[1] : 0u; }
              last = 2; break; }
            case GW_CHKEV: c.lastf = arg; last = 1; break;
            case GW_SETEV:
              if (arg == c.u0 || arg == c.u1) { if (c.hit == GW_NONE) c.hit = arg; }
              else c.dirty = 1;                                             /* some other flag: a story write */
              break;
            case GW_SJUMP: c.pc = arg; jumped = true; break;
            case GW_IFTRUE: case GW_IFFALSE:
              if (c.last == 2) {                                            /* after a give: only the success side continues */
                if (cls == GW_IFTRUE) { c.pc = arg; jumped = true; }
                break;
              }
              if (sp < GW_PEND) {                                           /* the other side waits on the stack */
                GwPath n = c;
                n.pc = arg; n.last = 0;
                if (c.last == 1) {
                  if (cls == GW_IFFALSE) gw_clear_add(&n, c.lastf); else gw_clear_add(&c, c.lastf);
                }
                st[sp++] = n;
              } else c.dirty = 1;
              break;
            default: break;
          }
          if (!done && !jumped) c.pc = (uint16_t)(c.pc + 1u + sz);
          c.last = last;
        }
      }
    }
    if (done) {
      if (t) gw_tr_finish(&c, t); else gw_finish(&c, out);
      if (sp == 0) break;
      c = st[--sp];
    }
  }
  return true;
}

bool rgm2_gift_walk(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, GbGift* out) {
  if (out) memset(out, 0, sizeof *out);
  if (!out) return false;
  return gw_walk(g, ev, i, crystal, out, 0) && out->kind != 0;
}

/* B533-B: object `i` is a script trainer (a gym leader, an Elite Four member, a rival): its script loads a trainer, starts the battle,
 * and the first setevent after the battle is the beat flag F. *flag = F, tg and ti = the loadtrainer pair, *story = 1 when the script
 * writes anything more after F (a flag, a give, a special, a scene). Refused: no such path; a setevent before startbattle; a give
 * between startbattle and F; a second loadtrainer; two paths that disagree on F or on the trainer; a flag outside the save. */
bool rgm2_script_trainer(const RomGbMap2* g, const GbMap2Events* ev, uint8_t i, bool crystal, uint16_t* flag, uint8_t* tg, uint8_t* ti, uint8_t* story) {
  GwTr t;
  memset(&t, 0, sizeof t);
  if (flag) *flag = 0;
  if (tg) *tg = 0;
  if (ti) *ti = 0;
  if (story) *story = 0;
  if (!flag || !tg || !ti || !story) return false;
  if (!gw_walk(g, ev, i, crystal, 0, &t) || t.bad || !t.found || t.flag == GW_NONE) return false;
  *flag = t.flag; *tg = t.tg; *ti = t.ti; *story = t.story;
  return true;
}

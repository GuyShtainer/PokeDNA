/* Gen-1 overworld map data, located BY SHAPE -- see rom_gbmap.h for the design
 * and the exact anchor bytes. Pure C: no tonc, no FatFs, no GBA headers. */
#include "rom_gbmap.h"

#include <string.h>

#define GB_BANK   0x4000u
#define GB_WIN_LO 0x4000u

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

static uint32_t fileoff(uint32_t bank, uint16_t addr) {
  if (addr < GB_WIN_LO) return addr;          /* home bank, bank byte ignored */
  return bank * GB_BANK + (uint32_t)(addr - GB_WIN_LO);
}

typedef struct {
  GbReadFn read;
  void*    ctx;
  uint32_t size;
  uint8_t* scratch;
  uint32_t scratch_len;
} Scan;

static int rd(const Scan* s, uint32_t off, void* dst, uint32_t len) {
  if (!s->read || len == 0) return 0;
  if (off >= s->size || len > s->size - off) return 0;
  return s->read(s->ctx, off, dst, len) ? 1 : 0;
}

static int rdg(const RomGbMap1* g, uint32_t off, void* dst, uint32_t len) {
  if (!g->read || len == 0) return 0;
  if (off >= g->size || len > g->size - off) return 0;
  return g->read(g->ctx, off, dst, len) ? 1 : 0;
}

/* --------------------------------------------------------------- scan -----
 * Same windowed-scratch full-ROM scan rom_gbui.c's scan_multi() uses, cut
 * down to the single-job case this module needs 3 separate times (each
 * table's own anchor is scanned independently -- Gen-1 ROMs are 1 MiB,
 * three passes at a few hundred KB/s of SD read is the same order of
 * magnitude rom_gbui.c's own font/textbox/cardframe scan already pays). */
typedef int (*ScanCb)(const uint8_t* w);

/* Returns the number of hits found (capped at `cap`), storing each hit's
 * FILE OFFSET in `out`. `look` is how many bytes of context `cb` needs
 * starting at each candidate position. */
static uint32_t scan_one(const Scan* s, ScanCb cb, uint32_t look,
                          uint32_t* out, uint32_t cap) {
  uint8_t* w = s->scratch;
  uint32_t wcap = s->scratch_len;
  uint32_t n = 0;
  if (!w || wcap < look + 16u || s->size < look) return 0;
  uint32_t step = wcap - look + 1u;
  for (uint32_t base = 0; base + look <= s->size; base += step) {
    uint32_t take = s->size - base; if (take > wcap) take = wcap;
    if (!rd(s, base, w, take)) return n;
    uint32_t lim = take - look;
    for (uint32_t i = 0; i <= lim; i++) {
      if (!cb(w + i)) continue;
      if (n < cap) out[n] = base + i;
      n++;
    }
  }
  return n;
}

/* ---- MapHeaderBanks: E5 C5 4F 06 00 3E bb CD ll hh 21 lo hi 09 ---------- */
static int cb_banks(const uint8_t* w) {
  return w[0]==0xE5 && w[1]==0xC5 && w[2]==0x4F && w[3]==0x06 && w[4]==0x00 &&
         w[5]==0x3E && w[7]==0xCD && w[10]==0x21 && w[13]==0x09;
}

/* ---- MapHeaderPointers: LoadMapHeader's BIT 7,B / RET NZ (CB 78 C0) ----- */
static int cb_hdr(const uint8_t* w) {
  return w[0]==0xCB && w[1]==0x78 && w[2]==0xC0;
}

/* Structural filter for a cb_ts() raw hit -- forward-declared so cb_ts()
 * itself can fold it in (m1 review D7): one-or-more ADD HL,DE (0x19) then
 * LD DE,imm16 (0x11 lo hi) whose operand looks like a WRAM address
 * (0xC000-0xDFFF, wTilesetBank) -- this is what collapses dozens of raw
 * `5F 21` hits down to exactly one real Tilesets reference (verified on
 * both Red and Yellow: 1 candidate survives in each, landing on the
 * decomp's own Tilesets symbol byte-for-byte). `w` has >= 12 bytes (the
 * scan's own `look`). */
static int ts_filter_ok(const uint8_t* w);

/* ---- Tilesets: LD E,A / LD HL,Tilesets (5F 21 lo hi), structurally
 * filtered in-callback (m1 review D7) so scan_one()'s own `cap` counts real
 * candidates, not raw 2-byte-prefix hits -- a raw scan finds dozens of `5F
 * 21` occurrences, so capping the raw hit array at a small `cap` used to
 * risk truncating before the one real candidate was even seen. ---------- */
static int cb_ts(const uint8_t* w) {
  return w[0]==0x5F && w[1]==0x21 && ts_filter_ok(w);
}

static int ts_filter_ok(const uint8_t* w) {
  uint32_t j = 4; int n19 = 0;
  while (j < 8 && w[j] == 0x19) { n19++; j++; }
  if (n19 < 1) return 0;
  if (w[j] != 0x11) return 0;
  uint16_t wram = rd16(w + j + 1);
  return wram >= 0xC000u && wram < 0xE000u;
}

/* Fail-closed contract (matches rom_gbui.h's own: "gen = 0, every offset 0,
 * ok = 0"): every `return false` path below goes through here so a caller
 * can never see a PARTIALLY-located `g` (e.g. banks_off set from an earlier
 * step that succeeded, before a later step failed) and mistake it for a
 * trustworthy result. `read`/`ctx`/`size` are the caller's own inputs, kept
 * as-is; everything DERIVED is zeroed. */
static bool fail_closed(RomGbMap1* g) {
  GbReadFn read = g->read; void* ctx = g->ctx; uint32_t size = g->size;
  memset(g, 0, sizeof *g);
  g->read = read; g->ctx = ctx; g->size = size;
  return false;
}

bool rgm1_open(RomGbMap1* g, GbReadFn read, void* ctx, uint32_t size,
               uint8_t* scratch, uint32_t scratch_len) {
  memset(g, 0, sizeof *g);
  g->read = read; g->ctx = ctx; g->size = size;
  if (!read || size == 0 || !scratch || scratch_len < ROM_GBMAP_SCRATCH_MIN) return false;

  Scan s = { read, ctx, size, scratch, scratch_len };

  /* MapHeaderBanks: exactly 1 hit required (fail closed / ambiguous fallback). */
  uint32_t bhit[2];
  uint32_t bn = scan_one(&s, cb_banks, 14, bhit, 2);
  if (bn != 1) return fail_closed(g);
  {
    uint8_t w[14];
    if (!rd(&s, bhit[0], w, sizeof w)) return fail_closed(g);
    uint8_t  bank = w[6];
    uint16_t addr = rd16(w + 11);
    g->banks_off = fileoff(bank, addr);
  }

  /* MapHeaderPointers: exactly 1 CB 78 C0 hit required; branch on the byte
   * right after it (Red: 0x21 direct; Yellow: 0xCD indirect via
   * GetMapHeaderPointer). */
  uint32_t hhit[2];
  uint32_t hn = scan_one(&s, cb_hdr, 3, hhit, 2);
  if (hn != 1) return fail_closed(g);
  {
    uint8_t w[6];
    if (!rd(&s, hhit[0], w, sizeof w)) return fail_closed(g);
    uint8_t nb = w[3];
    if (nb == 0x21) {
      uint16_t addr = rd16(w + 4);
      if (addr >= GB_WIN_LO) return fail_closed(g);   /* must be home bank */
      g->ptrs_off = addr;
      g->num_maps = 248;   /* Red/Blue-shape (direct): pokered's own NUM_MAPS (D8) */
    } else if (nb == 0xCD) {
      uint16_t target = rd16(w + 4);
      if (target >= GB_WIN_LO) return fail_closed(g); /* call target must be home bank */
      uint8_t fn[48];
      uint32_t fn_n = 48;
      if (target + fn_n > size) fn_n = size - target;
      if (fn_n < 8 || !rd(&s, target, fn, fn_n)) return fail_closed(g);
      int have_bank = 0; uint8_t bank = 0; uint32_t i;
      uint32_t addr_off = 0; int have_addr = 0;
      for (i = 0; i + 2 < fn_n; i++) {
        if (fn[i] == 0x3E && fn[i + 2] == 0xCD) { bank = fn[i + 1]; have_bank = 1; }
        if (have_bank && fn[i] == 0x21 && i + 2 < fn_n) { addr_off = i; have_addr = 1; break; }
      }
      if (!have_bank || !have_addr) return fail_closed(g);
      uint16_t addr = rd16(fn + addr_off + 1);
      g->ptrs_off = fileoff(bank, addr);
      g->num_maps = 249;   /* Yellow-shape (indirect): Yellow's own NUM_MAPS (D8) */
    } else {
      return fail_closed(g);
    }
  }

  /* Tilesets: the structural filter is now IN cb_ts() itself (m1 review D7),
   * so scan_one()'s own hit cap counts real (filtered) candidates instead of
   * raw `5F 21` prefix hits -- exactly 1 is required, same as the other two
   * tables' own anchors. */
  {
    uint32_t thit[2];
    uint32_t tn = scan_one(&s, cb_ts, 12, thit, 2);
    if (tn != 1) return fail_closed(g);
    uint8_t w[12];
    if (!rd(&s, thit[0], w, sizeof w)) return fail_closed(g);
    uint16_t addr = rd16(w + 2);
    uint32_t bank = thit[0] / GB_BANK;    /* same bank as this code, see header note */
    g->tilesets_off = fileoff(bank, addr);
  }

  /* Structural cross-check (design §6): map id 0 must parse to a plausible
   * header through BOTH located tables together, not just each anchor in
   * isolation. Every Gen-1 game defines map id 0. */
  GbMap1Header h0;
  g->ok = 1;   /* rgm1_header() below requires g->ok to run */
  if (!rgm1_header(g, 0, &h0)) return fail_closed(g);
  GbMap1Tileset ts0;
  if (!rgm1_tileset(g, h0.tileset_id, &ts0)) return fail_closed(g);

  return true;
}

bool rgm1_header(const RomGbMap1* g, uint8_t map_id, GbMap1Header* out) {
  memset(out, 0, sizeof *out);
  if (!g->ok) return false;
  if (map_id >= g->num_maps) return false;   /* past the real table (m1 review D8) --
                                               * reading beyond it hits unrelated bytes
                                               * that can coincidentally still look like
                                               * a plausible small header */

  uint8_t bank;
  if (!rdg(g, g->banks_off + map_id, &bank, 1)) return false;

  uint8_t ptr2[2];
  if (!rdg(g, g->ptrs_off + (uint32_t)map_id * 2u, ptr2, 2)) return false;
  uint16_t ptr = rd16(ptr2);
  uint32_t hdr_off = fileoff(bank, ptr);

  /* 10-byte partial header (corrected shape -- see rom_gbmap.h's top comment). */
  uint8_t h[10];
  if (!rdg(g, hdr_off, h, sizeof h)) return false;
  uint8_t tileset_id = h[0], height = h[1], width = h[2];
  uint8_t conn_mask = h[9];
  if (height == 0 || height > 128 || width == 0 || width > 128) return false;   /* Route 17/23 are 10x72 (m1 review D2) */

  uint8_t nconn = 0;
  for (int b = 0; b < 4; b++) if (conn_mask & (1u << b)) nconn++;
  if (nconn > ROM_GBMAP1_MAX_CONN) return false;   /* cannot happen (4 bits), belt */

  uint32_t p = hdr_off + 10u;
  for (uint8_t i = 0; i < nconn; i++) {
    uint8_t rec[11];
    if (!rdg(g, p, rec, sizeof rec)) return false;
    out->conn[i].map_id = rec[0];
    out->conn[i].width  = rec[6];
    out->conn[i].y      = rec[7];
    out->conn[i].x      = rec[8];
    p += 11u;
  }
  uint8_t obj2[2];
  if (!rdg(g, p, obj2, 2)) return false;

  uint16_t blocks_ptr = rd16(h + 3);
  uint32_t blocks_off = fileoff(bank, blocks_ptr);
  uint32_t blocks_need = (uint32_t)height * (uint32_t)width;
  if (blocks_off >= g->size || blocks_need > g->size - blocks_off) return false;

  out->map_id = map_id;
  out->bank = bank;
  out->hdr_off = hdr_off;
  out->tileset_id = tileset_id;
  out->height = height;
  out->width = width;
  out->blocks_off = blocks_off;
  out->conn_mask = conn_mask;
  out->nconn = nconn;
  out->obj_off = p;
  return true;
}

bool rgm1_tileset(const RomGbMap1* g, uint8_t tileset_id, GbMap1Tileset* out) {
  memset(out, 0, sizeof *out);
  if (!g->ok) return false;
  uint8_t row[12];
  uint32_t off = g->tilesets_off + (uint32_t)tileset_id * 12u;
  if (!rdg(g, off, row, sizeof row)) return false;
  uint8_t  gfx_bank = row[0];
  uint16_t block_ptr = rd16(row + 1);
  uint16_t gfx_ptr = rd16(row + 3);
  uint16_t coll_ptr = rd16(row + 5);   /* map-gen1 review D2: _Coll, same bank+
                                        * resolve as blockset/tile-gfx above */
  uint32_t block_off = fileoff(gfx_bank, block_ptr);
  uint32_t gfx_off = fileoff(gfx_bank, gfx_ptr);
  uint32_t coll_off = fileoff(gfx_bank, coll_ptr);
  if (block_off >= g->size || gfx_off >= g->size || coll_off >= g->size) return false;
  out->gfx_bank = gfx_bank;
  out->block_off = block_off;
  out->gfx_off = gfx_off;
  out->coll_off = coll_off;
  return true;
}

bool rgm1_block_walkable(const RomGbMap1* g, const GbMap1Tileset* ts, uint8_t block_id,
                          bool* out) {
  if (!out) return false;
  *out = false;
  if (!g->ok) return false;
  uint8_t blk[16];
  if (!rgm1_block(g, ts, block_id, blk)) return false;
  uint8_t rep = blk[4];   /* the block's own representative collision tile (D2) */

  uint8_t coll[256];
  uint32_t n = 0;
  for (; n < 256; n++) {
    uint8_t b;
    if (!rdg(g, ts->coll_off + n, &b, 1)) return false;
    if (b == 0xFF) break;
    coll[n] = b;
  }
  for (uint32_t i = 0; i < n; i++) {
    if (coll[i] == rep) { *out = true; return true; }
  }
  return true;   /* read fine, rep tile just is not in the passable list */
}

bool rgm1_block(const RomGbMap1* g, const GbMap1Tileset* ts, uint8_t block_id,
                uint8_t out16[16]) {
  if (!g->ok) return false;
  return rdg(g, ts->block_off + (uint32_t)block_id * 16u, out16, 16);
}

bool rgm1_tile2bpp(const RomGbMap1* g, const GbMap1Tileset* ts, uint8_t tile_id,
                    uint8_t out16[16]) {
  if (!g->ok) return false;
  return rdg(g, ts->gfx_off + (uint32_t)tile_id * 16u, out16, 16);
}

/* ======================================================================
 * P472-X2 readers. Every table is located by the SHAPE of the code that
 * consumes it (wildcarded opcode patterns, never an address), exactly one
 * hit required, same posture as rgm1_open().
 * ==================================================================== */
#define WC (-1)   /* wildcard byte in a pattern */

static int pat_at(const uint8_t* w, const int16_t* pat, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) if (pat[i] >= 0 && w[i] != (uint8_t)pat[i]) return 0;
  return 1;
}

/* MapSongBanks: LoadMapHeader's `ld hl,tbl / add hl,bc x2 / ld a,[hli] / ld [wMusic],a /
 * ld a,[hl] / ld [wBank],a / pop af`, window starts 7 B before the `ld hl`
 * (Red form: ld a,BANK / ldh / ld [rROMB],a; Yellow: ld a,BANK / call bankswitch). */
static const int16_t P_SONG[] = { 0x21, WC, WC, 0x09, 0x09, 0x2A, 0xEA, WC, WC, 0x7E, 0xEA, WC, WC, 0xF1 };
#define SONG_PRE 7u
static int cb_song(const uint8_t* w) {
  if (!pat_at(w + SONG_PRE, P_SONG, sizeof P_SONG / sizeof P_SONG[0])) return 0;
  return (w[0] == 0x3E && w[2] == 0xE0 && w[4] == 0xEA) || (w[2] == 0x3E && w[4] == 0xCD);
}

/* WildDataPointers + the loader's copy length. */
static const int16_t P_WILD[] = { 0x21, WC, WC, 0xFA, WC, WC, 0x4F, 0x06, 0x00, 0x09, 0x09, 0x2A, 0x66, 0x6F,
                                  0x2A, 0xEA, WC, WC, 0xA7, 0x28, 0x0F, 0xE5, 0x11, WC, WC, 0x01, WC, 0x00 };
static int cb_wild(const uint8_t* w) { return pat_at(w, P_WILD, sizeof P_WILD / sizeof P_WILD[0]); }

/* ToggleableObjectStates: InitializeToggleableObjectsFlags' first loop. */
static const int16_t P_TOGG[] = { 0x21, WC, WC, 0xAF, 0xEA, WC, WC, 0x2A, 0xFE, 0xFF, 0xC8, 0xE5, 0x23, 0x7E, 0xFE };
static int cb_togg(const uint8_t* w) { return pat_at(w, P_TOGG, sizeof P_TOGG / sizeof P_TOGG[0]); }

/* MapSpriteSets, Red form (InitOutsideMapSprites) and Yellow form (the
 * helper that InitOutsideMapSprites calls). */
static const int16_t P_SPR_R[] = { 0xFA, WC, WC, 0xFE, WC, 0xD0, 0x21, WC, WC, 0x85, 0x6F, 0x30, 0x01, 0x24, 0x7E, 0xFE, 0xF0 };
static int cb_spr_r(const uint8_t* w) { return pat_at(w, P_SPR_R, sizeof P_SPR_R / sizeof P_SPR_R[0]); }
static const int16_t P_SPR_Y[] = { 0x5F, 0x16, 0x00, 0x21, WC, WC, 0x19, 0x7E, 0xFE, 0xF0, 0xD8, 0xFE, 0xF8, 0x28, WC, 0x21 };
static int cb_spr_y(const uint8_t* w) { return pat_at(w, P_SPR_Y, sizeof P_SPR_Y / sizeof P_SPR_Y[0]); }
/* Yellow's outdoor-map count: `ld a,[wCurMap] / cp N / ret nc / call helper`. */
static const int16_t P_CNT_Y[] = { 0xFA, WC, WC, 0xFE, WC, 0xD0, 0xCD, WC, WC, 0x47 };
static int cb_cnt_y(const uint8_t* w) { return pat_at(w, P_CNT_Y, sizeof P_CNT_Y / sizeof P_CNT_Y[0]); }

/* SpriteSets (11 B per set), Red (shift/add multiply) and Yellow (AddNTimes). */
static const int16_t P_SET_R[] = { 0x3D, 0x47, 0xCB, 0x27, 0x4F, 0xCB, 0x27, 0xCB, 0x27, 0x81, 0x80, 0x11, WC, WC, 0x83, 0x5F, 0x30, 0x01 };
static int cb_set_r(const uint8_t* w) { return pat_at(w, P_SET_R, sizeof P_SET_R / sizeof P_SET_R[0]); }
static const int16_t P_SET_Y[] = { 0x3D, 0x4F, 0x06, 0x00, 0x3E, WC, 0x21, WC, WC, 0xCD, WC, WC, 0x11, WC, WC, 0x01, WC, 0x00, 0xCD };
static int cb_set_y(const uint8_t* w) { return pat_at(w, P_SET_Y, sizeof P_SET_Y / sizeof P_SET_Y[0]); }

/* SplitMapSpriteSets: GetSplitMapSpriteSetID, head + (2 multiply variants) + the
 * hand-coded-map tail whose immediates are the rule. */
static const int16_t P_SPL_H[] = { 0xFE, 0xF8, 0x28, WC, 0x21, WC, WC, 0xE6, 0x0F, 0x3D };
static const int16_t P_SPL_T[] = { 0x85, 0x6F, 0x30, 0x01, 0x24, 0x2A, 0xFE, WC, 0x2A, 0x47, 0x28, 0x05, 0xFA, WC, WC,
                                   0x18, 0x03, 0xFA, WC, WC, 0xB8, 0x38, 0x01, 0x23, 0x7E, 0xC9, 0x21, WC, WC, 0x7E,
                                   0xFE, WC, 0x3E, WC, 0xD8, 0x7E, 0xFE, WC, 0x3E, WC, 0xD0, 0x7E, 0xFE, WC, 0x06, WC,
                                   0x30, 0x02, 0x06, WC };
#define SPL_HEAD 10u
#define SPL_TAIL ((uint32_t)(sizeof P_SPL_T / sizeof P_SPL_T[0]))
#define SPL_LOOK (SPL_HEAD + 4u + SPL_TAIL)
/* Returns the offset of the tail within `w` (head + 4 or 2), or 0 when no match. */
static uint32_t spl_tail_at(const uint8_t* w) {
  if (!pat_at(w, P_SPL_H, SPL_HEAD)) return 0;
  uint32_t k = 0;
  if (w[10] == 0xCB && w[11] == 0x27 && w[12] == 0xCB && w[13] == 0x27) k = 14;
  else if (w[10] == 0x87 && w[11] == 0x87) k = 12;
  else return 0;
  return pat_at(w + k, P_SPL_T, SPL_TAIL) ? k : 0;
}
static int cb_split(const uint8_t* w) { return spl_tail_at(w) != 0; }

static bool rdx(const RomGbMap1X* x, uint32_t off, void* dst, uint32_t len) {
  if (!x->read || len == 0) return false;
  if (off >= x->size || len > x->size - off) return false;
  return x->read(x->ctx, off, dst, len) ? true : false;
}

/* P472-M2-A hidden objects. CheckForHiddenEvent's map-list lookup, Red form (A: a 0xFF-terminated map
 * list + one pointer per list position) and Yellow form (B: 3-byte map+pointer entries); and the two
 * HiddenItems/HiddenCoins routines' shared head (F: `ld hl,coords / call FindHiddenItemOrCoinsIndex /
 * ld [wHiddenItemOrCoinsIndex],a / ld hl,flags / ... ld c,a / ld b,2 / ld a,$10`). */
static const int16_t P_HEV_A[] = { 0x21, WC, WC, 0x2A, 0x47, 0xFE, 0xFF, 0x28, WC, 0xFA, WC, WC, 0xB8, 0x28, 0x04, 0x13, 0x13,
                                   0x18, WC, 0x21, WC, WC, 0x19, 0x2A, 0x66, 0x6F };
static const int16_t P_HEV_B[] = { 0x21, WC, WC, 0x11, 0x03, 0x00, 0xFA, WC, WC, 0xCD, WC, WC, 0x30, WC, 0x23, 0x2A, 0x66, 0x6F };
static const int16_t P_HID_F[] = { 0x21, WC, WC, 0xCD, WC, WC, 0xEA, WC, WC, 0x21, WC, 0xD6, 0xFA, WC, WC, 0x4F, 0x06, 0x02, 0x3E, 0x10 };
#define HEV_A_LEN ((uint32_t)(sizeof P_HEV_A / sizeof P_HEV_A[0]))
#define HEV_B_LEN ((uint32_t)(sizeof P_HEV_B / sizeof P_HEV_B[0]))
#define HID_F_LEN ((uint32_t)(sizeof P_HID_F / sizeof P_HID_F[0]))
#define HID_LOOK HEV_A_LEN   /* the longest of the three */
static int cb_hid(const uint8_t* w) {
  return pat_at(w, P_HEV_A, HEV_A_LEN) || pat_at(w, P_HEV_B, HEV_B_LEN) || pat_at(w, P_HID_F, HID_F_LEN);
}

enum { XK_SONG = 0, XK_WILD, XK_TOGG, XK_SET_R, XK_SET_Y, XK_SPLIT, XK_SPR_R, XK_SPR_Y, XK_CNT_Y, XK_HID };
/* Direct dispatch: no function pointers, so the stack proof sees plain calls. */
static int xmatch(uint32_t k, const uint8_t* w) {
  switch (k) {
    case XK_SONG: return cb_song(w);
    case XK_WILD: return cb_wild(w);
    case XK_TOGG: return cb_togg(w);
    case XK_SET_R: return cb_set_r(w);
    case XK_SET_Y: return cb_set_y(w);
    case XK_SPLIT: return cb_split(w);
    case XK_SPR_R: return cb_spr_r(w);
    case XK_SPR_Y: return cb_spr_y(w);
    case XK_CNT_Y: return cb_cnt_y(w);
    case XK_HID: return cb_hid(w);
    default: return 0;
  }
}

/* X2's own windowed scan (a separate symbol so rom_gbmap.c's original scan_one keeps
 * its constprop-only shape: stack_edges.txt qualifies it by that name). */
static uint32_t xscan(const Scan* s, uint32_t kind, uint32_t look,
                      uint32_t* out, uint32_t cap) {
  uint8_t* w = s->scratch;
  uint32_t wcap = s->scratch_len;
  uint32_t n = 0;
  if (!w || wcap < look + 16u || s->size < look) return 0;
  uint32_t step = wcap - look + 1u;
  for (uint32_t base = 0; base + look <= s->size; base += step) {
    uint32_t take = s->size - base; if (take > wcap) take = wcap;
    if (!rd(s, base, w, take)) return n;
    uint32_t lim = take - look;
    for (uint32_t i = 0; i <= lim; i++) {
      if (!xmatch(kind, w + i)) continue;
      out[n++] = base + i;
      if (n >= cap) return n;   /* stops at the cap: also keeps this body distinct from scan_one (no ICF merge) */
    }
  }
  return n;
}

/* One required hit; copies `look` bytes at it to w. */
static bool one_hit(const Scan* s, uint32_t kind, uint32_t look, uint8_t* w, uint32_t* hit) {
  uint32_t h[2];
  if (xscan(s, kind, look, h, 2) != 1) return false;
  if (!rd(s, h[0], w, look)) return false;
  *hit = h[0];
  return true;
}

static bool x_fail(RomGbMap1X* x) {
  GbReadFn read = x->read; void* ctx = x->ctx; uint32_t size = x->size;
  memset(x, 0, sizeof *x);
  x->read = read; x->ctx = ctx; x->size = size;
  return false;
}

static bool x_locate_sprites(RomGbMap1X* x, const Scan* s) {
  uint8_t w[SPL_LOOK]; uint32_t hit;
  /* sprite-set rows */
  if (one_hit(s, XK_SET_R, 18, w, &hit)) {
    x->spsets_off = fileoff(hit / GB_BANK, rd16(w + 12));
  } else if (one_hit(s, XK_SET_Y, 19, w, &hit)) {
    if (w[5] != ROM_GBMAP1_SPSET_LEN || w[16] != ROM_GBMAP1_SPSET_LEN) return false;
    x->spsets_off = fileoff(hit / GB_BANK, rd16(w + 7));
  } else return false;
  /* split table + the hand-coded map's rule */
  if (!one_hit(s, XK_SPLIT, SPL_LOOK, w, &hit)) return false;
  uint32_t k = spl_tail_at(w);
  if (k == 0) return false;
  x->split_off = fileoff(hit / GB_BANK, rd16(w + 5));
  x->split_route = w[1];
  x->east_west = w[k + 7];
  x->r20[0] = w[k + 31]; x->r20[1] = w[k + 33];
  x->r20[2] = w[k + 37]; x->r20[3] = w[k + 39];
  x->r20[4] = w[k + 43]; x->r20[5] = w[k + 45]; x->r20[6] = w[k + 49];
  /* MapSpriteSets + outdoor map count */
  if (one_hit(s, XK_SPR_R, 17, w, &hit)) {
    x->outdoor_maps = w[4];
    x->mapsprite_off = fileoff(hit / GB_BANK, rd16(w + 7));
    return true;
  }
  uint32_t yhit;
  uint8_t yw[16];
  if (!one_hit(s, XK_SPR_Y, 16, yw, &yhit)) return false;
  x->mapsprite_off = fileoff(yhit / GB_BANK, rd16(yw + 4));
  uint32_t ch[9];
  uint32_t cn = xscan(s, XK_CNT_Y, 10, ch, 9);
  if (cn == 0 || cn > 8) return false;
  for (uint32_t i = 0; i < cn; i++) {
    uint8_t cw[10];
    if (!rd(s, ch[i], cw, sizeof cw)) return false;
    if (fileoff(ch[i] / GB_BANK, rd16(cw + 7)) == yhit) { x->outdoor_maps = cw[4]; return true; }
  }
  return false;
}

/* Hidden-event tables, the two coordinate tables and the event-flag base. All three patterns come out
 * of ONE ROM pass (XK_HID): exactly one of A/B and exactly two F, else nothing is claimed.
 * The two F hits are the item routine and the coin routine; the item one has the lower flag address and
 * the coin flags sit HID_FLAG_GAP bytes after (14 B item region, then the 2 B coin region). The event-flag
 * array starts HID_EVENT_GAP bytes above the item flags (a WRAM layout fact, checked here on the corpus
 * and by the trainer headers: a header's flag byte must land inside [wevent, wevent+320)). */
#define HID_FLAG_GAP  14u
#define HID_EVENT_GAP 0x57u
static bool x_locate_hidden(RomGbMap1X* x, const Scan* s) {
  uint32_t h[5];
  uint8_t w[HID_LOOK], hw[HID_LOOK];
  uint32_t n = xscan(s, XK_HID, HID_LOOK, h, 5);
  if (n != 3) return false;
  uint32_t nf = 0, na = 0, nb = 0, fh[2] = {0, 0}, hh = 0;
  uint16_t fc[2] = {0, 0}, fl[2] = {0, 0};
  for (uint32_t i = 0; i < n; i++) {
    if (!rd(s, h[i], w, HID_LOOK)) return false;
    if (pat_at(w, P_HID_F, HID_F_LEN)) {
      if (nf >= 2) return false;
      fh[nf] = h[i]; fc[nf] = rd16(w + 1); fl[nf] = rd16(w + 10); nf++;
    } else if (pat_at(w, P_HEV_A, HEV_A_LEN)) { na++; hh = h[i]; memcpy(hw, w, HID_LOOK); }
    else if (pat_at(w, P_HEV_B, HEV_B_LEN)) { nb++; hh = h[i]; memcpy(hw, w, HID_LOOK); }
    else return false;
  }
  if (nf != 2 || na + nb != 1) return false;
  if (fl[1] < fl[0]) { uint32_t t = fh[0]; fh[0] = fh[1]; fh[1] = t; uint16_t u = fc[0]; fc[0] = fc[1]; fc[1] = u; u = fl[0]; fl[0] = fl[1]; fl[1] = u; }
  if (fl[1] - fl[0] != HID_FLAG_GAP) return false;
  /* the coin routine starts 10 (Red: `... ld a,b / and a / ret z`) or 11 (Yellow: `... jr z,end`) bytes before its F head */
  uint8_t pre[11];
  if (fh[1] < sizeof pre || !rd(s, fh[1] - (uint32_t)sizeof pre, pre, sizeof pre)) return false;
  static const int16_t P_COIN_R[] = { 0x06, WC, 0x3E, WC, 0xCD, WC, WC, 0x78, 0xA7, 0xC8 };
  static const int16_t P_COIN_Y[] = { 0x06, WC, 0x3E, WC, 0xCD, WC, WC, 0x78, 0xA7, 0x28, WC };
  if (pat_at(pre + 1, P_COIN_R, 10)) x->hcoin_fn = fh[1] - 10u;
  else if (pat_at(pre, P_COIN_Y, 11)) x->hcoin_fn = fh[1] - 11u;
  else return false;
  x->hitem_fn  = fh[0];
  x->hitem_off = fileoff(fh[0] / GB_BANK, fc[0]);
  x->hcoin_off = fileoff(fh[1] / GB_BANK, fc[1]);
  x->wevent    = (uint16_t)(fl[0] + HID_EVENT_GAP);
  x->hev_bank  = hh / GB_BANK;
  x->hev_off   = fileoff(x->hev_bank, rd16(hw + 1));
  x->hev_ptr_off = na ? fileoff(x->hev_bank, rd16(hw + 20)) : 0;
  uint8_t t3[3];
  if (!rdx(x, x->hev_off, t3, 1) || t3[0] >= x->num_maps) return false;
  if (!rdx(x, x->hitem_off, t3, 3) || t3[0] >= x->num_maps) return false;
  if (!rdx(x, x->hcoin_off, t3, 3) || t3[0] >= x->num_maps) return false;
  x->hid_ok = 1;
  return true;
}

bool rgm1x_open(RomGbMap1X* x, const RomGbMap1* g, uint8_t* scratch, uint32_t scratch_len) {
  memset(x, 0, sizeof *x);
  if (!g || !g->ok || !scratch || scratch_len < ROM_GBMAP_SCRATCH_MIN) return false;
  x->read = g->read; x->ctx = g->ctx; x->size = g->size; x->num_maps = g->num_maps;
  Scan s = { g->read, g->ctx, g->size, scratch, scratch_len };
  uint8_t w[SPL_LOOK]; uint32_t hit;

  if (!one_hit(&s, XK_SONG, SONG_PRE + 14u, w, &hit)) return x_fail(x);
  {
    uint8_t bank = (w[0] == 0x3E) ? w[1] : w[3];
    x->song_off = fileoff(bank, rd16(w + SONG_PRE + 1));
  }
  if (!one_hit(&s, XK_WILD, 28, w, &hit)) return x_fail(x);
  x->wild_ptr_off = fileoff(hit / GB_BANK, rd16(w + 1));
  x->wild_bank = hit / GB_BANK;
  x->wild_len = w[26];
  if (x->wild_len != ROM_GBMAP1_WILD_MAX) return x_fail(x);
  if (!one_hit(&s, XK_TOGG, 15, w, &hit)) return x_fail(x);
  x->toggle_off = fileoff(hit / GB_BANK, rd16(w + 1));
  if (!x_locate_sprites(x, &s)) return x_fail(x);
  if (x->outdoor_maps == 0 || x->outdoor_maps > x->num_maps) return x_fail(x);
  x->ok = 1;
  /* cross-check: map 0 has a song row and a wild row; map 0 is outdoor. */
  uint8_t m, b; GbMap1Wild wd; uint8_t sp[ROM_GBMAP1_SPSET_LEN], id;
  if (!rgm1x_song(x, 0, &m, &b) || !rgm1x_wild(x, 0, &wd) || !rgm1x_sprite_set(x, 0, 0, 0, sp, &id)) return x_fail(x);
  if (!x_locate_hidden(x, &s)) {   /* a miss costs only the hidden/trainer readers */
    x->hev_off = x->hev_ptr_off = x->hev_bank = x->hitem_off = x->hcoin_off = x->hitem_fn = x->hcoin_fn = 0;
    x->wevent = 0; x->hid_ok = 0;
  }
  return true;
}

bool rgm1x_song(const RomGbMap1X* x, uint8_t map_id, uint8_t* music, uint8_t* bank) {
  uint8_t r[2];
  if (!x->ok || !music || !bank || map_id >= x->num_maps) return false;
  if (!rdx(x, x->song_off + (uint32_t)map_id * 2u, r, 2)) return false;
  *music = r[0]; *bank = r[1];
  return true;
}

bool rgm1x_wild(const RomGbMap1X* x, uint8_t map_id, GbMap1Wild* out) {
  uint8_t p2[2], rate;
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!x->ok || map_id >= x->num_maps) return false;
  if (!rdx(x, x->wild_ptr_off + (uint32_t)map_id * 2u, p2, 2)) return false;
  uint16_t ptr = rd16(p2);
  if (ptr < GB_WIN_LO) return false;
  uint32_t p = fileoff(x->wild_bank, ptr);
  if (!rdx(x, p++, &rate, 1)) return false;
  out->grass_rate = rate;
  if (rate != 0) {
    if (!rdx(x, p, out->grass, ROM_GBMAP1_WILD_MAX)) return false;
    out->grass_n = (uint8_t)ROM_GBMAP1_WILD_MAX;
    p += ROM_GBMAP1_WILD_MAX;
  }
  if (!rdx(x, p++, &rate, 1)) return false;
  out->water_rate = rate;
  if (rate != 0) {
    if (!rdx(x, p, out->water, ROM_GBMAP1_WILD_MAX)) return false;
    out->water_n = (uint8_t)ROM_GBMAP1_WILD_MAX;
  }
  return true;
}

#define SPLIT_FIRST 0xF0u   /* a MapSpriteSets value at or above this names a split set (the game's own `cp` in its loader) */

bool rgm1x_sprite_set(const RomGbMap1X* x, uint8_t map_id, uint8_t xc, uint8_t yc,
                      uint8_t out11[ROM_GBMAP1_SPSET_LEN], uint8_t* set_id) {
  uint8_t id;
  if (!x->ok || !out11 || !set_id || map_id >= x->outdoor_maps) return false;
  if (!rdx(x, x->mapsprite_off + map_id, &id, 1)) return false;
  if (id >= SPLIT_FIRST) {
    if (id == x->split_route) {
      /* the hand-coded map: x<r0 -> r1; x>=r2 -> r3; else split Y at (x>=r4 ? r5 : r6) */
      if (xc < x->r20[0]) id = x->r20[1];
      else if (xc >= x->r20[2]) id = x->r20[3];
      else {
        uint8_t line = (xc >= x->r20[4]) ? x->r20[5] : x->r20[6];
        id = (yc < line) ? x->r20[3] : x->r20[1];
      }
    } else {
      uint8_t row[4];
      uint8_t idx = (uint8_t)((id & 0x0Fu) - 1u);
      if ((id & 0x0Fu) == 0 || !rdx(x, x->split_off + (uint32_t)idx * 4u, row, 4)) return false;
      uint8_t c = (row[0] == x->east_west) ? xc : yc;
      id = (c < row[1]) ? row[2] : row[3];
    }
  }
  if (id == 0 || id >= SPLIT_FIRST) return false;
  *set_id = id;
  return rdx(x, x->spsets_off + (uint32_t)(id - 1u) * ROM_GBMAP1_SPSET_LEN, out11, ROM_GBMAP1_SPSET_LEN);
}

#define TOGGLE_ENTRIES_MAX 255u   /* toggle ids are one byte */

bool rgm1x_toggles(const RomGbMap1X* x, uint8_t map_id, GbMap1Toggle* out, uint8_t cap, uint8_t* n) {
  uint8_t cnt = 0;
  if (!x->ok || !out || !n) return false;
  *n = 0;
  for (uint32_t i = 0; i < TOGGLE_ENTRIES_MAX; i++) {
    uint8_t e[3];
    if (!rdx(x, x->toggle_off + i * 3u, e, 3)) return false;
    if (e[0] == 0xFF) { *n = cnt; return true; }
    if (e[0] != map_id) continue;
    if (cnt >= cap) return false;
    out[cnt].obj = e[1]; out[cnt].toggle_id = (uint8_t)i; out[cnt].init = (uint8_t)(e[2] == 0x15u);
    cnt++;
  }
  return false;   /* no terminator inside the cap */
}

#define HEV_LIST_MAX 255u     /* map ids are one byte; 0xFF ends the list */
#define HEV_ENTRIES_MAX 64u   /* hidden events of one map, far above the real maximum */

/* 1 = (map,y,x) is entry *idx of the 3-byte coordinate table, 0 = absent, -1 = unreadable / unterminated. */
static int hid_coord_idx(const RomGbMap1X* x, uint32_t off, uint32_t max, uint8_t m, uint8_t y, uint8_t xc, uint8_t* idx) {
  for (uint32_t i = 0; i < max; i++) {
    uint8_t e[3];
    if (!rdx(x, off + i * 3u, e, 3)) return -1;
    if (e[0] == 0xFFu) return 0;
    if (e[0] == m && e[1] == y && e[2] == xc) { *idx = (uint8_t)i; return 1; }
  }
  return -1;
}

/* The map's hidden-event list pointer: 1 = found (*ptr), 0 = the map has none, -1 = unreadable. */
static int hev_find(const RomGbMap1X* x, uint8_t map_id, uint16_t* ptr) {
  uint8_t c[24];
  const uint32_t per = x->hev_ptr_off ? 1u : 3u;           /* bytes per list entry */
  const uint32_t chunk = sizeof c / per;
  for (uint32_t i = 0; i < HEV_LIST_MAX; ) {
    uint32_t take = HEV_LIST_MAX - i < chunk ? HEV_LIST_MAX - i : chunk;
    if (!rdx(x, x->hev_off + i * per, c, take * per)) return -1;
    for (uint32_t k = 0; k < take; k++, i++) {
      uint8_t m = c[k * per];
      if (m == 0xFFu) return 0;
      if (m != map_id) continue;
      if (per == 3u) { *ptr = rd16(c + k * 3u + 1u); return 1; }
      uint8_t p[2];
      if (!rdx(x, x->hev_ptr_off + i * 2u, p, 2)) return -1;
      *ptr = rd16(p);
      return 1;
    }
  }
  return -1;
}

bool rgm1x_hidden(const RomGbMap1X* x, uint8_t map_id, GbMap1Hidden* out, uint8_t cap, uint8_t* n) {
  if (!n) return false;
  *n = 0;
  if (!x->ok || !x->hid_ok || (!out && cap)) return false;
  uint16_t ptr = 0;
  int f = hev_find(x, map_id, &ptr);
  if (f < 0) return false;
  if (f == 0) return true;
  uint32_t p = fileoff(x->hev_bank, ptr);
  uint32_t cnt = 0;
  for (uint32_t i = 0; i < HEV_ENTRIES_MAX; i++, p += 6u) {
    uint8_t e[6];
    if (!rdx(x, p, e, 1)) return false;
    if (e[0] == 0xFFu) { *n = (uint8_t)cnt; return cnt <= cap; }
    if (!rdx(x, p, e, 6)) return false;
    GbMap1Hidden hd; uint8_t bit = 0; int r;
    hd.y = e[0]; hd.x = e[1]; hd.idx = (uint8_t)i;
    if (fileoff(e[3], rd16(e + 4)) == x->hitem_fn) {
      r = hid_coord_idx(x, x->hitem_off, ROM_GBMAP1_HIDDEN_ITEMS_MAX, map_id, e[0], e[1], &bit);
      hd.region = GBMAP1_HREG_ITEM; hd.item = e[2];
    } else if (fileoff(e[3], rd16(e + 4)) == x->hcoin_fn) {
      r = hid_coord_idx(x, x->hcoin_off, ROM_GBMAP1_HIDDEN_COINS_MAX, map_id, e[0], e[1], &bit);
      hd.region = GBMAP1_HREG_COIN; hd.item = 0;
    } else continue;
    if (r < 0) return false;
    if (r == 0) continue;
    hd.bit = bit;
    if (cnt < cap) out[cnt] = hd;
    cnt++;
  }
  return false;   /* no terminator inside the cap */
}

/* ---- header / tileset row / object block ---------------------------- */
bool rgm1_header_raw(const RomGbMap1* g, uint8_t map_id, uint8_t hdr[ROM_GBMAP1_HDR_MAX], int* len) {
  GbMap1Header h;
  if (!hdr || !len) return false;
  *len = 0;
  if (!rgm1_header(g, map_id, &h)) return false;
  uint32_t n = 10u + (uint32_t)h.nconn * 11u + 2u;
  if (n > ROM_GBMAP1_HDR_MAX) return false;
  if (!rdg(g, h.hdr_off, hdr, n)) return false;
  *len = (int)n;
  return true;
}

bool rgm1_tileset_row(const RomGbMap1* g, uint8_t tileset_id, uint8_t row11[ROM_GBMAP1_TSROW]) {
  GbMap1Tileset ts;
  if (!row11 || !g->ok || !rgm1_tileset(g, tileset_id, &ts)) return false;
  return rdg(g, g->tilesets_off + (uint32_t)tileset_id * 12u, row11, ROM_GBMAP1_TSROW);
}

bool rgm1_objects(const RomGbMap1* g, const GbMap1Header* hdr, GbMap1Objects* out) {
  uint8_t p2[2], b, n;
  if (!out) return false;
  memset(out, 0, sizeof *out);
  if (!g->ok || !hdr) return false;
  if (!rdg(g, hdr->obj_off, p2, 2)) return false;
  uint16_t ptr = rd16(p2);
  if (ptr < GB_WIN_LO) return false;
  uint32_t p = fileoff(hdr->bank, ptr);
  if (!rdg(g, p++, &b, 1)) return false;
  out->border_block = b;
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP1_MAX_WARPS) return false;
  if (n && !rdg(g, p, out->warps, (uint32_t)n * 4u)) return false;
  out->nwarps = n; p += (uint32_t)n * 4u;
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP1_MAX_SIGNS) return false;
  if (n && !rdg(g, p, out->signs, (uint32_t)n * 3u)) return false;
  out->nsigns = n; p += (uint32_t)n * 3u;
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP1_MAX_OBJECTS) return false;
  for (uint8_t i = 0; i < n; i++) {
    uint8_t* r = out->obj[i].raw;
    if (!rdg(g, p, r, 6)) return false;
    uint8_t len = 6, kind = GBMAP1_OBJ_NPC;
    if (r[5] & 0x40u) { kind = GBMAP1_OBJ_TRAINER; len = 8; }
    else if (r[5] & 0x80u) { kind = GBMAP1_OBJ_ITEM; len = 7; }
    if (len > 6 && !rdg(g, p + 6u, r + 6, (uint32_t)len - 6u)) return false;
    out->obj[i].kind = kind; out->obj[i].rawlen = len;
    p += len;
  }
  out->nobjs = n;
  return true;
}

/* ---- seam transform (both generations) ------------------------------ */
bool gbmap_seam_land(uint8_t dir, uint8_t cy, uint8_t cx, uint8_t src_x, uint8_t src_y,
                     uint8_t tgt_w_blocks, uint8_t tgt_h_blocks, uint8_t* out_x, uint8_t* out_y) {
  uint8_t x, y;
  if (!out_x || !out_y || dir > GBMAP_SEAM_E) return false;
  if (dir == GBMAP_SEAM_N || dir == GBMAP_SEAM_S) { y = cy; x = (uint8_t)(src_x + cx); }
  else { x = cx; y = (uint8_t)(src_y + cy); }
  if ((unsigned)x >= 2u * tgt_w_blocks || (unsigned)y >= 2u * tgt_h_blocks) return false;
  *out_x = x; *out_y = y;
  return true;
}

/* ---- a trainer object's own beaten flag (P472-M2-A) -------------------- */
/* A trainer's text is `text_asm; ld hl,TrainerHeader` (08 21 lo hi): match that prologue only. A longer scan runs into the
 * next object's script (Silph Co 11F: Giovanni's text_far reached Rocket 1's header; P472 FX3A). */
#define TR_CODE 4u
bool rgm1x_trainer_flag(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t text_id, uint16_t* flag) {
  uint8_t p[2], code[TR_CODE], h[12];
  if (!x->ok || !x->hid_ok || !hdr || !flag || text_id == 0) return false;
  if (!rdx(x, hdr->hdr_off + 5u, p, 2)) return false;                       /* the map's text-pointer table */
  if (!rdx(x, fileoff(hdr->bank, rd16(p)) + 2u * (uint32_t)(text_id - 1u), p, 2)) return false;
  if (!rdx(x, fileoff(hdr->bank, rd16(p)), code, sizeof code)) return false;  /* the object's text script */
  if (code[0] != 0x08u || code[1] != 0x21u) return false;                  /* text_asm; ld hl,TrainerHeader */
  uint16_t a = rd16(code + 2);
  if (a < GB_WIN_LO || !rdx(x, fileoff(hdr->bank, a), h, sizeof h)) return false;
  uint16_t fa = rd16(h + 2);
  if (fa < x->wevent || fa >= (uint16_t)(x->wevent + ROM_GBMAP1_EVENT_BITS / 8u)) return false;
  if (h[0] >= 0x20u || (h[1] & 0x0Fu)) return false;                           /* bit offset; sight range is a high nibble */
  uint32_t f = (uint32_t)(fa - x->wevent) * 8u + h[0];
  if (f >= ROM_GBMAP1_EVENT_BITS) return false;
  *flag = (uint16_t)f;
  return true;
}

/* ---- B533-A: a SCRIPT trainer's beaten flag (gym leaders and the other hand-written trainers) ---------------------------- */
/* Their text is `text_asm; ld a,[ev]; bit b,a` (08 FA lo hi CB 47|b<<3), not the `08 21` header form. Three facts, each read from
 * the ROM bytes, must agree before a flag is named: the text tests event bit F; the text's own engage prologue sets the two
 * "trainer is battling" bits (21 lo hi CB F6 CB FE, which the rival and the dojo do not have); the map script sets the same
 * bit F (21 lo hi CB 46|b<<3 = set b,[hl]). Anything else fails closed (the row stays "?"). */
#define ST_CHUNK 64u        /* one read window: the only buffer, on the stack */
#define ST_ENGAGE_SPAN 90u  /* the engage prologue starts within 90 B of the text (measured max 61) */
#define ST_SCRIPT_CAP 0x200u    /* the map script's write starts within 0x200 B of its head, and before the text table (measured max 249) */
static const int16_t P_ENGAGE[] = { 0x21, WC, WC, 0xCB, 0xF6, 0xCB, 0xFE };

/* The first offset below `span` where pat (plen <= 8) matches the ROM at off + k, or -1 (no hit or an unreadable window). */
static int32_t st_find(const RomGbMap1X* x, uint32_t off, uint32_t span, const int16_t* pat, uint32_t plen, uint8_t* buf) {
  const uint32_t step = ST_CHUNK - (plen - 1u);   /* the overlap = the pattern length - 1 */
  for (uint32_t base = 0; base < span; base += step) {
    if (!rdx(x, off + base, buf, ST_CHUNK)) return -1;
    for (uint32_t i = 0; i < step && base + i < span; i++)
      if (pat_at(buf + i, pat, plen)) return (int32_t)(base + i);
  }
  return -1;
}

/* The window after the `set` (up to its first ret / jp): 1 = it holds another state write (a second `set b,[hl]`, a store `ld [nn],a`
 * or a call), 0 = it holds none, -1 = unreadable. */
static int st_story(const RomGbMap1X* x, uint32_t off, uint8_t* buf) {
  if (!rdx(x, off, buf, ST_CHUNK)) return -1;
  for (uint32_t i = 0; i < ST_CHUNK; i++) {
    uint8_t b = buf[i];
    if (b == 0xC9u || b == 0xC3u) return 0;
    if (b == 0xEAu || b == 0xCDu) return 1;
    if (b == 0xCBu && i + 1u < ST_CHUNK && (buf[i + 1u] & 0xC7u) == 0xC6u) return 1;
  }
  return 0;
}

static uint8_t sm83_len(uint8_t op);   /* defined with the gift walker below */

/* B548-A: the text window t[0..63] is `08, [prefix], FA ev, (CB 47|b<<3 [20 e | C2 nn nn])+`. The prefix is `CD nn nn` or
 * `21 nn nn CB op` with op = res b,[hl] ((op & 0xC7) == 0x86). Returns the byte address
 * of ev and the offset just after `FA ev` in *at, 0 on a shape mismatch. */
static bool st_head(const RomGbMap1X* x, const uint8_t* t, uint16_t* ev, uint8_t* at) {
  uint8_t i = 1u;
  if (t[0] != 0x08u) return false;
  if (t[i] == 0xCDu) i = (uint8_t)(i + 3u);
  else if (t[i] == 0x21u && t[i + 3u] == 0xCBu && (t[i + 4u] & 0xC7u) == 0x86u) i = (uint8_t)(i + 5u);
  if (t[i] != 0xFAu) return false;
  uint16_t a = rd16(t + i + 1u);
  if (a < x->wevent || a >= (uint16_t)(x->wevent + ROM_GBMAP1_EVENT_BITS / 8u)) return false;
  *ev = a; *at = (uint8_t)(i + 3u);
  return true;
}

/* The tested bits as a mask: each `CB 47|b<<3`; after one, go on only across `20 e` (jr nz) or `C2 nn nn` (jp nz). A `jr z` /
 * `jp z` ends the chain (the gym leaders' `bit 7; jr z; bit 6` must not merge two flags). */
static uint8_t st_cands(const uint8_t* t, uint8_t i) {
  uint8_t m = 0u;
  for (uint8_t n = 0; n < 8u && i + 2u < ST_CHUNK && t[i] == 0xCBu && (t[i + 1u] & 0xC7u) == 0x47u; n++) {
    m = (uint8_t)(m | (1u << ((t[i + 1u] >> 3) & 7u)));
    i = (uint8_t)(i + 2u);
    if (t[i] == 0x20u) i = (uint8_t)(i + 2u);
    else if (t[i] == 0xC2u) i = (uint8_t)(i + 3u);
    else break;
  }
  return m;
}

/* What the text window holds besides the head: `own` = the bits its own `ld hl,ev; set b,[hl]` sets (the gift rule), jp[] = up
 * to 3 in-bank `jp nn` targets met by an instruction walk (an illegal opcode ends it), each inside [0x4000, 0x8000 - 39). */
#define ST_JP_MAX 3u
#define ST_JP_NEAR 32u
static uint8_t st_text_scan(const uint8_t* t, uint16_t ev, uint16_t* jp, uint8_t* own) {
  uint8_t o = 0u, nj = 0u, k = 1u;
  for (uint8_t j = 1u; j < 58u; j++)
    if (t[j] == 0x21u && rd16(t + j + 1u) == ev && t[j + 3u] == 0xCBu && (t[j + 4u] & 0xC7u) == 0xC6u)
      o = (uint8_t)(o | (1u << ((t[j + 4u] >> 3) & 7u)));
  while (k + 2u < ST_CHUNK && nj < ST_JP_MAX) {
    uint8_t n = sm83_len(t[k]);
    if (n == 0u) break;
    if (t[k] == 0xC3u) {
      uint16_t a = rd16(t + k + 1u);
      if (a >= GB_WIN_LO && a < (uint16_t)(0x8000u - 39u)) jp[nj++] = a;
    }
    k = (uint8_t)(k + n);
  }
  *own = o;
  return nj;
}

/* The engage prologue: within 90 B of the text, or within 32 B of a followed jp target (buf is the caller's window). */
static bool st_engage_jp(const RomGbMap1X* x, uint32_t bank, uint32_t text, const uint16_t* jp, uint8_t nj, uint8_t* buf) {
  const uint32_t pl = sizeof P_ENGAGE / sizeof P_ENGAGE[0];
  if (st_find(x, text, ST_ENGAGE_SPAN, P_ENGAGE, pl, buf) >= 0) return true;
  for (uint8_t i = 0; i < nj && i < ST_JP_MAX; i++)
    if (st_find(x, fileoff(bank, jp[i]), ST_JP_NEAR, P_ENGAGE, pl, buf) >= 0) return true;
  return false;
}

/* Every write of event byte ev inside [off, off + bound): `ld hl,ev; set b,[hl]` (-> set mask) and `ld a,[ev]; or m; ld [ev],a`
 * (-> or mask, every bit of m). pos[b] = the script offset of the first write of bit b (bit 15 = an OR store), 0xFFFF = none. */
typedef struct { uint16_t pos[8]; uint8_t set, orr; } StW;
#define ST_W_LEN 8u
static void st_note(StW* w, uint8_t bit, uint16_t k, bool is_or) {
  if (is_or) w->orr = (uint8_t)(w->orr | (1u << bit)); else w->set = (uint8_t)(w->set | (1u << bit));
  if (w->pos[bit] == 0xFFFFu) w->pos[bit] = (uint16_t)(k | (is_or ? 0x8000u : 0u));
}
static bool st_writes(const RomGbMap1X* x, uint32_t off, uint16_t bound, uint16_t ev, StW* w, uint8_t* buf) {
  const uint32_t step = ST_CHUNK - (ST_W_LEN - 1u);
  for (uint8_t b = 0; b < 8u; b++) w->pos[b] = 0xFFFFu;
  w->set = 0u; w->orr = 0u;
  for (uint32_t base = 0; base < bound; base += step) {
    if (!rdx(x, off + base, buf, ST_CHUNK)) return false;
    for (uint32_t i = 0; i < step && base + i < bound; i++) {
      const uint8_t* q = buf + i;
      if (rd16(q + 1) != ev) continue;
      if (q[0] == 0x21u && q[3] == 0xCBu && (q[4] & 0xC7u) == 0xC6u) st_note(w, (uint8_t)((q[4] >> 3) & 7u), (uint16_t)(base + i), false);
      else if (q[0] == 0xFAu && q[3] == 0xF6u && q[5] == 0xEAu && rd16(q + 6) == ev)
        for (uint8_t b = 0; b < 8u; b++) if ((q[4] >> b) & 1u) st_note(w, b, (uint16_t)(base + i), true);
    }
  }
  return true;
}

static uint8_t st_one(uint8_t m) { return (uint8_t)(m != 0u && (m & (uint8_t)(m - 1u)) == 0u); }   /* exactly one bit set */
static uint8_t st_bitno(uint8_t m) { uint8_t b = 0u; while (!((m >> b) & 1u) && b < 7u) b++; return b; }

/* Which bit of the byte this trainer's win sets: the one tested bit the script writes (exactly one), else, when the text sets
 * its own tested bit (a gift: the player is given the thing and the text marks "seen"), the one OTHER bit the script literally sets.
 * 0xFF = refuse. */
static uint8_t st_pick(const StW* w, uint8_t cands, uint8_t own) {
  uint8_t conf = (uint8_t)((w->set | w->orr) & cands);
  if (conf != 0u) return st_one(conf) ? st_bitno(conf) : 0xFFu;
  uint8_t oc = (uint8_t)(own & cands);
  if (!st_one(oc)) return 0xFFu;
  uint8_t others = (uint8_t)(w->set & (uint8_t)~oc);
  return st_one(others) ? st_bitno(others) : 0xFFu;
}

bool rgm1x_script_trainer(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t text_id, uint16_t* flag, uint8_t* story, uint16_t* at) {
  uint8_t p[6], buf[ST_CHUNK], own, cands, hat, nj;
  uint16_t ev, jp[ST_JP_MAX];
  StW w;
  if (!x || !x->ok || !x->hid_ok || !hdr || !flag || !story || text_id == 0) return false;
  if (!rdx(x, hdr->hdr_off + 5u, p, 4)) return false;                        /* text pointer table, map script pointer */
  uint16_t tpt = rd16(p), script = rd16(p + 2);
  if (script < GB_WIN_LO || tpt <= script || tpt >= 0x8000u) return false;   /* the script ends where the text table starts */
  uint16_t bound = (uint16_t)(tpt - script < ST_SCRIPT_CAP ? tpt - script : ST_SCRIPT_CAP);
  if (!rdx(x, fileoff(hdr->bank, tpt) + 2u * (uint32_t)(text_id - 1u), p, 2)) return false;
  uint32_t text = fileoff(hdr->bank, rd16(p));
  if (!rdx(x, text, buf, ST_CHUNK) || !st_head(x, buf, &ev, &hat)) return false;
  cands = st_cands(buf, hat);
  if (cands == 0u) return false;
  nj = st_text_scan(buf, ev, jp, &own);
  if (!st_engage_jp(x, hdr->bank, text, jp, nj, buf)) return false;
  uint32_t sbase = fileoff(hdr->bank, script);
  if (!st_writes(x, sbase, bound, ev, &w, buf)) return false;
  uint8_t bit = st_pick(&w, cands, own);
  if (bit > 7u || w.pos[bit] == 0xFFFFu) return false;
  uint16_t pos = w.pos[bit], k = (uint16_t)(pos & 0x7FFFu);
  int s = st_story(x, sbase + k + ((pos & 0x8000u) ? 8u : 5u), buf);
  if (s < 0) return false;
  *flag = (uint16_t)((ev - x->wevent) * 8u + bit); *story = (uint8_t)s;
  if (at) *at = k;
  return true;
}

/* ---- B548-C: the flags a story trainer's win also writes ------------------------------------------------------------------ */
/* Walks the map script from the confirming instruction (at most REL_WALK bytes, forward `jr` followed, stop at ret / jp / a backward
 * jr). hl is tracked through `ld hl,nn` only; every other write to it forgets it. Examined, and nothing else: `set / res b,[hl]` with
 * hl known; the OR store `ld a,[nn]; or m; ld [nn],a`; the literal toggle write `ld a,t; ld [togi],a; ld a,hide|show; call Predef`
 * (B548-F1: an entry {TOG, on, t}); any other call or jump to Predef refuses. NOT examined (B548-F3): a plain `ld [nn],a`, `ld [hl],a`,
 * `ld [hl],n` or any other store. Refusing them was tried and lost offers: Red's Route 24 / Karate Master / map 3, 35, 61, 202 scripts
 * legitimately store constants into saved script-state bytes (0xD601..0xD642), so those stores are ignored and `set / res` and OR stores
 * alone name flags. An unmappable address in a set / res / OR store refuses the whole offer; a target below the player name is skipped. */
#define REL_WALK 160u
typedef struct { const RomGbMap1X* x; const GbMsLoc* loc; GbRel1* out; GbRel1Info* info; uint16_t own; uint8_t cap, n; } RelW;

static uint8_t rel_map(uint16_t wev, uint16_t a, uint8_t b, GbRel1* e) {
  e->on = 1u;   /* the caller sets it to 0 for a res */
  if (a >= wev && (uint16_t)(a - wev) < ROM_GBMAP1_EVENT_BITS / 8u) { e->fs = GBREL1_EV; e->bit = (uint16_t)((a - wev) * 8u + b); return 1u; }
  if (a == (uint16_t)(wev - 0x3F1u)) { e->fs = GBREL1_BADGE; e->bit = b; return 1u; }
  if (a == (uint16_t)(wev - 0x1Du)) { e->fs = GBREL1_GYM; e->bit = b; return 1u; }
  if (a >= 0xC300u && a < (uint16_t)(wev - 0x5EFu)) return 0u;
  return 2u;
}

/* One written flag: mapped -> an entry (own dropped, duplicates dropped, > cap refuses); `first` + an event bit -> also a share. */
static bool rel_put(RelW* w, uint16_t a, uint8_t b, bool first, uint8_t on) {
  GbRel1 e;
  uint8_t m = rel_map(w->x->wevent, a, b, &e);
  e.on = on;
  if (m == 2u) return false;
  if (m == 0u) return true;
  if (e.fs == GBREL1_EV && e.bit == w->own) return true;
  if (first && on && e.fs == GBREL1_EV) {
    if (w->info->nshare >= 7u) return false;
    w->info->share[w->info->nshare++] = e.bit;
  }
  for (uint8_t i = 0; i < w->n; i++) if (w->out[i].fs == e.fs && w->out[i].bit == e.bit) return true;
  if (w->n >= w->cap) return false;
  w->out[w->n++] = e;
  return true;
}

static bool rel_clobbers_hl(uint8_t op) {
  switch (op) {
    case 0x2A: case 0x22: case 0x23: case 0x2B: case 0x3A: case 0x32: case 0xE1: case 0x09: case 0x19: case 0x29: case 0x39:
    case 0xF8: case 0x26: case 0x2E: case 0x24: case 0x25: case 0x2C: case 0x2D:
    case 0xCD: case 0xC4: case 0xCC: case 0xD4: case 0xDC:
    case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF: return true;
    default: return op >= 0x60u && op <= 0x6Fu;     /* ld h,r / ld l,r (0x66 / 0x6E among them) */
  }
}

/* B548-F1: `ld a,t; ld [togi],a; ld a,p; call Predef` at b (10 B). 0 = not this shape; 1 = recorded (the caller skips 10 B); 2 = refuse. */
static uint8_t rel_tog(RelW* w, const uint8_t* b) {
  const GbMsLoc* l = w->loc;
  if (b[0] != 0x3Eu || b[2] != 0xEAu || rd16(b + 3) != l->togi || b[5] != 0x3Eu || b[7] != 0xCDu || rd16(b + 8) != l->predef) return 0u;
  uint8_t t = b[1], p = b[6], on;
  if (p == l->hide) on = 1u;
  else if (p >= 0x10u && p <= 0x1Fu && ((l->show >> (p - 0x10u)) & 1u)) on = 0u;
  else return 2u;                                          /* a toggle predef we cannot name: refuse the offer */
  if (t >= l->ntog) return 2u;
  for (uint8_t i = 0; i < w->n; i++) if (w->out[i].fs == GBREL1_TOG && w->out[i].bit == t) return w->out[i].on == on ? 1u : 2u;
  if (w->n >= w->cap) return 2u;
  w->out[w->n].fs = GBREL1_TOG; w->out[w->n].on = on; w->out[w->n].bit = t; w->n++;
  return 1u;
}

/* One instruction at b[0..]. hl = the tracked pair (0 = unknown). *len = the bytes consumed (the toggle and OR-store shapes span 10 / 8).
 * false = refuse. */
static bool rel_step(RelW* w, const uint8_t* b, uint16_t* hl, bool first, uint8_t* len) {
  uint8_t op = b[0];
  if (op == 0x3Eu) {
    uint8_t t = rel_tog(w, b);
    if (t == 2u) return false;
    if (t == 1u) { *hl = 0u; *len = 10u; return true; }    /* the Predef call clobbers hl */
  }
  if ((op == 0xCDu || op == 0xC4u || op == 0xCCu || op == 0xD4u || op == 0xDCu) && rd16(b + 1) == w->loc->predef) return false;   /* any other Predef call */
  if (op == 0x21u) *hl = rd16(b + 1);
  else if (op == 0xFAu && b[3] == 0xF6u && b[5] == 0xEAu && rd16(b + 6) == rd16(b + 1)) {
    for (uint8_t bit = 0; bit < 8u; bit++)
      if (((b[4] >> bit) & 1u) && !rel_put(w, rd16(b + 1), bit, first, 1u)) return false;
    *len = 8u;
    return true;
  } else if (rel_clobbers_hl(op)) *hl = 0u;
  else if (op == 0xCBu && *hl != 0u) {
    uint8_t c = (uint8_t)(b[1] & 0xC7u), bit = (uint8_t)((b[1] >> 3) & 7u);
    if (c == 0xC6u) return rel_put(w, *hl, bit, first, 1u);
    if (c == 0x86u) return rel_put(w, *hl, bit, first, 0u);   /* a res: the win clears it (on = 0); an unmappable address still refuses */
  } else if (op == 0x01u && b[1] == 1u && b[3] == 0xCDu) { w->info->gift = 1u; w->info->item = b[2]; }
  return true;
}

bool rgm1x_related(const RomGbMap1X* x, const GbMap1Header* hdr, const GbMsLoc* loc, uint16_t at, uint16_t own, uint8_t* buf,
                   GbRel1* out, uint8_t cap, uint8_t* n, GbRel1Info* info) {
  uint8_t h[4];
  RelW w;
  if (!x || !x->ok || !x->hid_ok || !hdr || !loc || !loc->ok || !buf || !out || !n || !info || cap == 0u || cap > GBREL1_CAP) return false;
  memset(info, 0, sizeof *info);
  *n = 0u;
  if (!rdx(x, hdr->hdr_off + 5u, h, 4)) return false;
  uint16_t script = rd16(h + 2);
  if (script < GB_WIN_LO) return false;
  uint32_t sbase = fileoff(hdr->bank, script);
  w.x = x; w.loc = loc; w.out = out; w.info = info; w.own = own; w.cap = cap; w.n = 0u;
  uint16_t p = at, wb = 0u, hl = 0u;
  bool have = false;
  while ((uint16_t)(p - at) < REL_WALK) {
    if (!have || p < wb || (uint16_t)(p - wb) + 10u > ST_CHUNK) {
      if (!rdx(x, sbase + p, buf, ST_CHUNK)) return false;
      wb = p; have = true;
    }
    const uint8_t* b = buf + (p - wb);
    uint8_t len = sm83_len(b[0]);
    if (len == 0u) return false;
    if (b[0] == 0xC3u && rd16(b + 1) == loc->predef) return false;   /* B548-F1: a tail jump to Predef */
    if (b[0] == 0xC9u || b[0] == 0xC3u || b[0] == 0xE9u) break;
    if (b[0] == 0x18u) { if (b[1] >= 0x80u) break; p = (uint16_t)(p + 2u + b[1]); continue; }
    if (!rel_step(&w, b, &hl, p == at, &len)) return false;
    p = (uint16_t)(p + len);
  }
  *n = w.n;
  return true;
}

/* ---- B514-G1: the give routines, located by shape in bank 0 -------------- */
/* GiveItem stores b (item) and c (quantity) before `ld hl,..; call`; GivePokemon stores b and c, then clears a; Predef stores
 * its id and bank. All three shapes are searched in bank 0 only (the home bank): GivePokemon's shape also occurs twice in the
 * banked code. Each must hit exactly once, else that address = 0xFFFF. */
static const int16_t P_GIVE_I[] = { 0x78, 0xEA, WC, WC, 0xEA, WC, WC, 0x79, 0xEA, WC, WC, 0x21, WC, WC, 0xCD };
static const int16_t P_GIVE_M[] = { 0x78, 0xEA, WC, WC, 0x79, 0xEA, WC, WC, 0xAF, 0xEA };
static const int16_t P_PREDEF[] = { 0xEA, WC, WC, 0xF0, WC, 0xEA, WC, WC, 0xF5, 0x3E, WC, 0xE0, WC, 0xEA, 0x00 };
#define GIVE_I_LEN ((uint32_t)(sizeof P_GIVE_I / sizeof P_GIVE_I[0]))
#define GIVE_M_LEN ((uint32_t)(sizeof P_GIVE_M / sizeof P_GIVE_M[0]))
#define GIVE_P_LEN ((uint32_t)(sizeof P_PREDEF / sizeof P_PREDEF[0]))
_Static_assert(sizeof P_PREDEF / sizeof P_PREDEF[0] == sizeof P_GIVE_I / sizeof P_GIVE_I[0], "the three shapes share one length: one overlap");

/* Which predef ids are object-toggle routines. The predef table (id * 3 B: bank, address) is read through the loader's
 * own code after Predef's `ld a,BANK; call`. A body `ld hl,flags; ld a,[wcc4d]; ld c,a; ld b,0/1; call; jp` whose flag
 * array is clear of the event array can never reach an event byte (it writes hl + c/8, c <= 255). Bit (id - 0x10) of the result. */
static __attribute__((noinline)) uint16_t gv_toggles(const RomGbMap1X* x, uint8_t* s, uint16_t predef, uint8_t* hide, uint16_t* togi, uint16_t* show) {
  uint32_t nhide = 0;
  if (!rdx(x, predef, s, 19) || s[9] != 0x3Eu || s[16] != 0xCDu) return 0;
  uint32_t bank = s[10];
  uint16_t gpp = rd16(s + 17);
  if (gpp < GB_WIN_LO || gpp >= 0x8000u || !rdx(x, fileoff(bank, gpp), s, 30)) return 0;
  uint32_t hit = 0, hits = 0;
  for (uint32_t k = 0; k <= 23u; k++)
    if (s[k] == 0x21 && s[k + 3] == 0x11 && s[k + 4] == 0 && s[k + 5] == 0 && s[k + 6] == 0xFA) { hits++; hit = k; }
  if (hits != 1u) return 0;
  uint16_t table = rd16(s + hit + 1), res = 0;
  for (uint32_t id = 0x10; id <= 0x1F; id++) {
    uint8_t e[3];
    if (!rdx(x, fileoff(bank, (uint16_t)(table + 3u * id)), e, 3) || !rdx(x, fileoff(e[0], rd16(e + 1)), s, 13)) continue;
    uint16_t hl = rd16(s + 1);
    if (s[0] == 0x21 && s[3] == 0xFA && s[6] == 0x4F && s[7] == 0x06 && s[8] <= 1u && s[9] == 0xCD && s[12] == 0xC3 &&
        ((uint32_t)hl + 32u <= x->wevent || hl >= (uint32_t)x->wevent + ROM_GBMAP1_EVENT_BITS / 8u))
    { res |= (uint16_t)(1u << (id - 0x10u));
      if (s[8] == 0u) *show |= (uint16_t)(1u << (id - 0x10u));                      /* B548-D: ld b,0 = clear = shown */
      if (s[8] == 1u) { nhide++; *hide = (uint8_t)id; *togi = rd16(s + 4); } }   /* B548-B: ld b,1 = set = hidden */
  }
  if (nhide != 1u) { *hide = 0; *togi = 0; }
  return res;
}

bool rgm1x_give_locate(const RomGbMap1X* x, uint8_t* scratch, uint32_t len, GbGive1* out) {
  if (!x || !x->ok || !scratch || !out || len < 2u * GIVE_I_LEN) return false;
  uint32_t end = x->size < GB_BANK ? x->size : GB_BANK;      /* bank 0 only: file offset = GB address */
  uint32_t hits_i = 0, hits_m = 0, hits_p = 0, at_i = 0, at_m = 0, at_p = 0;
  const uint32_t step = len - (GIVE_I_LEN - 1u);               /* chunk advance: the overlap = longest shape - 1 */
  for (uint32_t off = 0; off + GIVE_M_LEN <= end; off += step) {
    uint32_t n = end - off < len ? end - off : len;
    if (!rdx(x, off, scratch, n)) return false;
    uint32_t lim = (off + n >= end) ? n : step;                 /* a hit starting in the overlap belongs to the next chunk */
    for (uint32_t i = 0; i + GIVE_M_LEN <= n && i < lim; i++) {
      bool full = i + GIVE_I_LEN <= n;
      if (full && pat_at(scratch + i, P_GIVE_I, GIVE_I_LEN)) { hits_i++; at_i = off + i; }
      if (pat_at(scratch + i, P_GIVE_M, GIVE_M_LEN)) { hits_m++; at_m = off + i; }
      if (full && pat_at(scratch + i, P_PREDEF, GIVE_P_LEN)) { hits_p++; at_p = off + i; }
    }
    if (off + n >= end) break;
  }
  out->item = hits_i == 1u ? (uint16_t)at_i : 0xFFFFu;       /* exactly one hit, else none: no rows of that kind */
  out->mon  = hits_m == 1u ? (uint16_t)at_m : 0xFFFFu;
  out->predef = hits_p == 1u ? (uint16_t)at_p : 0xFFFFu;
  out->hide = 0; out->togi = 0;
  out->show = 0;
  out->toggles = hits_p == 1u ? gv_toggles(x, scratch, out->predef, &out->hide, &out->togi, &out->show) : 0u;
  return true;
}

/* ---- B548-B: map-script trainers (rules G / S / T), see rom_gbmap.h ------------------------------------------------------ */
#define MS_ENTS 32u         /* state entries read: the entry numbers named by `ld a,n` stay below this */
#define MS_WALK 128u        /* one entry's linear walk */
#define MS_CALLS 4u         /* sub-routines followed from one entry (one level, no nesting) */
#define MS_GPF_SPAN 200u    /* the script-state bytes: wevent - 0x157 .. + 200 (the game's wGameProgressFlags block) */
#define MS_GPF_BACK 0x157u
#define MS_F_BATTLE 1u
#define MS_F_NOOP 2u
#define MS_F_HIDEOWN 4u
#define MS_NONE8 0xFFu
#define MS_ENGAGE_SPAN 90u
typedef struct { uint16_t ev; uint8_t nxt, fl; } MsEnt;                 /* ev 0xFFFF = none, nxt 0xFF = none */
typedef struct { uint8_t bank; uint16_t addr; } MsCall;
typedef struct MsCol MsCol;                                              /* B548-D: collect mode, NULL during the scan */
typedef struct { const GbMsLoc* loc; uint32_t bank; uint16_t cs, sp; uint8_t own, n; MsCol* col; } MsCtx;   /* own = the trainer's toggle id */

/* B548-B wCurOpponent: the WRAM target of `3E v EA lo hi` (v in 0xC9..0xF7: a trainer class) that sits within 60 B of an engage
 * prologue, most often; the top count must be more than twice the runner-up. Streams the ROM in order, so no window is wider than 64 B. */
typedef struct { uint32_t pos; uint16_t a; uint8_t done; } MsCand;
typedef struct { uint16_t a, n; } MsTally;
#define MS_RING 8u
#define MS_TALLY 8u
static void ms_tally(MsTally* t, uint16_t a) {
  uint8_t free_i = MS_TALLY;
  for (uint8_t i = 0; i < MS_TALLY; i++) {
    if (t[i].n != 0u && t[i].a == a) { t[i].n++; return; }
    if (t[i].n == 0u && free_i == MS_TALLY) free_i = i;
  }
  if (free_i < MS_TALLY) { t[free_i].a = a; t[free_i].n = 1u; }
}
static uint16_t ms_pick(const MsTally* t) {
  uint16_t best = 0, bn = 0, second = 0;
  for (uint8_t i = 0; i < MS_TALLY; i++) {
    if (t[i].n > bn) { second = bn; bn = t[i].n; best = t[i].a; }
    else if (t[i].n > second) second = t[i].n;
  }
  return (bn != 0u && bn > 2u * second) ? best : 0u;
}
static uint16_t ms_find_copp(const RomGbMap1X* x, uint8_t* buf) {
  MsCand ring[MS_RING]; MsTally tal[MS_TALLY];
  uint32_t last_e = 0; bool have_e = false; uint8_t rn = 0;
  const uint32_t step = ST_CHUNK - 6u;
  memset(ring, 0, sizeof ring); memset(tal, 0, sizeof tal);
  for (uint32_t base = GB_BANK; base < x->size; base += step) {
    uint32_t n = x->size - base < ST_CHUNK ? x->size - base : ST_CHUNK;
    if (n < 8u || !rdx(x, base, buf, n)) break;
    for (uint32_t i = 0; i < step && i + 7u <= n; i++) {
      const uint8_t* q = buf + i; uint32_t at = base + i;
      if (q[0] == 0x21u && q[3] == 0xCBu && q[4] == 0xF6u && q[5] == 0xCBu && q[6] == 0xFEu) {
        last_e = at; have_e = true;
        for (uint8_t r = 0; r < MS_RING; r++)
          if (ring[r].pos != 0u && !ring[r].done && at - ring[r].pos <= 52u) { ring[r].done = 1u; ms_tally(tal, ring[r].a); }
      } else if (q[0] == 0x3Eu && q[1] >= 0xC9u && q[1] <= 0xF7u && q[2] == 0xEAu && rd16(q + 3) >= 0xC000u && rd16(q + 3) < 0xE000u) {
        MsCand* c = &ring[rn++ % MS_RING];
        c->pos = at; c->a = rd16(q + 3); c->done = 0;
        if (have_e && at - last_e <= 60u) { c->done = 1u; ms_tally(tal, c->a); }
      }
    }
  }
  return ms_pick(tal);
}

bool rgm1x_ms_locate(const RomGbMap1X* x, uint8_t* scratch, const GbGive1* gv, GbMsLoc* out) {
  if (!x || !x->ok || !scratch || !gv || !out) return false;
  out->ok = 0u; out->copp = 0u; out->togi = gv->togi; out->predef = gv->predef; out->hide = gv->hide; out->show = gv->show; out->ntog = 0u;
  if (gv->predef == 0xFFFFu || gv->hide == 0u || gv->togi == 0u) return true;
  out->copp = ms_find_copp(x, scratch);
  out->ok = (uint8_t)(out->copp != 0u);
  if (out->ok) {                                        /* B548-D: the toggle table's entry count = the index of its FF entry (0 = no FF in 255 = closed) */
    for (uint32_t i = 0; i < 255u; i++) {
      uint8_t m = 0;
      if (!rdx(x, x->toggle_off + i * 3u, &m, 1)) break;
      if (m == 0xFFu) { out->ntog = (uint8_t)i; break; }
    }
  }
  return true;
}

/* The toggle entry of object obj+1 of the map: id and initial-ON flag. */
static bool ms_own(const RomGbMap1X* x, uint8_t map_id, uint8_t obj1, uint8_t* id, uint8_t* init) {
  for (uint32_t i = 0; i < 255u; i++) {
    uint8_t e[3];
    if (!rdx(x, x->toggle_off + i * 3u, e, 3) || e[0] == 0xFFu) return false;
    if (e[0] == map_id && e[1] == obj1) { *id = (uint8_t)i; *init = (uint8_t)(e[2] == 0x15u); return true; }
  }
  return false;
}

/* True when the FF-terminated toggle list at file offset `off` holds `own` (at most 64 ids). */
static bool ms_list_has(const RomGbMap1X* x, uint32_t off, uint8_t own) {
  uint8_t l[16];
  for (uint32_t b = 0; b < 64u; b += sizeof l) {
    if (!rdx(x, off + b, l, sizeof l)) return false;
    for (uint32_t i = 0; i < sizeof l; i++) { if (l[i] == 0xFFu) return false; if (l[i] == own) return true; }
  }
  return false;
}

/* `ld a,n; jp|call t` where t starts `ld [cs],a`: the entry's tail sets the next state n. */
static void ms_nxt_far(const RomGbMap1X* x, const MsCtx* c, const uint8_t* q, MsEnt* e) {
  uint16_t t = rd16(q + 3); uint8_t h[3];
  if (t < GB_WIN_LO || t >= 0x8000u || !rdx(x, fileoff(c->bank, t), h, 3)) return;
  if (h[0] == 0xEAu && rd16(h + 1) == c->cs) e->nxt = q[1];
}

/* Whether the instruction at q (14 readable bytes) hides the own toggle: the literal `ld a,t; ld [togi],a; ld a,hide; call Predef`,
 * or a hide loop `ld hl,L; ld a,[hl+]; cp FF; jr z; push hl; ld [togi],a; ld a,hide` whose list L holds it. */
static bool ms_hides_own(const RomGbMap1X* x, const MsCtx* c, uint32_t bank, const uint8_t* q) {
  const GbMsLoc* l = c->loc;
  if (q[0] == 0x3Eu && q[2] == 0xEAu && rd16(q + 3) == l->togi && q[5] == 0x3Eu && q[6] == l->hide && q[7] == 0xCDu && rd16(q + 8) == l->predef)
    return q[1] == c->own;
  if (q[0] == 0x21u && q[3] == 0x2Au && q[4] == 0xFEu && q[5] == 0xFFu && q[6] == 0x28u && q[8] == 0xE5u && q[9] == 0xEAu &&
      rd16(q + 10) == l->togi && q[12] == 0x3Eu && q[13] == l->hide && rd16(q + 1) >= GB_WIN_LO && rd16(q + 1) < 0x8000u)
    return ms_list_has(x, fileoff(bank, rd16(q + 1)), c->own);
  return false;
}

/* The one instruction at q of an entry: records battle / next state / event set / own-hide, and (top level) the calls to follow. */
static void ms_note(const RomGbMap1X* x, const MsCtx* c, uint32_t bank, const uint8_t* q, bool top, MsEnt* e, MsCall* calls, uint8_t* nc) {
  if (ms_hides_own(x, c, bank, q)) e->fl |= MS_F_HIDEOWN;
  if (!top) return;
  if (q[0] == 0x21u && q[3] == 0xCBu && q[4] == 0xF6u && q[5] == 0xCBu && q[6] == 0xFEu) e->fl |= MS_F_BATTLE;
  if (q[0] == 0x3Eu && q[2] == 0xEAu && rd16(q + 3) == c->loc->copp) e->fl |= MS_F_BATTLE;
  if (q[0] == 0x3Eu && q[2] == 0xEAu && rd16(q + 3) == c->cs) e->nxt = q[1];
  if (q[0] == 0x3Eu && (q[2] == 0xC3u || q[2] == 0xCDu)) ms_nxt_far(x, c, q, e);
  if (q[0] == 0x21u && q[3] == 0xCBu && (q[4] & 0xC7u) == 0xC6u && e->ev == 0xFFFFu) {
    uint16_t a = rd16(q + 1);
    if (a >= x->wevent && a < (uint16_t)(x->wevent + ROM_GBMAP1_EVENT_BITS / 8u)) e->ev = (uint16_t)((a - x->wevent) * 8u + ((q[4] >> 3) & 7u));
  }
  if (*nc >= MS_CALLS) return;
  if (q[0] == 0xCDu && rd16(q + 1) >= GB_WIN_LO && rd16(q + 1) < 0x8000u) { calls[*nc].bank = (uint8_t)bank; calls[*nc].addr = rd16(q + 1); (*nc)++; }
  else if (q[0] == 0x06u && q[2] == 0x21u && q[5] == 0xCDu && q[1] > 0u && q[1] < 0x40u && rd16(q + 3) >= GB_WIN_LO && rd16(q + 3) < 0x8000u)
    { calls[*nc].bank = q[1]; calls[*nc].addr = rd16(q + 3); (*nc)++; }
}

/* B548-D collect mode: the toggles the walk's instructions write. out[0..n) = {TOG, on, id}; bad = a refusal (everything is dropped). */
struct MsCol { GbRel1* out; uint8_t cap, n, bad; };

/* One toggle t with value on (1 = hidden, 0 = shown): dedup; the same id with the other value, an id past the table, or a full list refuses. */
static void ms_col_put(const MsCtx* c, uint8_t t, uint8_t on) {
  MsCol* o = c->col;
  if (t >= c->loc->ntog) { o->bad = 1u; return; }
  for (uint8_t i = 0; i < o->n; i++)
    if (o->out[i].bit == t) { if (o->out[i].on != on) o->bad = 1u; return; }
  if (o->n >= o->cap) { o->bad = 1u; return; }
  o->out[o->n].fs = GBREL1_TOG; o->out[o->n].on = on; o->out[o->n].bit = t; o->n++;
}

/* The FF-terminated toggle list at file offset `off` (at most 64 ids before the FF, else refused) -> every id with `on`. */
static void ms_col_list(const RomGbMap1X* x, const MsCtx* c, uint32_t off, uint8_t on) {
  uint8_t l[16];
  for (uint32_t b = 0; b < 64u; b += sizeof l) {
    if (!rdx(x, off + b, l, sizeof l)) { c->col->bad = 1u; return; }
    for (uint32_t i = 0; i < sizeof l; i++) { if (l[i] == 0xFFu) return; ms_col_put(c, l[i], on); }
  }
  c->col->bad = 1u;                                                      /* no FF within 64 B */
}

/* The instruction at q (14 readable bytes) in collect mode: a literal hide / show of one toggle, or a hide / show loop (`ld hl,L; ld a,[hl+];
 * cp FF; jr z,exit | ret z; push hl; ld [togi],a; ld a,id`; id = the hide predef / one of the show predefs). Returns the bytes the walk
 * skips to resume at the loop exit (`jr z` form), else 0. */
static uint8_t ms_col_note(const RomGbMap1X* x, const MsCtx* c, uint32_t bank, const uint8_t* q) {
  const GbMsLoc* l = c->loc;
  if (q[0] == 0x3Eu && q[2] == 0xEAu && rd16(q + 3) == l->togi && q[5] == 0x3Eu && q[7] == 0xCDu && rd16(q + 8) == l->predef) {
    if (q[6] == l->hide) ms_col_put(c, q[1], 1u);
    else if (q[6] >= 0x10u && q[6] <= 0x1Fu && ((l->show >> (q[6] - 0x10u)) & 1u)) ms_col_put(c, q[1], 0u);
    return 0u;
  }
  if (q[0] != 0x21u || q[3] != 0x2Au || q[4] != 0xFEu || q[5] != 0xFFu || rd16(q + 1) < GB_WIN_LO || rd16(q + 1) >= 0x8000u) return 0u;
  uint8_t j = (q[6] == 0x28u && q[7] < 0x80u) ? 8u : q[6] == 0xC8u ? 7u : 0u;             /* j = the index of `push hl` */
  if (j == 0u || q[j] != 0xE5u || q[j + 1u] != 0xEAu || rd16(q + j + 2u) != l->togi || q[j + 4u] != 0x3Eu) return 0u;
  uint8_t id = q[j + 5u], on;
  if (id == l->hide) on = 1u;
  else if (id >= 0x10u && id <= 0x1Fu && ((l->show >> (id - 0x10u)) & 1u)) on = 0u;
  else return 0u;
  ms_col_list(x, c, fileoff(bank, rd16(q + 1)), on);
  return j == 8u ? (uint8_t)(8u + q[7]) : 0u;
}

/* A linear walk (<= 128 B, forward jr followed, ends at ret / jp / a backward jr / an illegal opcode). top = the entry itself. */
static bool ms_walk(const RomGbMap1X* x, const MsCtx* c, uint32_t bank, uint16_t addr, bool top, MsEnt* e, MsCall* calls, uint8_t* nc) {
  uint8_t w[MS_WALK + 16u];
  if (!rdx(x, fileoff(bank, addr), w, sizeof w)) return false;
  for (uint32_t k = 0; k < MS_WALK; ) {
    uint8_t op = w[k], n = sm83_len(op);
    ms_note(x, c, bank, w + k, top, e, calls, nc);
    if (c->col) {                                                         /* B548-D: collect mode; a loop's exit resumes the walk */
      uint8_t skip = ms_col_note(x, c, bank, w + k);
      if (skip != 0u) { k += skip; continue; }
    }
    if (op == 0xC9u || op == 0xC3u || n == 0u) break;
    if (op == 0x18u) { if (w[k + 1u] >= 0x80u) break; k += 2u + w[k + 1u]; continue; }
    k += n;
  }
  return true;
}

/* State entry k: its address from the table, then the entry walk plus one level of the calls it makes. */
static void ms_entry(const RomGbMap1X* x, const MsCtx* c, uint8_t k, MsEnt* e) {
  uint8_t p[2], nc = 0; MsCall calls[MS_CALLS];
  e->ev = 0xFFFFu; e->nxt = MS_NONE8; e->fl = 0;
  if (!rdx(x, fileoff(c->bank, c->sp) + 2u * k, p, 2)) return;
  uint16_t a = rd16(p);
  if (a < GB_WIN_LO || a >= 0x8000u || !rdx(x, fileoff(c->bank, a), p, 1)) return;
  if (p[0] == 0xC9u) e->fl |= MS_F_NOOP;
  if (!ms_walk(x, c, c->bank, a, true, e, calls, &nc)) return;
  for (uint8_t i = 0; i < nc; i++) { uint8_t z = 0; (void)ms_walk(x, c, calls[i].bank, calls[i].addr, false, e, NULL, &z); }
}

/* The head `21 SP FA cs` or `21 hdr 11 SP FA cs` in the script's first 32 B: fills c->cs / c->sp. */
static bool ms_head(const RomGbMap1X* x, MsCtx* c, uint32_t sbase) {
  uint8_t w[40];
  uint16_t lo = (uint16_t)(x->wevent - MS_GPF_BACK);
  if (!rdx(x, sbase, w, sizeof w)) return false;
  for (uint32_t k = 3; k < 32u; k++) {
    if (w[k] != 0xFAu) continue;
    uint16_t a = rd16(w + k + 1u);
    if (a >= lo && a < (uint16_t)(lo + MS_GPF_SPAN) && (w[k - 3u] == 0x21u || w[k - 3u] == 0x11u)) { c->cs = a; c->sp = rd16(w + k - 2u); return true; }
  }
  return false;
}

/* 1 + the highest n of `ld a,n; ld [cs],a` or `ld a,n; jp|call t` (t starts `ld [cs],a`) inside the first `bound` script bytes; 0 = none. */
static uint8_t ms_count(const RomGbMap1X* x, const MsCtx* c, uint32_t sbase, uint32_t bound, uint8_t* buf) {
  uint8_t top = 0;
  const uint32_t step = ST_CHUNK - 4u;
  for (uint32_t base = 0; base < bound; base += step) {
    if (!rdx(x, sbase + base, buf, ST_CHUNK)) return top;
    for (uint32_t i = 0; i < step && base + i < bound; i++) {
      const uint8_t* q = buf + i;
      if (q[0] != 0x3Eu || q[1] >= MS_ENTS) continue;
      if (q[2] == 0xEAu && rd16(q + 3) == c->cs) { if ((uint8_t)(q[1] + 1u) > top) top = (uint8_t)(q[1] + 1u); }
      else if (q[2] == 0xC3u || q[2] == 0xCDu) { MsEnt t; t.ev = 0xFFFFu; t.nxt = MS_NONE8; t.fl = 0; ms_nxt_far(x, c, q, &t); if (t.nxt == q[1] && (uint8_t)(q[1] + 1u) > top) top = (uint8_t)(q[1] + 1u); }
    }
  }
  return top;
}

/* The chain from battle entry k0: the states it walks (<= 8 hops, no repeat), whether any hides the own toggle, the first event set
 * after k0, and the bare-ret entry that ends it (MS_NONE8 = none). Fills out->hops / nhops / entry. */
static bool ms_chain(const MsEnt* ents, uint8_t n, uint8_t k0, GbMs1* out, uint16_t* ev, uint8_t* end) {
  bool hid = (ents[k0].fl & MS_F_HIDEOWN) != 0u;
  uint8_t nx = ents[k0].nxt;
  out->entry = k0; out->nhops = 1u; out->hops[0] = k0; *ev = 0xFFFFu; *end = MS_NONE8;
  while (nx < n && out->nhops < GBMS1_HOPS) {
    bool seen = false;
    for (uint8_t i = 0; i < out->nhops; i++) if (out->hops[i] == nx) seen = true;
    if (seen) break;
    out->hops[out->nhops++] = nx;
    if (ents[nx].fl & MS_F_HIDEOWN) hid = true;
    if (ents[nx].ev != 0xFFFFu && *ev == 0xFFFFu) *ev = ents[nx].ev;
    if (ents[nx].fl & MS_F_NOOP) { *end = nx; break; }
    nx = ents[nx].nxt;
  }
  return hid;
}

/* The linked battle entry: the ONE battle entry whose chain hides the own toggle. Returns how many there are (the caller wants 1);
 * out holds the first one's hop list. b548d calls this again to collect the chain's toggles. */
static uint8_t ms_link(const MsEnt* ents, uint8_t n, GbMs1* out, uint16_t* ev, uint8_t* end) {
  uint8_t linked = 0;
  for (uint8_t k = 0; k < n; k++) {
    GbMs1 t; uint16_t te; uint8_t tend;
    if (!(ents[k].fl & MS_F_BATTLE) || !ms_chain(ents, n, k, &t, &te, &tend)) continue;
    if (linked++ == 0u) { *out = t; *ev = te; *end = tend; }
  }
  return linked;
}

/* Rules G and S for one trainer (c->own set). */
static bool ms_rule_gs(const RomGbMap1X* x, MsCtx* c, uint32_t sbase, uint32_t bound, uint8_t* buf, GbMs1* out) {
  MsEnt ents[MS_ENTS]; uint16_t ev; uint8_t end;
  if (!ms_head(x, c, sbase)) return false;
  c->n = ms_count(x, c, sbase, bound, buf);
  if (c->n == 0u) return false;
  for (uint8_t k = 0; k < c->n; k++) ms_entry(x, c, k, &ents[k]);
  if (ms_link(ents, c->n, out, &ev, &end) != 1u) return false;
  if (ev != 0xFFFFu) { out->kind = GBMS1_G; out->flag = ev; return true; }
  if (end == MS_NONE8 || end >= 32u) return false;
  out->kind = GBMS1_S; out->flag = (uint16_t)((c->cs - (x->wevent - MS_GPF_BACK)) | ((uint16_t)end << 8));
  return true;
}

/* Rule T: a literal `ld a,own; ld [togi],a; ld a,hide; call Predef` inside the script region. */
static bool ms_rule_t(const RomGbMap1X* x, const MsCtx* c, uint32_t sbase, uint32_t bound, uint8_t* buf) {
  const GbMsLoc* l = c->loc;
  const uint32_t step = ST_CHUNK - 10u;
  for (uint32_t base = 0; base < bound; base += step) {
    if (!rdx(x, sbase + base, buf, ST_CHUNK)) return false;
    for (uint32_t i = 0; i < step && base + i < bound; i++) {
      const uint8_t* q = buf + i;
      if (q[0] == 0x3Eu && q[1] == c->own && q[2] == 0xEAu && rd16(q + 3) == l->togi && q[5] == 0x3Eu && q[6] == l->hide && q[7] == 0xCDu && rd16(q + 8) == l->predef) return true;
    }
  }
  return false;
}

bool rgm1x_mapscript_trainer(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t obj, uint8_t text_id, const GbMsLoc* loc, GbMs1* out) {
  uint8_t p[4], buf[ST_CHUNK], init = 0; MsCtx c;
  if (!x || !x->ok || !x->hid_ok || !hdr || !loc || !loc->ok || !out || text_id == 0) return false;
  if (!ms_own(x, hdr->map_id, (uint8_t)(obj + 1u), &c.own, &init)) return false;
  if (!rdx(x, hdr->hdr_off + 5u, p, 4)) return false;
  uint16_t tpt = rd16(p), script = rd16(p + 2);
  if (script < GB_WIN_LO || tpt <= script || tpt >= 0x8000u) return false;
  c.loc = loc; c.bank = hdr->bank; c.cs = 0; c.sp = 0; c.n = 0; c.col = NULL;
  uint32_t sbase = fileoff(hdr->bank, script);
  memset(out, 0, sizeof *out);
  out->story = 1u;
  if (ms_rule_gs(x, &c, sbase, (uint32_t)(tpt - script < 0x800u ? tpt - script : 0x800u), buf, out)) { out->story = 1u; return true; }   /* ms_link copies a whole GbMs1 over out */
  if (!init || !rdx(x, fileoff(hdr->bank, tpt) + 2u * (uint32_t)(text_id - 1u), p, 2)) return false;
  if (st_find(x, fileoff(hdr->bank, rd16(p)), MS_ENGAGE_SPAN, P_ENGAGE, sizeof P_ENGAGE / sizeof P_ENGAGE[0], buf) < 0) return false;
  if (!ms_rule_t(x, &c, sbase, (uint32_t)(tpt - script < ST_SCRIPT_CAP ? tpt - script : ST_SCRIPT_CAP), buf)) return false;
  out->kind = GBMS1_T; out->flag = c.own; out->entry = 0; out->nhops = 0;
  return true;
}

/* B548-D: see rom_gbmap.h. The header rules come first (the scan's order): a trainer they own never gets the map-script offer. */
bool rgm1x_ms_related(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t obj, uint8_t text_id, const GbMsLoc* loc,
                      GbRel1* out, uint8_t cap, uint8_t* n) {
  GbMs1 ms; MsCtx c; MsCol col; MsEnt e; uint8_t p[4], init = 0, story = 0; uint16_t f = 0;
  if (!x || !x->ok || !x->hid_ok || !hdr || !loc || !out || !n || cap == 0u || cap > GBREL1_CAP || text_id == 0u) return false;
  *n = 0u;
  if (!loc->ok || rgm1x_trainer_flag(x, hdr, text_id, &f) || rgm1x_script_trainer(x, hdr, text_id, &f, &story, NULL)) return true;
  if (!rgm1x_mapscript_trainer(x, hdr, obj, text_id, loc, &ms) || ms.kind == GBMS1_T) return true;
  if (!ms_own(x, hdr->map_id, (uint8_t)(obj + 1u), &c.own, &init) || !rdx(x, hdr->hdr_off + 5u, p, 4)) return false;
  c.loc = loc; c.bank = hdr->bank; c.cs = 0; c.sp = 0; c.n = 0; c.col = &col;
  col.out = out; col.cap = cap; col.n = 0u; col.bad = 0u;
  if (!ms_head(x, &c, fileoff(hdr->bank, rd16(p + 2)))) return false;
  for (uint8_t i = 0; i < ms.nhops && i < GBMS1_HOPS; i++) ms_entry(x, &c, ms.hops[i], &e);
  if (col.bad) return false;
  *n = col.n;
  return true;
}

/* One object's text id (raw[5] & 0x3F: bits 7/6 mark an item ball / a trainer), read straight from the object list. */
bool rgm1_object_text(const RomGbMap1* g, const GbMap1Header* hdr, uint8_t i, uint8_t* text_id) {
  uint8_t p2[2], n, r[6];
  if (!g || !g->ok || !hdr || !text_id || !rdg(g, hdr->obj_off, p2, 2)) return false;
  uint16_t ptr = rd16(p2);
  if (ptr < GB_WIN_LO) return false;
  uint32_t p = fileoff(hdr->bank, ptr) + 1u;                 /* past the border block */
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP1_MAX_WARPS) return false;
  p += (uint32_t)n * 4u;
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP1_MAX_SIGNS) return false;
  p += (uint32_t)n * 3u;
  if (!rdg(g, p++, &n, 1) || n > ROM_GBMAP1_MAX_OBJECTS || i >= n) return false;
  for (uint8_t k = 0; k <= i; k++) {
    if (!rdg(g, p, r, sizeof r)) return false;
    if (k == i) { *text_id = (uint8_t)(r[5] & 0x3Fu); return true; }
    p += (r[5] & 0x40u) ? 8u : (r[5] & 0x80u) ? 7u : 6u;
  }
  return false;
}

/* ---- B514-G1: the one-time gift walker (S2) ---------------------------- */
/* A text script is SM83 code after `text_asm` (0x08). The walker reads one window of it, steps instruction by instruction
 * with a length table, and accepts it only as a clean one-time gift: the event bit F tested before the give, F set, one
 * call of GiveItem or GivePokemon with `ld bc` known, nothing else touching the event array, every call a known one.
 * Anything it cannot explain is dirty: a missed gift is a missing row, a wrong one is a wrong flip. */
#define GW_WIN   96u
#define GW_NONE  0xFFFFu
#define GW_SCRATCH_HI 0xD000u          /* plain WRAM scratch: 0xC000..0xCFFF; the saved variables above it are never written */
typedef struct {
  uint16_t hl, bc;                     /* known value, 0 = unknown */
  uint16_t flag;                       /* the event bit this script is about (GW_NONE until the first event op) */
  uint16_t base;                       /* the script's own address */
  const GbGive1* gv;                   /* the located routines */
  uint8_t  gives, chk, set, kind, item, qty, dirty, toggles, a_imm, a_at;   /* a_imm = the last `ld a,n`, a_at = the offset right after it */
  uint8_t  maxtgt;                     /* furthest forward branch target (window offset) */
  uint8_t  tgt[GW_WIN / 8u];           /* forward branch targets, one bit per window offset */
} GbWalk;

static uint8_t sm83_len(uint8_t op) {
  switch (op) {
    case 0xD3: case 0xDB: case 0xDD: case 0xE3: case 0xE4: case 0xEB: case 0xEC: case 0xED: case 0xF4: case 0xFC: case 0xFD: return 0;
    case 0xCB: case 0x10: return 2;
    case 0x01: case 0x11: case 0x21: case 0x31: case 0x08: case 0xC2: case 0xC3: case 0xC4: case 0xCA: case 0xCC: case 0xCD:
    case 0xD2: case 0xD4: case 0xDA: case 0xDC: case 0xEA: case 0xFA: return 3;
    case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E: case 0x18: case 0x20: case 0x28:
    case 0x30: case 0x38: case 0xC6: case 0xCE: case 0xD6: case 0xDE: case 0xE6: case 0xEE: case 0xF6: case 0xFE: case 0xE0:
    case 0xF0: case 0xE8: case 0xF8: return 2;
    default: return 1;
  }
}

static bool gw_probe(const RomGbMap1X* x, uint16_t a, bool text_end) {   /* PrintText's prologue / TextScriptEnd's `ld hl,..; ret` */
  uint8_t b[7];
  if (a >= GB_WIN_LO || !rdx(x, a, b, sizeof b)) return false;
  if (text_end) return b[0] == 0x21 && b[3] == 0xC9;
  return b[0] == 0xE5 && b[1] == 0x3E && b[2] == 0x01 && b[3] == 0xEA && b[6] == 0xCD;
}

/* One event-array touch: t = 1 bit test, 2 res, 3 set (the CB opcode's top two bits). */
static void gw_event(GbWalk* w, const RomGbMap1X* x, unsigned t, uint16_t addr, uint8_t bit) {
  uint32_t f = (uint32_t)(addr - x->wevent) * 8u + bit;
  if (w->flag == GW_NONE) w->flag = (uint16_t)f; else if (w->flag != f) w->dirty = 1;
  if (t == 1u) { if (!w->gives) w->chk = 1; }
  else if (t == 3u) w->set = 1;
  else if (!w->gives) w->dirty = 1;                  /* a `res` before the give would undo the check */
}

static bool gw_in_event(const RomGbMap1X* x, uint16_t a) { return a >= x->wevent && a < (uint16_t)(x->wevent + ROM_GBMAP1_EVENT_BITS / 8u); }

static void gw_cb(GbWalk* w, const RomGbMap1X* x, uint8_t c) {
  unsigned r = c & 7u, t = (unsigned)c >> 6;
  if (r == 6u) {
    if (w->hl != 0u && gw_in_event(x, w->hl)) { if (t == 0u) w->dirty = 1; else gw_event(w, x, t, w->hl, (uint8_t)((c >> 3) & 7u)); }
    else if (w->hl == 0u && t != 1u) w->dirty = 1;   /* a write through an unknown HL could land in the event array */
  } else if (t != 1u && (r == 4u || r == 5u)) w->hl = 0;
  else if (t != 1u && r < 2u) w->bc = 0;
}

static void gw_call(GbWalk* w, const RomGbMap1X* x, uint16_t a, uint32_t i) {
  bool give_i = a == w->gv->item, give_m = a == w->gv->mon;
  if (a == w->gv->predef) {                          /* only an object-toggle predef, its id loaded right before the call */
    bool tgt = (w->tgt[i >> 3] >> (i & 7u)) & 1u;
    if (w->a_at != i || tgt || w->a_imm < 0x10u || w->a_imm > 0x1Fu || !((w->gv->toggles >> (w->a_imm - 0x10u)) & 1u)) w->dirty = 1;
    w->toggles++;
  } else if (give_i || give_m) {
    if (w->bc == 0u || w->gives) w->dirty = 1;       /* bc unknown, or a second give */
    w->gives++; w->kind = give_m ? 1u : 0u; w->item = (uint8_t)(w->bc >> 8); w->qty = (uint8_t)w->bc;
  } else if (!gw_probe(x, a, false)) w->dirty = 1;
  w->hl = 0; w->bc = 0;                              /* a call clobbers both */
}

static void gw_branch(GbWalk* w, uint32_t cur, int32_t target, uint32_t wl) {   /* cur = this instruction's offset */
  if (target <= (int32_t)cur || target >= (int32_t)wl) { w->dirty = 1; return; }   /* a loop, or past the window */
  w->tgt[target >> 3] |= (uint8_t)(1u << (target & 7)); if (target > w->maxtgt) w->maxtgt = (uint8_t)target;
}

/* One non-CB instruction at window offset i (b[i+1] / imm are read only as far as `len` says); false = stop the walk (the script's end, or dirty). */
static bool gw_step(GbWalk* w, const RomGbMap1X* x, const uint8_t* b, uint32_t i, uint32_t wl, uint8_t len, uint16_t imm) {
  uint8_t op = b[i];
  if (op == 0x3E) { w->a_imm = b[i + 1]; w->a_at = (uint8_t)(i + 2u); }
  if (op == 0xC9 || (op == 0xC3 && (imm < w->base || imm >= w->base + wl))) {   /* ret / a tail jp out of the window: the end unless a forward branch lands further on */
    if (op == 0xC3 && !gw_probe(x, imm, true) && !gw_probe(x, imm, false)) w->dirty = 1;
    return w->maxtgt > i + len && !w->dirty;
  }
  if (op == 0x21) w->hl = imm;
  else if (op == 0x01) w->bc = imm;
  else if (op == 0xCD) gw_call(w, x, imm, i);
  else if (op == 0xEA || op == 0x08) { if (imm >= GW_SCRATCH_HI || imm < 0xC000u) w->dirty = 1; }
  else if (op == 0xFA && gw_in_event(x, imm) && i + 4u < wl && b[i + 3] == 0xCB && (b[i + 4] & 0xC7u) == 0x47u) gw_event(w, x, 1u, imm, (uint8_t)((b[i + 4] >> 3) & 7u));
  else if (op == 0xFA && gw_in_event(x, imm) && i + 4u < wl && (b[i + 4] == 0x38 || b[i + 4] == 0x30) && (b[i + 3] == 0x0F || b[i + 3] == 0x07 || b[i + 3] == 0x87))
    gw_event(w, x, 1u, imm, b[i + 3] == 0x0F ? 0u : 7u);   /* `ld a,[F]; rrca / rlca / add a,a; jr c/nc`: a bit-0 / bit-7 test */
  else if (op == 0x18 || (op & 0xE7u) == 0x20u) gw_branch(w, i, (int32_t)(i + len) + (int8_t)b[i + 1], wl);
  else if (op == 0xC3 || op == 0xC2 || op == 0xCA || op == 0xD2 || op == 0xDA) {
    if (imm < w->base) w->dirty = 1; else gw_branch(w, i, (int32_t)imm - (int32_t)w->base, wl);
  }
  else if (op == 0xC4 || op == 0xCC || op == 0xD4 || op == 0xDC || op == 0xE9 || op == 0x76 || op == 0x10 || (op & 0xC7u) == 0xC7u || op == 0xD9 || op == 0x02 || op == 0x12) w->dirty = 1;
  else if (op == 0x22 || op == 0x32 || op == 0x36 || op == 0x34 || op == 0x35 || (op >= 0x70 && op <= 0x75) || op == 0x77) {
    if (w->hl == 0u || gw_in_event(x, w->hl)) w->dirty = 1;    /* a store through an unknown or event HL */
    if (op == 0x22 || op == 0x32) w->hl = 0;
  }
  if (op == 0x09 || op == 0x19 || op == 0x29 || op == 0x39 || op == 0x2A || op == 0x3A || op == 0x23 || op == 0x2B || op == 0xE1 || op == 0xF8 ||
      op == 0x24 || op == 0x25 || op == 0x26 || op == 0x2C || op == 0x2D || op == 0x2E || (op >= 0x60 && op <= 0x6F)) w->hl = 0;
  if (op == 0x03 || op == 0x0B || op == 0xC1 || op == 0x04 || op == 0x05 || op == 0x06 || op == 0x0C || op == 0x0D || op == 0x0E || (op >= 0x40 && op <= 0x4F)) w->bc = 0;
  return !w->dirty;
}

/* Yellow's bank-switch hop: a gift body far from the text pointer is reached as `text_asm; ld b,bank; ld hl,body; call Bankswitch;
 * jp TextScriptEnd`. Follows exactly one hop: Bankswitch's own 20-byte body (the three hLoadedROMBank bytes are wildcards) + its `jp hl`
 * (E9) must match, the tail must be TextScriptEnd, the bank must exist and hl must lie in the switchable window. On true, *base / *off
 * are the far body's address and file offset. The bank and hl checks also fail closed through rdx bounds. */
static __attribute__((noinline)) bool gw_tramp(const RomGbMap1X* x, const uint8_t* b, uint16_t* base, uint32_t* off) {
  static const uint8_t k_bs[20] = {0xF0, 0, 0xF5, 0x78, 0xE0, 0, 0xEA, 0x00, 0x20, 0xCD, 0x98, 0x3E, 0xC1, 0x78, 0xE0, 0, 0xEA, 0x00, 0x20, 0xC9};
  uint8_t s[21];
  uint16_t tgt = rd16(b + 7), hl = rd16(b + 4);
  if (tgt >= GB_WIN_LO || !rdx(x, tgt, s, sizeof s)) return false;
  for (uint32_t k = 0; k < sizeof k_bs; k++) if (k != 1u && k != 5u && k != 15u && s[k] != k_bs[k]) return false;
  if (rd16(s + 10) != (uint16_t)(tgt + 20u) || s[20] != 0xE9u) return false;
  if (b[2] == 0u || b[2] >= x->size / GB_BANK || hl < GB_WIN_LO || hl > 0x7FFFu) return false;
  if (!gw_probe(x, rd16(b + 10), true)) return false;
  uint32_t o = fileoff(b[2], hl);
  if (o >= x->size) return false;
  *base = hl; *off = o;
  return true;
}

bool rgm1x_gift(const RomGbMap1X* x, const GbMap1Header* hdr, uint8_t text_id, const GbGive1* gv, GbGift1* out) {
  uint8_t b[GW_WIN];
  GbWalk w;
  if (!x || !x->ok || !x->hid_ok || !hdr || !out || text_id == 0u || !gv || (gv->item == GW_NONE && gv->mon == GW_NONE)) return false;
  memset(&w, 0, sizeof w);
  w.flag = GW_NONE; w.gv = gv;
  if (!rdx(x, hdr->hdr_off + 5u, b, 2)) return false;                         /* the map's text-pointer table */
  if (!rdx(x, fileoff(hdr->bank, rd16(b)) + 2u * (uint32_t)(text_id - 1u), b, 2)) return false;
  w.base = rd16(b);
  uint32_t off = fileoff(hdr->bank, w.base);
  uint32_t wl = off < x->size && x->size - off < GW_WIN ? x->size - off : GW_WIN;   /* one bounded window */
  if (off >= x->size || w.base < 0x0100u || !rdx(x, off, b, wl) || b[0] != 0x08u) return false;
  uint32_t i = 1;                                                             /* the walk starts after the text_asm byte */
  if (b[1] == 0x06u && b[3] == 0x21u && b[6] == 0xCDu && b[9] == 0xC3u) {     /* Yellow's bank-switch hop: walk the far body from its first byte */
    if (!gw_tramp(x, b, &w.base, &off)) return false;
    wl = x->size - off < GW_WIN ? x->size - off : GW_WIN;
    if (wl > 0x8000u - w.base) wl = 0x8000u - w.base;
    if (!rdx(x, off, b, wl)) return false;
    i = 0;
  }
  bool end = false;
  for (; i < wl && !end; ) {                                    /* every step advances by >= 1 */
    uint8_t len = sm83_len(b[i]);
    if (len == 0u || i + len > wl) return false;
    for (uint32_t k = 1; k < len; k++) if (w.tgt[(i + k) >> 3] & (1u << ((i + k) & 7u))) return false;   /* a branch into the middle of an instruction */
    if (w.tgt[i >> 3] & (1u << (i & 7u))) { w.hl = 0; w.bc = 0; }             /* a branch target: nothing is known there */
    uint16_t imm = len == 3u ? (uint16_t)(b[i + 1] | ((uint16_t)b[i + 2] << 8)) : 0u;
    if (b[i] == 0xCBu) gw_cb(&w, x, b[i + 1]); else end = !gw_step(&w, x, b, i, wl, len, imm);
    if (w.dirty) return false;
    i += len;
  }
  if (!end || w.gives != 1u || !w.chk || !w.set || w.flag == GW_NONE || w.flag >= ROM_GBMAP1_EVENT_BITS) return false;
  out->flag = w.flag; out->kind = w.kind; out->item = w.item; out->qty = w.qty; out->toggles = w.toggles;
  return true;
}

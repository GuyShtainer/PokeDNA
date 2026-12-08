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

enum { XK_SONG = 0, XK_WILD, XK_TOGG, XK_SET_R, XK_SET_Y, XK_SPLIT, XK_SPR_R, XK_SPR_Y, XK_CNT_Y };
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
    out[cnt].obj = e[1]; out[cnt].toggle_id = (uint8_t)i;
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

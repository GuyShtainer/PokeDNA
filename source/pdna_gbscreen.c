/* pdna_gbscreen.c — see pdna_gbscreen.h. The shared GB-screen shell (U2a).
 *
 * FILE LAYOUT / PURE-C BOUNDARY: everything up to the "#ifndef PDNA_DELTA" I/O
 * block below (the LUTs, the dirty-bitmap helpers, gbscr_cell/text/raw,
 * gbscr_mark_all_dirty, gbscr_toggle_scale) touches only stdint/stdbool/string.h
 * and gb_edit.h's gb_char_encode() -- no tonc, no FatFs. This whole file DOES
 * include tonc.h/ff.h at the top (gbscr_open/close/flush need FIL and vid_mem),
 * so tests/host_gbscreen_test.c does NOT compile this .c file directly -- see
 * its own header comment for how it exercises the pure half instead (it #includes
 * this file with PDNA_GBSCREEN_HOST_TEST defined, which stubs the tonc/FatFs
 * block out, exactly the way rom_gbicon.c precedent -- checked, no such
 * precedent exists here; this is this module's own scheme, documented once).
 */
#include <string.h>

#ifndef PDNA_GBSCREEN_HOST_TEST
#include <tonc.h>
#include "ff.h"
#include "log.h"
#include "sys.h"              /* EWRAM_BSS */
#include "snd.h"              /* snd_deny() for the NOT NOW refusal (U2b review D4) */
#include "pdna_app.h"         /* PDNA_DIR, app_can_edit, app_gb_rom_path, ... */
#include "pdna_origin_art.h"  /* PDNA_GEN1/2, pdna_origin_art_stack_room       */
#include "ui.h"                /* ui_fill_rect, ui_ptext, ui_ptext_shadow      */
#include "pdna_layout.h"       /* PDNA_GBSCR_KEY_.. / PDNA_GBSCR_ACT_.. -- D1 fix, measured by host_textfit */
#ifndef PDNA_DELTA
#include "gb_art_io.h"         /* BACKLOG #148: GbArtIo/gb_art_read/gb_reg_progress -- the   *
                                * SD leg only; the delta leg has no FIL to guard             */
#endif
#include "fused_gb.h"      /* B524-H1: the cart build reads a fused ROM first too */
#else
/* Host-test stand-ins, just enough for the pure half below to compile/link on
 * the PC with no GBA toolchain. */
#define PDNA_GEN1 1
#define PDNA_GEN2 2
typedef unsigned short u16;
#endif

#include "gb_edit.h"           /* gb_char_encode, GB_GEN1/GB_GEN2 == PDNA_GEN1/2 */
#include "rom_gbui.h"
#include "gb_art_source.h"     /* GB_ROM_PATH_MAX, gb_art_have's siblings        */
#include "pdna_gbscreen.h"

/* ---------------------------------------------------------------------------
 * gb_scale_mode -- the ONE new EWRAM byte this whole shell adds.
 * --------------------------------------------------------------------------- */
#ifndef PDNA_GBSCREEN_HOST_TEST
EWRAM_BSS uint8_t gb_scale_mode = 0;
#else
uint8_t gb_scale_mode = 0;
#endif

/* ---------------------------------------------------------------------------
 * The stretch-blit tables (design sec 1.5, this slice's exact spec).
 *
 * D4 fix (U2a review): this file used to ALSO carry a pair of gbscr_x_lut[240]/
 * gbscr_y_lut[160] "destination -> source" tables, tested by
 * tests/host_gbscreen_test.c -- but blit_stretched() below never read them; it
 * always used the inline x formula and the y_dst0/y_dst_count tables. That
 * made the LUT tests pure theater (400 B of dead ROM data, "verified" by a
 * test that could never catch a real bug in the blit). Deleted; the tables
 * actually used by the blit are exported (not `static`) so the host test can
 * check THOSE instead -- see this file's own y_dst0/y_dst_count below and the
 * x formula inline in blit_stretched().
 *
 * y_dst0[144]/y_dst_count[144]: reverse of a "source row -> destination rows"
 * mapping, precomputed so the per-cell blit never divides by 9 -- for source
 * row r (0..143), y_dst0[r] is the FIRST destination row it shows on, and
 * y_dst_count[r] (1 or 2) how many consecutive destination rows (every 9th
 * source row maps to two destination rows instead of one: 16 groups cover
 * source 0..143 -> destination 0..159). x needs no equivalent table -- its
 * period is 2, so blit_stretched()'s own `s>>1`/`s&1` formula is exact and
 * division-free already: for source column s (0..159), group g = s>>1, parity
 * p = s&1, the two destination columns are dx0 = 3*g + (p?1:0) for dxn = p?2:1
 * columns (covers destination 0..239 exactly once, duplicating every 2nd
 * source column, 80 duplicates). */
const uint8_t gbscr_y_dst0[144] = {
  0,1,2,3,4,5,6,7,8,10,11,12,13,14,15,16,17,18,20,21,22,23,24,25,26,27,28,
  30,31,32,33,34,35,36,37,38,40,41,42,43,44,45,46,47,48,50,51,52,53,54,55,
  56,57,58,60,61,62,63,64,65,66,67,68,70,71,72,73,74,75,76,77,78,80,81,82,
  83,84,85,86,87,88,90,91,92,93,94,95,96,97,98,100,101,102,103,104,105,106,
  107,108,110,111,112,113,114,115,116,117,118,120,121,122,123,124,125,126,
  127,128,130,131,132,133,134,135,136,137,138,140,141,142,143,144,145,146,
  147,148,150,151,152,153,154,155,156,157,158
};
const uint8_t gbscr_y_dst_count[144] = {
  1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,
  1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,
  1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,
  1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2,1,1,1,1,1,1,1,1,2
};

/* ---------------------------------------------------------------------------
 * Dirty bitmap.
 * --------------------------------------------------------------------------- */
static void dirty_set(GbScreen* gs, int idx) { gs->dirty[idx >> 3] |= (uint8_t)(1u << (idx & 7)); }
static void dirty_clear(GbScreen* gs, int idx) { gs->dirty[idx >> 3] &= (uint8_t)~(1u << (idx & 7)); }
static bool dirty_test(const GbScreen* gs, int idx) { return ((gs->dirty[idx >> 3] >> (idx & 7)) & 1u) != 0; }

void gbscr_mark_all_dirty(GbScreen* gs) {
  if (!gs) return;
  memset(gs->dirty, 0xFF, sizeof gs->dirty);
}

/* ---------------------------------------------------------------------------
 * Tilemap writers -- pure, no tonc/FatFs.
 * --------------------------------------------------------------------------- */
void gbscr_cell(GbScreen* gs, int x, int y, GbScrSrc src, uint8_t tile) {
  if (!gs || !gs->ok) return;
  if ((unsigned)x >= GBSCR_COLS || (unsigned)y >= GBSCR_ROWS) return;
  int idx = y * GBSCR_COLS + x;
  if (gs->map[idx] == tile && gs->src[idx] == (uint8_t)src) return;
  gs->map[idx] = tile;
  gs->src[idx] = (uint8_t)src;
  dirty_set(gs, idx);
}

/* One GB byte -> one cell. 0x7F (space) is a BLANK cell, never a font tile --
 * the design's own rule (docs/GB-GAME-SCREENS-DESIGN.md sec 3.2). */
static void gbscr_put_byte(GbScreen* gs, int x, int y, uint8_t b) {
  if (b == 0x7Fu) gbscr_cell(gs, x, y, GBSCR_SRC_BLANK, 0);
  else            gbscr_cell(gs, x, y, GBSCR_SRC_FONT, b);
}

void gbscr_text(GbScreen* gs, int x, int y, const char* ascii) {
  if (!gs || !gs->ok || !ascii) return;
  int cx = x;
  while (*ascii && cx < GBSCR_COLS) {
    uint8_t b;
    int used = gb_char_encode(gs->gen, ascii, &b);
    if (used <= 0) break;
    gbscr_put_byte(gs, cx, y, b);
    ascii += used;
    cx++;
  }
}

/* gbnames review A3: gbscr_text() advances one COLUMN per GLYPH (gb_char_encode()'s
 * unit), not one per byte -- "POKé BALL" is 9 glyphs (the UTF-8 0xC3 0xA9 "e" pair
 * decodes to ONE glyph, gb_edit.c's own 0xA9u case) but strlen() of that same C
 * string is 10 bytes. A caller that used strlen(buf) to compute where a repaint's
 * blank-sweep should START (pdna_gbbag.c/pdna_gbpack_body.inc's own NAME-row
 * sweeps) therefore starts one column too far right for any name containing an
 * accented glyph or an apostrophe-contraction ("'d"/"'s"/"'t"/... are also ONE
 * glyph, two ASCII bytes) -- the previous, longer name's last glyph survives at
 * that column. Caught live: docs/shots/gb/gbnames_crystal_02_balls_real_names.png
 * showed "POKé BALLE" -- the stray 'E' is ULTRA BALL's own trailing glyph, never
 * overwritten because the old strlen-based sweep for "POKé BALL" (10) stopped one
 * column short of where the 9-glyph name actually ends on screen. This walks the
 * SAME gb_char_encode() loop gbscr_text() itself runs, counting glyphs instead of
 * painting them, so the two can never disagree again. */
int gbscr_text_cols(uint8_t gen, const char* ascii) {
  if (!ascii) return 0;
  int cx = 0;
  while (*ascii && cx < GBSCR_COLS) {
    uint8_t b;
    int used = gb_char_encode(gen, ascii, &b);
    if (used <= 0) break;
    ascii += used;
    cx++;
  }
  return cx;
}

/* D2 (review): 0x50 is the GB text terminator (PlaceString stops there) --
 * this shell used to blit every byte in `bytes` regardless, so a shorter new
 * name left old tail bytes from a longer previous name on screen ("ASH" +
 * 0x50 + stale "JACK" tail read as "ASH<blank>JAC"). Once the terminator (or
 * any other byte that is not a real font tile, i.e. < 0x80 and not 0x7F) is
 * seen, every remaining byte -- including the terminator itself -- paints
 * BLANK, so the field is fully cleared on repaint instead of only up to the
 * terminator. */
void gbscr_raw(GbScreen* gs, int x, int y, const uint8_t* bytes, int n) {
  if (!gs || !gs->ok || !bytes) return;
  bool blank_tail = false;
  for (int i = 0; i < n; i++) {
    int cx = x + i;
    if (cx >= GBSCR_COLS) break;
    uint8_t b = bytes[i];
    if (!blank_tail && b < 0x80u && b != 0x7Fu) blank_tail = true;
    gbscr_put_byte(gs, cx, y, blank_tail ? 0x7Fu : b);
  }
}

void gbscr_toggle_scale(GbScreen* gs) {
  gb_scale_mode = gb_scale_mode ? 0 : 1;
  if (gs) { gbscr_mark_all_dirty(gs); gs->scale_dirty = true; }
}

/* ---------------------------------------------------------------------------
 * U2b item 1: the RAM tile bank -- pure (no tonc/FatFs), so the memory-backed
 * read fn and the block-size/offset tables are host-testable exactly like the
 * rest of this half of the file.
 * --------------------------------------------------------------------------- */

/* Exact byte length of one located block, by generation -- rom_gbui_tile()'s own
 * tile_count * stride for that block/bpp (docs/GB-GAME-SCREENS-DESIGN.md sec 2.1/
 * 2.2): FONT 128 tiles * 8 B (1bpp) both gens; TEXTBOX is Gen 1's own 32-tile 2bpp
 * block (512 B) or Gen 2's 54-tile 1bpp frame set (432 B, G2-R: "9 frames x 6
 * tiles x 8 B"); CARDFRAME is Gen 1 only (40 tiles, 2bpp, 640 B -- 9+22+1+8 per
 * G1-C); BADGES is Gen 1's 64-tile (1,024 B) or Gen 2's 44-tile (704 B) block,
 * both 2bpp. PIC has no entry here -- it is not a RomGbUi block (see
 * GBSCR_NEED_* in pdna_gbscreen.h). */
uint32_t gbscr_block_bytes(uint8_t gen, GbScrSrc src) {
  switch (src) {
    case GBSCR_SRC_FONT:      return 128u * 8u;
    case GBSCR_SRC_TEXTBOX:   return (gen == PDNA_GEN1) ? 32u * 16u : 54u * 8u;
    case GBSCR_SRC_CARDFRAME: return 40u * 16u;
    case GBSCR_SRC_BADGES:    return (gen == PDNA_GEN1) ? 64u * 16u : 44u * 16u;
    /* U3 (re-anchored, see the STATUSWORD/CARDGFX comment on
     * gbscr_block_off() below): FONTEXTRA 32 tiles 2bpp (512 B, unused by
     * the fixed painter, kept for other callers); LEADERS 86 tiles 2bpp
     * (1,376 B: 80 for the 8 gym-leader faces + 6 for the "BADGES" page-2
     * word, only 5 used); CARDGFX 6 tiles 2bpp (96 B: border fill, notch,
     * divider fill, divider cap, "ID", "No" -- all 6 used); CARDPIC_M/F 35
     * tiles 2bpp (560 B, the 5x7 card photo); STATUSWORD 6 tiles 2bpp
     * (96 B: the 5 "STATUS" glyphs + the play-time colon, immediately
     * before LEADERS). */
    case GBSCR_SRC_FONTEXTRA: return 32u * 16u;
    case GBSCR_SRC_LEADERS:   return 86u * 16u;
    case GBSCR_SRC_CARDGFX:   return 6u * 16u;
    case GBSCR_SRC_CARDPIC_M: return 35u * 16u;
    case GBSCR_SRC_CARDPIC_F: return 35u * 16u;
    case GBSCR_SRC_STATUSWORD: return 6u * 16u;
    /* U5: PACKMENU 80 tiles 2bpp (1,280 B, the static Pack background/border/
     * pocket-label art -- pack_menu.2bpp, verified by a direct VRAM-pixel-vs-
     * ROM-bytes search, see gbscr_block_off()'s own comment); PACK_M 60 tiles
     * 2bpp (960 B, PackGFX -- all 4 pockets' own pictures, already located as
     * RomGbUi.pack_m; the caller picks which 15-tile slice a cell's `tile`
     * argument indexes into, this src caches the whole block). */
    case GBSCR_SRC_PACKMENU:  return 80u * 16u;
    case GBSCR_SRC_PACK_M:    return 60u * 16u;
    /* U5 D-Kris: pack_f is the same 60-tile/16-B shape as pack_m (Crystal
     * only; rom_gbui.c's own locator requires it exactly PackGFX-shaped). */
    case GBSCR_SRC_PACK_F:    return 60u * 16u;
    /* BACKLOG #125: single 16-B tile -- see the GBSCR_SRC_CARDCORNER enum comment. */
    case GBSCR_SRC_CARDCORNER: return 16u;
    default:                  return 0;
  }
}

/* The located ROM/fused-image offset of one block, out of an already-open
 * RomGbUi -- mirrors gbscr_tile_pixels()'s own per-src field choice (Gen 1's
 * TEXTBOX src reads `gu->textbox`, Gen 2's reads `gu->frames` -- see that
 * function's own comment for why there is no single "textbox" field). Returns 0
 * (a real ROM never starts its own image there -- offset 0 is the GB header,
 * never a target of one of THESE locators) for FONT's caller-supplied cases /
 * PIC / an unrecognised src. */
uint32_t gbscr_block_off(const RomGbUi* gu, uint8_t gen, GbScrSrc src) {
  if (!gu) return 0;
  switch (src) {
    case GBSCR_SRC_FONT:      return gu->font;
    case GBSCR_SRC_TEXTBOX:   return (gen == PDNA_GEN1) ? gu->textbox : gu->frames;
    case GBSCR_SRC_CARDFRAME: return gu->cardframe;
    case GBSCR_SRC_BADGES:    return gu->badges;
    case GBSCR_SRC_FONTEXTRA: return gu->fontextra;
    case GBSCR_SRC_LEADERS:   return gu->leaders;
    case GBSCR_SRC_CARDGFX:   return gu->cardgfx;
    case GBSCR_SRC_CARDPIC_M: return gu->cardpic_m;
    case GBSCR_SRC_CARDPIC_F: return gu->cardpic_f;
    case GBSCR_SRC_STATUSWORD: return gu->leaders ? gu->leaders - 96u : 0u;
    /* U5: PACKMENU's offset is DERIVED from pack_m, the same "byte-search the
     * live VRAM pixel content against the ROM, then express the found offset
     * as a fixed delta off an already-trusted anchor" method U3's STATUSWORD
     * used against .leaders -- confirmed on BOTH Gold.gbc and Crystal.gbc
     * (tools/gb_roundtrip.py's own GbDriver, START>PACK, VRAM tile ids
     * 0x00-0x3B read at their signed-$8800 pattern addresses, byte-searched
     * against the raw ROM file): the 80-tile pack_menu.2bpp block sits
     * EXACTLY 1,280 B (80*16) before PackGFX in both ROMs (Gold: found
     * 0x10f31, pack_m 0x11431, delta 0x500; Crystal: found 0x10b16, pack_m
     * 0x11016, delta 0x500 -- identical). Guarded against a same-GB-bank
     * underflow (a real ROM's own bank is 0x4000 B; pack_m sitting within the
     * first 1,280 B of its bank would make `- 1280` read into the PREVIOUS
     * bank's unrelated bytes) -- both measured ROMs land safely inside their
     * bank (Gold offset-in-bank 0x1431, Crystal 0x1016, both > 1280), but a
     * ROM where PackGFX starts within 1,280 B of its own bank's first byte
     * would trip this guard and the PACKMENU block fails closed (0), same
     * "no smaller ROM never proven a fact" posture every other derived offset
     * in this file already carries. */
    case GBSCR_SRC_PACKMENU: {
      if (!gu->pack_m || gu->pack_m < 1280u) return 0u;
      uint32_t off_in_bank = gu->pack_m % 0x4000u;
      if (off_in_bank < 1280u) return 0u;   /* would cross into the previous bank */
      return gu->pack_m - 1280u;
    }
    case GBSCR_SRC_PACK_M:    return gu->pack_m;
    case GBSCR_SRC_PACK_F:    return gu->pack_f;
    /* BACKLOG #125: already-derived offset (rom_gbui.c computes badges + 88
     * tiles at locate()/open_loc() time; 0 on Gold by construction). */
    case GBSCR_SRC_CARDCORNER: return gu->cardcorner;
    default:                  return 0;
  }
}

/* The GbReadFn gbscr_flush() binds every repaint to (U2b item 1): serves
 * rom_gbui_tile()/rom_gbui_glyph()'s reads out of `ctx`'s (a GbscrCache*) `tail`
 * buffer, built ONCE at gbscr_open() time -- no SD card, no FIL, ever, after
 * open() returns. A read whose [off, off+len) is not fully covered by exactly one
 * cached block fails closed (0/false) -- same "the caller's need_mask must cover
 * every src it paints" contract app_arena_acquire() callers already carry for
 * sizing; this is what a host test can drive directly with a synthetic
 * GbscrCache, no ROM file needed. */
bool gbscr_mem_read(void* ctx, uint32_t off, void* buf, uint32_t len) {
  const GbscrCache* c = (const GbscrCache*)ctx;
  if (!c || !c->tail || !buf) return false;
  for (int i = 0; i < c->nblocks; i++) {
    const GbscrBlock* b = &c->blocks[i];
    if (off < b->rom_off) continue;
    uint32_t rel = off - b->rom_off;
    if (rel > b->len || len > b->len - rel) continue;   /* overflow-safe bound check */
    memcpy(buf, c->tail + b->ram_off + rel, len);
    return true;
  }
  return false;
}

/* U2b item 1: which order the extra (need_mask) blocks are copied into the tail
 * cache, right after FONT -- fixed, so the cache-building loop and any test that
 * inspects a GbscrCache agree on layout. Pure data: moved above the tonc/FatFs
 * boundary (U2b/U2c review item 0c) so gbscr_cache_plan() below can use it. */
static const GbScrSrc kCacheOptOrder[13] = {
  GBSCR_SRC_TEXTBOX, GBSCR_SRC_CARDFRAME, GBSCR_SRC_BADGES,
  /* U3: Gen 2's own card additions. */
  GBSCR_SRC_FONTEXTRA, GBSCR_SRC_LEADERS, GBSCR_SRC_CARDGFX,
  GBSCR_SRC_CARDPIC_M, GBSCR_SRC_CARDPIC_F, GBSCR_SRC_STATUSWORD,
  /* U5: Gen 2's own Pack (PACK_F added by the D-Kris fix, review-opus
   * ac9ffc0 -- mutually exclusive with PACK_M at any one open(), same as
   * CARDPIC_M/CARDPIC_F two rows up). */
  GBSCR_SRC_PACKMENU, GBSCR_SRC_PACK_M, GBSCR_SRC_PACK_F,
  /* BACKLOG #125: Crystal's own right-corner block. */
  GBSCR_SRC_CARDCORNER
};
#define GBSCR_CACHE_OPT_N 13

/* Total tail bytes gbscr_open() needs for `need_mask` on generation `gen`:
 * the 2,048-B rom_gbui scan scratch, reused afterward for FONT (always cached)
 * plus every block need_mask names. Exported (U2c) so a caller sizing its own
 * arena-tail request (e.g. the Gen-1 card, on top of its own player-pic bytes)
 * can call the SAME arithmetic gbscr_open_inner() gates on, rather than
 * re-deriving it and risking the two falling out of sync. */
uint32_t gbscr_tail_need(uint8_t gen, uint32_t need_mask, uint32_t opt_mask) {
  uint32_t need = ROM_GBUI_SCRATCH_MIN + gbscr_block_bytes(gen, GBSCR_SRC_FONT);
  /* BACKLOG #128: an opt_mask block's own offset is not knowable here (this
   * runs BEFORE the ROM is located, see gbscr_open_inner()'s own gate) --
   * reserve its worst-case bytes exactly like a need_mask block. A bit set in
   * both masks is counted once (the `|` below), not twice. */
  uint32_t want = need_mask | opt_mask;
  for (int i = 0; i < GBSCR_CACHE_OPT_N; i++)
    if (want & (1u << kCacheOptOrder[i])) need += gbscr_block_bytes(gen, kCacheOptOrder[i]);
  return need;
}

/* U2b/U2c review item 0c: the PURE half of what used to be gbscr_cache_block()'s
 * loop -- decides WHERE each block (FONT, always, then every need_mask block in
 * kCacheOptOrder) lands in the tail cache (rom_off/ram_off/len), with NO I/O at
 * all (gu->read is never called). This is what tests/host_gbscreen_test.c can
 * drive directly with a synthetic RomGbUi (offsets set, no real ROM file needed)
 * -- the shot harness cannot see a shifted-glyph corruption from a bad ram_off,
 * but a host test that recomputes the layout by hand can.
 *
 * `gu` need only have its located offset fields set (gu->font, gu->textbox/
 * frames, gu->cardframe, gu->badges) -- .ok/.read/.ctx are never touched.
 * Returns false (out->nblocks left at whatever was filled before the failure)
 * if a needed block has no located offset (off==0) or size (len==0), or the
 * plan would overrun GBSCR_MAX_BLOCKS -- the same "fail closed" contract the
 * old gbscr_cache_block() loop had, just without the read. */
bool gbscr_cache_plan(uint8_t gen, uint32_t need_mask, uint32_t opt_mask,
                      const RomGbUi* gu, uint32_t tail_len, GbscrCache* out) {
  if (!gu || !out) return false;
  memset(out, 0, sizeof *out);
  uint32_t cursor = 0;

  /* FONT is always cached, first. Required (not optional) -- a ROM that
   * cannot even locate its own font has failed the earlier English-release
   * check already; there is no "skip it" posture for FONT. */
  {
    uint32_t off = gbscr_block_off(gu, gen, GBSCR_SRC_FONT);
    uint32_t len = gbscr_block_bytes(gen, GBSCR_SRC_FONT);
    if (!off || !len || out->nblocks >= GBSCR_MAX_BLOCKS) return false;
    out->blocks[out->nblocks].rom_off = off;
    out->blocks[out->nblocks].ram_off = cursor;
    out->blocks[out->nblocks].len = len;
    out->nblocks++;
    cursor += len;
  }

  /* BACKLOG #128: a bit set in BOTH masks is treated as required (need_mask
   * wins) -- see gbscr_tail_need()'s own comment on this same rule. */
  for (int i = 0; i < GBSCR_CACHE_OPT_N; i++) {
    GbScrSrc src = kCacheOptOrder[i];
    uint32_t bit = 1u << src;
    bool required = (need_mask & bit) != 0;
    bool optional = !required && (opt_mask & bit) != 0;
    if (!required && !optional) continue;

    uint32_t off = gbscr_block_off(gu, gen, src);
    uint32_t len = gbscr_block_bytes(gen, src);
    if (!off || !len) {
      if (optional) continue;   /* BACKLOG #128: skip, don't fail the plan */
      return false;
    }
    if (out->nblocks >= GBSCR_MAX_BLOCKS) {
      if (optional) continue;   /* same "best effort" posture on a full table */
      return false;
    }
    out->blocks[out->nblocks].rom_off = off;
    out->blocks[out->nblocks].ram_off = cursor;
    out->blocks[out->nblocks].len = len;
    out->nblocks++;
    cursor += len;
  }

  (void)tail_len;   /* the caller (gbscr_open_inner) already gated on
                      * gbscr_tail_need() before calling this; a plan never
                      * needs more than sum(len) <= tail_need - SCRATCH_MIN,
                      * always true when the caller's own gate passed */
  return true;
}

/* ---------------------------------------------------------------------------
 * U2c: the Gen-1 player pic pack/unpack pair -- pure arithmetic (no tonc/
 * FatFs), moved up from the impure half below (minor, U2c review) so
 * tests/host_gbscreen_test.c can exercise the pack format directly instead
 * of only through the shipped decode path. `px` is gb_sprite_gen1_buf()'s
 * own output shape: index 0..3 per pixel, row-major, stride `w` -- NOT the
 * ROM's own bit-plane tile format. This module's OWN pack/unpack pair (never
 * need to match the ROM's layout, since this code both writes and reads it):
 * 4 pixels/byte, 2 bits each, LSB-first (leftmost column in the low bits), 2
 * bytes per tile ROW (8 px), 16 B/tile -- GBSCR_PIC_PACKED_BYTES for the
 * full 7x7 grid. `tiles_w`/`tiles_h` (1..7) bound which of the 49 tile slots
 * actually get real data; any tile beyond the decoded grid (never happens
 * for a 7x7 Gen-1 pic, but Slowbro-sized smaller pics exist in principle)
 * stays zeroed (index 0, lightest) on pack, and unpack naturally reads back
 * 0 there too. */
void gbscr_pack_pic(const uint8_t* px, int w, int h, int tiles_w, int tiles_h, uint8_t* out) {
  memset(out, 0, GBSCR_PIC_PACKED_BYTES);
  if (tiles_w > 7) tiles_w = 7;
  if (tiles_h > 7) tiles_h = 7;
  for (int ty = 0; ty < tiles_h; ty++) {
    for (int tx = 0; tx < tiles_w; tx++) {
      uint8_t* td = out + (ty * 7 + tx) * 16;
      for (int ry = 0; ry < 8; ry++) {
        int py = ty * 8 + ry;
        uint8_t b0 = 0, b1 = 0;
        if (py < h) {
          for (int cx = 0; cx < 4; cx++) {
            int pxx = tx * 8 + cx;
            uint8_t v = (pxx < w) ? (uint8_t)(px[py * w + pxx] & 3u) : 0u;
            b0 = (uint8_t)(b0 | (v << (cx * 2)));
          }
          for (int cx = 0; cx < 4; cx++) {
            int pxx = tx * 8 + 4 + cx;
            uint8_t v = (pxx < w) ? (uint8_t)(px[py * w + pxx] & 3u) : 0u;
            b1 = (uint8_t)(b1 | (v << (cx * 2)));
          }
        }
        td[ry * 2 + 0] = b0;
        td[ry * 2 + 1] = b1;
      }
    }
  }
}

/* The exact inverse of gbscr_pack_pic(): reads back the 2-bit index at pixel
 * (px_x, px_y) of the tiles_w x tiles_h grid `packed` describes. Out-of-range
 * coordinates (>= tiles_w*8 or >= tiles_h*8) return 0 (same "lightest" value
 * pack's own zero-fill leaves there) rather than reading past the buffer --
 * host_gbscreen_test.c's pack/unpack round trip is the one caller so far. */
uint8_t gbscr_unpack_pic_px(const uint8_t* packed, int tiles_w, int tiles_h, int px_x, int px_y) {
  if (tiles_w > 7) tiles_w = 7;
  if (tiles_h > 7) tiles_h = 7;
  if (px_x < 0 || px_y < 0 || px_x >= tiles_w * 8 || px_y >= tiles_h * 8) return 0;
  int tx = px_x / 8, ty = px_y / 8, cx = px_x % 8, ry = px_y % 8;
  const uint8_t* td = packed + (uint32_t)(ty * 7 + tx) * 16u;
  uint8_t b = td[ry * 2 + (cx >= 4 ? 1 : 0)];
  int shift = (cx % 4) * 2;
  return (uint8_t)((b >> shift) & 3u);
}

/* ===========================================================================
 * Everything below needs tonc/FatFs: ROM I/O (gbscr_open/close) and the VRAM
 * blit (gbscr_flush). Stubbed out under PDNA_GBSCREEN_HOST_TEST so the pure
 * half above still compiles/links on the PC.
 * =========================================================================== */
#ifndef PDNA_GBSCREEN_HOST_TEST

#define GBSCR_BLANK_COLOR RGB15(31, 31, 31)   /* DMG's own lightest shade (0xF8) */

static const char* const kReasonNoRom   = PDNA_GBSCR_REASON_NO_ROM;
static const char* const kReasonNoStack = PDNA_GBSCR_REASON_NO_STACK;
/* D7 (review) + BACKLOG #79: shortened to <=24 chars so it fits the plain
 * page's single title line (gbtr_plain_render's `header`) without clipping;
 * the longer detail (bad ROM / wrong game / non-English release) lives only
 * in the triple-logger call sites below, not on screen. D2 fix (U2c 2nd
 * re-verify): now lives on its OWN second line (`header2`), not appended to
 * the title -- see PDNA_GBTR_FALLBACK_TITLE/GBTR_HEADER2_MAXW (pdna_layout.h). */
static const char* const kReasonOpen    = PDNA_GBSCR_REASON_OPEN;
static const char* const kReasonOpenDetail = PDNA_GBSCR_REASON_OPEN_DETAIL;
static const char* const kReasonBadGen  = PDNA_GBSCR_REASON_BAD_GEN;
static const char* const kReasonNoTail  = PDNA_GBSCR_REASON_NO_TAIL;
#ifndef PDNA_DELTA
/* BACKLOG #148: gb_scan_guard.h stop reasons for gbscr_open_inner()'s widened
 * scan (SD leg only -- the delta leg has no guard, no SD, nothing to cancel). */
static const char* const kReasonCancelled = PDNA_GBSCR_REASON_CANCELLED;
static const char* const kReasonTimedOut  = PDNA_GBSCR_REASON_TIMED_OUT;
static const char* const kReasonReadErr   = PDNA_GBSCR_REASON_READ_ERR;

/* F4 (BACKLOG #148 review-opus fix pass): a guard stop can happen either during
 * rom_gbui_open_loc()'s own scan OR during the cache-fill reads right after it
 * (gu->read/gu->ctx stay bound to the SAME `io` on success, so a late B/timeout/
 * read-error during cache-fill is just as real a guard stop as one during the
 * scan) -- both sites map `io.g.stop` through this SAME switch so a cache-fill
 * stop is no longer misreported as the generic kReasonOpen ("could not open the
 * ROM"), which it was not: the ROM opened fine, something stopped the guard
 * afterward. An un-stopped failure (gbscr_cache_plan()'s own pure logic
 * refusing, no read ever attempted) correctly falls through to kReasonOpen via
 * the `default` case, since `io.g.stop` is still GB_SCAN_OK then. No new stack:
 * one `uint8_t` parameter, inlines trivially. */
static const char* gbscr_stop_reason(uint8_t stop) {
  switch (stop) {
    case GB_SCAN_STOP_CANCEL:   return kReasonCancelled;
    case GB_SCAN_STOP_TIMEOUT:  return kReasonTimedOut;
    case GB_SCAN_STOP_READ_ERR: return kReasonReadErr;
    default:                    return kReasonOpen;
  }
}
#endif
#ifdef PDNA_DELTA
/* BACKLOG #98 D2: distinct fallback-page reasons for the two fused_gb_rom()
 * failure modes fused_gb_lookup_failed_reason() can now report that
 * kReasonNoRom used to swallow indistinguishably from "nothing fused at all". */
static const char* const kReasonAmbiguousRom = PDNA_GBSCR_REASON_AMBIGUOUS_ROM;
static const char* const kReasonOrphanedRom  = PDNA_GBSCR_REASON_ORPHANED_ROM;
#endif

#ifndef PDNA_DELTA
/* ---- SD build: FIL-backed I/O, the /PokeDNA/gbui<gen>.loc cache -----------
 * BACKLOG #148: the plain, unguarded gbscr_sd_read() shim that used to live
 * here (seek+read, nothing else) is gone -- gb_art_source.h's gb_art_read()
 * (via gb_art_io.h) does the same seek+read AND the cancel/timeout/read-error
 * latch, so every RomGbUi open in this file goes through that instead of a
 * second, unguarded copy. gbscr_loc_path/load_loc/save_loc/resolve_path below
 * stay duplicated from gb_art_source.c's own gbart<gen>.loc equivalents --
 * different cache files, different generation entirely (this module's .loc
 * describes rom_gbui.c's UI-tile tables, not rom_gbsprite.c's mon tables). */
static void gbscr_loc_path(uint8_t gen, char* out, int cap) {
  siprintf(out, "%.*s/gbui%u.loc", cap - 11, PDNA_DIR, (unsigned)gen);
}

static bool gbscr_load_loc(uint8_t gen, RomGbUiLoc* out) {
  char path[40];
  gbscr_loc_path(gen, path, (int)sizeof path);
  FIL f; UINT br = 0;
  if (f_open(&f, path, FA_READ) != FR_OK) return false;
  FRESULT fr = f_read(&f, out, (UINT)sizeof *out, &br);
  f_close(&f);
  return fr == FR_OK && br == sizeof *out;
}

/* `rom`/`rom_path`: the ROM file the caller holds open; a refused write can re-mount the card under it. */
static void __attribute__((noinline)) gbscr_save_loc(uint8_t gen, const RomGbUiLoc* loc, FIL* rom, const char* rom_path) {
  if (!app_can_edit()) return;                 /* Everdrive/read-only: don't even try */
  char path[40];
  gbscr_loc_path(gen, path, (int)sizeof path);
  if (!sf_cache_write(path, loc, (uint32_t)sizeof *loc, rom, rom_path)) pdna_gen12_ro_revive();
}

static bool gbscr_resolve_path(uint8_t gen, char* out, int cap) {
  const char* reg = app_gb_rom_path(gen);
  if (reg && reg[0]) {
    int i = 0; for (; reg[i] && i < cap - 1; i++) out[i] = reg[i]; out[i] = 0;
    return true;
  }
  if (app_current_save_is_gb()) return gb_rom_path_beside(app_current_save_path(), gen, out, cap);
  return false;
}
#endif /* !PDNA_DELTA */

/* U2b/U2c review item 0c: the plan (WHERE each block goes) now lives in the
 * pure gbscr_cache_plan() above the tonc/FatFs boundary; this loop performs
 * ONLY the I/O (the actual `gu->read()` into `tail`) against a plan already
 * computed. Returns false (and leaves `cache` at whatever the plan filled,
 * matching the old gbscr_cache_block() loop's own partial-fill behaviour) on
 * a short/failed read for any planned block. */
static bool gbscr_cache_fill(RomGbUi* gu, const GbscrCache* plan, uint8_t* tail,
                             GbscrCache* cache) {
  cache->tail = tail;
  cache->nblocks = plan->nblocks;
  for (int i = 0; i < plan->nblocks; i++) {
    cache->blocks[i] = plan->blocks[i];
    if (!gu->read(gu->ctx, plan->blocks[i].rom_off, tail + plan->blocks[i].ram_off,
                  plan->blocks[i].len))
      return false;
  }
  return true;
}

/* The ONE fused leg, shared by the delta build and the cart build's fused-first path (B524-H1).
 * #62's own posture (fused corpus is immutable for the whole run): no EWRAM
   * loc cache here -- this slice's memory budget forbids any new EWRAM static
   * beyond gb_scale_mode. So a known ROM is opened from its built-in places
   * (B569, rom_gbui_open_known) and any other one is scanned at each entry.
   * The known try has returned before the scan is entered. BACKLOG #148: `tail_len` (not ROM_GBUI_SCRATCH_MIN) here too, for
   * the same reason as the SD leg above -- the whole caller-lent tail is free
   * scan scratch before gbscr_cache_plan/_fill() ever touch it. This leg has no
   * FIL, no guard and no progress screen (cart-space reads never block).
 * Returns false (gs left half-filled: the caller re-zeroes it) when the fused slice is no usable Game Boy ROM. */
static bool __attribute__((noinline)) gbscr_open_fused(uint8_t gen, GbScreen* gs, uint8_t* tail,
                                                       uint32_t tail_len, uint32_t need_mask,
                                                       uint32_t opt_mask, const FusedGbSlice* slice) {
  int ok = rom_gbui_open_known(&gs->gu, fused_gb_slice_read, (void*)slice, slice->size, tail, tail_len) ||
           rom_gbui_open(&gs->gu, fused_gb_slice_read, (void*)slice, slice->size, tail, tail_len);
  if (!ok || (uint8_t)gs->gu.gen != gen) return false;
  GbscrCache plan;
  return gbscr_cache_plan(gen, need_mask, opt_mask, &gs->gu, tail_len, &plan) &&
         gbscr_cache_fill(&gs->gu, &plan, tail, &gs->cache);
}

/* D1 fix (U2a review): the stack-room gate must run BEFORE this function's own
 * frame exists, not from inside it -- gating from inside measures the room LEFT
 * UNDER the frame, not the room the frame itself needs, which on the artless/SD
 * build's Settings path always under-counts by exactly this frame's own size and
 * so ALWAYS refuses on real hardware. `gbscr_open()` below is the thin gate;
 * this is the renamed original body, unchanged in that respect.
 *
 * U2b item 1: the 2,048-B rom_gbui scan scratch is no longer a local array here
 * (that was this frame's single biggest cost) -- it is the FIRST 2,048 B of the
 * caller-owned `tail` buffer, reused for the RAM tile cache once the scan is
 * done with it (rom_gbui_open_loc() returns before this function touches `tail`
 * again). `rom_path` also drops off this frame (GbScreen no longer stores a
 * path at all -- the FIL/fused slice is never reopened after this call, see
 * gbscr_flush()'s own note), leaving FIL + RomGbUiLoc + a couple of locals. */
static bool __attribute__((noinline)) gbscr_open_inner(uint8_t gen, GbScreen* gs,
                                                        uint8_t* tail, uint32_t tail_len,
                                                        uint32_t need_mask, uint32_t opt_mask,
                                                        const char** reason) {
  memset(gs, 0, sizeof *gs);
  gs->gen = gen;

  if (!tail || tail_len < gbscr_tail_need(gen, need_mask, opt_mask)) {
    if (reason) *reason = kReasonNoTail;
    return false;
  }

#ifndef PDNA_DELTA
  /* B524-H1: a fused ROM of this generation (title-checked against the registered SD ROM) is read FIRST,
   * in place, with no FIL and no card I/O; any miss (or a failed open of it) falls through to the SD. */
  { FusedGbSlice fs;
    if (gb_art_fused_slice(gen, &fs) && gbscr_open_fused(gen, gs, tail, tail_len, need_mask, opt_mask, &fs)) {
      gs->ok = true;                 /* B553: the early return used to skip the shared tail below, leaving the screen */
      gbscr_mark_all_dirty(gs);      /* "not ok" and clean: a fused-ROM Gen-1 map view never drew */
      return true;
    }
    memset(gs, 0, sizeof *gs); gs->gen = gen; }
  char path[GB_ROM_PATH_MAX];
  if (!gbscr_resolve_path(gen, path, (int)sizeof path)) { if (reason) *reason = kReasonNoRom; return false; }

  FIL fil;
  memset(&fil, 0, sizeof fil);
  if (f_open(&fil, path, FA_READ) != FR_OK) { if (reason) *reason = kReasonOpen; return false; }
  FSIZE_t fsz = f_size(&fil);
  uint32_t sz = (fsz > (FSIZE_t)0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)fsz;

  /* BACKLOG #148: the scan (and, since gu->read/ctx stay bound to `io` after a
   * successful open, the cache-fill reads right below) run through the SAME
   * cancel(B)/60-s-timeout/read-error guard gb_art_source.c's own registration
   * scan uses, via gb_art_io.h's GbArtIo + gb_art_read(). `ui`/`io` are ordinary
   * locals on THIS frame -- gone the moment this function returns, exactly like
   * the old bare `fil` ctx was, and gbscr_flush()'s own local RomGbUi copy
   * already rebinds .read/.ctx to gbscr_mem_read before ever using them again
   * (see that function's own comment), so nothing outlives this call.
   *
   * `tail_len` (not ROM_GBUI_SCRATCH_MIN) is the scan window: gbscr_cache_plan/
   * _fill() below only ever write into `tail` AFTER this call returns (starting
   * at `tail + ROM_GBUI_SCRATCH_MIN`, see gbscr_cache_plan()'s own plan and the
   * file header's U2b item-1 note), so every byte of the tail_len the caller
   * lent is free scan scratch here -- widening the window cannot clobber
   * anything the plan will read later. RomGbUi itself keeps no pointer into
   * `scratch` past this one call: rom_gbui.c's `Scan` (the struct that actually
   * holds `scratch`/`scratch_len`) is a plain LOCAL inside rom_gbui_open()/
   * rom_gbui_open_loc(), never copied onto RomGbUi, and rom_gbui.h's own
   * rom_gbui_open() doc comment says the scratch "may be released or reused
   * immediately afterward" -- confirmed by reading rom_gbui.c, not assumed. */
  GbRegUi ui = { gen, 0 };
  GbArtIo io;
  gb_art_io_init(&io, &fil, sz, gb_reg_progress, &ui, GB_ART_LOC_UI, true);
  /* B569: a known ROM's built-in places first, through the same guard; only a miss loads the .loc and goes on as
   * before. A guard stop in the known try stays latched, so the open below is refused at its first read and ends with
   * that stop's own reason. */
  int ok = rom_gbui_open_known(&gs->gu, gb_art_read, &io, sz, tail, tail_len);
  const bool known = ok != 0;
  RomGbUiLoc loc;
  bool have_loc = false;
  if (!known) {
    have_loc = gbscr_load_loc(gen, &loc);
    ok = rom_gbui_open_loc(&gs->gu, gb_art_read, &io, sz, tail, tail_len, have_loc ? &loc : 0);
  }
  if (!ok || (uint8_t)gs->gu.gen != gen) {
    f_close(&fil);
    if (reason) *reason = gbscr_stop_reason(io.g.stop);
    return false;
  }
  /* D5 fix (U2a review): the old condition here (`!have_loc || id_hash/size
   * mismatch`) never healed a REJECTED loc -- rom_gbui_open_loc() also falls
   * back to a full scan on a `check`/gen/revalidate failure inside a
   * bit-rotted loc that still matches id_hash/size, so that file would fail
   * the SAME way on every future open forever. Always derive `fresh` from
   * this open's own successful result and rewrite unless it is BYTE-IDENTICAL
   * to what was loaded -- a genuine cache hit never touches the card.
   * B569: a known hit needs no .loc at all. */
  if (!known) {
    RomGbUiLoc fresh;
    rom_gbui_save_loc(&gs->gu, &fresh);
    if (!have_loc || memcmp(&fresh, &loc, sizeof fresh) != 0) gbscr_save_loc(gen, &fresh, &fil, path);
  }

  /* U2b item 1 / U2c review 0c: plan (pure) then fill (I/O) FONT + every
   * need_mask block into `tail`, reusing the SAME bytes the scan scratch above
   * just finished with, then close the FIL -- gbscr_flush() never reopens it.
   * gu->read/gu->ctx are still bound to `fil` here (rom_gbui_open_loc() left
   * them that way on success). */
  GbscrCache plan;
  bool cok = gbscr_cache_plan(gen, need_mask, opt_mask, &gs->gu, tail_len, &plan) &&
             gbscr_cache_fill(&gs->gu, &plan, tail, &gs->cache);
  f_close(&fil);
  /* F4: a guard stop DURING cache-fill (B held late, timeout, a read error) is
   * just as real as one during the scan above -- gu->read/ctx are still bound
   * to this same `io` here (rom_gbui_open_loc() left them that way on
   * success), so io.g.stop reflects EITHER phase. The .loc written above
   * stays valid either way: it describes tables that were genuinely located
   * before this fill ever ran. */
  if (!cok) { if (reason) *reason = gbscr_stop_reason(io.g.stop); return false; }
#else
  const uint8_t* base; uint32_t size;
  if (!fused_gb_rom(gen, &base, &size)) {
    /* BACKLOG #98 D2: say WHY, not just THAT -- an orphaned active save or a
     * genuinely ambiguous fused directory are both actionable ("open the picker
     * and choose a save" / "this save was never fused with a ROM"), unlike the
     * generic kReasonNoRom ("no ROM registered" -- implies nothing is fused at
     * all, which is misleading when something IS fused, just not resolvably). */
    if (reason) {
      switch (fused_gb_lookup_failed_reason()) {
        case FUSED_GB_FAIL_AMBIGUOUS:    *reason = kReasonAmbiguousRom; break;
        case FUSED_GB_FAIL_ORPHANED:     *reason = kReasonOrphanedRom;  break;
        case FUSED_GB_FAIL_GEN_MISMATCH: *reason = kReasonOrphanedRom;  break;
        default:                         *reason = kReasonNoRom;       break;
      }
    }
    return false;
  }
  FusedGbSlice slice = { base, size };
  if (!gbscr_open_fused(gen, gs, tail, tail_len, need_mask, opt_mask, &slice)) { if (reason) *reason = kReasonOpen; return false; }
#endif

  gs->ok = true;
  gbscr_mark_all_dirty(gs);
  return true;
}

/* The thin gate (D1): validates `gen` and checks the stack-room budget BEFORE
 * gbscr_open_inner()'s own frame is ever allocated, then tail-calls into it.
 * Both refusal branches leave `gs` zeroed with `gs->gen` set, same observable
 * state gbscr_open_inner() used to leave on the same refusals. */
/* B567 f4-1: a sign that the app is working while a view scans the ROM. The busy box's look, drawn once; the view's first
 * paint covers the whole screen, and every refusal path clears it before its own message. */
void gbscr_loading(void) {
  ui_clear();
  ui_panel(PDNA_BUSY_PANEL_X, PDNA_BUSY_PANEL_Y, PDNA_BUSY_PANEL_W, PDNA_BUSY_PANEL_H, UI_PANEL, UI_WARN);
  ui_text(PDNA_BUSY_TEXT_X, 80, UI_WARN, PDNA_GB_LOADING);
}

bool __attribute__((noinline)) gbscr_open(uint8_t gen, GbScreen* gs, uint8_t* tail,
                                          uint32_t tail_len, uint32_t need_mask,
                                          uint32_t opt_mask, const char** reason) {
  if (reason) *reason = 0;
  if (!gs) return false;
  if (gen != PDNA_GEN1 && gen != PDNA_GEN2) {
    memset(gs, 0, sizeof *gs);
    gs->gen = gen;
    if (reason) *reason = kReasonBadGen;
    return false;
  }
  if (!pdna_origin_art_stack_room(PDNA_GB_UI_NEED)) {
    memset(gs, 0, sizeof *gs);
    gs->gen = gen;
    if (reason) *reason = kReasonNoStack;
    return false;
  }
  return gbscr_open_inner(gen, gs, tail, tail_len, need_mask, opt_mask, reason);
}

/* BACKLOG #128: see the header's own doc comment. Pure lookup (no I/O) --
 * mirrors gbscr_cache_plan()'s own "offset 0 means the block was skipped"
 * rule via gbscr_block_off() rather than re-scanning gs->cache.blocks[]. */
bool gbscr_has_block(const GbScreen* gs, GbScrSrc src) {
  if (!gs || !gs->ok) return false;
  return gbscr_block_off(&gs->gu, gs->gen, src) != 0;
}

/* U2b item 3: config.cfg NOW, iff gb_scale_mode changed during this `gs`'s
 * visit -- see the header's own doc comment for the full contract. */
void gbscr_persist_mode(GbScreen* gs) {
  if (!gs || !gs->scale_dirty) return;
  gs->scale_dirty = false;
  app_cfg_save();
}

void gbscr_close(GbScreen* gs) {
  if (!gs) return;
  gbscr_persist_mode(gs);
  gs->ok = false;   /* no persistent handle to release -- see the header's own note */
}

/* ---------------------------------------------------------------------------
 * U2c: the Gen-1 player pic -- rendering half. gbscr_pack_pic()/
 * gbscr_unpack_pic_px() (the actual pack/unpack pair) moved to the pure
 * section above this file's tonc/FatFs boundary (minor, U2c review) so
 * tests/host_gbscreen_test.c can round-trip them directly; only the RGB15
 * shade lookup GBSCR_SRC_PIC's renderer needs stays here. Same DMG ramp
 * rom_gbui.c's own (static, not exported) DMG_SHADE uses -- duplicated here
 * rather than exported across a module boundary for four uint16_t.
 * --------------------------------------------------------------------------- */
#define GBSCR_PIC_GB8_TO_RGB15(v) ((uint16_t)((((v) >> 3) & 0x1Fu) | \
                                    ((((v) >> 3) & 0x1Fu) << 5) | ((((v) >> 3) & 0x1Fu) << 10)))
static const uint16_t kGbscrPicShade[4] = {
  GBSCR_PIC_GB8_TO_RGB15(0xF8), GBSCR_PIC_GB8_TO_RGB15(0xA8),
  GBSCR_PIC_GB8_TO_RGB15(0x58), GBSCR_PIC_GB8_TO_RGB15(0x10)
};

bool gbscr_decode_pic_gen1(GbScreen* gs, uint8_t* buf, uint32_t buf_len) {
  if (!gs || !gs->ok || gs->gen != PDNA_GEN1 || !gs->gu.playerpic) return false;
  if (!buf || buf_len < GBSCR_PIC_TAIL_BYTES) return false;

  uint8_t* pic_out = buf;
  uint8_t* px = buf + GBSCR_PIC_PACKED_BYTES;
  uint8_t* work = px + GB_SPRITE_MAX_PX;
  GbSpriteInfo info;
  GbSpriteErr err;

#ifndef PDNA_DELTA
  FusedGbSlice fslice;   /* B524-H1: the fused ROM first, same pick as the open */
  if (gb_art_fused_slice(gs->gen, &fslice)) {
    err = gb_sprite_gen1_buf(px, work, fused_gb_slice_read, &fslice, gs->gu.playerpic, &info);
    if (err == GB_SPRITE_OK) goto have_pic;
  }
  char path[GB_ROM_PATH_MAX];
  if (!gbscr_resolve_path(gs->gen, path, (int)sizeof path)) return false;
  FIL fil;
  memset(&fil, 0, sizeof fil);
  if (f_open(&fil, path, FA_READ) != FR_OK) return false;
  /* BACKLOG #148: gbscr_sd_read() is gone -- this is a single already-known-
   * offset read (gs->gu.playerpic), not a scan, so no progress/timeout (same
   * silent-fetch shape gb_art_source.c itself uses for its own per-fetch
   * reads: fn=0, limited=false). */
  FSIZE_t fsz = f_size(&fil);
  uint32_t sz = (fsz > (FSIZE_t)0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)fsz;
  GbArtIo io;
  gb_art_io_init(&io, &fil, sz, 0, 0, GB_ART_LOC_UI, false);
  err = gb_sprite_gen1_buf(px, work, gb_art_read, &io, gs->gu.playerpic, &info);
  f_close(&fil);
#else
  const uint8_t* base; uint32_t size;
  if (!fused_gb_rom(gs->gen, &base, &size)) return false;
  FusedGbSlice slice = { base, size };
  err = gb_sprite_gen1_buf(px, work, fused_gb_slice_read, &slice, gs->gu.playerpic, &info);
#endif
  if (err != GB_SPRITE_OK) return false;
#ifndef PDNA_DELTA
have_pic:
#endif
  if (info.wt < 1 || info.wt > 7 || info.ht < 1 || info.ht > 7) return false;

  gbscr_pack_pic(px, info.w, info.h, info.wt, info.ht, pic_out);
  gs->cache.pic = pic_out;
  return true;
}

/* One cell's 8x8 RGB15 pixels, looked up through `local` (a RomGbUi copy whose
 * .ctx/.read the caller has just rebound to gs->cache, the RAM tile bank --
 * U2b item 1, never a live FIL/FusedGbSlice any more). BLANK
 * never touches the ROM at all. */
static bool gbscr_tile_pixels(const GbScreen* gs, RomGbUi* local, int idx, uint16_t out[64]) {
  GbScrSrc s = (GbScrSrc)gs->src[idx];
  uint8_t v = gs->map[idx];
  uint16_t tv = (uint16_t)(v + (s == GBSCR_SRC_MAPTILES_HI ? 256u : 0u));   /* P472-Z1-A: MAPTILES_HI = the upper 256 tiles */
  switch (s) {
    case GBSCR_SRC_FONT:
      return rom_gbui_glyph(local, v, out) != 0;
    case GBSCR_SRC_TEXTBOX:
      /* Gen 1: RomGbUi.textbox (G1-T, 2bpp). Gen 2 has no separate "textbox"
       * field -- its own text-box frames are RomGbUi.frames (G2-R, 1bpp). Raw
       * linear index (grid 0,0): neither block's exact 2D shape is load-
       * bearing for this shell -- U2b's card uses CARDFRAME's own documented
       * relative offsets instead. */
      if (gs->gen == PDNA_GEN1) return rom_gbui_tile(local, local->textbox, v, 2, 0, 0, 0, out) != 0;
      return rom_gbui_tile(local, local->frames, v, 1, 0, 0, 0, out) != 0;
    case GBSCR_SRC_CARDFRAME:
      return rom_gbui_tile(local, local->cardframe, v, 2, 0, 0, 0, out) != 0;
    case GBSCR_SRC_BADGES:
      return rom_gbui_tile(local, local->badges, v, 2, 0, 0, 0, out) != 0;
    /* U3: Gen 2's own card blocks -- plain rom_gbui_tile() reads, like BADGES
     * above (no special codec). CARDPIC_M/F pass the 5x7 grid + the located
     * cardpic_colmajor flag so rom_gbui_tile() applies Crystal's own column-
     * major reorder (Gold's cardpic_m is row-major, grid_w/grid_h make that a
     * no-op transform either way -- rom_gbui_tile only reorders when
     * `colmajor` is true). */
    case GBSCR_SRC_FONTEXTRA:
      return rom_gbui_tile(local, local->fontextra, v, 2, 0, 0, 0, out) != 0;
    case GBSCR_SRC_LEADERS:
      return rom_gbui_tile(local, local->leaders, v, 2, 0, 0, 0, out) != 0;
    case GBSCR_SRC_CARDGFX:
      return rom_gbui_tile(local, local->cardgfx, v, 2, 0, 0, 0, out) != 0;
    case GBSCR_SRC_CARDPIC_M:
      return rom_gbui_tile(local, local->cardpic_m, v, 2, 5, 7, local->cardpic_colmajor, out) != 0;
    case GBSCR_SRC_CARDPIC_F:
      return rom_gbui_tile(local, local->cardpic_f, v, 2, 5, 7, local->cardpic_colmajor, out) != 0;
    case GBSCR_SRC_STATUSWORD: {
      /* BACKLOG #126a: one derivation, not two -- gbscr_block_off() (the one
       * the D11 host test pins) used to be reimplemented here inline; now
       * this case just calls it, so a future change to the leaders-96
       * offset can never drift between the two copies again. */
      uint32_t off = gbscr_block_off(local, gs->gen, GBSCR_SRC_STATUSWORD);
      return rom_gbui_tile(local, off, v, 2, 0, 0, 0, out) != 0;
    }
    /* U5: PACKMENU's own located offset (derived from pack_m, see
     * gbscr_block_off()'s comment) -- re-derived here rather than cached,
     * same idiom STATUSWORD already uses one case above. PACK_M reads the
     * cached 60-tile block directly: `v` is the caller's own
     * pocket_rom_index*15 + local_tile(0..14) (pdna_gbpack.c's job). */
    case GBSCR_SRC_PACKMENU: {
      uint32_t off = 0u;
      if (local->pack_m && local->pack_m >= 1280u &&
          (local->pack_m % 0x4000u) >= 1280u)
        off = local->pack_m - 1280u;
      return rom_gbui_tile(local, off, v, 2, 0, 0, 0, out) != 0;
    }
    case GBSCR_SRC_PACK_M:
      return rom_gbui_tile(local, local->pack_m, v, 2, 0, 0, 0, out) != 0;
    case GBSCR_SRC_PACK_F:
      return rom_gbui_tile(local, local->pack_f, v, 2, 0, 0, 0, out) != 0;
    /* BACKLOG #125: single-tile block, plain rom_gbui_tile() read like BADGES. */
    case GBSCR_SRC_CARDCORNER:
      return rom_gbui_tile(local, local->cardcorner, v, 2, 0, 0, 0, out) != 0;
    case GBSCR_SRC_PIC:
      /* U2c: the Gen-1 player pic -- a separate compressed codec
       * (gb_sprite_gen1), decoded once by gbscr_decode_pic_gen1() into
       * gs->cache.pic (OUR OWN packed format, not a rom_gbui_tile() block).
       * `v` is the tile index (0..48, row-major over the 7x7 grid) gbscr_cell
       * was given. No cache.pic (never decoded, or Gen 2) or an out-of-range
       * tile falls through to the same flat BLANK every other unavailable
       * src uses. */
      if (gs->cache.pic && v < GBSCR_PIC_TILES) {
        const uint8_t* td = gs->cache.pic + (uint32_t)v * 16u;
        for (int ry = 0; ry < 8; ry++) {
          uint8_t b0 = td[ry * 2 + 0], b1 = td[ry * 2 + 1];
          for (int cx = 0; cx < 4; cx++) out[ry * 8 + cx] = kGbscrPicShade[(b0 >> (cx * 2)) & 3u];
          for (int cx = 0; cx < 4; cx++) out[ry * 8 + 4 + cx] = kGbscrPicShade[(b1 >> (cx * 2)) & 3u];
        }
        return true;
      }
      for (int i = 0; i < 64; i++) out[i] = GBSCR_BLANK_COLOR;
      return true;
    case GBSCR_SRC_MAPTILES:
    case GBSCR_SRC_MAPTILES_HI:
      /* BACKLOG #91 M1: raw GB planar 2bpp, the SAME bit layout/shade ramp
       * rom_gbui_tile()'s own bpp==2 case uses (rom_gbui.c: bit = 7-x, idx =
       * lo-bit | hi-bit<<1, DMG_SHADE) -- duplicated inline rather than
       * routed through rom_gbui_tile() because these tiles are not a
       * rom_gbui-located block (no gu->read/ctx bound to them at all; they
       * live in gs->cache.maptiles, a caller-owned buffer this shell never
       * reads through gbscr_mem_read()). `v` out of range or no cache set
       * falls through to flat BLANK, same posture as GBSCR_SRC_PIC above. */
      if (gs->cache.maptiles && tv < gs->cache.maptiles_n) {
        const uint8_t* td = gs->cache.maptiles + (uint32_t)tv * 16u;
        /* M1-G2 (BACKLOG #91) colour, design §7.8: `idx` (the function
         * parameter, this cell's own GBSCR_COLS*GBSCR_ROWS index) selects
         * which caller-supplied palette this MAPTILES cell paints with, iff
         * BOTH maptiles_pal and maptiles_palidx are set; otherwise fall back
         * to the fixed grey ramp, exactly as before -- the ONLY change this
         * slice makes to any GbScrSrc case. `cell_pal` is captured here
         * (outside the pixel loop, where the inner `idx` below is the PIXEL
         * colour index 0-3, a different, intentionally shadowing name that
         * predates this change) so the two never get confused. */
        const uint16_t* cell_pal = 0;
        if (gs->cache.maptiles_pal && gs->cache.maptiles_palidx) {
          uint8_t slot = gs->cache.maptiles_palidx[idx];
          cell_pal = gs->cache.maptiles_pal + (uint32_t)slot * 4u;
        }
        for (int ry = 0; ry < 8; ry++) {
          uint8_t lo = td[ry * 2], hi = td[ry * 2 + 1];
          for (int cx = 0; cx < 8; cx++) {
            int b = 7 - cx;
            uint8_t pidx = (uint8_t)(((lo >> b) & 1u) | (((hi >> b) & 1u) << 1));
            out[ry * 8 + cx] = cell_pal ? cell_pal[pidx] : kGbscrPicShade[pidx];
          }
        }
        return true;
      }
      for (int i = 0; i < 64; i++) out[i] = GBSCR_BLANK_COLOR;
      return true;
    case GBSCR_SRC_BLANK:
    default:
      for (int i = 0; i < 64; i++) out[i] = GBSCR_BLANK_COLOR;
      return true;
  }
}

static void blit_1to1(int cx, int cy, const uint16_t tile[64]) {
  int ox = GBSCR_ORIGIN_X + cx * 8, oy = GBSCR_ORIGIN_Y + cy * 8;
  for (int r = 0; r < 8; r++) {
    u16* row = &vid_mem[(unsigned)(oy + r) * 240u + (unsigned)ox];
    for (int c = 0; c < 8; c++) row[c] = tile[r * 8 + c];
  }
}

/* Stretched blit: x uses the period-2 shift/mask formula directly (exact,
 * division-free); y uses the precomputed gbscr_y_dst0/gbscr_y_dst_count tables
 * above (also division-free) -- no runtime division anywhere in this loop. */
static void blit_stretched(int cx, int cy, const uint16_t tile[64]) {
  int sx0 = cx * 8;
  for (int ly = 0; ly < 8; ly++) {
    int sy = cy * 8 + ly;
    int dy0 = gbscr_y_dst0[sy], dyn = gbscr_y_dst_count[sy];
    const uint16_t* trow = &tile[ly * 8];
    for (int dyi = 0; dyi < dyn; dyi++) {
      u16* row = &vid_mem[(unsigned)(dy0 + dyi) * 240u];
      for (int lx = 0; lx < 8; lx++) {
        int s = sx0 + lx;
        int g = s >> 1, p = s & 1;
        int dx0 = 3 * g + (p ? 1 : 0), dxn = p ? 2 : 1;
        for (int dxi = 0; dxi < dxn; dxi++) row[dx0 + dxi] = trow[lx];
      }
    }
  }
}

/* D9 (U2c review): a screen-owned override for the shell's base legend --
 * see gbscr_set_legend()'s own header doc comment for the contract. */
void gbscr_set_legend(GbScreen* gs, const char* const lines[4]) {
  if (!gs) return;
  for (int i = 0; i < 4; i++) gs->legend[i] = lines ? lines[i] : 0;
}

static bool gbscr_legend_overridden(const GbScreen* gs) {
  return gs && (gs->legend[0] || gs->legend[1] || gs->legend[2] || gs->legend[3]);
}

/* D9 (U2c review) footnote: the 40-px side bar's own claimed "room to spare"
 * was never actually true past ~36 px of text -- a bare ui_ptext() draws past
 * GBSCR_ORIGIN_X (40) and the canvas's own first tile column then paints
 * straight over the tail, splitting a glyph in half (proven: the shell's OWN
 * pre-existing "SEL SIZE" line, 43 px wide, already lost the last stroke of
 * its 'E' before this fix -- /tmp/crop_selsize.png). ui_ptext_fit() (already
 * used elsewhere in this tree) is the fix: past `GBSCR_LEGEND_MAXW` it
 * truncates on a whole-glyph boundary and appends '~' instead of slicing a
 * glyph -- applied here to every 1:1 legend line, base AND override, so
 * "nothing clipped" is actually true rather than merely usually not
 * noticed.
 *
 * D1 fix (U2c 2nd re-verify): ui_ptext_fit() only stops a glyph from being
 * SLICED -- it still truncates ("SEL S~", "START~") because a joined "KEY
 * ACTION" string never fit 36 px to begin with (measured: A EDIT 31, B SAVE
 * 33, SEL SIZE 43, START MORE 57 px). The real fix is two columns, one per
 * side bar the shell already clears and never painted (the right bar, cleared
 * above since D9 but empty): the LEFT bar takes the KEY name alone (a table
 * the shell owns, below -- max 30 px, "START"), the RIGHT bar takes the
 * ACTION word alone (max 24 px, "MORE"/"SIZE") at the mirrored x
 * (GBSCR_RIGHT_BAR_X). Neither column ever needs ui_ptext_fit's tilde: every
 * legal key name and action word this tree ships is asserted to fit at
 * BUILD time (tests/host_gblegend_test.c), so a live truncation here would
 * mean that test is missing a case, not that the tilde path is "the fix". */
#define GBSCR_LEGEND_MAXW (GBSCR_ORIGIN_X - 4)
#define GBSCR_RIGHT_BAR_X (GBSCR_ORIGIN_X + GBSCR_COLS * 8 + 2)
#define GBSCR_RIGHT_BAR_MAXW (240 - GBSCR_RIGHT_BAR_X - 2)

/* Shell-owned key-name column, fixed per row (row0=A, row1=B, row2=SEL,
 * row3=START) for BOTH the base legend and any gbscr_set_legend() override --
 * a screen never supplies a key name, only the action word for the row(s) it
 * uses (gs->legend[i] == 0 skips that row's key AND action, e.g. view-mode's
 * unused A row). */
static const char* const kGbscrLegendKeys[4] = {
  PDNA_GBSCR_KEY_A, PDNA_GBSCR_KEY_B, PDNA_GBSCR_KEY_SEL, PDNA_GBSCR_KEY_START
};
/* Base (no override) action words for the shell's own 3 fixed rows -- was
 * "A OK" / "B BACK" / "SEL SIZE" as single joined strings; same 3 keys, now
 * split across the two bars like every override. */
static const char* const kGbscrBaseActions[3] = {
  PDNA_GBSCR_ACT_OK, PDNA_GBSCR_ACT_BACK, PDNA_GBSCR_ACT_SIZE
};

/* Legend rows, 1:1 mode (design sec 1.5: two stacked columns in the 40-px side
 * bars -- LEFT bar = key name, RIGHT bar = action word, D1 fix above). */
static void gbscr_paint_legend_1to1(const GbScreen* gs, const char* extra) {
  ui_fill_rect(0, 0, GBSCR_ORIGIN_X, 160, UI_BG);
  ui_fill_rect(GBSCR_ORIGIN_X + GBSCR_COLS * 8, 0,
              240 - (GBSCR_ORIGIN_X + GBSCR_COLS * 8), 160, UI_BG);
  ui_fill_rect(0, 0, 240, GBSCR_ORIGIN_Y, UI_BG);
  ui_fill_rect(0, GBSCR_ORIGIN_Y + GBSCR_ROWS * 8, 240,
              160 - (GBSCR_ORIGIN_Y + GBSCR_ROWS * 8), UI_BG);
  /* D9: an override REPLACES all 4 rows (no base "A OK/B BACK/SEL SIZE",
   * no separate DIM `extra` slot -- every line is a real key hint here). */
  if (gbscr_legend_overridden(gs)) {
    static const int ys[4] = { 20, 30, 40, 52 };
    for (int i = 0; i < 4; i++) {
      if (!gs->legend[i]) continue;
      ui_ptext(2, ys[i], UI_TEXT, kGbscrLegendKeys[i]);
      ui_ptext(GBSCR_RIGHT_BAR_X, ys[i], UI_TEXT, gs->legend[i]);
    }
    return;
  }
  static const int base_ys[3] = { 20, 30, 40 };
  for (int i = 0; i < 3; i++) {
    ui_ptext(2, base_ys[i], UI_TEXT, kGbscrLegendKeys[i]);
    ui_ptext(GBSCR_RIGHT_BAR_X, base_ys[i], UI_TEXT, kGbscrBaseActions[i]);
  }
  if (extra) ui_ptext_fit(2, 52, GBSCR_LEGEND_MAXW, UI_DIM, extra);
}

/* D3 fix (U2a review): stretched mode used to REPLACE the shell's own keys
 * ("A OK  B BACK  SEL SIZE") with `extra` when a screen supplied one, so a
 * screen's own key line (e.g. gbscr_run_demo's "EXIT") silently hid the
 * shell's SELECT-toggle hint. Always paint the shell's keys at x=2; `extra`
 * (when supplied) goes to its right, its start x computed from the shell
 * keys' own measured width (plus a fixed gap) so the two strings never
 * overlap even if a future screen's extra text runs long.
 *
 * D9 (U2c review): UNLESS the screen called gbscr_set_legend(), in which case
 * its up-to-4 lines are joined with "  " into ONE string and painted alone
 * (no base keys, no separate `extra`) -- the caller is responsible for
 * keeping the joined width on screen (ui_ptext_w()), same as any other
 * stretched-mode legend text.
 *
 * D1 fix (U2c 2nd re-verify): gs->legend[i] is now the action word ALONE (the
 * D1 side-bar split at 1:1 needs that), so the stretched bottom bar -- which
 * has no side-bar columns to split across -- re-attaches each slot's key name
 * (kGbscrLegendKeys[i]) here before joining, so it still reads "A EDIT  B
 * SAVE  SEL SIZE  START MORE" instead of silently losing the keys. */
static void gbscr_paint_legend_stretched(const GbScreen* gs, const char* extra) {
  ui_fill_rect(0, 150, 240, 10, RGB15(0, 0, 0));
  if (gbscr_legend_overridden(gs)) {
    /* Bounded join: sniprintf against the REMAINING capacity at each step,
     * never a raw strcat (this file's own golden-rules posture) -- same
     * pattern pdna_main.c's log-line builder uses. */
    char joined[64];
    int n = 0;
    joined[0] = 0;
    for (int i = 0; i < 4; i++) {
      if (!gs->legend[i]) continue;
      int w = sniprintf(joined + n, sizeof(joined) - (size_t)n,
                        "%s%s %s", (n > 0) ? "  " : "", kGbscrLegendKeys[i], gs->legend[i]);
      if (w > 0) n += w;
      if ((size_t)n >= sizeof joined) break;
    }
    ui_ptext_shadow(2, 151, UI_TEXT, RGB15(0, 0, 0), joined);
    return;
  }
  static const char* const kShellKeys = "A OK  B BACK  SEL SIZE";
  ui_ptext_shadow(2, 151, UI_TEXT, RGB15(0, 0, 0), kShellKeys);
  if (extra) {
    int extra_x = 2 + ui_ptext_w(kShellKeys) + 10;
    ui_ptext_shadow(extra_x, 151, UI_TEXT, RGB15(0, 0, 0), extra);
  }
}

void gbscr_flush(GbScreen* gs, const char* legend_extra) {
  if (!gs || !gs->ok) return;

  /* 1:1 mode's legend lives entirely in the side/top/bottom bars OUTSIDE the
   * canvas (x<40, x>=200, y<8, y>=152) -- no cell ever paints there, so order
   * doesn't matter for it. Stretched mode's legend is a bottom SCRIM overlay
   * INSIDE the canvas area (the canvas fills the whole screen there), so it
   * MUST be painted AFTER the cell loop below or a full repaint (every SELECT
   * toggle) blits straight over it and the scrim/legend silently vanishes --
   * caught by looking at the U2a shots, not by inspection. */
  if (gb_scale_mode == 0) gbscr_paint_legend_1to1(gs, legend_extra);

  /* U2b item 1: no FIL, no FusedGbSlice, no SD/cart-space read of any kind here
   * any more -- every dirty cell is served from the RAM tile cache gbscr_open()
   * built. `local` is a per-call copy of gs->gu with .read/.ctx rebound to that
   * cache (gs->gu's own .read/.ctx are stale between calls, same as before). */
  RomGbUi local = gs->gu;
  local.read = gbscr_mem_read;
  local.ctx = &gs->cache;

  for (int cy = 0; cy < GBSCR_ROWS; cy++) {
    for (int cx = 0; cx < GBSCR_COLS; cx++) {
      int idx = cy * GBSCR_COLS + cx;
      if (!dirty_test(gs, idx)) continue;

      uint16_t tile[64];
      bool ok = gbscr_tile_pixels(gs, &local, idx, tile);
      if (!ok) { dirty_clear(gs, idx); continue; }

      if (gb_scale_mode == 0) blit_1to1(cx, cy, tile);
      else                    blit_stretched(cx, cy, tile);
      dirty_clear(gs, idx);
    }
  }

  if (gb_scale_mode != 0) gbscr_paint_legend_stretched(gs, legend_extra);
}

/* U2c: pixel bounds of a `w`x`h` group of cells starting at (cx,cy), in the
 * CURRENT gb_scale_mode -- for a screen's own cursor frame, drawn on the
 * framebuffer directly AFTER gbscr_flush() (never a tile, per design sec
 * "Cursor" -- a coloured 1-px frame, not part of the tilemap). Uses the SAME
 * LUTs/formula blit_stretched() itself reads, so the cursor always outlines
 * exactly the cells it claims to, at either scale -- a screen never has to
 * know the stretch math to draw a correct highlight. `x1`/`y1` are ONE PAST
 * the last covered pixel (m3_frame's own convention). */
void gbscr_cell_rect(int cx, int cy, int w, int h, int* x0, int* y0, int* x1, int* y1) {
  if (gb_scale_mode == 0) {
    if (x0) *x0 = GBSCR_ORIGIN_X + cx * 8;
    if (y0) *y0 = GBSCR_ORIGIN_Y + cy * 8;
    if (x1) *x1 = GBSCR_ORIGIN_X + (cx + w) * 8;
    if (y1) *y1 = GBSCR_ORIGIN_Y + (cy + h) * 8;
    return;
  }
  int sx0 = cx * 8, sx1 = (cx + w) * 8 - 1;
  int sy0 = cy * 8, sy1 = (cy + h) * 8 - 1;
  int g0 = sx0 >> 1, p0 = sx0 & 1;
  int dx0 = 3 * g0 + (p0 ? 1 : 0);
  int g1 = sx1 >> 1, p1 = sx1 & 1;
  int dx1 = 3 * g1 + (p1 ? 1 : 0) + (p1 ? 2 : 1);   /* one past the last dest col */
  int dy0 = gbscr_y_dst0[sy0];
  int dy1 = gbscr_y_dst0[sy1] + gbscr_y_dst_count[sy1];
  if (x0) *x0 = dx0;
  if (y0) *y0 = dy0;
  if (x1) *x1 = dx1;
  if (y1) *y1 = dy1;
}

/* P472-PN1: the see-through list panel's darkening. The map and the panel text share ONE Mode-3 bitmap; the map is put back by
 * a full gbscr_flush (tiles from the cache, no second frame buffer), then the panel's rects are darkened here. */
/* Software dim of a pixel rect: every channel shifted right by `shift` (1..3) in place. BLDY cannot do this here, it would dim
 * the panel text too (text and map share BG2). */
void gbscr_dim_rect(int x0, int y0, int x1, int y1, int shift) {
  static const u16 k_mask[4] = { 0x7FFF, 0x3DEF, 0x1CE7, 0x0C63 };
  if (shift < 1 || shift > 3) return;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > 240) x1 = 240;
  if (y1 > 160) y1 = 160;
  const u16 mask = k_mask[shift];
  for (int y = y0; y < y1; y++) {
    u16* row = &vid_mem[(unsigned)y * 240u];
    for (int x = x0; x < x1; x++) row[x] = (u16)((row[x] >> shift) & mask);
  }
}

/* ---------------------------------------------------------------------------
 * U2a's own demo: font sheet + a text-box border + one text line, so the shell
 * can be shot standalone before U2b's real card exists. GbScreen is a plain
 * LOCAL here (not a static, not EWRAM) -- this function's own frame IS the
 * "one noinline frame" the header/design describe; -fstack-usage measures it.
 * --------------------------------------------------------------------------- */
void __attribute__((noinline)) gbscr_run_demo(uint8_t gen) {
  GbScreen gs;
  const char* reason = 0;

  /* U2b item 1: this demo is reached from Settings (no GB session at all, neither
   * a resident-image one (g_ed) nor a streamed read-only one (g_ro_tail,
   * BACKLOG #64)), so it takes its OWN tail buffer via app_arena_acquire() rather
   * than gb12_arena_tail() (which only ever returns non-NULL inside an ACTIVE GB
   * session of either kind -- see that function's own comment) -- released before
   * returning either way. TEXTBOX is the only extra block this demo's own border
   * needs; FONT is always cached. */
  uint32_t need = gbscr_tail_need(gen, GBSCR_NEED_TEXTBOX, 0);
  uint8_t* tail = app_arena_acquire(need);
  if (!tail) {
    snd_deny();   /* the same refusal shape as pdna_gen12.c's arena-busy panel */
    msg_wait("NOT NOW", UI_WARN, "Save the Pokemon you moved,", "then open the GB screen.");
    return;
  }
  if (!gbscr_open(gen, &gs, tail, need, GBSCR_NEED_TEXTBOX, 0, &reason)) {
    app_arena_release();
    if (reason == kReasonOpen)   /* the ROM-art case gets its detail line; other reasons keep their own headline (tiny1 review A3) */
      msg_wait("GB SCREEN SHELL", UI_WARN, kReasonOpen, kReasonOpenDetail);
    else
      msg_wait("GB SCREEN SHELL", UI_WARN, reason ? reason : "unavailable", 0);
    return;
  }

  /* Border: a plain rectangle of TEXTBOX-block tile 0 all the way round --
   * this demo does not claim to be a real dialogue-box frame (that is U2b's
   * job, with the card-frame block's own documented relative offsets); it
   * only has to prove the shell fetches and blits a NON-font ROM block
   * correctly, in both scale modes. */
  for (int x = 0; x < GBSCR_COLS; x++) {
    gbscr_cell(&gs, x, 0, GBSCR_SRC_TEXTBOX, 0);
    gbscr_cell(&gs, x, GBSCR_ROWS - 1, GBSCR_SRC_TEXTBOX, 0);
  }
  for (int y = 0; y < GBSCR_ROWS; y++) {
    gbscr_cell(&gs, 0, y, GBSCR_SRC_TEXTBOX, 0);
    gbscr_cell(&gs, GBSCR_COLS - 1, y, GBSCR_SRC_TEXTBOX, 0);
  }

  /* The located font's whole 128-glyph sheet (charmap 0x80..0xFF), 16 cols x
   * 8 rows, starting just inside the border. */
  for (int i = 0; i < 128; i++) {
    int fx = 2 + (i % 16), fy = 2 + (i / 16);
    gbscr_cell(&gs, fx, fy, GBSCR_SRC_FONT, (uint8_t)(0x80 + i));
  }

  gbscr_text(&gs, 2, 11, "GB SCREEN SHELL");

  for (;;) {
    /* Short on purpose: the 40-px side bar fits "A OK"/"B BACK"/"SEL SIZE" but
     * not a longer fourth line -- A/B/START all just exit this demo (there is
     * nothing to keep/discard, unlike a real screen's commit flow), so "EXIT"
     * is both accurate and narrow enough not to overflow into the canvas. */
    gbscr_flush(&gs, "EXIT");
    u32 k;
    do { VBlankIntrWait(); key_poll(); k = key_hit(KEY_A | KEY_B | KEY_START | KEY_SELECT); } while (!k);
    if (k & KEY_SELECT) gbscr_toggle_scale(&gs);
    else break;
  }
  gbscr_close(&gs);
  app_arena_release();
}

#endif /* !PDNA_GBSCREEN_HOST_TEST */

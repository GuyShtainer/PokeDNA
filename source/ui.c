#include "ui.h"
#include "data_tables.h"   /* pk_type_name for the artless type chip */
#include <string.h>
#include "rumble.h"   /* rumble_io_suspend/resume: mute the cart-bus motor toggle while a blit reads ROM */
#include "ui_font.h"  /* our proportional 5x7 face (generated) — see ui_ptext below */
#include "ui_ascii.h" /* the UTF-8 collapse shared by pnext() below and the bounded ui_text() (BACKLOG #222) */

void ui_init(void) {
  REG_DISPCNT = DCNT_MODE3 | DCNT_BG2;
  tte_init_bmp(DCNT_MODE3, &sys8Font, NULL);  /* fixed 8x8 font on the M3 bitmap */
  tte_set_paper(UI_BG);
}

/* IWRAM .bss, 4 B: a paint-generation counter, not a buffer -- see ui.h's
 * ui_clear_gen() comment for why every full-screen overlay bumping this one place is
 * enough to keep any caller's "did someone paint over my region" check honest. */
static uint32_t s_ui_clear_gen = 0;

void ui_clear(void) {
  m3_fill(UI_BG);
  s_ui_clear_gen++;
}

uint32_t ui_clear_gen(void) { return s_ui_clear_gen; }

void ui_panel(int x, int y, int w, int h, u16 fill, u16 border) {
  /* B567 f2-9: a selection bar of 9 px or less sits on an 8 px text row, so the frame's
   * line runs through the letters. Such a bar is drawn without a visible frame. */
  if (h <= 9 && fill == UI_SEL) border = fill;
  m3_rect(x, y, x + w, y + h, fill);
  m3_frame(x, y, x + w - 1, y + h - 1, border);
}

/* Same as ui_panel, but the fill is BLENDED with whatever is already on screen instead of
 * replacing it. Mode 3 is a direct-colour framebuffer with no hardware BG blending available
 * to a software-drawn panel, so the mix is done per pixel: each BGR555 channel is averaged
 * with weight `num`/8 toward `fill`. num=8 is opaque, num=4 is half.
 *
 * Cost is one read-modify-write per pixel — about 26k pixels for a full menu panel, well
 * under a frame, and it only runs on a redraw rather than every frame. */
void ui_panel_alpha(int x, int y, int w, int h, u16 fill, u16 border, int num) {
  if (num < 0) num = 0;
  if (num > 8) num = 8;
  int fr = fill & 31, fg = (fill >> 5) & 31, fb = (fill >> 10) & 31;
  for (int py = y; py < y + h; py++) {
    if ((unsigned)py >= 160u) continue;
    u16* row = (u16*)MEM_VRAM + py * 240;
    for (int px = x; px < x + w; px++) {
      if ((unsigned)px >= 240u) continue;
      u16 c = row[px];
      int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
      r += ((fr - r) * num) >> 3;
      g += ((fg - g) * num) >> 3;
      b += ((fb - b) * num) >> 3;
      row[px] = (u16)(r | (g << 5) | (b << 10));
    }
  }
  m3_frame(x, y, x + w - 1, y + h - 1, border);
}

/* See ui.h for the contract. The arithmetic itself lives in ui_layout.h (pure C) so
 * tests/host_textfit_test.c can run THIS code instead of a mirror of it — a mirrored
 * copy of the formula in the test would keep passing after this one changed. */
int ui_popup_vfit(int nrows, int row_h, int head, int foot, int* out_y, int* out_h) {
  return ui_popup_fit(nrows, row_h, head, foot, out_y, out_h);
}

/* Same, laid out against a caller-supplied footer row instead of the global
 * UI_FOOTER_Y — see ui_layout.h's ui_popup_fit_at for why (app_mon_menu drawn over the
 * party overlay, whose own message box starts well above UI_FOOTER_Y). */
int ui_popup_vfit_at(int nrows, int row_h, int head, int foot, int footer_y, int* out_y, int* out_h) {
  return ui_popup_fit_at(nrows, row_h, head, foot, footer_y, out_y, out_h);
}

void ui_hline(int x, int y, int w, u16 color) {
  m3_line(x, y, x + w - 1, y, color);
}

/* BACKLOG #222: libtonc's tte_get_glyph_id (tonc_tte.h:611) has no charCount bound
 * check, so a raw byte >= 0x80 reaching tte_write's UTF-8 decode reads an out-of-range
 * glyph cell (garbage tile) instead of failing safely -- confirmed on a live frame
 * (NIDORAN female's gender-sign glyph in the species picker header). Every ui_text/
 * ui_text_sel draw now goes through ui_ascii_bound() first, which maps the string
 * through ui_ascii_next_fixed() (source/ui_ascii.c) into an ASCII-only local buffer, so
 * tte_write (libtonc's sys8 fixed font) only ever sees bytes < 0x80. This is a
 * DIFFERENT collapse than pnext() below uses for the proportional font: sys8's glyph
 * cell 127 is blank (8 bytes of 0x00), so ui_ascii_next_fixed() sends e-acute to a plain
 * 'e' here (B567 f2-12), while pnext()'s ui_ascii_next() sends it to 127 because ui_font.c's
 * proportional face DOES carry a real glyph there. 64 bytes covers every literal and
 * formatted string this app draws through ui_text (the longest source literal is 40
 * bytes; local siprintf staging buffers feeding ui_text top out at 48; the one 192 B
 * composed title is itself re-truncated to 29 display columns into a 128 B buffer
 * BEFORE reaching ui_text -- see pdna_main.c's cwdc -- so 64 still clamps it, never
 * corrupts it) with headroom; longer input truncates cleanly (ui_ascii_bound never
 * cuts a multi-byte sequence in half and always NUL-terminates -- see
 * tests/host_ui_ascii_test.c).
 *
 * Cost: one extra stack buffer + a linear byte copy per draw, no heap, no growth of the
 * function's own local footprint beyond the 64 B array (STACK ok — see the gate's
 * before/after numbers in the lane report; this file is not on the Settings ->
 * register-ROM chain that sets the deepest stack budget, so a local buffer here does
 * not move that chain's total). */
#define UI_TEXT_BOUND 64

/* B561-L4: sys8 has no male/female sign, so ui_ascii_bound() leaves a SPACE for each and
 * this walks the same string once more, plotting our own glyph (ui_font.c codes 128,
 * 129) into that space: cell i of the fixed font starts at x + 8 * i. Only those two
 * codes are drawn; index < UI_TEXT_BOUND - 1 matches what the buffer kept. */
static void ui_text_signs(int x, int y, u16 ink, const char* s) {
  if (!s) return;
  const char* p = s;
  for (int i = 0; i < UI_TEXT_BOUND - 1 && *p; i++) {
    unsigned c = ui_ascii_next(&p);
    if (c != 128u && c != 129u) continue;
    const unsigned char* gl = &ui_font_bits[(c - 32u) * 8u];
    for (int r = 0; r < 8; r++)
      for (int col = 0; col < 8; col++)
        if ((gl[r] >> col) & 1u) {
          int px = x + 8 * i + col, py = y + r;
          if ((unsigned)px < (unsigned)UI_SCR_W && (unsigned)py < (unsigned)UI_SCR_H) m3_plot(px, py, ink);
        }
  }
}

void ui_text(int x, int y, u16 ink, const char* s) {
  char buf[UI_TEXT_BOUND];
  (void)ui_ascii_bound(buf, sizeof buf, s);
  tte_set_ink(ink);
  tte_set_pos(x, y);
  tte_write(buf);
  ui_text_signs(x, y, ink, s);
}

void ui_text_sel(int x, int y, int w, bool selected, u16 ink, const char* s) {
  char buf[UI_TEXT_BOUND];
  (void)ui_ascii_bound(buf, sizeof buf, s);
  if (selected) m3_rect(x, y, x + w, y + UI_ROW_H, UI_SEL);
  tte_set_ink(selected ? UI_SELTEXT : ink);
  tte_set_pos(x + 1, y);
  tte_write(buf);
  ui_text_signs(x + 1, y, selected ? UI_SELTEXT : ink, s);
}

void ui_icon16(int x, int y, const u16* icon) {
  if (!icon) return;
  for (int j = 0; j < 16; j++) {
    for (int i = 0; i < 16; i++) {
      u16 p = icon[j * 16 + i];
      if (p & 0x8000) m3_plot(x + i, y + j, (u16)(p & 0x7FFF));
    }
  }
}

void ui_fill_rect(int x, int y, int w, int h, u16 color) {
  m3_rect(x, y, x + w, y + h, color);
}

/* Outlined progress/stat bar: `track` background, `fill` for the first
 * `filled` pixels (clamped to [0,w]), `border` frame.
 *
 * The border call USED to read `m3_frame(x, y, x + w - 1, y + h - 1, border)`, copying
 * the `w-1`/`h-1` idiom every ui_panel* function in this file uses. That idiom is wrong
 * for libtonc's actual m3_frame: measured directly off a live mGBA capture of the party
 * HP bar (bw=50, h=7 — docs/analysis-2026-08-19-party/, sampling columns x=183/190/
 * 231/232 and row y=16 pixel-by-pixel), m3_frame(left,top,right,bottom) draws its right
 * column at right-1 and its bottom row at bottom-1 — i.e. it treats (right,bottom) as
 * EXCLUSIVE, the SAME convention m3_rect already uses, not "inclusive, minus one" as the
 * `w-1`/`h-1` call sites assume. With the old call the frame's right/bottom edges landed
 * ONE PIXEL INSIDE m3_rect's true fill edge, leaving a `fill`-coloured sliver past the
 * border on every progress bar's right and bottom side — invisible on the app's other
 * six ui_progress callers (fill and border are both muted greys/blues there) but glaring
 * on the party HP bar's bright green fill against a dark outline, which is how this got
 * caught. Passing `x + w, y + h` (matching m3_rect's own parameters exactly, since frame
 * and rect share this convention) draws the border flush with the fill on all four sides.
 *
 * SCOPE: only THIS function's own frame call changed. ui_panel/ui_panel_alpha/
 * ui_panel_striped (and the two bare m3_frame calls further down this file) keep their
 * existing `w-1`/`h-1` idiom — they are the app's whole panel-drawing vocabulary, used
 * on dozens of screens, and re-deriving every one of those coordinates is a different,
 * much larger change than the one the party HP bar needed. ui_progress has its own
 * private frame call shared by exactly 7 sites (party + 6 pre-existing bars), none of
 * which relied on the old (wrong) inset — this fixes all 7 consistently. */
void ui_progress(int x, int y, int w, int h, int filled, u16 fill, u16 track, u16 border) {
  if (filled < 0) filled = 0;
  if (filled > w) filled = w;
  m3_rect(x, y, x + w, y + h, track);
  if (filled > 0) m3_rect(x, y, x + filled, y + h, fill);
  m3_frame(x, y, x + w, y + h, border);
}

/* Blit a w×h RGB15 sprite (0 = transparent, 0x8000|RGB15 = opaque). Same pixel
 * format as ui_icon16 and the mon_icons / mon_front generators. */
void ui_sprite(int x, int y, int w, int h, const u16* data) {
  if (!data) return;
  rumble_io_suspend();                       /* data may be in ROM: don't let the motor toggle mid-read */
  /* Row pointers instead of m3_plot: this is the 64x64 mon portrait, so the old form
   * recomputed the destination address 4,096 times per box flip with an occupied cell
   * under the cursor. It cannot be word-blitted — the 0x8000 key is per pixel — so
   * hoisting the row base is the available win. Same pixels, same key. */
  for (int j = 0; j < h; j++) {
    const u16* s = data + (unsigned)j * (unsigned)w;
    u16*       d = &vid_mem[(unsigned)(y + j) * 240u + (unsigned)x];
    for (int i = 0; i < w; i++) { u16 p = s[i]; if (p & 0x8000) d[i] = (u16)(p & 0x7FFF); }
  }
  rumble_io_resume();
}

/* Blit a 32x32 RGB15 sprite shrunk to 16x16 (sample every other pixel) — for
 * compact list rows where the full 32x32 icon won't fit. */
/* Nearest-neighbour blit of a 32x32 (0x8000-keyed) icon at an arbitrary dst size
 * — for grids that want icons bigger than the 16x16 sub but not the full 32. */
/* `si` depends only on i and dw, so it was being recomputed dh times over for every
 * column: dh*dw software divisions per icon (1,056 for the 32x32 the Pokedex grid
 * actually asks for, ~22,000 for a full page of 21 cells) on a CPU with no divide
 * instruction. Build the column table once. Same expression, same pixels. */
#define UI_ICON_SCALE_MAX 64
static int ui_scale_cols(int dw, unsigned char* si) {
  if (dw > UI_ICON_SCALE_MAX) return 0;      /* caller falls back to the divide */
  for (int i = 0; i < dw; i++) si[i] = (unsigned char)(i * 32 / dw);
  return 1;
}

void ui_icon_scaled(int x, int y, int dw, int dh, const u16* src32) {
  if (!src32) return;
  unsigned char sic[UI_ICON_SCALE_MAX];
  int tbl = ui_scale_cols(dw, sic);
  rumble_io_suspend();                       /* src32 may be a raw ROM icon pointer */
  for (int j = 0; j < dh; j++) {
    const u16* srow = src32 + (j * 32 / dh) * 32;
    for (int i = 0; i < dw; i++) {
      u16 p = srow[tbl ? sic[i] : (i * 32 / dw)];
      if (p & 0x8000) m3_plot(x + i, y + j, (u16)(p & 0x7FFF));
    }
  }
  rumble_io_resume();
}

/* Cheap greyscale of a 15-bit BGR555 colour: luma = (2R+5G+B)/8, written R=G=B. */
static u16 ui_grey15(u16 c) {
  u32 r = c & 0x1F, g = (c >> 5) & 0x1F, b = (c >> 10) & 0x1F;
  u32 y = (r * 2 + g * 5 + b) >> 3;          /* 0..31 */
  if (y > 31) y = 31;
  return (u16)(y | (y << 5) | (y << 10));
}

void ui_icon_scaled_grey(int x, int y, int dw, int dh, const u16* src32) {
  if (!src32) return;
  unsigned char sic[UI_ICON_SCALE_MAX];      /* see ui_icon_scaled */
  int tbl = ui_scale_cols(dw, sic);
  rumble_io_suspend();                       /* src32 may be a raw ROM icon pointer */
  for (int j = 0; j < dh; j++) {
    const u16* srow = src32 + (j * 32 / dh) * 32;
    for (int i = 0; i < dw; i++) {
      u16 p = srow[tbl ? sic[i] : (i * 32 / dw)];
      if (p & 0x8000) m3_plot(x + i, y + j, ui_grey15((u16)(p & 0x7FFF)));
    }
  }
  rumble_io_resume();
}

/* 11x11 DNA-helix emblem (the Pokedex "caught" marker). Region codes: '.' transparent,
 * '1' dark outline, 'a' cyan strand (UI_TITLE), 'b' orange strand (UI_PTY_CURSOR),
 * 'r' base-pair rung (UI_TEXT). One shared procedural glyph. */
void ui_caught_mark(int x, int y) {
  static const char H[11][12] = {
    "..1a1.1b1..",
    ".1a11111b1.",
    ".1arrrrrb1.",
    "..1a111b1..",
    "...1a1b1...",
    "....1b1....",
    "...1b1a1...",
    "..1b111a1..",
    ".1brrrrra1.",
    ".1b11111a1.",
    "..1b1.1a1..",
  };
  const u16 OUT = RGB15(1, 1, 2);
  for (int j = 0; j < 11; j++)
    for (int i = 0; i < 11; i++) {
      u16 col;
      switch (H[j][i]) {
        case '1': col = OUT; break;
        case 'a': col = UI_TITLE; break;
        case 'b': col = UI_PTY_CURSOR; break;
        case 'r': col = UI_TEXT; break;
        default: continue;
      }
      m3_plot(x + i, y + j, col);
    }
}

static u16 __attribute__((aligned(4))) s_ovl_line[240];   /* compose buffer; aligned for 32-bit copy */
/* CPU transport, not DMA (2026-08-29, PokeDNA B3 audit). ui_blit_over is exported (ui.h)
 * but a full-tree grep found exactly two live callers, both per-vblank idle-bob ticks:
 * the Pokedex caught-cell bob (pdna_pick.c, `app_anim_enabled(ANIM_DEX)` loop) and the
 * daycare yard bob's procedural-background branch (pdna_main.c, `ANIM_DAYCARE` loop) --
 * this file's own header comment already named the Pokedex grid as the motivating case.
 * Neither call site is load-time, so there is no DMA behaviour left to protect the way
 * fd205bb protected box_oam.c's load-time uploads: unlike dc_icon_over_bg/portrait_redraw
 * (pdna_main.c/pdna_summary.c), which keep a genuine load-time caller on dma3_cpy, this
 * function converts outright rather than growing an unexercised third transport path.
 * The word-aligned branch (even x AND even w) now uses memcpy32 -- libtonc's IWRAM_CODE
 * LDMIA/STMIA word copy, identical bus traffic/width, no DMA controller -- matching the
 * transport box_oam.c's swap_cache_slot proved safe on hardware for the same class of
 * per-vblank animation tick (the 2026-08-23 A/B, mechanism not pinned). The odd-x/odd-w
 * fallback was already a CPU per-halfword loop and is unchanged. */
void ui_blit_over(int x, int y, int w, int h, const u16* data, u16 bg) {
  /* w <= 0 (2026-08-29, PokeDNA B3 hardening pass): a negative w used to pass the
   * word_aligned test (odd/even is well-defined for negatives) and skip the compose
   * loop (`for (int i = 0; i < w; i++)` never runs when w < 0), landing straight on
   * memcpy32(dst, s_ovl_line, (u32)w * 2 / 4) -- casting a negative int to u32 wraps to
   * a huge unsigned word count, i.e. a multi-gigabyte-word hang. The old dma3_cpy path
   * had the same bad input but a DMA length field truncates to 16 bits in hardware, so
   * the failure mode was bounded; memcpy32 has no such ceiling, so this input got
   * strictly worse under the transport change and needs its own guard. */
  if (!data || w <= 0 || w > 240) return;
  /* Word transport needs a word-aligned destination (even x AND even w); otherwise fall
   * back to a u16 CPU copy, which is valid at any halfword address. Either way each
   * row is composed (sprite over bg) and written in ONE pass — no separate erase, so
   * an animating sprite never blinks even at an odd x (e.g. the Pokedex grid, cw=33). */
  bool word_aligned = ((x & 1) == 0) && ((w & 1) == 0);
  rumble_io_suspend();                        /* data may be in ROM (compose reads it per pixel) */
  for (int j = 0; j < h; j++) {
    const u16* srow = data + (uint32_t)j * w;
    for (int i = 0; i < w; i++) { u16 p = srow[i]; s_ovl_line[i] = (p & 0x8000) ? (u16)(p & 0x7FFF) : bg; }
    u16* dst = &vid_mem[(y + j) * 240 + x];
    if (word_aligned) memcpy32(dst, s_ovl_line, (u32)w * 2 / 4);
    else              for (int i = 0; i < w; i++) dst[i] = s_ovl_line[i];
  }
  rumble_io_resume();
}

/* Restore a rect from a full-screen ROM background (same 240-px stride as VRAM).
 * Word-aligned rows go through 32-bit DMA; odd x/w falls back to a u16 CPU copy. */

void ui_truncate(char* out, const char* in, int max_cols) {
  if (max_cols < 1) { out[0] = 0; return; }
  int cols = 0, i = 0, o = 0, last_start = 0;
  while (in[i] && cols < max_cols) {
    unsigned char c = (unsigned char)in[i];
    if ((c & 0xC0) != 0x80) { last_start = o; cols++; }  /* UTF-8 lead = new col */
    out[o++] = in[i++];
  }
  if (in[i]) {                 /* more remained -> turn the last column into '~' */
    o = last_start;
    out[o++] = '~';
  }
  out[o] = 0;
}

/* ---------------------------------------------------------------------------
 * Proportional text.
 *
 * TTE is not used here. tonc can carry a `widths` table on a TFont, but going
 * through TTE means saving/restoring font+ink+cursor state around every call, and
 * the glyph procs are a black box for clipping. A 1bpp blit into the Mode 3
 * framebuffer is twenty lines, clips exactly, and lets a caller MEASURE first —
 * which is the whole point: the bag and the box panel need to ask "does the real
 * name fit?" before deciding to shorten it.
 *
 * Font data: source/ui_font.c (ours, generated). Bit 0 of a row byte is the
 * leftmost pixel; rows 0..6 are the body, row 7 carries descenders.
 * ------------------------------------------------------------------------- */

#define PGLYPH(c) (&ui_font_bits[((unsigned)(c) - 32) * 8])
#define PADV(c)   (ui_font_w[(unsigned)(c) - 32])

/* Map any byte onto a drawable glyph. Gen-3 name tables are plain ASCII once
 * decoded, but a corrupt save can hand us anything, and drawing a random 8 KB
 * past the table would be a lot worse than printing '?'. */
static inline unsigned pchar(unsigned char c) {
  return (c >= 32 && c <= 127) ? c : (unsigned)'?';
}

/* Next glyph, advancing `*ps` past the bytes it consumed. BACKLOG #222: this walk moved
 * to source/ui_ascii.c (ui_ascii_next, pure C, no tonc headers) so the exact same
 * collapse also backs the bounded ui_text()/ui_text_sel() above -- one definition, not
 * two that could drift. See ui_ascii.h for the full contract. */
static unsigned pnext(const char** ps) {
  return ui_ascii_next(ps);
}

int ui_ptext_w(const char* s) {
  int w = 0;
  while (*s) w += PADV(pnext(&s));
  return w;
}

/* B530: ui_ptext's one body, clipped to the columns [cx0, cx1) (the full-list name field slides under a window; ui_ptext is the
 * whole-screen window). Returns the pen x after the last glyph, clipped or not. */
int ui_ptext_clip(int x, int y, int cx0, int cx1, u16 ink, const char* s) {
  if (cx0 < 0) cx0 = 0;
  if (cx1 > UI_SCR_W) cx1 = UI_SCR_W;
  while (*s) {
    unsigned c = pnext(&s);
    const unsigned char* gl = PGLYPH(c);
    for (int r = 0; r < 8; r++) {
      int py = y + r;
      if ((unsigned)py >= (unsigned)UI_SCR_H) continue;
      unsigned bits = gl[r];
      u16* row = &vid_mem[py * UI_SCR_W];
      while (bits) {
        int col = 0;
        while (!((bits >> col) & 1u)) col++;      /* lowest set bit = leftmost ink */
        bits &= ~(1u << col);
        int px = x + col;
        if (px >= cx0 && px < cx1) row[px] = ink;
      }
    }
    x += PADV(c);
  }
  return x;
}

int ui_ptext(int x, int y, u16 ink, const char* s) {
  return ui_ptext_clip(x, y, 0, UI_SCR_W, ink, s);
}

int ui_ptext_fit(int x, int y, int maxw, u16 ink, const char* s) {
  int full = ui_ptext_w(s);
  if (full <= maxw) return ui_ptext(x, y, ink, s) - x;

  /* Does not fit: keep as many glyphs as leave room for the '~' marker. Byte offsets are
   * taken BEFORE each glyph so a two-byte sequence is never cut in half. */
  int tw = PADV((unsigned)'~');
  const char* p = s;
  int w = 0;
  while (*p) {
    const char* q = p;
    int a = PADV(pnext(&p));
    if (w + a + tw > maxw) { p = q; break; }
    w += a;
  }
  int n = (int)(p - s);
  char buf[64];
  if (n > (int)sizeof buf - 2) n = (int)sizeof buf - 2;
  for (int i = 0; i < n; i++) buf[i] = s[i];
  buf[n] = '~';
  buf[n + 1] = 0;
  return ui_ptext(x, y, ink, buf) - x;
}

int ui_ptext_right(int right, int y, u16 ink, const char* s) {
  return ui_ptext(right - ui_ptext_w(s), y, ink, s);
}

int ui_pchar_w(char c) { return PADV(pchar((unsigned char)c)); }

/* One wrap step: how many bytes of `s` fit in `maxw`, and how many to skip after.
 * Returns the byte count to DRAW; *skip receives the count to advance past
 * (the same plus a consumed space). */
int ui_ptext_break(const char* s, int maxw, int* skip) {
  const char* p = s;
  int w = 0, last_space = -1;
  while (*p) {
    if (*p == ' ') last_space = (int)(p - s);
    const char* q = p;
    int a = PADV(pnext(&p));
    if (w + a > maxw) { p = q; break; }
    w += a;
  }
  int i = (int)(p - s);
  if (!s[i]) { *skip = i; return i; }             /* the rest fits */
  if (last_space > 0) { *skip = last_space + 1; return last_space; }
  *skip = i ? i : 1;                              /* one word wider than the line */
  return *skip;
}

int ui_ptext_wrap(int x, int y, int maxw, int line_h, int max_lines, u16 ink, const char* s) {
  int lines = 0;
  char buf[64];
  while (*s && (max_lines <= 0 || lines < max_lines)) {
    int skip, n = ui_ptext_break(s, maxw, &skip);
    if (n > (int)sizeof buf - 1) n = (int)sizeof buf - 1;
    for (int i = 0; i < n; i++) buf[i] = s[i];
    buf[n] = 0;
    ui_ptext(x, y + lines * line_h, ink, buf);
    s += skip;
    lines++;
  }
  return lines;
}

int ui_ptext_wrap_lines(int maxw, const char* s) {
  int lines = 0;
  while (*s) { int skip; ui_ptext_break(s, maxw, &skip); s += skip; lines++; }
  return lines;
}

/* ---- hard 1px drop-shadow text (see ui.h) --------------------------------
 * Shadow FIRST, ink SECOND: the shadow glyph is the same shape offset by
 * (1,1), so drawing it first and the real glyph on top leaves exactly the
 * shadow's non-overlapping pixels visible — a genuine hard offset, not a
 * blend. Retail draws this on every name/level/HP-number glyph on the party
 * screen (UI_PTY_TEXT_SHADOW, RGB(115,115,115) measured off the cartridge). */
int ui_ptext_shadow(int x, int y, u16 ink, u16 shadow, const char* s) {
  ui_ptext(x + 1, y + 1, shadow, s);
  return ui_ptext(x, y, ink, s);
}

int ui_ptext_fit_shadow(int x, int y, int maxw, u16 ink, u16 shadow, const char* s) {
  ui_ptext_fit(x + 1, y + 1, maxw, shadow, s);
  return ui_ptext_fit(x, y, maxw, ink, s);
}

/* ---- TIGHT-SPACING variant (party names — see below) ---------------------
 *
 * A whole separate path, not a parameter on the functions above: every existing
 * ui_ptext* caller (there are dozens) must keep drawing byte-identical output, so the
 * shared PADV()-based functions above are untouched and this is additive.
 *
 * ONLY caller: party_draw_name_level (source/pdna_main.c), for BOTH the slot-1 box name
 * and the five row names (2026-08-21 — through 2026-08-20 only the box branch used this;
 * see PDNA_PTY_NAME_W's own comment in pdna_layout.h for the full history). Delta is
 * capped at 1 (UI_PTEXT_TIGHT_DELTA, ui_font.h), proven to leave every one of the font's
 * 96 glyphs touching-at-worst, never overlapping, so every real 9-glyph species name
 * (SALAMENCE/METAGROSS/TYRANITAR/etc) fits both columns with real slack instead of
 * clipping. A genuine 10-glyph name still does not fit either column at delta=1 and clips
 * safely with a trailing '~' (ui_ptext_fit_tight's own overflow marker, same convention
 * as the untight ui_ptext_fit) — an accepted residual, not chased with a higher delta.
 *
 * padv_tight() below is the only new arithmetic; ui_ptext_w_tight/ui_ptext_tight/
 * ui_ptext_fit_tight are the exact same bodies as ui_ptext_w/ui_ptext/ui_ptext_fit with
 * PADV replaced by padv_tight — see UI_PTEXT_TIGHT_DELTA's own comment (ui_font.h) for
 * why this delta is capped at 1 and must never go higher. */
static inline int padv_tight(unsigned c) {
  int a = (int)PADV(c) - UI_PTEXT_TIGHT_DELTA;
  return a < 1 ? 1 : a;             /* never zero/negative: a stuck cursor would hang
                                      * ui_ptext_fit_tight's "does it fit" walk. */
}

int ui_ptext_w_tight(const char* s) {
  int w = 0;
  while (*s) w += padv_tight(pnext(&s));
  return w;
}

int ui_ptext_tight(int x, int y, u16 ink, const char* s) {
  while (*s) {
    unsigned c = pnext(&s);
    const unsigned char* gl = PGLYPH(c);
    for (int r = 0; r < 8; r++) {
      int py = y + r;
      if ((unsigned)py >= (unsigned)UI_SCR_H) continue;
      unsigned bits = gl[r];
      u16* row = &vid_mem[py * UI_SCR_W];
      while (bits) {
        int col = 0;
        while (!((bits >> col) & 1u)) col++;
        bits &= ~(1u << col);
        int px = x + col;
        if ((unsigned)px < (unsigned)UI_SCR_W) row[px] = ink;
      }
    }
    x += padv_tight(c);
  }
  return x;
}

int ui_ptext_fit_tight(int x, int y, int maxw, u16 ink, const char* s) {
  int full = ui_ptext_w_tight(s);
  if (full <= maxw) return ui_ptext_tight(x, y, ink, s) - x;

  int tw = padv_tight((unsigned)'~');
  const char* p = s;
  int w = 0;
  while (*p) {
    const char* q = p;
    int a = padv_tight(pnext(&p));
    if (w + a + tw > maxw) { p = q; break; }
    w += a;
  }
  int n = (int)(p - s);
  char buf[64];
  if (n > (int)sizeof buf - 2) n = (int)sizeof buf - 2;
  for (int i = 0; i < n; i++) buf[i] = s[i];
  buf[n] = '~';
  buf[n + 1] = 0;
  return ui_ptext_tight(x, y, ink, buf) - x;
}

int ui_ptext_fit_shadow_tight(int x, int y, int maxw, u16 ink, u16 shadow, const char* s) {
  ui_ptext_fit_tight(x + 1, y + 1, maxw, shadow, s);
  return ui_ptext_fit_tight(x, y, maxw, ink, s);
}

/* ---- retail-style banded-stripe fill (see ui.h) --------------------------
 * A flat colour swapped for a 1px horizontal hatch, alternating every
 * scanline — matches the retail party screen's background exactly (measured
 * at two adjacent scanlines, docs/analysis-2026-08-19-party/MEASUREMENTS.md).
 * m3_line is already the primitive ui_hline wraps, so this costs the same
 * one-row-at-a-time draw ui_clear's m3_fill pays, just alternating colour. */
void ui_stripe_bg(int marginW, u16 margin, u16 a, u16 b) {
  if (marginW > 0) m3_rect(0, 0, marginW, UI_SCR_H, margin);
  for (int y = 0; y < UI_SCR_H; y++)
    m3_line(marginW, y, UI_SCR_W - 1, y, (y & 1) ? b : a);
}

void ui_panel_striped(int x, int y, int w, int h, u16 a, u16 b, u16 border) {
  for (int r = 0; r < h; r++) {
    int py = y + r;
    if ((unsigned)py >= (unsigned)UI_SCR_H) continue;
    m3_line(x, py, x + w - 1, py, (r & 1) ? b : a);
  }
  m3_frame(x, y, x + w - 1, y + h - 1, border);
}

/* ---- coloured gender glyphs (see ui.h) ------------------------------------
 * A small ring (outline `line`, interior `fill`) with a diagonal tick for
 * male or a cross for female below it — retail draws a genuine graphical
 * glyph here, not a text letter (MEASUREMENTS.md "Gender indicator"). Hand-
 * plotted rather than a bitmap table: the shape is nine rows at most and a
 * table would cost more to read than these plot calls. */
static void gender_ring(int x, int y, u16 fill, u16 line) {
  m3_plot(x + 1, y,     line); m3_plot(x + 2, y,     line); m3_plot(x + 3, y,     line);
  m3_plot(x,     y + 1, line); m3_plot(x + 4, y + 1, line);
  m3_plot(x,     y + 2, line); m3_plot(x + 4, y + 2, line);
  m3_plot(x,     y + 3, line); m3_plot(x + 4, y + 3, line);
  m3_plot(x + 1, y + 4, line); m3_plot(x + 2, y + 4, line); m3_plot(x + 3, y + 4, line);
  for (int r = 1; r <= 3; r++)
    for (int c = 1; c <= 3; c++) m3_plot(x + c, y + r, fill);
}

void ui_gender_glyph_m(int x, int y, u16 fill, u16 line) {
  gender_ring(x, y + 3, fill, line);                 /* ring sits low, arrow points up-right */
  m3_plot(x + 4, y + 2, fill); m3_plot(x + 5, y + 1, fill);
  m3_plot(x + 5, y,     line); m3_plot(x + 4, y,     line); m3_plot(x + 6, y + 1, line);
}

void ui_gender_glyph_f(int x, int y, u16 fill, u16 line) {
  gender_ring(x, y, fill, line);                     /* ring sits high, stem+cross below */
  m3_plot(x + 2, y + 5, fill); m3_plot(x + 2, y + 6, fill);
  m3_plot(x + 1, y + 6, fill); m3_plot(x + 3, y + 6, fill);
}

/* ---- artless fallbacks (see ui.h) ---------------------------------------- */
/* Clip a label to `maxw` px WITHOUT ui_ptext_fit's '~' marker: on a 22 px chip the
 * marker would eat a third of the label ("MA~"); a clean prefix ("MAG") reads better. */
static void chip_label(char t[12], const char* name, int maxw) {
  int n = 0;
  while (name[n] && n < 11) {
    t[n] = name[n]; t[n + 1] = 0;
    if (ui_ptext_w(t) > maxw) { t[n] = 0; break; }
    n++;
  }
}

void ui_name_chip(int x, int y, int w, int h, u16 bg, u16 ink, const char* name) {
  ui_fill_rect(x, y, w, h, bg);
  m3_frame(x, y, x + w - 1, y + h - 1, UI_BORDER);
  char t[12]; t[0] = 0; chip_label(t, name, w - 4);
  ui_ptext(x + 2, y + (h - 8) / 2 + 1, ink, t);
}

/* Original per-type colours (Gen-3 internal type ids 0..17; 9 is the unused slot).
 * Our own picks — the CHIP is the fallback for the ripped badge art. */
static const u16 k_type_col[18] = {   /* literal RGB15 (RGB15() is not a constant expr here) */
  0x4EB5, /* Normal   */ 0x1D38, /* Fighting */
  0x7271, /* Flying   */ 0x5134, /* Poison   */
  0x2A78, /* Ground   */ 0x3676, /* Rock     */
  0x22D4, /* Bug      */ 0x494E, /* Ghost    */
  0x5652, /* Steel    */ 0x39CE, /* ???      */
  0x199E, /* Fire     */ 0x75C8, /* Water    */
  0x2ACA, /* Grass    */ 0x1B5E, /* Electric */
  0x417E, /* Psychic  */ 0x732D, /* Ice      */
  0x714D, /* Dragon   */ 0x210A, /* Dark     */
};

/* BACKLOG #80 (2026-09-04): type chip abbreviations for the art-free fallback.
 * Returns an abbreviated display name for types that overflow the 28px chip budget,
 * even with the tight face. Used only in ui_type_chip()'s final fallback before '~'
 * truncation. Returns the original name if no abbreviation is defined. */
static const char* type_chip_short(const char* name) {
  static const char* const abbrev[18] = {
    "NORML",   /* NORMAL (0) */
    "FIGHT",   /* FIGHTING (1) */
    NULL,      /* FLYING (2) — fits tight face */
    NULL,      /* POISON (3) — fits tight face */
    "GRND",    /* GROUND (4) */
    NULL,      /* ROCK (5) — fits normal face */
    NULL,      /* BUG (6) — fits normal face */
    NULL,      /* GHOST (7) — fits tight face */
    NULL,      /* STEEL (8) — fits tight face */
    "MYST",    /* MYSTERY (9) */
    NULL,      /* FIRE (10) — fits normal face */
    NULL,      /* WATER (11) — fits tight face */
    NULL,      /* GRASS (12) — fits tight face */
    "ELECT",   /* ELECTRIC (13) */
    "PSYCH",   /* PSYCHIC (14) */
    NULL,      /* ICE (15) — fits normal face */
    "DRAGN",   /* DRAGON (16) */
    NULL       /* DARK (17) — fits normal face */
  };

  /* Find which type this is (linear search over the 18 names) */
  for (int i = 0; i < 18; i++) {
    if (name == pk_type_name((uint8_t)i)) {
      return abbrev[i] ? abbrev[i] : name;
    }
  }
  return name;
}

/* PARITY-AUDIT-2026-09 #76: chip_label()'s hard 28px (w-4) clip silently cut every
 * type name past ~5 capitals ("POISON" -> "POISO", "PSYCHIC" -> "PSYC", "GRASS" ->
 * "GRAS") in the art-free ui_type_chip() fallback -- real information loss, not a
 * font-style change. Fixed WITHOUT moving the surrounding layout (the two GB
 * summary badges, pdna_gbsummary.c, sit only 4px apart, so widening a chip risks
 * colliding with its neighbour): try the normal proportional face first, then the
 * TIGHT face (ui_ptext_w_tight/ui_ptext_tight, 1px/glyph narrower, ui.h:215-218),
 * both centred in the fixed-width chip; only a name neither face can fit at all
 * uses the type_chip_short() abbreviation with the tight face, and if THAT still
 * overflows, falls back to the tight face's own '~'-truncated ui_ptext_fit_tight,
 * left-inset 2px like ui_name_chip's own convention, same as before this fix (just denser).
 *
 * Measured against all 18 pk_type_name() entries at TYPE_ICON_W=32 (maxw=28):
 * BUG/FIRE/ICE/ROCK/DARK already fit the normal face untouched. FLYING/POISON/
 * GRASS/WATER/GHOST/STEEL now render their FULL name via the tight face (were
 * truncated before). NORMAL/GROUND/DRAGON/FIGHTING/PSYCHIC/ELECTRIC/MYSTERY now
 * render abbreviated versions via the tight face (e.g. "NORMAL" -> "NORML", "PSYCHIC" -> "PSYCH").
 * All 18 types now fit without requiring the '~' truncation fallback for real names
 * (BACKLOG #80 2026-09-09). */
void ui_type_chip(int x, int y, int w, int h, uint8_t type_id) {
  if (type_id >= 18) return;
  ui_fill_rect(x, y, w, h, k_type_col[type_id]);
  m3_frame(x, y, x + w - 1, y + h - 1, UI_BORDER);
  const char* name = pk_type_name(type_id);
  int maxw = w - 4;
  int ty = y + (h - 8) / 2 + 1;
  int nw = ui_ptext_w(name);
  if (nw <= maxw) { ui_ptext(x + (w - nw) / 2, ty, 0x7FFF, name); return; }
  int tnw = ui_ptext_w_tight(name);
  if (tnw <= maxw) { ui_ptext_tight(x + (w - tnw) / 2, ty, 0x7FFF, name); return; }
  const char* abbrev = type_chip_short(name);
  if (abbrev != name) {
    int aw = ui_ptext_w_tight(abbrev);
    if (aw <= maxw) { ui_ptext_tight(x + (w - aw) / 2, ty, 0x7FFF, abbrev); return; }
  }
  ui_ptext_fit_tight(x + 2, ty, maxw, 0x7FFF, name);
}

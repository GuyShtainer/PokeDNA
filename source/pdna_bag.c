/*
 * Real Gen-3 bag screen — the data editor's bag tab wearing the in-game bag
 * chrome of the LOADED game (RS / Emerald / FRLG, per-gender art). One
 * ROM->VRAM blit of the background with the pocket's item list in the game's
 * list pane, the selected item's 24x24 icon in the chrome's own icon square
 * (Emerald / FRLG; RS's bag has none), its description in the desc region,
 * and the pocket name in its banner — all geometry from BAG_LAYOUTS[game] in
 * bag_bg.h, zero magic pixels here. FRLG keeps its 3-pocket chrome but
 * browses all 5 PokeDNA pockets (its TM Case / Berry Pouch have no bag
 * frame — they reuse the Items open frame).
 *
 * The background itself is bag_bg(game, female) (bag_bg.h): the STRONG symbol
 * is pre-composited art from tools/gen_bag_bg.py when a full-art build has it
 * staged; otherwise (this file's weak fallback) it streams tileset+tilemap+
 * palette straight out of the user's registered/fused ROM for Emerald/
 * FireRed/LeafGreen (rom_chrome.h's bag section) — RS and every other art-free
 * case fall back to blob==0 and the caller keeps the plain data-editor bag
 * tab. Every call site below fetches bag_bg(game, female) FRESH, immediately
 * before the bg_restore/bg_blit_rect that uses it, rather than reusing one
 * value across the loop — required correctness for the ROM rung, not style;
 * see rom_bag_frame()'s comment below for why.
 *
 * Controls follow the game: L/R switch POCKET, U/D scroll, A edits the slot
 * (the exact pick_item -> quantity -> pk_bag_set powers of the plain tab,
 * wrong-pocket auto-routing included), B exits. Edits stay in RAM; the CALLER
 * (data_editor) owns the confirm + verified SB1 commit — no new SD write paths.
 * Partial redraws restore rects from bg_restore: 0 new EWRAM (the ROM rung
 * decodes into mon_decomp, the existing shared 8 KiB buffer — artbuf.h).
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_bag.h"
#include "pdna_app.h"   /* app_item_desc: the user's ROM first, embedded table second */
#include "bag_bg.h"
#include "bag_tm.h"          /* the TM/HM row's columns */
#include "ui.h"
#include "snd.h"
#include "osk.h"
#include "rumble.h"
#include "gen3_items.h"
#include "data_tables.h"     /* pk_item_name / pk_item_desc */
#include "item_icons.h"
#include "pdna_pick.h"       /* pick_item */
#include "pdna_layout.h"     /* PDNA_P471_PCITEMS strings */
#include "rom_chrome_gate.h"
#include "rom_chrome.h"      /* the ROM rung: rom_chrome_bag_have/_load */
#include "artbuf.h"          /* mon_decomp -- the shared 8 KiB decode buffer */
#include "perf.h"            /* BACKLOG #73: screen-enter span, this screen had none */

/* Strong bag_bg()/bag_anim() come from the GENERATED bag_bg.c (git-ignored
 * ripped art); these weak NULLs keep an art-free clone building — data_editor
 * then keeps the plain bag tab (same pattern as the wallpaper fallbacks in
 * pdna_box.c), and a NULL bag_anim() just skips the pocket animation.
 * bag_anim() (the pocket-switch mascot animation sheets) has no ROM rung —
 * out of this track's scope (rom_chrome.h: "the bag's own background chrome",
 * matching what rom_chrome.c already does for the card/Pokeblock — neither of
 * which animate either). */
__attribute__((weak)) BgFrame bag_anim(int game, int female, int step) {
  (void)game; (void)female; (void)step; BgFrame f = { 0, 0, BAG_ANIM_W }; return f;
}

/* Set once per ROM (re)registration by pdna_main.c's app_icon_rom_open(), the
 * same pattern pdna_trainer_set_romchrome() already uses for the card. NULL =
 * no ROM open this session, or the open ROM can't serve this game's bag style. */
static const RomChrome* s_bag_romchrome = 0;
void pdna_bag_set_romchrome(const RomChrome* rch) { s_bag_romchrome = rch; }

#if !PDNA_BAG_ART_COMPILED
/* The ROM rung (Emerald/FireRed/LeafGreen -- rom_chrome.h states why Ruby/
 * Sapphire fall through to blob==0). ALWAYS redecodes, on EVERY call -- this
 * is not a style choice, it is required correctness: mon_decomp is the SAME
 * shared 8 KiB buffer app_item_icon() decodes into (pdna_main.c, offset 0,
 * no way to relocate it from here), and draw_desc() below calls
 * app_item_icon() on every selection change. A BgFrame handed out by this
 * function is only valid until the NEXT decode into mon_decomp by ANYTHING --
 * including this function itself. bag_screen() below never stashes the
 * result across a call boundary; every drawing helper fetches its own fresh
 * copy immediately before it touches bg.blob. This is the exact bug class the
 * Pokeblock case shipped once already (a pointer into this same buffer held
 * across a call that let something else decode first) — see
 * pdna_origin_art.c's rom_portrait() and this file's rom_bag_frame() callers
 * for the two other places that learned it. */
static RomChromeBag s_bag_chrome;
static BgFrame rom_bag_frame(int game, int female) {
  BgFrame f = { 0, 0, BAG_BG_W };
  if (!s_bag_romchrome || !rom_chrome_bag_have(s_bag_romchrome, game)) return f;
  artbuf_claim();          /* E3 review BLOCKING 2: about to overwrite mon_decomp */
  if (!rom_chrome_bag_load(s_bag_romchrome, game, female,
                           (uint8_t*)mon_decomp, MON_DECOMP_BYTES, &s_bag_chrome))
    return f;
  f.blob = &s_bag_chrome.as_lzblob; f.off = 0; f.sw = BAG_BG_W;
  return f;
}
#endif /* !PDNA_BAG_ART_COMPILED */

__attribute__((weak)) BgFrame bag_bg(int game, int female) {
#if !PDNA_BAG_ART_COMPILED
  return rom_bag_frame(game, female);
#else
  (void)game; (void)female; BgFrame f = { 0, 0, BAG_BG_W }; return f;
#endif
}

/* Inks tuned on the generated bg: dark text on the cream list / white desc
 * panes and the yellow banner; the game-style red cursor; white on the stripes. */
#define BINK   RGB15( 5,  5,  7)   /* primary text on the light panes  */
#define BDIM   RGB15(18, 18, 16)   /* empty-slot rows                  */
#define BCUR   RGB15(26,  4,  3)   /* current-pocket dot */
#define BBOX   RGB15(31, 12, 11)   /* the box round the chosen row, Ruby/Sapphire's own colour */
#define BFOOT  RGB15(31, 31, 31)   /* footer hints on the striped wall */

/* 9-px text rows that fit the game's list pane (14 on RS/Emerald, 10 on FRLG) */
#define BROWS(L)  BAG_ROWS((L)->list_y1 - (L)->list_y0)

/* ---- input (the wait_keys idiom, local like pdna_trainer's s_wait) ------ */
static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16  s_wait(u16 mask) {
  u16 hit, fresh;
  do {
    s_vsync();
    fresh = key_hit(mask);
    hit = fresh | key_repeat(mask & (KEY_UP | KEY_DOWN));
  } while (!hit);
  if (fresh & (KEY_UP | KEY_DOWN)) snd_move();
  if (fresh & KEY_A) snd_ok();
  else if (fresh & KEY_B) snd_back();
  return hit;
}

/* numeric entry via the on-screen keyboard; returns `cur` on cancel. */
static uint32_t bag_number(const char* prompt, uint32_t cur, uint32_t maxv) {
  char init[12], out[12];
  siprintf(init, "%lu", (unsigned long)cur);
  if (!osk_search(prompt, init, out, sizeof(out))) return cur;
  uint32_t v = 0;
  for (const char* p = out; *p >= '0' && *p <= '9'; p++) v = v * 10 + (uint32_t)(*p - '0');
  return v > maxv ? maxv : v;
}

/* framed dialog (msg_wait clone); the caller full-redraws the bag after it. */
static void bag_msg(const char* title, u16 col, const char* l1, const char* l2) {
  ui_clear();
  ui_panel(16, 48, 208, 70, UI_PANEL, col);
  ui_text(28, 58, col, title);
  if (l1) ui_text(28, 80, UI_TEXT, l1);
  if (l2) ui_text(28, 92, UI_DIM, l2);
  ui_text(28, 104, UI_DIM, "Press A");
  s_wait(KEY_A);
}

/* ---- bag sprite: rest frame + the game's pocket-switch animation --------- */

/* blit one pre-composited 64x(64+rise) anim rect (ROM) at the bag anchor */
static void bag_rect(const BagLayout* L, BgFrame r) {
  bg_blit_rect(r, L->anim_x, L->anim_y, BAG_ANIM_W, 64 + L->rise);
}

#if !PDNA_BAG_ART_COMPILED
/* The bag SPRITE'S ROM rung -- Emerald/Ruby/Sapphire/FireRed/LeafGreen's drawn bag (BACKLOG #295: Emerald
 * joined 2026-09-30). FireRed/LeafGreen decode their whole 8,192 B sheet into the shared
 * buffer; Emerald's 12,288 B sheet is bigger than the buffer, so rom_chrome streams just the
 * ONE frame asked for through a 4 KiB LZ window inside the same buffer (rom_chrome.h). Either
 * way the frame comes back as a plain 8x8-tile picture with ONE flat palette.
 *
 * Draws straight to vid_mem via romchrome_blit_tiles(), NOT through bag_anim()'s
 * BgFrame/tilemap contract: by the time this runs the caller has ALREADY bg_restore()'d the
 * whole screen (or at minimum this rect) from the correct background, so there is no "clean
 * patch above the sprite" to reconstruct the way bag_anim()'s taller (64+rise) rect does for
 * the transient pop/fall frames (out of scope, see rom_chrome_bag_sprite_load()). Reuses
 * mon_decomp exactly like every other "decode fresh, blit immediately" call in this file:
 * safe because rom_bag_frame()'s chrome decode, called just before this in every caller, has
 * already been fully consumed by its own bg_restore(). */
/* f3-14: the decode is slow (several frames) and the background shares its buffer, so the new
 * picture is decoded FIRST, while the old one is still on screen, and parked in the 21 KiB of VRAM
 * past the Mode 3 frame (the hole lzblob unpacks into; the ROM rung never unpacks there). Only
 * then is the rect cleared and the parked picture drawn, back to back. */
#define BAG_STAGE_TILES ((uint8_t*)(MEM_VRAM + 240 * 160 * 2))
#define BAG_STAGE_SHEET (64 * 32)                      /* 8x8 tiles of 32 bytes */
#define BAG_STAGE_PAL   ((uint16_t*)(BAG_STAGE_TILES + BAG_STAGE_SHEET))
static bool rom_bag_sprite_stage(PkGame g, int female, int pocket) {
  if (!s_bag_romchrome || !rom_chrome_bag_sprite_have(s_bag_romchrome, (int)g)) return false;
  /* OUR PkPocket order (Items/Key/Balls/TMHM/Berries) -> the sheet's own frame number
   * (tools/gen_bag_bg.py GAMES table: Emerald pocket_frame (1,2,3,4,5); "frlg" row
   * (2,3,1,2,2) -- sAnims_Bag: closed/PokeBalls/Items/KeyItems). */
  static const uint8_t k_pocket_frame_frlg[5] = { 2, 3, 1, 2, 2 };
  int valid = (pocket >= 0 && pocket < 5);
  int frame = 0;
  /* Emerald (1) and Ruby/Sapphire (0, #313) share the 6-frame sheet layout: pocket + 1 */
  if (valid) frame = ((int)g <= 1) ? pocket + 1 : (int)k_pocket_frame_frlg[pocket];
  RomChromeBagSprite bs;
  artbuf_claim();          /* E3 review BLOCKING 2: about to overwrite mon_decomp */
  if (!rom_chrome_bag_sprite_load(s_bag_romchrome, (int)g, female, frame,
                                  (uint8_t*)mon_decomp, MON_DECOMP_BYTES, &bs)) return false;
  memcpy16(BAG_STAGE_TILES, bs.tiles, BAG_STAGE_SHEET / 2);
  memcpy16(BAG_STAGE_PAL, bs.pal, 16);
  return true;
}
static void rom_bag_sprite_blit(const BagLayout* L) {
  romchrome_blit_tiles(BAG_STAGE_TILES, BAG_STAGE_PAL, 0, 8, 8, L->anim_x, L->anim_y + L->rise);
}
#endif

/* Resting bag = the current pocket's OPEN frame — the games never show the
 * closed bag while browsing. Art-free fallback: the bg's baked closed bag
 * (or, artless with a wired ROM, the streamed sprite via the ROM rung above). */
static void bag_rest(const BagLayout* L, PkGame g, int female, int pocket) {
  BgFrame r = bag_anim(g, female, L->rise + pocket);
  if (r.blob) { bag_rect(L, r); return; }
#if !PDNA_BAG_ART_COMPILED
  if (rom_bag_sprite_stage(g, female, pocket)) rom_bag_sprite_blit(L);
#endif
}

/* The game's own pocket-switch animation: the CLOSED bag pops up `rise` px and
 * falls back 1 px per fall_wait frames — Emerald/FRLG 5 px at 1 px/frame
 * (SetBagVisualPocketId), RS 4 px at 1 px per 2 frames (sub_80A79EC) — then
 * the new pocket's open frame appears. One ~8.8 KiB ROM->VRAM blit per step.
 * No transient-animation art (compiled OR ROM -- see rom_bag_sprite_draw()'s
 * comment, the pop/fall frames are out of this track's budget) -> `break`
 * straight to the landed state, which bag_rest() below can still show via the
 * ROM rung even when the pop/fall itself cannot animate. */
static void pocket_anim(const BagLayout* L, PkGame g, int female, int pocket) {
  for (int i = 0; i < L->rise; i++) {
    BgFrame r = bag_anim(g, female, i);
    if (!r.blob) break;
    bag_rect(L, r);
    for (int w = 0; w < L->fall_wait; w++) s_vsync();
  }
#if !PDNA_BAG_ART_COMPILED
  bool staged = rom_bag_sprite_stage(g, female, pocket);   /* the old picture is still on screen */
  bg_restore(bag_bg(g, female), L->anim_x, L->anim_y, BAG_ANIM_W, 64 + L->rise);
  if (staged) rom_bag_sprite_blit(L);
#else
  bg_restore(bag_bg(g, female), L->anim_x, L->anim_y, BAG_ANIM_W, 64 + L->rise);  /* closed, landed */
  s_vsync();
  bag_rest(L, g, female, pocket);             /* the new pocket springs open */
#endif
}

/* P471-F: a sixth, pseudo pocket after the five bag pockets = the PC item storage (pk_pc_*). It is
 * only a view index here; POCKET_COUNT in gen3_items.h stays 5 for every other caller. */
#define POCKET_PC POCKET_COUNT
static int bagv_cap(PkGame g, int p)  { return p == POCKET_PC ? pk_pc_cap(g) : pk_pocket_cap(g, p); }
static uint16_t bagv_item(const uint8_t* sb1, PkGame g, int p, int sl) {
  return p == POCKET_PC ? pk_pc_item(sb1, g, sl) : pk_bag_item(sb1, g, p, sl);
}
static uint16_t bagv_qty(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int p, int sl) {
  return p == POCKET_PC ? pk_pc_qty(sb1, g, sl) : pk_bag_qty(sb1, sb2, g, p, sl);
}
static const char* bagv_name(int p) { return p == POCKET_PC ? PDNA_P471_PCITEMS : pk_pocket_name(p); }
/* the bag sprite has no PC frame: show the Items pocket open */
static int bagv_sprite(int p) { return p == POCKET_PC ? POCKET_ITEMS : p; }

/* pocket-name banner + (Emerald) the 5 switch dots, current pocket in red.
 * The restore rect is the layout's pkt_r* box — wider than the text window
 * where the banner graphic needs it ("Poke Balls" = 10 cols) and tall enough
 * to erase the dot markers. */
static void draw_header(BgFrame bg, const BagLayout* L, int pocket) {
  bg_restore(bg, L->pkt_rx, L->pkt_ry, L->pkt_rw, L->pkt_rh);
  /* proportional face: the 8-px cell face made "Poke Balls"/"TMs & HMs" overrun the baked pill (#332/#327) */
  /* B567-F6 row 12: the banner is proportional, so it can spell the balls as the item names do. */
  ui_ptext(L->pkt_tx, L->pkt_ty + 1, BINK, pocket == POCKET_BALLS ? PDNA_BAG_BALLS_BANNER : bagv_name(pocket));
  if (L->dot_x && pocket < POCKET_COUNT)
    ui_fill_rect(L->dot_x - 1 + pocket * 8, L->dot_y - 1, 4, 4, BCUR);
}

/* B567-F6 row 11: FireRed/LeafGreen's pane art has dashed rules at the game's row pitch, which our 10 px rows do
 * not match. After a restore there, paint the lines inside the pane in the pane's own colour (read just inside
 * its right edge, where no ink or rule reaches). A line whose two ends are not that colour is frame: left as is. */
static void __attribute__((noinline)) pane_unrule(const BagLayout* L, int x, int y, int w, int h) {
  const u16 flat = vid_mem[(L->list_y0 + 1) * SCREEN_WIDTH + L->list_x1 - 1];
  for (int r = y; r < y + h; r++) {
    const u16* line = &vid_mem[r * SCREEN_WIDTH];
    if (line[L->list_x0] == flat && line[L->list_x1 - 1] == flat) ui_fill_rect(x, r, w, 1, flat);
  }
}

/* The box round row `row` of the page: four sides, corners open. Its lines lie where no letter has ink. */
static void draw_box(const BagLayout* L, int row) {
  const int y = L->list_y0 + row * BAG_ROW_H, w = L->list_x1 - L->list_x0;
  ui_fill_rect(L->list_x0, y, w, 1, BBOX);
  ui_fill_rect(L->list_x0, y + BAG_ROW_H, w, 1, BBOX);
  ui_fill_rect(L->list_x0 - 1, y + 1, 1, BAG_ROW_H - 1, BBOX);
  ui_fill_rect(L->list_x1, y + 1, 1, BAG_ROW_H - 1, BBOX);
}

/* The background under a part of the list, the box's side columns included. */
static void pane_restore(BgFrame bg, const BagLayout* L, PkGame g, int y, int h) {
  bg_restore(bg, L->list_x0 - 1, y, L->list_x1 - L->list_x0 + 2, h);
  if (g == PK_FRLG) pane_unrule(L, L->list_x0, y, L->list_x1 - L->list_x0, h);
}

/* Put back what the box round row `row` of the page covered. */
static void __attribute__((noinline)) box_off(BgFrame bg, const BagLayout* L, PkGame g, int row) {
  const int y = L->list_y0 + row * BAG_ROW_H;
  pane_restore(bg, L, g, y, 1);
  pane_restore(bg, L, g, y + BAG_ROW_H, 1);
  bg_restore(bg, L->list_x0 - 1, y + 1, 1, BAG_ROW_H - 1);
  bg_restore(bg, L->list_x1, y + 1, 1, BAG_ROW_H - 1);
}

/* the box only (selection moved within the visible page): put back what the old one covered, draw the new one */
static void draw_cursor(BgFrame bg, const BagLayout* L, PkGame g, int top, int old, int sel) {
  box_off(bg, L, g, old - top);
  draw_box(L, sel - top);
}

/* Our own "No" sign (N, a small raised o, its underline), one byte a row, bit 0 = the left pixel. */
static const unsigned char k_no_sign[7] = { 0x09, 0x2B, 0x5B, 0x5D, 0x2D, 0x09, 0x79 };

/* A TM/HM row without its count: sign or HM, number, move name, all in the normal face (bag_tm.h).
 * count_x = where the count starts. */
static void __attribute__((noinline)) draw_tm_row(int nx, int y, int count_x, uint16_t id) {
  char num[4];
  int n = pk_tmhm_number(id);
  if (pk_item_is_hm(id)) {
    ui_ptext(nx, y, BINK, "HM");
    siprintf(num, "%d", n);
    ui_ptext(nx + BAG_TM_HM_DIGIT, y, BINK, num);
  } else {
    for (int r = 0; r < 7; r++)
      for (int c = 0; c < BAG_TM_SIGN_W; c++)
        if ((k_no_sign[r] >> c) & 1) vid_mem[(y + r) * SCREEN_WIDTH + nx + c] = BINK;
    siprintf(num, "%02d", n);
    ui_ptext(nx + BAG_TM_SIGN_ADV, y, BINK, num);
  }
  const char* name = pk_move_name(pk_tmhm_move(id));
  ui_ptext(bag_tm_name_x(nx, ui_ptext_w(name), count_x), y, BINK, name);
}

/* One row of the list: the background under it, then the name and, right-aligned, the quantity (name columns
 * fill whatever the pane leaves after the "x999" gutter). The Key Items pocket shows no quantity, matching the
 * games. */
static void __attribute__((noinline)) draw_row(BgFrame bg, const BagLayout* L, const uint8_t* sb1,
                      const uint8_t* sb2, PkGame g, int pocket, int sl, int i) {
  int nx = L->list_x0 + BAG_NAME_DX;             /* name column, just inside the box */
  int y = L->list_y0 + BAG_ROW_TEXT + i * BAG_ROW_H;
  pane_restore(bg, L, g, y - BAG_ROW_TEXT, BAG_ROW_H);
  uint16_t id = bagv_item(sb1, g, pocket, sl);
  if (id) {
    /* The quantity is right-aligned and measured FIRST, so the name gets every
     * pixel the number does not need. It ends at the pane's edge, as retail's does.
     * A fixed "x999" gutter would have cost 12 px on every row for a width almost
     * nothing uses. */
    int right = L->list_x1 - BAG_COUNT_DX;
    if (pocket != POCKET_KEY) {
      char q[8]; siprintf(q, "x%u", (unsigned)bagv_qty(sb1, sb2, g, pocket, sl));
      ui_ptext_right(right, y, BINK, q);       /* returns the END x, so the width is taken off here */
      right -= ui_ptext_w(q) + 4;              /* f3-18: the name stops short of the count */
    }
    if (pk_tmhm_move(id)) draw_tm_row(nx, y, right + 4, id);   /* the TM pocket, and a TM among the PC items */
    else {
      char nm[48];
      pk_item_label(id, nm, sizeof nm);
      ui_ptext_fit(nx, y, right - nx, BINK, nm);   /* every other item name fits whole (host_textfit) */
    }
  } else ui_ptext(nx, y, BDIM, "-");
}

/* B570: the page moved by one row (dir 1: the rows go up). The rows already on screen are carried over in VRAM,
 * from a vblank, instead of being drawn again; the caller draws the row that came into view. */
static void __attribute__((noinline)) scroll_rows(BgFrame bg, const BagLayout* L, PkGame g, int dir) {
  const int rows = BROWS(L), lines = (rows - 1) * BAG_ROW_H, words = (L->list_x1 - L->list_x0) / 2;
  VBlankIntrWait();
  box_off(bg, L, g, dir > 0 ? rows - 1 : 0);                  /* the box stood on the edge row */
  for (int k = 0; k < lines; k++) {                           /* ahead of the beam, and never over a line still to move */
    const int to = L->list_y0 + (dir > 0 ? k : lines - 1 - k + BAG_ROW_H);
    memcpy32(&vid_mem[to * SCREEN_WIDTH + L->list_x0], &vid_mem[(to + dir * BAG_ROW_H) * SCREEN_WIDTH + L->list_x0], words);
  }
  pane_restore(bg, L, g, L->list_y0, 1);                      /* FR's pane has rounded corners on its top line */
}

/* whole list pane. `was` = the top row on screen now, -1 = draw every row. */
static void draw_list(BgFrame bg, const BagLayout* L, const uint8_t* sb1,
                      const uint8_t* sb2, PkGame g, int pocket, int top, int sel, int was) {
  /* f3-14: no clear of the whole pane. Each row's background and text are drawn together, so a
   * change of pocket never shows an empty pane; what is under the last row is restored after. */
  int cap = bagv_cap(g, pocket);
  int i;
  if (was >= 0 && (top == was + 1 || top == was - 1)) {
    scroll_rows(bg, L, g, top - was);
    i = top > was ? BROWS(L) - 1 : 0;
    draw_row(bg, L, sb1, sb2, g, pocket, top + i, i);
  } else {
    for (i = 0; i < BROWS(L) && top + i < cap; i++) draw_row(bg, L, sb1, sb2, g, pocket, top + i, i);
    int below = L->list_y0 + i * BAG_ROW_H;                /* the pane under the last row */
    if (below < L->list_y1) pane_restore(bg, L, g, below, L->list_y1 - below);
  }
  draw_box(L, sel - top);                        /* last: its lower line is the next row's first line */
}

/* ---- description pane: word-wrap + AUTO-PAGING (BACKLOG 12d) --------------
 * Laid out in PIXELS with the proportional face (ui_ptext), the same way the
 * games do it — which is why retail fits a two-clause move description (about
 * 55 characters) in four short lines and our 8 px font could not. Most
 * descriptions now land on a single page; the pager stays for the few that don't
 * and flips every BAG_DESC_FLIP idle frames. The pane is PURE TEXT (full width,
 * no icon flow-around): the 24x24 item icon lives in the game's own icon slot
 * (L->icon_xy — the baked white square each game reserves for it, outside this
 * region; see bag_bg.h). */
#define BAG_DESC_FLIP 90                         /* ~1.5 s per page */
static int s_desc_pages = 1;                     /* pages of the CURRENT desc (set by draw_desc) */

/* Lay out ONE page starting at text offset *pi, advancing *pi past what it
 * consumed; draws only when `draw`. Every page uses the same row slots, measured
 * in pixels. When `multi`, the LAST row gives up ~22 px for the "n/m" page chip.
 * Returns true while text remains after this page. */
static bool desc_flow(const BagLayout* L, const char* s, int* pi, bool draw, bool multi) {
  int n = (int)strlen(s), i = *pi;
  for (int y = L->desc_y0 + 2; y + 8 <= L->desc_y1 - 2 && i < n; y += 9) {
    int x = L->desc_x0 + 6;
    int maxw = L->desc_x1 - x - 2;
    if (multi && y + 9 + 8 > L->desc_y1 - 2) maxw -= 22;   /* last row: room for "n/m" */
    if (maxw < 8) continue;
    int skip, take = ui_ptext_break(s + i, maxw, &skip);
    if (draw) {
      char line[48];
      if (take > (int)sizeof line - 1) take = (int)sizeof line - 1;
      memcpy(line, s + i, take); line[take] = 0;
      ui_ptext(x, y, L->desc_ink, line);
    }
    i += skip;
    while (i < n && s[i] == ' ') i++;
  }
  *pi = i;
  return i < n;
}

/* Repaints ONLY the desc pane rect + the game's icon slot (bg_restore) —
 * no flicker anywhere else. The icon goes in the chrome's own baked square
 * (L->icon_xy, outside the pane; (0,0) = this game shows no icon — RS), the
 * pane itself is pure text. Draws page `pg` (0-based, clamped) and the "n/m"
 * chip when it overflows; stores the page count in s_desc_pages for the idle
 * auto-flip. */
static void draw_desc(BgFrame bg, const BagLayout* L, const uint8_t* sb1,
                      PkGame g, int pocket, int sel, int pg) {
  VBlankIntrWait();                              /* f3-14: clear and redraw ahead of the beam */
  bg_restore(bg, L->desc_x0, L->desc_y0,
                L->desc_x1 - L->desc_x0, L->desc_y1 - L->desc_y0);
  if (L->icon_x | L->icon_y)                     /* the game's icon slot */
    bg_restore(bg, L->icon_x, L->icon_y, ITEM_ICON_W, ITEM_ICON_H);
  s_desc_pages = 1;
  uint16_t id = bagv_item(sb1, g, pocket, sel);
  if (!id) { ui_text(L->desc_x0 + 6, L->desc_y0 + 18, L->desc_ink, "(empty slot)"); return; }
  const char* s = app_item_desc(id);
  int i = 0;
  bool multi = desc_flow(L, s, &i, false, false); /* single page? then the plain layout */
  if (multi) {                                    /* count pages with the shortened last row */
    int total = 1; i = 0;
    while (desc_flow(L, s, &i, false, true)) total++;
    s_desc_pages = total;
  }
  if (pg >= s_desc_pages) pg = 0;
  i = 0;                                          /* skip to the page, then draw it */
  for (int p = 0; p < pg; p++) desc_flow(L, s, &i, false, multi);
  desc_flow(L, s, &i, true, multi);
  if (multi) {                                    /* "n/m" chip, bottom-right of the pane */
    int ylast = L->desc_y0 + 2;
    while (ylast + 9 + 8 <= L->desc_y1 - 2) ylast += 9;
    char b[8]; siprintf(b, "%d/%d", pg + 1, s_desc_pages);
    ui_ptext_right(L->desc_x1 - 2, ylast, L->desc_ink, b);
  }
  if (L->icon_x | L->icon_y)                     /* the icon is a decode, so it comes after the words */
    ui_sprite(L->icon_x, L->icon_y, ITEM_ICON_W, ITEM_ICON_H, app_item_icon(id));   /* NULL = no-op */
}

/* Every one of these calls fetches its OWN BgFrame right at the call site,
 * immediately before the blit that uses it — bag_bg(game, female), never a
 * `bg` local hoisted out and reused. This is not stylistic: see rom_chrome.h's
 * bag section and pdna_bag.c's rom_bag_frame() comment above. The compiled-
 * art rung is a cheap, stateless lookup, so this costs nothing extra when
 * PDNA_BAG_ART_COMPILED; the ROM rung genuinely redecodes every time, which is
 * the price of correctness against the interleaved item-icon decoder. */
/* One A press on a PC-items row. Key items are refused (they stay in the Bag); id 0 clears + compacts; the
 * store is pk_pc_set (qty 1..999, no gaps). Returns true when the list changed. */
static bool pc_edit(uint8_t* sb1, PkGame game, int sel) {
  uint16_t id = pick_item(pk_pc_item(sb1, game, sel));
  if (id == 0) return pk_pc_item(sb1, game, sel) ? pk_pc_set(sb1, game, sel, 0, 0) : false;   /* "none" on an empty slot: no change, no save prompt */
  if (id == 0xFFFF) return false;
  if (pk_item_pocket(id) == POCKET_KEY) { snd_deny(); bag_msg(PDNA_P471_PCITEMS, UI_WARN, PDNA_P471_PCITEMS_KEY, 0); return false; }
  uint16_t cq = pk_pc_qty(sb1, game, sel);
  uint32_t q = bag_number("QUANTITY", cq == 0 ? 1 : (cq > PK_PC_MAX_QTY ? PK_PC_MAX_QTY : cq), PK_PC_MAX_QTY);
  if (q == 0) return false;
  bool ok = pk_pc_set(sb1, game, sel, id, (uint16_t)q);
  if (!ok) { snd_deny(); bag_msg(PDNA_P471_PCITEMS, UI_WARN, "Cannot store that.", 0); }
  return ok;
}

bool bag_screen(uint8_t* sb1, const uint8_t* sb2, PkGame game, int female) {
  if (game < 0 || game > 2 || !bag_bg(game, female).blob) return false; /* defensive: callers gate on bag_bg() */
  const BagLayout* L = &BAG_LAYOUTS[game];
  int pocket = 0, sel = 0, top = 0, prev_sel = -1, desc_pg = 0;
  bool dirty = false, full = true, list = true, desc = true;
  int shown = -1;                              /* B570: the top row on screen; -1 = draw the whole list */
  /* BACKLOG #73 (speed parity): bag had no perf span. Enter cost = the whole first
   * pass below (chrome blit + list + desc), closed just before the first key wait. */
  bool perf_first_paint = true;
  perf_span_begin("bag");

  for (;;) {
    int cap = bagv_cap(game, pocket);
    if (sel >= cap) sel = cap - 1;
    if (sel < top)             { top = sel; list = true; }
    if (sel >= top + BROWS(L)) { top = sel - (BROWS(L) - 1); list = true; }

    if (full) {                                  /* whole chrome (entry / after picker+dialogs) */
      bg_restore(bag_bg(game, female), 0, 0, BAG_BG_W, BAG_BG_H);   /* 20 LZ77 pages ROM->VRAM */
      bag_rest(L, game, female, bagv_sprite(pocket));         /* bg bakes the CLOSED bag; show the pocket open */
      if (L->foot_y) {                           /* only where the chrome leaves a free strip */
        /* 1-row backing strip (#333): the hints sit on the wall's stripes otherwise */
        ui_fill_rect(L->foot_x - 2, L->foot_y - 1, 26 * 8 + 4, 9, UI_PANEL);
        ui_text(L->foot_x, L->foot_y, BFOOT, "A edit  L/R pocket  B done");
      }
      draw_header(bag_bg(game, female), L, pocket);
      list = true; full = false; shown = -1;
    }
    if (list) { draw_list(bag_bg(game, female), L, sb1, sb2, game, pocket, top, sel, shown); shown = top; list = false; desc = true; }
    else if (sel != prev_sel) { draw_cursor(bag_bg(game, female), L, game, top, prev_sel, sel); desc = true; }
    if (desc) { desc_pg = 0; draw_desc(bag_bg(game, female), L, sb1, game, pocket, sel, desc_pg); desc = false; }
    prev_sel = sel;
    if (perf_first_paint) { perf_first_paint = false; perf_span_end(); }

    /* s_wait, inlined so idle frames can AUTO-PAGE an overflowing description
     * (12d): every BAG_DESC_FLIP frames without input, show the next page —
     * only the desc pane rect repaints, nothing else flickers. */
    u16 k, fresh;
    {
      const u16 mask = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R | KEY_A | KEY_B;
      int idle = 0;
      do {
        s_vsync();
        fresh = key_hit(mask);
        k = fresh | key_repeat(mask & (KEY_UP | KEY_DOWN));
        if (!k && s_desc_pages > 1 && ++idle >= BAG_DESC_FLIP) {
          idle = 0;
          desc_pg = (desc_pg + 1) % s_desc_pages;
          draw_desc(bag_bg(game, female), L, sb1, game, pocket, sel, desc_pg);
        }
      } while (!k);
      if (fresh & (KEY_UP | KEY_DOWN)) snd_move();
      if (fresh & KEY_A) snd_ok();
      else if (fresh & KEY_B) snd_back();
    }
    if (k & KEY_B) return dirty;
    else if (k & KEY_UP)   { if (sel > 0) sel--; }
    else if (k & KEY_DOWN) sel++;                /* clamped to cap-1 above */
    else if (k & (KEY_L | KEY_R | KEY_LEFT | KEY_RIGHT)) {   /* switch POCKET (game: d-pad too) */
      snd_tab();
      pocket = (pocket + ((k & (KEY_R | KEY_RIGHT)) ? 1 : POCKET_PC)) % (POCKET_PC + 1);
      sel = top = 0; prev_sel = -1; list = true; shown = -1;
      /* BACKLOG #103 (speed): a pocket switch is a screen-enter in miniature (pocket anim +
       * header + list + desc), so it gets its own span, closed by the same first-paint hook
       * once the repaint below the loop top has run. */
      perf_first_paint = true; perf_span_begin("bag.pocket");
      pocket_anim(L, game, female, bagv_sprite(pocket));  /* closed bag pops + the pocket opens */
      VBlankIntrWait();                       /* f3-14: the pocket strip is never scanned out empty */
      draw_header(bag_bg(game, female), L, pocket);
    } else if ((k & KEY_A) && pocket == POCKET_PC) {   /* PC items: same picker + quantity, plaintext store */
      if (pc_edit(sb1, game, sel)) dirty = true;
      full = true;
    } else if (k & KEY_A) {                      /* the plain tab's edit powers, verbatim */
      uint16_t cur = pk_bag_item(sb1, game, pocket, sel);
      uint16_t id = pick_item(cur);
      full = true;                               /* the picker/OSK/dialogs took the screen */
      if (id == 0) { pk_bag_set(sb1, sb2, game, pocket, sel, 0, 0); dirty = true; }   /* clear slot */
      else if (id != 0xFFFF) {
        uint16_t q = (uint16_t)bag_number("QUANTITY", pk_bag_qty(sb1, sb2, game, pocket, sel) ? pk_bag_qty(sb1, sb2, game, pocket, sel) : 1, 999);
        int dp = pk_item_pocket(id);
        if (dp == pocket) { pk_bag_set(sb1, sb2, game, pocket, sel, id, q); dirty = true; }
        else {                                   /* wrong pocket: route to the item's real pocket */
          int dcap = pk_pocket_cap(game, dp), dest = -1;
          for (int s = 0; s < dcap; s++) { uint16_t it = pk_bag_item(sb1, game, dp, s);
                                           if (it == id) { dest = s; break; } if (it == 0 && dest < 0) dest = s; }
          if (dest < 0) { snd_deny(); bag_msg("POCKET FULL", UI_WARN, pk_pocket_name(dp), "is full."); }
          else { pk_bag_set(sb1, sb2, game, dp, dest, id, q); dirty = true;
                 char m[40]; siprintf(m, "Put in %s.", pk_pocket_name(dp)); bag_msg("RIGHT POCKET", UI_OK, m, 0); }
        }
      }
    }
  }
}

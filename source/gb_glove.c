/* gb_glove: see gb_glove.h. OAM is written directly, right after a VBlankIntrWait
 * (Mode-3 screens have no OAM shadow). One byte of state so hide/off while already
 * hidden cost nothing. */
#include <tonc.h>
#include "gb_glove.h"
#include "box_oam.h"
#include "pdna_layout.h"   /* PDNA_A2_DIM_W/H */

#define GG_TID      512   /* first OBJ tile that exists in Mode 3 */
#define GG_BANK_WH  13
#define GG_BANK_OR  14

static u8 s_gg_shown;   /* 1 while the sprite is visible */
static u8 s_gg_dlg;     /* B541: 1 while a dialog holds it hidden; s_gg_dx/dy/do = where it stood */
static int s_gg_dx, s_gg_dy, s_gg_do;

static void gg_put(int x, int y, int orange) {
  u16 a0 = ATTR0_SQUARE | ATTR0_4BPP | (y & ATTR0_Y_MASK);
  obj_set_attr(&oam_mem[0], a0, ATTR1_SIZE_32 | (x & ATTR1_X_MASK),
               ATTR2_ID(GG_TID) | ATTR2_PRIO(0) | ATTR2_PALBANK(orange ? GG_BANK_OR : GG_BANK_WH));
}

void gbglove_on(void) {
  /* the orange bank first, white last: the white call leaves the ROM-palette-ready
   * flag describing bank 13, and the tile upload needs it set */
  boxoam_glove_pal(&pal_obj_mem[GG_BANK_OR * 16], 1);
  boxoam_glove_pal(&pal_obj_mem[GG_BANK_WH * 16], 0);
  boxoam_glove_upload(GG_TID, 0);
  VBlankIntrWait();
  oam_init(oam_mem, 128);
  s_gg_shown = 0; s_gg_dlg = 0;
  REG_DISPCNT |= DCNT_OBJ | DCNT_OBJ_1D;
}

void gbglove_place(int tip_x, int tip_y, int orange) {
  VBlankIntrWait();
  gg_put(tip_x - BOXOAM_GLOVE_TIP_X, tip_y - BOXOAM_GLOVE_TIP_Y, orange);
  s_gg_shown = 1; s_gg_dlg = 0;
  s_gg_dx = tip_x; s_gg_dy = tip_y; s_gg_do = orange;
}

void gbglove_hide(void) {
  if (!s_gg_shown) return;
  VBlankIntrWait();
  obj_hide(&oam_mem[0]);
  s_gg_shown = 0;
}

void gbglove_dialog_hide(void) {
  if (!s_gg_shown) return;
  gbglove_hide();
  s_gg_dlg = 1;
}

void gbglove_dialog_end(void) {
  if (!s_gg_dlg) return;
  gbglove_place(s_gg_dx, s_gg_dy, s_gg_do);
}

void gbglove_panel(int wide) {
  if (!s_gg_shown && !s_gg_dlg) return;
  const int x0 = s_gg_dx - BOXOAM_GLOVE_TIP_X, y0 = s_gg_dy - BOXOAM_GLOVE_TIP_Y;
  if (wide || x0 < PDNA_A2_DIM_W || y0 < 16 || y0 + 32 > PDNA_A2_DIM_H) {
    if (s_gg_shown) { gbglove_hide(); s_gg_dlg = 1; }
  } else {
    gbglove_dialog_end();
  }
}

void gbglove_off(void) {
  s_gg_dlg = 0;
  gbglove_hide();
  REG_DISPCNT &= ~DCNT_OBJ;
}

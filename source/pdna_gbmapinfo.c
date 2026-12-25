/* P472-M1: the shared Game Boy map info page. See pdna_gbmapinfo.h. */
#include <tonc.h>
#include <string.h>

#include "pdna_gbmapinfo.h"
#include "pdna_layout.h"    /* PDNA_GBINFO_*, PDNA_ML_INFO_FOOT */
#include "ui.h"
#include "snd.h"

/* S0-MOVE: file-local strings that pdna_layout.h does not carry yet (28 columns of 8 px at x 4). */
static const char k_gbi_here1[]  = "map %u  at (%u,%u)";           /* S0-MOVE */
static const char k_gbi_here2[]  = "map %u.%u  at (%u,%u)";        /* S0-MOVE */
static const char k_gbi_fused[]  = "(built in)";                   /* S0-MOVE */
static const char k_gbi_foot2[]  = "B back";                       /* S0-MOVE */
static const char k_gbi_nomap[]  = "Could not read this map.";     /* S0-MOVE */

static void gbi_wait_vbl(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }

/* Rows of the page for a readable map. noinline + one 40-byte line buffer keeps the frame small. */
static void __attribute__((noinline)) gbi_rows(const GbMapInfo* in) {
  char l[40];
  if (in->ok || !in->err || strcmp(in->err, PDNA_GBINFO_NO_ROM) != 0) {   /* no ROM: no name, no "0 maps" */
    siprintf(l, PDNA_GBINFO_ROM_FMT, in->rom[0] ? in->rom : k_gbi_fused);
    ui_text(4, 20, UI_OK, l);
    if (in->gen == 2) siprintf(l, PDNA_GBINFO_COUNT2_FMT, (unsigned)in->groups, (unsigned)in->maps);
    else              siprintf(l, PDNA_GBINFO_COUNT1_FMT, (unsigned)in->maps);
    ui_text(4, 30, UI_DIM, l);
  }

  ui_hline(0, 42, UI_SCR_W, UI_BORDER);
  ui_text(4, 46, UI_TITLE, PDNA_GBINFO_HERE);
  if (!in->ok) {
    ui_ptext_fit(4, 70, PDNA_GBINFO_ERR_MAXW, UI_WARN, in->err ? in->err : k_gbi_nomap);
    return;
  }
  if (in->gen == 2) siprintf(l, k_gbi_here2, (unsigned)in->group, (unsigned)in->num, (unsigned)in->x, (unsigned)in->y);
  else              siprintf(l, k_gbi_here1, (unsigned)in->num, (unsigned)in->x, (unsigned)in->y);
  ui_text(4, 58, UI_TEXT, l);
  siprintf(l, PDNA_GBINFO_SIZE_FMT, (unsigned)in->w, (unsigned)in->h);
  ui_text(4, 70, UI_TEXT, l);
  siprintf(l, PDNA_GBINFO_EVENTS_FMT, (unsigned)in->people, (unsigned)in->warps, (unsigned)in->signs);
  ui_text(4, 82, UI_TEXT, l);
  if (in->note) ui_text(4, 94, UI_WARN, in->note);
}

/* B542b: the game line sits under b542a's note, whatever the map read said (SEL must work on a page that cannot read). */
static void gbi_game(const GbMapInfo* in) {
  if (in->game_line[0]) ui_text(4, 106, UI_TEXT, in->game_line);
}

int gbmapinfo_page(const GbMapInfo* in) {
  if (!in) return GBMAPINFO_BACK;
  ui_clear();
  ui_text(4, 4, UI_TITLE, PDNA_GBINFO_TITLE);
  ui_hline(0, 14, UI_SCR_W, UI_BORDER);
  gbi_rows(in);
  gbi_game(in);
  ui_hline(0, 137, UI_SCR_W, UI_BORDER);
  /* B567: the footer names only the keys that do something on this page: no view and no lists without a readable map. */
  if (in->ok)        ui_text(4, 141, UI_DIM, in->game ? PDNA_GBINFO_FOOT_GAME : PDNA_GBINFO_FOOT);
  else if (in->game) ui_text(4, 141, UI_DIM, PDNA_GBINFO_FOOT_SEL);
  ui_text(4, 151, UI_DIM, in->lists && in->ok ? PDNA_ML_INFO_FOOT : k_gbi_foot2);

  for (int i = 0; i < 0x7FFFFFF; i++) {   /* bounded: a human takes a key long before this */
    gbi_wait_vbl();
    u16 k = key_hit(KEY_A | KEY_B | KEY_START | KEY_SELECT);
    if (k & KEY_B) { snd_back(); return GBMAPINFO_BACK; }
    if (k & KEY_A) {
      if (in->ok) return GBMAPINFO_VIEW;
      snd_deny();
    }
    if (k & KEY_SELECT) {
      if (in->game) return GBMAPINFO_GAME;
      snd_deny();
    }
    if (k & KEY_START) {
      if (in->lists && in->ok) return GBMAPINFO_LISTS;
      snd_deny();
    }
  }
  return GBMAPINFO_BACK;
}

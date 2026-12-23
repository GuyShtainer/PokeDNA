/*
 * Decor screen (P471 G2-1): the secret-base decoration inventory editor. Pure logic lives in
 * gen3_decor.c (add/remove/put-away, id -> category); this file is only the plain Mode-3 UI over
 * it. Static state is EWRAM_BSS and small (names cache 2 KiB); nothing here touches the SD card
 * or reads the ROM while one is busy.
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_decor.h"
#include "gen3_decor.h"
#include "gen3_sbdecor.h"
#include "gen3_mon.h"        /* gen3_decode_name */
#include "pdna_layout.h"     /* PDNA_P471_DECOR_* strings */
#include "ui.h"
#include "snd.h"
#include "artbuf.h"          /* mon_decomp, artbuf_claim */

#define DC_ENTRY_BYTES 32    /* gDecorations entry: id, name[16] at +1 ... */
#define DC_NAME_LEN    16
#define DC_MAX_IDS     40    /* largest list: a category's held ids (cap 40) */
#define DC_ROWS        12
#define DC_ROW_H       10

enum { K_CATS, K_HELD, K_ACT, K_ADD, K_AWAY, K_PICK };
enum { R_BACK = -1, R_PREV = -2, R_NEXT = -3 };

/* All state lives in the shared 8 KiB mon_decomp buffer (this screen shows no art, so nothing else
 * decodes into it while it runs): ZERO new EWRAM, the build's headroom is 744 B. */
typedef struct {
  uint8_t*       sb1;
  const RomCtx*  rc;
  PkGame         g;
  bool           dirty;
  bool           any_id;              /* the picker in a friend's base: every id, no counts */
  int            cat;
  int            n;                   /* entries in ids[] */
  uint8_t        ids[DC_MAX_IDS];
  char           nm[121][DC_NAME_LEN + 1];   /* "" = not cached yet */
} DcS;

_Static_assert(sizeof(DcS) <= MON_DECOMP_BYTES, "decor state fits mon_decomp");
static DcS* s;
static const char* const kCat[DC_CATS] = PDNA_P471_DECOR_CATS;
static const char* const kAct[3] = { "Add", "Remove one", PDNA_P471_DECOR_PUTAWAY };

static void d_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }

static void d_msg(u16 col, const char* l1, const char* l2) {
  ui_clear();
  ui_panel(16, 48, 208, 70, UI_PANEL, col);
  ui_text(28, 58, col, PDNA_P471_DECOR_NAV);
  if (l1) ui_text(28, 80, UI_TEXT, l1);
  if (l2) ui_text(28, 92, UI_DIM, l2);
  ui_text(28, 104, UI_DIM, "Press A");
  u16 k;
  do { d_vsync(); k = key_hit(KEY_A | KEY_B); } while (!k);
}

void decor_name(const RomCtx* rc, uint8_t id, char out[17]) {
  out[0] = 0;
  uint32_t table = rc ? sbdecor_table(rc) : 0;
  uint8_t raw[DC_NAME_LEN];
  if (id >= 1 && id <= 120 && table &&
      rom_read_at(rc, table + (uint32_t)id * DC_ENTRY_BYTES + 1, raw, sizeof raw))
    gen3_decode_name(out, DC_NAME_LEN + 1, raw, DC_NAME_LEN);
  if (!out[0]) siprintf(out, "No. %u", (unsigned)id);
}

/* The name, cached per id. */
static const char* d_name(uint8_t id) {
  if (id == 0 || id > 120) return "?";
  char* o = s->nm[id];
  if (!o[0]) decor_name(s->rc, id, o);
  return o;
}

/* Row text for list `kind`, entry i. */
static void d_row(int kind, int i, char* l, int lc, char* r, int rc_) {
  l[0] = r[0] = 0;
  if (kind == K_CATS) {
    siprintf(l, "%s", kCat[i]);
    if (!s->any_id) siprintf(r, PDNA_P471_DECOR_USED_FMT, dc_used(s->sb1, s->g, i), dc_cap(s->g, i));
  } else if (kind == K_ACT) {
    siprintf(l, "%s", kAct[i]);
  } else {
    uint8_t id = s->ids[i];
    siprintf(l, "%s", d_name(id));
    if (kind == K_HELD) siprintf(r, "x%d  placed %d", dc_held(s->sb1, s->g, id), dc_placed(s->sb1, s->g, id));
    else if (kind == K_ADD) siprintf(r, "x%d", dc_held(s->sb1, s->g, id));
    else if (kind == K_PICK && !s->any_id) siprintf(r, "x%d", dc_held(s->sb1, s->g, id) - dc_placed(s->sb1, s->g, id));
  }
  (void)lc; (void)rc_;
}

static void d_draw(int kind, const char* title, const char* foot, int n, int sel, int top) {
  char l[32], r[32];
  ui_clear();
  ui_ptext(8, 5, UI_TITLE, title);
  ui_hline(4, 17, 232, UI_BORDER);
  if (n == 0) ui_ptext(12, 24, UI_DIM, "(none)");
  for (int i = 0; i < DC_ROWS && top + i < n; i++) {
    int y = 22 + i * DC_ROW_H, e = top + i;
    bool on = (e == sel);
    if (on) ui_fill_rect(4, y - 1, 232, DC_ROW_H, UI_SEL);
    d_row(kind, e, l, (int)sizeof l, r, (int)sizeof r);
    u16 ink = on ? UI_SELTEXT : UI_TEXT;
    ui_ptext_fit(10, y, 130, ink, l);
    if (r[0]) ui_ptext_right(232, y, on ? UI_SELTEXT : UI_DIM, r);
  }
  ui_hline(4, 144, 232, UI_BORDER);
  ui_ptext(8, 148, UI_DIM, foot);
}

/* One list screen. Returns the chosen entry (A), R_BACK (B), or R_PREV/R_NEXT (L/R, when lr). */
static int d_list(int kind, const char* title, const char* foot, int n, int* sel, bool lr) {
  int top = 0;
  const u16 mask = KEY_UP | KEY_DOWN | KEY_A | KEY_B | (lr ? (KEY_L | KEY_R) : 0);
  for (int guard = 0; guard < 100000; guard++) {
    if (*sel >= n) *sel = n - 1;
    if (*sel < 0) *sel = 0;
    if (*sel < top) top = *sel;
    if (*sel >= top + DC_ROWS) top = *sel - (DC_ROWS - 1);
    d_draw(kind, title, foot, n, *sel, top);
    u16 k, fresh;
    do {
      d_vsync();
      fresh = key_hit(mask);
      k = fresh | key_repeat(mask & (KEY_UP | KEY_DOWN));
    } while (!k);
    if (fresh & (KEY_UP | KEY_DOWN)) snd_move();
    if (k & KEY_B) { snd_back(); return R_BACK; }
    if (k & KEY_A) { if (n > 0 || kind == K_HELD) { snd_ok(); return *sel; } }
    else if (k & KEY_L) { snd_tab(); return R_PREV; }
    else if (k & KEY_R) { snd_tab(); return R_NEXT; }
    else if (k & KEY_UP)   { if (*sel > 0) (*sel)--; }
    else if (k & KEY_DOWN) { if (*sel + 1 < n) (*sel)++; }
  }
  return R_BACK;
}

/* Unique held ids of the current category, in slot order. */
static void d_fill_held(void) {
  s->n = 0;
  for (int i = 0; i < dc_cap(s->g, s->cat); i++) {
    uint8_t id = dc_get(s->sb1, s->g, s->cat, i);
    bool seen = false;
    for (int k = 0; k < s->n; k++) if (s->ids[k] == id) seen = true;
    if (id && !seen && s->n < DC_MAX_IDS) s->ids[s->n++] = id;
  }
}

static void d_add(void) {
  int sel = 0;
  s->n = 0;
  for (int id = 1; id <= 120; id++)
    if (dc_id_category((uint8_t)id) == s->cat && s->n < DC_MAX_IDS) s->ids[s->n++] = (uint8_t)id;
  int r = d_list(K_ADD, kCat[s->cat], "A add  B back", s->n, &sel, false);
  if (r < 0) return;
  if (dc_add(s->sb1, s->g, s->cat, s->ids[r])) s->dirty = true;
  else { snd_deny(); d_msg(UI_WARN, "No room in this category.", 0); }
}

static void d_remove(uint8_t id) {
  for (int i = 0; i < dc_cap(s->g, s->cat); i++) {
    if (dc_get(s->sb1, s->g, s->cat, i) != id) continue;
    if (dc_remove(s->sb1, s->g, s->cat, i)) { s->dirty = true; snd_ok(); }
    else { snd_deny(); d_msg(UI_WARN, PDNA_P471_DECOR_ALLPLACED_L1, PDNA_P471_DECOR_ALLPLACED_L2); }
    return;
  }
}

static void d_away(void) {
  int sel = 0;
  if (dc_placed_bad(s->sb1, s->g) > 0) { snd_deny(); d_msg(UI_WARN, PDNA_B531_DECOR_BAD_L1, PDNA_B531_DECOR_BAD_L2); }
  for (int guard = 0; guard < 64; guard++) {
    s->n = dc_placed_list(s->sb1, s->g, s->ids);
    int r = d_list(K_AWAY, PDNA_P471_DECOR_PUTAWAY, "A put away  B back", s->n, &sel, false);
    if (r < 0) return;
    const int was = s->n;
    if (dc_put_away(s->sb1, s->g, r)) {
      s->dirty = true;
      if (dc_placed_list(s->sb1, s->g, s->ids) < was - 1) d_msg(UI_TITLE, PDNA_SBD_AWAY_DOLLS, 0);
    }
  }
}

static void d_actions(int sel_row) {
  int sel = 0;
  uint8_t id = (s->n > 0 && sel_row < s->n) ? s->ids[sel_row] : 0;
  int r = d_list(K_ACT, kCat[s->cat], "A choose  B back", 3, &sel, false);
  if (r == 0) d_add();
  else if (r == 1 && id) d_remove(id);
  else if (r == 2) d_away();
}

static void d_category(int cat) {
  int sel = 0;
  s->cat = cat;
  for (int guard = 0; guard < 100000; guard++) {
    d_fill_held();
    int r = d_list(K_HELD, kCat[s->cat], "A actions  L/R category  B back", s->n, &sel, true);
    if (r == R_BACK) return;
    if (r == R_PREV || r == R_NEXT) { s->cat = dc_cat_step(s->g, s->cat, r == R_NEXT ? 1 : -1); sel = 0; }
    else d_actions(r);
    if (s->cat < 0) return;
  }
}

static bool d_open(uint8_t* sb1, PkGame game, const RomCtx* rc) {
  if (!sb1 || dc_cat_count(game) == 0) return false;
  if ((((uintptr_t)mon_decomp) & 3u) != 0) return false;
  artbuf_claim();                      /* we overwrite mon_decomp: bump the epoch first */
  s = (DcS*)(void*)mon_decomp;
  memset(s, 0, sizeof *s);
  s->sb1 = sb1; s->g = game; s->rc = rc;
  return true;
}

static void d_close(void) {
  artbuf_claim();                      /* leave no stale 'picture' behind */
  s = 0;
}

bool decor_screen(uint8_t* sb1, PkGame game, const RomCtx* rc) {
  if (!d_open(sb1, game, rc)) return false;
  int sel = 0;
  for (int guard = 0; guard < 100000; guard++) {
    int r = d_list(K_CATS, PDNA_P471_DECOR_NAV, "A open  B done", dc_cat_count(game), &sel, false);
    if (r < 0) break;
    d_category(r);
  }
  bool dirty = s->dirty;
  d_close();
  return dirty;
}

/* The ids of category `cat` a picker offers. */
static void d_fill_pick(int cat) {
  s->cat = cat;
  s->n = 0;
  for (int id = 1; id <= 120; id++) {
    if (dc_id_category((uint8_t)id) != cat || s->n >= DC_MAX_IDS) continue;
    if (!s->any_id && dc_held(s->sb1, s->g, (uint8_t)id) - dc_placed(s->sb1, s->g, (uint8_t)id) <= 0) continue;
    s->ids[s->n++] = (uint8_t)id;
  }
}

int __attribute__((noinline)) decor_pick(uint8_t* sb1, PkGame game, const RomCtx* rc, bool friend_base) {
  if (!d_open(sb1, game, rc)) return 0;
  s->any_id = friend_base;
  int got = 0, total = 0;
  for (int c = 0; c < dc_cat_count(game); c++) { d_fill_pick(c); total += s->n; }
  if (!total) d_msg(UI_WARN, PDNA_SBD_NOFREE, 0);
  else {
    int sel = 0;
    for (int guard = 0; guard < 100000 && !got; guard++) {
      int c = d_list(K_CATS, PDNA_SBD_PICK_TITLE, PDNA_SBD_PICK_CATFOOT, dc_cat_count(game), &sel, false);
      if (c < 0) break;
      int isel = 0;
      d_fill_pick(c);
      int r = d_list(K_PICK, kCat[c], PDNA_SBD_PICK_FOOT, s->n, &isel, false);
      if (r >= 0) got = s->ids[r];
    }
  }
  d_close();
  return got;
}

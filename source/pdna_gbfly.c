/*
 * Gen-1/2 Fly destinations -- see pdna_gbfly.h for the full design note (BACKLOG
 * #90). Shape copied from source/pdna_fly.c (the Gen-3 screen this mirrors): a
 * scrolling list, A toggles, B asks to save.
 */
#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_gbfly.h"
#include "gb_fly.h"
#include "gb_trainer.h"    /* gbt_read / GbTrainer -- the badge line                */
#include "pdna_gen12.h"    /* gb_persist                                            */
#include "ui.h"
#include "snd.h"
#include "rmbl.h"
#include "pdna_app.h"      /* app_can_edit / app_confirm                            */

static void s_vsync(void) { VBlankIntrWait(); snd_vblank(); key_poll(); }
static u16  s_wait(u16 mask) {
  u16 k; do { s_vsync(); k = key_hit(mask); } while (!k);
  if      (k & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT)) snd_move();
  else if (k & KEY_A)      snd_ok();
  else if (k & KEY_B)      snd_back();
  return k;
}

static void s_msg(const char* title, u16 ink, const char* l1, const char* l2) {
  ui_clear();
  ui_panel(12, 50, 216, l2 ? 60 : 50, UI_PANEL, UI_BORDER);
  ui_text(20, 58, ink, title);
  ui_hline(16, 70, 208, UI_BORDER);
  if (l1) ui_text(20, 76, UI_TEXT, l1);
  if (l2) ui_text(20, 86, UI_TEXT, l2);
  ui_text(20, l2 ? 96 : 86, UI_DIM, "A ok");
  s_wait(KEY_A | KEY_B);
}

/* ---- destination names (reference-cited; see pdna_gbfly.h's header note) ---- */

static const char* const kGen1Names[11] = {
  "Pallet Town", "Viridian City", "Pewter City", "Cerulean City", "Lavender Town",
  "Vermilion City", "Celadon City", "Fuchsia City", "Cinnabar Island",
  "Indigo Plateau", "Saffron City",
};

/* index order == SPAWN_* enum order (map_data_constants.asm); "spn" marks the four
 * spawn-only entries the real Fly menu (flypoints.asm) never offers as a destination. */
static const char* const kGen2Names[28] = {
  "Spawn: Home", "Spawn: Debug", "Pallet Town", "Viridian City", "Pewter City",
  "Cerulean City", "Rock Tunnel", "Vermilion City", "Lavender Town", "Saffron City",
  "Celadon City", "Fuchsia City", "Cinnabar Island", "Indigo Plateau",
  "New Bark Town", "Cherrygrove City", "Violet City", "Union Cave", "Azalea Town",
  "Cianwood City", "Goldenrod City", "Olivine City", "Ecruteak City", "Mahogany Town",
  "Lake of Rage", "Blackthorn City", "Silver Cave", "Fast Ship",
};

static bool gen2_is_flypoint(int idx) {
  return idx != 0 && idx != 1 && idx != 17 && idx != 27;   /* HOME/DEBUG/UNION_CAVE/FAST_SHIP */
}

static const char* fly_name(bool gen1, int idx) {
  if (gen1) return (idx >= 0 && idx < 11) ? kGen1Names[idx] : "?";
  return (idx >= 0 && idx < 28) ? kGen2Names[idx] : "?";
}

static const char* fly_tag(bool gen1, int idx) {
  if (gen1) return "";
  return gen2_is_flypoint(idx) ? "" : "spn";
}

/* The badge line -- parity with pdna_fly.c's g3fly_badge_ok/its paint block. Gen 1's
 * Fly gate is start_sub_menus.asm:132-134 (`bit BIT_THUNDERBADGE, a`, BIT_THUNDERBADGE
 * == 2, pokered constants/ram_constants.asm:58); Gen 2's is
 * pokecrystal/engine/events/overworld.asm:559-561 (`ld de, ENGINE_STORMBADGE` /
 * CheckBadge), STORMBADGE == bit 5 of wJohtoBadges (ram_constants.asm's const_def:
 * ZEPHYR=0, HIVE=1, PLAIN=2, FOG=3, MINERAL=4, STORM=5). An unreadable trainer block
 * (gbt_read returns false) answers false -- never claim OK on a read failure. */
static bool gbfly_badge_ok(const GbSession* s, bool gen1) {
  GbTrainer t;
  if (!gbt_read(s, &t)) return false;
  return gen1 ? (t.badges & (1u << 2)) != 0 : (t.badges_johto & (1u << 5)) != 0;
}

/* Same paint-diff shape as pdna_fly.c's FlyPaint -- stack-local, not a static (a
 * fresh call always starts invalid). */
typedef struct { uint32_t gen; int top, sel; bool valid; } GbFlyPaint;

static void gbfly_row_paint(const GbSession* s, bool gen1, int idx, int y, bool sel) {
  bool set = gbfy_get(s, idx);
  char l[48];
  /* 17 + 4 + 3 = 24 columns at x=4 -> 192 px, inside the 240 px screen. The precision
   * TRUNCATES: Gen 2's longest name is "Cherrygrove City" (16), so .15 cut it to
   * "Cherrygrove Cit" (b90 review D2). pdna_fly.c's row carries the same widening. */
  siprintf(l, "%-18.17s%-4s%s", fly_name(gen1, idx), set ? "ON" : "off", fly_tag(gen1, idx));
  ui_fill_rect(4, y, 232, UI_ROW_H, UI_BG);
  ui_text_sel(4, y, 232, sel, set ? UI_OK : UI_DIM, l);
}

static void gbfly_header_paint(int on, int tot) {
  char l[16];
  siprintf(l, "%d/%d", on, tot);
  ui_text(200, 4, on == tot ? UI_OK : UI_DIM, l);
}

void pdna_gb_fly(GbSession* s, bool can_edit) {
  if (!s) return;
  GbGame g = gbfy_game(s);
  int n = gbfy_count(g);
  if (n <= 0) {
    s_msg("FLY", UI_DIM, "No fly destinations for", "this save.");
    return;
  }
  bool gen1 = (s->gen == GB_GEN1);
  rmbl_fire(RCUE_ROOM);

  int sel = 0, top = 0;
  bool dirty = false;
  bool toggled = false;
  /* Gen 2 needs a THIRD footer line (the spn legend) where Gen 3 has only two, so it
   * gives up one visible row: with vis == 12 the last row occupies y=128..135 and the
   * legend at y=134 was clipped by both that row and the y=140 rule (b90 re-verify R1). */
  const int vis = gen1 ? 12 : 11;
  GbFlyPaint pv;
  memset(&pv, 0, sizeof pv);

  for (;;) {
    if (sel < top) top = sel;
    else if (sel >= top + vis) top = sel - vis + 1;
    if (top > n - vis) top = n - vis;
    if (top < 0) top = 0;

    int on = 0;
    for (int i = 0; i < n; i++) if (gbfy_get(s, i)) on++;

    bool full = !pv.valid || pv.gen != ui_clear_gen() || top != pv.top;

    if (full) {
      ui_clear();
      ui_text(4, 4, UI_TITLE, "FLY DESTINATIONS");
      gbfly_header_paint(on, n);
      ui_hline(0, 14, UI_SCR_W, UI_BORDER);

      for (int i = 0; i < vis && top + i < n; i++)
        gbfly_row_paint(s, gen1, top + i, 18 + i * 10, top + i == sel);

      ui_hline(0, 140, UI_SCR_W, UI_BORDER);
      if (!gen1)
        ui_text(4, 130, UI_DIM, PDNA_GBFLY_SPN_LEGEND);   /* 130..137: clear of the last row (118..125) and the y=140 rule */
      /* The badge line is the difference between "this feature is broken" and "I
       * understand what this does" (pdna_fly.c's own comment, same shape here). */
      if (gbfly_badge_ok(s, gen1))
        ui_text(4, 144, UI_OK, PDNA_GBFLY_BADGE_OK);
      else
        ui_text(4, 144, UI_WARN, gen1 ? PDNA_GBFLY_NO_THUNDER : PDNA_GBFLY_NO_STORM);
      ui_text(4, 152, UI_DIM, can_edit ? PDNA_GBFLY_HINT_EDIT : app_gb_readonly_footer());
    } else {
      if (sel != pv.sel) {
        gbfly_row_paint(s, gen1, pv.sel, 18 + (pv.sel - top) * 10, false);
        gbfly_row_paint(s, gen1, sel,    18 + (sel    - top) * 10, true);
      } else if (toggled) {
        gbfly_row_paint(s, gen1, sel, 18 + (sel - top) * 10, true);
      }
      if (toggled) {
        ui_fill_rect(200, 4, UI_SCR_W - 200, UI_ROW_H, UI_BG);
        gbfly_header_paint(on, n);
      }
    }

    pv.top = top; pv.sel = sel; pv.gen = ui_clear_gen(); pv.valid = true;
    toggled = false;

    u16 k = s_wait(KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_A | KEY_B | KEY_START);
    if (k & KEY_B) break;
    if (k & KEY_UP)    sel = sel ? sel - 1 : n - 1;
    if (k & KEY_DOWN)  sel = (sel + 1) % n;
    if (k & KEY_LEFT)  { sel -= vis; if (sel < 0) sel = 0; }
    if (k & KEY_RIGHT) { sel += vis; if (sel >= n) sel = n - 1; }

    if (k & (KEY_A | KEY_START)) {
      if (!can_edit) {
        snd_deny();
        s_msg("READ-ONLY", UI_WARN, app_gb_readonly_why(), 0);
        pv.valid = false;
        continue;
      }
    }

    if (k & KEY_START) {
      if (!app_confirm("Mark all towns visited?", "Skips story order.")) continue;
      /* Skip the spawn-only rows via the same "spn" predicate the row/legend paint
       * uses (fly_tag): Gen 1 never tags a row, so nothing is skipped there; Gen 2's
       * four respawn-only spots (Home/Debug/Union Cave/Fast Ship) are never a real
       * Fly-menu destination (see pdna_gbfly.h's header note), so mark-all leaves
       * them exactly as found instead of silently flagging a spot the cartridge's
       * own Fly menu never offers. */
      int ch = 0;
      for (int i = 0; i < n; i++) {
        if (fly_tag(gen1, i)[0] != '\0') continue;   /* spn: spawn-only, never offered */
        if (!gbfy_get(s, i) && gbfy_set(s, i, true) == GBS_OK) ch++;
      }
      if (ch) { dirty = true; rmbl_fire(RCUE_EDIT); }
      char l[48];
      siprintf(l, "%d newly marked.", ch);
      s_msg("MARKED", UI_OK, l, gen1 ? 0 : "Spawn-only rows untouched.");
      pv.valid = false;               /* s_msg clears the screen before drawing its panel */
      continue;
    }

    if (k & KEY_A) {
      bool set = gbfy_get(s, sel);
      GbsStatus st = gbfy_set(s, sel, !set);
      if (st == GBS_OK) {
        dirty = true;
        toggled = true;
        rmbl_fire(RCUE_EDIT);
      } else {
        snd_error();
      }
    }
  }

  if (dirty && (gb_hold_live() || app_confirm("Save fly destinations?", "Writes the save file now.")))   /* #234 s4: quiet while the journal records */
    gb_hold_commit("fly");
}

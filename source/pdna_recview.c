#include <tonc.h>
#include <stdio.h>
#include <string.h>

#include "pdna_recview.h"
#include "gen3_record.h"
#include "gen3_mon.h"
#include "data_tables.h"
#include "ui.h"

#define RV_ROW0   27     /* first row's text y         */
#define RV_PITCH  9
#define RV_LINE   83     /* divider above the detail   */
#define RV_COLW   112    /* a move column              */

static int rv_x(int side) { return side ? 124 : 4; }

/* Decode lane `lane` of `side`; false for a lane that does not decode. One PkMon lives in the caller. */
static bool rv_mon(const uint8_t* sec4k, int side, int lane, PkMon* m, uint8_t* level) {
  const uint8_t* mon = g3_record_party_sector(sec4k, side) + (uint32_t)lane * G3_REC_MON_SIZE;
  if (!pk_decode_mon(mon, false, m) || !m->species) return false;
  *level = mon[84];                                  /* plaintext battle level */
  return true;
}

void recview_mon_label(const PkMon* m, uint8_t lvl, char out[24]) {
  if (m->isBadEgg)   strcpy(out, "BAD EGG");
  else if (m->isEgg) strcpy(out, "EGG");
  else               siprintf(out, "%s %u", pk_species_name(m->species), (unsigned)lvl);
}

static __attribute__((noinline)) void rv_heads(int active) {
  ui_fill_rect(0, 16, UI_SCR_W, 10, UI_BG);
  ui_text(4, 17, active == 0 ? UI_TITLE : UI_DIM, "YOUR TEAM");
  ui_text(124, 17, active == 1 ? UI_TITLE : UI_DIM, "OPPONENT");
}

/* One row: `idx` = position among the filled lanes. */
static __attribute__((noinline)) void rv_row(const uint8_t* sec4k, int side, const uint8_t* slots, int idx, bool sel) {
  PkMon m; uint8_t lvl; char l[24];
  int y = RV_ROW0 + idx * RV_PITCH;
  ui_fill_rect(side ? 120 : 0, y - 1, 120, RV_PITCH, UI_BG);
  if (!rv_mon(sec4k, side, slots[idx], &m, &lvl)) return;
  if (sel) ui_panel(side ? 122 : 2, y - 1, 118, RV_PITCH, UI_SEL, UI_TITLE);
  recview_mon_label(&m, lvl, l);
  ui_text(rv_x(side), y, sel ? UI_SELTEXT : UI_TEXT, l);
}

static __attribute__((noinline)) void rv_moves(const PkMon* m) {
  for (int i = 0; i < 4; i++)
    if (m->moves[i])
      ui_ptext_fit(rv_x(i & 1), 119 + (i >> 1) * 10, RV_COLW, UI_TEXT, pk_move_name(m->moves[i]));
}

static __attribute__((noinline)) void rv_detail(const uint8_t* sec4k, int side, const uint8_t* slots, int n, int row) {
  PkMon m; uint8_t lvl; char l[56];
  ui_fill_rect(0, RV_LINE + 1, UI_SCR_W, 151 - RV_LINE - 1, UI_BG);
  ui_hline(0, RV_LINE, UI_SCR_W, UI_BORDER);
  if (row >= n || !rv_mon(sec4k, side, slots[row], &m, &lvl)) return;
  if (m.isEgg || m.isBadEgg) { ui_ptext_fit(4, 87, 232, UI_TITLE, m.isBadEgg ? "BAD EGG" : "EGG"); return; }
  bool shiny = pk_is_shiny(m.personality, (uint16_t)(m.otId & 0xFFFFu), (uint16_t)(m.otId >> 16));
  siprintf(l, "%s  Lv%u%s", pk_species_name(m.species), (unsigned)lvl, shiny ? "  shiny" : "");
  ui_ptext_fit(4, 87, 232, UI_TITLE, l);
  siprintf(l, "Item %s", m.heldItem ? pk_item_name(m.heldItem) : "none");
  ui_ptext_fit(4, 97, 232, UI_TEXT, l);
  siprintf(l, "Nature %s   Ability %s", pk_nature_name(pk_nature(m.personality)),
           pk_ability_name(pk_species_ability(m.species, m.abilityNum)));
  ui_ptext_fit(4, 107, 232, UI_TEXT, l);
  rv_moves(&m);
}

static void rv_fix(const uint8_t* sec4k, RecTeamsCur* cur, uint8_t slots[6], int* n) {
  uint8_t other[6];
  if (cur->side > 1) cur->side = 0;
  *n = g3_record_team_slots(sec4k, cur->side, slots);
  if (*n == 0 && g3_record_team_slots(sec4k, cur->side ^ 1, other) > 0) {   /* empty side: start on the other */
    cur->side ^= 1;
    *n = g3_record_team_slots(sec4k, cur->side, slots);
  }
  if (cur->row >= *n) cur->row = (uint8_t)(*n ? *n - 1 : 0);
}

void recview_teams_draw(const uint8_t* sec4k, RecTeamsCur* cur) {
  uint8_t slots[6], other[6]; int n;
  if (!sec4k || !cur) return;
  rv_fix(sec4k, cur, slots, &n);
  rv_heads(cur->side);
  for (int s = 0; s < 2; s++) {
    int sn = (s == cur->side) ? n : g3_record_team_slots(sec4k, s, other);
    for (int i = 0; i < sn; i++) rv_row(sec4k, s, s == cur->side ? slots : other, i, s == cur->side && i == cur->row);
  }
  rv_detail(sec4k, cur->side, slots, n, cur->row);
}

bool recview_teams_key(const uint8_t* sec4k, RecTeamsCur* cur, uint16_t k) {
  uint8_t slots[6], other[6]; int n, on;
  if (!sec4k || !cur) return false;
  rv_fix(sec4k, cur, slots, &n);
  RecTeamsCur old = *cur;
  if (k & (KEY_UP | KEY_DOWN)) {
    if (n < 2) return false;
    cur->row = (uint8_t)((k & KEY_DOWN) ? (cur->row + 1) % n : (cur->row + n - 1) % n);
  } else if (k & (KEY_LEFT | KEY_RIGHT)) {
    on = g3_record_team_slots(sec4k, cur->side ^ 1, other);
    if (on == 0) return false;
    cur->side ^= 1;
    if (cur->row >= on) cur->row = (uint8_t)(on - 1);
  } else {
    return false;
  }
  if (old.side != cur->side) {                       /* old row loses its bar on the old side */
    rv_row(sec4k, old.side, slots, old.row, false);
    rv_heads(cur->side);
    rv_row(sec4k, cur->side, other, cur->row, true);
    rv_detail(sec4k, cur->side, other, on, cur->row);
  } else {
    rv_row(sec4k, old.side, slots, old.row, false);
    rv_row(sec4k, cur->side, slots, cur->row, true);
    rv_detail(sec4k, cur->side, slots, n, cur->row);
  }
  return true;
}

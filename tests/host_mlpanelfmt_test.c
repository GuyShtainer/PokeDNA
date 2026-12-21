/* B509-L3 pins: the A2 panel's text (ml_panelfmt.c): every line fits its 16 cells, the row layout, the state words and colours,
 * the detail lines per switch kind, the legend tokens.
 * RUN_HOST_TESTS:
 *   cc -std=c11 -Wall -Wextra -I source tests/host_mlpanelfmt_test.c source/ml_panelfmt.c source/rom_script.c source/rom_map.c \
 *      source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/ml_tabs.c source/data_tables.c source/gen3_flags.c \
 *      source/gen3_items.c -o /tmp/hmlpfmt && /tmp/hmlpfmt
 */
#include <stdio.h>
#include <string.h>
#include "ml_panelfmt.h"
#include "rom_maplist.h"
#include "pdna_layout.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static const char* const k_states[] = { PDNA_ML_S_HERE, PDNA_ML_S_TAKEN, PDNA_ML_S_READY, PDNA_ML_S_BEATEN, PDNA_ML_S_SHOWN,
                                        PDNA_ML_S_HIDDEN, PDNA_ML_S_GATE, PDNA_ML_S_RESETS, PDNA_ML_S_TEMP, "hidden +2", "taken +12" };

int main(void) {
  char b[64];
  /* cut: short text whole, long text w-1 glyphs and a dot */
  mlf_cut(b, sizeof b, "Little boy", 9);  CHECK(!strcmp(b, "Little b."), "cut Little boy: '%s'", b);
  mlf_cut(b, sizeof b, "Elm's aide", 9);  CHECK(!strcmp(b, "Elm's ai."), "cut Elm's aide: '%s'", b);
  mlf_cut(b, sizeof b, "Hiker", 9);       CHECK(!strcmp(b, "Hiker"), "cut Hiker: '%s'", b);
  mlf_cut(b, sizeof b, "123456789", 9);   CHECK(!strcmp(b, "123456789"), "cut exact: '%s'", b);
  mlf_cut(b, 4, "abcdefgh", 9);           CHECK(strlen(b) <= 3, "cut honours cap: '%s'", b);
  /* the tab line: every tab name, every number */
  const char* tn[] = { "ITEMS", "HIDDEN", "TRAINERS", "PEOPLE", "POKEMON", "TREES+ROCKS", "DOLLS", "OTHER" };
  for (int t = 0; t < 8; t++) {
    mlf_tabline(b, sizeof b, tn[t], t + 1, 8);
    CHECK((int)strlen(b) <= PDNA_A2_COLS, "tab line %d is %d wide: '%s'", t, (int)strlen(b), b);
    CHECK(b[0] == '<' && b[strlen(b) - 1] == '>', "tab line %d keeps both arrows: '%s'", t, b);
    char num[8]; snprintf(num, sizeof num, " %d/8 >", t + 1);
    CHECK(strstr(b, num) != 0, "tab line %d keeps its numbers: '%s'", t, b);
  }
  mlf_tabline(b, sizeof b, "PEOPLE", 4, 8); CHECK(!strcmp(b, "< PEOPLE 4/8 >"), "tab line text: '%s'", b);
  /* heads */
  mlf_head(b, sizeof b, true, 5);     CHECK(!strcmp(b, "THIS MAP 5 here"), "head: '%s'", b);
  mlf_head(b, sizeof b, true, 64);    CHECK((int)strlen(b) <= PDNA_A2_COLS && !strcmp(b, "THIS MAP 64 here"), "head 64: '%s'", b);
  mlf_head(b, sizeof b, false, 1219); CHECK(!strcmp(b, "WHOLE GAME 1219"), "head game: '%s'", b);
  mlf_head(b, sizeof b, false, 99999); CHECK((int)strlen(b) <= PDNA_A2_COLS, "head huge: '%s'", b);
  /* the row: 16 glyphs, cell 0 blank, name in 1..9, state from 11 */
  mlf_row(b, sizeof b, "Old woman", "today", 0, -1);
  CHECK((int)strlen(b) == PDNA_A2_COLS, "row is %d wide", (int)strlen(b));
  CHECK(b[0] == ' ' && !strncmp(b + 1, "Old woman", 9) && b[10] == ' ' && !strncmp(b + PDNA_A2_STATE_COL, "today", 5), "row layout: '%s'", b);
  mlf_row(b, sizeof b, "Lass", "hid", 0, -1);
  CHECK((int)strlen(b) == PDNA_A2_COLS && !strncmp(b + PDNA_A2_STATE_COL, "hid  ", 5), "row pads the state: '%s'", b);
  mlf_row(b, sizeof b, "A very long name indeed", "shown", 0, -1);
  CHECK((int)strlen(b) == PDNA_A2_COLS && b[9] == '.' && b[10] == ' ', "row cuts a long name inside its 9 cells: '%s'", b);
  mlf_row(b, sizeof b, "X", "waytoolongword", 0, -1);
  CHECK((int)strlen(b) == PDNA_A2_COLS, "row cuts a long state word: '%s'", b);
  /* B520 twins + slide (2026-12-14): the twin ords, the slide offsets, the name cells with the pinned suffix */
  {
    uint32_t h[70]; uint8_t nib[ML_TWIN_MAX / 2];
    h[0] = mlf_name_hash("Woman", "Lavaridge"); h[1] = h[0]; h[2] = h[0]; h[3] = mlf_name_hash("Mom", "Lavaridge");
    mlf_twin_ords(h, 4, nib, sizeof nib);
    CHECK(mlf_twin_get(nib, 0) == 1 && mlf_twin_get(nib, 1) == 2 && mlf_twin_get(nib, 2) == 3 && mlf_twin_get(nib, 3) == 0, "twin ords 1,2,3,0: %d%d%d%d",
          mlf_twin_get(nib, 0), mlf_twin_get(nib, 1), mlf_twin_get(nib, 2), mlf_twin_get(nib, 3));
    CHECK(mlf_name_hash("Woman", "A") != mlf_name_hash("Woman", "B"), "the hash reads the place");
    CHECK(mlf_name_hash("ab", "c") != mlf_name_hash("a", "bc"), "the hash separates name and place");
    h[1] = mlf_name_hash("Woman", "Petalburg");
    mlf_twin_ords(h, 4, nib, sizeof nib);
    CHECK(mlf_twin_get(nib, 0) == 1 && mlf_twin_get(nib, 1) == 0 && mlf_twin_get(nib, 2) == 2, "same name, other place stays unique: %d%d%d", mlf_twin_get(nib, 0), mlf_twin_get(nib, 1), mlf_twin_get(nib, 2));
    for (int k = 0; k < 65; k++) h[k] = 7;
    mlf_twin_ords(h, 65, nib, sizeof nib);
    int any = 0; for (int k = 0; k < 64; k++) any |= mlf_twin_get(nib, k);
    CHECK(any == 0, "n = 65 numbers nothing");
    { uint8_t big[40]; memset(big, 0xff, sizeof big); mlf_twin_ords(h, 65, big, (int)sizeof big);
      int z = 0; for (int i = 0; i < 40; i++) z |= big[i];
      CHECK(z == 0, "n = 65 zeroes a buffer big enough for it (the ML_TWIN_MAX guard itself)"); }
    mlf_twin_ords(h, 64, nib, sizeof nib);
    CHECK(mlf_twin_get(nib, 0) == 1 && mlf_twin_get(nib, 1) == 2 && mlf_twin_get(nib, 63) == 15, "n = 64 numbers: 0 -> %d, 1 -> %d, 63 -> %d", mlf_twin_get(nib, 0), mlf_twin_get(nib, 1), mlf_twin_get(nib, 63));
    mlf_twin_ords(h, 16, nib, sizeof nib);
    CHECK(mlf_twin_get(nib, 13) == 14 && mlf_twin_get(nib, 14) == 15 && mlf_twin_get(nib, 15) == 15, "16 twins saturate at 15");
    CHECK(mlf_twin_get(nib, 64) == 0 && mlf_twin_get(nib, -1) == 0, "twin_get bounds");
    for (int k = 0; k < 5; k++) h[k] = (uint32_t)k;
    mlf_twin_ords(h, 5, nib, sizeof nib);
    any = 0; for (int k = 0; k < 5; k++) any |= mlf_twin_get(nib, k);
    CHECK(any == 0, "singletons are not numbered");
  }
  CHECK(mlf_slide_off(12, 9, 0, 60, 12) == 0 && mlf_slide_off(12, 9, 59, 60, 12) == 0, "slide: start pause");
  CHECK(mlf_slide_off(12, 9, 60, 60, 12) == 0 && mlf_slide_off(12, 9, 71, 60, 12) == 0 && mlf_slide_off(12, 9, 72, 60, 12) == 1, "slide: first step at 72");
  CHECK(mlf_slide_off(12, 9, 95, 60, 12) == 2 && mlf_slide_off(12, 9, 96, 60, 12) == 3, "slide: reaches span 3 at 96");
  CHECK(mlf_slide_off(12, 9, 155, 60, 12) == 3 && mlf_slide_off(12, 9, 156, 60, 12) == 3, "slide: end pause holds span");
  CHECK(mlf_slide_off(12, 9, 60 + 36 + 59, 60, 12) == 3 && mlf_slide_off(12, 9, 60 + 36 + 60, 60, 12) == 3 && mlf_slide_off(12, 9, 60 + 36 + 72, 60, 12) == 2, "slide: fall starts after the end pause");
  CHECK(mlf_slide_off(12, 9, 191, 60, 12) == 1 && mlf_slide_off(12, 9, 192, 60, 12) == 0 && mlf_slide_off(12, 9, 252, 60, 12) == 0 && mlf_slide_off(12, 9, 264, 60, 12) == 1, "slide: period 192 wraps");
  for (uint32_t t = 0; t < 500; t++) CHECK(mlf_slide_off(9, 9, t, 60, 12) == 0 && mlf_slide_off(3, 9, t, 60, 12) == 0, "slide: a name that fits never moves");
  {
    int mx = 0, up = 0, dn = 0, last = 0;
    for (uint32_t t = 0; t < 240; t++) {            /* Gate officer: len 12, field 7: span 5, period 240 */
      int o = mlf_slide_off(12, 7, t, 60, 12);
      if (o > mx) mx = o;
      if (o > last) up++;
      if (o < last) dn++;
      CHECK(o >= 0 && o <= 5 && o - last <= 1 && last - o <= 1, "slide offset steps by one: t %u o %d last %d", t, o, last);
      last = o;
    }
    CHECK(mx == 5 && up == 5 && dn == 4, "slide reaches span 5 and returns: up %d down %d", up, dn);
    CHECK(mlf_slide_off(12, 7, 120, 60, 12) == 5 && mlf_slide_off(12, 7, 179, 60, 12) == 5 && mlf_slide_off(12, 7, 240, 60, 12) == 0, "slide: span 5 held 120..179, t 240 -> 0");
  }
  mlf_name_cells(b, sizeof b, "Super nerd", 1, 9, -1);    CHECK(!strcmp(b, "Super. 1"), "cells Super nerd 1: '%s'", b);
  mlf_name_cells(b, sizeof b, "Receptionist", 9, 9, -1);  CHECK(!strcmp(b, "Recept. 9"), "cells Receptionist 9: '%s'", b);
  {  /* a two-digit ord: the suffix is one cell wider, so the name part is one cell narrower than for ord 9 (field 9 -> " 9" 2 cells, " 10" 3 cells) */
    char b9[16], b10[16];
    mlf_name_cells(b9, sizeof b9, "Receptionist", 9, 9, -1); mlf_name_cells(b10, sizeof b10, "Receptionist", 10, 9, -1);
    CHECK(strlen(b9) == 9 && strlen(b10) == 9 && strchr(b9, ' ') - b9 == 7 && strchr(b10, ' ') - b10 == 6, "ord 10 name part is 1 cell narrower than ord 9: '%s' '%s'", b9, b10);
  }
  mlf_name_cells(b, sizeof b, "Receptionist", 10, 9, -1); CHECK(!strcmp(b, "Recep. 10"), "cells Receptionist 10: '%s'", b);
  mlf_name_cells(b, sizeof b, "Gate officer", 1, 9, 5);   CHECK(!strcmp(b, "officer 1"), "cells Gate officer 1 at its span: '%s'", b);
  mlf_name_cells(b, sizeof b, "Gate officer", 1, 9, 0);   CHECK(!strcmp(b, "Gate of 1"), "cells Gate officer 1 at 0: '%s'", b);
  mlf_name_cells(b, sizeof b, "Old woman", 0, 9, -1);     CHECK(!strcmp(b, "Old woman"), "cells Old woman whole: '%s'", b);
  CHECK(mlf_name_cells(b, sizeof b, "Hiker", 2, 9, -1) == 7 && !strcmp(b, "Hiker 2"), "cells short twin: '%s'", b);
  mlf_name_cells(b, sizeof b, "Gate officer", 3, 9, 99);  CHECK(!strcmp(b, " 3"), "cells window past the end keeps the suffix: '%s'", b);
  for (int o = -1; o < 14; o++) for (int ord = 0; ord < 16; ord++) {
    int n = mlf_name_cells(b, 10, "Gate officer", ord, 9, o);
    CHECK(n <= 9 && (int)strlen(b) == n, "cells never exceed the field: ord %d off %d -> '%s'", ord, o, b);
  }
  /* state words: at most 5 glyphs, the mockup's colours */
  int col = -1;
  for (unsigned i = 0; i < sizeof k_states / sizeof k_states[0]; i++)
    for (int sk = -1; sk <= ML_SW_NO_GIFT; sk++) {
      const char* w = mlf_state(ML_LIST_PEOPLE, sk, k_states[i], &col);
      CHECK(w && (int)strlen(w) <= PDNA_A2_STATE && col >= 0 && col < MLF_COLORS, "state word '%s' / kind %d -> '%s' col %d", k_states[i], sk, w ? w : "(null)", col);
    }
  CHECK(!strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_FIXED, PDNA_ML_S_SHOWN, &col), "fixed") && col == MLF_C_GREY, "a FIXED row reads fixed, grey");
  CHECK(!strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_TAKEN, &col), "today") && col == MLF_C_AMBER, "a given daily row reads today, amber");
  CHECK(!strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_READY, &col), "ready") && col == MLF_C_GREEN, "a ready daily row reads ready, green");
  CHECK(!strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_WARN_PEOPLE, PDNA_ML_S_HIDDEN, &col), "hid") && col == MLF_C_GREY, "a hidden person reads hid");
  CHECK(!strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_WARN_PEOPLE, PDNA_ML_S_SHOWN, &col), "shown") && col == MLF_C_GREEN, "a shown person reads shown, green");
  CHECK(!strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_WARN_PEOPLE, "hidden +2", &col), "hid"), "a state word with a +N tail still maps");
  CHECK(strcmp(mlf_state(ML_LIST_PEOPLE, ML_SW_FIXED, PDNA_ML_S_SHOWN, &col), "shown") != 0, "FIXED is never read as shown (RED if the FIXED case is dropped)");
  /* the detail lines: every kind, every state, both can_edit values: 4 lines of <= 16, the last one starts with "A=" */
  char d[4][MLF_LINE];
  for (int list = 0; list < 4; list++)
    for (int sk = 0; sk <= ML_SW_NO_GIFT; sk++)
      for (unsigned i = 0; i < sizeof k_states / sizeof k_states[0]; i++)
        for (int ce = 0; ce < 2; ce++) {
          mlf_detail(d, list, sk, k_states[i], ce != 0, false, false);
          for (int l = 0; l < 4; l++) CHECK((int)strlen(d[l]) <= PDNA_A2_COLS, "detail list %d kind %d line %d is %d wide: '%s'", list, sk, l, (int)strlen(d[l]), d[l]);
          mlf_detail(d, list, sk, k_states[i], ce != 0, true, false);
          for (int l = 0; l < 4; l++) CHECK((int)strlen(d[l]) <= PDNA_A2_COLS, "detail list %d kind %d line %d is %d wide: '%s'", list, sk, l, (int)strlen(d[l]), d[l]);
          CHECK(!strncmp(d[3], "A=", 2), "detail list %d kind %d: the A word is '%s'", list, sk, d[3]);
        }
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_TAKEN, true, false, false);
  CHECK(!strcmp(d[0], "Daily gift:") && !strcmp(d[1], "given today.") && !strcmp(d[3], "A=give again"), "daily given: %s / %s / %s", d[0], d[1], d[3]);
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_READY, true, false, false);
  CHECK(!strcmp(d[1], "ready to give.") && !strcmp(d[3], "A=mark given"), "daily ready: %s / %s", d[1], d[3]);
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_FIXED, PDNA_ML_S_SHOWN, true, false, false);
  CHECK(!strcmp(d[0], "Always here:") && !strcmp(d[1], "no switch.") && !strcmp(d[3], "A=explain"), "fixed: %s / %s / %s", d[0], d[1], d[3]);
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_WARN_PEOPLE, PDNA_ML_S_SHOWN, false, false, false);
  CHECK(!strcmp(d[3], "A=read-only"), "a read-only cart says A=read-only: %s", d[3]);
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_FIXED, PDNA_ML_S_SHOWN, false, false, false);
  CHECK(!strcmp(d[3], "A=explain"), "an explain row stays A=explain on a read-only cart: %s", d[3]);
  mlf_detail(d, ML_LIST_ITEMS, ML_SW_FREE, PDNA_ML_S_HERE, true, false, false);
  CHECK(!strcmp(d[0], "Item:") && !strcmp(d[1], "on the ground.") && !strcmp(d[3], "A=switch"), "item here: %s / %s / %s", d[0], d[1], d[3]);
  /* B548-C: a trainer whose flag means "battled" (Oak's Lab rival): done reads battled./won or lost., ready is unchanged */
  mlf_detail(d, ML_LIST_TRAINERS, ML_SW_WARN_TRAINER_BEATEN, PDNA_ML_S_BEATEN, true, false, true);
  CHECK(!strcmp(d[0], "Trainer:") && !strcmp(d[1], "battled.") && !strcmp(d[2], "won or lost."), "battled done: %s / %s / %s", d[0], d[1], d[2]);
  mlf_detail(d, ML_LIST_TRAINERS, ML_SW_WARN_TRAINER_READY, PDNA_ML_S_READY, true, false, true);
  CHECK(!strcmp(d[1], "ready to battle.") && !d[2][0], "battled not done: %s / '%s'", d[1], d[2]);
  mlf_detail(d, ML_LIST_TRAINERS, ML_SW_FREE, PDNA_ML_S_BEATEN, true, false, true);
  CHECK(!strcmp(d[1], "battled."), "battled on the plain trainers branch: %s", d[1]);
  mlf_detail(d, ML_LIST_TRAINERS, ML_SW_WARN_TRAINER_BEATEN, PDNA_ML_S_BEATEN, true, false, false);
  CHECK(!strcmp(d[1], "beaten.") && !d[2][0], "not battled stays beaten: %s", d[1]);
  /* B513-R: a fruit tree row (tree = true) has its own words; a person row (tree = false) is unchanged */
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_TAKEN, true, true, false);
  CHECK(!strcmp(d[0], "Fruit tree:") && !strcmp(d[1], "picked today.") && !strcmp(d[3], "A=fruit again"), "tree picked: %s / %s / %s", d[0], d[1], d[3]);
  CHECK(!strcmp(d[2], "Grow back daily.") && (int)strlen(d[2]) <= PDNA_A2_COLS, "B526 tree help line: '%s'", d[2]);
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_READY, true, true, false);
  CHECK(!strcmp(d[0], "Fruit tree:") && !strcmp(d[1], "has fruit.") && !strcmp(d[3], "A=mark picked"), "tree ready: %s / %s / %s", d[0], d[1], d[3]);
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_GIFT_DAILY, PDNA_ML_S_READY, true, false, false);
  CHECK(d[2][0] == 0 && !strcmp(d[0], "Daily gift:"), "B526: a non-tree daily gift (Berry Master) keeps Daily gift wording, no help line: '%s' '%s'", d[0], d[2]);
  CHECK(!strcmp(PDNA_ML_DLG_TREE_1, "Berries grow back daily.") && !strcmp(PDNA_ML_DLG_DAILY_1, "This person gives one"), "B526: tree dialog says Berries grow back daily; the person dialog is unchanged");
  mlf_detail(d, ML_LIST_PEOPLE, ML_SW_WARN_PEOPLE, PDNA_ML_S_SHOWN, true, true, false);
  CHECK(!strcmp(d[0], "Person:"), "tree=true changes only a GIFT_DAILY row: %s", d[0]);
  /* the legend: 30 columns, every key token, both lines */
  const char* leg1[] = { PDNA_A2_LEG1_A, PDNA_A2_LEG1_A_W, PDNA_A2_LEG1_B, PDNA_A2_LEG1_B_W, PDNA_A2_LEG1_S, PDNA_A2_LEG1_S_W };
  const char* leg2[] = { PDNA_A2_LEG2_G, PDNA_A2_LEG2_G_W, PDNA_A2_LEG2_F, PDNA_A2_LEG2_F_W, PDNA_A2_LEG2_P, PDNA_A2_LEG2_P_W };
  int w1 = 0, w2 = 0;
  for (int i = 0; i < 6; i++) { w1 += (int)strlen(leg1[i]); w2 += (int)strlen(leg2[i]); }
  CHECK(w1 + 4 <= PDNA_A2_LEG_COLS && w2 + 4 <= PDNA_A2_LEG_COLS, "legend lines fit 30 cells with their gaps: %d %d", w1 + 4, w2 + 4);
  CHECK(!strcmp(PDNA_A2_LEG1_S_W, "go there") && !strcmp(PDNA_A2_LEG2_G_W, "group") && !strcmp(PDNA_A2_LEG2_F_W, "filter") && !strcmp(PDNA_A2_LEG2_P_W, "page"), "legend words");
  /* the dialogs: every line within the dialog width */
  const char* dl[] = { PDNA_ML_DLG_DAILY_T, PDNA_ML_DLG_DAILY_1, PDNA_ML_DLG_DAILY_2, PDNA_ML_DLG_DAILY_3, PDNA_ML_DLG_DAILY_3M, PDNA_ML_DLG_TREE_T, PDNA_ML_DLG_TREE_1, PDNA_ML_DLG_TREE_2, PDNA_ML_DLG_TREE_3, PDNA_ML_DLG_TREE_3M, PDNA_A2_D_TREE, PDNA_A2_D_PICKED_TODAY, PDNA_A2_D_HAS_FRUIT, PDNA_A2_A_MARK_PICKED, PDNA_A2_A_REGROW, PDNA_ML_DLG_YES, PDNA_ML_DLG_GIVE, PDNA_ML_DLG_CAUTION_T,
    PDNA_ML_DLG_ONCE_1, PDNA_ML_DLG_ONCE_2, PDNA_ML_DLG_ONCE_3, PDNA_ML_DLG_MON_1, PDNA_ML_DLG_MON_2, PDNA_ML_DLG_MON_3, PDNA_ML_DLG_SURE_T,
    PDNA_ML_DLG_SURE_1, PDNA_ML_DLG_SURE_2, PDNA_ML_DLG_SURE_3, PDNA_ML_DLG_FIXED_T, PDNA_ML_DLG_FIXED_1, PDNA_ML_DLG_FIXED_2,
    PDNA_ML_DLG_FIXED_3, PDNA_ML_DLG_NOGIFT_1, PDNA_ML_DLG_NOGIFT_2, PDNA_ML_DLG_NOGIFT_3 };
  for (unsigned i = 0; i < sizeof dl / sizeof dl[0]; i++) CHECK((int)strlen(dl[i]) <= PDNA_ML_DLG_COLS, "dialog line %u too wide: '%s'", i, dl[i]);
  printf("host_mlpanelfmt_test: %d checks, %d failed\n", g_ran, g_fail);
  return g_fail ? 1 : 0;
}

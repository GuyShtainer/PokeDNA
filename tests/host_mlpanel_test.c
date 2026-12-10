/* Host test for P450-S5c: the see-through panel's pure text helpers (rom_maplist.c) and the footer budget.
 * RUN_HOST_TESTS:
 *   cc -std=c11 -Wall -Wextra -I source tests/host_mlpanel_test.c source/rom_script.c source/rom_map.c \
 *      source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/data_tables.c source/gen3_flags.c source/gen3_items.c \
 *      -o /tmp/hmlpanel && /tmp/hmlpanel
 */
#include <stdio.h>
#include <string.h>
#include "rom_maplist.h"
#include "pdna_layout.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static void line(const char* name, const char* state, char cur, const char* want, const char* what) {
  char o[24]; memset(o, 'Z', sizeof o);
  ml_panel_line(o, (int)sizeof o, name, state, cur);
  CHECK(strcmp(o, want) == 0 && strlen(o) == ML_PANEL_COLS, "%s: got '%s' want '%s'", what, o, want);
}

int main(void) {
  /* row = 12-char name field + cursor/space + state glyph */
  line("POTION", "here", 0,           "POTION        ", "short name, not taken");
  line("POTION", "taken", 0,          "POTION       *", "taken glyph");
  line("POTION", "taken +2", 0,       "POTION       *", "a shared row is still taken");
  line("LASS ANNA", "beaten", '>',    "LASS ANNA   >*", "cursor in the space cell, beaten");
  line("MAN", "hidden", 0,            "MAN          *", "hidden glyph (People)");
  line("MAN", "shown", 0,             "MAN           ", "shown has no glyph");
  line("GREAT BALL", "ready", 0,      "GREAT BALL    ", "ready has no glyph");
  line("!LEADER ROXANNE", "story gate", 0, "!LEADER ROX~  ", "a long name is cut at 11 + '~'");
  line("TWELVECHARS1", "here", 0,     "TWELVECHARS1  ", "exactly 12 chars is not cut");
  line("THIRTEENCHARS", "here", 0,    "THIRTEENCHA~  ", "13 chars is cut");
  line("X", "temp", 0,                "X             ", "temp / game resets / story gate carry no glyph");
  line("X", "game resets", 0,         "X             ", "game resets");
  line("X", 0, 0,                     "X             ", "no state word");
  CHECK(!ml_state_marked("here") && !ml_state_marked("ready") && !ml_state_marked("shown") && !ml_state_marked("") && !ml_state_marked(0), "unmarked words");
  CHECK(ml_state_marked(PDNA_ML_S_TAKEN) && ml_state_marked(PDNA_ML_S_BEATEN) && ml_state_marked(PDNA_ML_S_HIDDEN), "marked words");
  CHECK(!ml_state_marked(PDNA_ML_S_HERE) && !ml_state_marked(PDNA_ML_S_READY) && !ml_state_marked(PDNA_ML_S_SHOWN) &&
        !ml_state_marked(PDNA_ML_S_GATE) && !ml_state_marked(PDNA_ML_S_RESETS) && !ml_state_marked(PDNA_ML_S_TEMP), "the six unmarked state words");
  { char f[32] = "POK\xC3\xA9 BALL"; ml_ascii_fold(f); CHECK(strcmp(f, "POKe BALL") == 0, "e-acute folds to e: '%s'", f); }
  { char f[32] = "NIDORAN\xE2\x99\x82 X"; ml_ascii_fold(f); CHECK(strcmp(f, "NIDORAN? X") == 0, "a 3-byte letter folds to ONE '?': '%s'", f); }
  { char f[8] = "AB"; ml_ascii_fold(f); CHECK(strcmp(f, "AB") == 0, "ASCII untouched"); ml_ascii_fold(0); }
  { char f[16] = "\xC3", g[16]; ml_ascii_fold(f); CHECK(strcmp(f, "?") == 0, "a truncated lead byte is one '?'"); strcpy(g, "X\xC3\xA9"); ml_panel_line(f, (int)sizeof f, "ab", "taken", 0); ml_ascii_fold(g); CHECK(strlen(g) == 2, "folded length shrinks"); }
  { char o[8] = "abc"; ml_panel_line(o, (int)sizeof o, "X", "taken", 0); CHECK(o[0] == 0, "a too-small buffer is emptied, never overrun"); }
  { char o[15]; ml_panel_line(o, 15, "X", "taken", 0); CHECK(strlen(o) == ML_PANEL_COLS, "cap 15 is exactly enough"); }

  char h[24];
  ml_panel_head(h, sizeof h, "ROUTE 101", 12, 7);
  CHECK(strlen(h) == ML_PANEL_COLS && strncmp(h, "ROUTE 101", 9) == 0 && strstr(h, " 12,7") != 0, "head keeps coordinates: '%s'", h);
  ml_panel_head(h, sizeof h, "LITTLEROOT TOWN", 255, 255);
  CHECK(strlen(h) == ML_PANEL_COLS && strcmp(h + 14 - 8, " 255,255") == 0 && h[5] == '~', "head cuts the name, never the coordinates: '%s'", h);
  ml_panel_head(h, sizeof h, "", 0, 0);
  CHECK(strlen(h) == ML_PANEL_COLS && strncmp(h, " 0,0", 4) == 0, "empty name: '%s'", h);
  ml_panel_head(h, sizeof h, "PETALBURG CITY", -5, 100000);
  CHECK(strlen(h) == ML_PANEL_COLS, "absurd coordinates stay inside the panel: '%s'", h);

  char t[24];
  ml_panel_title(t, sizeof t, "ITEMS", 136, 162);
  CHECK(strlen(t) == ML_PANEL_COLS && strncmp(t, "ITEMS 136/162", 13) == 0, "title '%s'", t);
  ml_panel_title(t, sizeof t, "TRAINERS", 123, 456);
  CHECK(strlen(t) == ML_PANEL_COLS && strstr(t, " 123/456") != 0 && strchr(t, '~') != 0, "title cut for wide numbers: '%s'", t);
  ml_panel_title(t, sizeof t, "PEOPLE", 0, 0);
  CHECK(strncmp(t, "PEOPLE 0/0", 10) == 0 && strlen(t) == ML_PANEL_COLS, "title zero: '%s'", t);

  /* footer budget: it must fit the bottom bar's glyph count (also a _Static_assert in pdna_layout.h) */
  CHECK((int)strlen(PDNA_ML_PANEL_FOOT) <= PDNA_ML_BAR_COLS && (int)strlen(PDNA_ML_PANEL_FOOT) <= 30, "footer length %d", (int)strlen(PDNA_ML_PANEL_FOOT));
  CHECK(PDNA_ML_PANEL_ROWS * 8 + PDNA_ML_PANEL_Y0 == 128, "the panel rows end where the bottom bar starts (y 128)");
  CHECK(PDNA_ML_PANEL_PX == ML_PANEL_COLS * 8, "panel width is 14 cells of 8 px");

  printf("host_mlpanel_test: %d checks, %d failed\n", g_ran, g_fail);
  return g_fail ? 1 : 0;
}

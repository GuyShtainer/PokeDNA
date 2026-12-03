/* source/pdna_gbflags.c's nf_draw_row() row formatting -- under test (BACKLOG #88 D3
 * review). Independently re-derives the EXACT siprintf format strings nf_draw_row()
 * uses (member row: "%-16s %-3s %s" name/ON-off/kind-suffix; header row: "%c %s"
 * fold-glyph/title) over every generated row (source/gb_flags.c's gbfl_row_count/
 * gbfl_row_at, one table per game) and asserts every formatted row -- BEFORE any
 * ui_truncate() clamp -- already fits the 29-column budget nf_draw_row()'s own
 * ui_truncate(..., 29) calls clamp to, so truncation is dead code on every row this
 * generator ever emits (not just today's four games' current tables). Also proves
 * `char row[64]` (D1's fix for the smaller `char row[40]` that a 45-char formatted
 * row overflowed) comfortably holds the longest row this test finds.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbflagsrow_test.c \
 *      source/gb_fields.c source/gb_flags.c -o /tmp/hgbfrow && /tmp/hgbfrow
 *
 * Missing generated tables (a clone that never ran tools/gen_gbfields.py) SKIP rather
 * than fail -- gbfl_row_count() reports 0 rows for every game on the weak fallback,
 * so the loop below simply has nothing to check.
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_flags.h"
#include "pdna_gbflags.h"

static int g_fail = 0, g_check = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { \
    printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

#define ROW_BUDGET GBFL_ROW_COLS
#define ROW_BUF 64   /* mirrors nf_draw_row()'s `char row[64]` (D1) */

static const char* kind_suffix(uint8_t kind) {
  switch (kind) {
    case GBFL_KIND_BAG_GRANT: return GBFL_SUF_BAG;
    case GBFL_KIND_READONLY:  return GBFL_SUF_STY;
    case GBFL_KIND_WARN:      return GBFL_SUF_WARN;
    default: return "";
  }
}

/* Budget check alone doesn't pin the macro literals -- %-16s->%-18s (2 cols) or
 * dropping %-3s's width entirely doesn't push any of today's 193 real rows over
 * the 29-col budget, so either drifts silently (review finding, BACKLOG #127 F2).
 * Pin the literals so a reformat trips regardless of what the tables contain. */
static void check_row_fmt_literals(void) {
  CHECK(strcmp(GBFL_ROW_FMT, "%-16s %-3s %s") == 0, "GBFL_ROW_FMT drifted: '%s'", GBFL_ROW_FMT);
  CHECK(GBFL_ROW_COLS == 29, "GBFL_ROW_COLS drifted: %d", GBFL_ROW_COLS);
  CHECK(strcmp(GBFL_SUF_BAG, "(bag)") == 0, "GBFL_SUF_BAG drifted: '%s'", GBFL_SUF_BAG);
  CHECK(strcmp(GBFL_SUF_STY, "(sty)") == 0, "GBFL_SUF_STY drifted: '%s'", GBFL_SUF_STY);
  CHECK(strcmp(GBFL_SUF_WARN, "(!)") == 0, "GBFL_SUF_WARN drifted: '%s'", GBFL_SUF_WARN);
}

static const char* GAME_NAME[GBF_G_COUNT] = { "RED", "YELLOW", "GS", "CRYSTAL" };

/* B483: the Gen-2 flag at bit 46 is labelled for what it is (no visible effect), and the old
 * "Unown in the Ruins" wording is gone from every row and every flag entry of every game. */
static void check_unown_label(void) {
  static const char NEW_LABEL[] = "Unown flag (no effect)";
  static const char OLD_LABEL[] = "Unown in the Ruins";
  static const GbGame gen2[2] = { GBF_G_GS, GBF_G_CRYSTAL };
  for (int k = 0; k < 2; k++) {
    GbGame g = gen2[k];
    int n = gbfl_row_count(g);
    if (n == 0) continue;
    bool found = false;
    for (int i = 0; i < n; i++) {
      GbFlagRow row;
      if (!gbfl_row_at(g, i, &row) || row.index != 46) continue;
      found = true;
      CHECK(strcmp(row.label, NEW_LABEL) == 0, "%s row 46 label '%s', want '%s'", GAME_NAME[g], row.label, NEW_LABEL);
    }
    CHECK(found, "%s has no row with index 46", GAME_NAME[g]);
    const char* nm = gbfl_name(g, 46);
    CHECK(nm && strcmp(nm, NEW_LABEL) == 0, "%s gbfl_name(46) is '%s'", GAME_NAME[g], nm ? nm : "(null)");
  }
  for (int g = 0; g < GBF_G_COUNT; g++) {
    for (int i = 0; i < gbfl_row_count((GbGame)g); i++) {
      GbFlagRow row;
      if (gbfl_row_at((GbGame)g, i, &row)) CHECK(strstr(row.label, OLD_LABEL) == NULL, "%s row %d still says '%s'", GAME_NAME[g], i, OLD_LABEL);
    }
    for (int i = 0; i < gbfl_count((GbGame)g); i++) {
      uint16_t f; const char* lab;
      if (gbfl_at((GbGame)g, i, &f, &lab)) CHECK(strstr(lab, OLD_LABEL) == NULL, "%s entry %d still says '%s'", GAME_NAME[g], i, OLD_LABEL);
    }
  }
}

int main(void) {
  check_row_fmt_literals();
  check_unown_label();
  int total_rows = 0;
  size_t longest = 0;
  const char* longest_row_desc = "(none)";

  for (int g = 0; g < GBF_G_COUNT; g++) {
    int n = gbfl_row_count((GbGame)g);
    if (n == 0) {
      printf("  SKIP %-10s no generated rows (tools/gen_gbfields.py not run)\n", GAME_NAME[g]);
      continue;
    }
    for (int i = 0; i < n; i++) {
      GbFlagRow row;
      bool ok = gbfl_row_at((GbGame)g, i, &row);
      CHECK(ok, "%s row %d: gbfl_row_at() reports out-of-range for a row inside [0, count)", GAME_NAME[g], i);
      if (!ok) continue;
      total_rows++;

      char buf[ROW_BUF];
      if (row.index == GBFL_HEADER) {
        /* Both fold states -- the glyph itself never changes the length. */
        int n1 = snprintf(buf, sizeof buf, "%c %s", '+', row.label);
        CHECK(n1 >= 0 && (size_t)n1 < sizeof buf, "%s header %d %s: formatted row does not fit char row[64]", GAME_NAME[g], i, row.label);
        CHECK((size_t)n1 <= ROW_BUDGET, "%s header %d '%s': %d chars, over the %d-column budget", GAME_NAME[g], i, row.label, n1, ROW_BUDGET);
        if ((size_t)n1 > longest) { longest = (size_t)n1; longest_row_desc = row.label; }
      } else {
        for (int state = 0; state < 2; state++) {
          const char* onoff = state ? "ON" : "off";
          int n1 = snprintf(buf, sizeof buf, GBFL_ROW_FMT, row.label, onoff, kind_suffix(row.kind));
          CHECK(n1 >= 0 && (size_t)n1 < sizeof buf, "%s row %d %s (%s): formatted row does not fit char row[64]", GAME_NAME[g], i, row.label, onoff);
          CHECK((size_t)n1 <= ROW_BUDGET, "%s row %d '%s' (%s): %d chars, over the %d-column budget", GAME_NAME[g], i, row.label, onoff, n1, ROW_BUDGET);
          if ((size_t)n1 > longest) { longest = (size_t)n1; longest_row_desc = row.label; }
        }
      }
    }
  }

  if (total_rows > 0) {
    printf("  ok   %d row(s) across %d game(s), longest formatted row %zu chars ('%s'), "
           "row[64] margin %zu bytes\n", total_rows, GBF_G_COUNT, longest, longest_row_desc,
           ROW_BUF - 1 - longest);
    CHECK(longest < ROW_BUF, "longest formatted row (%zu) must fit char row[%d]", longest, ROW_BUF);
    CHECK(longest <= ROW_BUDGET, "longest formatted row (%zu) must be within the %d-column budget", longest, ROW_BUDGET);
  } else {
    printf("SKIP host_gbflagsrow_test: no game reports generated rows\n");
  }

  printf("host_gbflagsrow_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

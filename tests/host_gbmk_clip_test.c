/* Host test for source/gbmk_clip.h (B555-UI step 3): the rule that keeps a marker emblem off the map's text lines.
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbmk_clip_test.c -o /tmp/hgbmkclip && /tmp/hgbmkclip
 * Mutants (each must go RED): row test `cy < row + nrows` -> `cy <= row + nrows` (an emblem just under a line vanishes);
 *   `cy + msz > row` -> `>= row` (an emblem just above a line vanishes); `cx < cols` -> `cx <= cols` (an emblem just right of the
 *   text vanishes); (dropping the cols<=0 guard is an EQUIVALENT mutant: cx < 0 is never true). */
#include <stdio.h>
#include "gbmk_clip.h"

static int g_fail = 0, g_n = 0;
#define CHECK(c, ...) do { g_n++; if (!(c)) { g_fail++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
  /* place name: row 0, one line, "PALLET TOWN" = 11 columns. Emblems are 2 x 2 cells (msz 2) at 1:1. */
  CHECK(gbmk_over_text(10, 0, 2, 0, 1, 11), "emblem on row 0 over the last letter (cx 10) must be skipped");
  CHECK(gbmk_over_text(9, 0, 2, 0, 1, 11), "emblem on row 0 over letters 9..10");
  CHECK(gbmk_over_text(0, 0, 2, 0, 1, 11), "emblem at the far left of row 0");
  /* the line above is row 0 only: an emblem at cy 1 spans rows 1..2, so it is clear */
  CHECK(!gbmk_over_text(5, 1, 2, 0, 1, 11), "row 1 emblem is clear of the place name");
  CHECK(gbmk_over_text(5, -1, 2, 0, 1, 11), "an emblem whose bottom row is row 0 (cy -1) still covers it");
  CHECK(!gbmk_over_text(11, 0, 2, 0, 1, 11), "emblem starting right after the last letter (cx 11) is clear");
  CHECK(!gbmk_over_text(20, 0, 2, 0, 1, 11), "emblem far right on row 0 is clear");
  CHECK(!gbmk_over_text(0, 0, 2, 0, 1, 0), "no place text (cols 0): nothing is hidden");
  /* the longest Gen-1 place name that fits the 30-column screen */
  CHECK(gbmk_over_text(29, 0, 1, 0, 1, 30), "30-column name: an emblem in the last column is skipped");
  CHECK(!gbmk_over_text(29, 0, 1, 0, 1, 29), "29-column name: the 30th column is free");
  /* the HUD pair (2 rows from hud_row) keeps its old behaviour */
  CHECK(gbmk_over_text(3, 17, 2, 17, 2, 12), "HUD rows 17-18: emblem on 17");
  CHECK(gbmk_over_text(3, 16, 2, 17, 2, 12), "HUD rows 17-18: emblem 16-17 overlaps");
  CHECK(!gbmk_over_text(3, 15, 2, 17, 2, 12), "HUD rows 17-18: emblem 15-16 is clear");
  CHECK(!gbmk_over_text(3, 19, 2, 17, 2, 12), "HUD rows 17-18: emblem 19+ is clear");
  CHECK(!gbmk_over_text(12, 17, 2, 17, 2, 12), "HUD text 12 cols: emblem at col 12 is clear");
  printf("host_gbmk_clip: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}

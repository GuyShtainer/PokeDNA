/* source/gb_origin.c -- BACKLOG #266, the static-encounter level floor for CREATE.
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gborigin_test.c source/gb_origin.c \
 *      -o /tmp/hgborigin && /tmp/hgborigin
 *
 * The resolver's answers for the five Gen-1 legendaries plus controls that must NOT
 * move: an ordinary breedable-era species stays at the caller's floor (5), an evolved
 * species keeps its own evolution floor, a higher caller floor is never lowered, Gen 2
 * and out-of-range inputs pass through untouched.
 */
#include <stdio.h>
#include <stdint.h>
#include "gb_origin.h"

static int g_check = 0, g_fail = 0;
#define CHECK(c, ...) do { g_check++; \
    if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

int main(void) {
  /* the five legendaries, from the caller's ordinary floor of 5 */
  CHECK(gb_origin_level_floor(1, false, 144, 5) == 50, "Articuno -> 50");
  CHECK(gb_origin_level_floor(1, false, 145, 5) == 50, "Zapdos -> 50");
  CHECK(gb_origin_level_floor(1, false, 146, 5) == 50, "Moltres -> 50");
  CHECK(gb_origin_level_floor(1, false, 150, 5) == 70, "Mewtwo -> 70");
  CHECK(gb_origin_level_floor(1, false, 151, 5) == 5,  "Mew: no in-game placement, stays 5");
  /* controls */
  CHECK(gb_origin_level_floor(1, false, 1, 5) == 5,    "Bulbasaur stays 5");
  CHECK(gb_origin_level_floor(1, false, 6, 36) == 36,  "Charizard keeps its evolution floor");
  CHECK(gb_origin_level_floor(1, false, 144, 60) == 60, "a higher caller floor is never lowered");
  CHECK(gb_origin_level_floor(2, false, 25, 5) == 5,   "Gen 2 Pikachu untouched");
  CHECK(gb_origin_level_floor(0, false, 144, 5) == 5,  "gen 0 passes through");
  CHECK(gb_origin_level_floor(1, false, 0, 5) == 5,    "dex 0 passes through");
  CHECK(gb_origin_static_level(1, false, 144) == 50 && gb_origin_static_level(1, false, 25) == 0, "static_level");
  /* Gen 2 roamers, level 40 (InitRoamMons: pokegold wildmons.asm:488-504, pokecrystal :493-506) */
  CHECK(gb_origin_level_floor(2, false, 243, 5) == 40, "GS Raikou -> 40");
  CHECK(gb_origin_level_floor(2, false, 244, 5) == 40, "GS Entei -> 40");
  CHECK(gb_origin_level_floor(2, false, 245, 5) == 40, "GS Suicune -> 40");
  CHECK(gb_origin_level_floor(2, true, 243, 5) == 40,  "Crystal Raikou -> 40");
  CHECK(gb_origin_level_floor(2, true, 244, 5) == 40,  "Crystal Entei -> 40");
  CHECK(gb_origin_level_floor(2, true, 245, 5) == 40,  "Crystal Suicune (Tin Tower) -> 40");
  /* P471-D rows, both Gen-2 tables */
  for (int c = 0; c < 2; c++) {
    CHECK(gb_origin_level_floor(2, c, 249, 5) == 40, "Lugia -> 40 (crystal=%d)", c);
    CHECK(gb_origin_level_floor(2, c, 250, 5) == 40, "Ho-Oh -> 40 (crystal=%d)", c);
    CHECK(gb_origin_level_floor(2, c, 144, 5) == 50, "Articuno trade-in -> 50 (crystal=%d)", c);
    CHECK(gb_origin_level_floor(2, c, 145, 5) == 50, "Zapdos trade-in -> 50 (crystal=%d)", c);
    CHECK(gb_origin_level_floor(2, c, 146, 5) == 50, "Moltres trade-in -> 50 (crystal=%d)", c);
    CHECK(gb_origin_level_floor(2, c, 150, 5) == 70, "Mewtwo trade-in -> 70 (crystal=%d)", c);
    /* breedable / evolvable at a lower level: NO row */
    CHECK(gb_origin_static_level(2, c, 143) == 0, "Snorlax no row (crystal=%d)", c);
    CHECK(gb_origin_static_level(2, c, 131) == 0, "Lapras no row (crystal=%d)", c);
    CHECK(gb_origin_static_level(2, c, 185) == 0, "Sudowoodo no row (crystal=%d)", c);
    CHECK(gb_origin_static_level(2, c, 251) == 0, "Celebi no row (crystal=%d)", c);
  }
  CHECK(gb_origin_level_floor(2, false, 245, 60) == 60, "a higher caller floor is never lowered (Gen 2)");
  CHECK(gb_origin_level_floor(2, false, 1, 5) == 5 && gb_origin_level_floor(2, true, 1, 5) == 5, "Gen 2 non-roamer keeps the floor");
  CHECK(gb_origin_level_floor(1, false, 243, 5) == 5 && gb_origin_level_floor(1, true, 243, 5) == 5, "Gen 1 never takes a Gen 2 row");
  CHECK(gb_origin_static_level(2, true, 243) == 40 && gb_origin_static_level(2, true, 245) == 40, "static_level gen 2");
  printf("%d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

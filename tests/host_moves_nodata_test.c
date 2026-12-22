/* Host test (B560 A1, T4a): A BUILD WITHOUT THE LEARNSET TABLE NEVER GRADES LEGAL.
 *
 *   cc -std=c11 -O2 -I source tests/host_moves_nodata_test.c source/gen3_legality_hooks.c \
 *      source/gen3_legality2.c source/encounters.c source/statics.c source/evolutions.c \
 *      source/gen3_pidiv.c source/gen3_edit.c source/gen3_mon.c source/gen3_save.c \
 *      source/gen3_daycare.c source/data_tables.c -o /tmp/hmn && /tmp/hmn
 *
 * NOTE WHAT IS *NOT* ON THAT LINE: source/learnsets2.c. Without it the weak fallbacks in
 * source/learnsets2.h answer, the moves hook reports itself ABSENT, and a Pokemon with
 * nothing wrong must come out CANNOT TELL: LEGAL needs every named family to have run.
 * (Sibling of tests/host_evo_nodata_test.c, which does the same for the evolution table.)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "learnsets2.h"
#include "gen3_edit.h"
#include "gen3_mon.h"
#include "gen3_legality2.h"
#include "gen3_legality_hooks.h"
#include "data_tables.h"

static int g_fail = 0, g_checks = 0;
#define CHECK(c, msg) do { g_checks++; if (!(c)) { printf("  !! FAIL: %s\n", msg); g_fail++; } } while (0)

int main(void) {
  CHECK(!lg2_have_data(), "the learnset table really is absent");
  CHECK(!pk2_moves_data_ok(), "the moves hook's own data gate agrees");

  uint8_t rec[80];
  gen3_build_mon(286 /* Poochyena */, 3, 0x1234ABCDu, 0x00010002u, "GUY", 3, rec);
  EditMon e;
  gen3_edit_load(rec, false, &e);
  em_set_metloc(&e, 0x11);        /* Emerald Route 102: Poochyena is wild there at L3-4 */
  em_set_metlevel(&e, 3);
  gen3_edit_commit(&e, rec);
  PkMon m;
  memset(&m, 0, sizeof m);
  pk_decode_mon(rec, false, &m);

  Pk2Report R;
  pk_check_legality2(&m, &R);
  CHECK((R.hooks_absent & PK2_HOOK_MOVES) != 0, "PK2_HOOK_MOVES is set");
  CHECK(R.n_suspect == 0 && R.n_invalid == 0, "nothing is flagged without the table");
  CHECK(R.origin == PK2_ORG_WILD, "the encounter hook still found its origin");
  CHECK(R.grade == PK2_CANNOT_TELL && pk2_grade_of(&R) == PK2_CANNOT_TELL,
        "a missing learnset table grades CANNOT TELL, never LEGAL, even with a known origin");
  printf("     Poochyena R102 L3 without learnsets2 -> %s, origin \"%s\", hooks_absent=0x%02X\n",
         pk2_grade_name(R.grade), R.origin_text, R.hooks_absent);

  printf("host_moves_nodata_test: %d checks, %d failures\n", g_checks, g_fail);
  printf("host_moves_nodata_test: %s\n", g_fail ? "FAILURES" : "ALL PASS");
  return g_fail ? 1 : 0;
}

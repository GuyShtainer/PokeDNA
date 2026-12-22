/* source/gb_legal_fallback.c alone (no generated table): the build still links and the
 * table reports ABSENT; every answer is the one that accuses nobody (B562).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gblegal_fallback_test.c \
 *      source/gb_legal_fallback.c -o /tmp/hgblfb && /tmp/hgblfb
 */
#include <stdio.h>
#include "gb_legal_tbl.h"

static int fail;
#define CHECK(c, m) do { if (!(c)) { printf("  !! FAIL: %s\n", m); fail++; } } while (0)

int main(void) {
  static const uint16_t dexes[] = {0, 1, 25, 101, 150, 251, 252, 65535};
  CHECK(!gbl_have(), "table present with only the fallback linked");
  for (unsigned i = 0; i < sizeof dexes / sizeof dexes[0]; i++) {
    uint16_t d = dexes[i];
    CHECK(gbl_can_learn(d, 0) && gbl_can_learn(d, 255), "fallback can_learn must be true");
    CHECK(gbl_floor(d) == 0, "fallback floor must be 0");
    CHECK(gbl_prevo(d) == 0, "fallback prevo must be 0");
    CHECK(gbl_can_breed(d), "fallback can_breed must be true");
    CHECK(gbl_catch_ok(d, 0) && gbl_catch_ok(d, 255), "fallback catch_ok must be true");
    CHECK(!gbl_is_trade(d, 0x5D, 0x7766, 283), "fallback is_trade must be false");
  }
  printf("%s: fallback reports the legal tables absent and accuses nobody\n", fail ? "FAIL" : "PASS");
  return fail ? 1 : 0;
}

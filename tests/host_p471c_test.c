/* P471 lane C pins: the Transfers walk's pure row-admission rule (2855, parked Gen-3 originals).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_p471c_test.c source/xfer_reconcile.c source/gb_sidecar.c \
 *      source/bank_cell.c source/xfer_rec.c source/gb_edit.c source/gen1_save.c source/gen2_save.c source/gen1_write.c \
 *      source/gen2_write.c source/gen12_convert.c source/gen3_clip.c source/gen3_box.c source/gen3_mon.c \
 *      source/gen3_save.c source/gen3_edit.c source/gen3_daycare.c source/data_tables.c source/item_map_g2g3.c \
 *      -o /tmp/hp471c && /tmp/hp471c
 *
 * Mutation: put `if (kind != XR_KIND_NATIVE_HOME) return false;` back at the top of xrc_row_admit (the old
 * "skip G3_HOME" rule) -> the G3_HOME admit and the order cases fail. Raising XRC_ROW_CAP -> the cap cases fail.
 */
#include <stdio.h>
#include <string.h>
#include "xfer_reconcile.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

int main(void) {
  CHECK(XRC_ROW_CAP == 64, "cap is 64 (GB_RECON_MAX_HITS)");
  CHECK(xrc_row_admit(XR_KIND_NATIVE_HOME, 0), "native admitted at 0");
  CHECK(xrc_row_admit(XR_KIND_NATIVE_HOME, 63), "native admitted at 63");
  CHECK(!xrc_row_admit(XR_KIND_NATIVE_HOME, 64), "native refused at the cap");
  CHECK(xrc_row_admit(XR_KIND_G3_HOME, 0), "G3_HOME admitted at 0");
  CHECK(xrc_row_admit(XR_KIND_G3_HOME, 63), "G3_HOME admitted at 63");
  CHECK(!xrc_row_admit(XR_KIND_G3_HOME, 64), "G3_HOME never past the cap");
  CHECK(!xrc_row_admit(XR_KIND_NATIVE_HOME, -1) && !xrc_row_admit(XR_KIND_G3_HOME, -1), "negative have refused");
  for (int k = 2; k < 256; k++) CHECK(!xrc_row_admit((uint8_t)k, 0), "unknown kind refused");

  CHECK(xrc_row_rank(XR_KIND_NATIVE_HOME) == 0, "native rank 0");
  CHECK(xrc_row_rank(XR_KIND_G3_HOME) == 1, "G3_HOME ranks after native");
  CHECK(xrc_row_rank(7) == 2, "unknown kind ranks last");

  char out[40];
  int n = xrc_row_text_passive("PIKACHU", "Parked: Gen-3 original", out);
  CHECK(n == (int)strlen(out) && strcmp(out, "PIKACHU  Parked: Gen-3 original") == 0, "passive row text");
  n = xrc_row_text_passive("ABCDEFGHIJKLMNOP", "Parked: Gen-3 original", out);
  CHECK(n <= 39 && out[n] == 0, "passive row text capped at 39");

  if (fails) { printf("p471c: %d FAILED\n", fails); return 1; }
  printf("p471c: all ok\n");
  return 0;
}

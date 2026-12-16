/* B525 tests 7 and 9: the Gen 1/2 status byte through gb_get/set_status and gb_commit_checked.
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_status_gb_test.c \
 *      source/gb_session.c source/gb_edit.c source/gen1_save.c source/gen1_write.c \
 *      source/gen2_save.c source/gen2_write.c source/data_tables.c \
 *      -o /tmp/hstgb && /tmp/hstgb
 *
 * Corpus: Red.sav (party idx0 healthy; box 2 idx1 FRZ 0x20), Gold.sav (party idx0 healthy,
 * box 1 idx0 a plain box record). Read-only: every edit is on a copy of the staged list.
 * Box numbers below are the in-game 1-based numbers; the list index is box-1. */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_edit.h"
#include "gb_session.h"

#define ROMS PDNA_ROMS "/gb"
static int g_check, g_fail;
#define CHECK(c, msg) do { g_check++; if (!(c)) { printf("  !! FAIL: %s\n", (msg)); g_fail++; } } while (0)

static uint8_t g_img[65536], g_scratch[GBS_SCRATCH_BYTES], g_list[GBS_LIST_BYTES], g_work[GBS_LIST_BYTES];
static GbSession g_s;

static bool open_save(const char* name) {
  char path[256]; FILE* f; uint32_t n;
  snprintf(path, sizeof path, "%s/%s", ROMS, name);
  f = fopen(path, "rb");
  if (!f) { printf("  skip: %s not found\n", path); return false; }
  n = (uint32_t)fread(g_img, 1, sizeof g_img, f);
  fclose(f);
  return gbs_open(&g_s, g_img, n, g_scratch, sizeof g_scratch) == GBS_OK;
}
static bool load_mon(GbEditMon* e, int box, int slot) {
  if (gbs_load_list(&g_s, box, g_list) != GBS_OK) return false;
  return gb_load(e, g_s.gen, g_list, box, slot);
}

/* Set `st` on the mon, commit into a copy of the list, reload and compare the byte. */
static void set_commit_reread(int box, int slot, uint8_t st, const char* what) {
  GbEditMon e, r;
  if (!load_mon(&e, box, slot)) { CHECK(0, "load"); return; }
  CHECK(gb_set_status(&e, st), what);
  memcpy(g_work, g_list, GBS_LIST_BYTES);
  CHECK(gb_commit_checked(&e, g_work, box, slot), "commit_checked accepts the status edit");
  CHECK(gb_load(&r, g_s.gen, g_work, box, slot) && gb_get_status(&r) == st, "re-read through the list gives the byte back");
  /* the byte lands at its documented offset: 0x04 Gen 1, 0x20 Gen 2 party */
  CHECK(r.rec[g_s.gen == GB_GEN1 ? 0x04 : 0x20] == st, "stored at the format offset");
}

/* A refused set leaves the whole record byte-identical. */
static void refused(int box, int slot, uint8_t st, const char* what) {
  GbEditMon e, b;
  if (!load_mon(&e, box, slot)) { CHECK(0, "load"); return; }
  b = e;
  CHECK(!gb_set_status(&e, st), what);
  CHECK(memcmp(&e, &b, sizeof e) == 0, "...and the record is byte-identical");
}

static void test7(void) {
  GbEditMon e;
  printf("\n== test 7: Gen 1 / Gen 2 status set ==\n");
  if (open_save("Red.sav")) {
    int pb = gbs_party_box(&g_s);
    set_commit_reread(pb, 0, 0x08, "Red party idx0 := PSN");
    set_commit_reread(1, 1, 0x00, "Red box 2 idx1 (FRZ) := OK");
    CHECK(load_mon(&e, 1, 1) && gb_get_status(&e) == 0x20, "Red box 2 idx1 reads FRZ 0x20 before the edit");
    set_commit_reread(1, 1, 0x04, "Red box 2 idx1 := SLP4 (a boxed mon keeps its status)");
    /* HP 0 refuses: party idx0 after gb_set_current_hp 0 */
    CHECK(load_mon(&e, pb, 0), "load party idx0");
    CHECK(gb_set_current_hp(&e, 0) && gb_get_current_hp(&e) == 0, "HP set to 0");
    { GbEditMon b = e; CHECK(!gb_set_status(&e, 0x08), "Red party idx0 at HP 0 refuses status");
      CHECK(memcmp(&e, &b, sizeof e) == 0, "...and the record is byte-identical"); }
  }
  if (open_save("Gold.sav")) {
    int pb = gbs_party_box(&g_s);
    set_commit_reread(pb, 0, 0x08, "Gold party idx0 := PSN");
    refused(0, 0, 0x08, "Gold box 1 idx0 refuses (no status byte in a Gen-2 box record)");
  }
}

static void test9(void) {
  GbEditMon e;
  printf("\n== test 9: gb_status_shown ==\n");
  if (!open_save("Gold.sav")) return;
  CHECK(load_mon(&e, 0, 0) && !gb_status_shown(&e), "false on a Gold box record");
  CHECK(load_mon(&e, gbs_party_box(&g_s), 0) && gb_status_shown(&e), "true on a Gold party record");
  CHECK(load_mon(&e, gbs_party_box(&g_s), 0) && gb_set_egg(&e, true) && !gb_status_shown(&e), "false on a Gold party egg");
}

int main(void) {
  test7();
  test9();
  printf("\nhost_status_gb: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

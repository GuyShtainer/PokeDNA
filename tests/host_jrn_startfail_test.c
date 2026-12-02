/* Host test for P470-STRETCH B474: jrnapp_start_failed() -- "edit history could not start (a card error)". Real jrn_app.c + journal.c
 * over the RAM card. The Box footer toast PDNA_HIST_FAILED shows only when this is true (site pin: host_b474_notice_sites_test.py).
 *   healthy prepare                 -> false (history runs)
 *   prepare hits a card error       -> TRUE, state JA_ERROR (the case the notice is for)
 *   read-only open (history never wanted: write_ok false) -> false (JA_OFF)
 *   after jrnapp_close              -> false
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_startfail_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/jrn_app.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hp470-startfail-t && /tmp/hp470-startfail-t <saves...>
 */
#include "jrn_harness.h"
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "savefile.h"
#include "pdna_layout.h"

void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

static uint8_t sv[G3_SAVE_FILE_SIZE];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int slot;
static ImgRec RA;

static int world(const uint8_t* file) {
  int s;
  memcpy(sv, file, G3_SAVE_FILE_SIZE);
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  s = gen3_find_section(sv, slot, 0);
  if (s < 0) return 0;
  memcpy(sb2, sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE, sizeof sb2);
  return 1;
}

static void t_all(const uint8_t* file) {
  int rc;
  CHECK(world(file), "world");
  CHECK(jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") == JA_OK, "healthy: open");
  CHECK(!jrnapp_start_failed(&RA), "healthy open: not failed");
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && !jrnapp_start_failed(&RA) && jrnapp_state(&RA) == JA_OK, "healthy prepare: history runs, no notice");
  jrnapp_close(&RA);
  CHECK(!jrnapp_start_failed(&RA), "after close: not failed");

  CHECK(world(file), "world 2");
  CHECK(jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") == JA_OK, "faulted: open");
  rd_fail_all_writes = 1;
  rc = jrnapp_prepare(&RA, sb2, false);
  rd_fail_all_writes = 0;
  CHECK(rc != JRN_OK, "faulted: the first fill fails (rc %d)", rc);
  CHECK(jrnapp_state(&RA) == JA_ERROR, "faulted: state is JA_ERROR (%d)", jrnapp_state(&RA));
  CHECK(jrnapp_start_failed(&RA), "faulted prepare: the notice condition is TRUE");
  jrnapp_close(&RA);
  CHECK(!jrnapp_start_failed(&RA), "faulted, then closed: false again");

  CHECK(world(file), "world 3");
  jrnapp_open(&RA, sv, slot, sb2, false, false, "/PokeDNA/t.sav");
  CHECK(!jrnapp_start_failed(&RA) && jrnapp_state(&RA) == JA_OFF, "read-only open: history never wanted, no notice (state %d)", jrnapp_state(&RA));
  jrnapp_close(&RA);
  CHECK(strcmp(PDNA_HIST_FAILED, "History off: card error") == 0 && strlen(PDNA_HIST_FAILED) <= 25, "wording pinned, fits the 26-byte toast");
}

int main(int argc, char** argv) {
  int a;
  static uint8_t file[G3_SAVE_FILE_SIZE];
  setvbuf(stdout, 0, _IONBF, 0);
  for (a = 1; a < argc; a++) {
    FILE* fp = fopen(argv[a], "rb");
    Gen3SaveInfo info;
    static uint8_t scratch[G3_SECTOR_DATA_SIZE * 4];
    if (!fp) continue;
    if (fread(file, 1, sizeof file, fp) != sizeof file) { fclose(fp); continue; }
    fclose(fp);
    if (!gen3_parse_into(file, sizeof file, &info, scratch)) continue;
    slot = info.slot;
    printf("== %s (slot %d)\n", argv[a], slot);
    t_all(file);
  }
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

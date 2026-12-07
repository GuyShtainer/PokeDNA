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
#include "journal_int.h"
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
static ImgFlags F;
static uint8_t pc[G3_PC_BYTES];

static uint8_t* sec_of(int region) {
  int s = gen3_find_section(sv, slot, region);
  return s < 0 ? 0 : sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static int read_pc(void) {
  int id;
  for (id = G3_SID_PKMN_STORAGE_START; id <= G3_SID_PKMN_STORAGE_END; id++) {
    const uint8_t* s = sec_of(id);
    if (!s) return 0;
    memcpy(pc + (uint32_t)(id - G3_SID_PKMN_STORAGE_START) * G3_SECTOR_DATA_SIZE, s, G3_SECTOR_DATA_SIZE);
  }
  return 1;
}
/* the journal directory key exactly as jrn_app.c derives it (P470-HIST: identity key folded with the save path; Gen 3, not FRLG) */
static uint64_t key_of(void) {
  uint16_t tid = (uint16_t)(sb2[SB2_OFF_TRAINER_ID] | (sb2[SB2_OFF_TRAINER_ID + 1] << 8));
  uint16_t sid = (uint16_t)(sb2[SB2_OFF_TRAINER_ID + 2] | (sb2[SB2_OFF_TRAINER_ID + 3] << 8));
  return jrn_key_path(jrn_key64(sb2 + SB2_OFF_PLAYER_NAME, 8, tid, sid, sb2[SB2_OFF_GENDER], 0u), "/PokeDNA/t.sav");
}
/* a segment header a newer build would have left: valid magic + crc, unknown version (the journal_test t_version_foreign shape) */
static void plant_foreign(uint64_t key, unsigned seg) {
  uint8_t h[JRN_SEG_HDR]; uint32_t c;
  memset(h, 0, sizeof h);
  memcpy(h, "PDJS", 4); jrn_wr16(h + 4, JRN_SEG_VER3 + 1u); jrn_wr16(h + 6, 17); jrn_wr32(h + 8, 1);
  h[12] = NREG; jrn_wr16(h + 14, RSZ);
  c = jrn_crc32_update(0, h, 28); jrn_wr32(h + 28, c);
  CHECK(raw_write(key, seg, 0, h, sizeof h) == 0, "plant foreign header");
}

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
  /* B474-FIX: the silent states. A foreign-version journal is JA_FOREIGN (4), never the card-error notice. */
  CHECK(world(file), "world 4");
  CHECK(jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK, "foreign: a first journal exists");
  jrnapp_close(&RA);
  plant_foreign(key_of(), 1);
  card_remount();
  CHECK(jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") == JA_FOREIGN, "foreign: open says JA_FOREIGN");
  CHECK(jrnapp_state(&RA) == JA_FOREIGN && !jrnapp_start_failed(&RA), "foreign journal: state 4, no card-error notice (state %d)", jrnapp_state(&RA));
  jrnapp_close(&RA);

  /* a flush whose verify fails (the card lies about its writes) leaves a gap / stopped journal: history is off, but not a start failure */
  CHECK(world(file), "world 5");
  imgf_clear(&F);
  CHECK(jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/t.sav") == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc(), "gap: healthy start");
  { uint32_t i; for (i = 0; i < 6; i++) pc[300 + i] = (uint8_t)(pc[300 + i] ^ 0x11 ^ (uint8_t)i); }
  CHECK(img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc) && jrnapp_flush() == JRN_OK, "gap: a first step records (the owner record lands, so the lie hits the step, not the start)");
  { uint32_t i; for (i = 0; i < 6; i++) pc[900 + i] = (uint8_t)(pc[900 + i] ^ 0x22 ^ (uint8_t)i); }
  (void)img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc);
  rd_lie_writes = 1;
  rc = jrnapp_flush();
  rd_lie_writes = 0;
  CHECK(rc != JRN_OK, "gap: the lying card's flush fails (rc %d)", rc);
  CHECK(jrnapp_state(&RA) == JA_GAP || jrnapp_state(&RA) == JA_STOPPED, "gap: state is GAP or STOPPED (%d)", jrnapp_state(&RA));
  CHECK(!jrnapp_start_failed(&RA), "gap/stopped: not a start failure, no card-error notice (state %d)", jrnapp_state(&RA));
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

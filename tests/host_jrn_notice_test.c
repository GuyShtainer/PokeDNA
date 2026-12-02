/* Host test for P470-NOTICE: jrnapp_changed_outside() -- "the save was changed outside PokeDNA". Real jrn_app.c + journal.c over
 * the RAM card. Five scenarios, each followed by ONE recorded step and then an undo:
 *   fresh card (no history yet)      -> flag false before and after
 *   same image reopened              -> flag false (the image matches the last record)
 *   offline-edited image, same file  -> flag TRUE at open, an undo says NOTHING and the flag stays; clears after the first step
 *   foreign owner (another file)     -> flag false (the history is not this file's, so "changed outside" would be a guess)
 *   own step whose flush FAILED      -> flag TRUE on reopen: the flag is about REACHABILITY, not authorship, so the text must not say
 *                                       who wrote it (END-REVIEW D1: PDNA_UNDO_OUTSIDE read "Save edited elsewhere." about PokeDNA's own edit)
 *
 *   cc -std=c11 -Wall -Wextra -Wno-unused-function -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf \
 *      -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source tests/host_jrn_notice_test.c \
 *      source/img_stage.c source/gen3_save.c source/journal.c source/journal_undo.c source/journal_fs.c source/jrn_app.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hp470-notice-t && /tmp/hp470-notice-t <saves...>
 */
#include "jrn_harness.h"
#include "gen3_save.h"
#include "gen3_box.h"
#include "img_stage.h"
#include "jrn_app.h"
#include "savefile.h"
#include "journal_int.h"
#include "pdna_layout.h"
#include "pdna_layout.h"

void log_line(const char* fmt, ...) { (void)fmt; }
void rmbl_pause(void) {}
void rmbl_resume(void) {}

#define PCB G3_PC_BYTES
static uint8_t sv[G3_SAVE_FILE_SIZE];
static uint8_t pc[PCB];
static uint8_t sb2[G3_SECTOR_DATA_SIZE];
static int slot;
static ImgRec RA;
static ImgFlags F;

static uint8_t* sec_of(int region) {
  int s = gen3_find_section(sv, slot, region);
  return s < 0 ? 0 : sv + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * G3_SECTOR_SIZE;
}
static void edit_offline(uint16_t off) {                   /* the PC edits the .sav: flip bytes in region 5, checksum kept valid */
  uint8_t* s = sec_of(5);
  uint16_t cs;
  s[off] ^= 0x5A; s[off + 1] ^= 0xA5;
  cs = gen3_checksum(s, G3_SECTOR_DATA_SIZE);
  s[G3_OFF_CHECKSUM] = (uint8_t)cs; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(cs >> 8);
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
static int open_as(const char* path) {
  return jrnapp_open(&RA, sv, slot, sb2, false, true, path) == JA_OK && jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc();
}
static int step(uint32_t off) {                            /* one recorded step, flushed */
  uint32_t i;
  for (i = 0; i < 6; i++) pc[off + i] = (uint8_t)(pc[off + i] ^ 0x11 ^ (uint8_t)i);
  return img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc) && jrnapp_flush() == JRN_OK;
}
static int world(const uint8_t* file) {
  memcpy(sv, file, G3_SAVE_FILE_SIZE);
  card_fresh(FM_FAT);
  rd_fattime_hook = jrn_fattime_filter;
  imgf_clear(&F);
  if (!sec_of(0)) return 0;
  memcpy(sb2, sec_of(0), sizeof sb2);
  return 1;
}

/* After the step, an undo works (the step is reachable) and the flag is false. */
static void step_then_undo(const char* what) {
  char nm[25];
  CHECK(step(300), "%s: one step records", what);
  CHECK(!jrnapp_changed_outside(), "%s: the flag is clear after the step", what);
  CHECK(jrnapp_step(-1, nm) == JRN_OK, "%s: the undo reaches the step", what);
  CHECK(!jrnapp_changed_outside(), "%s: and stays clear after the undo", what);
}

static void t_fresh(const uint8_t* file) {
  CHECK(world(file) && open_as("/PokeDNA/t.sav"), "fresh: open");
  CHECK(!jrnapp_changed_outside(), "fresh card: no history yet is NOT 'changed outside'");
  step_then_undo("fresh");
}
static void t_same(const uint8_t* file) {
  char nm[25];
  CHECK(world(file) && open_as("/PokeDNA/t.sav") && step(900), "same: first session records A");
  CHECK(open_as("/PokeDNA/t.sav"), "same: reopen on the unchanged image");
  CHECK(!jrnapp_changed_outside(), "same image reopened: flag false");
  CHECK(jrnapp_step(-1, nm) == JRN_OK, "same: the old step is undoable");
  CHECK(!jrnapp_changed_outside(), "same: still false");
  CHECK(open_as("/PokeDNA/t.sav"), "same: reopen once more");   /* the cursor marker may or may not have landed; either way not 'outside' */
  step_then_undo("same");
}
static void t_offline(const uint8_t* file) {
  char nm[25];
  CHECK(world(file) && open_as("/PokeDNA/t.sav") && step(900), "offline: first session records A");
  edit_offline(2000);                                        /* the PC edits the save between sessions */
  CHECK(open_as("/PokeDNA/t.sav"), "offline: reopen on the edited image");
  CHECK(jrnapp_changed_outside(), "offline-edited image: flag TRUE");
  CHECK(jrnapp_step(-1, nm) == JRN_E_NOTHING || jrnapp_step(-1, nm) == JRN_NOOP, "offline: undo says nothing");
  CHECK(jrnapp_changed_outside(), "offline: an undo that did nothing does not clear it");
  CHECK(jrnapp_step(1, nm) != JRN_OK, "offline: redo says nothing too");
  CHECK(jrnapp_changed_outside(), "offline: nor does redo");
  step_then_undo("offline");
}
/* B486: a copy no longer reaches X's history at all (own ring per path), so "foreign owner" now means the owner record OF THIS FILE'S OWN
 * ring names another file (a path-hash twin or a hand-planted record): the history is not this file's, so "changed outside" would still
 * be a guess. The record is planted by hand (36 B: "PDOW", FNV-1a 32 of the folded path, 24-char base, CRC32 of the first 32). */
static void own_build(const char* path, uint8_t out[36]) {
  uint32_t h = 2166136261u, c, i;
  const char* base = strrchr(path, '/');
  memset(out, 0, 36);
  memcpy(out, "PDOW", 4);
  for (i = 0; path[i] && i < 255u; i++) { uint8_t ch = (uint8_t)path[i]; if (ch >= 'A' && ch <= 'Z') ch = (uint8_t)(ch + 32); h = (h ^ ch) * 16777619u; }
  out[4] = (uint8_t)h; out[5] = (uint8_t)(h >> 8); out[6] = (uint8_t)(h >> 16); out[7] = (uint8_t)(h >> 24);
  base = base ? base + 1 : path;
  for (i = 0; i < 24u && base[i]; i++) out[8 + i] = (uint8_t)base[i];
  c = jrn_crc32_update(0, out, 32);
  out[32] = (uint8_t)c; out[33] = (uint8_t)(c >> 8); out[34] = (uint8_t)(c >> 16); out[35] = (uint8_t)(c >> 24);
}
static int own_plant_for(const char* savepath, const char* names) {   /* overwrite <root>/r/<hex of savepath's key>.pdo with a record naming `names` */
  uint16_t tid = (uint16_t)(sb2[SB2_OFF_TRAINER_ID] | (sb2[SB2_OFF_TRAINER_ID + 1] << 8));
  uint16_t sid = (uint16_t)(sb2[SB2_OFF_TRAINER_ID + 2] | (sb2[SB2_OFF_TRAINER_ID + 3] << 8));
  uint64_t key = jrn_key_path(jrn_key64(sb2 + SB2_OFF_PLAYER_NAME, 8, tid, sid, sb2[SB2_OFF_GENDER], 0u), savepath);
  uint8_t b[36]; char p[96], hex[17]; FIL f; UINT bw = 0;
  own_build(names, b); jrn_key_hex(key, hex);
  snprintf(p, sizeof p, "/PokeDNA/journal/r/%s.pdo", hex);
  if (f_open(&f, p, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
  if (f_write(&f, b, 36, &bw) != FR_OK || bw != 36) { f_close(&f); return 0; }
  return f_close(&f) == FR_OK;
}
static void t_foreign(const uint8_t* file) {
  CHECK(world(file) && open_as("/PokeDNA/X.sav") && step(900), "foreign: X records A");
  CHECK(own_plant_for("/PokeDNA/X.sav", "/PokeDNA/Z.sav"), "foreign: X's own owner record is made to name another file");
  edit_offline(2000);
  CHECK(jrnapp_open(&RA, sv, slot, sb2, false, true, "/PokeDNA/X.sav") == JA_OK && jrnapp_owner_other(0), "foreign: X opens, the history is another file's");
  CHECK(!jrnapp_changed_outside(), "foreign owner: flag false");
  CHECK(jrnapp_prepare(&RA, sb2, false) == JRN_OK && read_pc(), "foreign: prepare");
  step_then_undo("foreign");
}

/* END-REVIEW D1: PokeDNA's own step whose journal flush fails (the app drops the rc at pdna_main.c `(void)jrnapp_flush()` and still writes the
 * .sav). The next open reports the flag TRUE although nothing was edited elsewhere, so the wording is pinned to a claim that stays true. */
static void t_ownfail(const uint8_t* file) {
  uint32_t i;
  CHECK(world(file) && open_as("/PokeDNA/t.sav") && step(900), "ownfail: session 1 records A");
  CHECK(open_as("/PokeDNA/t.sav"), "ownfail: session 2 opens");
  for (i = 0; i < 6; i++) pc[1500 + i] = (uint8_t)(pc[1500 + i] ^ 0x22 ^ (uint8_t)i);
  CHECK(img_stage_sections(&F, &RA, sv, slot, G3_SID_PKMN_STORAGE_START, G3_SID_PKMN_STORAGE_END, pc), "ownfail: the step stages");
  rd_fail_all_writes = 1;
  (void)jrnapp_flush();                                      /* the flush fails; the app goes on and writes the save regardless */
  rd_fail_all_writes = 0;
  CHECK(open_as("/PokeDNA/t.sav"), "ownfail: session 3 reopens on PokeDNA's own image");
  CHECK(jrnapp_changed_outside(), "ownfail: the flag is TRUE (it means 'the history cannot reach this save', whoever wrote it)");
  CHECK(strstr(PDNA_UNDO_OUTSIDE, "elsewhere") == 0 && strstr(PDNA_UNDO_OUTSIDE, "outside") == 0 && strstr(PDNA_UNDO_OUTSIDE, "edited") == 0,
        "ownfail: the wording does not blame another party (%s)", PDNA_UNDO_OUTSIDE);
  CHECK(strcmp(PDNA_UNDO_OUTSIDE, "Save not in history.") == 0, "ownfail: the wording is pinned");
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
    t_fresh(file); t_same(file); t_offline(file); t_foreign(file); t_ownfail(file);
  }
  printf("%lu checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

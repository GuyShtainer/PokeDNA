/* Host test for P450-S6: what a map-list switch STAGES. The app flips flags in the live SaveBlock1 buffer and
 * stages it through the funnel (app_hold_sb1 -> img_stage_sections(1..4)); this runs the same funnel on the real
 * saves and pins that a flip touches ONLY its flag byte and that section's checksum, and that flipping back
 * stages nothing. Emerald: Potion ball 0x3E8, trainer 0x500+615, person 0x2F9. FireRed: flag 0x28.
 *   cc -std=c11 -Wall -Wextra -I source tests/host_maplist_stage_test.c source/img_stage.c source/gen3_save.c \
 *      source/journal.c source/journal_undo.c source/gen3_flags.c source/data_tables.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/rom_script.c source/rom_map.c \
 *      source/rom_trainer.c source/gen3_items.c -o /tmp/hmls && /tmp/hmls <saves...>
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "gen3_save.h"
#include "gen3_flags.h"
#include "img_stage.h"
#include "rom_maplist.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static uint8_t file[G3_SAVE_FILE_SIZE], work[G3_SAVE_FILE_SIZE];
static uint8_t sb1[G3_SAVEBLOCK1_BYTES + 64], sb1_ref[G3_SAVEBLOCK1_BYTES + 64];

/* Flip `flag` in sb1 (as the switch does), stage 1..4, and check exactly the flag byte + its checksum moved. */
static void one_flag(Gen3SaveInfo* info, PkGame g, int flag, const char* what) {
  ImgFlags F;
  uint32_t diff_off = 0, nd = 0, i;
  int sid, s;
  imgf_clear(&F);
  memcpy(work, file, sizeof work);
  memcpy(sb1_ref, sb1, G3_SAVEBLOCK1_BYTES);
  pk_flag_set(sb1, g, flag, !pk_flag_get(sb1, g, flag));
  for (i = 0; i < G3_SAVEBLOCK1_BYTES; i++) if (sb1[i] != sb1_ref[i]) { diff_off = i; nd++; }
  CHECK(nd == 1, "%s: the flip changes exactly one SaveBlock1 byte (%u)", what, (unsigned)nd);
  CHECK(img_stage_sections(&F, 0, work, info->slot, G3_SID_SAVEBLOCK1_START, G3_SID_SAVEBLOCK1_END, sb1), "%s: stage returns true", what);
  {
    uint32_t base = (uint32_t)info->slot * G3_SLOT_BYTES, bad = 0, nbytes = 0;
    uint32_t other = info->slot ? 0u : (uint32_t)G3_SLOT_BYTES;
    int target = -1;
    for (sid = G3_SID_SAVEBLOCK1_START; sid <= G3_SID_SAVEBLOCK1_END; sid++) {
      s = gen3_find_section(work, info->slot, sid);
      CHECK(s >= 0, "%s: section %d present", what, sid);
      if (s < 0) continue;
      if (diff_off < (uint32_t)(sid - 1 + 1) * 3968u && target < 0) target = sid;
    }
    for (i = 0; i < G3_SLOT_BYTES; i++) {
      if (work[base + i] == file[base + i]) continue;
      nbytes++;
      {
        uint32_t in_sec = i % G3_SECTOR_SIZE;
        int sec_pos = (int)(i / G3_SECTOR_SIZE);
        int found = gen3_find_section(work, info->slot, target);
        int is_flag = found == sec_pos && in_sec == diff_off - (uint32_t)(target - 1) * 3968u;
        int is_csum = found == sec_pos && (in_sec == G3_OFF_CHECKSUM || in_sec == G3_OFF_CHECKSUM + 1u);
        if (!is_flag && !is_csum) bad++;
      }
    }
    CHECK(bad == 0, "%s: %u byte(s) changed outside the flag byte and its section checksum", what, (unsigned)bad);
    CHECK(nbytes >= 1 && nbytes <= 3, "%s: %u bytes changed (want the flag byte plus at most a 2-byte checksum)", what, (unsigned)nbytes);
    CHECK(memcmp(work + other, file + other, G3_SLOT_BYTES) == 0,
          "%s: the other slot is untouched", what);
  }
  /* flip back and re-stage: the image returns byte-for-byte; a re-stage of identical bytes changes nothing */
  pk_flag_set(sb1, g, flag, !pk_flag_get(sb1, g, flag));
  CHECK(memcmp(sb1, sb1_ref, G3_SAVEBLOCK1_BYTES) == 0, "%s: a double flip restores SaveBlock1", what);
  CHECK(img_stage_sections(&F, 0, work, info->slot, G3_SID_SAVEBLOCK1_START, G3_SID_SAVEBLOCK1_END, sb1), "%s: re-stage ok", what);
  CHECK(memcmp(work, file, sizeof work) == 0, "%s: a double flip stages nothing (image identical to the original)", what);
}

int main(int argc, char** argv) {
  int a, ran_any = 0;
  for (a = 1; a < argc; a++) {
    FILE* fp = fopen(argv[a], "rb");
    Gen3SaveInfo info;
    const char* base = strrchr(argv[a], '/');
    base = base ? base + 1 : argv[a];
    if (!fp) continue;
    if (fread(file, 1, sizeof file, fp) != sizeof file) { fclose(fp); continue; }
    fclose(fp);
    if (!gen3_parse_into(file, sizeof file, &info, sb1) || !info.sb1_ok) continue;
    if (strncmp(base, "Emerald", 7) == 0) {
      ran_any = 1;
      printf("== %s\n", argv[a]);
      one_flag(&info, PK_EMERALD, 0x3E8, "Emerald Potion ball 0x3E8");
      one_flag(&info, PK_EMERALD, 0x500 + 615, "Emerald trainer 0x500+615");
      one_flag(&info, PK_EMERALD, 0x2F9, "Emerald person 0x2F9");
    } else if (strncmp(base, "FireRed", 7) == 0) {
      ran_any = 1;
      printf("== %s\n", argv[a]);
      one_flag(&info, PK_FRLG, 0x28, "FireRed flag 0x28");
    }
  }
  if (!ran_any) printf("SKIP (no Emerald/FireRed save supplied)\n");
  printf("\n%d checks, %d failed\n", g_ran, g_fail);
  if (!g_fail) printf("OK: host_maplist_stage_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

/* ml_marks_targets.c: a host driver for the maplist-marks shot chain (P450-S8). For one retail ROM + its save it prints, for
 * every map that has a hidden item or hidden people, the map's group/num, its object count, its hidden-item bg events with their
 * x/y, save flag and flag state, and how many objects the save hides (flag set, not an item ball). The chain's expect_sym values
 * (s_mk_n, s_npc_n, s_hid_n) come from here, read straight off the ROM and save and NOT from the code under test.
 *   cc -std=c11 -Wall -Wextra -I source tools/ml_marks_targets.c source/rom_map.c source/rom_script.c source/rom_trainer.c \
 *      source/rom_maplist.c source/rom_gift.c source/gen3_flags.c source/gen3_save.c source/data_tables.c source/gen3_items.c -o /tmp/mlmk \
 *      && /tmp/mlmk <rom.gba> <save.sav> [group num]
 * Output: "map G.N objects O hidden_items H hidden_people P" then one line per hidden item: "  item x y flag set";
 * with `list` as the last argument it prints the Hidden items list in table order instead: "k G.N x y flag set" (the row index the
 * chain presses DOWN to, no filter). */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_map.h"
#include "gen3_save.h"
#include "gen3_flags.h"
#include "rom_maplist.h"

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}
static uint8_t sav[G3_SAVE_FILE_SIZE], sb1[G3_SAVEBLOCK1_BYTES + 64];

int main(int argc, char** argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s rom.gba save.sav [group num]\n", argv[0]); return 2; }
  int wg = argc > 4 && strcmp(argv[argc - 1], "list") != 0 ? atoi(argv[3]) : -1, wn = argc > 4 && strcmp(argv[argc - 1], "list") != 0 ? atoi(argv[4]) : -1;
  FILE* f = fopen(argv[1], "rb");
  FILE* sf = fopen(argv[2], "rb");
  if (!f || !sf) { perror("open"); return 2; }
  if (fread(sav, 1, sizeof sav, sf) != sizeof sav) { fprintf(stderr, "short save\n"); return 2; }
  Gen3SaveInfo info;
  if (!gen3_parse_into(sav, sizeof sav, &info, sb1) || !info.sb1_ok) { fprintf(stderr, "bad save\n"); return 2; }
  const char* b = strrchr(argv[2], '/'); b = b ? b + 1 : argv[2];
  PkGame g = strncmp(b, "Emerald", 7) == 0 ? PK_EMERALD : (strncmp(b, "FireRed", 7) == 0 || strncmp(b, "LeafGreen", 9) == 0) ? PK_FRLG : PK_RS;
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz)) { fprintf(stderr, "not a pinned retail ROM\n"); return 2; }
  if (argc > 3 && strcmp(argv[argc - 1], "list") == 0) {
    static uint8_t buf[ML_BORROW_BYTES] __attribute__((aligned(4)));
    if (ml_scan(&c, buf, sizeof buf, 0, 0) < 0) { fprintf(stderr, "scan failed\n"); return 2; }
    int nr = 0, nm = 0, k = 0;
    const MlRow* rows = ml_rows(&c, buf, &nr);
    const MlMap* maps = ml_maps(&c, buf, &nm);
    for (int i = 0; i < nr; i++) {
      if (ML_ROW_LIST(&rows[i]) != ML_LIST_HIDDEN) continue;
      int x = -1, y = -1;
      if (!ml_row_xy(&c, &maps[rows[i].map], &rows[i], &x, &y)) { x = y = -1; }
      printf("%d %d.%d %d %d flag 0x%X set %d\n", k++, maps[rows[i].map].group, maps[rows[i].map].num, x, y, rows[i].flag,
             pk_flag_get(sb1, g, rows[i].flag));
    }
    return 0;
  }
  unsigned ball = g == PK_FRLG ? 92u : 59u;
  for (int grp = 0; grp < 64; grp++) for (int num = 0; num < 256; num++) {
    if (wg >= 0 && (grp != wg || num != wn)) continue;
    RomMapHeader h; RomMapEvents ev;
    if (!rom_map_header(&c, grp, num, &h) || !h.events || !rom_map_events(&c, h.events, &ev)) continue;
    int hp = 0, nh = 0;
    for (int i = 0; i < ev.object_count; i++) {
      RomObjectEvent o;
      if (rom_object_event(&c, &ev, i, &o) && o.flag_id && pk_flag_get(sb1, g, o.flag_id) && o.graphics_id != ball) hp++;
    }
    for (int i = 0; i < ev.bg_count; i++) { RomBgEvent bg; if (rom_bg_event(&c, &ev, i, &bg) && bg.kind == 7) nh++; }
    if (!nh && !hp && wg < 0) continue;
    printf("map %d.%d objects %d hidden_items %d hidden_people %d\n", grp, num, ev.object_count, nh, hp);
    for (int i = 0; i < ev.bg_count; i++) {
      RomBgEvent bg;
      if (!rom_bg_event(&c, &ev, i, &bg) || bg.kind != 7) continue;
      uint32_t p = bg.param;
      unsigned flag = g == PK_FRLG ? ((p >> 16) & 0xFFu) + 0x3E8u : (p >> 16) + (g == PK_EMERALD ? 0x1F4u : 0x258u);
      printf("  item %d %d flag 0x%X set %d sb1_byte 0x%X bit %u\n", bg.x, bg.y, flag, pk_flag_get(sb1, g, (uint16_t)flag),
             (g == PK_FRLG ? 0x0EE0u : g == PK_EMERALD ? 0x1270u : 0x1220u) + (flag >> 3), flag & 7u);
    }
  }
  fclose(f); fclose(sf);
  return 0;
}

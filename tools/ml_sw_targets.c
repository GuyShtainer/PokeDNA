/* ml_sw_targets.c: a host driver for the maplists-sw shot chain (P450-S6). For one retail ROM + its save it walks each
 * list in table order (no filter) and prints, per (list, class, flag state), the first rows: their index k in that list,
 * flag number, shared count, map, the flag's byte offset inside SaveBlock1 and the switch kind. The chain presses DOWN k
 * times and reads the flag byte, so its expected values come from here, not from the code under test.
 *   cc -std=c11 -Wall -Wextra -I source tools/ml_sw_targets.c source/rom_script.c source/rom_map.c source/rom_trainer.c \
 *      source/rom_maplist.c source/rom_gift.c source/data_tables.c source/gen3_flags.c source/gen3_items.c source/gen3_save.c -o /tmp/mlsw \
 *      && /tmp/mlsw <rom.gba> <save.sav> [per_group]
 * Output line: list k cls flagset kind shared flag sb1_byte bit group num name */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_map.h"
#include "rom_script.h"
#include "rom_trainer.h"
#include "rom_maplist.h"
#include "gen3_save.h"
#include "gen3_flags.h"

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}
static uint8_t sav[G3_SAVE_FILE_SIZE], sb1[G3_SAVEBLOCK1_BYTES + 64];
static PkGame g_game;
static bool flag_cb(void* ctx, uint16_t flag) { (void)ctx; return pk_flag_get(sb1, g_game, flag); }

int main(int argc, char** argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s rom.gba save.sav [per_group]\n", argv[0]); return 2; }
  int per = argc > 3 ? atoi(argv[3]) : 2;
  FILE* f = fopen(argv[1], "rb");
  FILE* sf = fopen(argv[2], "rb");
  if (!f || !sf) { perror("open"); return 2; }
  if (fread(sav, 1, sizeof sav, sf) != sizeof sav) { fprintf(stderr, "short save\n"); return 2; }
  Gen3SaveInfo info;
  if (!gen3_parse_into(sav, sizeof sav, &info, sb1) || !info.sb1_ok) { fprintf(stderr, "bad save\n"); return 2; }
  { const char* b = strrchr(argv[2], '/'); b = b ? b + 1 : argv[2];
    g_game = strncmp(b, "Emerald", 7) == 0 ? PK_EMERALD : strncmp(b, "FireRed", 7) == 0 || strncmp(b, "LeafGreen", 9) == 0 ? PK_FRLG : PK_RS; }
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz)) { fprintf(stderr, "not a pinned retail ROM\n"); return 2; }
  static uint8_t buf[ML_BORROW_BYTES] __attribute__((aligned(4)));
  MlStats st;
  if (ml_scan_stats(&c, buf, sizeof buf, &st, 0, 0) < 0) { fprintf(stderr, "scan failed\n"); return 2; }
  int nr = 0, nm = 0;
  const MlRow* rows = ml_rows(&c, buf, &nr);
  const MlMap* maps = ml_maps(&c, buf, &nm);
  RomScriptWin* w = ml_window(&c, buf);
  static uint16_t out[4096];
  MlFilter flt; memset(&flt, 0, sizeof flt);
  MlFilterEnv env = { flag_cb, 0 };
  for (int list = 0; list < ML_LISTS; list++) {
    int cnt = ml_filter(rows, nr, list, &flt, -1, &env, out, 4096);
    int seen[ML_CLASSES][2]; memset(seen, 0, sizeof seen);
    printf("# list %d rows %d\n", list, cnt);
    for (int k = 0; k < cnt; k++) {
      const MlRow* r = &rows[out[k]];
      int cls = ML_ROW_CLASS(r);
      bool set = pk_flag_get(sb1, g_game, r->flag);
      if (cls >= ML_CLASSES || seen[cls][set] >= per) continue;
      seen[cls][set]++;
      char nb[48];
      if (!ml_row_name(&c, w, NULL, r, "", ml_trainers_ok(buf), nb, (int)sizeof nb)) nb[0] = 0;
      printf("%d %d %d %d %d %d 0x%X 0x%X %d %d %d %s\n", list, k, cls, (int)set, ml_sw_kind(list, cls, set), r->shared, r->flag,
             ((g_game == PK_FRLG ? 0x0EE0 : g_game == PK_EMERALD ? 0x1270 : 0x1220) + (r->flag >> 3)), r->flag & 7, maps[r->map].group, maps[r->map].num, nb);
    }
  }
  fclose(f); fclose(sf);
  return 0;
}

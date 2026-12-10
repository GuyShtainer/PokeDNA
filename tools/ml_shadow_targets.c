/* ml_shadow_targets.c: a host driver for the S-1 shot chain (P450 fix pass). It prints every People-list row (list 3, table
 * order, no filter) that sits on a tile a hidden object (flag SET, not an item ball) shares with a shown one, as
 * "k G.N x y flag set shown_gfx G hidden_gfx G": the row index the chain presses DOWN to, and the tile the HUD then reads. Values come from the ROM and
 * the save, not from the code under test.
 *   cc -std=c11 -Wall -Wextra -I source tools/ml_shadow_targets.c source/rom_script.c source/rom_map.c source/rom_trainer.c \
 *      source/rom_maplist.c source/rom_gift.c source/data_tables.c source/gen3_flags.c source/gen3_items.c source/gen3_save.c -o /tmp/mlshadow \
 *      && /tmp/mlshadow <rom.gba> <save.sav> */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rom_map.h"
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
  if (argc < 3) { fprintf(stderr, "usage: %s rom.gba save.sav\n", argv[0]); return 2; }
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
  unsigned ball = g_game == PK_FRLG ? 92u : 59u;
  static uint8_t buf[ML_BORROW_BYTES] __attribute__((aligned(4)));
  if (ml_scan(&c, buf, sizeof buf, 0, 0) < 0) { fprintf(stderr, "scan failed\n"); return 2; }
  int nr = 0, nm = 0;
  const MlRow* rows = ml_rows(&c, buf, &nr);
  const MlMap* maps = ml_maps(&c, buf, &nm);
  static uint16_t out[4096];
  MlFilter flt; memset(&flt, 0, sizeof flt);
  MlFilterEnv env = { flag_cb, 0 };
  int cnt = ml_filter(rows, nr, ML_LIST_PEOPLE, &flt, -1, &env, out, 4096);
  for (int k = 0; k < cnt; k++) {
    const MlRow* r = &rows[out[k]];
    const MlMap* m = &maps[r->map];
    int x = -1, y = -1;
    if (!ml_row_xy(&c, m, r, &x, &y)) continue;
    RomMapHeader h; RomMapEvents ev;
    if (!rom_map_header(&c, m->group, m->num, &h) || !h.events || !rom_map_events(&c, h.events, &ev)) continue;
    int hid = 0, shown = 0, hg = -1, sg = -1;
    for (int i = 0; i < ev.object_count; i++) {
      RomObjectEvent o;
      if (!rom_object_event(&c, &ev, i, &o) || o.x != x || o.y != y) continue;
      if (o.flag_id && pk_flag_get(sb1, g_game, o.flag_id) && o.graphics_id != ball) { if (!hid++) hg = o.graphics_id; }
      else if (!shown++) sg = o.graphics_id;
    }
    if (hid && shown)
      printf("%d %d.%d %d %d flag 0x%X set %d shown_gfx %d hidden_gfx %d\n", k, m->group, m->num, x, y, r->flag,
             (int)pk_flag_get(sb1, g_game, r->flag), sg, hg);
  }
  fclose(f); fclose(sf);
  return 0;
}

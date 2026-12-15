/* ml_names_scan.c (B535): ml_panel_targets.c with the row's MlMap passed to ml_row_name, so People / Items rows carry the
 * name the panel shows (role words for People), for EVERY row of the list: output k group num idx name. Used to FIND maps
 * (long names, twin names) by scan, never by a hand list.
 * ml_panel_targets.c: a host driver for the maplists-panel shot chain (P450-S5c). For one retail ROM it prints the first
 * rows of the default Items list (or Hidden items) in list order with each row's map and its cell read STRAIGHT from the
 * ROM's event tables (rom_object_event / rom_bg_event), not through ml_row_xy, so the chain's expect_sym values are
 * independent of the code under test.
 *   cc -std=c11 -Wall -Wextra -I source tools/ml_panel_targets.c source/rom_script.c source/rom_map.c source/rom_trainer.c \
 *      source/rom_maplist.c source/rom_gift.c source/data_tables.c source/gen3_flags.c source/gen3_items.c source/obj_role.c source/obj_group.c -o /tmp/mlpt && /tmp/mlpt <rom.gba> [list 0|1] [rows]
 * Output line: k group num idx x y name */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include "rom_map.h"
#include "rom_script.h"
#include "rom_trainer.h"
#include "rom_maplist.h"

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}
static bool no_flag(void* ctx, uint16_t flag) { (void)ctx; (void)flag; return false; }

int main(int argc, char** argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s rom.gba [list] [rows]\n", argv[0]); return 2; }
  int list = argc > 2 ? atoi(argv[2]) : 0, want = argc > 3 ? atoi(argv[3]) : 12;
  FILE* f = fopen(argv[1], "rb");
  if (!f) { perror("rom"); return 2; }
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz)) { fprintf(stderr, "not a pinned retail ROM\n"); return 2; }
  static uint8_t buf[ML_BORROW_BYTES] __attribute__((aligned(4)));
  MlStats st;
  int n = ml_scan_stats(&c, buf, sizeof buf, &st, 0, 0);
  if (n < 0) { fprintf(stderr, "scan failed\n"); return 2; }
  int nr = 0, nm = 0;
  const MlRow* rows = ml_rows(&c, buf, &nr);
  const MlMap* maps = ml_maps(&c, buf, &nm);
  RomScriptWin* w = ml_window(&c, buf);
  MlLayout L; ml_layout(&c, &L);
  static uint16_t out[4096];
  MlFilter flt; for (unsigned i = 0; i < sizeof flt; i++) ((uint8_t*)&flt)[i] = 0;
  MlFilterEnv env = { no_flag, 0 };
  int cnt = ml_filter(rows, nr, list, &flt, -1, &env, out, 4096);
  printf("list %d rows %d\n", list, cnt);
  for (int k = 0; k < cnt && k < want; k++) {
    const MlRow* r = &rows[out[k]];
    const MlMap* m = &maps[r->map];
    RomMapHeader h; RomMapEvents ev;
    int x = -1, y = -1;
    if (rom_map_header(&c, m->group, m->num, &h) && rom_map_events(&c, h.events, &ev)) {
      if (list == ML_LIST_HIDDEN) { RomBgEvent b; if (rom_bg_event(&c, &ev, r->idx, &b)) { x = b.x; y = b.y; } }
      else { RomObjectEvent o; if (rom_object_event(&c, &ev, r->idx, &o)) { x = o.x; y = o.y; } }
    }
    char nb[48];
    if (!ml_row_name(&c, w, m, r, "", ml_trainers_ok(buf), nb, (int)sizeof nb)) nb[0] = 0;
    printf("%d %d %d %d %d %d %s\n", k, m->group, m->num, r->idx, x, y, nb);
  }
  (void)L;
  fclose(f);
  return 0;
}

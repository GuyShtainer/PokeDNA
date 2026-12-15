/* ruby_exc_scan.c (B535 A4): a host scan of a Ruby / Sapphire ROM for the objects whose sprite id means something else
 * than in Emerald (the RS exceptions of source/obj_role.c k_ruby_exc). The list is READ FROM THE ROM's event tables, never
 * typed by hand: every object of every map is checked against the exception ids, and the role the Ruby table gives is
 * printed beside the Emerald one. Output line: group num idx gfx x y flag mapsec ruby_role | emerald_role (flag 0 = always shown).
 *   cc -std=c11 -Wall -Wextra -I source tools/ruby_exc_scan.c source/rom_script.c source/rom_map.c source/rom_trainer.c \
 *      source/rom_maplist.c source/rom_gift.c source/data_tables.c source/gen3_flags.c source/gen3_items.c \
 *      source/obj_role.c source/obj_group.c -o /tmp/rxs && /tmp/rxs Ruby.gba */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "rom_map.h"
#include "rom_script.h"
#include "rom_trainer.h"
#include "rom_maplist.h"
#include "obj_role.h"
#include "obj_group.h"

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}

int main(int argc, char** argv) {
  if (argc != 2) { fprintf(stderr, "usage: %s Ruby.gba|Sapphire.gba\n", argv[0]); return 2; }
  FILE* f = fopen(argv[1], "rb");
  if (!f) { perror("rom"); return 2; }
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz)) { fprintf(stderr, "not a pinned retail ROM\n"); return 2; }
  if (c.kind != ROM_RUBY && c.kind != ROM_SAPPHIRE) { fprintf(stderr, "not a Ruby / Sapphire ROM\n"); return 2; }
  static uint8_t buf[ML_BORROW_BYTES] __attribute__((aligned(4)));
  MlStats st;
  if (ml_scan_stats(&c, buf, sizeof buf, &st, 0, 0) < 0) { fprintf(stderr, "scan failed\n"); return 2; }
  int nm = 0, hits = 0;
  const MlMap* maps = ml_maps(&c, buf, &nm);
  /* the exception set = every gfx id whose Ruby role differs from the Emerald role (derived from the tables, not typed) */
  for (int mi = 0; mi < nm; mi++) {
    RomMapHeader h; RomMapEvents ev;
    if (!rom_map_header(&c, maps[mi].group, maps[mi].num, &h) || !h.events || !rom_map_events(&c, h.events, &ev)) continue;
    for (int i = 0; i < ev.object_count; i++) {
      RomObjectEvent o;
      if (!rom_object_event(&c, &ev, i, &o)) continue;
      const char* rr = or_role(OG_T_RUBY, o.graphics_id);
      const char* er = or_role(OG_T_EMERALD, o.graphics_id);
      if (strcmp(rr ? rr : "", er ? er : "") == 0) continue;
      printf("%d %d %d %d %d %d 0x%04x sec%d %s | %s\n", maps[mi].group, maps[mi].num, i, o.graphics_id, o.x, o.y,
             o.flag_id, h.mapsec, rr ? rr : "-", er ? er : "-");
      hits++;
    }
  }
  printf("maps %d exception objects %d\n", nm, hits);
  fclose(f);
  return 0;
}

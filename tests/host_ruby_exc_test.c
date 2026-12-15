/* Host test for B535 A4: the Ruby / Sapphire sprite exceptions of source/obj_role.c (k_ruby_exc), checked by SCANNING the
 * real ROM's object tables, not from a typed list. Every object of every map whose Ruby role differs from its Emerald role
 * must use one of the sprite ids the exception table is documented to cover (41, 70-75, 95, 96, 98); the scan must find
 * exactly 16 of them on Ruby and Sapphire, among them Route 101's Poochyena (0.16 obj 3) and Route 114's always-shown
 * Poochyena (0.29 obj 12, flag 0). A missing ROM SKIPs.
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_ruby_exc_test.c source/rom_script.c source/rom_map.c \
 *      source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/data_tables.c source/gen3_flags.c \
 *      source/gen3_items.c source/obj_role.c source/obj_group.c -o /tmp/hrxt && /tmp/hrxt <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "rom_map.h"
#include "rom_script.h"
#include "rom_trainer.h"
#include "rom_maplist.h"
#include "obj_role.h"
#include "obj_group.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}

static bool in_documented_set(unsigned g) { return g == 41 || (g >= 70 && g <= 75) || g == 95 || g == 96 || g == 98; }

static void scan_one(const char* path, int* tested) {
  FILE* f = fopen(path, "rb");
  if (!f) return;
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz) || (c.kind != ROM_RUBY && c.kind != ROM_SAPPHIRE)) { fclose(f); return; }
  (*tested)++;
  static uint8_t buf[ML_BORROW_BYTES] __attribute__((aligned(4)));
  MlStats st;
  CHECK(ml_scan_stats(&c, buf, sizeof buf, &st, 0, 0) >= 0, "%s: scan", path);
  int nm = 0, hits = 0, r114 = 0, r101 = 0, outside = 0;
  const MlMap* maps = ml_maps(&c, buf, &nm);
  for (int mi = 0; mi < nm; mi++) {
    RomMapHeader h; RomMapEvents ev;
    if (!rom_map_header(&c, maps[mi].group, maps[mi].num, &h) || !h.events || !rom_map_events(&c, h.events, &ev)) continue;
    for (int i = 0; i < ev.object_count; i++) {
      RomObjectEvent o;
      if (!rom_object_event(&c, &ev, i, &o)) continue;
      const char* rr = or_role(OG_T_RUBY, o.graphics_id);
      const char* er = or_role(OG_T_EMERALD, o.graphics_id);
      if (strcmp(rr ? rr : "", er ? er : "") == 0) continue;
      hits++;
      if (!in_documented_set(o.graphics_id)) outside++;
      if (maps[mi].group == 0 && maps[mi].num == 29 && i == 12 && o.graphics_id == 98 && o.flag_id == 0 && rr && !strcmp(rr, "Poochyena")) r114 = 1;
      if (maps[mi].group == 0 && maps[mi].num == 16 && i == 3 && o.graphics_id == 98 && rr && !strcmp(rr, "Poochyena")) r101 = 1;
    }
  }
  CHECK(nm == 394, "%s: %d maps (want 394)", path, nm);
  CHECK(hits == 16, "%s: %d exception objects (want 16)", path, hits);
  CHECK(outside == 0, "%s: %d exception objects outside the documented id set", path, outside);
  CHECK(r114, "%s: Route 114 Poochyena (0.29 obj 12, always shown) not found", path);
  CHECK(r101, "%s: Route 101 Poochyena (0.16 obj 3) not found", path);
  fclose(f);
}

int main(int argc, char** argv) {
  int tested = 0;
  for (int i = 1; i < argc; i++) scan_one(argv[i], &tested);
  if (!tested) { printf("SKIP (no Ruby / Sapphire ROM supplied/found)\n"); return 0; }
  printf("host_ruby_exc: %d checks, %d failed\n", g_ran, g_fail);
  if (!g_fail) printf("OK: host_ruby_exc_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

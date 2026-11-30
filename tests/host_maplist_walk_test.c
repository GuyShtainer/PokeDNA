/* Host test for P450-S2: script walkers (trainer refs, flag writes, find_dialog_w,
 * decode_line), the trainer table shape check and the trainer / class names, run against
 * the user's REAL retail ROMs (MAP-LISTS-DESIGN 2.3-2.5). A missing ROM SKIPs.
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_maplist_walk_test.c source/rom_script.c \
 *      source/rom_map.c source/rom_trainer.c -o /tmp/hmlw && /tmp/hmlw <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "rom_map.h"
#include "rom_script.h"
#include "rom_trainer.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}

/* In-memory ROM for the negative shape-check pins. */
typedef struct { uint8_t* d; uint32_t n; } Mem;
static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const Mem* m = (const Mem*)ctx;
  if (off > m->n || len > m->n - off) return false;
  memcpy(dst, m->d + off, len);
  return true;
}

/* Refs of object `i` of map (g,n). Returns the ref count, -1 on a read failure. */
static int obj_refs(const RomCtx* c, RomScriptWin* w, int g, int n, int i, RomTrainerRef* r, int max, RomObjectEvent* oe) {
  RomMapHeader h; RomMapEvents ev;
  if (!rom_map_header(c, g, n, &h) || !rom_map_events(c, h.events, &ev)) return -1;
  if (!rom_object_event(c, &ev, i, oe)) return -1;
  return rom_script_trainer_refs(c, w, oe->script, r, max);
}

static bool has_ref(const RomTrainerRef* r, int n, int id, int type, int on_entry) {
  for (int i = 0; i < n; i++)
    if (r[i].id == id && r[i].type == type && r[i].on_entry == on_entry) return true;
  return false;
}

/* First object anywhere that reports trainer `id`; fills its refs. */
static bool find_trainer_obj(const RomCtx* c, RomScriptWin* w, int id, RomTrainerRef* r, int* nr) {
  for (int g = 0; g < c->group_count; g++)
    for (int n = 0, nm = rom_maps_in_group(c, g); n < nm; n++) {
      RomMapHeader h; RomMapEvents ev;
      if (!rom_map_header(c, g, n, &h) || !rom_map_events(c, h.events, &ev)) continue;
      for (int i = 0; i < ev.object_count; i++) {
        RomObjectEvent oe;
        int k = obj_refs(c, w, g, n, i, r, 16, &oe);
        for (int j = 0; j < k; j++) if (r[j].id == id) { *nr = k; return true; }
      }
    }
  return false;
}

/* Pin 6: every kind-0 object; find_dialog_w == find_dialog, decode_line == first line. */
static void pin6(const RomCtx* c, RomScriptWin* w) {
  int objs = 0, dlg = 0, lines = 0, bad = 0;
  for (int g = 0; g < c->group_count; g++)
    for (int n = 0, nm = rom_maps_in_group(c, g); n < nm; n++) {
      RomMapHeader h; RomMapEvents ev;
      if (!rom_map_header(c, g, n, &h) || !rom_map_events(c, h.events, &ev)) continue;
      for (int i = 0; i < ev.object_count; i++) {
        RomObjectEvent oe;
        if (!rom_object_event(c, &ev, i, &oe) || oe.kind != 0) continue;
        objs++;
        RomDialogRef a = {0}, b = {0};
        bool fa = rom_script_find_dialog(c, oe.script, &a);
        bool fb = rom_script_find_dialog_w(c, w, oe.script, &b);
        if (fa != fb || (fa && (a.text_addr != b.text_addr || a.certainty != b.certainty || a.via != b.via))) bad++;
        if (!fa) continue;
        dlg++;
        static char full[2048], line[2048];
        if (rom_text_decode(c, a.text_addr, full, sizeof full, 0) < 0) continue;
        char* nl = strchr(full, '\n'); if (nl) *nl = 0;
        int ln = rom_text_decode_line(c, w, a.text_addr, line, sizeof line);
        lines++;
        if (ln < 0 || strcmp(line, full) != 0 || ln != (int)strlen(full)) bad++;
      }
    }
  printf("  pin6: %d kind-0 objects, %d with dialog, %d decode_line compared, %d mismatches\n", objs, dlg, lines, bad);
  CHECK(bad == 0, "pin6: find_dialog_w/decode_line mismatches = %d", bad);
  CHECK(objs > 100 && dlg > 100 && lines > 100, "pin6 is not vacuous (%d/%d/%d)", objs, dlg, lines);
}

/* Pin 9: a map script entry (MapScripts type 1/2/5/6/7; measured: Emerald map 25,60 type 5,
 * the Union Room's resume script) writes the 8 Union Room flags 0x2BF..0x2C6 on its
 * straight-line entry path. */
static void pin9(const RomCtx* c, RomScriptWin* w) {
  bool seen[8] = {0}; int where_g = -1, where_n = -1;
  for (int g = 0; g < c->group_count; g++)
    for (int n = 0, nm = rom_maps_in_group(c, g); n < nm; n++) {
      RomMapHeader h;
      if (!rom_map_header(c, g, n, &h) || !h.scripts || !rom_ptr_ok(c, h.scripts)) continue;
      for (int e = 0; e < 8; e++) {
        uint8_t b[5];
        if (!rom_read_at(c, h.scripts + (uint32_t)e * 5u, b, 5) || b[0] == 0) break;
        if (b[0] == 3 || b[0] == 4) continue;   /* frame / warp-into tables are not scripts */
        uint32_t sp = (uint32_t)b[1] | ((uint32_t)b[2] << 8) | ((uint32_t)b[3] << 16) | ((uint32_t)b[4] << 24);
        uint16_t fl[128];
        int k = rom_script_flag_writes(c, w, sp, fl, 128);
        for (int j = 0; j < k; j++) if (fl[j] >= 0x2BF && fl[j] <= 0x2C6) { seen[fl[j] - 0x2BF] = true; where_g = g; where_n = n; }
      }
    }
  int cnt = 0; for (int i = 0; i < 8; i++) cnt += seen[i];
  printf("  pin9: Union Room flags found %d/8 (last map %d,%d)\n", cnt, where_g, where_n);
  CHECK(cnt == 8, "pin9: flag_writes finds 0x2BF..0x2C6 (%d/8)", cnt);
}

static void names(const RomCtx* c, RomScriptWin* w, int id, const char* cls_s, const char* name_s) {
  uint8_t cls = 0; char nm[ROM_TRAINER_NAME] = "", cn[ROM_TRAINER_CLASS] = "";
  bool ok = rom_trainer_read(c, w, id, &cls, nm) && rom_trainer_class_name(c, w, cls, cn);
  printf("  trainer %d -> class %u \"%s\" name \"%s\"\n", id, cls, ok ? cn : "?", ok ? nm : "?");
  CHECK(ok, "trainer %d reads", id);
  if (ok && cls_s) CHECK(strcmp(cn, cls_s) == 0, "trainer %d class is %s, got %s", id, cls_s, cn);
  if (ok) CHECK(strcmp(nm, name_s) == 0, "trainer %d name is %s, got %s", id, name_s, nm);
}

static void pin7_negative(const RomCtx* c, FILE* f, uint32_t sz) {
  Mem m = { (uint8_t*)malloc(sz), sz };
  if (!m.d) { CHECK(0, "alloc"); return; }
  fseek(f, 0, SEEK_SET);
  if (fread(m.d, 1, sz, f) != sz) { CHECK(0, "read rom"); free(m.d); return; }
  RomCtx cm = *c; cm.read = mem_read; cm.ctx = &m;
  CHECK(rom_trainer_table_ok(&cm), "in-memory copy passes before mutation");
  uint32_t tab = rom_trainers_addr(c) - ROM_BASE;
  uint8_t save[40]; memcpy(save, m.d + tab, 40);
  m.d[tab + 0x20] = 1;                                   /* record 0 party size 1 */
  CHECK(!rom_trainer_table_ok(&cm), "party size 1 in record 0 fails");
  memcpy(m.d + tab, save, 40);
  m.d[tab + 0x24] = 0x10;                                /* record 0 party ptr nonzero */
  CHECK(!rom_trainer_table_ok(&cm), "party ptr in record 0 fails");
  memcpy(m.d + tab, save, 40);
  memset(m.d + tab, 0, (size_t)rom_trainer_count(c) * ROM_TRAINER_REC);
  CHECK(!rom_trainer_table_ok(&cm), "zeroed table fails");
  free(m.d);
}

static void test_rom(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return;
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz)) { printf("(not a retail pinned ROM: %s)\n", path); fclose(f); return; }
  printf("\n%s: %s rev %u\n", path, rom_kind_name(c.kind), c.version);
  static RomScriptWin w;                                /* BSS, zero-initialised */
  memset(&w, 0, sizeof w);
  RomTrainerRef r[16]; int nr = 0; RomObjectEvent oe;

  CHECK(rom_trainer_table_ok(&c), "pin7: table_ok on %s", rom_kind_name(c.kind));
  pin7_negative(&c, f, sz);
  pin6(&c, &w);

  if (c.kind == ROM_FIRERED) {
    nr = obj_refs(&c, &w, 6, 2, 0, r, 16, &oe);
    CHECK(nr == 1 && has_ref(r, nr, 414, 1, 1), "pin1: FireRed (6,2) obj0 -> {414,1,1}, got n=%d", nr);
    names(&c, &w, 414, "LEADER", "BROCK");
  }
  if (c.kind == ROM_EMERALD) {
    CHECK(find_trainer_obj(&c, &w, 265, r, &nr) && has_ref(r, nr, 265, 1, 1), "pin2: Roxanne {265,1,1}");
    nr = obj_refs(&c, &w, 0, 17, 2, r, 16, &oe);
    printf("  pin3: (0,17) obj2 at (%d,%d), %d refs\n", oe.x, oe.y, nr);
    CHECK(oe.x == 25 && oe.y == 15, "pin3: obj2 is Rick at (25,15)");
    CHECK(nr == 1 && has_ref(r, nr, 615, 0, 1), "pin3: Rick {615,0,1}");
    CHECK(find_trainer_obj(&c, &w, 318, r, &nr) && has_ref(r, nr, 318, 2, 1), "pin4: Calvin {318,2,1}");
    CHECK(find_trainer_obj(&c, &w, 261, r, &nr), "pin5: Sidney's object found");
    for (int i = 0; i < nr; i++) CHECK(!(r[i].id == 261 && r[i].on_entry), "pin5: 261 has no on_entry ref");
    names(&c, &w, 265, "LEADER", "ROXANNE");
    names(&c, &w, 615, 0, "RICK");
    pin9(&c, &w);
  }
  CHECK(rom_trainer_count(&c) > 600 && rom_trainer_class_count(&c) >= 58, "per-game counts present");
  fclose(f);
}

int main(int argc, char** argv) {
  int tested = 0;
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) continue;
    fclose(f); tested++;
    test_rom(argv[i]);
  }
  if (!tested) { printf("SKIP (no ROM supplied/found)\n"); return 0; }
  printf("\n%d checks, %d failed\n", g_ran, g_fail);
  if (!g_fail) printf("OK: host_maplist_walk_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

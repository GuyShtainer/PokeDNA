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


/* ---------------------------------------------------------------- synthetic after-battle scripts
 * Hand-made byte scripts in a 4 KiB in-memory "ROM" (no retail data), one per classification rule, so a
 * mutated walker goes RED even where no retail trainer exercises the rule (P450-S2S3-REVIEW MAJOR-1, MINOR-4).
 * Layout: trainerbattle type 0 (14 bytes) at 0x100, the after-battle script right behind it at 0x10E. */
#define SYN_SIZE 0x1000u
#define SYN_TB   0x100u
#define SYN_OWN  0x507u                                  /* trainer id 7 */
typedef struct { uint8_t m[SYN_SIZE]; uint32_t n; } Syn;

static void syn_reset(Syn* s) {
  memset(s->m, 0, sizeof s->m);
  s->m[SYN_TB] = 0x5C; s->m[SYN_TB + 2] = 7;             /* trainerbattle type 0, id 7 */
  s->n = SYN_TB + 14;
}
static void put_b(Syn* s, uint32_t off, const uint8_t* b, uint32_t n) { memcpy(s->m + off, b, n); }
static void emit(Syn* s, const uint8_t* b, uint32_t n) { put_b(s, s->n, b, n); s->n += n; }
#define PL(off) (uint8_t)((off) & 0xFF), (uint8_t)((off) >> 8), 0x00, 0x08
#define EMIT(s, ...) do { const uint8_t b_[] = { __VA_ARGS__ }; emit((s), b_, sizeof b_); } while (0)
#define PUT(s, off, ...) do { const uint8_t b_[] = { __VA_ARGS__ }; put_b((s), (off), b_, sizeof b_); } while (0)

static uint8_t syn_after(const Syn* s, bool through, uint8_t* end) {
  Mem mm = { (uint8_t*)s->m, SYN_SIZE };
  RomCtx c; memset(&c, 0, sizeof c);
  c.read = mem_read; c.ctx = &mm; c.size = SYN_SIZE;
  static RomScriptWin w; memset(&w, 0, sizeof w);
  return rom_script_trainer_after(&c, &w, ROM_BASE + SYN_TB, SYN_OWN, through, end);
}

static void synthetic(void) {
  static Syn s; uint8_t end = 9, m;
  /* checkflag; call_if -> sub (setflag 0x300; return); end: the TAKEN branch is walked (MAJOR-1) */
  syn_reset(&s);
  EMIT(&s, 0x2B, 0x00, 0x03, 0x07, 0x00, PL(0x200), 0x02);
  PUT(&s, 0x200, 0x29, 0x00, 0x03, 0x03);
  m = syn_after(&s, true, &end);
  CHECK(m == ROM_STORY_FLAG && end == ROM_STORY_END_TERM, "syn: call_if sub's setflag counts as story, got m=%u end=%u", m, end);
  m = syn_after(&s, false, &end);
  CHECK(m == 0 && end == ROM_STORY_END_COND, "syn: through=false stops at the call_if, got m=%u end=%u", m, end);
  /* same sub, but nothing calls it */
  syn_reset(&s);
  EMIT(&s, 0x2B, 0x00, 0x03, 0x02);
  PUT(&s, 0x200, 0x29, 0x00, 0x03, 0x03);
  CHECK(syn_after(&s, true, 0) == 0, "syn: an unreferenced sub is plain");
  /* goto_if (0x06) too, and a taken target that is itself a story setvar */
  syn_reset(&s);
  EMIT(&s, 0x06, 0x01, PL(0x300), 0x02);
  PUT(&s, 0x300, 0x16, 0x00, 0x40, 0x01, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_VAR, "syn: goto_if target walked");
  /* 8 call_ifs: the 8th target is still walked (alt cap 8) */
  syn_reset(&s);
  for (int i = 0; i < 8; i++) { uint32_t t = 0x400u + 0x10u * (uint32_t)i; EMIT(&s, 0x07, 0x00, PL(t)); PUT(&s, t, 0x03); }
  EMIT(&s, 0x02);
  PUT(&s, 0x400 + 0x70, 0x29, 0x00, 0x03, 0x03);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_FLAG, "syn: 8th call_if target walked");
  /* callstd 1 is the giveitem macro, callstd 2 is a msgbox */
  syn_reset(&s); EMIT(&s, 0x09, 0x01, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_GIVE, "syn: callstd 1 is a give");
  syn_reset(&s); EMIT(&s, 0x09, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_GIVE, "syn: callstd 0 is a give");
  syn_reset(&s); EMIT(&s, 0x09, 0x02, 0x02);
  CHECK(syn_after(&s, true, 0) == 0, "syn: callstd 2 is plain");
  /* the trainer's own flag is not story; another persistent flag is; temp flags 0x00-0x1F are not */
  syn_reset(&s); EMIT(&s, 0x29, 0x07, 0x05, 0x02);
  CHECK(syn_after(&s, true, 0) == 0, "syn: setflag own (0x507) is plain");
  syn_reset(&s); EMIT(&s, 0x29, 0x08, 0x05, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_FLAG, "syn: setflag 0x508 is story");
  syn_reset(&s); EMIT(&s, 0x29, 0x1F, 0x00, 0x2A, 0x01, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == 0, "syn: temp flags 0x1F / 0x01 are plain");
  syn_reset(&s); EMIT(&s, 0x29, 0x20, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_FLAG, "syn: flag 0x20 is the first persistent flag");
  /* setvar bounds: 0x8000-0x80FF are scratch vars */
  syn_reset(&s); EMIT(&s, 0x16, 0x00, 0x81, 0x01, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_VAR, "syn: setvar 0x8100 is story");
  syn_reset(&s); EMIT(&s, 0x16, 0xFF, 0x80, 0x01, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == 0, "syn: setvar 0x80FF is plain");
  syn_reset(&s); EMIT(&s, 0x16, 0x00, 0x80, 0x01, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == 0, "syn: setvar 0x8000 is plain");
  syn_reset(&s); EMIT(&s, 0x16, 0xFF, 0x7F, 0x01, 0x00, 0x02);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_VAR, "syn: setvar 0x7FFF is story");
  /* a 4-deep call chain is followed (MAX_DEPTH 4), the 5th level is not */
  syn_reset(&s);
  EMIT(&s, 0x04, PL(0x200), 0x02);
  PUT(&s, 0x200, 0x04, PL(0x210), 0x03);
  PUT(&s, 0x210, 0x04, PL(0x220), 0x03);
  PUT(&s, 0x220, 0x04, PL(0x230), 0x03);
  PUT(&s, 0x230, 0x29, 0x00, 0x03, 0x03);
  CHECK(syn_after(&s, true, 0) == ROM_STORY_FLAG, "syn: 4-deep call chain reaches the flag");
  PUT(&s, 0x230, 0x04, PL(0x240), 0x03);
  PUT(&s, 0x240, 0x29, 0x00, 0x03, 0x03);
  CHECK(syn_after(&s, true, 0) == 0, "syn: a 5-deep call chain is cut off");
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
  { /* a class-name entry with no 0xFF terminator fails (every other entry is untouched) */
    uint32_t back = c->kind == ROM_EMERALD ? 0x35Cu : (c->kind == ROM_RUBY || c->kind == ROM_SAPPHIRE) ? 0x2F4u : 0x570u;
    uint32_t ce = tab - back + 13u * 5u;
    uint8_t cs[13]; memcpy(cs, m.d + ce, 13);
    memset(m.d + ce, 0x01, 13);
    CHECK(!rom_trainer_table_ok(&cm), "an unterminated class name fails");
    memcpy(m.d + ce, cs, 13);
    CHECK(rom_trainer_table_ok(&cm), "restored class table passes");
  }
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
  synthetic();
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

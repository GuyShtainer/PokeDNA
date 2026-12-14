/* B509-L4 pins: Gen-3 one-time gift re-give (rom_gift.c): the pure walk and class on synthetic scripts laid over a real ROM's
 * address space, and the ONCE / MON / NO_GIFT rows of "this map" on the user's own ROMs (a missing ROM SKIPs those).
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gift_test.c source/rom_script.c source/rom_map.c source/rom_trainer.c \
 *      source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/ml_tabs.c source/data_tables.c source/gen3_flags.c \
 *      source/gen3_items.c -o /tmp/hgift && /tmp/hgift <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "rom_maplist.h"
#include "rom_gift.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

#define OVL_OFF 0xF00000u                 /* the synthetic scripts live here (file offset), 0x08F00000 as an address */
#define OVL_ADDR (ROM_BASE + OVL_OFF)
typedef struct { FILE* f; uint8_t ovl[512]; } Src;
static bool src_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Src* s = (Src*)ctx;
  if (off >= OVL_OFF && off + len <= OVL_OFF + sizeof s->ovl) { memcpy(dst, s->ovl + (off - OVL_OFF), len); return true; }
  if (fseek(s->f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, s->f) == len;
}

/* script builders (little-endian) */
static int w_chk(uint8_t* p, unsigned f) { p[0] = 0x2B; p[1] = (uint8_t)f; p[2] = (uint8_t)(f >> 8); return 3; }
static int w_set(uint8_t* p, unsigned f) { p[0] = 0x29; p[1] = (uint8_t)f; p[2] = (uint8_t)(f >> 8); return 3; }
static int w_add(uint8_t* p, unsigned it) { p[0] = 0x44; p[1] = (uint8_t)it; p[2] = (uint8_t)(it >> 8); p[3] = 1; p[4] = 0; return 5; }
static int w_mon(uint8_t* p, unsigned sp) { memset(p, 0, 15); p[0] = 0x79; p[1] = (uint8_t)sp; p[2] = (uint8_t)(sp >> 8); p[3] = 5; return 15; }
static int w_var(uint8_t* p, unsigned v, unsigned x) { p[0] = 0x16; p[1] = (uint8_t)v; p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)x; p[4] = (uint8_t)(x >> 8); return 5; }
static int w_end(uint8_t* p) { p[0] = 0x02; return 1; }
static int w_gif(uint8_t* p, uint32_t to) { p[0] = 0x06; p[1] = 1; memcpy(p + 2, &to, 4); return 6; }

static int cls(const RomCtx* c, RomScriptWin* w, uint16_t hide, uint16_t flag, uint8_t* why) { memset(w, 0, sizeof *w); /* the window caches bytes: a new script needs a cold one */ return rom_gift_class(c, w, OVL_ADDR, hide, flag, why); }

static void test_pure(const RomCtx* c, Src* s) {
  RomScriptWin w; memset(&w, 0, sizeof w);
  uint8_t* p; int n; uint8_t why;
  RomGift g[ROM_GIFT_MAX];
  /* basic: checkflag F, additem (a plain item), setflag F -> ONCE */
  memset(s->ovl, 0, sizeof s->ovl); p = s->ovl; n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 20); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK((memset(&w, 0, sizeof w), rom_gift_find(c, &w, OVL_ADDR, g, 4)) == 1 && g[0].flag == 0xD0 && g[0].item == 20 && g[0].kind == RG_GIVE_ITEM && g[0].taint == 0, "basic find");
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_GIFT_ONCE && why == 0, "basic -> ONCE");
  CHECK(cls(c, &w, 0, 0xD1, &why) == ML_SW_NO_GIFT && why == RG_W_NONE, "another flag has no gift here -> NO_GIFT");
  CHECK(cls(c, &w, 0xD0, 0xD0, &why) == ML_SW_NO_GIFT, "the giver's own hide flag is never the lock");
  /* the flag must be a permanent one: a temp flag (< 0x20) and a daily flag are no lock */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0x10); n += w_add(p + n, 20); n += w_set(p + n, 0x10); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0x10, 0) == ML_SW_NO_GIFT && !rom_gift_flag_ok(c->kind, 0x10, 0), "temp flag is no lock");
  CHECK(!rom_gift_flag_ok(ROM_EMERALD, 0x920, 0) && rom_gift_flag_ok(ROM_EMERALD, 0x40, 0) && !rom_gift_flag_ok(ROM_EMERALD, 0x40, 0x40)
        && !rom_gift_flag_ok(ROM_EMERALD, ML_MASK_BITS, 0) && ml_is_daily(ROM_EMERALD, 0x920), "flag_ok: daily / hide / out of mask refused");
  /* key item and HM refuse */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 268); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && why == RG_W_KEY, "key item -> NO_GIFT (key)");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 339); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && why == RG_W_HM, "HM -> NO_GIFT (hm)");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 289); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_GIFT_ONCE, "a TM is a plain item -> ONCE");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 0); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && why == RG_W_ITEM, "item 0 -> NO_GIFT (unresolved)");
  /* givemon -> MON; a species from a var is unresolved */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_mon(p + n, 385); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_GIFT_MON, "givemon -> MON");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_mon(p + n, 0x4001); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && why == RG_W_ITEM, "species from a var -> NO_GIFT");
  /* taint: a story var, another permanent flag, and a second give refuse; temp var / temp flag / VAR_0x8000 / daily flag do not */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 20); n += w_set(p + n, 0xD0); n += w_var(p + n, 0x4050, 2); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && (why & RG_T_VAR), "a story var write -> NO_GIFT");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 20); n += w_set(p + n, 0xD0); n += w_set(p + n, 0x300); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && (why & RG_T_FLAG), "another permanent flag write -> NO_GIFT");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 20); n += w_add(p + n, 21); n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && (why & RG_T_MULTI), "two gives on one path -> NO_GIFT");
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_var(p + n, 0x4001, 1); n += w_var(p + n, 0x8000, 20); n += w_set(p + n, 5);
  n += w_chk(p + n, 0xD0); n += w_add(p + n, 20); n += w_set(p + n, 0xD0); n += w_set(p + n, 0x920); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_GIFT_ONCE && why == 0, "temp var / temp flag / VAR_0x8000 / daily flag writes are no taint");
  /* set before the give: not a one-time gift */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_set(p + n, 0xD0); n += w_add(p + n, 20); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_NO_GIFT && why == RG_W_NONE, "setflag before the give is no gift");
  /* a goto_if alternative path: the give lives on the taken branch */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_gif(p + n, OVL_ADDR + 0x40); n += w_end(p + n);
  { uint8_t* q = s->ovl + 0x40; int m = 0; m += w_add(q + m, 20); m += w_set(q + m, 0xD0); m += w_end(q + m); }
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_GIFT_ONCE, "a give on a goto_if target is found");
  /* the story walker's callstd 0: the giveitem macro takes the item from VAR_0x8000 */
  memset(s->ovl, 0, sizeof s->ovl); n = 0;
  n += w_chk(p + n, 0xD0); n += w_var(p + n, 0x8000, 20); p[n] = 0x09; p[n + 1] = 0; n += 2; n += w_set(p + n, 0xD0); n += w_end(p + n);
  CHECK(cls(c, &w, 0, 0xD0, &why) == ML_SW_GIFT_ONCE, "callstd 0 (giveitem) with VAR_0x8000 = 20 -> ONCE");
}

/* S6a: the trainer walker's dedupe of already-walked entries (the old seen[]). A looping alt must be walked once: if it were walked
 * at every queue hit its own goto_ifs would fill the 16-slot alt queue, and the trainer behind B's alt C would be lost.
 * S: goto_if A. A: 8 x goto_if A, goto_if B. B: goto_if S (the script itself), goto_if C. C: trainerbattle id 0x1234. */
static void test_trainer_alts(const RomCtx* c, Src* s) {
  RomScriptWin w; RomTrainerRef refs[4];
  uint8_t* p = s->ovl; int n;
  memset(s->ovl, 0, sizeof s->ovl);
  w_gif(p, OVL_ADDR + 0x40); p[6] = 0x02;
  n = 0x40; for (int i = 0; i < 8; i++) n += w_gif(p + n, OVL_ADDR + 0x40); n += w_gif(p + n, OVL_ADDR + 0x90); p[n] = 0x02;
  n = 0x90; n += w_gif(p + n, OVL_ADDR); n += w_gif(p + n, OVL_ADDR + 0xB0); p[n] = 0x02;
  n = 0xB0; p[n] = 0x5C; p[n + 1] = 0; p[n + 2] = 0x34; p[n + 3] = 0x12; p[n + 14] = 0x02;
  memset(&w, 0, sizeof w);
  int k = rom_script_trainer_refs(c, &w, OVL_ADDR, refs, 4);
  CHECK(k == 1 && refs[0].id == 0x1234 && refs[0].on_entry == 0 && refs[0].pc == OVL_ADDR + 0xB0,
        "trainer_refs: a looping alt is walked once, the trainer behind its later alt is found (k %d)", k);
}

/* as-built review: an alt that jumps back to the script start is not walked again (else its alts refill the queue). */
static void test_trainer_selfloop(const RomCtx* c, Src* s) {
  RomScriptWin w; RomTrainerRef refs[4];
  uint8_t* p = s->ovl; int n = 0;
  memset(s->ovl, 0, sizeof s->ovl);
  for (int i = 0; i < 6; i++) n += w_gif(p + n, OVL_ADDR + 0x100); n += w_gif(p + n, OVL_ADDR + 0x60); p[n] = 0x02;
  p[0x100] = 0x02;
  n = 0x60; n += w_gif(p + n, OVL_ADDR); n += w_gif(p + n, OVL_ADDR + 0x80); p[n] = 0x02;
  n = 0x80; n += w_gif(p + n, OVL_ADDR + 0xA0); p[n] = 0x02;
  n = 0xA0; p[n] = 0x5C; p[n + 1] = 0; p[n + 2] = 0x78; p[n + 3] = 0x56; p[n + 14] = 0x02;
  memset(&w, 0, sizeof w);
  int k = rom_script_trainer_refs(c, &w, OVL_ADDR, refs, 4);
  CHECK(k == 1 && refs[0].id == 0x5678, "trainer_refs: an alt back to the script start is not re-walked (k %d)", k);
}

static int map_index(const MlMap* m, int nm, int g, int n) {
  for (int i = 0; i < nm; i++) if (m[i].group == g && m[i].num == n) return i;
  return -1;
}
static const MlRow* find_row(const MlRow* er, int k, int idx, int flag) {
  for (int j = 0; j < k; j++) if (er[j].idx == idx && (flag < 0 || er[j].flag == flag)) return &er[j];
  return 0;
}


/* FNV-1a digest of every trainer-list row of the scan and, per object, the whole rom_script_trainer_refs result (the extras
 * rows drop an object exactly when this result is non-empty). Pinned per ROM: the walker's dedupe must not move it. */
static uint32_t fnv(uint32_t h, uint32_t v, int nbytes) {
  for (int i = 0; i < nbytes; i++) { h ^= (v >> (8 * i)) & 0xFFu; h *= 16777619u; }
  return h;
}
static void trainer_digest(const RomCtx* c, RomScriptWin* w, const MlRow* rows, int nrows, const MlMap* m, int nmap,
                           uint32_t* dig, int* nt, int* nobj) {
  uint32_t h = 2166136261u; int t = 0, o = 0;
  for (int i = 0; i < nrows; i++) {
    const MlRow* r = &rows[i];
    if (ML_ROW_LIST(r) != ML_LIST_TRAINERS) continue;
    h = fnv(h, r->map, 2); h = fnv(h, r->flag, 2); h = fnv(h, r->id, 2); h = fnv(h, r->idx, 1); h = fnv(h, r->pack, 1); h = fnv(h, r->shared, 1);
    t++;
  }
  for (int mi = 0; mi < nmap; mi++) {
    RomMapHeader hd; RomMapEvents ev; RomObjectEvent ob;
    if (!rom_map_header(c, m[mi].group, m[mi].num, &hd) || !rom_map_events(c, hd.events, &ev)) continue;
    for (int i = 0; i < ev.object_count; i++) {
      RomTrainerRef refs[16];
      if (!rom_object_event(c, &ev, i, &ob) || !ob.script) continue;
      int n = rom_script_trainer_refs(c, w, ob.script, refs, 16);
      if (n <= 0) continue;
      o++; h = fnv(h, (uint32_t)mi, 2); h = fnv(h, (uint32_t)i, 1); h = fnv(h, (uint32_t)n, 1);
      for (int k = 0; k < n; k++) { h = fnv(h, refs[k].id, 2); h = fnv(h, refs[k].type, 1); h = fnv(h, refs[k].on_entry, 1); h = fnv(h, refs[k].pc, 4); }
    }
  }
  *dig = h; *nt = t; *nobj = o;
}

typedef struct { int g, n, idx, flag, want, why; const char* what; } Pin;
static void test_rom(const RomCtx* c, Src* s, int which, uint8_t* buf, uint8_t* b2) {
  static const char* nms[5] = { "Emerald", "Ruby", "Sapphire", "FireRed", "LeafGreen" };
  const char* nm = nms[which];
  int nrows = 0, nmap = 0;
  printf("%s\n", nm);
  CHECK(ml_scan(c, buf, ML_BORROW_BYTES, 0, 0) > 0, "%s scan", nm);
  const MlMap* m = ml_maps(c, buf, &nmap);
  (void)ml_rows(c, buf, &nrows);
  memcpy(b2, buf, 20000);
  RomScriptWin w; memset(&w, 0, sizeof w);
  { /* baseline 9ba508ce: digest, trainer-list rows, objects with trainer refs (measured before rom_script_trainer_refs lost seen[]) */
    static const struct { uint32_t dg; int nt, no; } d_exp[5] = {
      { 0x333D4DE5u, 516, 593 }, { 0x5E1D755Au, 360, 386 }, { 0x993EA3A7u, 360, 386 }, { 0x9C605B87u, 439, 450 }, { 0x9A98CADEu, 439, 450 } };
    uint32_t dg; int nt, no; trainer_digest(c, &w, ml_rows(c, buf, &nrows), nrows, m, nmap, &dg, &nt, &no);
    CHECK(dg == d_exp[which].dg && nt == d_exp[which].nt && no == d_exp[which].no,
          "%s trainer digest 0x%08X rows %d objs %d (baseline 0x%08X %d %d)", nm, dg, nt, no, d_exp[which].dg, d_exp[which].nt, d_exp[which].no); }
  int cnt[ML_SW_NO_GIFT + 1] = {0}, plain = 0, key = 0, hm = 0, mon = 0, none = 0, bad = 0;
  for (int mi = 0; mi < nmap; mi++) {
    int more = -1, k = ml_map_extras(c, b2, mi, &more);
    const MlRow* er = ml_rows(c, b2, &nrows); er += nrows;
    for (int j = 0; j < k; j++) {
      if (ML_ROW_CLASS(&er[j]) != ML_C_GIFT || ml_is_daily(c->kind, er[j].flag)) continue;
      /* a ONCE row of the extras: classify it the way the panel does, and read its why */
      RomMapHeader h; RomMapEvents ev; RomObjectEvent o; uint8_t why = 0;
      if (!rom_map_header(c, m[mi].group, m[mi].num, &h) || !rom_map_events(c, h.events, &ev) || !rom_object_event(c, &ev, er[j].idx, &o)) { bad++; continue; }
      int kd = rom_gift_row_kind(c, &w, m[mi].group, m[mi].num, er[j].idx, er[j].flag);
      (void)rom_gift_class(c, &w, o.script, o.flag_id, er[j].flag, &why);
      CHECK(rom_gift_flag_ok(c->kind, er[j].flag, o.flag_id), "%s %d.%d idx %d: row flag 0x%X is not a legal lock", nm, m[mi].group, m[mi].num, er[j].idx, er[j].flag);
      cnt[kd]++;
      if (kd == ML_SW_GIFT_ONCE) plain++; else if (kd == ML_SW_GIFT_MON) mon++;
      else { none++; if (why & RG_W_KEY) key++; if (why & RG_W_HM) hm++; }
    }
  }
  CHECK(bad == 0, "%s: %d extras rows with an unreadable object", nm, bad);
  printf("  ONCE rows by kind: plain %d  key %d  hm %d  mon %d  no-gift(total) %d\n", plain, key, hm, mon, none);
  { static const int k_exp[5][5] = { /* plain, key, hm, mon, no-gift total: measured on the retail ROMs */
      {34,8,2,1,30}, {34,10,4,1,15}, {34,10,4,1,15}, {11,5,5,2,16}, {11,5,5,2,16} };
    CHECK(plain == k_exp[which][0] && key == k_exp[which][1] && hm == k_exp[which][2] && mon == k_exp[which][3] && none == k_exp[which][4],
          "%s ONCE rows: plain %d key %d hm %d mon %d none %d", nm, plain, key, hm, mon, none); }
  /* pins on the user's own ROMs: group, num, object idx, flag, wanted kind, wanted why bits */
  typedef struct { int e, g, n, idx, flag, want, why; const char* what; } Pin;
  static const Pin pins[] = {
    { 1, 0, 2, 7, 0xD1, ML_SW_GIFT_ONCE, 0, "0.2 idx7 F 0xD1: a plain item; the lock is the gift flag, not the hide flag 0x390" },
    { 1, 0, 2, 7, 0xD0, ML_SW_NO_GIFT, RG_W_KEY, "0.2 idx7 F 0xD0: a key item" },
    { 1, 17, 1, 1, 0x5E, ML_SW_NO_GIFT, RG_W_KEY, "17.1 idx1 F 0x5E: the Wailmer Pail giver (key item)" },
    { 1, 11, 11, 0, 0x89, ML_SW_NO_GIFT, RG_W_HM, "11.11 idx0 F 0x89: an HM" },
    { 3, 32, 1, 4, 0x97, ML_SW_GIFT_MON, 0, "32.1 idx4 F 0x97: Castform (a Pokemon gift)" },
    { 8, 1, 53, 1, 0x246, ML_SW_GIFT_MON, 0, "1.53 idx1 F 0x246: Lapras" },
    { 8, 16, 0, 1, 0x249, ML_SW_GIFT_MON, 0, "16.0 idx1 F 0x249: Magikarp" },
    { 8, 33, 0, 0, 0x2FB, ML_SW_NO_GIFT, RG_T_VAR, "33.0 idx0 F 0x2FB: a story var is written on the same path" },
    { 8, 14, 2, 5, 0x278, ML_SW_NO_GIFT, RG_W_ITEM, "14.2 idx5 F 0x278: a fossil whose species is read from a var" },
  };
  for (unsigned q = 0; q < sizeof pins / sizeof pins[0]; q++) {
    const Pin* pn = &pins[q];
    if (!(pn->e & (1 << which))) continue;
    int mi = map_index(m, nmap, pn->g, pn->n), more = 0;
    CHECK(mi >= 0, "%s %s: map missing", nm, pn->what);
    if (mi < 0) continue;
    int k = ml_map_extras(c, b2, mi, &more);
    const MlRow* er = ml_rows(c, b2, &nrows); er += nrows;
    const MlRow* r = find_row(er, k, pn->idx, pn->flag);
    CHECK(r && ML_ROW_CLASS(r) == ML_C_GIFT, "%s %s: no GIFT row in this map's extras", nm, pn->what);
    if (!r) continue;
    uint8_t why = 0; RomMapHeader h; RomMapEvents ev; RomObjectEvent o;
    int kd = rom_gift_row_kind(c, &w, pn->g, pn->n, pn->idx, pn->flag);
    if (rom_map_header(c, pn->g, pn->n, &h) && rom_map_events(c, h.events, &ev) && rom_object_event(c, &ev, pn->idx, &o)) (void)rom_gift_class(c, &w, o.script, o.flag_id, pn->flag, &why);
    CHECK(kd == pn->want && (pn->why == 0 ? why == 0 : (why & pn->why) == pn->why), "%s %s: kind %d (want %d) why 0x%X (want 0x%X)", nm, pn->what, kd, pn->want, why, pn->why);
  }
  if (which <= 1) {                                          /* Route 101: the starter bag is a script special, not a gift: no row at all */
    int mi = map_index(m, nmap, 0, 16), more = 0, gr = 0;
    int k = mi >= 0 ? ml_map_extras(c, b2, mi, &more) : -1;
    const MlRow* er = ml_rows(c, b2, &nrows); er += nrows;
    for (int j = 0; j < k; j++) if (ML_ROW_CLASS(&er[j]) == ML_C_GIFT) gr++;
    CHECK(k > 0 && gr == 0, "%s Route 101 (0.16): %d extras rows, %d GIFT rows (want some rows, 0 GIFT)", nm, k, gr);
  }
  (void)cnt; (void)s;
}

int main(int argc, char** argv) {
  static uint8_t buf[20000] __attribute__((aligned(4))), b2[20000] __attribute__((aligned(4)));
  int tested = 0, pure = 0;
  for (int i = 1; i < argc; i++) {
    Src* s = (Src*)calloc(1, sizeof *s);
    s->f = fopen(argv[i], "rb"); if (!s->f) { free(s); continue; }
    RomCtx c; fseek(s->f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(s->f); fseek(s->f, 0, SEEK_SET);
    bool ok = rom_open(&c, src_read, s, sz);
    int which = c.kind == ROM_EMERALD ? 0 : c.kind == ROM_RUBY ? 1 : c.kind == ROM_SAPPHIRE ? 2 : c.kind == ROM_FIRERED ? 3 : c.kind == ROM_LEAFGREEN ? 4 : -1;
    if (ok && which >= 0) {
      if (!pure) { test_pure(&c, s); test_trainer_alts(&c, s); test_trainer_selfloop(&c, s); pure = 1; }
      test_rom(&c, s, which, buf, b2); tested++;
    }
    fclose(s->f); free(s);
  }
  if (!tested) printf("SKIP (no ROM supplied/found) -- synthetic scripts need a ROM address space, nothing ran\n");
  printf("\n%d checks, %d failed\n", g_ran, g_fail);
  if (!g_fail) printf("OK: host_gift_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

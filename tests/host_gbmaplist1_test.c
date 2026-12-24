/* Host test for P472-M2-A step 4: the Gen-1 whole-game map lists (gb_maplist1) on the user's REAL Red and Yellow
 * dumps. A missing ROM SKIPs. The counts are pinned to an independent Python oracle that reads the same objects,
 * toggle table and trainer scripts through the pokered / pokeyellow symbol files (valid map = its header has a
 * `_h` label): items 104 / 108 (the item-0 objects, Daisy and the Town Map, are people), people 122 / 125 (53 / 49 of them a trainer's own hide flag), trainers 346 / 341
 * (342 / 337 located, 4 / 4 unknown after B548-A, was 332 / 327 and 14 / 14 after B533-A; the text_asm prologue match, P472 FX3A), hidden 65 / 66 (53 + 12 / 54 + 12: the oracle's 54 / 55 items less the one on the unused map 111).
 * Besides the corpus: patched copies of the dump (a trainer script unlocated, the hidden shape broken), the row
 * region bits, an independent brute-force recount of `shared`, the overflow guard and the layout guards.
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbmaplist1_test.c source/gb_maplist1.c source/gb_rel1.c source/gb_flags_rw.c source/gb_shapescan.c source/rom_gbmap.c source/obj_group.c source/obj_role.c \
 *      source/gb_bag.c source/gb_item_names.c source/gb_fields.c source/gb_session.c source/gb_edit.c \
 *      source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c \
 *      source/data_tables.c source/item_map_g2g3.c source/item_map_g1g2.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c \
 *      source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_daycare.c \
 *      -o /tmp/hgbml1 && /tmp/hgbml1
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "gb_maplist1.h"
#include "obj_group.h"
#include "obj_role.h"
#include "pdna_layout.h"
#include "gb_session.h"
#include "gen2_save.h"

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0, g_ran = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct { uint8_t* buf; uint32_t len; } Mem;
static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Mem* m = (Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}
static Mem load_file(const char* path) {
  Mem m = { 0, 0 };
  FILE* f = fopen(path, "rb");
  if (!f) return m;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  m.buf = (uint8_t*)malloc((size_t)n);
  if (m.buf && fread(m.buf, 1, (size_t)n, f) == (size_t)n) m.len = (uint32_t)n; else { free(m.buf); m.buf = 0; }
  fclose(f);
  return m;
}

typedef struct {
  const char* file;
  int maps, items, hidden, hitems, hcoins, people, people_tr, trainers, located, unknown;
  int grp[OG_GROUPS];   /* B509: People rows per group */
  int fixed;            /* B509-L2: FIXED extras over every map */
  uint16_t give_item, give_mon, give_predef;   /* B514-G1: the .sym addresses of GiveItem / GivePokemon / Predef (pokered.sym 3e2e/3e48/3e6d, pokeyellow.sym 3e3f/3e59/3eb4) */
  int g_clean, g_plain, g_key, g_hm, g_mon;      /* B514-G1 R2: the clean one-time-gift walks over every NPC object, by class */
  const char* oracle;   /* the decomp's event_constants.asm (EVENT_GOT_* = the flag oracle) */
  int k_once, k_mon, k_no;   /* B514-G2: the GIFT extras rows over every map, by gbml1_gift_class kind */
  uint32_t xhash;       /* B514-G1: FNV-1a of every extras row (all maps), captured at a014e366; re-pinned B514-G2 (GIFT rows replace their FIXED ones) */
  int story, objects;   /* B533-A: trainer rows of class STORY (the script trainers) and People rows of class OBJECT (the ball sprite) */
  uint8_t ball;         /* B533-A: the item-ball sprite id (Red 0x3D, Yellow 0x47) */
} Want;
static const Want WANT[] = {
  { "Red.gb",    223, 104, 65, 53, 12, 122, 53, 346, 346, 0, { 80, 8, 14, 0, 20 }, 399, 0x3e2e, 0x3e48, 0x3e6d, 16, 9, 4, 3, 0, "pokered", 8, 0, 5, 0x343635a4u, 24, 14, 0x3D },
  { "Yellow.gb", 224, 108, 66, 54, 12, 125, 49, 341, 341, 0, { 84, 9, 14, 0, 18 }, 418, 0x3e3f, 0x3e59, 0x3eb4, 14, 8, 3, 3, 0, "pokeyellow", 7, 0, 4, 0xdb0134ceu, 24, 12, 0x47 },
};
#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static uint8_t g_scratch[ROM_GBMAP_SCRATCH_MIN];
static uint8_t g_arena[40000] __attribute__((aligned(4)));

typedef struct { int maps, items, hidden, hitems, hcoins, people, people_tr, trainers, located, unknown, nrows; } Got;

static int scan(const Mem* m, GbMl1* L, RomGbMap1* g, RomGbMap1X* x, bool yellow) {
  if (!rgm1_open(g, rd_mem, (void*)m, m->len, g_scratch, sizeof g_scratch)) return -2;
  if (!rgm1x_open(x, g, g_scratch, sizeof g_scratch)) return -2;
  if (!gbml1_layout(L, g_arena, sizeof g_arena)) return -2;
  gbml1_set_game(L, yellow);
  return gbml1_scan(g, x, L, NULL, NULL);
}

static Got tally(const GbMl1* L) {
  Got t; memset(&t, 0, sizeof t);
  t.nrows = L->nrows; t.maps = L->nmaps;
  for (int i = 0; i < L->nrows; i++) {
    const MlRow* r = &L->rows[i];
    switch (ML_ROW_LIST(r)) {
      case ML_LIST_ITEMS: t.items++; break;
      case ML_LIST_HIDDEN:
        t.hidden++;
        if (ML_ROW_FS(r) == GBML1_FS_HIDDEN_ITEM) t.hitems++; else if (ML_ROW_FS(r) == GBML1_FS_HIDDEN_COIN) t.hcoins++;
        break;
      case ML_LIST_PEOPLE:
        t.people++;
        for (int j = 0; j < L->nrows; j++)
          if (ML_ROW_LIST(&L->rows[j]) == ML_LIST_TRAINERS && L->rows[j].map == r->map && L->rows[j].idx == r->idx) { t.people_tr++; break; }
        break;
      case ML_LIST_TRAINERS:
        t.trainers++;
        if (ML_ROW_FS(r) == GBML1_FS_UNKNOWN) t.unknown++; else t.located++;   /* B548-B: EVENT, TOGGLE (rule T) and STATE (rule S) rows are all located */
        break;
    }
  }
  return t;
}


/* ---- B514-G1: the one-time-gift walker over every NPC object, against the decomp's EVENT_GOT_* flags ---- */
typedef struct { int n; char name[1024][56]; int flag[1024]; } Oracle;
static bool oracle_load(const char* game, const char* prefix, Oracle* o) {   /* B533-A: the EVENT_* name prefix (EVENT_GOT_ / EVENT_BEAT_) */
  char path[512];
  snprintf(path, sizeof path, "assets/upstream/%s/constants/event_constants.asm", game);
  FILE* f = fopen(path, "r");
  if (!f) return false;
  char ln[256]; int cur = 0; o->n = 0;
  while (fgets(ln, sizeof ln, f)) {
    char* q = ln; while (*q == ' ' || *q == '\t') q++;
    if (!strncmp(q, "const_def", 9)) cur = 0;
    else if (!strncmp(q, "const_skip", 10)) { q += 10; while (*q == ' ') q++; int k = (*q >= '0' && *q <= '9') ? atoi(q) : 1; cur += k; }
    else if (!strncmp(q, "const_next", 10)) {
      q += 10; while (*q == ' ') q++;
      long v = (*q == '$') ? strtol(q + 1, &q, 16) : strtol(q, &q, 10);
      while (*q == ' ') q++;
      if (*q == '-') { q++; v -= strtol(q, &q, 10); }       /* `$F0 - 2`: the whole expression */
      cur = (int)v;
    } else if (!strncmp(q, "const ", 6)) {
      q += 6; char* e = q; while (*e && *e != '\n' && *e != ' ' && *e != '\t' && *e != ';' && *e != '\r') e++;
      *e = 0;
      if (!strncmp(q, prefix, strlen(prefix)) && o->n < 1024 && strlen(q) < 56) { strcpy(o->name[o->n], q); o->flag[o->n++] = cur; }
      cur++;
    }
  }
  fclose(f);
  return true;
}
static const char* oracle_name(const Oracle* o, int flag) {
  for (int i = 0; i < o->n; i++) if (o->flag[i] == flag) return o->name[i];
  return NULL;
}
/* B548-F1: the decomp's TOGGLE_* names: `const TOGGLE_X ; HH` (the hex id is in the comment) */
static bool toggle_load(const char* game, Oracle* o) {
  char path[512];
  snprintf(path, sizeof path, "assets/upstream/%s/constants/toggle_constants.asm", game);
  FILE* f = fopen(path, "r");
  if (!f) return false;
  char ln[256]; o->n = 0;
  while (fgets(ln, sizeof ln, f)) {
    char* q = ln; while (*q == ' ' || *q == '\t') q++;
    if (strncmp(q, "const TOGGLE_", 13) != 0) continue;
    q += 6; char* e = q; while (*e && *e != ' ' && *e != '\t' && *e != ';') e++;
    char* c = strchr(e, ';');
    if (!c || o->n >= 1024 || (size_t)(e - q) >= 56u) continue;
    memcpy(o->name[o->n], q, (size_t)(e - q)); o->name[o->n][e - q] = 0;
    o->flag[o->n++] = (int)strtol(c + 1, NULL, 16);
  }
  fclose(f);
  return o->n > 0;
}
static int g_gnote = 0;
static bool open_gx(const Mem* m, RomGbMap1* g, RomGbMap1X* x) {
  return rgm1_open(g, rd_mem, (void*)m, m->len, g_scratch, sizeof g_scratch) && rgm1x_open(x, g, g_scratch, sizeof g_scratch);
}
/* walk (map, obj) on the ROM in `m`, with the located routines (gvin == NULL: located from this ROM) */
static bool walk(const Mem* m, uint8_t map, uint8_t obj, const GbGive1* gvin, GbGift1* out) {
  static RomGbMap1 g; static RomGbMap1X x; static GbMap1Objects ob; GbMap1Header h; GbGive1 gv; uint8_t sc[64];
  if (!open_gx(m, &g, &x) || !rgm1_header(&g, map, &h) || !rgm1_objects(&g, &h, &ob) || obj >= ob.nobjs) return false;
  if (gvin) gv = *gvin; else if (!rgm1x_give_locate(&x, sc, sizeof sc, &gv)) return false;
  return rgm1x_gift(&x, &h, (uint8_t)(ob.obj[obj].raw[5] & 0x3Fu), &gv, out);
}
static int patch(Mem* m, uint32_t off, const uint8_t* b, uint32_t n) { memcpy(m->buf + off, b, n); return (int)n; }

/* B519: Yellow's gift bodies sit behind `text_asm; ld b,0x3C; ld hl,body; call Bankswitch; jp TextScriptEnd` (trampolines at 0x1926f = Viridian
 * TM42 map 1 obj 5, 0x1c362 = Route 1 Potion, 0x5c146 = Old Amber, 0x1e260 = SS Ticket; Bankswitch body 0x3E84..0x3E98). Each case patches a copy. */
static void yellow_hop_cases(Mem* mm, const uint8_t* orig, uint32_t len, const char* who) {
  static const struct { uint8_t map, obj; uint32_t tramp; } H[4] = { { 1, 5, 0x1926fu }, { 12, 0, 0x1c362u }, { 52, 2, 0x5c146u }, { 88, 1, 0x1e260u } };
  GbGift1 a; int clean = 0;
  for (int k = 0; k < 4; k++) {
    bool shape = orig[H[k].tramp] == 0x08 && orig[H[k].tramp + 1] == 0x06 && orig[H[k].tramp + 6] == 0xCD && orig[H[k].tramp + 7] == 0x84 && orig[H[k].tramp + 8] == 0x3E;
    chk(who, "hop: the four gift objects are trampolines (08 06 bk 21 lo hi CD 84 3E)", shape);
  }
  static const uint8_t z = 0, tail[2] = { 0x00, 0x01 }, call_bs[3] = { 0xCD, 0x84, 0x3E };
  patch(mm, 0x3E86, &z, 1);
  for (int k = 0; k < 4; k++) clean += walk(mm, H[k].map, H[k].obj, NULL, &a);
  chk(who, "hop: Bankswitch byte 0x3E86 changed -> none of the four trampolines walks clean", clean == 0);
  memcpy(mm->buf, orig, len);
  for (int k = 0; k < 4; k++) { patch(mm, H[k].tramp + 10, tail, 2); chk(who, "hop: a trampoline's tail jp -> 0x0100 (not TextScriptEnd) -> dirty", !walk(mm, H[k].map, H[k].obj, NULL, &a)); memcpy(mm->buf, orig, len); }
  { uint32_t body = 0x3Cu * 0x4000u + (uint32_t)(orig[0x1926f + 4] | (orig[0x1926f + 5] << 8)) - 0x4000u;
    patch(mm, body, call_bs, 3); chk(who, "hop: CD 84 3E written into the TM42 body -> dirty (one hop only)", !walk(mm, 1, 5, NULL, &a)); memcpy(mm->buf, orig, len);
    static const uint8_t hl_far[2] = { 0xF0, 0x7F }, hl_ok[2] = { 0x00, 0x7F };
    patch(mm, 0xF3F00u, orig + body, 48); patch(mm, 0x1926fu + 4, hl_ok, 2);
    chk(who, "hop control: the TM42 body copied to 0x7F00 of bank 0x3C -> clean, flag 41, item 0xF2", walk(mm, 1, 5, NULL, &a) && a.flag == 41 && a.item == 0xF2); memcpy(mm->buf, orig, len);
    patch(mm, 0xF3FF0u, orig + body, 48); patch(mm, 0x1926fu + 4, hl_far, 2);
    chk(who, "hop: the body at 0x7FF0 of bank 0x3C (it runs on past 0x7FFF) -> the walk reads no byte past the bank -> dirty", !walk(mm, 1, 5, NULL, &a)); memcpy(mm->buf, orig, len); }
  patch(mm, 0x3E98, &z, 1);
  chk(who, "hop: Bankswitch's jp hl (0x3E98 E9 -> 00) changed -> dirty", !walk(mm, 12, 0, NULL, &a)); memcpy(mm->buf, orig, len);
}

static void test_gifts(const Want* w, Mem* m) {
  const char* who = w->file;
  const bool yellow = strcmp(w->file, "Yellow.gb") == 0;
  static Oracle o;
  if (!oracle_load(w->oracle, "EVENT_GOT_", &o)) { printf("SKIP %s gifts (no assets/upstream/%s oracle; run from the repo root)\n", who, w->oracle); return; }
  chk(who, "gift oracle (event_constants.asm) parsed (a present but empty oracle fails)", o.n > 20);
  static RomGbMap1 g; static RomGbMap1X x; static GbMap1Objects ob;
  if (!open_gx(m, &g, &x)) { chk(who, "gift: open", 0); return; }
  GbGive1 gvall; uint8_t scall[64];
  if (!rgm1x_give_locate(&x, scall, sizeof scall, &gvall)) { chk(who, "gift: locate", 0); return; }
  int clean = 0, plain = 0, key = 0, hm = 0, mon = 0, badflag = 0, nbadtext = 0;
  for (uint32_t id = 0; id < g.num_maps && id < 256u; id++) {
    GbMap1Header h; bool real = rgm1_header(&g, (uint8_t)id, &h);
    for (uint32_t j = 0; j < id && real; j++) { GbMap1Header h2; if (rgm1_header(&g, (uint8_t)j, &h2) && h2.hdr_off == h.hdr_off) real = false; }
    if (!real || !rgm1_objects(&g, &h, &ob)) continue;
    for (uint32_t i = 0; i < ob.nobjs; i++) {
      uint8_t tid = 0;
      if (!rgm1_object_text(&g, &h, (uint8_t)i, &tid) || tid != (uint8_t)(ob.obj[i].raw[5] & 0x3Fu)) nbadtext++;
      if (ob.obj[i].kind != GBMAP1_OBJ_NPC) continue;
      GbGift1 gf;
      if (!rgm1x_gift(&x, &h, (uint8_t)(ob.obj[i].raw[5] & 0x3Fu), &gvall, &gf)) continue;
      const char* nm = oracle_name(&o, gf.flag);
      if (!nm) badflag++;
      clean++;
      if (gf.kind == GBGIFT1_MON) mon++;
      else if (gf.item >= 0xC4 && gf.item <= 0xC8) hm++;
      else if (gf.item == 0x1F || gf.item == 0x3F || gf.item == 0x45 || gf.item == 0x49) key++;
      else plain++;
      printf("  [%s] gift map %3u obj %2u flag %4u %-32s %s 0x%02X x%u toggles %u\n", who, id, i, gf.flag, nm ? nm : "(NOT IN ORACLE)", gf.kind == GBGIFT1_MON ? "mon " : "item", gf.item, gf.qty, gf.toggles);
    }
  }
  printf("  [%s] clean %d plain %d key %d hm %d mon %d\n", who, clean, plain, key, hm, mon);
  chk(who, "rgm1_object_text = raw[5] & 0x3F on every object", nbadtext == 0);
  chk(who, "every clean walk's flag is an EVENT_GOT_* flag of the decomp's table", badflag == 0 && clean > 0);
  chk(who, "clean/plain/key/HM/mon pinned", clean == w->g_clean && plain == w->g_plain && key == w->g_key && hm == w->g_hm && mon == w->g_mon);
  (void)g_gnote;

  GbGift1 a; Mem mm = *m; uint8_t* orig = (uint8_t*)malloc(m->len); memcpy(orig, m->buf, m->len);
  if (!orig) { chk(who, "gift: alloc", 0); return; }
  /* Route 1's Oak's-aide style gift (map 12 obj 0): the rooftop-free case, on both games */
  chk(who, "Route 1: flag 960, item 0x14 (Potion), qty 1, no toggles", walk(m, 12, 0, NULL, &a) && a.flag == 960 && a.kind == GBGIFT1_ITEM && a.item == 0x14 && a.qty == 1 && a.toggles == 0);
  chk(who, "Viridian: 195/0 -> flag 1152, item 0xEF", walk(m, 195, 0, NULL, &a) && a.flag == 1152 && a.item == 0xEF);
  GbGive1 gv; uint8_t sc[64]; RomGbMap1 g1; RomGbMap1X x1;
  chk(who, "Old Amber 52/2: flag 105, item 0x1F, one toggle (HideObject)", walk(m, 52, 2, NULL, &a) && a.flag == 105 && a.item == 0x1F && a.toggles == 1);
  chk(who, "SS Ticket 88/1: flag 1372, item 0x3F, two toggles", walk(m, 88, 1, NULL, &a) && a.flag == 1372 && a.item == 0x3F && a.toggles == 2);
  (void)open_gx(m, &g1, &x1); (void)rgm1x_give_locate(&x1, sc, sizeof sc, &gv);
  GbGive1 sw = gv; sw.item = gv.mon; sw.mon = gv.item;
  chk(who, "give_item / give_mon swapped: the same script reads as a MON gift", walk(m, 12, 0, &sw, &a) && a.kind == GBGIFT1_MON);
  if (yellow) yellow_hop_cases(&mm, orig, m->len, who);
  if (!yellow) {
    /* Route 1 script patches (file 0x1cab8) */
    static const uint8_t cbce[] = { 0xCB, 0xCE }, ldbc[] = { 0x01, 0x01, 0x14, 0xCD, 0x2E, 0x3E }, ev1[] = { 0x3E, 0x00, 0xEA, 0xC0, 0xD7, 0x00 }, ev2[] = { 0x3E, 0x00, 0xEA, 0x4D, 0xCC, 0x00 };
    const uint32_t R1 = 0x1cab8u;
    patch(&mm, R1 + 6, cbce, 2);       chk(who, "patch +6 CB CE (set on HL) -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len);
    patch(&mm, R1 + 10, ldbc, 6);      chk(who, "patch +10 a second give -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len);
    patch(&mm, R1 + 10, ev1, 6);       chk(who, "patch +10 store into the event array -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len);
    { static const uint8_t hlx[3] = { 0x23, 0xCB, 0xC6 }, res0[3] = { 0xCB, 0x86, 0x00 }, back[2] = { 0x18, 0xF0 }, jpx[3] = { 0xC3, 0x00, 0x40 };
      patch(&mm, R1 + 10, hlx, 3);  chk(who, "patch +10 set through an unknown HL -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len);
      patch(&mm, R1 + 10, res0, 3); chk(who, "patch +10 res F before the give -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len);
      patch(&mm, R1 + 32, back, 2); chk(who, "patch +32 a backward jr -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len);
      patch(&mm, R1 + 40, jpx, 3);  chk(who, "patch +40 tail jp to a non-text routine -> dirty", !walk(&mm, 12, 0, NULL, &a)); memcpy(mm.buf, orig, m->len); }
    patch(&mm, R1 + 10, ev2, 6);       chk(who, "patch +10 control: store to wram outside the event array -> clean", walk(&mm, 12, 0, NULL, &a) && a.flag == 960); memcpy(mm.buf, orig, m->len);
    /* a script with two flag sets / checks (the rooftop drink routine at 0x48492..0x484e5) */
    {
      /* the rooftop drink routine's two gifts, copied behind a text_asm byte over Route 1's script */
      static const uint8_t t08 = 0x08, nop3[3] = { 0, 0, 0 };
      static const uint8_t call_e644[3] = { 0xCD, 0xE6, 0x44 };
      patch(&mm, R1, &t08, 1); memcpy(mm.buf + R1 + 1, orig + 0x48492u, 85);
      chk(who, "two sets / two gives (rooftop routine, 85 B) -> dirty", !walk(&mm, 12, 0, NULL, &a));
      for (uint32_t k = 0; k + 3u <= 85u; k++) if (!memcmp(orig + 0x48492u + k, call_e644, 3)) memcpy(mm.buf + R1 + 1 + k, nop3, 3);
      chk(who, "the same with its CD E6 44 calls nop'd -> still dirty (two sets and two gives)", !walk(&mm, 12, 0, NULL, &a));
      memcpy(mm.buf, orig, m->len);
      patch(&mm, R1, &t08, 1); memcpy(mm.buf + R1 + 1, orig + 0x484b6u, 43);
      for (uint32_t k = 0; k + 3u <= 43u; k++) if (!memcmp(orig + 0x484b6u + k, call_e644, 3)) memcpy(mm.buf + R1 + 1 + k, nop3, 3);
      chk(who, "one drink gift (43 B), its CD E6 44 nop'd -> clean, flag 396, item 0xD5", walk(&mm, 12, 0, NULL, &a) && a.flag == 396 && a.item == 0xD5);
      memcpy(mm.buf, orig, m->len);
    }
    /* Predef patches on Old Amber's script (52/2, file 0x5c256) */
    static const uint8_t p10 = 0x10, p12 = 0x12, p15 = 0x15, p11 = 0x11, z2[] = { 0, 0 };
    const uint32_t OA = 0x5c256u;
    patch(&mm, OA + 33, &p10, 1);      chk(who, "predef id 0x10 (FlagAction) -> dirty", !walk(&mm, 52, 2, NULL, &a)); memcpy(mm.buf, orig, m->len);
    patch(&mm, OA + 33, &p12, 1);      chk(who, "predef id 0x12 (IsObjectHidden) -> dirty", !walk(&mm, 52, 2, NULL, &a)); memcpy(mm.buf, orig, m->len);
    patch(&mm, OA + 33, &p15, 1);      chk(who, "predef id 0x15 (ShowObject) -> clean", walk(&mm, 52, 2, NULL, &a) && a.flag == 105 && a.item == 0x1F); memcpy(mm.buf, orig, m->len);
    patch(&mm, OA + 28, &p11, 1); patch(&mm, OA + 32, z2, 2);
    chk(who, "predef with the id load separated from the call -> dirty", !walk(&mm, 52, 2, NULL, &a)); memcpy(mm.buf, orig, m->len);
    /* the toggle-body shape broken: mask loses a bit, so a walk that needs it goes dirty */
    static const uint8_t b47[] = { 0x47, 0xD7 };
    patch(&mm, 0xf1d8, b47, 2);
    {
      GbGive1 g2; RomGbMap1 gg; RomGbMap1X xx; (void)open_gx(&mm, &gg, &xx); (void)rgm1x_give_locate(&xx, sc, sizeof sc, &g2);
      int cl = 0;
      static GbMap1Objects ob2;
      for (uint32_t id = 0; id < gg.num_maps && id < 256u; id++) { GbMap1Header h; if (!rgm1_header(&gg, (uint8_t)id, &h) || !rgm1_objects(&gg, &h, &ob2)) continue; for (uint32_t i = 0; i < ob2.nobjs; i++) if (ob2.obj[i].kind == GBMAP1_OBJ_NPC && rgm1x_gift(&xx, &h, (uint8_t)(ob2.obj[i].raw[5] & 0x3Fu), &g2, &a)) cl++; }
      chk(who, "toggle body broken (file 0xf1d8 -> 47 D7): toggles 0x0060, Old Amber and SS Ticket dirty", g2.toggles == 0x0060u && !walk(&mm, 52, 2, NULL, &a) && !walk(&mm, 88, 1, NULL, &a));
      printf("  [%s] clean with the broken toggle body: %d\n", who, cl);
      chk(who, "toggle body broken: 14 clean walks left", cl == 14);
    }
    memcpy(mm.buf, orig, m->len);
    {
      static const uint8_t z1 = 0;
      patch(&mm, 0x3e75, &z1, 1);
      GbGive1 g2; RomGbMap1 gg; RomGbMap1X xx; (void)open_gx(&mm, &gg, &xx); (void)rgm1x_give_locate(&xx, sc, sizeof sc, &g2);
      chk(who, "Predef shape broken (file 0x3e75 F5 -> 00): predef 0xFFFF, toggles 0, 52/2 dirty", g2.predef == 0xFFFFu && g2.toggles == 0 && !walk(&mm, 52, 2, NULL, &a));
      memcpy(mm.buf, orig, m->len);   /* B548-B: mm shares the ROM buffer; the later scans locate Predef again */
    }
  }
  free(orig);
  (void)mm;
}

/* ---- B548-C: the related-flags walk, the apply core and the line builder ---- */
/* Expected related flags per story trainer (Red and Yellow alike), by the decomp's own names without "EVENT_"; "-" = the win clears it
 * (a `res`, on = 0); "X_{a-b}" expands to X_a .. X_b. badge = the leader's index (also the gym bit), -1 = none. */
typedef struct { uint8_t map; const char* own; const char* want; int badge, gift; } RelWant;
static const RelWant REL_WANT[] = {
  { 54,  "BEAT_BROCK",  "GOT_TM34 BEAT_PEWTER_GYM_TRAINER_0 -1ST_ROUTE22_RIVAL_BATTLE -ROUTE22_RIVAL_WANTS_BATTLE +TOGGLE_GYM_GUY +TOGGLE_ROUTE_22_RIVAL_1", 0, 1 },
  { 65,  "BEAT_MISTY",  "GOT_TM11 BEAT_CERULEAN_GYM_TRAINER_{0-1}", 1, 1 },
  { 92,  "BEAT_LT_SURGE", "GOT_TM24 BEAT_VERMILION_GYM_TRAINER_{0-2}", 2, 1 },
  { 134, "BEAT_ERIKA",  "GOT_TM21 BEAT_CELADON_GYM_TRAINER_{0-6}", 3, 1 },
  { 157, "BEAT_KOGA",   "GOT_TM06 BEAT_FUCHSIA_GYM_TRAINER_{0-5}", 4, 1 },
  { 178, "BEAT_SABRINA", "GOT_TM46 BEAT_SAFFRON_GYM_TRAINER_{0-6}", 5, 1 },
  { 45,  "BEAT_VIRIDIAN_GYM_GIOVANNI", "GOT_TM27 BEAT_VIRIDIAN_GYM_TRAINER_{0-7} 2ND_ROUTE22_RIVAL_BATTLE ROUTE22_RIVAL_WANTS_BATTLE -TOGGLE_ROUTE_22_RIVAL_2", 7, 1 },
  { 166, "BEAT_BLAINE", "GOT_TM38 BEAT_CINNABAR_GYM_TRAINER_{0-6}", 6, 1 },
  { 177, "BEAT_KARATE_MASTER", "BEAT_FIGHTING_DOJO_TRAINER_{0-3}", -1, 0 },
  { 202, "BEAT_ROCKET_HIDEOUT_GIOVANNI", "+TOGGLE_ROCKET_HIDEOUT_B4F_GIOVANNI -TOGGLE_ROCKET_HIDEOUT_B4F_ITEM_4", -1, 0 },   /* B548-F1: the win hides him and shows the Silph Scope ball (ITEM_4; the Lift Key is ITEM_5) */
};

/* expand `want` into names (with a leading '-' kept); returns the count */
static int rel_expand(const char* want, char names[24][64]) {
  int n = 0; const char* q = want;
  while (*q && n < 24) {
    while (*q == ' ') q++;
    char tok[64]; int k = 0;
    while (*q && *q != ' ' && k < 63) tok[k++] = *q++;
    tok[k] = 0;
    if (!k) break;
    char* lb = strchr(tok, '{');
    if (lb) {
      int a = 0, b = 0; char pre[64]; size_t pl = (size_t)(lb - tok);
      memcpy(pre, tok, pl); pre[pl] = 0; sscanf(lb, "{%d-%d}", &a, &b);
      for (int i = a; i <= b && n < 24; i++) snprintf(names[n++], 64, "%s%d", pre, i);
    } else { strcpy(names[n++], tok); }
  }
  return n;
}
static int sym_addr(const char* game, const char* label) {
  char pth[512], ln[200]; int a = -1;
  snprintf(pth, sizeof pth, "assets/upstream/%s/symbols/%s.sym", game, game);
  FILE* f = fopen(pth, "r");
  if (!f) return -1;
  while (fgets(ln, sizeof ln, f)) { unsigned ad; char nm[100]; if (sscanf(ln, "00:%x %99s", &ad, nm) == 2 && !strcmp(nm, label)) a = (int)ad; }
  fclose(f);
  return a;
}
/* what the entries of one walk say, against REL_WANT (by name). Returns true when the list equals the expectation. */
static bool rel_match(const Oracle* ev, const Oracle* tg, const GbRel1* out, uint8_t n, const GbRel1Sum* sm, const RelWant* rw, bool* on_ok) {
  char names[24][64]; int ne = rel_expand(rw->want, names), seen = 0, nbadge = 0, ngym = 0, ntr = 0, nres = 0, ton = 0, toff = 0;
  *on_ok = true;
  for (int i = 0; i < ne; i++) {
    if (!strncmp(names[i] + 1, "TOGGLE_", 7)) { if (names[i][0] == '+') ton++; else toff++; }   /* B548-F1: +TOGGLE_X hides (on 1), -TOGGLE_X shows (on 0) */
    else if (names[i][0] == '-') nres++; else if (strstr(names[i], "_TRAINER_")) ntr++;
  }
  for (int k = 0; k < n; k++) {
    if (out[k].fs == GBREL1_BADGE) { if ((int)out[k].bit == rw->badge && out[k].on == 1) nbadge++; continue; }
    if (out[k].fs == GBREL1_GYM) { if ((int)out[k].bit == rw->badge && out[k].on == 1) ngym++; continue; }
    const char* en = out[k].fs == GBREL1_EV ? oracle_name(ev, out[k].bit) : out[k].fs == GBREL1_TOG ? oracle_name(tg, out[k].bit) : NULL;
    if (!en) return false;
    char want[64];
    if (out[k].fs == GBREL1_TOG) snprintf(want, sizeof want, "%c%s", out[k].on ? '+' : '-', en);
    else snprintf(want, sizeof want, "%s%s", out[k].on ? "" : "-", en + 6);   /* skip "EVENT_" */
    int hit = 0;
    for (int i = 0; i < ne; i++) if (!strcmp(names[i], want)) hit = 1;
    if (!hit) { if (out[k].on > 1) *on_ok = false; return false; }
    seen++;
  }
  int expb = rw->badge >= 0 ? 1 : 0;
  return seen == ne && nbadge == expb && ngym == expb && n == ne + 2 * expb && sm->n == n && sm->badge == expb && sm->gym == expb
         && sm->tog_on == ton && sm->tog_off == toff
         && sm->trainers == ntr && sm->res == nres && sm->other == ne - ntr - nres - ton - toff && sm->gift == rw->gift;
}

static void rel_apply_cases(const char* who, const GbRel1* blaine, uint8_t n);
static void rel_seq_cases(const char* who, bool yellow, const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L);
static void ms_session_cases(const char* who, bool yellow, const GbRel1* e, uint8_t n, const GbRel1Sum* sm);

static void test_related(const Want* w, Mem* m) {
  const char* who = w->file;
  static Oracle ev; static RomGbMap1 g; static RomGbMap1X x; static GbMl1 L;
  const bool yellow = strcmp(who, "Yellow.gb") == 0;
  static Oracle tg;
  if (!oracle_load(w->oracle, "EVENT_", &ev) || !toggle_load(w->oracle, &tg)) { printf("SKIP %s related (no oracle)\n", who); return; }
  chk(who, "related: the badge and gym bytes sit at the .sym wObtainedBadges / wBeatGymFlags", open_gx(m, &g, &x)
      && (int)(x.wevent - 0x3F1u) == sym_addr(w->oracle, "wObtainedBadges") && (int)(x.wevent - 0x1Du) == sym_addr(w->oracle, "wBeatGymFlags"));
  if (!gbml1_layout(&L, g_arena, sizeof g_arena)) { chk(who, "related: layout", 0); return; }
  gbml1_set_game(&L, yellow);
  if (gbml1_scan(&g, &x, &L, NULL, NULL) < 0) { chk(who, "related: scan", 0); return; }
  uint8_t buf[96]; GbRel1 out[GBREL1_CAP], blaine[GBREL1_CAP]; GbRel1Sum sm, blaine_sum; uint8_t nb = 0;
  int story = 0, matched = 0, zero = 0, bad_zero = 0, battled = 0, battled_ok = 0, bad_battled = 0;
  bool oks = true, ons = true;
  GbRel1 sil[GBREL1_CAP]; GbRel1Sum sil_sum, oak_sum, ssa_sum; uint8_t nsil = 0; int msrows = 0;
  memset(&sil_sum, 0, sizeof sil_sum); memset(&oak_sum, 0, sizeof oak_sum); memset(&ssa_sum, 0, sizeof ssa_sum);
  for (int i = 0; i < L.nrows; i++) {
    const MlRow* r = &L.rows[i];
    if (gbml1_row_battled(&L, r)) { battled++; if (L.maps[r->map].num == 40 && r->flag == 35 && ML_ROW_FS(r) == GBML1_FS_EVENT) battled_ok++; }
    if (ML_ROW_LIST(r) != ML_LIST_TRAINERS || ML_ROW_CLASS(r) != ML_C_STORY) { if (gbml1_row_battled(&L, r) && ML_ROW_CLASS(r) != ML_C_STORY) bad_battled++; continue; }
    story++;
    bool ok = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
    const char* nm = ML_ROW_FS(r) == GBML1_FS_EVENT ? oracle_name(&ev, r->flag) : NULL;
    const RelWant* rw = NULL;
    for (unsigned k = 0; k < sizeof REL_WANT / sizeof REL_WANT[0]; k++)
      if (nm && L.maps[r->map].num == REL_WANT[k].map && !strcmp(nm + 6, REL_WANT[k].own)) rw = &REL_WANT[k];
    if (rw) { bool on_ok; oks = oks && ok; if (ok && rel_match(&ev, &tg, out, sm.n, &sm, rw, &on_ok)) matched++; else printf("  !! related row %s (%s) differs\n", rw->own, who);
              if (rw->map == 166) { memcpy(blaine, out, sizeof blaine); blaine_sum = sm; nb = sm.n; } }
    else if ((ML_ROW_FS(r) == GBML1_FS_EVENT || ML_ROW_FS(r) == GBML1_FS_STATE) && ((L.maps[r->map].num == 235 && r->flag == 1935) || (L.maps[r->map].num == 40 && r->flag == 35) || (L.maps[r->map].num == 96 && r->flag == 1141))) {
      /* B548-D: the map-script rows (Silph 11F Giovanni, Oak's Lab rival, SS Anne rival) now reach the dialog with their object toggles */
      msrows++; oks = oks && ok;
      if (L.maps[r->map].num == 235) { memcpy(sil, out, sizeof sil); sil_sum = sm; nsil = sm.n; } else if (L.maps[r->map].num == 40) oak_sum = sm; else ssa_sum = sm;
    }
    else { zero++; if (!ok || sm.n != 0) { bad_zero++; printf("  !! %s: story row map %u flag %u has related flags (n %u ok %d)\n", who, L.maps[r->map].num, r->flag, sm.n, ok); } }
  }
  { /* B548f4-1: every story row with related flags, beaten and un-beaten: badge + gym + the printed numbers equal n, the header names n, no last line ends in a comma */
    int rows = 0, bad = 0;
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_TRAINERS || ML_ROW_CLASS(r) != ML_C_STORY) continue;
      GbRel1 o2[GBREL1_CAP]; GbRel1Sum s2;
      if (!gbml1_row_related(&g, &x, &L, r, buf, o2, GBREL1_CAP, &s2) || s2.n == 0) continue;
      rows++;
      for (int bt = 0; bt < 2; bt++) {
        char ln[GBREL1_LINES][GBREL1_LINE_LEN]; int nl = gbrel1_lines(&s2, bt != 0, ln);
        unsigned sum = (unsigned)s2.badge + s2.gym, hd = 0; int mid = nl < 3 ? nl : 3, last = -1;
        for (const char* c = ln[0]; *c; c++) if (*c >= '0' && *c <= '9') hd = hd * 10u + (unsigned)(*c - '0');
        for (int q = 1; q < mid; q++) {
          size_t L2 = strlen(ln[q]); if (L2) last = q;
          for (const char* c = ln[q]; *c; ) { if (*c >= '0' && *c <= '9') { unsigned v = 0; while (*c >= '0' && *c <= '9') v = v * 10u + (unsigned)(*c++ - '0'); sum += v; } else c++; }
        }
        const bool comma = last > 0 && ln[last][strlen(ln[last]) - 1] == ',';
        if (sum != s2.n || hd != s2.n || comma) { bad++; printf("  !! %s: map %u flag %u %s: n %u printed %u head %u comma %d\n", who, L.maps[r->map].num, r->flag, bt ? "beat" : "unbeat", s2.n, sum, hd, comma); }
      }
    }
    printf("  [%s] B548f4-1: %d story rows with related flags, both ways, %d bad dialogs\n", who, rows, bad);
    chk(who, "lines (B548f4-1): on every story row, both ways: badge + gym + the printed numbers = n, the header says n, no last line ends in a comma", rows >= 10 && bad == 0);
  }
  { /* B548f3-4: the no-offer path. A story row whose walk REFUSES (row_related false) gets no offer, so its flip happens alone; that is a trap only when the row also has a person
     * (a toggle row on the same map and object) the flip would leave hidden. Count both over every story row of the ROM. */
    int refused = 0, refused_person = 0;
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_TRAINERS || ML_ROW_CLASS(r) != ML_C_STORY) continue;
      if (gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm)) continue;
      refused++;
      bool person = false;
      for (int k = 0; k < L.nrows; k++) { const MlRow* p = &L.rows[k]; if (p->map == r->map && p->idx == r->idx && ML_ROW_FS(p) == GBML1_FS_TOGGLE) person = true; }
      if (person) refused_person++;
      printf("  [%s] B548f3-4: story row map %u flag %u: walk refused, person row %s\n", who, (unsigned)L.maps[r->map].num, (unsigned)r->flag, person ? "YES" : "no");
    }
    printf("  [%s] B548f3-4: %d story rows refused by the walk, %d of them with a person toggle\n", who, refused, refused_person);
    chk(who, "no-offer path (B548f3-4): no story row whose walk refuses has a person toggle (so the flip-alone path never leaves a hidden person)", refused_person == 0);
  }
  (void)ons;
  printf("  [%s] B548-C related: %d story rows, %d with an offer, %d without; battled rows %d\n", who, story, matched, zero, battled);
  chk(who, "related: the 10 offers (both sides: events by name, on = the instruction, badge/gym i, counts, gift) equal REL_WANT", oks && matched == (int)(sizeof REL_WANT / sizeof REL_WANT[0]));
  chk(who, "related: every other story row (quiz 0-6 by the sweep guard, Route 24, Cerulean, Mt Moon, Rocket Hideout, Silph, SS Anne, Game Corner, Oak) offers nothing", bad_zero == 0 && zero == story - matched - msrows && zero >= 11);
  chk(who, "battled: exactly one row (map 40, flag 35) and never a story row of another map", battled == 1 && battled_ok == 1 && bad_battled == 0);
  { /* B548-D: n 47 / 46 (hide 41 / 40, show 6), Oak and SS Anne 1 own toggle; nothing but toggles in those lists */
    bool silo = sil_sum.n == (yellow ? 47 : 46) && sil_sum.tog_on == (yellow ? 41 : 40) && sil_sum.tog_off == 6 && sil_sum.badge + sil_sum.gym + sil_sum.trainers + sil_sum.other + sil_sum.res == 0;
    bool smalls = oak_sum.n == 1 && oak_sum.tog_on == 1 && oak_sum.tog_off == 0 && ssa_sum.n == 1 && ssa_sum.tog_on == 1 && ssa_sum.tog_off == 0;
    chk(who, "related (B548-D): the map-script rows offer Silph 47/46 (41/40 hidden + 6 shown), Oak 1, SS Anne 1; 3 rows", msrows == 3 && silo && smalls);
    bool tg = true; for (uint8_t i = 0; i < nsil; i++) tg = tg && sil[i].fs == GBREL1_TOG;
    chk(who, "related (B548-D): every Silph entry is a toggle; a hide has on = 1, a show on = 0", tg && nsil == sil_sum.n);
    char ln[GBREL1_LINES][GBREL1_LINE_LEN]; int nl = gbrel1_lines(&sil_sum, false, ln); bool fit = true;
    for (int q = 0; q < nl; q++) if (strlen(ln[q]) > 28u) fit = false;
    if (yellow) chk(who, "lines (B548-D): Silph Yellow un-beat = 'Change 47 related flags:' / '41 objects shown again,' / '6 hidden'", nl == 3 && fit && !strcmp(ln[0], "Change 47 related flags:") && !strcmp(ln[1], "41 objects shown again,") && !strcmp(ln[2], "6 hidden"));
    else chk(who, "lines (B548-D): Silph Red un-beat = 'Change 46 related flags:' / '40 objects shown again,' / '6 hidden'", nl == 3 && fit && !strcmp(ln[0], "Change 46 related flags:") && !strcmp(ln[1], "40 objects shown again,") && !strcmp(ln[2], "6 hidden"));
    nl = gbrel1_lines(&sil_sum, true, ln);
    chk(who, "lines (B548-D): Silph beat = Change N related flags, N objects hidden, 6 shown", nl == 2 && strstr(ln[0], "Change ") && strstr(ln[1], " objects hidden, 6 shown") && strlen(ln[1]) <= 28u);
    nl = gbrel1_lines(&oak_sum, false, ln); bool a = nl == 2 && !strcmp(ln[1], "1 object shown again");
    nl = gbrel1_lines(&oak_sum, true, ln);  bool b = nl == 2 && !strcmp(ln[1], "1 object hidden");
    chk(who, "lines (B548-D): one toggle reads the singular ('1 object hidden' / '1 object shown again')", a && b);
    ms_session_cases(who, yellow, sil, nsil, &sil_sum);
  }
  /* row guards */
  { const MlRow* r0 = &L.rows[0]; GbRel1Sum z; memset(&z, 9, sizeof z);
    chk(who, "related: a non-trainer row and NULLs offer nothing", gbml1_row_related(&g, &x, &L, r0, buf, out, GBREL1_CAP, &z) && z.n == 0 && !gbml1_row_related(NULL, &x, &L, r0, buf, out, GBREL1_CAP, &z)
        && !gbml1_row_battled(NULL, r0) && !gbml1_row_battled(&L, NULL)); }
  /* the cap: Viridian Giovanni has 14 entries (B548-F1: 13 flags + the rival-2 toggle) */
  for (int i = 0; i < L.nrows; i++) {
    const MlRow* r = &L.rows[i];
    if (ML_ROW_LIST(r) == ML_LIST_TRAINERS && ML_ROW_CLASS(r) == ML_C_STORY && ML_ROW_FS(r) == GBML1_FS_EVENT && L.maps[r->map].num == 45 && r->flag == 81) {
      chk(who, "related: cap 13 < 14 entries -> refused, cap 14 -> offered", !gbml1_row_related(&g, &x, &L, r, buf, out, 13, &sm) && gbml1_row_related(&g, &x, &L, r, buf, out, 14, &sm) && sm.n == 14);
    }
    /* Cinnabar quiz 0: refused by the shared sweep -> n = 0, while Blaine (same map) keeps his offer */
    if (ML_ROW_LIST(r) == ML_LIST_TRAINERS && ML_ROW_CLASS(r) == ML_C_STORY && ML_ROW_FS(r) == GBML1_FS_EVENT && L.maps[r->map].num == 166 && ev.n > 0 && oracle_name(&ev, r->flag)
        && !strcmp(oracle_name(&ev, r->flag), "EVENT_BEAT_CINNABAR_GYM_TRAINER_0")) {
      chk(who, "related: quiz 0 (Blaine's OR store also sets quiz 1-5 and 6) offers nothing", gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm) && sm.n == 0);
    }
  }
  /* C3: an unmappable `set` inside Brock's walk window refuses the offer */
  for (int i = 0; i < L.nrows; i++) {
    const MlRow* r = &L.rows[i];
    if (!(ML_ROW_LIST(r) == ML_LIST_TRAINERS && ML_ROW_CLASS(r) == ML_C_STORY && ML_ROW_FS(r) == GBML1_FS_EVENT && L.maps[r->map].num == 54)) continue;
    GbMap1Header h; uint8_t tid, story_, f_story; uint16_t f, at; (void)f_story;
    if (!rgm1_header(&g, 54, &h) || !rgm1_object_text(&g, &h, (uint8_t)r->idx, &tid) || !rgm1x_script_trainer(&x, &h, tid, &f, &story_, &at)) { chk(who, "related: Brock located", 0); break; }
    uint8_t hb[4]; rd_mem(m, h.hdr_off + 5u, hb, 4);
    uint32_t sb = h.bank * 0x4000u + (uint32_t)((hb[2] | (hb[3] << 8)) - 0x4000u);
    uint8_t keep[5], patch5[5] = { 0x21, (uint8_t)((x.wevent - 0x100u) & 0xFF), (uint8_t)((x.wevent - 0x100u) >> 8), 0xCB, 0xC6 };
    memcpy(keep, m->buf + sb + at + 5u, 5); memcpy(m->buf + sb + at + 5u, patch5, 5);
    bool ok_c3 = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
    chk(who, "related (C3): `set` of an unmapped main-block byte inside the walk -> refused", !ok_c3);
    patch5[4] = 0x86;   /* and a `res` of it too */
    memcpy(m->buf + sb + at + 5u, patch5, 5);
    chk(who, "related (C3b): `res` of an unmapped main-block byte -> refused", !gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm));
    memcpy(m->buf + sb + at + 5u, keep, 5);
    { /* C1: a forward `jr` over the poison lands on a `ret`: offered, nothing after `at`; a walk that does not follow the jr decodes the poison and refuses */
      uint8_t keep8[8], jr[8] = { 0x18, 0x05, 0x21, (uint8_t)((x.wevent - 0x100u) & 0xFF), (uint8_t)((x.wevent - 0x100u) >> 8), 0xCB, 0xC6, 0xC9 };
      memcpy(keep8, m->buf + sb + at + 5u, 8); memcpy(m->buf + sb + at + 5u, jr, 8);
      chk(who, "related (C1): a forward `jr` is followed (over a poisoned set, onto a ret) -> offered with nothing more", gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm) && sm.n == 0);
      jr[0] = 0x18; jr[1] = 0xFA;   /* backward jr: the walk stops there */
      memcpy(m->buf + sb + at + 5u, jr, 8);
      chk(who, "related: a backward `jr` stops the walk (the poison after it is never read)", gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm) && sm.n == 0);
      memcpy(m->buf + sb + at + 5u, keep8, 8); }
    { /* B548-F1: the literal toggle write `ld a,t; ld [togi],a; ld a,p; call Predef`, patched over Brock's walk and closed with a ret */
      const GbMsLoc* ml = &L.ms; uint8_t k11[11], tg[11];
      memcpy(k11, m->buf + sb + at + 5u, 11);
      uint8_t tw[11] = { 0x3E, 7, 0xEA, (uint8_t)(ml->togi & 0xFF), (uint8_t)(ml->togi >> 8), 0x3E, ml->hide, 0xCD, (uint8_t)(ml->predef & 0xFF), (uint8_t)(ml->predef >> 8), 0xC9 };
      memcpy(tg, tw, 11); memcpy(m->buf + sb + at + 5u, tg, 11);
      bool o1 = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
      chk(who, "related (F1): a literal hide of toggle 7 is recorded as {TOG, on 1, 7} and nothing else", o1 && sm.n == 1 && out[0].fs == GBREL1_TOG && out[0].on == 1 && out[0].bit == 7 && sm.tog_on == 1);
      tw[6] = 0x10; for (uint8_t q = 0; q < 16u; q++) if ((ml->show >> q) & 1u) { tw[6] = (uint8_t)(0x10u + q); break; }   /* a named show predef */
      memcpy(m->buf + sb + at + 5u, tw, 11);
      o1 = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
      chk(who, "related (F1): a literal show of toggle 7 is {TOG, on 0, 7}", o1 && sm.n == 1 && out[0].fs == GBREL1_TOG && out[0].on == 0 && out[0].bit == 7 && sm.tog_off == 1);
      tw[6] = 0x1F; if ((ml->show >> 15) & 1u) tw[6] = 0x1E;   /* a predef id that is neither the hide nor a show routine */
      for (uint8_t q = 0; q < 16u; q++) if (!((ml->show >> q) & 1u) && (uint8_t)(0x10u + q) != ml->hide) { tw[6] = (uint8_t)(0x10u + q); break; }
      memcpy(m->buf + sb + at + 5u, tw, 11);
      chk(who, "related (F1): a toggle predef that is neither hide nor a show routine -> refused", !gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm));
      tw[6] = ml->hide; tw[1] = 0xFF;
      memcpy(m->buf + sb + at + 5u, tw, 11);
      chk(who, "related (F1): a toggle id past the table (>= ntog) -> refused", !gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm));
      uint8_t cl[4] = { 0xCD, (uint8_t)(ml->predef & 0xFF), (uint8_t)(ml->predef >> 8), 0xC9 };
      memcpy(m->buf + sb + at + 5u, cl, 4);
      chk(who, "related (F1): any other call to Predef (not the literal toggle shape) -> refused", !gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm));
      uint8_t jp[4] = { 0xC3, (uint8_t)(ml->predef & 0xFF), (uint8_t)(ml->predef >> 8), 0xC9 };
      memcpy(m->buf + sb + at + 5u, jp, 4);
      chk(who, "related (F1): a tail jump to Predef -> refused", !gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm));
      { /* B548f3-6: one synthetic shape per mutant the re-check found alive, patched over Brock's walk (restored after), each closed with a ret */
        uint8_t shw = 0; for (uint8_t q = 0; q < 16u; q++) if ((ml->show >> q) & 1u) { shw = (uint8_t)(0x10u + q); break; }
        const uint8_t pl = (uint8_t)(ml->predef & 0xFF), ph = (uint8_t)(ml->predef >> 8), tl = (uint8_t)(ml->togi & 0xFF), th = (uint8_t)(ml->togi >> 8);
        const uint8_t hide7[10] = { 0x3E, 7, 0xEA, tl, th, 0x3E, ml->hide, 0xCD, pl, ph }, show7[10] = { 0x3E, 7, 0xEA, tl, th, 0x3E, shw, 0xCD, pl, ph };
        uint8_t sq[96], keep96[96]; bool o2;
        memcpy(keep96, m->buf + sb + at + 5u, 96);
        /* (a) the same toggle hidden, then shown: contradictory, refused (rel_tog: the repeat must carry the same value) */
        memcpy(sq, hide7, 10); memcpy(sq + 10, show7, 10); sq[20] = 0xC9; memcpy(m->buf + sb + at + 5u, sq, 21);
        chk(who, "related (B548f3-a): the same toggle hidden, then shown -> refused", !gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm));
        memcpy(sq, hide7, 10); memcpy(sq + 10, hide7, 10); sq[20] = 0xC9; memcpy(m->buf + sb + at + 5u, sq, 21);
        chk(who, "related (B548f3-a): the same toggle hidden twice -> one entry", gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm) && sm.n == 1 && out[0].on == 1);
        /* (b) the toggle shape starting 9 bytes before the end of the 64 B read window (5 + 50 = 55): the window must reload (guard 10, not 8);
         * the stale byte past the window is poisoned, so a read without the reload cannot see the predef address */
        memset(sq, 0x00, sizeof sq); memcpy(sq + 50, hide7, 10); sq[60] = 0xC9; memcpy(m->buf + sb + at + 5u, sq, 61);
        memset(buf, 0xEE, 96);
        o2 = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
        chk(who, "related (B548f3-b): a toggle shape 9 bytes from the end of the read window is still read whole", o2 && sm.n == 1 && out[0].bit == 7 && out[0].on == 1);
        /* (c) the toggle write's Predef call clobbers hl: a `set 0,[hl]` after it names nothing (and is not an unmappable-address refusal either) */
        memset(sq, 0x00, sizeof sq); sq[0] = 0x21; sq[1] = (uint8_t)((x.wevent - 0x100u) & 0xFF); sq[2] = (uint8_t)((x.wevent - 0x100u) >> 8);
        memcpy(sq + 3, hide7, 10); sq[13] = 0xCB; sq[14] = 0xC6; sq[15] = 0xC9; memcpy(m->buf + sb + at + 5u, sq, 16);
        o2 = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
        chk(who, "related (B548f3-c): `set 0,[hl]` after a toggle write (hl clobbered by Predef) -> offered with the toggle only", o2 && sm.n == 1 && out[0].fs == GBREL1_TOG);
        /* (d) the OR store `ld a,[nn]; or m; ld [nn],a` (8 B) names every bit of m (the 8-vs-3 length is behaviourally equivalent: F6 consumes m, EA the address) */
        { uint16_t ea = (uint16_t)(x.wevent + 9u);   /* byte 9 of the event array: bits 72.. */
          const uint8_t orst[8] = { 0xFA, (uint8_t)(ea & 0xFF), (uint8_t)(ea >> 8), 0xF6, 0x05, 0xEA, (uint8_t)(ea & 0xFF), (uint8_t)(ea >> 8) };
          memset(sq, 0x00, sizeof sq); memcpy(sq, orst, 8); sq[8] = 0xC9; memcpy(m->buf + sb + at + 5u, sq, 9);
          o2 = gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm);
          chk(who, "related (B548f3-d): an OR store of 0x05 into event byte 9 -> bits 72 and 74, set", o2 && sm.n == 2 && out[0].fs == GBREL1_EV && out[0].bit == 72 && out[1].bit == 74 && out[0].on == 1);
        }
        memcpy(m->buf + sb + at + 5u, keep96, 96);
      }
      GbMsLoc off = *ml; off.ok = 0;
      memcpy(m->buf + sb + at + 5u, k11, 11);
      { GbMl1 L2 = L; L2.ms = off; chk(who, "related (F1): Predef not located (ms.ok = 0) -> the walker refuses rather than miss a toggle", !gbml1_row_related(&g, &x, &L2, r, buf, out, GBREL1_CAP, &sm)); }
      memcpy(m->buf + sb + at + 5u, k11, 11); }
    chk(who, "related: Brock offers again once restored (6 flags + 2 toggles)", gbml1_row_related(&g, &x, &L, r, buf, out, GBREL1_CAP, &sm) && sm.n == 8);
    break;
  }
  /* the line builder */
  {
    char ln[GBREL1_LINES][GBREL1_LINE_LEN]; int nl = gbrel1_lines(&blaine_sum, false, ln);
    chk(who, "lines: Blaine un-beat -> 4 lines, 'Also clear 10 related flags:' (28), the TM line last", nl == 4 && !strcmp(ln[0], "Also clear 10 related flags:") && strstr(ln[3], "TM") && !strcmp(ln[3], PDNA_ML_REL_TM_CLEAR));
    GbRel1Sum k = blaine_sum; k.gift = 0;
    nl = gbrel1_lines(&k, true, ln);
    chk(who, "lines (C6): no gift -> no TM line (Karate shape)", nl == 3 && ln[3][0] == 0);
    GbRel1Sum big; memset(&big, 0, sizeof big); big.n = 47; big.badge = 1; big.gym = 1; big.trainers = 40; big.other = 3; big.res = 2; big.gift = 1; big.item = 0x14;
    int fits = 1, nlb = 0;
    for (int bt = 0; bt < 2; bt++) { nlb = gbrel1_lines(&big, bt != 0, ln); for (int q = 0; q < nlb; q++) if (strlen(ln[q]) > 28u) fits = 0; }
    chk(who, "lines: a 47-entry sum with every part wraps inside 28 glyphs; a plain item reads 'Item is not ...'", fits && nlb == 4 && strstr(ln[3], "Item is not"));
    GbRel1Sum brock; memset(&brock, 0, sizeof brock); brock.n = 6; brock.badge = brock.gym = brock.trainers = brock.other = 1; brock.res = 2; brock.gift = 1; brock.item = 0xEA;
    nl = gbrel1_lines(&brock, true, ln); bool a = strstr(ln[1], "cleared") || strstr(ln[2], "cleared");
    nl = gbrel1_lines(&brock, false, ln); bool b = strstr(ln[1], "set back") || strstr(ln[2], "set back");
    chk(who, "lines: a cleared flag is worded apart ('2 cleared' on a win, '2 set back' on the undo)", a && b && gbrel1_lines(&k, true, ln) > 0);
    k.n = 0; chk(who, "lines: n = 0 -> 0 lines", gbrel1_lines(&k, true, ln) == 0 && gbrel1_lines(NULL, true, ln) == 0);
  }
  rel_seq_cases(who, yellow, &g, &x, &L);
  if (!yellow) rel_apply_cases(who, blaine, nb);
  (void)blaine_sum;
}

/* ---- B548-D: the object toggles a map-script trainer's win writes (rgm1x_ms_related), against the decomp's TOGGLE_* names ---- */
typedef struct { uint8_t map, obj; const char* hide; const char* show; int bad; } TogWant;   /* hide / show: space-separated TOGGLE_ names; X_{a-b} = X_a .. X_b */
#define SIL_HIDE "SAFFRON_CITY_{1-7} SAFFRON_CITY_E SAFFRON_CITY_F SILPH_CO_2F_{2-5} SILPH_CO_3F_{1-2} SILPH_CO_4F_{1-3} SILPH_CO_5F_{1-4} SILPH_CO_6F_{1-3} SILPH_CO_7F_{1-4} SILPH_CO_8F_{1-3} SILPH_CO_9F_{1-3} SILPH_CO_10F_{1-2} "
#define SIL_SHOW "SAFFRON_CITY_8 SAFFRON_CITY_9 SAFFRON_CITY_A SAFFRON_CITY_B SAFFRON_CITY_C SAFFRON_CITY_D"
static const TogWant TOG_RED[] = {
  { 235, 2, SIL_HIDE "SILPH_CO_11F_{1-3}", SIL_SHOW, 0 },
  { 40, 0, "OAKS_LAB_RIVAL", "", 0 },
  { 96, 1, "SS_ANNE_2F_RIVAL", "", 0 },
  { 135, 10, "", "", 0 },
};
static const TogWant TOG_YEL[] = {
  { 235, 2, SIL_HIDE "SILPH_CO_11F_1 SILPH_CO_11F_JAMES SILPH_CO_11F_2 SILPH_CO_11F_JESSIE", SIL_SHOW, 0 },
  { 40, 0, "OAKS_LAB_RIVAL", "", 0 },
  { 96, 1, "SS_ANNE_2F_RIVAL", "", 0 },
  { 135, 10, "", "", 0 },
};
typedef struct { int n; char name[256][48]; } TogNames;   /* the decomp's toggle_constants.asm: index = line order of `const TOGGLE_X` */
static bool tog_load(const char* game, TogNames* t) {
  char path[512], ln[256];
  snprintf(path, sizeof path, "assets/upstream/%s/constants/toggle_constants.asm", game);
  FILE* f = fopen(path, "r");
  if (!f) return false;
  t->n = 0;
  while (fgets(ln, sizeof ln, f)) {
    char* q = ln; while (*q == ' ' || *q == '\t') q++;
    if (strncmp(q, "const TOGGLE_", 13) != 0 || t->n >= 256) continue;
    q += 13; char* e = q; while (*e && *e != ' ' && *e != '\t' && *e != ';' && *e != '\n') e++;
    size_t l = (size_t)(e - q); if (l >= sizeof t->name[0]) l = sizeof t->name[0] - 1u;
    memcpy(t->name[t->n], q, l); t->name[t->n][l] = 0; t->n++;
  }
  fclose(f);
  return true;
}
static int tog_id(const TogNames* t, const char* nm) { for (int i = 0; i < t->n; i++) if (!strcmp(t->name[i], nm)) return i; return -1; }
/* mark exp[id] = on + 1 for every name in `list`; returns the count, -1 on an unknown name */
static int tog_expect(const TogNames* t, const char* list, uint8_t on, uint8_t* exp) {
  int cnt = 0; const char* q = list;
  while (*q) {
    while (*q == ' ') q++;
    char tok[64]; int k = 0;
    while (*q && *q != ' ' && k < 63) tok[k++] = *q++;
    tok[k] = 0;
    if (!k) break;
    char* lb = strchr(tok, '{'); int a = 0, b = 0, lo = 0, hi = 0;
    char pre[64]; pre[0] = 0;
    if (lb) { size_t pl = (size_t)(lb - tok); memcpy(pre, tok, pl); pre[pl] = 0; sscanf(lb, "{%d-%d}", &a, &b); lo = a; hi = b; }
    for (int i = lo; i <= hi; i++) {
      char nm[64]; if (lb) snprintf(nm, sizeof nm, "%s%d", pre, i); else snprintf(nm, sizeof nm, "%s", tok);
      int id = tog_id(t, nm); if (id < 0 || exp[id]) return -1;
      exp[id] = (uint8_t)(on + 1u); cnt++;
      if (!lb) break;
    }
  }
  return cnt;
}
/* the .sym label -> bank / address */
static bool sym_ba(const char* game, const char* label, uint32_t* bank, uint16_t* addr) {
  char pth[512], ln[200]; bool ok = false;
  snprintf(pth, sizeof pth, "assets/upstream/%s/symbols/%s.sym", game, game);
  FILE* f = fopen(pth, "r");
  if (!f) return false;
  while (fgets(ln, sizeof ln, f)) { unsigned b, a; char nm[100]; if (sscanf(ln, "%x:%x %99s", &b, &a, nm) == 3 && !strcmp(nm, label)) { *bank = b; *addr = (uint16_t)a; ok = true; } }
  fclose(f);
  return ok;
}
/* ms_related on (map, obj); expect the sets. Returns 1 pass. */
static int tog_call(Mem* m, const TogNames* tn, uint8_t map, uint8_t obj, GbRel1* out, uint8_t* n, bool* ret) {
  static RomGbMap1 g; static RomGbMap1X x; static GbGive1 gv; static GbMsLoc loc; GbMap1Header h; uint8_t sc[64], tx = 0;
  (void)tn;
  if (!open_gx(m, &g, &x) || !rgm1x_give_locate(&x, sc, sizeof sc, &gv) || !rgm1x_ms_locate(&x, sc, &gv, &loc) || !rgm1_header(&g, map, &h) || !rgm1_object_text(&g, &h, obj, &tx)) return 0;
  *ret = rgm1x_ms_related(&x, &h, obj, tx, &loc, out, GBREL1_CAP, n);
  return 1;
}
static bool tog_match(const GbRel1* out, uint8_t n, const uint8_t* exp, int want) {
  int seen[256] = { 0 };
  if ((int)n != want) return false;
  for (uint8_t i = 0; i < n; i++) {
    if (out[i].fs != GBREL1_TOG || out[i].bit >= 256u || exp[out[i].bit] != (uint8_t)(out[i].on + 1u) || seen[out[i].bit]++) return false;
  }
  return true;
}
#define GB_BANK_BYTES 0x4000u
static void test_toggles(const Want* w, Mem* m) {
  const char* who = w->file;
  const bool yellow = strcmp(who, "Yellow.gb") == 0;
  static TogNames tn; static RomGbMap1 g; static RomGbMap1X x; static GbGive1 gv; static GbMsLoc loc; static GbRel1 out[GBREL1_CAP];
  uint8_t sc[64], n = 0; bool ret = false;
  if (!tog_load(w->oracle, &tn)) { printf("SKIP %s toggles (no oracle)\n", who); return; }
  chk(who, "toggles: located (show mask, ntog)", open_gx(m, &g, &x) && rgm1x_give_locate(&x, sc, sizeof sc, &gv) && rgm1x_ms_locate(&x, sc, &gv, &loc) && loc.ok);
  { /* the show mask = the predef-table ids of ShowObject / ShowObject2 (decomp symbols), ntog = the decomp's TOGGLE_ count */
    uint32_t pb = 0, sb = 0, s2b = 0; uint16_t pa = 0, sa = 0, s2a = 0; uint16_t want = 0;
    bool syms = sym_ba(w->oracle, "PredefPointers", &pb, &pa) && sym_ba(w->oracle, "ShowObject", &sb, &sa) && sym_ba(w->oracle, "ShowObject2", &s2b, &s2a);
    for (uint32_t id = 0x10; syms && id <= 0x1F; id++) {
      uint32_t o = pb * 0x4000u + (uint32_t)(pa - 0x4000u) + 3u * id;
      if ((m->buf[o] == sb && (uint16_t)(m->buf[o + 1] | (m->buf[o + 2] << 8)) == sa) || (m->buf[o] == s2b && (uint16_t)(m->buf[o + 1] | (m->buf[o + 2] << 8)) == s2a)) want |= (uint16_t)(1u << (id - 0x10u));
    }
    printf("  [%s] B548-D: show mask 0x%04X (sym 0x%04X), ntog %d (decomp %d)\n", who, (unsigned)loc.show, (unsigned)want, (int)loc.ntog, tn.n);
    chk(who, "toggles: the show mask = {0x15, 0x16} = the predef ids of ShowObject / ShowObject2 in the .sym; GbGive1 and GbMsLoc agree", syms && want == 0x0060u && loc.show == want && gv.show == want);
    chk(who, "toggles: ntog = the decomp's `const TOGGLE_` count (Red 228 / Yellow 239)", loc.ntog == (yellow ? 239 : 228) && tn.n == loc.ntog);
  }
  const TogWant* tw = yellow ? TOG_YEL : TOG_RED;
  for (int r = 0; r < 4; r++) {
    uint8_t exp[256]; memset(exp, 0, sizeof exp);
    int nh = tog_expect(&tn, tw[r].hide, 1u, exp), ns = tog_expect(&tn, tw[r].show, 0u, exp);
    char what[96]; snprintf(what, sizeof what, "toggles: map %u obj %u = %d hidden + %d shown, as the oracle sets", (unsigned)tw[r].map, (unsigned)tw[r].obj, nh, ns);
    bool ok = nh >= 0 && ns >= 0 && tog_call(m, &tn, tw[r].map, tw[r].obj, out, &n, &ret) && ret && tog_match(out, n, exp, nh + ns);
    printf("  [%s] B548-D: map %u obj %u -> n=%u (oracle %d + %d)\n", who, (unsigned)tw[r].map, (unsigned)tw[r].obj, (unsigned)n, nh, ns);
    chk(who, what, ok);
  }
  chk(who, "toggles: Silph 11F Giovanni 46 (Red) / 47 (Yellow) entries, Oak and SS Anne exactly the own toggle on = 1",
      (tog_call(m, &tn, 235, 2, out, &n, &ret), ret && n == (yellow ? 47 : 46)) && (tog_call(m, &tn, 40, 0, out, &n, &ret), ret && n == 1 && out[0].on == 1 && out[0].bit == (yellow ? 43u : 42u))
      && (tog_call(m, &tn, 96, 1, out, &n, &ret), ret && n == 1 && out[0].on == 1 && out[0].bit == (yellow ? 115u : 113u)));
  chk(who, "toggles: a rule-T row (Game Corner rocket) gets none, accepted", (tog_call(m, &tn, 135, 10, out, &n, &ret), ret && n == 0));
  { /* D8: the header rules first. Silph 11F trainers the header names (flag 1924/1925) while the standalone map-script rule says Giovanni's win */
    GbMap1Header h; GbMap1Objects ob; int standalone = 0, got0 = 0;
    chk(who, "toggles: Silph 11F header", rgm1_header(&g, 235, &h) && rgm1_objects(&g, &h, &ob));
    for (uint8_t i = 0; i < ob.nobjs; i++) {
      uint16_t f; uint8_t st, tx = (uint8_t)(ob.obj[i].raw[5] & 0x3Fu); GbMs1 q;
      if (ob.obj[i].kind != GBMAP1_OBJ_TRAINER) continue;
      if (!(rgm1x_trainer_flag(&x, &h, tx, &f) || rgm1x_script_trainer(&x, &h, tx, &f, &st, NULL))) continue;
      if (!rgm1x_mapscript_trainer(&x, &h, i, tx, &loc, &q)) continue;
      standalone++;
      if (rgm1x_ms_related(&x, &h, i, tx, &loc, out, GBREL1_CAP, &n) && n == 0u) got0++;
    }
    printf("  [%s] B548-D: Silph 11F objects the standalone rule misreads: %d, offered nothing: %d\n", who, standalone, got0);
    chk(who, "toggles (D8): the 11F objects the standalone map-script rule would give Giovanni's win (2 Red / 1 Yellow) get n = 0", standalone == (yellow ? 1 : 2) && got0 == standalone);
  }
  { /* D5-D7: synthetic patches of the Silph hide list (the one `ld hl,L; ld a,[hl+]; cp FF; jr z` whose list opens SAFFRON_CITY_1..3); restored after each */
    uint8_t* orig = (uint8_t*)malloc(m->len); int hits = 0; uint32_t ld = 0, lo = 0, len = 0;
    const uint8_t s1[3] = { (uint8_t)tog_id(&tn, "SAFFRON_CITY_1"), (uint8_t)tog_id(&tn, "SAFFRON_CITY_2"), (uint8_t)tog_id(&tn, "SAFFRON_CITY_3") };
    for (uint32_t i = GB_BANK_BYTES; orig && i + 8u < m->len; i++) {
      if (m->buf[i] != 0x21u || m->buf[i + 3] != 0x2Au || m->buf[i + 4] != 0xFEu || m->buf[i + 5] != 0xFFu || m->buf[i + 6] != 0x28u) continue;
      uint32_t ad = (uint32_t)(m->buf[i + 1] | (m->buf[i + 2] << 8));
      if (ad < 0x4000u || ad >= 0x8000u) continue;
      uint32_t off = (i / GB_BANK_BYTES) * GB_BANK_BYTES + ad - 0x4000u;
      if (off + 3u < m->len && !memcmp(m->buf + off, s1, 3)) { hits++; ld = i; lo = off; }
    }
    chk(who, "toggles: the Silph hide loop found once in the ROM", orig && hits == 1);
    if (orig && hits == 1) {
      while (m->buf[lo + len] != 0xFFu && len < 64u) len++;
      memcpy(orig, m->buf, m->len);
      chk(who, "toggles: the list is FF-terminated inside 64 B and holds 38+ ids", m->buf[lo + len] == 0xFFu && len >= 38u);
      m->buf[lo + 3] = 0xF0;                                                                    /* D5: an id past the toggle table */
      chk(who, "toggles (D5): a hide id >= ntog refuses the whole offer", (tog_call(m, &tn, 235, 2, out, &n, &ret), !ret && n == 0));
      memcpy(m->buf, orig, m->len);
      { /* D6: the list copied (plus 0x01 up to byte 70, then an FF: none in the first 64 B) into a zero run of the same bank; the loop's `ld hl` follows it */
        uint32_t bk = (lo / GB_BANK_BYTES) * GB_BANK_BYTES, z = 0, run = 0, at = 0;
        for (uint32_t i = 0; i < GB_BANK_BYTES; i++) { run = m->buf[bk + i] == 0 ? run + 1u : 0u; if (run == 80u) { at = bk + i - 79u; z = 1; break; } }
        chk(who, "toggles (D6): an 80-byte zero run in the list's bank to hold the patched copy", z == 1);
        if (z) {
          memcpy(m->buf + at, orig + lo, len); memset(m->buf + at + len, 0x01, 70u - len); m->buf[at + 70] = 0xFFu;
          uint32_t na = 0x4000u + (at - bk); m->buf[ld + 1] = (uint8_t)na; m->buf[ld + 2] = (uint8_t)(na >> 8);
          (void)tog_call(m, &tn, 235, 2, out, &n, &ret);
          chk(who, "toggles (D6): a list with no FF within 64 B refuses (no overrun)", !ret && n == 0);
          memcpy(m->buf, orig, m->len);
          memcpy(m->buf + at, orig + lo, len); m->buf[at + len] = 0xFFu; m->buf[ld + 1] = (uint8_t)na; m->buf[ld + 2] = (uint8_t)(na >> 8);
          (void)tog_call(m, &tn, 235, 2, out, &n, &ret);
          chk(who, "toggles (D6 control): the same copy with its FF is accepted, same set", ret && n == (yellow ? 47 : 46));
          memcpy(m->buf, orig, m->len);
        }
      }
      { /* B548f3-e: a LITERAL show of a toggle in a map-script walk reads as on = 0 (ms_col_note). The `ret z` show loop whose list holds SAFFRON_CITY_9
         * (in no hide list) is overwritten by `ld a,t; ld [togi],a; ld a,show; call Predef` and a ret. */
        uint8_t shw = 0; for (uint8_t q = 0; q < 16u; q++) if ((loc.show >> q) & 1u) { shw = (uint8_t)(0x10u + q); break; }
        const uint8_t t = (uint8_t)tog_id(&tn, "SAFFRON_CITY_9"); int sh = 0; uint32_t sat = 0;
        for (uint32_t i = GB_BANK_BYTES; i + 8u < m->len; i++) {
          if (m->buf[i] != 0x21u || m->buf[i + 3] != 0x2Au || m->buf[i + 4] != 0xFEu || m->buf[i + 5] != 0xFFu || m->buf[i + 6] != 0xC8u) continue;
          uint32_t ad = (uint32_t)(m->buf[i + 1] | (m->buf[i + 2] << 8));
          if (ad < 0x4000u || ad >= 0x8000u) continue;
          uint32_t off = (i / GB_BANK_BYTES) * GB_BANK_BYTES + ad - 0x4000u;
          for (uint32_t k = 0; k < 64u && off + k < m->len && m->buf[off + k] != 0xFFu; k++) if (m->buf[off + k] == t) { sh++; sat = i; break; }
        }
        chk(who, "toggles (B548f3-e): the show loop holding SAFFRON_CITY_9 found once", sh == 1);
        if (sh == 1) {
          const uint8_t lit[11] = { 0x3E, t, 0xEA, (uint8_t)(loc.togi & 0xFF), (uint8_t)(loc.togi >> 8), 0x3E, shw, 0xCD, (uint8_t)(loc.predef & 0xFF), (uint8_t)(loc.predef >> 8), 0xC9 };
          bool seen = false, pol = true;
          memcpy(m->buf + sat, lit, 11);
          (void)tog_call(m, &tn, 235, 2, out, &n, &ret);
          for (uint8_t i = 0; i < n; i++) if (out[i].bit == t) { seen = true; pol = pol && out[i].on == 0u; }
          chk(who, "toggles (B548f3-e): a literal show of SAFFRON_CITY_9 in the walk is offered as shown (on 0)", ret && seen && pol);
          memcpy(m->buf, orig, m->len);
        }
      }
      m->buf[lo] = (uint8_t)tog_id(&tn, "SAFFRON_CITY_9");                                      /* D7: SAFFRON_CITY_9 = in the show list too */
      chk(who, "toggles (D7): one id in both the hide and the show list refuses", (tog_call(m, &tn, 235, 2, out, &n, &ret), !ret && n == 0));
      memcpy(m->buf, orig, m->len);
      chk(who, "toggles: restored, Silph 11F answers again", (tog_call(m, &tn, 235, 2, out, &n, &ret), ret && n == (yellow ? 47 : 46)));
    }
    free(orig);
  }
  printf("  [%s] B548-D: sizeof GbGive1 %u, GbMsLoc %u, GbMl1 %u, scan totals checked above\n", who, (unsigned)sizeof(GbGive1), (unsigned)sizeof(GbMsLoc), (unsigned)sizeof(GbMl1));
}

#define RA_NFS 7u
static const GbField RA_FLD[RA_NFS] = { GBF_EVENT_FLAGS_BASE, GBF_TOGGLE_OBJ_FLAGS, GBF_HIDDEN_ITEM_FLAGS, GBF_HIDDEN_COIN_FLAGS, GBF_G1_MAP_SCRIPTS, GBF_BADGES, GBF_G1_BEAT_GYM };
static const uint16_t RA_BASE[RA_NFS] = { 0, 2560, 2816, 2928, 2944, 3144, 3152 };
#define RA_XBITS 3160u
static uint8_t g_ra_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], g_ra_org[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], g_ra_scr[GBS_SCRATCH_BYTES];
static int ra_mask_pop(const uint8_t* mk) { int c = 0; for (unsigned i = 0; i < RA_XBITS; i++) c += (mk[i >> 3] >> (i & 7)) & 1; return c; }

/* ---- B548f3-3: the dialog's own logic (g1l_rel_build + the A / B answer + g1l_flip) replayed on the pure cores over the corpus saves ----
 * A model of pdna_gbmaplist1.c, not the file itself (that is tonc-linked): the same calls in the same order, pinned against the source by
 * host_b548f2_sites_test.py. Rows: Oak's Lab rival (40/35), Viridian Giovanni (45), Brock (54/119), Rocket Hideout Giovanni (202), Silph 11F Giovanni (235/1935). */
#define SQ_ROWS 5
typedef struct { const RomGbMap1* g; const RomGbMap1X* x; const GbMl1* L; GbSession* s; GbGame G; bool yellow; uint8_t* mk; const MlRow* row[SQ_ROWS]; const MlRow* tog[SQ_ROWS]; } Sq;
static bool sq_xm(Sq* q, const MlRow* r, bool flip) {
  unsigned k = RA_BASE[ML_ROW_FS(r)] + r->flag; bool v = (q->mk[k >> 3] >> (k & 7)) & 1u;
  if (flip) q->mk[k >> 3] ^= (uint8_t)(1u << (k & 7)); return v;
}
static bool sq_get(Sq* q, const MlRow* r) { return gbfl_get_in(q->s, q->G, RA_FLD[ML_ROW_FS(r)], r->flag); }
/* one flip of row i; all = the answer A. Returns 0 = nothing written (cancelled), 1 = own flip alone, 2 = own flip + the related list. *nout = the list length offered. */
static int sq_flip(Sq* q, int i, bool all, int* nout) {
  const MlRow* r = q->row[i]; GbRel1 e[GBREL1_CAP]; GbRel1Sum sm; uint8_t buf[96]; int n = 0;
  const bool was = sq_get(q, r);
  bool offer = gbml1_row_related(q->g, q->x, q->L, r, buf, e, GBREL1_CAP, &sm);
  if (offer && !was && gbml1_row_battled(q->L, r)) {                                            /* the Oak window guard, as g1l_rel_build */
    uint8_t b = 0;
    if (!gbfl_get_u8_in(q->s, q->G, GBF_G1_MAP_SCRIPTS, 0u, &b) || b != (gbml1_is_yellow(q->g) ? 22u : 18u)) offer = false;
  }
  if (offer) {
    const bool own = sq_xm(q, r, false); uint8_t nw = sm.n;
    if ((was || own) && ML_ROW_FS(r) == GBML1_FS_EVENT && ML_ROW_CLASS(r) == ML_C_STORY && q->tog[i]) {   /* the trainer's own person */
      bool have = false; for (uint8_t j = 0; j < nw; j++) have = have || (e[j].fs == GBREL1_TOG && e[j].bit == q->tog[i]->flag);
      if (!have && nw < GBREL1_CAP) { e[nw].fs = GBREL1_TOG; e[nw].on = 1u; e[nw].bit = q->tog[i]->flag; nw++; }
    }
    n = nw ? gbrel1_keep(q->s, q->G, RA_FLD, RA_BASE, RA_NFS, q->mk, RA_XBITS, e, nw, !was, own) : 0;
    if (n > 0) { bool tog_on = false; for (int j = 0; j < n; j++) tog_on = tog_on || (e[j].fs == GBREL1_TOG && e[j].on); (void)tog_on; }
  }
  bool must = false;
  if (n > 0 && was) for (int j = 0; j < n; j++) if (e[j].fs == GBREL1_TOG && e[j].on) must = true;   /* un-beat that would show hidden people: all or cancel */
  if (nout) *nout = n;
  if (must && !all) return 0;
  (void)gbfl_set_in(q->s, q->G, RA_FLD[ML_ROW_FS(r)], r->flag, !was); (void)sq_xm(q, r, true);
  if (n > 0 && all) { (void)gbrel1_apply(q->s, q->G, RA_FLD, RA_BASE, RA_NFS, q->mk, RA_XBITS, e, (uint8_t)n, !was); return 2; }
  return 1;
}
static uint8_t g_sq_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], g_sq_start[G2_SAVE_SIZE + G2_MAX_RTC_TAIL], g_sq_scr[GBS_SCRATCH_BYTES];
static void rel_seq_cases(const char* who, bool yellow, const RomGbMap1* g, const RomGbMap1X* x, const GbMl1* L) {
  char path[512]; snprintf(path, sizeof path, "%s/%s.sav", ROMS, yellow ? "Yellow" : "Red");
  FILE* f = fopen(path, "rb"); if (!f) { printf("SKIP %s sequences (no save)\n", who); return; }
  uint32_t len = (uint32_t)fread(g_sq_img, 1, sizeof g_sq_img, f); fclose(f);
  memcpy(g_sq_start, g_sq_img, len);
  GbSession s; uint8_t mk[(RA_XBITS + 7) / 8 + 8]; memset(mk, 0, sizeof mk);
  if (gbs_open(&s, g_sq_img, len, g_sq_scr, sizeof g_sq_scr) != GBS_OK) { chk(who, "sequences: the save opens", 0); return; }
  Sq q; memset(&q, 0, sizeof q); q.g = g; q.x = x; q.L = L; q.s = &s; q.G = yellow ? GBF_G_YELLOW : GBF_G_RED; q.yellow = yellow; q.mk = mk;
  static const uint8_t MAPN[SQ_ROWS] = { 40, 45, 54, 202, 235 }; static const uint16_t FLG[SQ_ROWS] = { 35, 0, 119, 0, 1935 };
  int found = 0;
  for (int i = 0; i < SQ_ROWS; i++)
    for (int k = 0; k < L->nrows; k++) {
      const MlRow* r = &L->rows[k];
      if (ML_ROW_LIST(r) == ML_LIST_TRAINERS && ML_ROW_CLASS(r) == ML_C_STORY && ML_ROW_FS(r) == GBML1_FS_EVENT && L->maps[r->map].num == MAPN[i] && (!FLG[i] || r->flag == FLG[i])) { q.row[i] = r; found++; break; }
    }
  chk(who, "sequences: the five rows (Oak, Viridian, Brock, Hideout, Silph) are found", found == SQ_ROWS);
  if (found != SQ_ROWS) return;
  for (int i = 0; i < SQ_ROWS; i++)
    for (int k = 0; k < L->nrows; k++) { const MlRow* p = &L->rows[k]; if (p != q.row[i] && p->map == q.row[i]->map && p->idx == q.row[i]->idx && ML_ROW_FS(p) == GBML1_FS_TOGGLE) { q.tog[i] = p; break; } }
  const int VI = 1, OAK = 0; int nout = 0;
  /* Viridian A, A = identity (the whole image); the leader's person toggle goes hidden 1 -> 0 -> 1 */
  chk(who, "sequences: Viridian Giovanni starts beaten, with his person toggle row found", sq_get(&q, q.row[VI]) && q.tog[VI]);
  bool t0 = sq_get(&q, q.tog[VI]);
  int r1 = sq_flip(&q, VI, true, &nout); bool t1 = sq_get(&q, q.tog[VI]); bool unb = !sq_get(&q, q.row[VI]);
  int r2 = sq_flip(&q, VI, true, &nout); bool t2 = sq_get(&q, q.tog[VI]);
  chk(who, "sequences (F4): Viridian Giovanni's person is hidden 1, then shown 0 by the un-beat with A, then hidden 1 again by the re-beat", t0 && !t1 && t2 && unb && r1 == 2 && r2 == 2);
  chk(who, "sequences (F5): Viridian A, A = identity on the whole save image and the visit's mask is empty", !memcmp(g_sq_img, g_sq_start, len) && ra_mask_pop(mk) == 0);
  /* Oak's Lab: the offer is withheld before the last lab step and given at it */
  { memset(mk, 0, sizeof mk);
    const uint8_t last = yellow ? 22u : 18u, mid = yellow ? 12u : 10u;
    (void)gbfl_set_in(&s, q.G, RA_FLD[ML_ROW_FS(q.row[OAK])], q.row[OAK]->flag, false);          /* un-beaten (the lab before the fight) */
    (void)gbfl_set_in(&s, q.G, GBF_TOGGLE_OBJ_FLAGS, yellow ? 43u : 42u, false);                  /* the rival shown, as before the fight */
    (void)gbfl_put_u8_in(&s, q.G, GBF_G1_MAP_SCRIPTS, 0u, mid);
    int ra = sq_flip(&q, OAK, true, &nout);
    chk(who, "sequences (F1): Oak's Lab before the last step: no offer (n 0), the flip is the own bit alone", ra == 1 && nout == 0);
    (void)gbfl_set_in(&s, q.G, RA_FLD[ML_ROW_FS(q.row[OAK])], q.row[OAK]->flag, false); memset(mk, 0, sizeof mk);
    (void)gbfl_set_in(&s, q.G, GBF_TOGGLE_OBJ_FLAGS, yellow ? 43u : 42u, false);
    (void)gbfl_put_u8_in(&s, q.G, GBF_G1_MAP_SCRIPTS, 0u, last);
    ra = sq_flip(&q, OAK, true, &nout);
    chk(who, "sequences (F1): Oak's Lab at the last step: the offer is made (his own toggle, n 1) and A applies it", ra == 2 && nout == 1);
    memcpy(g_sq_img, g_sq_start, len); memset(mk, 0, sizeof mk);
  }
  /* every sequence of 2 flips of one row, each answered A or B, from the corpus save and from the same save with all five rows un-beaten */
  for (int st = 0; st < 2; st++) {
    memcpy(g_sq_img, g_sq_start, len); memset(mk, 0, sizeof mk);
    if (st == 1) { for (int i = 0; i < SQ_ROWS; i++) (void)sq_flip(&q, i, true, &nout); memset(mk, 0, sizeof mk); }
    static uint8_t base[G2_SAVE_SIZE + G2_MAX_RTC_TAIL]; memcpy(base, g_sq_img, len);
    int total = 0, bad = 0; char lst[160]; lst[0] = 0;
    for (int i = 0; i < SQ_ROWS; i++) for (int c = 0; c < 4; c++) {
      memcpy(g_sq_img, base, len); memset(mk, 0, sizeof mk);
      (void)sq_flip(&q, i, (c & 1) != 0, &nout); (void)sq_flip(&q, i, (c & 2) != 0, &nout);
      total++;
      if (memcmp(g_sq_img, base, len)) { bad++; size_t l = strlen(lst); if (l < 140) snprintf(lst + l, sizeof lst - l, " %d%c%c", i, (c & 1) ? 'A' : 'B', (c & 2) ? 'A' : 'B'); }
    }
    printf("  [%s] B548f3-3: start %d: %d same-row 2-flip sequences, %d not the identity:%s\n", who, st, total, bad, lst);
    /* the known list: AA and BB are the identity on every row; the only others are A then B and B then A (the B answer moves its own bit alone, by design) */
    chk(who, st == 0 ? "sequences (F5): from the corpus save every AA and BB is the identity; the known non-inverse list is AB and BA on the 5 rows (10)" : "sequences (F5): from the all-un-beaten save every AA and BB is the identity; the known non-inverse list is AB on the 5 rows (5)",
        total == 20 && bad == (st == 0 ? 10 : 5) && !strcmp(lst, st == 0 ? " 0AB 0BA 1AB 1BA 2AB 2BA 3AB 3BA 4AB 4BA" : " 0AB 1AB 2AB 3AB 4AB"));
  }
  memcpy(g_sq_img, g_sq_start, len);
}

static void rel_apply_cases(const char* who, const GbRel1* e, uint8_t n) {
  char path[512]; snprintf(path, sizeof path, "%s/Red.sav", ROMS);
  FILE* f = fopen(path, "rb");
  if (!f || n < 4) { if (f) fclose(f); printf("SKIP %s apply (no Red.sav)\n", who); return; }
  uint32_t len = (uint32_t)fread(g_ra_img, 1, sizeof g_ra_img, f); fclose(f);
  GbSession s; uint8_t mk[(RA_XBITS + 7) / 8 + 8]; memset(mk, 0, sizeof mk);
  if (gbs_open(&s, g_ra_img, len, g_ra_scr, sizeof g_ra_scr) != GBS_OK) { chk(who, "apply: Red.sav opens", 0); return; }
  const GbGame G = GBF_G_RED;
  /* every bit set directly (the mask stays clean) */
  bool all = true;
  for (uint8_t i = 0; i < n; i++) all = all && gbfl_set_in(&s, G, RA_FLD[e[i].fs], e[i].bit, true) == GBS_OK;
  chk(who, "apply: the list's bits set directly (event, badge, gym)", all && ra_mask_pop(mk) == 0);
  bool ap = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, false);
  bool clr = true, keys = true;
  for (uint8_t i = 0; i < n; i++) { clr = clr && !gbfl_get_in(&s, G, RA_FLD[e[i].fs], e[i].bit); unsigned k = RA_BASE[e[i].fs] + e[i].bit; keys = keys && ((mk[k >> 3] >> (k & 7)) & 1); }
  chk(who, "apply: Blaine un-beat clears every bit and the mask holds exactly those keys", ap && clr && keys && ra_mask_pop(mk) == n);
  chk(who, "apply: the same call again changes nothing (all at target: no write, mask unchanged)", gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, false) && ra_mask_pop(mk) == n);
  chk(who, "apply: beat sets them back and the mask cancels", gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, true) && ra_mask_pop(mk) == 0);
  /* C4: one bit already at the target keeps its mask bit clear */
  memset(mk, 0, sizeof mk);
  (void)gbfl_set_in(&s, G, RA_FLD[e[3].fs], e[3].bit, false);
  chk(who, "apply (C4): a pre-cleared bit gets no mask bit and the rest do", gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, false) && ra_mask_pop(mk) == n - 1
      && !((mk[(RA_BASE[e[3].fs] + e[3].bit) >> 3] >> ((RA_BASE[e[3].fs] + e[3].bit) & 7)) & 1));
  /* C5: the third entry fails -> everything as before */
  for (uint8_t i = 0; i < n; i++) (void)gbfl_set_in(&s, G, RA_FLD[e[i].fs], e[i].bit, false);
  memset(mk, 0, sizeof mk); memcpy(g_ra_org, g_ra_img, len);
  GbRel1 bad[GBREL1_CAP]; memcpy(bad, e, sizeof bad); bad[2].fs = GBREL1_EV; bad[2].bit = 3000; bad[2].on = 1;
  bool r5 = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, bad, n, true);
  chk(who, "apply (C5): a failure on the 3rd entry undoes the first two: every bit, every mask byte, the whole image as before", !r5 && ra_mask_pop(mk) == 0 && memcmp(g_ra_img, g_ra_org, len) == 0);
  chk(who, "apply: an entry beyond the mask (fs 9) refuses, nothing changes", !gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, (GbRel1[]){ { 9, 1, 0 } }, 1, true) && memcmp(g_ra_img, g_ra_org, len) == 0);
  /* B548f2-F2: the honest list (gbrel1_keep) and the per-visit undo. Start: every entry at its pre-win value, then trainer X (the first on = 1 entry)
   * already beaten and one "res" entry (the first on = 0 entry, like event 1312) already clear. */
  {
    GbRel1 ee[GBREL1_CAP]; memset(ee, 0, sizeof ee); memcpy(ee, e, n * sizeof *e);
    ee[n].fs = GBREL1_EV; ee[n].on = 0; ee[n].bit = 1312;                  /* Blaine's list has no res entry: add event 1312 (the game clears it on a win) */
    e = ee; n = (uint8_t)(n + 1u);
    int ix = -1, ir = -1;
    for (uint8_t i = 0; i < n; i++) { if (e[i].on && ix < 0) ix = i; if (!e[i].on && ir < 0) ir = i; }
    if (ix < 0 || ir < 0) { chk(who, "F2: the list has an on = 1 and an on = 0 entry", 0); return; }
    memset(mk, 0, sizeof mk);
    for (uint8_t i = 0; i < n; i++) (void)gbfl_set_in(&s, G, RA_FLD[e[i].fs], e[i].bit, e[i].on == 0u);   /* unbeaten: on=1 clear, on=0 set */
    (void)gbfl_set_in(&s, G, RA_FLD[e[ix].fs], e[ix].bit, true);           /* X already beaten */
    (void)gbfl_set_in(&s, G, RA_FLD[e[ir].fs], e[ir].bit, false);          /* the res entry already clear */
    GbRel1 w[GBREL1_CAP]; memcpy(w, e, sizeof w);
    uint8_t kb = gbrel1_keep(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w, n, true, false);
    chk(who, "F2: the beat list keeps exactly the entries not yet at their target (n - 2: X and the clear res entry dropped)", kb == n - 2);
    bool ok = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w, kb, true);
    chk(who, "F2: the dialog count equals the flags the beat changed (count = kept = mask bits)", ok && ra_mask_pop(mk) == kb);
    GbRel1 w2[GBREL1_CAP]; memcpy(w2, e, sizeof w2);
    chk(who, "F2: after the beat a second beat offers nothing (0 changes = no ask)", gbrel1_keep(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, n, true, false) == 0);
    memcpy(w2, e, sizeof w2);
    uint8_t ku = gbrel1_keep(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, n, false, true);   /* un-beat in the same visit: masked only */
    chk(who, "F2b: the same-visit un-beat keeps only what the beat changed (n - 2)", ku == n - 2);
    ok = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, ku, false);
    chk(who, "F2b: beat then un-beat in one visit: X stays beaten, the clear res entry stays clear, the mask is empty again",
        ok && ra_mask_pop(mk) == 0 && gbfl_get_in(&s, G, RA_FLD[e[ix].fs], e[ix].bit) && !gbfl_get_in(&s, G, RA_FLD[e[ir].fs], e[ir].bit));
    /* cross-visit: the mask is empty (a new visit); the beat stays in the save. The un-beat is the honest list of (a) alone. */
    (void)gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w, kb, true); memset(mk, 0, sizeof mk);
    memcpy(w2, e, sizeof w2);
    uint8_t kc = gbrel1_keep(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, n, false, false);
    chk(who, "F2a: a cross-visit un-beat's count is the flags that change (every entry now at its beat value: n)", kc == n);
    (void)gbfl_set_in(&s, G, RA_FLD[e[ix].fs], e[ix].bit, false);        /* one entry already back to its un-beat value */
    memcpy(w2, e, sizeof w2);
    kc = gbrel1_keep(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, n, false, false);
    ok = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, kc, false);
    chk(who, "F2a: the count equals the changed flags when one already matches (n - 1)", ok && kc == n - 1 && ra_mask_pop(mk) == kc);
    chk(who, "F2: gbrel1_keep refuses NULL / an oversize list with 0", gbrel1_keep(NULL, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, n, true, false) == 0
        && gbrel1_keep(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, w2, GBREL1_CAP + 1u, true, false) == 0);
    /* F4(ii): the header says "change" only when the list mixes set and clear */
    char ln[GBREL1_LINES][GBREL1_LINE_LEN];
    GbRel1Sum mix; memset(&mix, 0, sizeof mix); mix.n = 3; mix.other = 2; mix.res = 1;
    (void)gbrel1_lines(&mix, false, ln); bool m1 = strstr(ln[0], "Change") != NULL;
    GbRel1Sum pure; memset(&pure, 0, sizeof pure); pure.n = 3; pure.other = 3;
    (void)gbrel1_lines(&pure, true, ln); bool p1 = strstr(ln[0], "set") && !strstr(ln[0], "Change");
    (void)gbrel1_lines(&pure, false, ln); bool p2 = strstr(ln[0], "clear") && !strstr(ln[0], "Change");
    GbRel1Sum tg; memset(&tg, 0, sizeof tg); tg.n = 3; tg.tog_on = 2; tg.tog_off = 1;
    (void)gbrel1_lines(&tg, true, ln); bool t1 = strstr(ln[0], "Change") != NULL;
    chk(who, "F4: the header reads 'change' for a mixed list (res + others; hides + shows) and set / clear for a pure one", m1 && p1 && p2 && t1);
  }
}

/* B548-D: the Silph offer written into the Yellow / Red save as a session: polarity (D4) and skip-unchanged. The corpus saves are after the win
 * (hides set, shows clear). The keys are the mask slots base[fs] + bit. */
static void ms_session_cases(const char* who, bool yellow, const GbRel1* e, uint8_t n, const GbRel1Sum* sm) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, yellow ? "Yellow.sav" : "Red.sav");
  FILE* f = fopen(path, "rb");
  if (!f || n < 40) { if (f) fclose(f); printf("SKIP %s ms session (no save)\n", who); return; }
  uint32_t len = (uint32_t)fread(g_ra_img, 1, sizeof g_ra_img, f); fclose(f);
  GbSession s; uint8_t mk[(RA_XBITS + 7) / 8 + 8]; memset(mk, 0, sizeof mk);
  if (gbs_open(&s, g_ra_img, len, g_ra_scr, sizeof g_ra_scr) != GBS_OK) { chk(who, "ms session: save opens", 0); return; }
  const GbGame G = yellow ? GBF_G_YELLOW : GBF_G_RED;
  bool after = true; int hides = 0, shows = 0;
  for (uint8_t i = 0; i < n; i++) { bool v = gbfl_get_in(&s, G, RA_FLD[e[i].fs], e[i].bit); after = after && (v == (e[i].on != 0)); if (e[i].on) hides++; else shows++; }
  chk(who, "ms session: the corpus save is after the win (every hide bit set, every show bit clear)", after && hides == sm->tog_on && shows == sm->tog_off);
  bool ap = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, false);
  bool pol = true, keys = true;
  for (uint8_t i = 0; i < n; i++) { pol = pol && gbfl_get_in(&s, G, RA_FLD[e[i].fs], e[i].bit) == (e[i].on == 0); unsigned k = RA_BASE[e[i].fs] + e[i].bit; keys = keys && ((mk[k >> 3] >> (k & 7)) & 1); }
  chk(who, "ms session (D4): un-beat sets every shown-object bit to 1 and clears every hide bit to 0; all keys in the mask", ap && pol && keys && ra_mask_pop(mk) == n);
  chk(who, "ms session: beat again puts the hides back to 1 and the shows to 0, and the mask cancels", gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, true) && ra_mask_pop(mk) == 0);
  /* one hide already cleared, one show already set: no write, no mask bit, the rest still applied */
  memset(mk, 0, sizeof mk);
  int ih = -1, is = -1;
  for (uint8_t i = 0; i < n; i++) { if (e[i].on && ih < 0) ih = i; if (!e[i].on && is < 0) is = i; }
  (void)gbfl_set_in(&s, G, RA_FLD[e[ih].fs], e[ih].bit, false);
  (void)gbfl_set_in(&s, G, RA_FLD[e[is].fs], e[is].bit, true);
  bool ap2 = gbrel1_apply(&s, G, RA_FLD, RA_BASE, RA_NFS, mk, RA_XBITS, e, n, false);
  unsigned kh = RA_BASE[e[ih].fs] + e[ih].bit, ks = RA_BASE[e[is].fs] + e[is].bit;
  chk(who, "ms session: a hide already 0 and a show already 1 keep their mask bits clear; n - 2 keys", ap2 && ra_mask_pop(mk) == n - 2 && !((mk[kh >> 3] >> (kh & 7)) & 1) && !((mk[ks >> 3] >> (ks & 7)) & 1));
}

static void test_game(const Want* w) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, w->file);
  Mem m = load_file(path);
  if (!m.buf) { printf("SKIP (no %s)\n", path); return; }
  g_ran++;
  const char* who = w->file;
  GbMl1 L; RomGbMap1 g; RomGbMap1X x;
  const bool yellow = strcmp(w->file, "Yellow.gb") == 0;
  int n = scan(&m, &L, &g, &x, yellow);
  chk(who, "gbml1_is_yellow tells the two ROMs apart (the map-table length)", gbml1_is_yellow(&g) == yellow && !gbml1_is_yellow(NULL));
  chk(who, "scan ok", n > 0);
  Got t = tally(&L);
  chk(who, "row count = sum of the lists", n == t.nrows && n == w->items + w->hidden + w->people + w->trainers);
  chk(who, "maps", t.maps == w->maps);
  { /* B533 C1: the panel lends no less than GBML1_PANEL_MIN_CAP (compile-pinned in pdna_gbmap.c); the whole scan must fit it with the This-map extras */
    static uint8_t panel_arena[GBML1_PANEL_MIN_CAP + 64u] __attribute__((aligned(4)));
    GbMl1 P; RomGbMap1 g2; RomGbMap1X x2;
    chk(who, "layout at the panel floor (less the 395 B touched mask and the 384 B related-flags scratch the panel carves off first)", gbml1_layout(&P, panel_arena, GBML1_PANEL_MIN_CAP - GBML1_XMASK_BYTES - GBML1_REL_BYTES));
    gbml1_set_game(&P, yellow);
    bool op = rgm1_open(&g2, rd_mem, (void*)&m, m.len, g_scratch, sizeof g_scratch) && rgm1x_open(&x2, &g2, g_scratch, sizeof g_scratch);
    int np = op ? gbml1_scan(&g2, &x2, &P, NULL, NULL) : -2;
    chk(who, "the scan fits the panel floor with room for the This-map extras", np == n && P.rowcap >= P.nrows + ML_EXTRAS_MAX);
  }
  chk(who, "items", t.items == w->items && gbml1_count(&L, ML_LIST_ITEMS) == w->items);
  chk(who, "hidden", t.hidden == w->hidden && gbml1_count(&L, ML_LIST_HIDDEN) == w->hidden);
  chk(who, "hidden items (region 2) and coins (region 3)", t.hitems == w->hitems && t.hcoins == w->hcoins);
  chk(who, "people", t.people == w->people && gbml1_count(&L, ML_LIST_PEOPLE) == w->people);
  chk(who, "people that are a trainer's own hide flag", t.people_tr == w->people_tr);
  chk(who, "trainers", t.trainers == w->trainers && gbml1_count(&L, ML_LIST_TRAINERS) == w->trainers);
  chk(who, "trainers located", t.located == w->located);
  chk(who, "trainers unknown", t.unknown == w->unknown && gbml1_count_unknown(&L, ML_LIST_TRAINERS) == w->unknown);
  chk(who, "nothing dropped out of its region", L.flag_oob == 0);
  printf("  [%s] rows %d maps %d items %d hidden %d (items %d coins %d) people %d (trainer toggles %d) trainers %d (located %d unknown %d)\n",
         who, n, t.maps, t.items, t.hidden, t.hitems, t.hcoins, t.people, t.people_tr, t.trainers, t.located, t.unknown);

  /* row invariants + an independent brute-force recount of `shared` */
  int bad_region = 0, bad_flag = 0, bad_shared = 0, bad_unknown = 0, bad_class = 0, bad_map = 0;
  for (int i = 0; i < L.nrows; i++) {
    const MlRow* r = &L.rows[i];
    unsigned fs = ML_ROW_FS(r), list = (unsigned)ML_ROW_LIST(r);
    { int c = ML_ROW_CLASS(r);   /* B533-A: the allowed classes per list: trainers PLAIN/STORY (STORY only with a located flag), People PLAIN/OBJECT, the rest PLAIN */
      bool ok = c == ML_C_PLAIN || (list == ML_LIST_TRAINERS && c == ML_C_STORY && (fs == GBML1_FS_EVENT || fs == GBML1_FS_TOGGLE || fs == GBML1_FS_STATE)) || (list == ML_LIST_PEOPLE && c == ML_C_OBJECT);
      if (!ok) bad_class++; }
    if (r->map >= L.nmaps) bad_map++;
    if (list == ML_LIST_ITEMS && fs != GBML1_FS_TOGGLE) bad_region++;
    if (list == ML_LIST_PEOPLE && fs != GBML1_FS_TOGGLE) bad_region++;
    if (list == ML_LIST_HIDDEN && fs != GBML1_FS_HIDDEN_ITEM && fs != GBML1_FS_HIDDEN_COIN) bad_region++;
    if (list == ML_LIST_TRAINERS && fs != GBML1_FS_EVENT && fs != GBML1_FS_TOGGLE && fs != GBML1_FS_STATE && fs != GBML1_FS_UNKNOWN) bad_region++;
    if (fs == GBML1_FS_UNKNOWN) { if (r->flag != 0) bad_unknown++; if (r->shared != 0) bad_shared++; continue; }
    if (fs == GBML1_FS_STATE) { if ((r->flag & 0xFFu) >= 200u || (r->flag >> 8) == 0u) bad_flag++; continue; }   /* B548-B: byte index | value << 8 */
    unsigned lim = fs == GBML1_FS_EVENT ? 2560u : fs == GBML1_FS_TOGGLE ? 256u : fs == GBML1_FS_HIDDEN_ITEM ? 112u : 16u;
    if (r->flag >= lim) bad_flag++;
    int same = 0;
    for (int j = 0; j < L.nrows; j++) if (j != i && ML_ROW_FS(&L.rows[j]) == fs && L.rows[j].flag == r->flag) same++;
    if (r->shared != (uint8_t)(same > 255 ? 255 : same)) bad_shared++;
  }
  /* B509: the People group rides in spare (never in pack bits 5-7: that is the flag region), from the object's own sprite
   * byte through og_group, re-read here independently; the other lists keep spare 0; boulders are Trees */
  {
    int gc[OG_GROUPS] = { 0 }, bad_grp = 0, bad_spare0 = 0, bad_fs = 0, boulders = 0, boulders_trees = 0, nonpeople_grp = 0;
    const int tab = yellow ? OG_T_YELLOW : OG_T_RB;
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) { if (r->spare) bad_spare0++; continue; }
      GbMap1Header h; GbMap1Objects ob;
      int want = (rgm1_header(&g, L.maps[r->map].num, &h) && rgm1_objects(&g, &h, &ob) && r->idx < ob.nobjs) ? og_group(tab, ob.obj[r->idx].raw[0], false) : -1;
      if (want != GBML1_ROW_GROUP(r)) bad_grp++;
      if (ML_ROW_FS(r) != GBML1_FS_TOGGLE) bad_fs++;                 /* the group left the flag region alone */
      if (GBML1_ROW_GROUP(r) < OG_GROUPS) gc[GBML1_ROW_GROUP(r)]++;
      if (want >= 0 && ob.obj[r->idx].raw[0] == (yellow ? 0x49 : 0x3F)) { boulders++; if (GBML1_ROW_GROUP(r) == OG_TREES) boulders_trees++; }
      if (GBML1_ROW_GROUP(r) != OG_PEOPLE) nonpeople_grp++;
    }
    printf("  [%s] people groups: people %d pokemon %d trees %d dolls %d other %d (boulders %d)\n", who, gc[0], gc[1], gc[2], gc[3], gc[4], boulders);
    chk(who, "every People row's spare == og_group(its sprite)", bad_grp == 0);
    chk(who, "a People row's flag region stays FS_TOGGLE whatever its group", bad_fs == 0 && nonpeople_grp > 0);
    chk(who, "non-People rows keep spare 0", bad_spare0 == 0);
    chk(who, "boulders are Trees, not People", boulders > 0 && boulders == boulders_trees);
    chk(who, "count_kind adds up", gbml1_count_kind(&L, ML_LIST_PEOPLE, 0) == w->people &&
        gbml1_count_kind(&L, ML_LIST_PEOPLE, 1) + gbml1_count_kind(&L, ML_LIST_PEOPLE, 2) + gbml1_count_kind(&L, ML_LIST_PEOPLE, 3) +
        gbml1_count_kind(&L, ML_LIST_PEOPLE, 4) + gbml1_count_kind(&L, ML_LIST_PEOPLE, 5) == w->people);
    for (int k = 0; k < OG_GROUPS; k++) chk(who, "group count == pin", gc[k] == w->grp[k]);
  }
  /* B513-N: every People row keeps its sprite (bit 8 | the object's own byte, re-read independently), so the list prints a role
   * name instead of "Person N"; the Viridian City rows are recorded below. */
  {
    int bad_pid = 0, noname = 0, viridian = 0, viridian_named = 0;
    const int tab = yellow ? OG_T_YELLOW : OG_T_RB;
    char nm[32];
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      if (ML_ROW_LIST(r) != ML_LIST_PEOPLE) continue;
      GbMap1Header h; GbMap1Objects ob;
      if (!(rgm1_header(&g, L.maps[r->map].num, &h) && rgm1_objects(&g, &h, &ob) && r->idx < ob.nobjs)) { bad_pid++; continue; }
      if (r->id != (uint16_t)(0x100u | ob.obj[r->idx].raw[0])) bad_pid++;
      const bool ok = or_gb_person_name(tab, &L.maps[r->map], r, nm, sizeof nm);
      if (!ok) { noname++; printf("  [%s] no role: map %u obj %u sprite %02X\n", who, (unsigned)L.maps[r->map].num, (unsigned)r->idx, (unsigned)ob.obj[r->idx].raw[0]); }
      if (L.maps[r->map].num == 1) { viridian++; if (ok) viridian_named++; printf("  [%s] Viridian People row obj %u sprite %02X -> '%s'\n", who, (unsigned)r->idx, (unsigned)ob.obj[r->idx].raw[0], ok ? nm : "(Person N)"); }
    }
    printf("  [%s] people rows without a role name %d; Viridian rows %d (named %d)\n", who, noname, viridian, viridian_named);
    chk(who, "every People row's id == 0x100 | its object's sprite byte", bad_pid == 0);
    chk(who, "Viridian City People rows all print a role name", viridian > 0 && viridian == viridian_named);
  }
  chk(who, "regions per list", bad_region == 0);
  chk(who, "flags inside their region", bad_flag == 0);
  chk(who, "unknown trainers carry flag 0 and shared 0", bad_unknown == 0);
  chk(who, "shared = the other rows with the same region+flag", bad_shared == 0);
  chk(who, "class allowed per list (B533-A), map index in the table", bad_class == 0 && bad_map == 0);
  /* B533-A: the story classes. STORY trainers = the script trainers (gym leaders, Giovanni x2, the Cerulean thief, the Mt Moon nerd), flags
   * re-checked against the decomp's EVENT_BEAT_* constants; OBJECT = a People row that shows the ball sprite. */
  {
    static Oracle bo;
    static const char* const BEAT[20] = { "EVENT_BEAT_BROCK", "EVENT_BEAT_MISTY", "EVENT_BEAT_LT_SURGE", "EVENT_BEAT_ERIKA", "EVENT_BEAT_KOGA", "EVENT_BEAT_SABRINA",
      "EVENT_BEAT_VIRIDIAN_GYM_GIOVANNI", "EVENT_BEAT_ROCKET_HIDEOUT_GIOVANNI", "EVENT_BEAT_CERULEAN_ROCKET_THIEF", "EVENT_BEAT_MT_MOON_EXIT_SUPER_NERD",
      "EVENT_BEAT_BLAINE", "EVENT_BEAT_CINNABAR_GYM_TRAINER_0", "EVENT_BEAT_CINNABAR_GYM_TRAINER_1", "EVENT_BEAT_CINNABAR_GYM_TRAINER_2",
      "EVENT_BEAT_CINNABAR_GYM_TRAINER_3", "EVENT_BEAT_CINNABAR_GYM_TRAINER_4", "EVENT_BEAT_CINNABAR_GYM_TRAINER_5", "EVENT_BEAT_CINNABAR_GYM_TRAINER_6",
      "EVENT_BEAT_KARATE_MASTER", "EVENT_BEAT_ROUTE24_ROCKET" };   /* B548-A: the ten the extended rule adds (rules a-f) */
    int nms = 0, story = 0, objects = 0, bad_story = 0, seen[20] = { 0 }, bad_obj = 0, balls = 0, bad_ball = 0;
    const bool have_o = oracle_load(w->oracle, "EVENT_BEAT_", &bo);
    for (int i = 0; i < L.nrows; i++) {
      const MlRow* r = &L.rows[i];
      int cls = ML_ROW_CLASS(r);
      GbMap1Header h; GbMap1Objects ob;
      bool have = rgm1_header(&g, L.maps[r->map].num, &h) && rgm1_objects(&g, &h, &ob) && r->idx < ob.nobjs;
      if (ML_ROW_LIST(r) == ML_LIST_TRAINERS && cls == ML_C_STORY) {
        story++;
        uint16_t f; uint8_t st;
        const uint8_t tx = have ? (uint8_t)(ob.obj[r->idx].raw[5] & 0x3Fu) : 0;
        GbMs1 mq;
        const bool sc = have && rgm1x_script_trainer(&x, &h, tx, &f, &st, NULL) && f == r->flag && st && !rgm1x_trainer_flag(&x, &h, tx, &f);
        const bool ms = have && !sc && rgm1x_mapscript_trainer(&x, &h, r->idx, tx, &L.ms, &mq) && mq.flag == r->flag
                        && (unsigned)(mq.kind == GBMS1_S ? GBML1_FS_STATE : mq.kind == GBMS1_T ? GBML1_FS_TOGGLE : GBML1_FS_EVENT) == ML_ROW_FS(r);   /* B548-B: rules G / S / T */
        if (!sc && !ms) bad_story++;
        if (ms) nms++;
        const char* nm = (have_o && ML_ROW_FS(r) == GBML1_FS_EVENT) ? oracle_name(&bo, r->flag) : NULL;
        for (int k = 0; k < 20 && nm; k++) if (!strcmp(nm, BEAT[k])) seen[k]++;
      }
      if (ML_ROW_LIST(r) == ML_LIST_PEOPLE) {
        bool ball = have && (uint8_t)r->id == w->ball && ob.obj[r->idx].raw[0] == w->ball;
        if (ball) balls++;
        if (cls == ML_C_OBJECT) objects++;
        if ((cls == ML_C_OBJECT) != ball) bad_obj++;
      }
    }
    int all10 = have_o;
    for (int k = 0; k < 20; k++) if (seen[k] != 1) all10 = 0;
    /* the ball vote re-derived here: every real item ball in the game shows w->ball */
    for (uint32_t id = 0; id < g.num_maps && id < 256u; id++) {
      GbMap1Header h; GbMap1Objects ob;
      if (!rgm1_header(&g, (uint8_t)id, &h) || !rgm1_objects(&g, &h, &ob)) continue;
      for (uint8_t k = 0; k < ob.nobjs; k++) if (ob.obj[k].kind == GBMAP1_OBJ_ITEM && ob.obj[k].raw[6] != 0 && ob.obj[k].raw[0] != w->ball) bad_ball++;
    }
    printf("  [%s] B533-A: STORY trainers %d, OBJECT people %d (ball sprite 0x%02X rows %d)\n", who, story, objects, (unsigned)w->ball, balls);
    /* B548-B: the four map-script trainers, flags by NAME from the decomp's tables (event, toggle, sym labels) */
    {
      static Oracle ob2, ev2; int okn = 0;
      char pth[512]; int syg = -1, sys = -1;
      const bool have_e = oracle_load(w->oracle, "EVENT_B", &ev2);   /* EVENT_BATTLED_* and EVENT_BEAT_* both start EVENT_B */
      (void)ob2;
      snprintf(pth, sizeof pth, "assets/upstream/%s/symbols/%s.sym", w->oracle, w->oracle);
      FILE* sf = fopen(pth, "r");
      if (sf) { char ln[200]; while (fgets(ln, sizeof ln, sf)) { unsigned a; char nmx[100];
          if (sscanf(ln, "00:%x %99s", &a, nmx) == 2) { if (!strcmp(nmx, "wGameProgressFlags")) syg = (int)a; else if (!strcmp(nmx, "wSSAnne2FCurScript")) sys = (int)a; } }
        fclose(sf); }
      int tgl = -1;
      snprintf(pth, sizeof pth, "assets/upstream/%s/constants/toggle_constants.asm", w->oracle);
      FILE* tf = fopen(pth, "r");
      if (tf) { char ln[200]; while (fgets(ln, sizeof ln, tf)) { char* q = strstr(ln, "const TOGGLE_GAME_CORNER_ROCKET"); char* c = q ? strchr(q, ';') : NULL; if (c) tgl = (int)strtol(c + 1, NULL, 16); } fclose(tf); }
      int oak = -1, sil = -1;
      for (int k = 0; have_e && k < ev2.n; k++) { if (!strcmp(ev2.name[k], "EVENT_BATTLED_RIVAL_IN_OAKS_LAB")) oak = ev2.flag[k]; if (!strcmp(ev2.name[k], "EVENT_BEAT_SILPH_CO_GIOVANNI")) sil = ev2.flag[k]; }
      for (int i = 0; i < L.nrows; i++) {
        const MlRow* r = &L.rows[i];
        if (ML_ROW_LIST(r) != ML_LIST_TRAINERS) continue;
        unsigned mn = L.maps[r->map].num;
        if (mn == 40 && r->idx == 0 && ML_ROW_FS(r) == GBML1_FS_EVENT && (int)r->flag == oak && oak > 0) okn++;      /* Oak's Lab rival: BATTLED, shown beaten (Guy 2026-12-21) */
        if (mn == 235 && r->idx == 2 && ML_ROW_FS(r) == GBML1_FS_EVENT && (int)r->flag == sil && sil > 0) okn++;
        /* SS Anne 2F rival: SSAnne2FNoopScript is entry 4 of SSAnne2F_ScriptPointers (decomp scripts/SSAnne2F.asm) */
        if (mn == 96 && r->idx == 1 && ML_ROW_FS(r) == GBML1_FS_STATE && syg > 0 && sys > syg && (int)(r->flag & 0xFFu) == sys - syg && (r->flag >> 8) == 4u) okn++;
        if (mn == 135 && r->idx == 10 && ML_ROW_FS(r) == GBML1_FS_TOGGLE && (int)r->flag == tgl && tgl > 0) okn++;
      }
      printf("  [%s] B548-B: oak %d silph %d toggle %d sym delta %d, named rows %d, map-script rows %d\n", who, oak, sil, tgl, sys - syg, okn, nms);
      chk(who, "the four map-script trainers (Oak's Lab rival = battled, Silph Giovanni, SS Anne rival byte 4, Game Corner rocket toggle) carry the decomp's flags by name", okn == 4 && nms == 4 && sys - syg == 117);
    }
    { /* B548-C1: the STATE row's byte against its flag (SS Anne: byte 117, value 4); a mid-cutscene byte is "?" and refuses the switch */
      const uint16_t fl = (uint16_t)(117u | (4u << 8));
      chk(who, "state byte 0 = not beaten, 4 = beaten", gbml1_state_read(fl, 0) == 0 && gbml1_state_read(fl, 4) == 1);
      chk(who, "state byte 2 (cutscene mid-way) = '?' (-1), also 1, 3, 5 and 0xFF", gbml1_state_read(fl, 2) == -1 && gbml1_state_read(fl, 1) == -1 && gbml1_state_read(fl, 3) == -1 && gbml1_state_read(fl, 5) == -1 && gbml1_state_read(fl, 0xFF) == -1);
      chk(who, "a flag with no value (never made by add_row) is '?' for every byte", gbml1_state_read(117u, 0) == -1 && gbml1_state_read(117u, 4) == -1);
    }
    chk(who, "STORY trainers pinned (20 script trainers + the 4 map-script ones), each re-walks with its own flag and is not a header trainer", story == w->story && bad_story == 0);
    chk(who, "the 20 STORY flags are the decomp's EVENT_BEAT_* of the 10 B533 trainers plus Blaine, Cinnabar quiz 0-6, the karate master, Route 24 Rocket, once each", all10);
    chk(who, "OBJECT people pinned; a People row is OBJECT iff its sprite is the ball", objects == w->objects && bad_obj == 0 && balls == objects);
    chk(who, "every real item ball shows the one ball sprite (the whole-game vote has no conflict)", bad_ball == 0);
  }
  {
    int prev = -1, up = 1, g0 = 1;
    for (int i = 0; i < L.nmaps; i++) { if ((int)L.maps[i].num <= prev) up = 0; prev = L.maps[i].num; if (L.maps[i].group != 0 || L.maps[i].section != 0) g0 = 0; }
    chk(who, "map table: ascending ids, group 0", up && g0);
    int has62 = 0, has69 = 0;
    for (int i = 0; i < L.nmaps; i++) { if (L.maps[i].num == 62) has62 = 1; if (L.maps[i].num == 69) has69 = 1; }
    chk(who, "an alias id keeps the lowest id only", has62 && !has69);
  }
  {
    int ok = 1;
    for (uint32_t i = 0; i < ML_MASK_BYTES; i++) if (L.mask[i]) ok = 0;
    chk(who, "mask zeroed", ok);
  }

  /* B509-L2: this map's extras: a toggle-less object that is no trainer and no real item ball -> a FIXED row, region UNKNOWN, flag 0 */
  {
    int total = 0, bad = 0, more_all = 0, nrows0 = (int)L.nrows, ngift = 0, kc[13] = { 0 }, bad_gift = 0, r1_ok = 0, hm_ok = 0;
    uint32_t xh = 2166136261u;
    for (int mi = 0; mi < (int)L.nmaps; mi++) {
      int more = -1, ne = gbml1_map_extras(&g, &x, &L, mi, &more);
      if (ne < 0 || more < 0 || (int)L.nrows != nrows0) bad++;
      more_all += more;
      GbMap1Header h; GbMap1Objects ob;
      bool have = rgm1_header(&g, L.maps[mi].num, &h) && rgm1_objects(&g, &h, &ob);
      for (int k = 0; k < ne; k++) {
        const MlRow* r = &L.rows[nrows0 + k];
        if (ML_ROW_CLASS(r) == ML_C_GIFT) {   /* B514-G2: a clean giver: the event region, its own flag, row_kind = the class the walk gives */
          GbGift1 gf; uint8_t tid; int rk = gbml1_row_kind(&g, &x, &L, r);
          ngift++; if (rk >= 0 && rk < 13) kc[rk]++;
          printf("  [%s] GIFT row map %3u obj %2u flag %4u kind %d\n", who, (unsigned)L.maps[mi].num, (unsigned)r->idx, (unsigned)r->flag, rk);
          { MlRow fr = *r; fr.flag = (uint16_t)(r->flag ^ 1u); if (gbml1_row_kind(&g, &x, &L, &fr) != ML_SW_NO_GIFT) bad_gift++; }   /* a flag that is not the walk's -> NO_GIFT */
          if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || ML_ROW_FS(r) != GBML1_FS_EVENT || r->map != mi || r->flag >= ROM_GBMAP1_EVENT_BITS || !have ||
              !rgm1_object_text(&g, &h, (uint8_t)r->idx, &tid) || !rgm1x_gift(&x, &h, tid, &L.give, &gf) || gf.flag != r->flag || gbml1_gift_class(&gf) != rk) bad_gift++;
          else {
            if (L.maps[mi].num == 12 && r->idx == 0 && r->flag == 960 && rk == ML_SW_GIFT_ONCE && gf.item == 0x14u) r1_ok = 1;
            if (rk == ML_SW_NO_GIFT && gf.kind == GBGIFT1_ITEM && gf.item >= 0xC4u && gf.item <= 0xC8u) hm_ok++;
          }
        } else
        if (ML_ROW_LIST(r) != ML_LIST_PEOPLE || ML_ROW_CLASS(r) != ML_C_FIXED || ML_ROW_FS(r) != GBML1_FS_UNKNOWN || r->flag != 0 || r->map != mi) bad++;
        if (!have || r->idx >= ob.nobjs || ob.obj[r->idx].kind == GBMAP1_OBJ_TRAINER ||
            (ob.obj[r->idx].kind == GBMAP1_OBJ_ITEM && ob.obj[r->idx].raw[6] != 0) ||
            (int)r->spare != og_group(yellow ? OG_T_YELLOW : OG_T_RB, ob.obj[r->idx].raw[0], false) ||
            r->id != (uint16_t)(0x100u | ob.obj[r->idx].raw[0])) bad++;   /* B513-N: the extras row keeps its sprite too */
      }
      /* none of them is a scanned row of the same (map, idx) */
      for (int k = 0; k < ne; k++)
        for (int j = 0; j < nrows0; j++)
          if (L.rows[j].map == mi && L.rows[j].idx == L.rows[nrows0 + k].idx && ML_ROW_LIST(&L.rows[j]) != ML_LIST_HIDDEN &&
              ML_ROW_LIST(&L.rows[j]) != ML_LIST_TRAINERS) bad++;
      for (int k = 0; k < ne; k++) {
        const uint8_t* rb = (const uint8_t*)&L.rows[nrows0 + k];
        for (unsigned q = 0; q < sizeof(MlRow); q++) { xh ^= rb[q]; xh *= 16777619u; }
      }
      xh ^= (uint32_t)(more + 1); xh *= 16777619u;
      total += ne;
    }
    printf("  [%s] extras hash 0x%08x\n", who, (unsigned)xh);
    chk(who, "extras rows + left-out counts pinned (hash; re-pinned at B514-G2: the clean givers are GIFT rows now, the total is unchanged)", xh == w->xhash);
    printf("  [%s] extras (GIFT + FIXED) over all maps: %d (left out %d)\n", who, total, more_all);
    chk(who, "extras: FIXED, region UNKNOWN, flag 0, no toggle, no trainer, no ball, group from the sprite", bad == 0);
    printf("  [%s] GIFT extras rows %d: ONCE %d MON %d NO_GIFT %d (HM giver rows %d, Route 1 youngster %d)\n", who, ngift, kc[ML_SW_GIFT_ONCE], kc[ML_SW_GIFT_MON], kc[ML_SW_NO_GIFT], hm_ok, r1_ok);
    chk(who, "gift rows: every one re-walks clean with its own flag and row_kind = the walk's class", bad_gift == 0 && ngift == kc[ML_SW_GIFT_ONCE] + kc[ML_SW_GIFT_MON] + kc[ML_SW_NO_GIFT]);
    chk(who, "gift rows by kind pinned", kc[ML_SW_GIFT_ONCE] == w->k_once && kc[ML_SW_GIFT_MON] == w->k_mon && kc[ML_SW_NO_GIFT] == w->k_no);
    chk(who, "Route 1 youngster (Red: map 12 obj 0) = GIFT, flag 960, GIFT_ONCE, Potion", r1_ok == 1);
    chk(who, "an HM giver row is NO_GIFT", hm_ok >= 1);
    { GbGift1 t = { 960, GBGIFT1_ITEM, 0x14, 1, 0 }; int ok = gbml1_gift_class(&t) == ML_SW_GIFT_ONCE;
      t.item = 0xC4; ok &= gbml1_gift_class(&t) == ML_SW_NO_GIFT; t.item = 0xC8; ok &= gbml1_gift_class(&t) == ML_SW_NO_GIFT;
      t.item = 0xC9; ok &= gbml1_gift_class(&t) == ML_SW_GIFT_ONCE; t.item = 0x3F; ok &= gbml1_gift_class(&t) == ML_SW_NO_GIFT;
      t.item = 0x14; t.toggles = 1; ok &= gbml1_gift_class(&t) == ML_SW_NO_GIFT; t.toggles = 0;
      t.kind = GBGIFT1_MON; t.item = 0x13; ok &= gbml1_gift_class(&t) == ML_SW_GIFT_MON; t.item = 0; ok &= gbml1_gift_class(&t) == ML_SW_NO_GIFT;
      chk(who, "gbml1_gift_class truth table (potion, HM01, HM05, TM01, key item, toggles, mon, mon 0)", ok); }

    chk(who, "extras total (GIFT + FIXED) = the baseline FIXED count: a giver replaces its FIXED row", total == w->fixed);
    chk(who, "extras leave the header's rows alone", (int)L.nrows == nrows0);
  }

  /* B514-G1 (S3): the give routines, located lazily by the first gbml1_map_extras call, exactly once in bank 0 */
  {
    static const uint8_t PI[15] = { 0x78, 0xEA, 0, 0, 0xEA, 0, 0, 0x79, 0xEA, 0, 0, 0x21, 0, 0, 0xCD };
    static const uint8_t PM[10] = { 0x78, 0xEA, 0, 0, 0x79, 0xEA, 0, 0, 0xAF, 0xEA };
    static const uint8_t WI[15] = { 1, 1, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1 }, WM[10] = { 1, 1, 0, 0, 1, 1, 0, 0, 1, 1 };
    int hi0 = 0, hm0 = 0, hmall = 0;                         /* independent brute-force hit counts: bank 0 / whole ROM */
    for (uint32_t o = 0; o + 10u <= m.len; o++) {
      int mi2 = 1, mm = 1;
      for (int k = 0; k < 10 && mm; k++) if (WM[k] && m.buf[o + k] != PM[k]) mm = 0;
      for (int k = 0; k < 15 && mi2; k++) if (o + 15u > m.len || (WI[k] && m.buf[o + k] != PI[k])) mi2 = 0;
      if (mm) { hmall++; if (o < 0x4000u) hm0++; }
      if (mi2 && o < 0x4000u) hi0++;
    }
    chk(who, "give shapes: GiveItem once in bank 0, GivePokemon once in bank 0 but 3x in the ROM (the bank limit matters)", hi0 == 1 && hm0 == 1 && hmall == 3);
    static const uint8_t PP[15] = { 0xEA, 0, 0, 0xF0, 0, 0xEA, 0, 0, 0xF5, 0x3E, 0, 0xE0, 0, 0xEA, 0x00 };
    static const uint8_t WP[15] = { 1, 0, 0, 1, 0, 1, 0, 0, 1, 1, 0, 1, 0, 1, 1 };
    int hp0 = 0, hpall = 0;
    for (uint32_t o = 0; o + 15u <= m.len; o++) {
      int ok = 1;
      for (int k = 0; k < 15 && ok; k++) if (WP[k] && m.buf[o + k] != PP[k]) ok = 0;
      if (ok) { hpall++; if (o < 0x4000u) hp0++; }
    }
    chk(who, "give shapes: Predef once in bank 0 and once in the ROM", hp0 == 1 && hpall == 1);
    GbMl1 L9; RomGbMap1 g9; RomGbMap1X x9;
    chk(who, "give: relayout", scan(&m, &L9, &g9, &x9, yellow) > 0 && L9.give.item == 0 && L9.give.mon == 0);
    (void)gbml1_map_extras(&g9, &x9, &L9, 0, NULL);
    printf("  [%s] GiveItem 0x%04x GivePokemon 0x%04x Predef 0x%04x toggles 0x%04x\n", who, L9.give.item, L9.give.mon, L9.give.predef, L9.give.toggles);
    chk(who, "give: located = the .sym addresses, bank 0", L9.give.item == w->give_item && L9.give.mon == w->give_mon && L9.give.predef == w->give_predef);
    chk(who, "give: toggles mask pinned 0x0062 (ids 0x11 Hide, 0x15 Show, 0x16 Show2)", L9.give.toggles == 0x0062u);
    GbGive1 gv; uint8_t sc[64];
    memset(&gv, 1, sizeof gv);
    chk(who, "give: any chunk size >= 30 finds the same (the overlap)", rgm1x_give_locate(&x9, sc, 30, &gv) && gv.item == w->give_item && gv.mon == w->give_mon && gv.predef == w->give_predef && gv.toggles == 0x0062u);
    chk(who, "give: guards", !rgm1x_give_locate(&x9, sc, 29, &gv) && !rgm1x_give_locate(NULL, sc, 64, &gv) && !rgm1x_give_locate(&x9, NULL, 64, &gv) && !rgm1x_give_locate(&x9, sc, 64, NULL));
    for (uint32_t ln = 31; ln <= 63; ln += 3) {
      memset(&gv, 1, sizeof gv);
      if (!rgm1x_give_locate(&x9, sc, ln, &gv) || gv.item != w->give_item || gv.mon != w->give_mon || gv.predef != w->give_predef || gv.toggles != 0x0062u) chk(who, "give: chunk sweep", 0);
    }
    chk(who, "give: located addresses are not 0xFFFF / 0", L9.give.item != 0xFFFFu && L9.give.mon != 0xFFFFu && L9.give.predef != 0xFFFFu && L9.give.item && L9.give.mon && L9.give.predef);
    chk(who, "give: not-found state is reported (item 0xFFFF)", L9.give.item != 0);
  }
  test_gifts(w, &m);
  test_related(w, &m);
  test_toggles(w, &m);

  /* the progress callback fires once per map id */
  {
    GbMl1 L2; int dummy = 0;
    chk(who, "relayout ok", gbml1_layout(&L2, g_arena, sizeof g_arena));
    int rows2 = gbml1_scan(&g, &x, &L2, NULL, &dummy);
    chk(who, "a second scan gives the same rows", rows2 == n);
  }

  /* overflow: a row cap lower than the real count -> -1, nothing past the cap written */
  {
    GbMl1 L3;
    gbml1_layout(&L3, g_arena, sizeof g_arena);
    L3.rowcap = 100;
    memset(&L3.rows[100], 0xA5, sizeof(MlRow));
    int r = gbml1_scan(&g, &x, &L3, NULL, NULL);
    const uint8_t* canary = (const uint8_t*)&L3.rows[100];
    int intact = 1;
    for (unsigned i = 0; i < sizeof(MlRow); i++) if (canary[i] != 0xA5) intact = 0;
    chk(who, "overflow returns -1", r == -1);
    chk(who, "nothing written past the cap", intact && L3.nrows <= 100);
  }

  /* guards */
  {
    GbMl1 L4;
    uint8_t tiny[2048] __attribute__((aligned(4)));
    chk(who, "layout: too small", !gbml1_layout(&L4, tiny, sizeof tiny));
    chk(who, "layout: misaligned", !gbml1_layout(&L4, g_arena + 1, sizeof g_arena - 1));
    chk(who, "layout: null", !gbml1_layout(&L4, NULL, 0));
    memset(&L4, 0, sizeof L4);
    chk(who, "scan: not laid out", gbml1_scan(&g, &x, &L4, NULL, NULL) == -1);
    GbMl1 L5; gbml1_layout(&L5, g_arena, sizeof g_arena);
    RomGbMap1X xbad = x; xbad.ok = 0;
    chk(who, "scan: locators down", gbml1_scan(&g, &xbad, &L5, NULL, NULL) == -1);
    chk(who, "count of null", gbml1_count(NULL, ML_LIST_ITEMS) == 0 && gbml1_count_unknown(NULL, ML_LIST_TRAINERS) == 0);
  }

  /* patched copies of the dump */
  uint8_t* orig = (uint8_t*)malloc(m.len);
  memcpy(orig, m.buf, m.len);
  {
    /* (1) hidden shape broken (the item routine's `call`): scan still runs, Hidden empty, every trainer unknown */
    m.buf[x.hitem_fn + 3u] ^= 0x01;
    GbMl1 L6; RomGbMap1 g6; RomGbMap1X x6;
    int r = scan(&m, &L6, &g6, &x6, yellow);
    Got t6 = tally(&L6);
    chk(who, "no hidden tables: scan ok", r > 0 && x6.ok && !x6.hid_ok);
    chk(who, "no hidden tables: Hidden empty, all trainers unknown, the rest unchanged",
        t6.hidden == 0 && t6.unknown == w->trainers && t6.located == 0 && t6.items == w->items && t6.people == w->people && t6.trainers == w->trainers);
    memcpy(m.buf, orig, m.len);
  }
  {
    /* (2) one trainer's header load removed: that trainer alone becomes unknown */
    int done = 0;
    for (uint32_t id = 0; id < g.num_maps && !done; id++) {
      GbMap1Header hdr; GbMap1Objects ob;
      if (!rgm1_header(&g, (uint8_t)id, &hdr) || !rgm1_objects(&g, &hdr, &ob)) continue;
      uint8_t p[2];
      if (!rd_mem(&m, hdr.hdr_off + 5u, p, 2)) continue;
      uint32_t tp = (hdr.bank * 0x4000u) + (uint32_t)((p[0] | (p[1] << 8)) - 0x4000u);
      for (uint8_t k = 0; k < ob.nobjs && !done; k++) {
        if (ob.obj[k].kind != GBMAP1_OBJ_TRAINER) continue;
        uint8_t tid = (uint8_t)(ob.obj[k].raw[5] & 0x3F);
        uint16_t f;
        if (!rgm1x_trainer_flag(&x, &hdr, tid, &f)) continue;
        uint8_t sp2[2];
        rd_mem(&m, tp + 2u * (uint32_t)(tid - 1u), sp2, 2);
        uint32_t so = hdr.bank * 0x4000u + (uint32_t)((sp2[0] | (sp2[1] << 8)) - 0x4000u);
        m.buf[so + 1u] = 0x00;                     /* the prologue's `ld hl` opcode */
        done = 1;
      }
    }
    chk(who, "found a trainer script with a single header load", done);
    GbMl1 L7; RomGbMap1 g7; RomGbMap1X x7;
    int r = scan(&m, &L7, &g7, &x7, yellow);
    Got t7 = tally(&L7);
    chk(who, "one trainer unlocated: exactly one more unknown, rows unchanged",
        r == n && t7.unknown == w->unknown + 1 && t7.located == w->located - 1 && t7.trainers == w->trainers && t7.people == w->people);
    memcpy(m.buf, orig, m.len);
  }
  {
    /* (3) a toggle entry's map byte moved to another map: that item ball loses its flag (its row goes) */
    uint32_t to = x.toggle_off;
    int moved = 0;
    for (uint32_t i = 0; i < 255 && !moved; i++) {
      if (orig[to + i * 3u] == 0xFF) break;
      if (orig[to + i * 3u] == 1) { m.buf[to + i * 3u] = 0xFE; moved = 1; }     /* map 1 (Route 2... ): some object loses its hide flag */
    }
    GbMl1 L8; RomGbMap1 g8; RomGbMap1X x8;
    int r = scan(&m, &L8, &g8, &x8, yellow);
    chk(who, "a toggle entry removed: one row fewer", moved && r == n - 1);
    memcpy(m.buf, orig, m.len);
  }
  free(orig);
  free(m.buf);
}

int main(void) {
  for (int i = 0; i < N(WANT); i++) test_game(&WANT[i]);
  printf("host_gbmaplist1_test: %d checks, %d failed, %d ROM(s) exercised\n", g_check, g_fail, g_ran);
  if (g_ran == 0) { printf("(no corpus found -- SKIPPED, not a pass)\n"); return 0; }
  return g_fail ? 1 : 0;
}

/* Host test for P450-S3: the whole-game scanner (rom_maplist) on the user's REAL retail ROMs,
 * MAP-LISTS-DESIGN 2.1-2.6 and the Appendix A pins. The trainer story/plain split follows the
 * 2026-11-30 rule (a trainer is "story" when its after-battle script changes the story down ANY branch,
 * ML_AFTER_THROUGH_COND = 1, so story_cond is 0).
 * A missing ROM SKIPs.
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -Wall -Wextra -I source tests/host_maplist_test.c source/rom_script.c \
 *      source/rom_map.c source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c source/data_tables.c \
 *      source/gen3_flags.c source/gen3_items.c -o /tmp/hml && /tmp/hml <rom.gba>...
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "rom_maplist.h"
#include "obj_role.h"
#include "rom_trainer.h"
#include "pdna_layout.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static bool file_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = (FILE*)ctx;
  if (fseek(f, (long)off, SEEK_SET) != 0) return false;
  return fread(dst, 1, len, f) == len;
}

/* Sorted trainer ids per class from the 2026-11-30 re-derivation (gated lists = Appendix A). */
static const uint16_t k_E_story[] = {
  30, 32, 65, 201, 202, 203, 204, 205, 265, 266, 267, 268, 270, 271, 272,
  493, 501, 647, 648, 650,
};
static const uint16_t k_E_gated[] = {
  16, 116, 261, 262, 263, 264, 269, 292, 520, 523, 526, 529, 532, 535, 570, 592, 
  593, 599, 600, 602, 656, 661, 662, 663, 664, 665, 666, 768, 769, 804,
};
static const uint16_t k_E_reset[] = {0x2BF, 0x2C0, 0x2C1, 0x2C2, 0x2C3, 0x2C4, 0x2C5, 0x2C6, 0x319, 0x322, 0x396, 0x3C1};
static const uint16_t k_R_story[] = {
  65, 201, 203, 205, 265, 266, 267, 268, 270, 271, 272, 493, 596, 599, 647,
  648, 650,
};
static const uint16_t k_R_gated[] = {
  261, 262, 263, 264, 269, 292, 520, 523, 526, 529, 532, 535, 581, 602, 656, 661, 
  662, 663, 664, 665, 666,
};
static const uint16_t k_R_reset[] = {0x320, 0x321, 0x322, 0x323, 0x396, 0x3C1};
static const uint16_t k_S_story[] = {
  30, 32, 65, 201, 203, 205, 265, 266, 267, 268, 270, 271, 272, 493, 647,
  648, 650,
};
static const uint16_t k_S_gated[] = {
  16, 35, 261, 262, 263, 264, 269, 292, 520, 523, 526, 529, 532, 535, 656, 661, 
  662, 663, 664, 665, 666,
};
static const uint16_t k_S_reset[] = {0x320, 0x321, 0x322, 0x323, 0x396, 0x3C1};
static const uint16_t k_F_story[] = {
  178, 179, 180, 213, 214, 215, 317, 350, 366, 367, 368, 414, 415, 416, 417, 418, 419, 420, 544, 545,
};
static const uint16_t k_F_gated[] = {
  170, 348, 355, 356, 410, 411, 412, 413, 537, 538, 735, 736, 738,
};
static const uint16_t k_F_reset[] = {0x3D, 0x58, 0x59, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A};

typedef struct {
  const uint16_t *story, *gated, *reset; int ns, ng, nr;
  int rows, layout, plain, items, hidden, trainers, people;
  int p_plain, p_obj, p_temp, p_reset, sh_t, sh_p;
  int dup, secretm, secreto, decor, clones, noflag, script0, droptype, refs, raw, pobjs, ptext, cond;
} Exp;
#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const Exp k_exp[5] = {
  /* Emerald */  { k_E_story, k_E_gated, k_E_reset, N(k_E_story), N(k_E_gated), N(k_E_reset),
                   1219, 19156, 466, 162, 112, 516, 429, 264, 11, 135, 12, 26, 46,
                   11, 24, 360, 24, 0, 48, 1, 64, 546, 610, 582, 462, 0 },
  /* Ruby */     { k_R_story, k_R_gated, k_R_reset, N(k_R_story), N(k_R_gated), N(k_R_reset),
                   943, 15788, 322, 135, 98, 360, 350, 197, 6, 134, 6, 32, 43,
                   11, 24, 360, 24, 0, 0, 1, 0, 396, 396, 453, 385, 0 },
  /* Sapphire */ { k_S_story, k_S_gated, k_S_reset, N(k_S_story), N(k_S_gated), N(k_S_reset),
                   943, 15788, 322, 135, 98, 360, 350, 197, 6, 134, 6, 32, 43,
                   11, 24, 360, 24, 0, 0, 1, 0, 396, 396, 453, 385, 0 },
  /* FireRed */  { k_F_story, k_F_gated, k_F_reset, N(k_F_story), N(k_F_gated), N(k_F_reset),
                   1109, 16632, 406, 168, 183, 439, 319, 111, 10, 187, 11, 14, 16,
                   0, 0, 0, 0, 9, 0, 0, 0, 453, 453, 427, 355, 0 },
  /* LeafGreen */{ k_F_story, k_F_gated, k_F_reset, N(k_F_story), N(k_F_gated), N(k_F_reset),
                   1109, 16632, 406, 168, 183, 439, 319, 111, 10, 187, 11, 14, 16,
                   0, 0, 0, 0, 9, 0, 0, 0, 453, 453, 427, 355, 0 },
};

static bool flag_even(void* ctx, uint16_t flag) { (void)ctx; return (flag & 1u) == 0; }

static int map_index(const MlMap* m, int nm, int g, int n) {
  for (int i = 0; i < nm; i++) if (m[i].group == g && m[i].num == n) return i;
  return -1;
}
static const MlRow* find_row(const MlRow* r, int n, int list, int map, int idx) {
  for (int i = 0; i < n; i++)
    if (ML_ROW_LIST(&r[i]) == list && r[i].map == map && r[i].idx == idx) return &r[i];
  return 0;
}
static const MlRow* find_trainer(const MlRow* r, int n, int id) {
  for (int i = 0; i < n; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_TRAINERS && r[i].id == id) return &r[i];
  return 0;
}
static const MlRow* find_people_flag(const MlRow* r, int n, int flag) {
  for (int i = 0; i < n; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_PEOPLE && r[i].flag == flag) return &r[i];
  return 0;
}

/* Sum the trainer refs over every object of every map, independently of the scanner. */
static void raw_ref_sum(const RomCtx* c, RomScriptWin* w, int* all, int* t9_12) {
  *all = 0; *t9_12 = 0;
  for (int g = 0; g < c->group_count; g++)
    for (int n = 0, nm = rom_maps_in_group(c, g); n < nm; n++) {
      RomMapHeader h; RomMapEvents ev;
      if (!rom_map_header(c, g, n, &h) || !rom_map_events(c, h.events, &ev)) continue;
      for (int i = 0; i < ev.object_count; i++) {
        RomObjectEvent oe; RomTrainerRef r[16];
        if (!rom_object_event(c, &ev, i, &oe)) continue;
        int k = rom_script_trainer_refs(c, w, oe.script, r, 16);
        if (k < 0) continue;
        *all += k;
        for (int j = 0; j < k; j++) if (r[j].type >= 9 && r[j].type <= 12) (*t9_12)++;
      }
    }
}

static int cmp_u16(const void* a, const void* b) { return (int)*(const uint16_t*)a - (int)*(const uint16_t*)b; }

static void check_list(const char* what, const MlRow* r, int n, int list, int cls, const uint16_t* want, int nw, bool by_flag) {
  uint16_t got[600]; int ng = 0;
  for (int i = 0; i < n; i++)
    if (ML_ROW_LIST(&r[i]) == list && ML_ROW_CLASS(&r[i]) == cls && ng < 600) got[ng++] = by_flag ? r[i].flag : r[i].id;
  qsort(got, (size_t)ng, sizeof got[0], cmp_u16);
  bool ok = ng == nw && memcmp(got, want, (size_t)nw * 2) == 0;
  CHECK(ok, "%s: got %d ids, want %d (first got %d)", what, ng, nw, ng ? got[0] : -1);
}


/* Two trainer refs in ONE object's script make both rows GATED (object_trainers, k >= 2). Patches
 * Emerald's Rick object (0,17) obj 2 in an in-memory copy: a second trainerbattle (id 616) right behind
 * the first, then scans the copy. */
typedef struct { uint8_t* d; uint32_t n; } MemRom;
static bool mem_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  const MemRom* m = (const MemRom*)ctx;
  if (off > m->n || len > m->n - off) return false;
  memcpy(dst, m->d + off, len);
  return true;
}
static void pin_two_refs(const RomCtx* c, FILE* f, uint32_t sz) {
  static uint8_t buf[20000] __attribute__((aligned(4)));
  MemRom m = { (uint8_t*)malloc(sz), sz };
  if (!m.d) { CHECK(0, "alloc"); return; }
  fseek(f, 0, SEEK_SET);
  if (fread(m.d, 1, sz, f) != sz) { CHECK(0, "read rom"); free(m.d); return; }
  RomCtx cm = *c; cm.read = mem_read; cm.ctx = &m;
  RomMapHeader h; RomMapEvents ev; RomObjectEvent oe;
  if (!rom_map_header(c, 0, 17, &h) || !rom_map_events(c, h.events, &ev) || !rom_object_event(c, &ev, 2, &oe)) {
    CHECK(0, "Rick object"); free(m.d); return;
  }
  uint32_t so = oe.script - ROM_BASE;
  CHECK(m.d[so] == 0x5C && m.d[so + 1] == 0, "Rick's script starts with trainerbattle type 0");
  memcpy(m.d + so + 14, m.d + so, 14);
  m.d[so + 14 + 2] = (uint8_t)(616 & 0xFF); m.d[so + 14 + 3] = (uint8_t)(616 >> 8);
  m.d[so + 28] = 0x02;
  memset(buf, 0, 20000);
  int n = ml_scan(&cm, buf, ML_BORROW_BYTES, 0, 0);
  int nr = 0; const MlRow* r = ml_rows(&cm, buf, &nr);
  const MlRow* a = n > 0 ? find_trainer(r, nr, 615) : 0; const MlRow* b = n > 0 ? find_trainer(r, nr, 616) : 0;
  CHECK(a && ML_ROW_CLASS(a) == ML_C_GATED, "two refs in one object: 615 is gated (class %d)", a ? ML_ROW_CLASS(a) : -1);
  CHECK(b && ML_ROW_CLASS(b) == ML_C_GATED, "two refs in one object: 616 is gated (class %d)", b ? ML_ROW_CLASS(b) : -1);
  free(m.d);
}

/* MAJOR-2: caps around the layout edges, on an EXACT-size heap buffer (ASan watches the heap edge) and on a
 * buffer with a canary behind it. A cap below the layout total returns -1 and writes nothing past `cap`;
 * the cap at the total, and a few bytes more, scan cleanly. */
/* MINOR-3: the scan stores the table shape verdict once; a table that fails it makes names "Trainer N"
 * and the search return -1. Emerald copy with an unterminated class name. */
static void pin_bad_table(const RomCtx* c, FILE* f, uint32_t sz) {
  static uint8_t buf[20000] __attribute__((aligned(4)));
  MemRom m = { (uint8_t*)malloc(sz), sz };
  if (!m.d) { CHECK(0, "alloc"); return; }
  fseek(f, 0, SEEK_SET);
  if (fread(m.d, 1, sz, f) != sz) { CHECK(0, "read rom"); free(m.d); return; }
  RomCtx cm = *c; cm.read = mem_read; cm.ctx = &m;
  memset(buf, 0, sizeof buf);
  CHECK(ml_scan(&cm, buf, ML_BORROW_BYTES, 0, 0) > 0 && ml_trainers_ok(buf), "pin10: intact table: verdict stored OK");
  memset(m.d + (rom_trainers_addr(c) - ROM_BASE) - 0x35Cu + 13u * 5u, 0x01, 13);
  memset(buf, 0, sizeof buf);
  int n = ml_scan(&cm, buf, ML_BORROW_BYTES, 0, 0);
  CHECK(n > 0 && !ml_trainers_ok(buf), "pin10: unterminated class name: verdict stored bad");
  int nr = 0; const MlRow* r = ml_rows(&cm, buf, &nr);
  const MlRow* t = find_trainer(r, nr, 265);
  static RomScriptWin w; char nb[48]; memset(&w, 0, sizeof w);
  CHECK(t && ml_row_name(&cm, &w, NULL, t, 0, false, nb, sizeof nb) && strcmp(nb, "Trainer 265") == 0, "pin10: bad table names 'Trainer 265' (%s)", nb);
  static uint8_t bm[128];
  CHECK(ml_search_trainers(&cm, &w, "ROX", bm, false) == -1, "pin10: bad table: search is -1");
  CHECK(t && ml_row_name(c, &w, NULL, t, 0, true, nb, sizeof nb) && strcmp(nb, "LEADER ROXANNE") == 0, "pin10: good table names '%s'", nb);
  free(m.d);
}

static void pin_cap_sweep(const RomCtx* c, int expect_rows) {
  MlLayout L; uint32_t tot = ml_layout(c, &L);
  uint32_t lo = L.off_rows + ((uint32_t)L.nmaps * 3u + 3u) / 4u * 4u;
  uint32_t caps[64]; int nc = 0;
  for (uint32_t k = 0; k <= 12; k++) caps[nc++] = lo + k;
  for (uint32_t k = 12; k >= 1; k--) caps[nc++] = tot - k;
  caps[nc++] = tot; caps[nc++] = tot + 4;
  int bad_ret = 0, bad_canary = 0, bad_ok = 0;
  for (int i = 0; i < nc; i++) {
    uint32_t cap = caps[i];
    uint8_t* ex = (uint8_t*)malloc(cap);                       /* exact size: any write past it is an ASan report */
    uint8_t* cb = (uint8_t*)malloc(cap + 64);
    if (!ex || !cb) { CHECK(0, "alloc"); free(ex); free(cb); return; }
    memset(ex, 0xA5, cap); memset(cb, 0xA5, cap + 64);
    int r1 = ml_scan(c, ex, cap, 0, 0), r2 = ml_scan(c, cb, cap, 0, 0);
    for (uint32_t k = cap; k < cap + 64; k++) if (cb[k] != 0xA5) { bad_canary++; break; }
    if (cap < tot) { if (r1 != -1 || r2 != -1) bad_ret++; }
    else if (r1 != expect_rows || r2 != expect_rows) bad_ok++;
    free(ex); free(cb);
  }
  CHECK(bad_ret == 0, "pin8: %d caps below the layout total did not return -1", bad_ret);
  CHECK(bad_canary == 0, "pin8: %d caps wrote past the cap", bad_canary);
  CHECK(bad_ok == 0, "pin8: %d caps at/above the total did not scan to %d rows", bad_ok, expect_rows);
}

/* MAJOR-3: a scan leaves the fastseek part, the touched mask and the hidden pool alone. */
static void pin_borrow_parts(const RomCtx* c, uint8_t* buf) {
  MlLayout L; ml_layout(c, &L);
  memset(buf, 0xA5, ML_BORROW_BYTES);
  int n = ml_scan(c, buf, ML_BORROW_BYTES, 0, 0);
  bool fs = true, tp = true, pool = true;
  for (uint32_t i = L.off_fastseek; i < L.off_window; i++) if (buf[i] != 0xA5) fs = false;
  for (uint32_t i = L.off_touched; i < L.off_hidden_pool; i++) if (buf[i] != 0xA5) tp = false;
  for (uint32_t i = L.off_hidden_pool; i < L.off_overlay; i++) if (buf[i] != 0xA5) pool = false;
  CHECK(n > 0, "pin9: scan ran");
  CHECK(fs, "pin9: the fastseek part survives a scan");
  CHECK(tp, "pin9: the touched mask survives a scan");
  CHECK(pool, "pin9: the hidden pool survives a scan");
  CHECK(L.off_overlay - L.off_hidden_pool == 96 && L.off_hidden_pool - L.off_touched == 300, "pin9: touched 300 / pool 96 bytes");
}

/* P450 MINOR-5: the list-time overlay (S5b: a u16 filtered index per row + the trainer match bitmap) shares the scan
 * overlay's bytes, so a category the size of the row cap must fit it. Checked on the real ROM and on a copy with
 * ONE map (the smallest overlay, where the clamp binds hardest: cap 302 on Emerald), and the cap is nonzero. */
static void pin_overlay_fits(const RomCtx* c, const char* nm) {
  RomCtx v[2] = { *c, *c };
  v[1].total_maps = 1;
  for (int i = 0; i < 2; i++) {
    MlLayout L;
    uint32_t tot = ml_layout(&v[i], &L);
    uint32_t bm = (((uint32_t)rom_trainer_count(&v[i]) + 7u) / 8u + 3u) & ~3u;
    CHECK(tot != 0 && L.rowcap > 0, "pin11: %s (maps %u) layout/cap nonzero", nm, v[i].total_maps);
    CHECK(tot <= ML_BORROW_BYTES, "pin11: %s (maps %u) layout %u fits the borrow", nm, v[i].total_maps, tot);
    CHECK((uint32_t)L.rowcap * 2u + bm <= L.off_rows - L.off_overlay,
          "pin11: %s (maps %u) cap %u: index %u + bitmap %u overflow the %u-byte overlay", nm, v[i].total_maps, L.rowcap,
          (uint32_t)L.rowcap * 2u, bm, L.off_rows - L.off_overlay);
  }
}

static void test_rom(const char* path, int which, uint8_t* buf) {
  FILE* f = fopen(path, "rb");
  if (!f) return;
  fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
  RomCtx c;
  if (!rom_open(&c, file_read, f, sz)) { printf("(not a retail pinned ROM: %s)\n", path); fclose(f); return; }
  const Exp* e = &k_exp[which];
  const char* nm = rom_kind_name(c.kind);
  printf("\n%s: %s rev %u\n", path, nm, c.version);

  MlLayout L; uint32_t tot = ml_layout(&c, &L);
  CHECK(tot == (uint32_t)e->layout, "pin5: %s layout %u want %d", nm, tot, e->layout);
  CHECK(tot <= ML_BORROW_BYTES, "pin5: %s layout %u fits the borrow", nm, tot);
  uint32_t offs[] = { L.off_fastseek, L.off_window, L.off_touched, L.off_hidden_pool, L.off_overlay, L.off_events,
                      L.off_reset, L.off_fseen, L.off_tseen, L.off_rows, L.off_maps, L.total };
  for (unsigned i = 0; i < sizeof offs / sizeof offs[0]; i++) CHECK(offs[i] % 4 == 0, "pin5: offset %u (%u) not 4-aligned", i, offs[i]);

  { MlStats rcs; int pr = ml_scan_stats(&c, buf, ML_BORROW_BYTES, &rcs, 0, 0);   /* MINOR-2: cap from the borrow */
    CHECK(L.rowcap >= e->rows && L.rowcap >= pr, "pin5: %s row cap %u holds the %d retail rows", nm, L.rowcap, e->rows);
  }
  pin_overlay_fits(&c, nm);
  pin_cap_sweep(&c, e->rows);
  pin_borrow_parts(&c, buf);
  /* cap too small: -1, and nothing past the cap is touched */
  memset(buf, 0xA5, 20000);
  int rc = ml_scan(&c, buf, 10000, 0, 0);
  bool tail = true;
  for (int i = 10000; i < 20000; i++) if (buf[i] != 0xA5) { tail = false; break; }
  CHECK(rc == -1, "pin6: cap 10000 returned %d", rc);
  CHECK(tail, "pin6: bytes past the cap were written");

  memset(buf, 0xA5, 20000);
  MlStats st; memset(&st, 0, sizeof st);
  int n = ml_scan_stats(&c, buf, ML_BORROW_BYTES, &st, 0, 0);
  bool tail2 = true;
  for (int i = (int)ML_BORROW_BYTES; i < 20000; i++) if (buf[i] != 0xA5) { tail2 = false; break; }
  CHECK(tail2, "pin6: scan at the full cap wrote past it");
  CHECK(n == e->rows, "pin1: %s rows %d want %d", nm, n, e->rows);
  if (n < 0) { fclose(f); return; }

  CHECK(ml_header(buf)->magic == ML_MAGIC && ml_header(buf)->scans == 1 && ml_header(buf)->nrows == n, "header");
  CHECK(ml_header(buf)->used <= ML_BORROW_BYTES, "header used %u", ml_header(buf)->used);
  int nrow = 0, nmap = 0;
  const MlRow* r = ml_rows(&c, buf, &nrow);
  const MlMap* m = ml_maps(&c, buf, &nmap);
  CHECK(nrow == n && nmap == (int)c.total_maps, "accessor counts %d/%d", nrow, nmap);

  { /* P450-S8 pin: the map draws one OAM slot per object (MOAM_MAX_NPC 48) and one marker per hidden item (MOAM_MAX_MARK 16, the pool's 96 B).
     * Worst real map per ROM: Emerald 46 / 8, Ruby 41 / 8, FireRed 29 / 13 (MAP-LISTS-DESIGN 10 P450-S8). */
    int wo = 0, wh = 0;
    for (int mi = 0; mi < nmap; mi++) {
      RomMapHeader mh; RomMapEvents mev;
      if (!rom_map_header(&c, m[mi].group, m[mi].num, &mh) || !mh.events || !rom_map_events(&c, mh.events, &mev)) continue;
      int hid = 0;
      for (int bi = 0; bi < mev.bg_count; bi++) { RomBgEvent bg; if (rom_bg_event(&c, &mev, bi, &bg) && bg.kind == 7) hid++; }
      if (mev.object_count > wo) wo = mev.object_count;
      if (hid > wh) wh = hid;
    }
    printf("  worst map: %d objects, %d hidden items\n", wo, wh);
    CHECK(wo <= 48 && wh <= 16, "pin S8: %s worst %d objects / %d hidden exceed 48 / 16", nm, wo, wh);
    if (which == 0) CHECK(wo == 46 && wh == 8, "pin S8: Emerald worst %d/%d want 46/8", wo, wh);
    if (which == 1) CHECK(wo == 41 && wh == 8, "pin S8: Ruby worst %d/%d want 41/8", wo, wh);
    if (which == 3) CHECK(wo == 29 && wh == 13, "pin S8: FireRed worst %d/%d want 29/13", wo, wh);
  }
  int cI = ml_counts(&c, buf, ML_LIST_ITEMS, -1), cH = ml_counts(&c, buf, ML_LIST_HIDDEN, -1);
  int cT = ml_counts(&c, buf, ML_LIST_TRAINERS, -1), cP = ml_counts(&c, buf, ML_LIST_PEOPLE, -1);
  CHECK(cI == e->items && cH == e->hidden && cT == e->trainers && cP == e->people,
        "pin1: %s list sizes %d/%d/%d/%d want %d/%d/%d/%d", nm, cI, cH, cT, cP, e->items, e->hidden, e->trainers, e->people);
  CHECK(cI + cH + cT + cP == n, "pin1: lists cover all rows");
  int tp = ml_counts(&c, buf, ML_LIST_TRAINERS, ML_C_PLAIN), ts = ml_counts(&c, buf, ML_LIST_TRAINERS, ML_C_STORY),
      tg = ml_counts(&c, buf, ML_LIST_TRAINERS, ML_C_GATED);
  CHECK(tp == e->plain && ts == e->ns && tg == e->ng && tp + ts + tg == cT,
        "pin2: %s trainers plain/story/gated %d/%d/%d want %d/%d/%d", nm, tp, ts, tg, e->plain, e->ns, e->ng);
  int pp = ml_counts(&c, buf, ML_LIST_PEOPLE, ML_C_PLAIN), po = ml_counts(&c, buf, ML_LIST_PEOPLE, ML_C_OBJECT),
      pt = ml_counts(&c, buf, ML_LIST_PEOPLE, ML_C_TEMP), pr = ml_counts(&c, buf, ML_LIST_PEOPLE, ML_C_RESET);
  int pg = ml_counts(&c, buf, ML_LIST_PEOPLE, ML_C_GIFT);
  CHECK(pp == e->p_plain && po == e->p_obj && pt == e->p_temp && pr == e->p_reset && pp + po + pt + pr + pg == cP,
        "pin1: %s people plain/obj/temp/reset %d/%d/%d/%d", nm, pp, po, pt, pr);
  CHECK(pg == (which <= 2 ? 7 : 0), "B509: %s daily GIFT rows %d want %d", nm, pg, which <= 2 ? 7 : 0);
  CHECK((int)st.shared_rows[ML_LIST_TRAINERS] == e->sh_t && (int)st.shared_rows[ML_LIST_PEOPLE] == e->sh_p &&
        st.shared_rows[0] == 0 && st.shared_rows[1] == 0, "pin1: shared T/P %u/%u", st.shared_rows[2], st.shared_rows[3]);
  CHECK(st.dup_maps == e->dup && st.secret_maps == e->secretm && st.secret_objs == e->secreto && st.decor == e->decor &&
        st.clones == e->clones && st.ball_noflag == e->noflag && st.ball_script0 == e->script0 && st.dropped_types == e->droptype &&
        st.dropped_ids == 0 && st.flag_oob == 0 && st.trainer_refs == e->refs && st.raw_refs == e->raw &&
        st.people_objs == e->pobjs && st.people_text == e->ptext && st.story_unknown == 0 && st.story_cond == e->cond,
        "pin1: %s skip counters", nm);
  printf("  counters: dup %u secretm %u secreto %u decor %u clones %u noflag %u script0 %u droptype %u refs %u raw %u cond %u\n",
         st.dup_maps, st.secret_maps, st.secret_objs, st.decor, st.clones, st.ball_noflag, st.ball_script0,
         st.dropped_types, st.trainer_refs, st.raw_refs, st.story_cond);
  printf("  People dialog lines: %u of %u objects (%u%%)  [plan wanted >=90%% on Emerald]\n",
         st.people_text, st.people_objs, st.people_objs ? st.people_text * 100u / st.people_objs : 0u);
  printf("  trainers plain/story/gated %d/%d/%d, people plain/obj/temp/reset %d/%d/%d/%d\n", tp, ts, tg, pp, po, pt, pr);

  /* 610 vs 546: independent sum over every object */
  RomScriptWin* w = ml_window(&c, buf);
  { static RomScriptWin w2; memset(&w2, 0, sizeof w2);
    int all, d; raw_ref_sum(&c, &w2, &all, &d);
    CHECK(all == (int)st.raw_refs, "pin1: independent raw ref sum %d vs scanner %u", all, st.raw_refs);
    CHECK(all - d == (int)st.trainer_refs, "pin1: raw %d - types 9-12 %d == kept %u", all, d, st.trainer_refs);
    printf("  refs: independent sum %d, of which battle types 9-12: %d, kept %u\n", all, d, st.trainer_refs); }

  /* pin2: the sorted id lists */
  check_list("pin2 story", r, nrow, ML_LIST_TRAINERS, ML_C_STORY, e->story, e->ns, false);
  check_list("pin2 gated", r, nrow, ML_LIST_TRAINERS, ML_C_GATED, e->gated, e->ng, false);
  check_list("pin2 reset", r, nrow, ML_LIST_PEOPLE, ML_C_RESET, e->reset, e->nr, true);
  { uint8_t seen[1024]; memset(seen, 0, sizeof seen); int dup = 0, tc = 0;
    for (int i = 0; i < nrow; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_TRAINERS) {
      tc++; if (r[i].id >= 8192 || (seen[r[i].id >> 3] & (1u << (r[i].id & 7)))) dup++;
      if (r[i].id < 8192) seen[r[i].id >> 3] |= (uint8_t)(1u << (r[i].id & 7)); }
    CHECK(dup == 0 && tc == cT, "pin2: classes are disjoint and cover the trainers once (dup %d)", dup); }

  /* pins 3, 4: no Item/Hidden/Trainer flag is in the reset bitmap; flags and ids in range */
  const uint8_t* rb = buf + L.off_reset;
  int flim = c.kind == ROM_EMERALD ? 2400 : 2304, bad_reset = 0, bad_flag = 0, bad_id = 0, bad_type = 0;
  int ntr = rom_trainer_count(&c);
  for (int i = 0; i < nrow; i++) {
    int li = ML_ROW_LIST(&r[i]);
    if (r[i].flag >= flim) bad_flag++;
    if (li != ML_LIST_PEOPLE && (rb[r[i].flag >> 3] & (1u << (r[i].flag & 7)))) bad_reset++;
    if (li == ML_LIST_TRAINERS && (r[i].id >= ntr || r[i].flag != 0x500 + r[i].id)) bad_id++;
  }
  CHECK(bad_reset == 0, "pin3: %d Item/Hidden/Trainer rows have a reset flag", bad_reset);
  CHECK(bad_flag == 0 && bad_id == 0 && bad_type == 0, "pin4: flag>=limit %d, trainer id/flag %d", bad_flag, bad_id);
  CHECK(flim <= (int)(8 * 300), "pin4: flag bitmap size");
  (void)w;

  /* pin7: hand rows */
  int ntr_rows = 0; (void)ntr_rows;
  const MlRow* t;
  if (c.kind == ROM_EMERALD) {
    int mi = map_index(m, nmap, 0, 17);
    const MlRow* pb = 0;
    for (int i = 0; i < nrow && mi >= 0; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_ITEMS && r[i].map == mi && r[i].flag == 0x3E8) pb = &r[i];
    CHECK(pb && pb->id == 13 /* Potion */, "pin7: Emerald (0,17) Potion ball flag 0x3E8 (%s)", pb ? "found" : "missing");
    mi = map_index(m, nmap, 0, 18);
    const MlRow* tp13 = mi >= 0 ? find_row(r, nrow, ML_LIST_PEOPLE, mi, 13) : 0;
    CHECK(tp13 && tp13->flag == 0x12 && ML_ROW_CLASS(tp13) == ML_C_TEMP, "pin7: Emerald (0,18) obj 13 flag 0x12 is TEMP");
    t = find_trainer(r, nrow, 615);  CHECK(t && ML_ROW_CLASS(t) == ML_C_PLAIN, "pin7: Rick 615 plain");
    t = find_trainer(r, nrow, 318);  CHECK(t && ML_ROW_CLASS(t) == ML_C_PLAIN, "pin7: Calvin 318 plain");
    t = find_trainer(r, nrow, 265);  CHECK(t && ML_ROW_CLASS(t) == ML_C_STORY, "pin7: Roxanne 265 story");
    t = find_trainer(r, nrow, 261);  CHECK(t && ML_ROW_CLASS(t) == ML_C_GATED, "pin7: Sidney 261 gated");
    t = find_trainer(r, nrow, 269);  CHECK(t && ML_ROW_CLASS(t) == ML_C_GATED, "pin7: Norman 269 gated");
    t = find_people_flag(r, nrow, 0x2F9); CHECK(t && ML_ROW_CLASS(t) == ML_C_PLAIN, "pin7: flag 0x2F9 People plain");
    t = find_people_flag(r, nrow, 0x2BF); CHECK(t && ML_ROW_CLASS(t) == ML_C_RESET, "pin7: flag 0x2BF People reset");
    t = find_trainer(r, nrow, 51);   /* Gabby & Ty 1: story only through temp flag 0x01 (resets on map load) */
    CHECK(t && ML_ROW_CLASS(t) == ML_C_PLAIN, "pin7: Emerald 51 (temp-flag-only after path) is plain");
    t = find_trainer(r, nrow, 65);   CHECK(t && ML_ROW_CLASS(t) == ML_C_STORY, "pin7: Emerald 65 story down a branch");
  }
  if (c.kind == ROM_FIRERED) {
    t = find_trainer(r, nrow, 414);  CHECK(t && ML_ROW_CLASS(t) == ML_C_STORY, "pin7: Brock 414 story");
    t = find_trainer(r, nrow, 416);
    CHECK(t && ML_ROW_CLASS(t) == (ML_AFTER_THROUGH_COND ? ML_C_STORY : ML_C_PLAIN), "pin7: FireRed 416 follows ML_AFTER_THROUGH_COND");
    t = find_trainer(r, nrow, 178);  CHECK(t && ML_ROW_CLASS(t) == ML_C_STORY, "pin7: FireRed 178 (Cinnabar quiz, taken call_if sets 0x265) story");
    t = find_people_flag(r, nrow, 0x28); CHECK(t && ML_ROW_CLASS(t) == ML_C_OBJECT, "pin7: FireRed flag 0x28 story object");
    int mi = map_index(m, nmap, 10, 14); const MlRow* hc = 0;
    for (int i = 0; i < nrow && mi >= 0; i++)
      if (ML_ROW_LIST(&r[i]) == ML_LIST_HIDDEN && r[i].map == mi && r[i].id == 0 && r[i].spare == 10) hc = &r[i];
    CHECK(hc != 0, "pin7: FireRed (10,14) hidden COINS x10 row");
    if (hc) { static RomScriptWin w3; char nmb[48]; memset(&w3, 0, sizeof w3);
      CHECK(ml_row_name(&c, &w3, NULL, hc, 0, ml_trainers_ok(buf), nmb, sizeof nmb) && strcmp(nmb, "COINS x10") == 0, "pin7: hidden name '%s'", nmb); }
  }
  if (c.kind != ROM_EMERALD && c.kind != ROM_FIRERED) {
    /* one plain, one story, one gated per ROM, from the derived lists */
    t = find_trainer(r, nrow, e->story[0]); CHECK(t && ML_ROW_CLASS(t) == ML_C_STORY, "pin7: %s story %d", nm, e->story[0]);
    t = find_trainer(r, nrow, e->gated[0]); CHECK(t && ML_ROW_CLASS(t) == ML_C_GATED, "pin7: %s gated %d", nm, e->gated[0]);
  }
  if (c.kind == ROM_EMERALD) pin_two_refs(&c, f, sz);
  if (c.kind == ROM_EMERALD) pin_bad_table(&c, f, sz);
  /* a row name for every trainer row never fails */
  { static RomScriptWin w4; char nb[64]; memset(&w4, 0, sizeof w4); int bad = 0;
    for (int i = 0; i < nrow; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_TRAINERS && !ml_row_name(&c, &w4, NULL, &r[i], 0, ml_trainers_ok(buf), nb, sizeof nb)) bad++;
    CHECK(bad == 0, "pin7: %d trainer rows without a name", bad); }

  /* B513-N: a People row on a retail ROM names its role (obj_role.c): the gift giver's story name, else the graphics id's role;
   * a hack-ROM context (ident forced != retail) keeps today's first text line (== the NULL-map call). Names recorded 2026-12-10. */
  { static uint8_t b3[20000]; static RomScriptWin w5; char nb[64], hb[64], zb[64];
    memset(&w5, 0, sizeof w5); memcpy(b3, buf, sizeof b3);
    static const struct { uint8_t g, n, i; const char* want; } ov[] = {
      { 0, 5, 15, "Berry man" }, { 0, 26, 16, "Berry girl" }, { 0, 29, 13, "Crush man" }, { 0, 35, 22, "Berry lady" },
      { 17, 1, 2, "Flower girl" }, { 31, 0, 0, "Berry Master" }, { 31, 0, 1, "Berry wife" } };
    static const struct { uint8_t g, n, i; const char* want; } plain[] = {
      { 0, 16, 0, "Youngster" }, { 0, 15, 0, "Girl" }, { 0, 15, 1, "Fisher" }, { 0, 15, 2, "Ninja boy" } };
    int nr3 = 0, ov_ok = 0, plain_ok = 0, hack_bad = 0, hackdiff = 0, g95 = 0, g95_ok = 0, rows = 0, bad_gfx = 0;
    const int tab = ml_group_table(c.kind);
    const bool rse = c.kind == ROM_EMERALD || c.kind == ROM_RUBY || c.kind == ROM_SAPPHIRE;
    for (int mi = 0; mi < nmap; mi++) {
      int more = -1, k = ml_map_extras(&c, b3, mi, &more);
      const MlRow* er = ml_rows(&c, b3, &nr3); er += nr3;
      for (int j = 0; j < k; j++) {
        RomCtx hc = c; hc.ident = ROM_ID_RETAIL + 1;
        if (!ml_row_name(&c, &w5, &m[mi], &er[j], "", true, nb, sizeof nb) || !ml_row_name(&hc, &w5, &m[mi], &er[j], "", true, hb, sizeof hb) ||
            !ml_row_name(&c, &w5, NULL, &er[j], "", true, zb, sizeof zb)) { bad_gfx++; continue; }
        rows++;
        if (strcmp(hb, zb) != 0) hack_bad++;                    /* hack ROM == the no-map (today's) name */
        if (strcmp(nb, hb) != 0) hackdiff++;
        for (unsigned q = 0; q < sizeof ov / sizeof ov[0]; q++) if (ov[q].g == m[mi].group && ov[q].n == m[mi].num && ov[q].i == er[j].idx && rse) { if (!strcmp(nb, ov[q].want)) ov_ok++; else printf("  override %u.%u/%u reads '%s'\n", ov[q].g, ov[q].n, ov[q].i, nb); }
        for (unsigned q = 0; q < sizeof plain / sizeof plain[0]; q++) if (plain[q].g == m[mi].group && plain[q].n == m[mi].num && plain[q].i == er[j].idx && rse) { if (!strcmp(nb, plain[q].want)) plain_ok++; else printf("  plain %u.%u/%u reads '%s' want '%s'\n", plain[q].g, plain[q].n, plain[q].i, nb, plain[q].want); }
        uint8_t gfx; bool inv;
        if (c.kind == ROM_RUBY && ML_ROW_CLASS(&er[j]) != ML_C_OBJECT && ml_row_gfx(&c, &m[mi], &er[j], &gfx, &inv) && gfx == 95 && !inv && !or_named(tab, m[mi].group, m[mi].num, er[j].idx)) { g95++; if (!strcmp(nb, "Machoke")) g95_ok++; }
      }
    }
    if (c.kind == ROM_RUBY)                                     /* the scanned People rows (own hide flag) too: gfx 95 is Machoke in Ruby, Vigoroth in Emerald */
      for (int i = 0; i < nrow; i++) {
        uint8_t gfx; bool inv;
        if (ML_ROW_LIST(&r[i]) != ML_LIST_PEOPLE || ML_ROW_CLASS(&r[i]) == ML_C_OBJECT || r[i].map >= nmap || !ml_row_gfx(&c, &m[r[i].map], &r[i], &gfx, &inv) || gfx != 95 || inv) continue;
        if (!ml_row_name(&c, &w5, &m[r[i].map], &r[i], "", true, nb, sizeof nb)) continue;
        g95++; if (!strcmp(nb, "Machoke")) g95_ok++;
      }
    printf("  %s: role names: %d rows, %d differ from the hack-ROM text, %d override rows right, %d plain rows right, Ruby gfx 95 rows %d\n", nm, rows, hackdiff, ov_ok, plain_ok, g95);
    CHECK(bad_gfx == 0 && rows > 0, "B513-N: %s every extras row names (%d without)", nm, bad_gfx);
    CHECK(hack_bad == 0, "B513-N: %s a hack-ROM context reads today's first words (%d rows differ from the no-map name)", nm, hack_bad);
    CHECK(hackdiff > 100, "B513-N: %s the retail ROM prints role names (%d rows differ)", nm, hackdiff);
    if (rse) {
      CHECK(ov_ok == 7, "B513-N: %s the 7 gift / daily givers read their override (%d)", nm, ov_ok);
      CHECK(plain_ok == 4, "B513-N: %s Oldale/Pacifidlog-area People rows read plain roles (%d of 4)", nm, plain_ok);
    }
    if (c.kind == ROM_RUBY) CHECK(g95 > 0 && g95 == g95_ok, "B513-N: Ruby gfx 95 reads Machoke (%d of %d)", g95_ok, g95);
  }

  /* S5b filter pins (ml_filter / state words / xy / overlay cap). The flag callback is a fixed rule so the
   * expected counts are independent sums over the rows. */
  { static uint16_t out[1200];
    MlFilterEnv env = { flag_even, 0 };
    MlFilter f; memset(&f, 0, sizeof f);
    int cI = ml_counts(&c, buf, ML_LIST_ITEMS, -1), cH = ml_counts(&c, buf, ML_LIST_HIDDEN, -1);
    CHECK(ml_filter(r, nrow, ML_LIST_ITEMS, &f, -1, &env, out, 1200) == cI, "pin-f: Items all == %d", cI);
    CHECK(ml_filter(r, nrow, ML_LIST_HIDDEN, &f, -1, &env, out, 1200) == cH, "pin-f: Hidden all == %d", cH);
    CHECK(ml_filter(r, nrow, ML_LIST_ITEMS, &f, -1, &env, out, 5) == 5, "pin-f: the cap stops the fill");
    /* show: open + done == all, and each equals an independent count under the even-flag rule */
    for (int li = 0; li < ML_LISTS; li++) {
      int all = 0, ev = 0; for (int i = 0; i < nrow; i++) if (ML_ROW_LIST(&r[i]) == li) { all++; if ((r[i].flag & 1) == 0) ev++; }
      f.show = ML_SHOW_OPEN; int o = ml_filter(r, nrow, li, &f, -1, &env, out, 1200);
      f.show = ML_SHOW_DONE; int d = ml_filter(r, nrow, li, &f, -1, &env, out, 1200);
      CHECK(o + d == all && d == ev, "pin-f: list %d show open %d + done %d == %d (even %d)", li, o, d, all, ev);
      f.show = ML_SHOW_ALL; }
    /* item types partition Items and Hidden; COINS (hidden item 0) is Other */
    for (int li = ML_LIST_ITEMS; li <= ML_LIST_HIDDEN; li++) {
      int sum = 0; for (int t2 = ML_TYPE_ITEMS; t2 < ML_TYPES; t2++) { f.type = (uint8_t)t2;
        sum += ml_filter(r, nrow, li, &f, -1, &env, out, 1200); }
      f.type = ML_TYPE_ALL;
      CHECK(sum == (li == ML_LIST_ITEMS ? cI : cH), "pin-f: list %d types partition (%d)", li, sum); }
    { f.type = ML_TYPE_OTHER; int oth = ml_filter(r, nrow, ML_LIST_HIDDEN, &f, -1, &env, out, 1200); int coins = 0;
      for (int i = 0; i < nrow; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_HIDDEN && r[i].id == 0) coins++;
      CHECK(oth >= coins, "pin-f: Hidden Other %d holds the %d COINS rows", oth, coins); f.type = ML_TYPE_ALL; }
    { f.type = ML_TYPE_BALLS; int b = ml_filter(r, nrow, ML_LIST_ITEMS, &f, -1, &env, out, 1200); f.type = ML_TYPE_ALL;
      CHECK(b > 0 && b < cI, "pin-f: Items Poke Balls %d of %d", b, cI); }
    /* trainers: class split == the counted classes; people: switchable == plain + object, fixed == temp + reset */
    f.opt = 1; CHECK(ml_filter(r, nrow, ML_LIST_TRAINERS, &f, -1, &env, out, 1200) == tp, "pin-f: trainers plain %d", tp);
    f.opt = 2; CHECK(ml_filter(r, nrow, ML_LIST_TRAINERS, &f, -1, &env, out, 1200) == ts, "pin-f: trainers story %d", ts);
    f.opt = 3; CHECK(ml_filter(r, nrow, ML_LIST_TRAINERS, &f, -1, &env, out, 1200) == tg, "pin-f: trainers gated %d", tg);
    f.opt = 1; CHECK(ml_filter(r, nrow, ML_LIST_PEOPLE, &f, -1, &env, out, 1200) == pp + po + pg, "pin-f: people switchable %d", pp + po + pg);
    f.opt = 2; CHECK(ml_filter(r, nrow, ML_LIST_PEOPLE, &f, -1, &env, out, 1200) == pt + pr, "pin-f: people fixed %d", pt + pr);
    f.opt = 0;
    /* where: this map, summed over every map, is the list once */
    for (int li = 0; li < ML_LISTS; li++) {
      int sum = 0; f.where = ML_WHERE_MAP;
      for (int mi2 = 0; mi2 < nmap; mi2++) sum += ml_filter(r, nrow, li, &f, mi2, &env, out, 1200);
      f.where = ML_WHERE_GAME;
      CHECK(sum == ml_counts(&c, buf, li, -1), "pin-f: list %d where-map partitions (%d)", li, sum); }
    /* state words: every (list, class, flag) names something, and the gate / reset words do not follow the flag */
    CHECK(strcmp(ml_state_word(ML_LIST_TRAINERS, ML_C_GATED, true), PDNA_ML_S_GATE) == 0 &&
          strcmp(ml_state_word(ML_LIST_PEOPLE, ML_C_RESET, false), PDNA_ML_S_RESETS) == 0 &&
          strcmp(ml_state_word(ML_LIST_PEOPLE, ML_C_TEMP, true), PDNA_ML_S_TEMP) == 0 &&
          strcmp(ml_state_word(ML_LIST_ITEMS, ML_C_PLAIN, true), PDNA_ML_S_TAKEN) == 0 &&
          strcmp(ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, false), PDNA_ML_S_READY) == 0 &&
          strcmp(ml_state_word(ML_LIST_PEOPLE, ML_C_OBJECT, true), PDNA_ML_S_HIDDEN) == 0, "pin-f: state words");
    /* overlay: two u16 arrays of ml_list_cap() hold the biggest list; the trainer bitmap fits before the rows */
    int big = cI; if (cH > big) big = cH; if (cT > big) big = cT; if (cP > big) big = cP;
    CHECK(ml_list_cap(&L) >= big && 2 * (int)ml_list_cap(&L) * 2 <= (int)(L.off_tseen - L.off_events),
          "pin-f: overlay cap %d >= biggest list %d", ml_list_cap(&L), big);
    CHECK(L.off_rows - L.off_tseen >= (uint32_t)((ntr + 7) / 8), "pin-f: trainer bitmap fits (%u B)", (unsigned)(L.off_rows - L.off_tseen));
    /* ml_row_xy: an object row and (where any) a hidden row read an in-range position */
    { int ok_o = 0, ok_h = 0, bad = 0, tried = 0;
      for (int i = 0; i < nrow && tried < 40; i += 7) { int x = -1, y = -1; tried++;
        if (ML_ROW_LIST(&r[i]) == ML_LIST_HIDDEN) { if (ml_row_xy(&c, &m[r[i].map], &r[i], &x, &y)) ok_h++; else bad++; }
        else { if (ml_row_xy(&c, &m[r[i].map], &r[i], &x, &y)) ok_o++; else bad++; }
        if (x < -8 || y < -8 || x > 1000 || y > 1000) bad++; }
      CHECK(bad == 0 && ok_o > 0, "pin-f: ml_row_xy object %d hidden %d bad %d", ok_o, ok_h, bad); }
  }
  fclose(f);
}

/* F1: the row-name copy never writes past the caller's name[40] (R/S has 41-char names; nb is 48 B). */
static void test_fit_name(void) {
  CHECK(ml_ci_contains("LEADER ROXANNE", "rox") && !ml_ci_contains("ROX", "roxy"), "ci fold");
  char nb[48];
  memset(nb, 'x', 47); nb[47] = 0;
  struct { char name[40]; unsigned char guard[8]; } t;
  for (int mark = 0; mark < 2; mark++) {
    memset(&t, 0xA5, sizeof t);
    ml_fit_name(t.name, (int)sizeof t.name, nb, mark != 0);
    int ok = 1;
    for (int i = 0; i < 8; i++) if (t.guard[i] != 0xA5) ok = 0;
    CHECK(ok, "fit_name guard bytes intact (mark %d)", mark);
    CHECK(t.name[39] == 0 && (int)strlen(t.name) == 39, "fit_name terminated at 39 (mark %d)", mark);
    CHECK((t.name[0] == '!') == (mark != 0), "fit_name marker (mark %d)", mark);
  }
}

/* ---- P450-S6: the touched mask, the rollback and the switch kinds (pure, no ROM) ---- */
static void test_mask(void) {
  uint8_t m[ML_MASK_BYTES], sb1[16000];
  memset(m, 0, sizeof m); memset(sb1, 0, sizeof sb1);
  CHECK(!ml_mask_any(m), "an empty mask has nothing");
  CHECK(ml_mask_flip(m, 0x3E8) && ml_mask_any(m), "flip sets a bit");
  CHECK(ml_mask_flip(m, 0x3E8) && !ml_mask_any(m), "a double flip leaves the mask empty");
  CHECK(!ml_mask_flip(m, -1) && !ml_mask_flip(m, ML_MASK_BITS) && !ml_mask_any(m), "out of range is refused");
  CHECK(ml_mask_flip(m, 0) && ml_mask_flip(m, 2399) && m[0] == 1 && m[299] == 0x80, "first and last bits");
  pk_flag_set(sb1, PK_EMERALD, 0, true); pk_flag_set(sb1, PK_EMERALD, 2399, true);
  pk_flag_set(sb1, PK_EMERALD, 77, true);                       /* untouched bystander */
  CHECK(ml_mask_rollback(m, sb1, PK_EMERALD) == 2, "rollback flips exactly the masked flags");
  CHECK(!pk_flag_get(sb1, PK_EMERALD, 0) && !pk_flag_get(sb1, PK_EMERALD, 2399) && pk_flag_get(sb1, PK_EMERALD, 77),
        "rollback restores the masked flags and leaves the others");
  ml_mask_clear(m);
  CHECK(!ml_mask_any(m), "clear empties the mask");
  CHECK(ml_mask_rollback(m, sb1, PK_EMERALD) == 0 && ml_mask_rollback(0, sb1, PK_EMERALD) == 0, "an empty or null mask rolls back nothing");
  /* the switch kinds (design 4) */
  CHECK(ml_sw_kind(ML_LIST_ITEMS, ML_C_PLAIN, true) == ML_SW_FREE, "item free");
  CHECK(ml_sw_kind(ML_LIST_HIDDEN, ML_C_GATED, false) == ML_SW_NO_GATE, "hidden gated refused");
  CHECK(ml_sw_kind(ML_LIST_TRAINERS, ML_C_PLAIN, false) == ML_SW_FREE, "plain trainer free");
  CHECK(ml_sw_kind(ML_LIST_TRAINERS, ML_C_STORY, false) == ML_SW_WARN_TRAINER_BEATEN, "story trainer, flag clear (ready) -> beaten warning");
  CHECK(ml_sw_kind(ML_LIST_TRAINERS, ML_C_STORY, true) == ML_SW_WARN_TRAINER_READY, "story trainer, flag set (beaten) -> ready warning");
  CHECK(ml_sw_kind(ML_LIST_TRAINERS, ML_C_GATED, true) == ML_SW_NO_GATE, "gated trainer refused");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_PLAIN, true) == ML_SW_WARN_PEOPLE, "plain person warns");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_OBJECT, true) == ML_SW_WARN_OBJECT, "object person warns");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_TEMP, true) == ML_SW_NO_TEMP, "temp person refused");
  CHECK(ml_sw_kind(ML_LIST_PEOPLE, ML_C_RESET, true) == ML_SW_NO_RESET, "reset person refused");
}

int main(int argc, char** argv) {
  test_mask();
  test_fit_name();
  static uint8_t buf[20000] __attribute__((aligned(4)));
  int tested = 0;
  for (int i = 1; i < argc; i++) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) continue;
    RomCtx c; fseek(f, 0, SEEK_END); uint32_t sz = (uint32_t)ftell(f); fseek(f, 0, SEEK_SET);
    bool ok = rom_open(&c, file_read, f, sz);
    fclose(f);
    if (!ok) continue;
    int which = c.kind == ROM_EMERALD ? 0 : c.kind == ROM_RUBY ? 1 : c.kind == ROM_SAPPHIRE ? 2 : c.kind == ROM_FIRERED ? 3 : 4;
    tested++;
    test_rom(argv[i], which, buf);
  }
  if (!tested) printf("SKIP (no ROM supplied/found) -- pure checks only\n");
  printf("\n%d checks, %d failed\n", g_ran, g_fail);
  if (!g_fail) printf("OK: host_maplist_test (0 failures)\n");
  return g_fail ? 1 : 0;
}

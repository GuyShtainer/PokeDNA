/* B559-B: the second-copy writer (source/save_place.c) on a RAM disk with power cuts. Tests T1-T10 of the B559 brief, T11-T16 of its review.
 *
 *   cc -std=c11 -O2 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_second_copy_test.c source/savefile.c source/save_place.c source/save_second.c source/log.c source/gen3_save.c \
 *      source/gen2_save.c source/gen1_save.c source/journal.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c \
 *      tests/hostfat/xcheck.c -o /tmp/host_second_copy_test
 *
 * Inputs: tests/fixtures/POKEMON_EMER_BPEE00.sav; $PDNA_ROMS/gb/{Crystal,Gold,Red}.sav; $PDNA_ROMS/Emerald.sav (the plan's
 * first-save write counts were measured on it: they depend on the file, the later-save counts do not). A missing one
 * prints "skipped".
 *
 * The game model below is written from numbers only (sector layout, chunk sizes, sum ranges): it shares no verdict code
 * with the writer. Gen 3 loads the newer good slot; Gen 2 the primary block, else the backup; Gen 1 has one sum. */
#include "pdna_paths.h"
#include <stdint.h>
#include <stdbool.h>

#include "fatfix.h"
#include "savefile.h"
#include "save_place.h"
#include "save_second.h"
#include "gen2_save.h"
#include "gen3_save.h"

static int g_fail = 0, g_check = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

#define IMG 131072u
typedef struct { const char* name; const char* path; uint32_t len; int gen; const uint8_t* src; G2Version ver; } Game;
static uint8_t g_em[IMG], g_cr[IMG], g_rd[IMG], g_go[IMG];
static Game G_EM = { "Emerald", "/GBA/Pokemon/Emerald.sav", IMG, 3, g_em, G2_VER_NONE };
static Game G_CR = { "Crystal", "/GBA/Pokemon/Crystal.sav", 32768, 2, g_cr, G2_VER_CRYSTAL };
static Game G_GO = { "Gold", "/GBA/Pokemon/Gold.sav", 32768, 2, g_go, G2_VER_GS };
static Game G_RD = { "Red", "/GBA/Pokemon/Red.sav", 32768, 1, g_rd, G2_VER_NONE };

static size_t slurp(const char* path, uint8_t* dst, size_t cap) {
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  size_t n = fread(dst, 1, cap, f);
  fclose(f);
  return n;
}

/* ---- the card ------------------------------------------------------------------------------------ */
static bool card_read(const char* path, uint8_t* dst, uint32_t len) {
  FIL f; UINT br = 0;
  if (f_open(&f, path, FA_READ) != FR_OK) return false;
  bool ok = f_size(&f) == len && f_read(&f, dst, len, &br) == FR_OK && br == len;
  f_close(&f);
  return ok;
}
static bool card_is(const char* path, const uint8_t* want, uint32_t len) {
  static uint8_t t[IMG];
  return card_read(path, t, len) && memcmp(t, want, len) == 0;
}
static void reboot(void) { fx_knobs_off(); fx_remount(); }
static void copy_name(const Game* g, char* out, const char* ext) { if (!ss_name(g->path, out, SF_PATH_MAX, ext)) out[0] = 0; }

/* ---- edits --------------------------------------------------------------------------------------- */
static uint8_t* sect(uint8_t* b, int slot, int pos) { return b + (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)pos * G3_SECTOR_SIZE; }
static void fixck(uint8_t* s) { uint16_t c = gen3_checksum(s, G3_SECTOR_DATA_SIZE); s[G3_OFF_CHECKSUM] = (uint8_t)c; s[G3_OFF_CHECKSUM + 1] = (uint8_t)(c >> 8); }
static int active_slot(const uint8_t* img) { Gen3SaveInfo in; return gen3_parse(img, IMG, &in) ? in.slot : 0; }
static void g3_touch(uint8_t* img, int slot, int id, unsigned off, unsigned v) {
  uint8_t* s = sect(img, slot, gen3_find_section(img, slot, id));
  s[off] ^= (uint8_t)v;
  fixck(s);
}
static void g2_fix(uint8_t* img, G2Version v) {
  const G2MirrorRegion* r;
  int n = g2_mirror_map(v, &r);
  for (int i = 0; i < n; i++) memcpy(img + r[i].dest, img + r[i].from, r[i].to - r[i].from + 1u);
  uint16_t p = g2_checksum_primary(img, v), b = g2_checksum_backup(img, v);
  img[g2_checksum_primary_off(v)] = (uint8_t)p; img[g2_checksum_primary_off(v) + 1] = (uint8_t)(p >> 8);
  img[g2_checksum_backup_off(v)] = (uint8_t)b; img[g2_checksum_backup_off(v) + 1] = (uint8_t)(b >> 8);
}
static void g1_fix(uint8_t* img) {
  uint8_t s = 0;
  for (uint32_t i = 0x2598; i < 0x3523; i++) s = (uint8_t)(s + img[i]);
  img[0x3523] = (uint8_t)~s;
}
enum { E_TWO = 0, E_ALL, E_BOTH, E_PARTY, E_BOX, E_ACTIVE, E_COUNT, E_LAST };   /* Gen 3: two places / all 14 sections; GB: box+party / party / box */
/* Gen 2 only: E_ACTIVE = party + the active box (its start is in the primary sum's 512 bytes, its end is not), E_COUNT = party + only
 * that start, E_LAST = party + the end of Gold's box 14 (in the backup sum's 512 bytes). */
static void edit(const Game* g, uint8_t* img, int what, unsigned v) {
  if (g->gen == 3) {
    int a = active_slot(img);
    if (what == E_ALL) { for (int id = 0; id < 14; id++) g3_touch(img, a, id, 0x200, v); }
    else { g3_touch(img, a, 1, 0x200, v); g3_touch(img, a, 6, 0x300, v); }
    return;
  }
  if (what == E_BOTH || what == E_PARTY) img[g->gen == 2 ? 0x2870 : 0x2F40] ^= (uint8_t)v;
  if (what == E_BOTH || what == E_BOX) img[0x4100] ^= (uint8_t)v;
  if (what == E_ACTIVE || what == E_COUNT) { img[0x2870] ^= (uint8_t)v; img[(g->ver == G2_VER_CRYSTAL ? 0x2D10 : 0x2D6C) + 4] ^= (uint8_t)v; }
  if (what == E_ACTIVE) img[0x2F00] ^= (uint8_t)v;
  if (what == E_LAST) { img[0x2870] ^= (uint8_t)v; img[0x7E24] ^= (uint8_t)v; }
  if (what == E_BOX) img[0x6100] ^= (uint8_t)v;   /* "box only" touches two boxes (the plan's 13 writes / 3 refused) */
  if (g->gen == 2) g2_fix(img, g->ver); else g1_fix(img);
}

/* ---- the app's save, as the next slice will call the writer ------------------------------------------- */
static SfStatus app_save(const Game* g, uint8_t* img, uint32_t len, bool backup) {
  int slot = 0;
  bool shadow = false;
  if (len == IMG) {
    uint8_t dest[14];
    slot = active_slot(img);
    if (ss_shadow_map(img, slot, dest)) {
      bool ok = true;
      uint8_t* other = img + (uint32_t)(1 - slot) * G3_SLOT_BYTES;
      for (int s = 0; s < 14 && ok; s++)
        ok = sf_read_at(g->path, (uint32_t)slot * G3_SLOT_BYTES + (uint32_t)s * 4096u, other + (uint32_t)dest[s] * 4096u, 4096) == SF_OK;
      shadow = ok && ss_shadow_finish(img, slot);
      if (!shadow) {
        SfStatus st = sf_read_at(g->path, (uint32_t)(1 - slot) * G3_SLOT_BYTES, other, G3_SLOT_BYTES);
        if (st != SF_OK) return st;
      }
    }
  }
  SfStatus st = sf_second_save(g->path, img, len, slot, shadow);
  if (st != SF_OK) return st;
  if (backup) { st = sf_backup(g->path, NULL, 0); if (st != SF_OK) return st; }
  st = sf_put_in_place(g->path, img, len);
  if (st == SF_ERR_SIZE) st = sf_write_verified(g->path, img, len);
  return st;
}

/* ---- the game model ------------------------------------------------------------------------------ */
enum { J_OLD = 0, J_NEW, J_MIXED, J_REFUSED, J_LOST };
static uint32_t rd32le(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
/* Emerald: section id -> bytes summed (SaveBlock2 0xF2C; SaveBlock1 0x3D88 in 4; storage 0x83D0 in 9). */
static unsigned g3_chunk(int id) { return id == 0 ? 0xF2C : id == 4 ? 0xF08 : id == 13 ? 0x7D0 : 0xF80; }
static bool slot_good(const uint8_t* img, int slot, uint32_t* counter, int pos[14]) {
  for (int i = 0; i < 14; i++) pos[i] = -1;
  for (int s = 0; s < 14; s++) {
    const uint8_t* p = img + (uint32_t)slot * 0xE000u + (uint32_t)s * 0x1000u;
    unsigned id = p[0xFF4] | (p[0xFF5] << 8);
    if (rd32le(p + 0xFF8) != 0x08012025u || id >= 14 || pos[id] >= 0) return false;
    uint32_t sum = 0;
    for (unsigned i = 0; i < g3_chunk((int)id); i += 4) sum += rd32le(p + i);
    if ((uint16_t)((sum >> 16) + sum) != (p[0xFF6] | (p[0xFF7] << 8))) return false;
    if (s && rd32le(p + 0xFFC) != *counter) return false;
    *counter = rd32le(p + 0xFFC);
    pos[id] = s;
  }
  return true;
}
/* What the game has in memory after loading `img`; false = it does not load. */
static bool loaded(const Game* g, const uint8_t* img, uint8_t* out) {
  if (g->gen == 3) {
    uint32_t c0 = 0, c1 = 0; int p0[14], p1[14];
    bool a = slot_good(img, 0, &c0, p0), b = slot_good(img, 1, &c1, p1);
    if (!a && !b) return false;
    int use = (a && b) ? (c1 > c0) : (b ? 1 : 0);
    for (int id = 0; id < 14; id++) memcpy(out + id * 3968, img + use * 0xE000 + (use ? p1 : p0)[id] * 0x1000, 3968);
    return true;
  }
  memcpy(out, img, 32768);
  memset(out, 0, 0x0598);
  if (g->gen == 1) {
    uint8_t s = 0;
    for (uint32_t i = 0x2598; i < 0x3523; i++) s = (uint8_t)(s + img[i]);
    return (uint8_t)~s == img[0x3523];
  }
  const G2MirrorRegion* r;
  int n = g2_mirror_map(g->ver, &r);
  memset(out, 0, 0x0600);
  memset(out + 0x0C60, 0, g->ver == G2_VER_CRYSTAL ? 0x10 : 0x0B);
  uint32_t ps = g2_checksum_primary_off(g->ver), bs = g2_checksum_backup_off(g->ver);
  uint16_t psum = 0, bsum = 0;
  for (int i = 0; i < n; i++)
    for (uint32_t k = 0; k <= r[i].to - r[i].from; k++) { psum = (uint16_t)(psum + img[r[i].from + k]); bsum = (uint16_t)(bsum + img[r[i].dest + k]); }
  bool pok = psum == (img[ps] | (img[ps + 1] << 8)), bok = bsum == (img[bs] | (img[bs + 1] << 8));
  for (int i = 0; i < n; i++) {
    uint32_t m = r[i].to - r[i].from + 1u;
    memset(out + r[i].dest, 0, m);
    memcpy(out + r[i].from, img + (pok ? r[i].from : r[i].dest), m);
  }
  memset(out + ps, 0, 2); memset(out + bs, 0, 2);
  return pok || bok;
}
static int judge(const Game* g, const uint8_t* card, const uint8_t* old, const uint8_t* neu) {
  static uint8_t a[IMG], o[IMG], n[IMG];
  unsigned m = g->gen == 3 ? 14 * 3968 : 32768;
  if (!loaded(g, card, a)) return J_REFUSED;
  loaded(g, old, o); loaded(g, neu, n);
  if (memcmp(a, n, m) == 0) return J_NEW;
  return memcmp(a, o, m) == 0 ? J_OLD : J_MIXED;
}

/* ---- scenarios ----------------------------------------------------------------------------------- */
enum { S_FIRST = 0, S_LATER, S_AFTERGAME };
typedef struct {
  const Game* g; bool backup; int fi;
  uint8_t old[IMG], in[IMG], neu[IMG];   /* the .sav as it is; the app's image; what a good save leaves */
  unsigned writes; unsigned long reads;
} Base;
static uint8_t g_work[IMG], g_card[IMG];

/* The game's own save: the other slot becomes the newest, with one changed byte. */
static void game_save(const Game* g) {
  static uint8_t t[IMG];
  CHECK(card_read(g->path, t, g->len), "game save: read");
  int a = active_slot(t);
  uint32_t n = rd32le(sect(t, a, 0) + G3_OFF_COUNTER) + 1u;
  for (int s = 0; s < 14; s++) {
    uint8_t* d = sect(t, 1 - a, (s + 1) % 14);   /* the games rotate the sections by one each save */
    memcpy(d, sect(t, a, s), 4096);
    for (int i = 0; i < 4; i++) d[G3_OFF_COUNTER + i] = (uint8_t)(n >> (8 * i));
  }
  g3_touch(t, 1 - a, 2, 0x80, 0x5A);
  CHECK(fx_wr(g->path, t, g->len), "game save: write");
}

static SfStatus base_run(const Base* b) {   /* one save from the base state (the caller set the knobs) */
  memcpy(g_work, b->in, b->g->len);
  return app_save(b->g, g_work, b->g->len, b->backup);
}

/* Build a scenario and snapshot it. what: the edit of the save under test. */
static bool setup(Base* b, const Game* g, int fi, int scen, bool backup, int what) {
  memset(b, 0, sizeof *b); memset(g_work, 0, sizeof g_work); memset(g_card, 0, sizeof g_card);   /* a 64 KiB save must not see an older image */
  b->g = g; b->backup = backup; b->fi = fi;
  if (!fx_fresh(fi) || f_mkdir("/GBA") != FR_OK || f_mkdir("/GBA/Pokemon") != FR_OK || !fx_wr(g->path, g->src, g->len)) return false;
  if (scen != S_FIRST) {
    memcpy(g_work, g->src, g->len);
    edit(g, g_work, what, 0x11);
    CHECK(app_save(g, g_work, g->len, backup) == SF_OK, "%s: earlier save", g->name);
  }
  if (scen == S_AFTERGAME) game_save(g);
  reboot();
  if (!card_read(g->path, b->old, g->len)) return false;
  memcpy(b->in, b->old, g->len);
  edit(g, b->in, what, 0x24);
  rd_snapshot();
  rd_writes = 0;
  unsigned long r0 = rd_reads;
  SfStatus st = base_run(b);
  b->writes = (unsigned)rd_writes; b->reads = rd_reads - r0;
  memcpy(b->neu, g_work, g->len);
  CHECK(st == SF_OK && card_is(g->path, b->neu, g->len), "%s %s: a good save: %s", g->name, fx_name[fi], sf_status_str(st));
  return st == SF_OK;
}
static void base_restore(void) { fx_knobs_off(); rd_restore(); fx_remount(); }

/* ---- whole-disk copies for the second cut ------------------------------------------------------------ */
static void disk_save(uint8_t* d) { for (unsigned s = 0; s < rd_sector_count(); s++) memcpy(d + (size_t)s * 512, rd_sector(s), 512); }
static void disk_load(const uint8_t* d) { for (unsigned s = 0; s < rd_sector_count(); s++) memcpy(rd_sector(s), d + (size_t)s * 512, 512); fx_knobs_off(); fx_remount(); }

typedef struct { unsigned points, refused, mixed, lost, broken, unproven, unrepaired, copy_bad, second, second_bad, second_lost, late; } Tally;

/* Gen 2: is everything new but the two sums' pieces and the primary region? From then on the backup is one write from good. */
static bool only_primary_left(const Base* b, const uint8_t* card) {
  if (b->g->gen != 2) return false;
  const G2MirrorRegion* r;
  int n = g2_mirror_map(b->g->ver, &r);
  for (uint32_t a = 0x0600; a < 0x8000; a++) {
    bool skip = a / 512 == g2_checksum_primary_off(b->g->ver) / 512 || a / 512 == g2_checksum_backup_off(b->g->ver) / 512;
    for (int i = 0; i < n; i++) if (a >= r[i].from && a <= r[i].to) skip = true;
    if (!skip && card[a] != b->neu[a]) return false;
  }
  return true;
}

/* The repair of the broken state now on the card, cut at every one of its writes. */
static void second_cuts(const Base* b, int torn, int garbage, Tally* t) {
  uint8_t* d = malloc((size_t)rd_sector_count() * 512);
  if (!d) { printf("oom\n"); exit(2); }
  disk_save(d);
  rd_writes = 0;
  (void)sf_second_repair(b->g->path);
  unsigned n = (unsigned)rd_writes;
  for (unsigned j = 0; j < n; j++) {
    disk_load(d);
    rd_cut_sectors = (long)j; rd_cut_torn = torn; rd_cut_garbage = garbage;
    (void)sf_second_repair(b->g->path);
    reboot();
    t->second++;
    if (!card_read(b->g->path, g_card, b->g->len)) {   /* the directory sector of .sav is noise: only the copy is left */
      char copy[SF_PATH_MAX];
      copy_name(b->g, copy, ".sav");
      t->second_lost++;
      if (!card_is(copy, b->neu, b->g->len)) t->second_bad++;
      continue;
    }
    if (judge(b->g, g_card, b->old, b->neu) == J_MIXED) t->mixed++;
    if (card_is(b->g->path, b->neu, b->g->len)) continue;
    if (sf_second_check(b->g->path, b->g->len) != SF_SECOND_PROOF || sf_second_repair(b->g->path) != SF_OK) { t->second_bad++; continue; }
    reboot();
    if (!card_is(b->g->path, b->neu, b->g->len)) t->second_bad++;
  }
  disk_load(d);
  free(d);
}

static Tally sweep(const Base* b, int torn, int garbage, bool second) {
  Tally t = {0};
  const Game* g = b->g;
  char copy[SF_PATH_MAX];
  copy_name(g, copy, ".sav");
  for (unsigned k = 0; k < b->writes; k++) {
    base_restore();
    rd_cut_sectors = (long)k; rd_cut_torn = torn; rd_cut_garbage = garbage;
    (void)base_run(b);
    reboot();
    t.points++;
    if (!card_read(g->path, g_card, g->len)) {
      t.lost++;
      if (!card_is(copy, b->neu, g->len)) t.copy_bad++;
      continue;
    }
    int j = judge(g, g_card, b->old, b->neu);
    if (j == J_REFUSED) t.refused++;
    if (j == J_REFUSED && only_primary_left(b, g_card)) t.late++;
    if (j == J_MIXED) t.mixed++;
    if (memcmp(g_card, b->old, g->len) == 0 || memcmp(g_card, b->neu, g->len) == 0) continue;
    t.broken++;
    if (sf_second_check(g->path, g->len) != SF_SECOND_PROOF) { t.unproven++; continue; }
    if (second) second_cuts(b, torn, garbage, &t);
    SfStatus st = sf_second_repair(g->path);
    reboot();
    if (st != SF_OK || !card_is(g->path, b->neu, g->len)) t.unrepaired++;
  }
  return t;
}

static void show(const char* what, const Tally* t) {
  printf("  %-44s cuts %u: refused %u mixed %u lost %u broken %u unproven %u unrepaired %u", what, t->points, t->refused,
         t->mixed, t->lost, t->broken, t->unproven, t->unrepaired);
  if (t->second || t->second_bad) printf("; second cuts %u bad %u lost %u", t->second, t->second_bad, t->second_lost);
  printf("\n");
}
static void all_repaired(const char* what, const Tally* t) {
  CHECK(t->unproven == 0 && t->unrepaired == 0 && t->copy_bad == 0 && t->second_bad == 0,
        "%s: unproven %u unrepaired %u copy bad %u second bad %u", what, t->unproven, t->unrepaired, t->copy_bad, t->second_bad);
}

static Base B;

static void t1_t5(void) {
  printf("T1 Emerald, two-place edit\n");
  static const unsigned pin_later[3] = {40, 40, 40}, pin_bak[3] = {362, 554, 300}, pin_first[3] = {385, 451, 332};
  char what[96];
  for (int fi = 0; fi < FX_NFMT; fi++) {
    for (int bak = 0; bak <= 1; bak++) {
      if (!setup(&B, &G_EM, fi, S_LATER, bak != 0, E_TWO)) continue;
      printf("  writes, later save, backup %s, %s: %u (pinned %u), sectors read %lu\n", bak ? "on" : "off", fx_name[fi], B.writes,
             bak ? pin_bak[fi] : pin_later[fi], B.reads);
      CHECK(B.writes == (bak ? pin_bak[fi] : pin_later[fi]), "later save backup %d %s: %u writes", bak, fx_name[fi], B.writes);
      if (!bak && fi != 0) continue;
      if (!bak) continue;
      for (int torn = 0; torn <= 256; torn += 256) {
        Tally t = sweep(&B, torn, 0, false);
        snprintf(what, sizeof what, "later, backup on, %s, %s", fx_name[fi], torn ? "torn" : "clean");
        show(what, &t);
        CHECK(t.refused == 0 && t.mixed == 0 && t.lost == 0 && t.broken > 0, "%s: the game loads old or new", what);
        all_repaired(what, &t);
      }
    }
    if (setup(&B, &G_EM, fi, S_FIRST, false, E_TWO)) printf("  writes, first save, backup off, %s, the fixture: %u (not pinned)\n", fx_name[fi], B.writes);
    static uint8_t real[IMG];
    if (slurp(PDNA_ROMS "/Emerald.sav", real, IMG) != IMG) { printf("  skipped: no " PDNA_ROMS "/Emerald.sav\n"); continue; }
    static Game g;
    g = G_EM;
    g.src = real;
    if (setup(&B, &g, fi, S_FIRST, false, E_TWO)) {
      printf("  writes, first save, backup off, %s, Emerald.sav: %u (pinned %u)\n", fx_name[fi], B.writes, pin_first[fi]);
      CHECK(B.writes == pin_first[fi], "first save %s: %u writes", fx_name[fi], B.writes);
    }
  }
  int scens[2] = {S_FIRST, S_AFTERGAME};
  for (int i = 0; i < 2; i++) {
    if (!setup(&B, &G_EM, 0, scens[i], false, E_TWO)) continue;
    if (i == 1) printf("  writes, after a game save, backup off, FAT16: %u\n", B.writes);
    Tally t = sweep(&B, 0, 0, false);
    show(i ? "after a game save, FAT16, clean" : "first save, FAT16, clean", &t);
    CHECK(t.refused == 0 && t.mixed == 0 && t.lost == 0 && t.broken > 0, "scenario %d: the game loads old or new", i);
    all_repaired("T1 first/after", &t);
  }
  printf("T5 second cut (T1 later, backup off; T4 noise)\n");
  if (setup(&B, &G_EM, 0, S_LATER, false, E_TWO)) {
    Tally t = sweep(&B, 0, 0, true);
    show("later, backup off, FAT16, clean", &t);
    CHECK(t.refused == 0 && t.mixed == 0 && t.lost == 0 && t.broken > 0 && t.second > 0, "T5 clean: old or new");
    all_repaired("T5 clean", &t);
    t = sweep(&B, 0, 1, true);
    printf("T4 noise\n");
    show("later, backup off, FAT16, noise", &t);
    CHECK(t.lost == 1, "noise: %u points where the file is lost (pinned 1)", t.lost);
    CHECK(t.broken > 0 && t.second > 0, "noise: broken states exist");
    all_repaired("T4 noise", &t);
  }
}

static void t2(void) {
  printf("T2 all 14 sections edited\n");
  if (!setup(&B, &G_EM, 0, S_LATER, false, E_ALL)) return;
  Tally t = sweep(&B, 0, 0, false);
  show("all sections, FAT16, clean", &t);
  CHECK(t.mixed == 0 && t.refused == 0 && t.lost == 0 && t.broken > 0, "T2: 0 mixed");
  all_repaired("T2", &t);
}

static void t3(void) {
  printf("T3 Game Boy, later save, backup off, FAT16, clean\n");
  static const struct { int game, what; unsigned writes, refused; const char* name; } c[] = {
    {0, E_BOTH, 17, 2, "Crystal box+party"}, {0, E_PARTY, 15, 0, "Crystal party only"}, {0, E_BOX, 13, 3, "Crystal box only"},
    {1, E_BOTH, 12, 3, "Red box+party"}, {1, E_PARTY, 10, 2, "Red party only"},
  };
  static bool have[2];
  have[0] = slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) == 32768;
  have[1] = slurp(PDNA_ROMS "/gb/Red.sav", g_rd, sizeof g_rd) == 32768;
  if (!have[0]) printf("  skipped: no " PDNA_ROMS "/gb/Crystal.sav\n");
  if (!have[1]) printf("  skipped: no " PDNA_ROMS "/gb/Red.sav\n");
  for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
    if (!have[c[i].game] || !setup(&B, c[i].game ? &G_RD : &G_CR, 0, S_LATER, false, c[i].what)) continue;
    Tally t = sweep(&B, 0, 0, true);
    show(c[i].name, &t);
    CHECK(B.writes == c[i].writes, "%s: %u writes (pinned %u)", c[i].name, B.writes, c[i].writes);
    CHECK(t.refused == c[i].refused, "%s: %u refused (pinned %u)", c[i].name, t.refused, c[i].refused);
    CHECK(t.mixed == 0 && t.lost == 0 && t.broken > 0, "%s: mixed %u lost %u", c[i].name, t.mixed, t.lost);
    CHECK(t.late <= 1, "%s: %u cuts do not load although only the primary block is left to write", c[i].name, t.late);
    all_repaired(c[i].name, &t);
  }
}

/* T6: the rule for a status. SF_OK only with the new image on the card; other codes but TORN only with .sav unchanged. */
static unsigned g_noshadow = 0;
static void t6_one(const char* what, unsigned long i, SfStatus st, unsigned* n, unsigned* bad) {
  char copy[SF_PATH_MAX];
  reboot();
  (*n)++;
  bool ok = true;
  /* "the new image" is the one this run handed over: B.neu, or (the shadow could not be read) the same edit without it. */
  if (st == SF_OK) {
    ok = card_is(B.g->path, g_work, B.g->len) && memcmp(g_work + active_slot(B.neu) * G3_SLOT_BYTES, B.neu + active_slot(B.neu) * G3_SLOT_BYTES, G3_SLOT_BYTES) == 0;
    if (memcmp(g_work, B.neu, B.g->len)) g_noshadow++;
  }
  else if (st == SF_ERR_TORN) { copy_name(B.g, copy, ".sav"); ok = card_is(copy, g_work, B.g->len); }
  else ok = card_is(B.g->path, B.old, B.g->len);
  if (!ok) { if ((*bad)++ < 3) printf("  %s %lu: status \"%s\" does not match the card\n", what, i, sf_status_str(st)); }
}
static void t6(void) {
  printf("T6 a refused write, a failed read, a lying card\n");
  if (!setup(&B, &G_EM, 0, S_LATER, false, E_TWO)) return;
  unsigned nw = 0, bw = 0, nr = 0, br = 0, nl = 0, bl = 0;
  for (unsigned k = 0; k < B.writes; k++) { base_restore(); rd_fail_at = (long)k; SfStatus st = base_run(&B); t6_one("refused write", k, st, &nw, &bw); }
  for (unsigned long k = 0; k < B.reads; k++) { base_restore(); rd_fail_read_at = (long)k; SfStatus st = base_run(&B); t6_one("failed read", k, st, &nr, &br); }
  for (unsigned k = 0; k < B.writes; k++) { base_restore(); rd_lie_after = (long)k; SfStatus st = base_run(&B); t6_one("lying from", k, st, &nl, &bl); }
  printf("  refused write %u points, bad %u; failed read %u points, bad %u; lying %u points, bad %u\n", nw, bw, nr, br, nl, bl);
  printf("  runs that saved without the shadow (its read failed): %u\n", g_noshadow);
  CHECK(nw > 0 && bw == 0, "T6 writes: %u bad", bw);
  CHECK(nr > 0 && br == 0, "T6 reads: %u bad", br);
  CHECK(nl > 0 && bl == 0, "T6 lying: %u bad", bl);
}

/* Sectors of a contiguous file on a fresh volume. */
static bool in_file(const char* path, unsigned lba) {
  FIL f;
  if (f_open(&f, path, FA_READ) != FR_OK) return false;
  unsigned first = (unsigned)(fx_fs.database + (LBA_t)(f.obj.sclust - 2) * fx_fs.csize);
  unsigned n = (unsigned)((f_size(&f) + 511) / 512);
  f_close(&f);
  return lba >= first && lba < first + n;
}
static void t7(void) {
  printf("T7 what a later save touches\n");
  if (!setup(&B, &G_EM, 0, S_LATER, false, E_TWO)) return;
  base_restore();
  rd_fattime_now = 0x5D2154A1u;   /* another time of day: the directory entries change */
  CHECK(base_run(&B) == SF_OK, "T7 save");
  rd_fattime_now = 0;
  static unsigned ch[512];
  unsigned n = rd_changed(ch, 512), sav = 0, cp = 0, rec = 0, fat = 0, other = 0;
  char copy[SF_PATH_MAX], recn[SF_PATH_MAX];
  copy_name(&G_EM, copy, ".sav"); copy_name(&G_EM, recn, ".rec");
  unsigned fat0 = (unsigned)fx_fs.fatbase, fat1 = fat0 + (unsigned)(fx_fs.fsize * fx_fs.n_fats);
  for (unsigned i = 0; i < n && i < 512; i++) {
    if (ch[i] >= fat0 && ch[i] < fat1) fat++;
    else if (in_file(G_EM.path, ch[i])) sav++;
    else if (in_file(copy, ch[i])) cp++;
    else if (in_file(recn, ch[i])) rec++;
    else other++;
  }
  printf("  changed sectors %u: .sav %u, copy %u, record %u, FAT %u, other (directories) %u\n", n, sav, cp, rec, fat, other);
  CHECK(n <= 512 && fat == 0 && sav > 0 && cp > 0 && rec > 0 && rec <= 2 && other == 2, "T7: only data, two directory sectors, the record");
}

static void t8(void) {
  printf("T8 after SF_ERR_TORN: repair, then another save cut at every write\n");
  if (!setup(&B, &G_EM, 0, S_LATER, false, E_TWO)) return;
  static uint8_t second[IMG];
  memcpy(second, B.neu, IMG);
  unsigned torn_at = 0, ntorn = 0;
  for (unsigned k = 0; k < B.writes; k++) {
    base_restore(); rd_cut_sectors = (long)k;
    if (base_run(&B) == SF_ERR_TORN) { if (!ntorn) torn_at = k; ntorn++; }
  }
  CHECK(ntorn > 0, "T8: some cut reports SF_ERR_TORN");
  base_restore(); rd_cut_sectors = (long)(torn_at + ntorn / 2);
  CHECK(base_run(&B) == SF_ERR_TORN, "T8: torn again");
  reboot();
  CHECK(sf_second_repair(G_EM.path) == SF_OK && card_is(G_EM.path, second, IMG), "T8: repair after TORN");
  reboot();
  memcpy(B.old, second, IMG); memcpy(B.in, second, IMG);
  edit(&G_EM, B.in, E_TWO, 0x48);
  rd_snapshot(); rd_writes = 0;
  CHECK(base_run(&B) == SF_OK, "T8: the next save");
  unsigned w = (unsigned)rd_writes, bad = 0;
  memcpy(B.neu, g_work, IMG);
  char copy[SF_PATH_MAX];
  copy_name(&G_EM, copy, ".sav");
  for (unsigned k = 0; k < w; k++) {
    base_restore(); rd_cut_sectors = (long)k;
    (void)base_run(&B);
    reboot();
    bool sav_whole = card_is(G_EM.path, B.old, IMG) || card_is(G_EM.path, B.neu, IMG);
    bool copy_whole = card_is(copy, B.old, IMG) || card_is(copy, B.neu, IMG);
    if (!sav_whole && !copy_whole) bad++;
  }
  printf("  %u cuts report TORN; next save: %u cuts, neither whole at %u\n", ntorn, w, bad);
  CHECK(w > 0 && bad == 0, "T8: copy or .sav whole each time (%u)", bad);
}

static void t9(void) {
  printf("T9 tail, shorter .sav, missing .sav\n");
  static uint8_t a[IMG], c[IMG];
  char copy[SF_PATH_MAX];
  if (slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) == 32768) {
    Game g = G_CR;
    g.len = 32784;
    memset(g_cr + 32768, 0xA1, 16);
    g.src = g_cr;
    CHECK(fx_fresh(0) && f_mkdir("/GBA") == FR_OK && f_mkdir("/GBA/Pokemon") == FR_OK && fx_wr(g.path, g_cr, g.len), "T9 card");
    for (int round = 0; round < 2; round++) {
      CHECK(card_read(g.path, a, g.len), "T9 read");
      edit(&g, a, E_BOTH, 0x24);
      memset(a + 32768, 0xB0 + round, 16);
      SfStatus st = sf_second_save(g.path, a, g.len, 0, false);
      if (st == SF_OK) st = sf_put_in_place(g.path, a, g.len);
      reboot();
      CHECK(st == SF_OK && card_is(g.path, a, g.len), "T9 16-byte tail, round %d: %s", round, sf_status_str(st));
    }
  } else printf("  skipped: no " PDNA_ROMS "/gb/Crystal.sav\n");
  copy_name(&G_EM, copy, ".sav");
  for (int missing = 0; missing <= 1; missing++) {
    CHECK(fx_fresh(0) && f_mkdir("/GBA") == FR_OK && f_mkdir("/GBA/Pokemon") == FR_OK, "T9 card");
    if (!missing) CHECK(fx_wr(G_EM.path, g_em, 65536), "T9 short .sav");
    memcpy(a, g_em, IMG);
    edit(&G_EM, a, E_TWO, 0x24);
    CHECK(sf_second_save(G_EM.path, a, IMG, active_slot(a), false) == SF_OK, "T9 copy, missing %d", missing);
    CHECK(sf_put_in_place(G_EM.path, a, IMG) == SF_ERR_SIZE, "T9 SIZE, missing %d", missing);
    reboot();
    CHECK(card_is(copy, a, IMG), "T9 the copy is written, missing %d", missing);
    CHECK(missing ? !fx_exists(G_EM.path) : (card_read(G_EM.path, c, 65536) && !memcmp(c, g_em, 65536)), "T9 .sav untouched %d", missing);
    CHECK(sf_second_check(G_EM.path, IMG) == SF_SECOND_COPY, "T9 check says COPY, missing %d", missing);
    static uint8_t buf[IMG];
    CHECK(sf_second_restore(G_EM.path, buf, IMG) == SF_OK && card_is(G_EM.path, a, IMG), "T9 restore, missing %d", missing);
  }
}

/* check / restore / keep / clear, and a .sav with a second name. */
static void t10(void) {
  printf("T10 restore, keep, clear, a second name\n");
  static uint8_t a[IMG], b[IMG], buf[IMG];
  char copy[SF_PATH_MAX], rec[SF_PATH_MAX], kept[SF_PATH_MAX];
  copy_name(&G_EM, copy, ".sav"); copy_name(&G_EM, rec, ".rec"); copy_name(&G_EM, kept, ".kept.sav");
  CHECK(fx_fresh(0) && f_mkdir("/GBA") == FR_OK && f_mkdir("/GBA/Pokemon") == FR_OK && fx_wr(G_EM.path, g_em, IMG), "T10 card");
  CHECK(sf_second_check(G_EM.path, IMG) == SF_SECOND_NONE, "no record: NONE");
  CHECK(sf_second_keep(G_EM.path) == SF_OK, "keep with no copy");
  memcpy(a, g_em, IMG); edit(&G_EM, a, E_TWO, 0x24);
  CHECK(app_save(&G_EM, a, IMG, false) == SF_OK, "save");
  memcpy(b, a, IMG); b[0x1F000] ^= 1;
  CHECK(sf_put_in_place(G_EM.path, b, IMG) == SF_ERR_SIZE && card_is(G_EM.path, a, IMG), "the record is of another image: SIZE");
  CHECK(sf_second_check(G_EM.path, IMG - 1) == SF_SECOND_NONE, "another length: NONE");
  CHECK(fx_wr(G_EM.path, g_em, IMG), "another file lands on .sav");
  { static uint8_t junk[IMG]; memset(junk, 0x7E, IMG); CHECK(fx_wr(G_EM.path, junk, IMG), "junk .sav");
    CHECK(sf_second_check(G_EM.path, IMG) == SF_SECOND_COPY, "a foreign .sav: COPY, no proof"); }
  CHECK(sf_second_restore(G_EM.path, buf, IMG - 1) == SF_ERR_SIZE, "restore into a small buffer");
  CHECK(sf_second_restore(G_EM.path, buf, IMG) == SF_OK && card_is(G_EM.path, a, IMG), "restore");
  /* another trainer under the same path: the first copy is kept aside */
  memcpy(b, a, IMG);
  { int s = active_slot(b); g3_touch(b, s, 0, 0x0A, 0x55); }
  CHECK(sf_second_save(G_EM.path, b, IMG, active_slot(b), false) == SF_OK, "other trainer");
  CHECK(card_is(kept, a, IMG) && card_is(copy, b, IMG), "the first copy is in .kept.sav");
  CHECK(sf_second_keep(G_EM.path) == SF_OK && card_is(kept, b, IMG) && !fx_exists(copy) && !fx_exists(rec), "keep replaces the older one");
  CHECK(sf_second_save(G_EM.path, b, IMG, active_slot(b), false) == SF_OK, "save again");
  sf_second_clear(G_EM.path);
  CHECK(!fx_exists(copy) && !fx_exists(rec) && !fx_exists(kept), "clear");
  /* A foreign second name: nothing is written through it and no name is removed. The caller's fallback gives .sav a
   * chain of its own; a repair refuses; a restore falls back. */
  memcpy(b, a, IMG);                                         /* b: the other slot is not g_em's */
  memcpy(a, g_em, IMG); edit(&G_EM, a, E_TWO, 0x24);
  CHECK(fx_fresh(0) && fx_wr("/T.SAV", g_em, IMG) && fx_wr("/U.SAV", a, IMG), "twin card");
  Game g = G_EM;
  g.path = "/T.SAV";
  CHECK(sf_second_save(g.path, a, IMG, active_slot(a), false) == SF_OK, "twin: copy");
  DWORD cl = fx_sclust("/T.SAV");
  f_mount(0, "", 0);
  CHECK(fx_poke_sclust(0, "U       SAV", "U.SAV", cl), "twin: poke");
  fx_remount();
  CHECK(sf_put_in_place(g.path, a, IMG) == SF_ERR_SIZE, "twin: in place says SIZE");
  CHECK(card_is("/T.SAV", g_em, IMG) && card_is("/U.SAV", g_em, IMG), "twin: both names keep the data");
  CHECK(sf_second_repair(g.path) == SF_ERR_ALIAS && card_is("/T.SAV", g_em, IMG) && card_is("/U.SAV", g_em, IMG), "twin: repair refuses and removes nothing");
  rd_snapshot();
  CHECK(sf_write_verified(g.path, a, IMG) == SF_OK && card_is(g.path, a, IMG) && card_is("/U.SAV", g_em, IMG), "twin: the fallback writes it");
  sf_alias_heal_session_reset();
  rd_restore(); fx_remount();
  CHECK(sf_second_restore(g.path, buf, IMG) == SF_OK && card_is(g.path, a, IMG) && card_is("/U.SAV", g_em, IMG), "twin: restore writes it");
  /* no shadow, yet the image's other slot is not the card's: no order is safe for that, so the caller writes the file whole */
  CHECK(fx_fresh(0) && fx_wr("/T.SAV", g_em, IMG), "other slot: card");
  CHECK(memcmp(sect(b, 1 - active_slot(b), 0), sect(g_em, 1 - active_slot(b), 0), G3_SLOT_BYTES) != 0, "other slot: it differs");
  CHECK(sf_second_save(g.path, b, IMG, active_slot(b), false) == SF_OK && sf_put_in_place(g.path, b, IMG) == SF_ERR_SIZE && card_is(g.path, g_em, IMG),
        "other slot: refused, nothing written");
  CHECK(sf_second_check(g.path, IMG) == SF_SECOND_COPY, "other slot: the copy is there");
  /* our own leftover name (a torn .tmp -> .sav rename): that name goes, the .sav is written in place */
  sf_alias_heal_session_reset();
  CHECK(fx_fresh(0) && fx_wr("/T.SAV", g_em, IMG) && fx_wr("/T.SAV.tmp", a, IMG), "leftover card");
  CHECK(sf_second_save(g.path, a, IMG, active_slot(a), false) == SF_OK, "leftover: copy");
  cl = fx_sclust("/T.SAV");
  f_mount(0, "", 0);
  CHECK(fx_poke_sclust(0, "TSAV~1  TMP", "T.SAV.tmp", cl), "leftover: poke");
  fx_remount();
  CHECK(fx_sclust("/T.SAV.tmp") == cl, "leftover: one chain");
  CHECK(sf_put_in_place(g.path, a, IMG) == SF_OK && card_is(g.path, a, IMG) && !fx_exists("/T.SAV.tmp"), "leftover: in place, .sav keeps its name");
}

/* T11: Gen 2, the bytes outside both regions that share 512 bytes with a sum (the active box; the end of Gold's box 14). */
/* One refused write anywhere in the save, then a power cut within the next writes of the retry: how many cuts leave a mixed save? */
static unsigned refused_then_cut(const Base* b, unsigned* n) {
  unsigned mixed = 0;
  for (unsigned f = 0; f < b->writes; f++)
    for (unsigned k = f; k < f + 6u; k++) {
      base_restore();
      rd_fail_at = (long)f; rd_cut_sectors = (long)k;
      (void)base_run(b);
      reboot();
      (*n)++;
      if (!card_read(b->g->path, g_card, b->g->len) || judge(b->g, g_card, b->old, b->neu) == J_MIXED) mixed++;
    }
  return mixed;
}
static void t11(void) {
  printf("T11 Gen 2: changed box bytes beside a sum; Gold; a 64 KiB Gen 3 dump\n");
  static const struct { int gold, what; const char* name; } c[] = {
    {0, E_ACTIVE, "Crystal party+active box"}, {0, E_COUNT, "Crystal party+active box start"},
    {1, E_BOTH, "Gold box+party"}, {1, E_ACTIVE, "Gold party+active box"}, {1, E_COUNT, "Gold party+active box start"}, {1, E_LAST, "Gold party+last of box 14"},
  };
  bool have[2] = { slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) == 32768, slurp(PDNA_ROMS "/gb/Gold.sav", g_go, 32768) == 32768 };
  if (!have[1]) printf("  skipped: no " PDNA_ROMS "/gb/Gold.sav\n");
  for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
    if (!have[c[i].gold] || !setup(&B, c[i].gold ? &G_GO : &G_CR, 0, S_LATER, false, c[i].what)) continue;
    for (int torn = 0; torn <= 256; torn += 256) {
      Tally t = sweep(&B, torn, 0, true);
      show(c[i].name, &t);
      CHECK(t.mixed == 0 && t.lost == 0 && t.broken > 0, "%s: mixed %u lost %u", c[i].name, t.mixed, t.lost);
      CHECK(t.late <= 1, "%s: %u cuts do not load although only the primary block is left to write", c[i].name, t.late);
      all_repaired(c[i].name, &t);
    }
    unsigned n = 0, m = refused_then_cut(&B, &n);
    CHECK(m == 0 && n > 0, "%s: a refused write, then a cut in the retry: mixed %u of %u", c[i].name, m, n);
  }
  static uint8_t half[IMG];
  Game g = G_EM;
  g.name = "Emerald 64 KiB"; g.len = 65536; g.src = half;
  memset(half, 0, sizeof half);
  memcpy(half, g_em + active_slot(g_em) * G3_SLOT_BYTES, G3_SLOT_BYTES);
  if (setup(&B, &g, 0, S_LATER, false, E_TWO)) {
    Tally t = sweep(&B, 0, 0, true);
    show(g.name, &t);
    CHECK(t.mixed == 0 && t.lost == 0 && t.refused > 0, "64 KiB: mixed %u lost %u", t.mixed, t.lost);
    all_repaired(g.name, &t);
  }
}

static void card_with(const Game* g, const uint8_t* img) {
  CHECK(fx_fresh(0) && f_mkdir("/GBA") == FR_OK && f_mkdir("/GBA/Pokemon") == FR_OK && fx_wr(g->path, img, g->len), "%s: card", g->name);
}

/* T12: a save that loads from one half only. Step 1 done and nothing written: no proof (the user was told NOT SAVED).
 * All written: nothing to offer. */
static void t12(void) {
  printf("T12 a half-damaged save: no proof before the first write, nothing after the last\n");
  static uint8_t o[IMG], n[IMG];
  for (int gb = 0; gb <= 1; gb++) {
    const Game* g = gb ? &G_CR : &G_EM;
    if (gb && slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) != 32768) continue;
    memcpy(o, g->src, g->len);
    int a = gb ? 0 : active_slot(o);
    if (gb) o[0x1300] ^= 0xFF; else sect(o, 1 - a, 3)[0x100] ^= 0xFF;
    CHECK(ss_state(o, g->len) == SS_LOADS, "%s: loads from one half", g->name);
    memcpy(n, o, g->len);
    edit(g, n, gb ? E_BOTH : E_TWO, 0x24);
    card_with(g, o);
    CHECK(sf_second_save(g->path, n, g->len, a, false) == SF_OK, "%s: copy", g->name);
    reboot();
    CHECK(sf_second_check(g->path, g->len) == SF_SECOND_COPY, "%s: nothing written, so no proof", g->name);
    CHECK(sf_put_in_place(g->path, n, g->len) == SF_OK, "%s: put", g->name);
    reboot();
    CHECK(sf_second_check(g->path, g->len) == SF_SECOND_NONE, "%s: .sav equals the copy: nothing to offer", g->name);
  }
}

/* T13: restore over a dead .sav of the same game, cut at every write: a mix never loads, the copy stays whole and on offer. */
static void t13(void) {
  printf("T13 restore of a dead .sav, cut at every write\n");
  static uint8_t x[IMG], y[IMG], prev[IMG], now[IMG], buf[IMG];
  Game* gs[] = {&G_EM, &G_CR, &G_GO, &G_RD};
  char copy[SF_PATH_MAX];
  for (int i = 0; i < 4; i++) {
    const Game* g = gs[i];
    if (i == 1 && slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) != 32768) continue;
    if (i == 2 && slurp(PDNA_ROMS "/gb/Gold.sav", g_go, 32768) != 32768) continue;
    if (i == 3 && slurp(PDNA_ROMS "/gb/Red.sav", g_rd, sizeof g_rd) != 32768) continue;
    for (int torn = 0; torn <= 256; torn += 256) {
      sf_alias_heal_session_reset();
      card_with(g, g->src);
      memcpy(x, g->src, g->len);
      edit(g, x, g->gen == 3 ? E_TWO : E_BOTH, 0x24);
      CHECK(app_save(g, x, g->len, false) == SF_OK, "T13 save");
      copy_name(g, copy, ".sav");
      memcpy(y, x, g->len); memcpy(prev, x, g->len);
      if (g->gen == 3) {                                      /* every section differs, one is damaged in each slot */
        for (int s = 0; s < 2; s++) { for (int id = 0; id < 14; id++) g3_touch(y, s, id, 0x240, 0x33); sect(y, s, 5)[0x100] ^= 0xFF; }
        sect(prev, active_slot(x), 0)[G3_OFF_SIGNATURE] ^= 0x7F;   /* what the copy's other slot alone gives */
      } else {
        edit(g, y, E_BOX, 0x33); edit(g, y, E_PARTY, 0x33);
        if (g->gen == 1) y[0x3523] ^= 1;
        else { y[g2_checksum_primary_off(g->ver)] ^= 1; y[g2_checksum_backup_off(g->ver)] ^= 1; }
      }
      CHECK(ss_state(y, g->len) == SS_DEAD && fx_wr(g->path, y, g->len), "T13 %s: a dead .sav", g->name);
      reboot();
      CHECK(sf_second_check(g->path, g->len) == SF_SECOND_COPY, "T13 %s: COPY", g->name);
      rd_snapshot(); rd_writes = 0;
      CHECK(sf_second_restore(g->path, buf, g->len) == SF_OK && card_is(g->path, x, g->len), "T13 %s: restore", g->name);
      unsigned w = (unsigned)rd_writes, mixed = 0, lost = 0, bad = 0, refused = 0;
      for (unsigned k = 0; k < w; k++) {
        base_restore();
        rd_cut_sectors = (long)k; rd_cut_torn = torn;
        (void)sf_second_restore(g->path, buf, g->len);
        reboot();
        if (!card_read(g->path, now, g->len)) { lost++; continue; }
        int j = judge(g, now, prev, x);
        if (j == J_REFUSED) refused++;
        if (j == J_MIXED || (j == J_OLD && g->gen != 3)) mixed++;
        if (!card_is(copy, x, g->len) || sf_second_restore(g->path, buf, g->len) != SF_OK || !card_is(g->path, x, g->len)) bad++;
      }
      printf("  %-10s %s cuts %u: refused %u mixed %u lost %u; copy or second restore bad %u\n", g->name, torn ? "torn " : "clean", w, refused, mixed, lost, bad);
      CHECK(w > 0 && mixed == 0 && lost == 0 && bad == 0, "T13 %s: mixed %u lost %u bad %u", g->name, mixed, lost, bad);
    }
  }
}

/* T14: an image with a clock tail over a .sav without one: the whole image lands, not only the first 32 KiB. */
static void t14(void) {
  printf("T14 a new clock tail\n");
  static uint8_t a[IMG];
  if (slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) != 32768) return;
  card_with(&G_CR, g_cr);
  memcpy(a, g_cr, 32768);
  edit(&G_CR, a, E_BOTH, 0x24);
  memset(a + 32768, 0xB7, 16);
  CHECK(app_save(&G_CR, a, 32784, false) == SF_OK && card_is(G_CR.path, a, 32784), "T14: SF_OK and the tail is on the card");
}

/* T15: one sector of the old copy, or of the record, cannot be read any more: the next save still works. */
static void t15(void) {
  printf("T15 a dead sector in the old copy / the record\n");
  static uint8_t a[IMG];
  char nm[SF_PATH_MAX];
  for (int rec = 0; rec <= 1; rec++) {
    if (!setup(&B, &G_EM, 0, S_LATER, false, E_TWO)) return;
    base_restore();
    copy_name(&G_EM, nm, rec ? ".rec" : ".sav");
    rd_bad_lba = (long)(fx_fs.database + (LBA_t)(fx_sclust(nm) - 2) * fx_fs.csize) + (rec ? 0 : 70);
    memcpy(a, B.in, IMG);
    SfStatus st = app_save(&G_EM, a, IMG, false);
    CHECK(st == SF_OK && card_is(G_EM.path, a, IMG), "T15 %s: %s", rec ? "record" : "copy", sf_status_str(st));
    copy_name(&G_EM, nm, ".sav");
    CHECK(card_is(nm, a, IMG), "T15 %s: the new copy is whole", rec ? "record" : "copy");
    rd_bad_lba = -1;
  }
}

/* T16: a torn Crystal save whose copy is gone, then a new save: spoiling the already spoiled sum must not make it good. */
static void t16(void) {
  printf("T16 a save over a torn save without a copy\n");
  if (slurp(PDNA_ROMS "/gb/Crystal.sav", g_cr, sizeof g_cr) != 32768 || !setup(&B, &G_CR, 0, S_LATER, false, E_BOTH)) return;
  uint32_t ps = g2_checksum_primary_off(G2_VER_CRYSTAL);
  unsigned k, n = B.writes;
  for (k = 0; k < n; k++) {
    base_restore(); rd_cut_sectors = (long)k; (void)base_run(&B); reboot();
    if (card_read(G_CR.path, g_card, 32768) && memcmp(g_card + ps, B.old + ps, 2) && memcmp(g_card + ps, B.neu + ps, 2) && loaded(&G_CR, g_card, g_work)) break;
  }
  CHECK(k < n, "T16: a torn save with the primary sum spoiled that loads from the backup");
  sf_second_clear(G_CR.path);
  memcpy(B.old, g_card, 32768);
  memcpy(B.in, B.neu, 32768);
  edit(&G_CR, B.in, E_BOTH, 0x48);
  rd_snapshot(); rd_writes = 0;
  CHECK(base_run(&B) == SF_OK, "T16: the new save");
  B.writes = (unsigned)rd_writes;
  memcpy(B.neu, g_work, 32768);
  Tally t = sweep(&B, 0, 0, false);
  show("Crystal over a torn save", &t);
  CHECK(t.mixed == 0 && t.lost == 0 && t.broken > 0, "T16: mixed %u lost %u", t.mixed, t.lost);
  all_repaired("T16", &t);
}

int main(void) {
  if (slurp("tests/fixtures/POKEMON_EMER_BPEE00.sav", g_em, IMG) != IMG) { printf("no Emerald fixture\n"); return 2; }
  t1_t5(); t2(); t3(); t6(); t7(); t8(); t9(); t10(); t11(); t12(); t13(); t14(); t15(); t16();
  printf("%d checks, %d failed\n", g_check, g_fail);
  return g_fail != 0;
}

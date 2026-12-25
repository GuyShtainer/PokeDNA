/* B571: the level-up table's saved place -- source/pdna_gblearn.c over the real saved file (pdna_gbplaces.c, savefile.c,
 * lib/fatfs on a RAM disk), on hacks made here from Red and Gold and on the made-up ROM of gbsynth.h.
 *   halves: learn-only, map-only, both, written in each order; a write keeps the other half; a learn-only record is no
 *       map row.  refused: other bytes under the same header, either total wrong, a hostile place, a wrong file.
 *   five games; a session that may not keep; one whole-file pass at most; one failed read at every k; the moves of every
 *       species through a saved place equal those of a search.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_gblearn_places_test.c source/pdna_gbplaces.c source/rom_gbplaces.c source/savefile.c source/fuse_write.c source/fuse_core.c \
 *      source/rom_map.c source/pdna_romver.c source/icon_store.c source/rom_fil_read.c source/art_icons_cache.c source/fastseek.c \
 *      source/rom_mon.c source/pdna_gblearn.c source/rom_gblearn.c source/rom_gblearn_known.c source/rom_gblearn_places.c \
 *      source/rom_gbjoin.c source/gb_shapescan.c source/gb_sprite_codec.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/gb_edit.c \
 *      source/data_tables.c source/gb_session.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c lib/fatfs/ff.c \
 *      lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hgblplc && /tmp/hgblplc
 *
 * ROMs are the developer's own dumps, outside the repo: a missing corpus SKIPS (tests/gbcorpus.h). Changes are made in
 * memory only. */
#include "gbcorpus.h"
#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "ff.h"
#include "log.h"
#include "pdna_gblearn.h"
#include "pdna_gbplaces.h"
#include "ramdisk.h"
#include "rom_gbjoin.h"
#include "rom_gblearn_places.h"
#include "savefile.h"
#include "fatfix.h"
#include "gbsynth.h"
#include "perf.h"

static int g_fail = 0, g_check = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

bool fused_rom_present(uint32_t* size) { (void)size; return false; }
#if PDNA_PERF
PerfSd perf_sd;
PerfIcons perf_icons;
#endif
void rumble_io_suspend(void) {}
void rumble_io_resume(void) {}
uint8_t* app_arena_acquire(uint32_t need) { (void)need; return NULL; }
void app_arena_release(void) {}
bool app_arena_held(void) { return true; }
static bool g_can_edit = true;
bool app_can_edit(void) { return g_can_edit; }

static int g_lines;
static char g_last[80];
void log_line(const char* fmt, ...) {
  char s[200];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(s, sizeof s, fmt, ap);
  va_end(ap);
  if (!strncmp(s, "places:", 7)) { g_lines++; snprintf(g_last, sizeof g_last, "%s", s); }
}
static bool said(const char* what) { return g_lines == 1 && !strcmp(g_last, what); }

#define P1 "/PokeDNA/gbmap1.loc"

typedef struct { const uint8_t* data; uint32_t size, reads, fail_at; uint64_t bytes; } Rom;
static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Rom* r = (Rom*)ctx;
  r->reads++;
  r->bytes += len;
  if (r->reads == r->fail_at || off > r->size || len > r->size - off) return false;   /* ONE failed read */
  memcpy(dst, r->data + off, len);
  return true;
}

static _Alignas(4) uint8_t s_scratch[2048];
static _Alignas(4) uint8_t s_map_scratch[8192];
static _Alignas(4) uint8_t s_proof[GBJ_PROOF_BYTES];

/* ---- hacks ---- */
static uint8_t* load(const char* name, uint32_t* size) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", gb_corpus(), name);
  FILE* f = fopen(path, "rb");
  if (!f) return NULL;
  long n = (fseek(f, 0, SEEK_END) == 0) ? ftell(f) : -1;
  uint8_t* d = (n > 0 && fseek(f, 0, SEEK_SET) == 0) ? malloc((size_t)n) : NULL;
  if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
  fclose(f);
  if (d) *size = (uint32_t)n;
  return d;
}
static uint8_t* copy(const uint8_t* d, uint32_t size) {
  uint8_t* c = malloc(size);
  if (!c) { fprintf(stderr, "no memory\n"); exit(1); }
  memcpy(c, d, size);
  return c;
}
static void set_sum(uint8_t* d, uint32_t size) {
  uint32_t t = 0;
  for (uint32_t i = 0; i < size; i++)
    if (i != 0x14Eu && i != 0x14Fu) t += d[i];
  d[0x14E] = (uint8_t)(t >> 8);
  d[0x14F] = (uint8_t)t;
}
static uint8_t* revision(const uint8_t* d, uint32_t size, uint8_t version) {
  uint8_t* c = copy(d, size);
  c[0x14C] = version;
  uint8_t x = 0;
  for (uint32_t i = 0x134u; i <= 0x14Cu; i++) x = (uint8_t)(x - c[i] - 1u);
  c[0x14D] = x;
  set_sum(c, size);
  return c;
}

/* ---- one open ---- */
typedef struct { bool ok; RomGbLearn rl; Rom r; } Open;
static Open open_at(const uint8_t* d, uint32_t size, uint8_t gen, uint32_t fail_at, bool edit) {
  Open o;
  memset(&o, 0, sizeof o);
  o.r.data = d; o.r.size = size; o.r.fail_at = fail_at;
  const GblRom rom = { rd, &o.r, NULL, NULL };
  g_lines = 0; g_last[0] = 0;
  o.ok = gblearn_open(&o.rl, gen, gbsynth_hash(d), size, &rom, s_scratch, sizeof s_scratch, edit);
  return o;
}
typedef struct { uint32_t off; uint8_t bank; uint64_t bytes; } Search;   /* the search alone: the answer, the price */
static Search search(const uint8_t* d, uint32_t size, uint8_t gen) {
  Rom r = { d, size, 0, 0, 0 };
  RomGbLearn rl;
  Search s = { 0, 0, 0 };
  chk("search", "finds the table", rom_gblearn_open_buf(&rl, gen, rd, &r, size, NULL, 0, s_scratch, sizeof s_scratch));
  s.off = rl.table_off; s.bank = rl.data_bank; s.bytes = r.bytes;
  return s;
}
static bool is(const Open* o, const Search* s) { return o->ok && o->rl.ok && o->rl.table_off == s->off && o->rl.data_bank == s->bank; }
static bool passes(const Open* o, const Search* s, int searched, int n) {   /* bytes: the search's (or not) and n passes */
  const uint64_t base = searched ? s->bytes : 0u;
  return o->r.bytes >= base + (uint64_t)n * o->r.size && o->r.bytes < base + (uint64_t)n * o->r.size + 0x8000u;
}

/* ---- the card ---- */
static void card(void) {
  chk("card", "a volume", fx_fresh(0));
  sf_set_volume(&fx_fs);
  gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
}
static GbPlaces file_now(uint8_t gen) {
  static GbPlaces f;
  gbplaces_read(gen, &f);
  return f;
}
static void file_put(const void* f, uint32_t len) { f_mkdir("/PokeDNA"); chk("file", "written", fx_wr(P1, f, len)); }

static bool has_learn_half(const GbPlacesRec* r, uint32_t size) {
  uint32_t off; uint8_t bank;
  return gbpl_learn_get(r, 1u, size, &off, &bank);
}

/* a map visit as the map page makes it: the file read, the fill, the file written */
static GbplHow map_visit(const uint8_t* d, uint32_t size, uint64_t* bytes) {
  static Gbj1Visit v;
  static GbPlaces f;
  Rom r = { d, size, 0, 0, 0 };
  GbplHow how = GBPL_NONE;
  memset(&v, 0, sizeof v);
  gbplaces_read(1u, &f);
  chk("map", "the fill", gbj1_visit_fill(&v, false, rd, &r, size, s_map_scratch, sizeof s_map_scratch, &f, s_proof, true, &how));
  gbplaces_done(1u, &f, how);
  if (bytes) *bytes = r.bytes;
  return how;
}

/* learn first, then the map */
static void learn_then_map(const uint8_t* d, uint32_t n, const Search* s) {
  const char* const who = "learn, then map";
  card();
  Open a = open_at(d, n, 1u, 0, true);
  chk(who, "searched and saved", is(&a, s) && said("places: saved"));
  chk(who, "one pass after the search", passes(&a, s, 1, 1));
  GbPlaces f = file_now(1u);
  chk(who, "a learn-only record", gbpl_ok(&f, 1u) && f.count == 1u && !gbpl_has_row(&f.rec[0]) && has_learn_half(&f.rec[0], n));
  const GbPlacesRec learn = f.rec[0];

  uint64_t bytes = 0;
  const GbplHow how = map_visit(d, n, &bytes);
  chk(who, "the map fill: a learn-only record is no row", how == GBPL_PUT);
  chk(who, "... refused without a whole-file pass", bytes < (uint64_t)n + 0x20000u);
  f = file_now(1u);
  chk(who, "one record holds both", f.count == 1u && gbpl_has_row(&f.rec[0]) && !memcmp(f.rec[0].learn, learn.learn, GBPL_LEARN));
  chk(who, "the map uses its row", map_visit(d, n, NULL) == GBPL_USED);

  const unsigned long w = rd_writes;
  Open b = open_at(d, n, 1u, 0, true);
  chk(who, "the learn place is used", is(&b, s) && said("places: used"));
  chk(who, "one pass, no search", passes(&b, s, 0, 1));
  chk(who, "nothing is written", rd_writes == w);
}

/* the map first, then learn */
static void map_then_learn(const uint8_t* d, uint32_t n, const Search* s) {
  const char* const who = "map, then learn";
  card();
  chk(who, "the map searched", map_visit(d, n, NULL) == GBPL_PUT);
  GbPlaces f = file_now(1u);
  chk(who, "a map-only record", f.count == 1u && gbpl_has_row(&f.rec[0]) && !has_learn_half(&f.rec[0], n));
  const GbPlacesRec row = f.rec[0];
  Open a = open_at(d, n, 1u, 0, true);
  chk(who, "a map-only record has no place: searched, saved", is(&a, s) && said("places: saved") && passes(&a, s, 1, 1));
  f = file_now(1u);
  chk(who, "the row is kept", f.count == 1u && !memcmp(&f.rec[0].row, &row.row, sizeof row.row) && f.rec[0].a == row.a &&
      has_learn_half(&f.rec[0], n));
  Open b = open_at(d, n, 1u, 0, true);
  chk(who, "the learn place is used", is(&b, s) && said("places: used"));
  chk(who, "the map still uses its row", map_visit(d, n, NULL) == GBPL_USED);
}

/* A record of another ROM, and a record whose totals are not this file's */
static void other_bytes(const uint8_t* h2, const uint8_t* h3, uint32_t n, const Search* s2) {
  const char* const who = "same header";
  const Search s3 = search(h3, n, 1u);
  card();
  Open a = open_at(h2, n, 1u, 0, true);
  (void)map_visit(h2, n, NULL);
  const GbPlaces two = file_now(1u);
  chk(who, "H2 has both halves", is(&a, s2) && two.count == 1u && gbpl_has_row(&two.rec[0]) && has_learn_half(&two.rec[0], n));
  Open b = open_at(h3, n, 1u, 0, true);
  chk(who, "H3 refuses it and searches, one pass", is(&b, &s3) && said("places: saved") && passes(&b, &s3, 1, 1));
  GbPlaces f = file_now(1u);
  chk(who, "H3 inherits no half; H2 keeps both", f.count == 2u && !gbpl_has_row(&f.rec[0]) && !memcmp(&f.rec[1], &two.rec[0], sizeof two.rec[0]));
  (void)map_visit(h3, n, NULL);
  f = file_now(1u);
  chk(who, "H3's map write leaves H2 alone", f.count == 2u && !memcmp(&f.rec[1], &two.rec[0], sizeof two.rec[0]));

  for (int k = 0; k < 2; k++) {
    card();
    GbPlaces w = two;
    if (k == 0) w.rec[0].a ^= 1u; else w.rec[0].row.mix ^= 1u;
    gbpl_seal(&w);
    file_put(&w, sizeof w);
    Open c = open_at(h2, n, 1u, 0, true);
    const char* const t = k == 0 ? "another plain total" : "another ordered total";
    chk(t, "not used: searched", is(&c, s2) && said("places: saved") && passes(&c, s2, 1, 1));
    f = file_now(1u);
    chk(t, "a new record that inherits no row", f.count == 2u && !gbpl_has_row(&f.rec[0]) && !memcmp(&f.rec[1], &w.rec[0], sizeof w.rec[0]));
  }
}

static void hostile(const uint8_t* h2, uint32_t n, const Search* s) {
  card();
  (void)open_at(h2, n, 1u, 0, true);
  const GbPlaces good = file_now(1u);
  const uint32_t table = 380u, banks = n / 0x4000u;
  const struct { const char* who; uint32_t off; uint32_t bank; bool in_range; } t[] = {
    { "offset one past the last that fits", n - table + 1u, s->bank, false },
    { "offset at the end", n, s->bank, false },
    { "offset 0xFFFFFFFF", 0xFFFFFFFFu, s->bank, false },
    { "bank 0", s->off, 0u, false },
    { "bank at the end", s->off, banks, false },
    { "bank 255", s->off, 255u, false },
    { "the last offset that fits", n - table, s->bank, true },
    { "a place with no table", s->off + 2u, s->bank, true },
    { "a wrong bank", s->off, 1u, true },
  };
  for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
    card();
    GbPlaces w = good;
    gbpl_learn_set(&w.rec[0], t[i].off, (uint8_t)t[i].bank);
    gbpl_seal(&w);
    uint32_t off = 0; uint8_t bank = 0;
    chk(t[i].who, "range", gbpl_learn_get(&w.rec[0], 1u, n, &off, &bank) == t[i].in_range);
    file_put(&w, sizeof w);
    Open o = open_at(h2, n, 1u, 0, true);
    chk(t[i].who, "refused: the search's answer, saved good", is(&o, s) && said("places: saved") && passes(&o, s, 1, 1));
    GbPlaces f = file_now(1u);
    chk(t[i].who, "the file is good again", !memcmp(&f, &good, sizeof f));
  }
  /* a wrong file counts as none */
  for (int k = 0; k < 5; k++) {
    static const char* const kw[5] = { "no file", "a cut file", "a wrong checksum", "a spare byte set", "Gen 2's file" };
    card();
    GbPlaces w = good;
    if (k == 2) w.check ^= 1u;
    if (k == 3) { w.rec[0].learn[5] = 1u; gbpl_seal(&w); }
    if (k == 4) { w.gen = 2u; gbpl_seal(&w); }
    if (k == 1) file_put(&w, sizeof w - 1u);
    else if (k != 0) file_put(&w, sizeof w);
    Open o = open_at(h2, n, 1u, 0, true);
    chk(kw[k], "searched and written good", is(&o, s) && said("places: saved") && passes(&o, s, 1, 1));
    GbPlaces f = file_now(1u);
    chk(kw[k], "the file", !memcmp(&f, &good, sizeof f));
  }
}

static void passes_and_rights(const uint8_t* red, const uint8_t* h2, uint32_t n, const Search* s) {
  /* a header that has a built-in row over other bytes: that step's pass serves the lookup and the save */
  uint8_t* d = copy(red, n);
  d[n - 1u] ^= 1u;
  const Search sd = search(d, n, 1u);
  card();
  Open a = open_at(d, n, 1u, 0, true);
  chk("row's header", "one pass for row, lookup and save", is(&a, &sd) && said("places: saved") && passes(&a, &sd, 1, 1));
  Open b = open_at(d, n, 1u, 0, true);
  chk("row's header", "one pass for row and lookup", is(&b, &sd) && said("places: used") && passes(&b, &sd, 0, 1));
  free(d);
  card();
  Open u = open_at(red, n, 1u, 0, true);
  chk("built-in", "the built-in row: no places line, no file", u.ok && g_lines == 0 && !fx_exists(P1));

  card();
  unsigned long w = rd_writes;
  Open c = open_at(h2, n, 1u, 0, false);
  chk("read only", "found, not kept, no pass, no write", is(&c, s) && said("places: not saved") && passes(&c, s, 1, 0) && rd_writes == w);
  (void)open_at(h2, n, 1u, 0, true);
  w = rd_writes;
  Open e = open_at(h2, n, 1u, 0, false);
  chk("read only", "the file is still read", is(&e, s) && said("places: used") && rd_writes == w);
}

static void five_games(const uint8_t* red, uint32_t n) {
  uint8_t* g[5];
  uint32_t hash[5];
  card();
  for (int i = 0; i < 5; i++) {
    g[i] = revision(red, n, (uint8_t)(i + 1));
    hash[i] = gbsynth_hash(g[i]);
    Open o = open_at(g[i], n, 1u, 0, true);
    chk("five", "each is kept", o.ok && said("places: saved") && file_now(1u).count == (i < 4 ? i + 1 : 4));
  }
  GbPlaces f = file_now(1u);
  for (int i = 0; i < 4; i++) chk("five", "newest first, the oldest gone", f.rec[i].row.hash == hash[4 - i]);
  Open hit = open_at(g[1], n, 1u, 0, true);
  chk("five", "a kept one is used", hit.ok && said("places: used"));
  Open gone = open_at(g[0], n, 1u, 0, true);
  chk("five", "the one that fell out searches", gone.ok && said("places: saved"));
  for (int i = 0; i < 5; i++) free(g[i]);
}

/* Read number k fails, for every k (every `step`): the search's table or a clean failure, never another one. */
static void failed_reads(const char* who, const uint8_t* d, uint32_t n, const Search* s, bool saved, uint32_t step) {
  card();
  if (saved) (void)open_at(d, n, 1u, 0, true);
  const GbPlaces start = file_now(1u);
  Open clean = open_at(d, n, 1u, 0, true);
  const uint32_t reads = clean.r.reads;
  const GbPlaces good = file_now(1u);
  int wrong = 0, dirty = 0, failed = 0, tried = 0;
  for (uint32_t k = 1u; k <= reads; k += step) {
    if (saved) file_put(&start, sizeof start); else (void)f_unlink(P1);
    Open o = open_at(d, n, 1u, k, true);
    tried++;
    if (o.ok && !is(&o, s)) wrong++;
    if (!o.ok) { failed++; if (o.rl.ok) dirty++; }
    const GbPlaces f = file_now(1u);
    static const GbPlaces zero;
    if (memcmp(&f, &good, sizeof f) && memcmp(&f, saved ? &start : &zero, sizeof f)) wrong++;
  }
  printf("  %s: %u reads, %d tried, %d clean failures\n", who, (unsigned)reads, tried, failed);
  chk(who, "never a wrong table or a wrong record", wrong == 0 && tried > 3);
  chk(who, "a failure leaves no table", dirty == 0);
}

/* Two whole tables: the clean search refuses, and so must a search that one failed read kept from seeing the other. */
static void two_tables(void) {
  static uint8_t d[2u * GBSYNTH_SIZE];
  int opened = 0, kept = 0, tried = 0;
  gbsynth_make(d);
  memcpy(d + 0x8000u, d + 0x4000u, 0x4000u);
  card();
  Open clean = open_at(d, sizeof d, 1u, 0, true);
  chk("two tables", "refused as ambiguous", !clean.ok && !clean.rl.ok && !fx_exists(P1));
  for (uint32_t k = 1u; k <= clean.r.reads; k++, tried++) {
    Open o = open_at(d, sizeof d, 1u, k, true);
    if (o.ok || o.rl.ok) opened++;
    if (fx_exists(P1)) { kept++; (void)f_unlink(P1); }
  }
  printf("  two tables: %d failed reads, %d opened, %d saved\n", tried, opened, kept);
  chk("two tables", "one failed read: no table, no record", opened == 0 && kept == 0 && tried > 100);
}

/* One failed read of the CARD anywhere in an open: the other games' records stay. */
static void others_stay(const uint8_t* syn, uint32_t n) {
  static GbPlaces three;
  GbPlacesRec r;
  int lost = 0, notkept = 0;
  memset(&three, 0, sizeof three);
  for (uint32_t i = 1u; i <= 3u; i++) {
    memset(&r, 0, sizeof r);
    r.row.hash = 0x1000u + i; r.row.size = n; r.row.mix = i; r.row.n[0] = 1u; r.a = i;
    gbpl_put(&three, 1u, &r);
  }
  for (long k = 0; k < 46; k++) {   /* later ones hit the verified writer itself, which has its own test */
    card();
    file_put(&three, sizeof three);
    rd_fail_read_at = k;
    Open o = open_at(syn, n, 1u, 0, true);
    rd_fail_read_at = -1;
    if (o.ok && said("places: not saved")) notkept++;
    fx_remount();
    const GbPlaces f = file_now(1u);
    int have = 0;
    for (uint32_t i = 0; i < f.count; i++) have += f.rec[i].row.hash > 0x1000u && f.rec[i].row.hash <= 0x1003u;
    if (have != 3) lost++;
  }
  printf("  others stay: 46 failed card reads, %d not saved, %d lost a game\n", notkept, lost);
  chk("others stay", "no failed read drops another game", lost == 0 && notkept > 0);
}

/* The ROM's file is gone after the write: no open table is left behind. */
static void not_reopened(const uint8_t* syn, uint32_t n) {
  FIL fil;
  Rom r = { syn, n, 0, 0, 0 };
  RomGbLearn rl;
  card();
  chk("reopen", "a file", fx_wr("/here.gb", syn, 512u) && f_open(&fil, "/here.gb", FA_READ) == FR_OK);
  const GblRom rom = { rd, &r, &fil, "/gone.gb" };
  const bool ok = gblearn_open(&rl, 1u, gbsynth_hash(syn), n, &rom, s_scratch, sizeof s_scratch, true);
  chk("reopen", "refused, and the table is not left open", !ok && !rl.ok && rl.gen == 0u && !rl.read);
}

static void second_and_gen2(const uint8_t* h2, const uint8_t* h3, uint32_t n, const Search* s2) {
  card();
  (void)open_at(h2, n, 1u, 0, true);
  (void)open_at(h3, n, 1u, 0, true);
  Open o = open_at(h2, n, 1u, 0, true);   /* H3 is the newest and has the same header */
  chk("second candidate", "used, no search", is(&o, s2) && said("places: used"));
  GbPlacesRec r;
  uint32_t off; uint8_t bank;
  memset(&r, 0, sizeof r);
  gbpl_learn_set(&r, 0x200000u - 502u, 16u);
  chk("Gen 2 range", "the last place that fits", gbpl_learn_get(&r, 2u, 0x200000u, &off, &bank) && off == 0x200000u - 502u);
  gbpl_learn_set(&r, 0x200000u - 501u, 16u);
  chk("Gen 2 range", "one past it", !gbpl_learn_get(&r, 2u, 0x200000u, &off, &bank));
}

static void same_moves(const char* who, const uint8_t* d, uint32_t n, uint8_t gen) {
  const Search s = search(d, n, gen);
  card();
  (void)open_at(d, n, gen, 0, true);
  Open o = open_at(d, n, gen, 0, true);
  chk(who, "through the saved place", is(&o, &s) && said("places: used"));
  Rom r = { d, n, 0, 0, 0 };
  RomGbLearn found;
  chk(who, "through the search", rom_gblearn_open(&found, gen, rd, &r, n));
  const uint16_t top = gen == 1u ? 151u : 251u;
  int differ = 0, moves = 0;
  for (uint16_t dex = 1; dex <= top; dex++) {
    if (rom_gblearn_min_level(&o.rl, dex) != rom_gblearn_min_level(&found, dex)) differ++;
    for (int level = 1; level <= 100; level++) {
      uint8_t x[4] = { 0 }, y[4] = { 0 };
      const int a = rom_gblearn_moves_at(&o.rl, dex, (uint8_t)level, x);
      const int b = rom_gblearn_moves_at(&found, dex, (uint8_t)level, y);
      if (a < 0 || a != b || memcmp(x, y, sizeof x)) differ++;
      else moves += a;
    }
  }
  printf("  %s: %u species x 100 levels, %d move slots, %d differ\n", who, (unsigned)top, moves, differ);
  chk(who, "the same moves for every species at every level", differ == 0 && moves > 10000);
}

/* The buffered opens answer as the plain ones, on the file's own reader, for far fewer reads of the card. */
static void buffered(const char* who, const uint8_t* d, uint32_t n, uint8_t gen, uint32_t most_search, uint32_t most_at) {
  Rom r = { d, n, 0, 0, 0 }, q = { d, n, 0, 0, 0 };
  RomGbLearn a, b;
  const int x = rom_gblearn_open(&a, gen, rd, &r, n);
  const int y = rom_gblearn_open_buf(&b, gen, rd, &q, n, NULL, 0, s_scratch, 1024u);
  chk(who, "buffered search: the same answer", x == 1 && y == 1 && a.table_off == b.table_off && a.data_bank == b.data_bank &&
                                                   a.banks == b.banks && a.size == b.size);
  chk(who, "buffered search: the caller's own reader stays", b.read == rd && b.ctx == &q);
  printf("  %s: search %u reads, %u through the windows\n", who, (unsigned)r.reads, (unsigned)q.reads);
  chk(who, "buffered search: few reads", q.reads <= most_search);
  q.reads = 0;
  chk(who, "buffered place: opens", rom_gblearn_open_buf(&b, gen, rd, &q, n, &a.table_off, a.data_bank, s_scratch, 1024u));
  chk(who, "buffered place: few reads", q.reads <= most_at && b.table_off == a.table_off && b.read == rd && b.ctx == &q);
  const uint32_t wrong = a.table_off + 1u;
  chk(who, "buffered place: a wrong one refused", !rom_gblearn_open_buf(&b, gen, rd, &q, n, &wrong, a.data_bank, s_scratch, 1024u) &&
                                                      !b.ok && !b.read);
  chk(who, "buffered: too small a buffer refused", !rom_gblearn_open_buf(&b, gen, rd, &q, n, NULL, 0, s_scratch, 1023u));
  chk(who, "buffered: the other generation refused",
      !rom_gblearn_open_buf(&b, (uint8_t)(3u - gen), rd, &q, n, NULL, 0, s_scratch, 1024u) && !b.ok);
}

int main(void) {
  uint32_t n = 0, gn = 0;
  uint8_t* const red = load("Red.gb", &n);
  uint8_t* const gold = load("Gold.gbc", &gn);
  static uint8_t syn[GBSYNTH_SIZE];
  gbsynth_make(syn);
  {
    const Search s = search(syn, sizeof syn, 1u);
    chk("syn", "the table", s.off == GBSYNTH_TABLE && s.bank == GBSYNTH_BANK);
    failed_reads("made-up ROM, search", syn, sizeof syn, &s, false, 1u);
    failed_reads("made-up ROM, saved place", syn, sizeof syn, &s, true, 1u);
    two_tables();
    others_stay(syn, sizeof syn);
    not_reopened(syn, sizeof syn);
  }
  if (!red || !gold) {
    if (g_fail) return 1;
    return gb_corpus_missing(red ? "Gold.gbc" : "Red.gb");
  }
  /* the hacks of host_gbplaces_test.c: another revision (H1), with another checksum (H2), with one block changed (H3) */
  uint8_t* const h1 = revision(red, n, (uint8_t)(red[0x14C] ^ 1u));
  uint8_t* const h2 = copy(h1, n);
  h2[0x14F] ^= 0x5Au;
  uint8_t* const h3 = copy(h2, n);
  h3[n - 1u] ^= 1u;
  uint8_t* const g1 = revision(gold, gn, (uint8_t)(gold[0x14C] ^ 1u));
  const Search s2 = search(h2, n, 1u);

  buffered("modified Red", h2, n, 1u, 2200u, 40u);
  buffered("modified Gold", g1, gn, 2u, 5000u, 60u);
  uint32_t cn = 0;
  uint8_t* const crystal = load("Crystal.gbc", &cn);
  if (crystal) buffered("Crystal", crystal, cn, 2u, 5200u, 60u);
  free(crystal);

  learn_then_map(h2, n, &s2);
  map_then_learn(h2, n, &s2);
  other_bytes(h2, h3, n, &s2);
  hostile(h2, n, &s2);
  second_and_gen2(h2, h3, n, &s2);
  passes_and_rights(red, h2, n, &s2);
  five_games(red, n);
  failed_reads("modified Red, saved place", h2, n, &s2, true, 1u);
  same_moves("modified Red", h2, n, 1u);
  same_moves("modified Gold", g1, gn, 2u);

  free(h1); free(h2); free(h3); free(g1); free(red); free(gold);
  printf("host_gblearn_places: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

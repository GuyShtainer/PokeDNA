/* B571: the saved file of found places (source/rom_gbplaces.*) and the visit fill over it (gbj1/2_visit_fill), on the four
 * ROMs and on hacks made here from Red and Gold. The built-in rows are emptied (the lookup off) except where a case says
 * otherwise, so every ROM here is "a game without a row".
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbplaces_test.c source/rom_gbplaces.c source/gb_shapescan.c source/gb_sprite_codec.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c -o /tmp/hgbplaces && /tmp/hgbplaces
 *
 * 4) the row a scan hands out is the generator's; 5) a second visit uses the file and gives the scan's result; 6) a record
 * of another ROM is refused and the search runs; 7) a wrong file counts as none and is written good; 8) five games, four
 * kept; a hit changes nothing; 16) read counts and the version pin. Also: one part missing, too many hits, a failed search,
 * no right to keep, the proof's compare, one whole-file pass per fill; the search's totals fed out of order, a refused
 * fill's empty results, and a decoy bank anchor on Gold and Crystal.
 *
 * ROMs are the developer's own dumps, outside the repo: a missing corpus SKIPS (a named
 * PDNA_ROMS without it fails, tests/gbcorpus.h). Every change is made in memory only. */
#include "gbcorpus.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "rom_gbjoin.h"
#include "rom_gbplaces.h"

#define rom_gbjoin_known1 gen_known1
#define rom_gbjoin_known2 gen_known2
#include "rom_gbjoin_known.h"
#undef rom_gbjoin_known1
#undef rom_gbjoin_known2
static GbjKnownRow rom_gbjoin_known1[ROM_GBJOIN_KNOWN_PER_GEN], rom_gbjoin_known2[ROM_GBJOIN_KNOWN_PER_GEN];
#include "rom_gbjoin.c"

#define NROMS 4
#define EXTRA 0x20000u   /* what a fill may read besides the whole-file passes */
#define RULES_PIN 0x43F25BF9u   /* FNV of the four built-in rows and the job counts, at GBPL_VERSION */

static const char* const kNames[NROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
static int g_fail = 0, g_check = 0;
static _Alignas(4) uint8_t s_scratch[8192];
static _Alignas(4) uint8_t s_proof[GBJ_PROOF_BYTES];
static Gbj1Visit s_v1;
static Gbj2Visit s_v2;

static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct { const uint8_t* data; uint32_t size, reads; uint64_t bytes; } Rom;

static bool rd(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Rom* r = (Rom*)ctx;
  r->reads++;
  r->bytes += len;
  if (off > r->size || len > r->size - off) return false;
  memcpy(dst, r->data + off, len);
  return true;
}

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

/* ---- the header, as a Game Boy checks it ---- */
static void set_sum(uint8_t* d, uint32_t size) {
  uint32_t t = 0;
  for (uint32_t i = 0; i < size; i++)
    if (i != 0x14Eu && i != 0x14Fu) t += d[i];
  d[0x14E] = (uint8_t)(t >> 8);
  d[0x14F] = (uint8_t)t;
}

/* "Another revision": the version byte, both header sums right. */
static uint8_t* revision(const uint8_t* d, uint32_t size, uint8_t version) {
  uint8_t* c = copy(d, size);
  c[0x14C] = version;
  uint8_t x = 0;
  for (uint32_t i = 0x134u; i <= 0x14Cu; i++) x = (uint8_t)(x - c[i] - 1u);
  c[0x14D] = x;
  set_sum(c, size);
  return c;
}

static uint32_t plain_of(const uint8_t* d, uint32_t size) {
  uint32_t a = 0;
  for (uint32_t i = 0; i < size; i++) a += (uint32_t)d[i] << (8u * (i & 3u));
  return a;
}

/* ---- one visit of either generation ---- */
typedef struct { bool filled; GbplHow how; Rom r; } Visit;

static int gen_of_size(uint32_t size) { return size > 0x100000u ? 2 : 1; }   /* this corpus: Gen 1 is 1 MB */

static Visit visit(const uint8_t* d, uint32_t size, GbPlaces* file, bool may_keep) {
  Visit v = { false, GBPL_NONE, { d, size, 0, 0 } };
  if (gen_of_size(size) == 1) {
    memset(&s_v1, 0, sizeof s_v1);
    v.filled = gbj1_visit_fill(&s_v1, false, rd, &v.r, size, s_scratch, sizeof s_scratch, file, s_proof, may_keep, &v.how);
  } else {
    memset(&s_v2, 0, sizeof s_v2);
    v.filled = gbj2_visit_fill(&s_v2, false, rd, &v.r, size, s_scratch, sizeof s_scratch, file, s_proof, may_keep, &v.how);
  }
  return v;
}

/* Is the visit's cached result what the scan gives for this ROM, byte for byte? */
static bool is_the_scan(const uint8_t* d, uint32_t size) {
  Rom r = { d, size, 0, 0 };
  if (gen_of_size(size) == 1) {
    static RomGbMap1 g; static RomGbMap1X x; static RomGbTown t;
    if (!gbj1_open(&g, &x, &t, rd, &r, size, s_scratch, sizeof s_scratch, NULL, NULL)) return false;
    { g.read = 0; g.ctx = 0; x.read = 0; x.ctx = 0; t.read = 0; t.ctx = 0; }
    return s_v1.key.ok && !memcmp(&g, &s_v1.f.g, sizeof g) && !memcmp(&x, &s_v1.f.x, sizeof x) && !memcmp(&t, &s_v1.f.t, sizeof t);
  }
  static RomGbMap2 g; static RomGbMap2Colour c; static RomGbTown t;
  if (!gbj2_open(&g, &c, &t, rd, &r, size, s_scratch, sizeof s_scratch, NULL, NULL)) return false;
  { g.read = 0; g.ctx = 0; t.read = 0; t.ctx = 0; }
  return s_v2.key.ok && !memcmp(&g, &s_v2.f.g, sizeof g) && !memcmp(&c, &s_v2.f.c, sizeof c) && !memcmp(&t, &s_v2.f.t, sizeof t);
}

static uint64_t whole(const Visit* v) { return v->r.bytes / v->r.size; }   /* whole-file passes' worth of bytes */

/* 4 */
static void made_rows(uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  chk("made", "a row is 92 bytes", sizeof(GbjKnownRow) == 92u);
  for (int i = 0; i < NROMS; i++) {
    static GbPlaces f;
    memset(&f, 0, sizeof f);
    Visit v = visit(data[i], size[i], &f, true);
    const GbjKnownRow* want = i < 2 ? &gen_known1[i] : &gen_known2[i - 2];
    static const uint8_t zero[GBPL_LEARN];
    chk(kNames[i], "made: the scan's places are kept", v.filled && v.how == GBPL_PUT);
    chk(kNames[i], "made: the file is good", gbpl_ok(&f, (uint8_t)gen_of_size(size[i])) && f.count == 1u);
    chk(kNames[i], "made: the row is the generator's", !memcmp(&f.rec[0].row, want, sizeof *want));
    chk(kNames[i], "made: the plain total", f.rec[0].a == plain_of(data[i], size[i]));
    chk(kNames[i], "made: the level-up half is zero", !memcmp(f.rec[0].learn, zero, sizeof zero));
  }
}

/* 5, and what a first and a second visit read */
static void reuse(const char* who, const uint8_t* d, uint32_t size) {
  static GbPlaces f, before;
  memset(&f, 0, sizeof f);
  Visit a = visit(d, size, &f, true);
  chk(who, "first visit: searched and kept", a.filled && a.how == GBPL_PUT);
  chk(who, "first visit: the scan's result", is_the_scan(d, size));
  chk(who, "first visit: one read of the file, the totals made in the search", a.r.bytes < (uint64_t)size + EXTRA);
  before = f;
  Visit b = visit(d, size, &f, true);
  chk(who, "second visit: the saved record", b.filled && b.how == GBPL_USED);
  chk(who, "second visit: the scan's result", is_the_scan(d, size));
  chk(who, "second visit: no search, one pass", whole(&b) <= 1u && b.r.bytes < (uint64_t)size + EXTRA);
  chk(who, "second visit: the file is not changed", !memcmp(&f, &before, sizeof f));
  printf("  %s: first visit %u reads, second %u\n", who, (unsigned)a.r.reads, (unsigned)b.r.reads);
}

/* The record of `good` alone in a file, offered to `other`: it must search. */
static void refused(const char* who, const GbPlaces* good, const uint8_t* d, uint32_t size) {
  static GbPlaces f;
  f = *good;
  Visit v = visit(d, size, &f, true);
  chk(who, "another ROM's record: searched", v.filled && v.how == GBPL_PUT);
  chk(who, "another ROM's record: its own result", is_the_scan(d, size));
}

/* 6 */
static void stale(const uint8_t* h2, const uint8_t* h3, const uint8_t* h4, uint32_t red_size, const uint8_t* g1, uint32_t gold_size) {
  static GbPlaces two, one, f;
  memset(&one, 0, sizeof one);
  (void)visit(h2, red_size, &one, true);
  chk("H3", "shares H2's header", !memcmp(h2 + 0x100, h3 + 0x100, 0x50) && memcmp(h2, h3, red_size) != 0);
  refused("H3", &one, h3, red_size);
  chk("H4", "shares H2's plain total", plain_of(h2, red_size) == plain_of(h4, red_size) && memcmp(h2, h4, red_size) != 0);
  refused("H4", &one, h4, red_size);
  refused("G1", &one, g1, gold_size);   /* a Gen-1 file in Gen 2's place */

  two = one;
  Visit v = visit(h3, red_size, &two, true);
  chk("H2+H3", "the file holds both", v.how == GBPL_PUT && two.count == 2u);
  v = visit(h2, red_size, &two, true);
  chk("H2+H3", "H2 hits its own", v.how == GBPL_USED && is_the_scan(h2, red_size));
  v = visit(h3, red_size, &two, true);
  chk("H2+H3", "H3 hits its own", v.how == GBPL_USED && is_the_scan(h3, red_size));

  /* the plain total alone: the ordered one still holds, so only the compare of `a` can refuse */
  f = one;
  f.rec[0].a ^= 1u;
  gbpl_seal(&f);
  v = visit(h2, red_size, &f, true);
  chk("H2", "a record with another plain total is not used", v.how == GBPL_PUT && f.count == 2u && is_the_scan(h2, red_size));

  /* the key: a record with another hash, and one with another size, over the right totals */
  for (int k = 0; k < 2; k++) {
    f = one;
    if (k == 0) f.rec[0].row.hash ^= 1u; else f.rec[0].row.size ^= 0x4000u;
    gbpl_seal(&f);
    v = visit(h2, red_size, &f, true);
    chk("H2", k == 0 ? "a record of another header hash is not used" : "a record of another size is not used",
        v.how == GBPL_PUT && f.count == 2u);
  }
}

/* 7: each wrong file is "none": the search runs and the file is written good. */
static void bad(const uint8_t* h2, uint32_t size, const GbPlaces* good, const GbPlaces* f, const char* what) {
  static GbPlaces g;
  g = *f;
  chk(what, "not ok", !gbpl_ok(&g, 1u));
  Visit v = visit(h2, size, &g, true);
  chk(what, "searched and written good", v.how == GBPL_PUT && gbpl_ok(&g, 1u) && g.count == 1u && !memcmp(&g, good, sizeof g));
}

static void bad_files(const uint8_t* h2, uint32_t size) {
  static GbPlaces good, f;
  memset(&good, 0, sizeof good);
  (void)visit(h2, size, &good, true);
  chk("bad", "the good file", gbpl_ok(&good, 1u) && !gbpl_ok(&good, 2u));
  memset(&f, 0, sizeof f);              bad(h2, size, &good, &f, "all zero");
  f = good; f.magic[0] ^= 1u;           bad(h2, size, &good, &f, "magic");
  f = good; f.version++;                bad(h2, size, &good, &f, "version");
  f = good; f.gen = 2u;                 bad(h2, size, &good, &f, "generation");
  f = good; f.count = 5u;               bad(h2, size, &good, &f, "count");
  f = good; f.check ^= 1u;              bad(h2, size, &good, &f, "checksum");
  f = good; f.spare[3] = 1u; gbpl_seal(&f);              bad(h2, size, &good, &f, "header spare");
  f = good; f.rec[0].learn[6] = 1u; gbpl_seal(&f);       bad(h2, size, &good, &f, "a record's first spare byte");
  f = good; f.rec[3].learn[7] = 1u; gbpl_seal(&f);       bad(h2, size, &good, &f, "the last record's second spare byte");
  f = good; f.spare[0] ^= 0x10u;                         bad(h2, size, &good, &f, "a bit in the header spare");
  for (int i = 0; i < (int)GBPL_GAMES; i++) {
    f = good; ((uint8_t*)&f.rec[i])[13] ^= 0x04u;        bad(h2, size, &good, &f, "a bit in a record");
  }
  f = good; f.rec[0].learn[0] ^= 1u;                     bad(h2, size, &good, &f, "a bit in the level-up half");
  f = good; f.rec[0].a ^= 0x80000000u;                   bad(h2, size, &good, &f, "a bit in a total");
}

/* 8 */
static void five_games(const uint8_t* red, uint32_t size) {
  static GbPlaces f, before;
  uint8_t* g[5];
  uint32_t hash[5];
  memset(&f, 0, sizeof f);
  for (int i = 0; i < 5; i++) {
    g[i] = revision(red, size, (uint8_t)(i + 1));
    Visit v = visit(g[i], size, &f, true);
    chk("five", "each is kept", v.how == GBPL_PUT && f.count == (i < 4 ? i + 1 : 4));
    hash[i] = f.rec[0].row.hash;
  }
  for (int i = 0; i < 4; i++) chk("five", "newest first, the oldest gone", f.rec[i].row.hash == hash[4 - i]);
  before = f;
  Visit v = visit(g[2], size, &f, true);
  chk("five", "a hit on the third", v.how == GBPL_USED && !memcmp(&f, &before, sizeof f));
  v = visit(g[0], size, &f, true);
  chk("five", "the one that fell out searches", v.how == GBPL_PUT && f.rec[0].row.hash == hash[0] && f.rec[3].row.hash == hash[2]);
  before = f;
  GbPlacesRec same = f.rec[2];
  gbpl_put(&f, 1u, &same);
  chk("five", "the same game again replaces itself", f.count == 4u && !memcmp(&f.rec[0], &same, sizeof same) &&
      !memcmp(&f.rec[1], &before.rec[0], 2u * sizeof same) && !memcmp(&f.rec[3], &before.rec[3], sizeof same));
  for (int i = 0; i < 5; i++) free(g[i]);
}

/* Nothing is remembered and nothing is read for it: the file stays as given. */
static void not_kept(const char* who, const uint8_t* d, uint32_t size, bool may_keep) {
  static GbPlaces f, before;
  memset(&f, 0, sizeof f);
  before = f;
  Visit v = visit(d, size, &f, may_keep);
  chk(who, "searched, not kept", v.filled && v.how == GBPL_NOT_KEPT);
  chk(who, "the file is untouched", !memcmp(&f, &before, sizeof f));
  chk(who, "no whole-file pass", v.r.bytes < (uint64_t)size + EXTRA);
  chk(who, "the scan's result", is_the_scan(d, size));
}

/* A hidden-item table no matcher reads: the map is right, the part is missing. */
static void part_missing(const uint8_t* h2, uint32_t size) {
  Rom r = { h2, size, 0, 0 };
  static RomGbMap1 g; static RomGbMap1X x; static RomGbTown t;
  chk("part", "scan", gbj1_open(&g, &x, &t, rd, &r, size, s_scratch, sizeof s_scratch, NULL, NULL));
  uint8_t* d = copy(h2, size);
  d[x.hitem_off] = 0xFFu;
  chk("part", "the part is lost", gbj1_open(&g, &x, &t, rd, &(Rom){ d, size, 0, 0 }, size, s_scratch, sizeof s_scratch, NULL, NULL) && x.ok && !x.hid_ok);
  not_kept("part", d, size, true);
  free(d);
}

/* Two more copies of a counting routine: 17 hits, one more than a row holds. */
static void too_many_hits(const uint8_t* h2, uint32_t size) {
  static const uint8_t routine[10] = { 0xFA, 0x00, 0x00, 0xFE, 0x00, 0xD0, 0xCD, 0x00, 0x00, 0x47 };
  const uint32_t at[2] = { 0xFC52u, 0xFC72u };
  uint8_t* d = copy(h2, size);
  for (int i = 0; i < 2; i++) {
    bool empty = true;
    for (uint32_t k = 0; k < sizeof routine; k++) empty &= d[at[i] + k] == 0u;
    chk("hits", "the space is free", empty);
    memcpy(d + at[i], routine, sizeof routine);
  }
  GbjKnownRow made;
  Rom r = { d, size, 0, 0 };
  static RomGbMap1 g; static RomGbMap1X x; static RomGbTown t;
  chk("hits", "the scan still opens", gbj1_open(&g, &x, &t, rd, &r, size, s_scratch, sizeof s_scratch, &made, NULL));
  static const GbjKnownRow zero;
  chk("hits", "no row for 17", !memcmp(&made, &zero, sizeof zero));
  not_kept("hits", d, size, true);
  free(d);
}

static void search_fails(const uint8_t* red, uint32_t size) {
  uint8_t* d = copy(red, size);
  for (uint32_t i = 0x4000u; i < size; i++) d[i] = 0u;
  static GbPlaces f, before;
  memset(&f, 0, sizeof f);
  before = f;
  Visit v = visit(d, size, &f, true);
  chk("none", "a failed search: nothing to use, nothing to write", !v.filled && v.how == GBPL_NONE && !s_v1.key.ok &&
      !memcmp(&f, &before, sizeof f) && v.r.bytes < (uint64_t)size + EXTRA);
  free(d);
}

/* A reader that fails at read number `fail_at`, and at every one after it. */
typedef struct { Rom r; uint32_t fail_at; } Failing;

static bool rd_failing(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Failing* f = (Failing*)ctx;
  return f->r.reads < f->fail_at && rd(&f->r, off, dst, len);
}

/* A refused fill leaves nothing of the search behind: the results are all zero, whatever read it stopped at. */
static void refused_fill_is_empty(const uint8_t* d, uint32_t size) {
  static GbPlaces f;
  static const Gbj1Found zero1;
  static const Gbj2Found zero2;
  const int gen = gen_of_size(size);
  int refusals = 0, left = 0, keyed = 0;
  for (uint32_t n = 1u; n < 5000u; n++) {
    Failing fr = { { d, size, 0, 0 }, n };
    GbplHow how;
    bool filled;
    memset(&f, 0, sizeof f);
    if (gen == 1) {
      memset(&s_v1, 0, sizeof s_v1);
      filled = gbj1_visit_fill(&s_v1, false, rd_failing, &fr, size, s_scratch, sizeof s_scratch, &f, s_proof, true, &how);
    } else {
      memset(&s_v2, 0, sizeof s_v2);
      filled = gbj2_visit_fill(&s_v2, false, rd_failing, &fr, size, s_scratch, sizeof s_scratch, &f, s_proof, true, &how);
    }
    if (fr.r.reads < n) break;   /* the fill ended before the fault */
    if (filled) continue;
    refusals++;
    if (gen == 1) { left += memcmp(&s_v1.f, &zero1, sizeof zero1) != 0; keyed += s_v1.key.ok; }
    else { left += memcmp(&s_v2.f, &zero2, sizeof zero2) != 0; keyed += s_v2.key.ok; }
  }
  printf("  gen %d: %d refused fills\n", gen, refusals);
  chk("refused", "fills were refused", refusals > 100);
  chk("refused", "the results are all zero", left == 0);
  chk("refused", "no key is kept", keyed == 0);
}

/* The search's totals: only the next pieces, in order and aligned, may count. 2,048 bytes of the ROM in pieces. */
typedef struct { uint32_t off, len, skew; } Piece;

static GbjFileSum feed(const uint8_t* d, const Piece* p, int n) {
  Rom r = { d, 2048u, 0, 0 };
  SumRead s = { { rd, &r, 0 }, 0u, 0u, 0u, 0u, 0u };
  GbjFileSum out;
  for (int i = 0; i < n; i++) (void)sum_read(&s, p[i].off, s_scratch + p[i].skew, p[i].len);
  sum_end(&s, 2048u, &out);
  return out;
}

static void sum_pieces(const uint8_t* d) {
  static const Piece order[4] = { { 0, 512, 0 }, { 512, 512, 0 }, { 1024, 512, 0 }, { 1536, 512, 0 } };
  static const Piece again[5] = { { 0, 512, 0 }, { 512, 512, 0 }, { 512, 512, 0 }, { 1024, 512, 0 }, { 1536, 512, 0 } };
  static const Piece instead[4] = { { 0, 512, 0 }, { 512, 512, 0 }, { 512, 512, 0 }, { 1536, 512, 0 } };
  static const Piece skipped[3] = { { 0, 512, 0 }, { 512, 512, 0 }, { 1536, 512, 0 } };
  static const Piece bad_dst[4] = { { 0, 512, 0 }, { 512, 512, 1 }, { 1024, 512, 0 }, { 1536, 512, 0 } };
  static const Piece bad_off[2] = { { 0, 514, 0 }, { 514, 1534, 0 } };
  Rom r = { d, 2048u, 0, 0 };
  GbReadGuard q = { rd, &r, 0 };
  GbjFileSum whole, got;
  (void)gbj_file_sum_ok(&q, 2048u, s_scratch, sizeof s_scratch, &whole);
  got = feed(d, order, 4);
  chk("sum", "pieces in order: the whole-file pass's totals", whole.done && got.done && got.a == whole.a && got.b == whole.b);
  got = feed(d, again, 5);
  chk("sum", "a repeated piece is added once", got.done && got.a == whole.a && got.b == whole.b);
  chk("sum", "a piece repeated in another's place: unfinished", !feed(d, instead, 4).done);
  chk("sum", "a skipped piece: unfinished", !feed(d, skipped, 3).done);
  chk("sum", "an unaligned buffer: unfinished", !feed(d, bad_dst, 4).done);
  chk("sum", "an unaligned offset: unfinished", !feed(d, bad_off, 2).done);
}

/* Gold/Crystal: a second bank anchor in front of the real one, its group table pointing elsewhere. The pick must pass it
 * over, so the places are kept and used. */
static void decoy_anchor(const uint8_t* gold, uint32_t size) {
  static RomGbMap2 g; static RomGbMap2Colour c; static RomGbTown t;
  Rom r = { gold, size, 0, 0 };
  GbjKnownRow made;
  chk("decoy", "scan", gbj2_open(&g, &c, &t, rd, &r, size, s_scratch, sizeof s_scratch, &made, NULL));
  uint32_t at = 0;
  for (uint32_t j = 0; j <= RGT_JOBS + RGM2C_JOBS; j++) at += made.n[j];   /* the second anchor's first hit */
  const uint32_t real = made.off[at], hole = 0x1800u;   /* code of bank 0 no rule looks at */
  uint8_t* d = copy(gold, size);
  d[0x14E] ^= 1u;
  memcpy(d + hole, d + real, 16);
  d[hole + 7u] ^= 0x10u;
  static GbPlaces f;
  memset(&f, 0, sizeof f);
  Visit a = visit(d, size, &f, true);
  chk("decoy", "searched and kept", a.filled && a.how == GBPL_PUT);
  Visit b = visit(d, size, &f, true);
  chk("decoy", "then used", b.filled && b.how == GBPL_USED && is_the_scan(d, size));
  free(d);
}

/* The header of a built-in row, the content not: one whole-file pass at each visit, shared by the row and the record. */
static void row_header_other_content(const uint8_t* red, uint32_t size) {
  uint8_t* d = copy(red, size);
  d[size - 0x2000u] ^= 0x01u;
  memcpy(rom_gbjoin_known1, gen_known1, sizeof rom_gbjoin_known1);
  static GbPlaces f;
  memset(&f, 0, sizeof f);
  Visit a = visit(d, size, &f, true);
  chk("F1", "first: searched and kept", a.how == GBPL_PUT && a.r.bytes < 2u * (uint64_t)size + EXTRA);
  Visit b = visit(d, size, &f, true);
  chk("F1", "second: the record, one pass", b.how == GBPL_USED && b.r.bytes < (uint64_t)size + EXTRA);
  memset(&f, 0, sizeof f);
  Visit c = visit(red, size, &f, true);
  chk("F1", "the ROM of the row itself: the row, no file", c.filled && c.how == GBPL_NONE && f.count == 0u && c.r.bytes < (uint64_t)size + EXTRA);
  memset(rom_gbjoin_known1, 0, sizeof rom_gbjoin_known1);
  free(d);
}

/* The compare that lets a row into the file. */
static void the_proof(const uint8_t* red, uint32_t size) {
  Rom r = { red, size, 0, 0 };
  const GbjRom io = { rd, &r, size, s_scratch, sizeof s_scratch };
  static GbjFound v, found;
  GbjKnownRow made;
  memset(&v, 0, sizeof v);
  chk("proof", "scan", gbj1_open(&v.one.g, &v.one.x, &v.one.t, rd, &r, size, s_scratch, sizeof s_scratch, &made, NULL));
  unbind(1u, &v);
  chk("proof", "the made row gives the result", proves(1u, &made, &v, &found, &io));
  v.one.g.size ^= 1u;
  chk("proof", "another map result is not proven", !proves(1u, &made, &v, &found, &io));
  v.one.g.size ^= 1u;
  v.one.x.hitem_off ^= 1u;
  chk("proof", "another extra is not proven", !proves(1u, &made, &v, &found, &io));
  v.one.x.hitem_off ^= 1u;
  v.one.t.rle_off ^= 1u;
  chk("proof", "another town is not proven", !proves(1u, &made, &v, &found, &io));
}

static void the_proof_gen2(const uint8_t* gold, uint32_t size) {
  Rom r = { gold, size, 0, 0 };
  const GbjRom io = { rd, &r, size, s_scratch, sizeof s_scratch };
  static GbjFound v, found;
  GbjKnownRow made;
  memset(&v, 0, sizeof v);
  chk("proof", "Gold scan", gbj2_open(&v.two.g, &v.two.c, &v.two.t, rd, &r, size, s_scratch, sizeof s_scratch, &made, NULL));
  unbind(2u, &v);
  chk("proof", "Gold: the made row gives the result", proves(2u, &made, &v, &found, &io));
  v.two.g.size ^= 1u;
  chk("proof", "Gold: another map result is not proven", !proves(2u, &made, &v, &found, &io));
  v.two.g.size ^= 1u;
  ((uint8_t*)&v.two.c)[0] ^= 1u;
  chk("proof", "Gold: another colour result is not proven", !proves(2u, &made, &v, &found, &io));
  ((uint8_t*)&v.two.c)[0] ^= 1u;
  v.two.t.rle_off ^= 1u;
  chk("proof", "Gold: another town is not proven", !proves(2u, &made, &v, &found, &io));
}

/* 16: handing out the row costs the search no read; the file's version moves with the rules. */
static void costs_and_version(uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  static const uint32_t most[NROMS] = { 518u, 521u, 622u, 630u };
  for (int i = 0; i < NROMS; i++) {
    Rom a = { data[i], size[i], 0, 0 }, b = { data[i], size[i], 0, 0 };
    GbjKnownRow made;
    if (i < 2) {
      static RomGbMap1 g; static RomGbMap1X x; static RomGbTown t;
      (void)gbj1_open(&g, &x, &t, rd, &a, size[i], s_scratch, sizeof s_scratch, NULL, NULL);
      (void)gbj1_open(&g, &x, &t, rd, &b, size[i], s_scratch, sizeof s_scratch, &made, NULL);
    } else {
      static RomGbMap2 g; static RomGbMap2Colour c; static RomGbTown t;
      (void)gbj2_open(&g, &c, &t, rd, &a, size[i], s_scratch, sizeof s_scratch, NULL, NULL);
      (void)gbj2_open(&g, &c, &t, rd, &b, size[i], s_scratch, sizeof s_scratch, &made, NULL);
    }
    printf("  %s: search %u reads, with the row %u\n", kNames[i], (unsigned)a.reads, (unsigned)b.reads);
    chk(kNames[i], "search reads", a.reads <= most[i]);
    chk(kNames[i], "the row costs at most the pick's two reads", b.reads <= a.reads + 2u);
  }
  uint32_t x = 0x811C9DC5u;
  const uint8_t* p = (const uint8_t*)gen_known1;
  for (size_t i = 0; i < sizeof gen_known1; i++) x = (x ^ p[i]) * 0x01000193u;
  p = (const uint8_t*)gen_known2;
  for (size_t i = 0; i < sizeof gen_known2; i++) x = (x ^ p[i]) * 0x01000193u;
  const uint32_t jobs[6] = { RGT_JOBS, RGM1_JOBS, RGM1X_JOBS, RGM2_JOBS, RGM2C_JOBS, GBJ_KNOWN_OFFS };
  for (int i = 0; i < 6; i++) x = (x ^ jobs[i]) * 0x01000193u;
  /* A change here means the scan's rules moved: raise GBPL_VERSION, then pin both. */
  printf("  version %u, rules pin 0x%08X\n", (unsigned)GBPL_VERSION, (unsigned)x);
  chk("version", "rows, job counts and GBPL_VERSION move together", GBPL_VERSION == 1u && x == RULES_PIN);
}

/* ---- a ROM whose size is no multiple of 4: the totals cannot come from the search's own reads ---- */
static uint32_t mix_of(const uint8_t* d, uint32_t n) {   /* the row's mix, word by word, the last word zero-padded */
  uint32_t a = 0, b = 0;
  for (uint32_t i = 0; i < n; i += 4) {
    uint32_t v = 0;
    for (uint32_t j = 0; j < 4 && i + j < n; j++) v |= (uint32_t)d[i + j] << (8 * j);
    a += v;
    b = (((b << 5) | (b >> 27)) + a) * 5u;
  }
  return b;
}

static uint64_t s_odd_bytes;   /* what the last odd_visit read */
static GbplHow odd_visit(int gen, const uint8_t* d, uint32_t size, GbPlaces* file) {
  Rom r = { d, size, 0, 0 };
  GbplHow how = GBPL_NONE;
  if (gen == 1) {
    memset(&s_v1, 0, sizeof s_v1);
    (void)gbj1_visit_fill(&s_v1, false, rd, &r, size, s_scratch, sizeof s_scratch, file, s_proof, true, &how);
  } else {
    memset(&s_v2, 0, sizeof s_v2);
    (void)gbj2_visit_fill(&s_v2, false, rd, &r, size, s_scratch, sizeof s_scratch, file, s_proof, true, &how);
  }
  s_odd_bytes = r.bytes;
  return how;
}

static void odd_size(int gen, const uint8_t* d, uint32_t n) {
  static const int ex[] = { 1, 2, 3, -1 };
  static GbPlaces f;
  for (unsigned i = 0; i < sizeof ex / sizeof *ex; i++) {
    const uint32_t m = n + (uint32_t)ex[i];
    char who[24];
    snprintf(who, sizeof who, "odd gen%d %+d", gen, ex[i]);
    uint8_t* c = malloc(m);
    if (!c) { chk(who, "memory", 0); return; }
    for (uint32_t k = 0; k < m; k++) c[k] = k < n ? d[k] : (uint8_t)(k * 37u + 1u);
    set_sum(c, m);
    memset(&f, 0, sizeof f);
    chk(who, "first visit: searched and kept", odd_visit(gen, c, m, &f) == GBPL_PUT);
    /* the search's own reads are not used here: adding up pads its last piece with zeros inside the search's buffer */
    chk(who, "the totals come from a pass of their own", s_odd_bytes >= 2u * (uint64_t)m);
    chk(who, "the totals are the file's", f.rec[0].a == plain_of(c, m) && f.rec[0].row.mix == mix_of(c, m));
    chk(who, "second visit: the saved record", odd_visit(gen, c, m, &f) == GBPL_USED);
    for (int off = 0; off < 4; off++) {             /* the pass alone, at pieces of other lengths */
      Rom r = { c, m, 0, 0 };
      GbReadGuard q = { rd, &r, 0 };
      GbjFileSum o;
      chk(who, "the file pass adds up every length", gbj_file_sum_ok(&q, m, s_scratch + off, 515u + 4u * (uint32_t)off, &o) &&
          o.a == plain_of(c, m) && o.b == mix_of(c, m));
    }
    c[m - 1] ^= 1u;
    chk(who, "the last byte changed: the record is not used", odd_visit(gen, c, m, &f) != GBPL_USED);
    free(c);
  }
}

int main(void) {
  uint8_t* data[NROMS];
  uint32_t size[NROMS];
  for (int i = 0; i < NROMS; i++) {
    data[i] = load(kNames[i], &size[i]);
    if (!data[i]) return gb_corpus_missing(kNames[i]);
  }
  const uint8_t* const red = data[0];
  const uint32_t rn = size[0], gn = size[2];
  uint8_t* h1 = revision(red, rn, (uint8_t)(red[0x14C] ^ 1u));
  uint8_t* h2 = copy(h1, rn);
  h2[0x14F] ^= 0x5Au;
  uint8_t* h3 = copy(h2, rn);
  uint8_t* h4 = copy(h2, rn);
  uint8_t* g1 = revision(data[2], gn, (uint8_t)(data[2][0x14C] ^ 1u));
  {
    Rom r = { h2, rn, 0, 0 };
    static RomGbMap1 g; static RomGbMap1X x; static RomGbTown t;
    GbMap1Header pallet;
    memset(&pallet, 0, sizeof pallet);
    chk("H3", "Pallet Town's blocks", gbj1_open(&g, &x, &t, rd, &r, rn, s_scratch, sizeof s_scratch, NULL, NULL) && rgm1_header(&g, 0, &pallet));
    h3[pallet.blocks_off] = h2[pallet.blocks_off] == 1u ? 2u : 1u;
    enum { BLOCK = 256 };
    memcpy(h4 + rn - 0x60000u, h2 + rn - 0x40000u, BLOCK);
    memcpy(h4 + rn - 0x40000u, h2 + rn - 0x60000u, BLOCK);
  }

  made_rows(data, size);
  reuse("H1", h1, rn);
  reuse("H2", h2, rn);
  reuse("G1", g1, gn);
  stale(h2, h3, h4, rn, g1, gn);
  bad_files(h2, rn);
  five_games(red, rn);
  part_missing(h2, rn);
  too_many_hits(h2, rn);
  {   /* the proof buffer holds a good row from an earlier visit: without the right to keep, it must not be taken up */
    static GbPlaces f;
    memset(&f, 0, sizeof f);
    (void)visit(h2, rn, &f, true);
    not_kept("no right", h2, rn, false);
  }
  search_fails(red, rn);
  sum_pieces(red);
  refused_fill_is_empty(h2, rn);
  refused_fill_is_empty(g1, gn);
  decoy_anchor(data[2], size[2]);
  decoy_anchor(data[3], size[3]);
  odd_size(1, h2, rn);
  odd_size(2, g1, gn);
  row_header_other_content(red, rn);
  the_proof(red, rn);
  the_proof_gen2(data[2], gn);
  costs_and_version(data, size);

  free(h1); free(h2); free(h3); free(h4); free(g1);
  for (int i = 0; i < NROMS; i++) free(data[i]);
  printf("host_gbplaces: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

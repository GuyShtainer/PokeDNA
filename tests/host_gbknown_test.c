/* Host test for the built-in Game Boy places: the screen art (source/rom_gbui_known.h, rom_gbui_open_known) and the
 * maps (source/rom_gbjoin_known.h, gbj1_open_known / gbj2_open_known, through the visit opens), and the level-up table
 * (source/rom_gblearn_known.h, rom_gblearn_open_known).
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_gbknown_test.c source/gb_shapescan.c source/rom_gbplaces.c source/rom_gbui.c source/gb_sprite_codec.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/rom_gblearn.c source/rom_gblearn_known.c source/gb_edit.c source/data_tables.c source/gb_session.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c -o /tmp/hgbknown && /tmp/hgbknown
 *
 * 1) each stored row equals what a fresh scan of that ROM saves, byte for byte;
 * 2) rom_gbui_open_known gives the scan's result in every field, in at most 30 / 30 / 20 / 21 reads;
 * 3) a changed header byte, a padded file or a changed anchor byte: refused, everything zero;
 * 4) a reader that fails at the first, a middle or the last read: refused, and no read follows;
 * 5) a saved record with another size is not accepted (the accept step the two opens share).
 * Maps, per ROM: 6) each row holds the fresh joined scan's hits (of three weak Gold/Crystal jobs, the picked one);
 * 7) the known open gives the scan's result in every field, in a bounded number of reads before the file's sum;
 * 8) another header or size: no row; 9) a broken byte at any stored place (the sum kept, so only the matcher can see
 * it), a broken roof-colour routine or hidden-item table, a byte changed far from everything, a second copy of a loader: refused;
 * 10) a failed read refuses and no read follows; the visit open answers what the scan answers;
 * 11) each thing the known open demands, alone: the header's 16-bit sum, the row's ordered total (swapped blocks, swapped
 * top bytes 1,024 and 4,096 apart, a second loader whose sum is cancelled), an aligned sum buffer, the town tables, MapScenes and SpriteMovementData.
 * The module under test (source/rom_gbjoin.c) is compiled into this file, over a copy of the generated rows, so a case can
 * give the row its edited file's ordered total and see what else refuses it.
 * Level-up table, per ROM: 12) each row is what a fresh search gives; 13) the known open gives the search's place and the
 * same moves for every species; 14) refused, everything zero: another header hash or size (nothing read), a changed
 * version byte with the header's sums redone, one byte changed far from the table, two swapped blocks (only the ordered
 * total sees it), a wrong place or bank, a failed read; the search still opens those ROMs; 15) a 512-byte buffer that
 * holds no aligned sector is refused, not looped on.
 *
 * ROMs are the developer's own dumps, outside the repo: a missing corpus SKIPS (a named PDNA_ROMS without it fails, tests/gbcorpus.h). */
#include "gbcorpus.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "rom_gbjoin.h"
#include "rom_gblearn.h"
#include "rom_gblearn_known.h"
#include "rom_gbui.h"
#include "rom_gbui_known.h"

/* The generated rows under other names, then the module over rows this test may edit. */
#define rom_gbjoin_known1 gen_known1
#define rom_gbjoin_known2 gen_known2
#include "rom_gbjoin_known.h"
#undef rom_gbjoin_known1
#undef rom_gbjoin_known2
static GbjKnownRow rom_gbjoin_known1[ROM_GBJOIN_KNOWN_PER_GEN], rom_gbjoin_known2[ROM_GBJOIN_KNOWN_PER_GEN];
#define GBJ_OPEN_KNOWN
#include "rom_gbjoin.c"

#define NROMS 4

static const char* const kNames[NROMS] = { "Red.gb", "Yellow.gb", "Gold.gbc", "Crystal.gbc" };
static int g_fail = 0, g_check = 0;
static _Alignas(4) uint8_t s_scratch[4096];

static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct {
  const uint8_t* data;
  uint32_t size;
  uint32_t reads;
  uint32_t fail_at;   /* 1-based read number that fails; 0 = none */
} Rom;

static bool rom_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Rom* r = (Rom*)ctx;
  r->reads++;
  if (r->fail_at && r->reads == r->fail_at) return false;
  if (off > r->size || len > r->size - off) return false;
  memcpy(dst, r->data + off, len);
  return true;
}

/* The whole file in memory (never written back), or NULL when it is not there. */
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

static int scan(const uint8_t* data, uint32_t size, RomGbUi* gu) {
  Rom r = { data, size, 0, 0 };
  return rom_gbui_open(gu, rom_read, &r, size, s_scratch, sizeof s_scratch);
}

static void rows_are_the_scans(const uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  chk("rows", "one row per corpus ROM", ROM_GBUI_KNOWN_COUNT == NROMS);
  for (int i = 0; i < NROMS && i < (int)ROM_GBUI_KNOWN_COUNT; i++) {
    RomGbUi gu;
    RomGbUiLoc loc;
    chk(kNames[i], "the scan accepts the ROM", scan(data[i], size[i], &gu) == 1);
    rom_gbui_save_loc(&gu, &loc);
    chk(kNames[i], "row == fresh scan, byte for byte", memcmp(&loc, &rom_gbui_known[i], sizeof loc) == 0);
  }
}

static int known(Rom* r, RomGbUi* gu) {
  r->reads = 0;
  return rom_gbui_open_known(gu, rom_read, r, r->size, s_scratch, sizeof s_scratch);
}

static int all_zero(const RomGbUi* gu) {
  static const RomGbUi zero;
  return memcmp(gu, &zero, sizeof zero) == 0;
}

static void known_is_the_scan(const uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  static const uint32_t kMaxReads[NROMS] = { 29 + 1, 29 + 1, 19 + 1, 20 + 1 };
  for (int i = 0; i < NROMS; i++) {
    Rom r = { data[i], size[i], 0, 0 };
    static RomGbUi k, s;
    chk(kNames[i], "known open accepts", known(&r, &k) == 1);
    printf("  %s: known open %u reads\n", kNames[i], (unsigned)r.reads);
    chk(kNames[i], "known open's read count", r.reads <= kMaxReads[i]);
    chk(kNames[i], "scan accepts", rom_gbui_open(&s, rom_read, &r, r.size, s_scratch, sizeof s_scratch) == 1);
    chk(kNames[i], "known == scan in every field", memcmp(&k, &s, sizeof k) == 0);
  }
}

static void other_roms_get_no_row(const uint8_t* red, uint32_t size) {
  uint8_t* d = calloc(2u * size, 1);
  if (!d) { chk("Red", "memory", 0); return; }
  memcpy(d, red, size);
  Rom r = { d, size, 0, 0 };
  RomGbUi gu;
  d[0x134] ^= 0x01u;                           /* a title letter; the header checksum is kept right */
  d[0x14D] = (uint8_t)(d[0x14D] + ((red[0x134] & 1u) ? 1 : -1));
  chk("Red", "changed header: the scan still accepts it", scan(d, size, &gu) == 1);
  chk("Red", "changed header: no row", known(&r, &gu) == 0 && all_zero(&gu));
  memcpy(d, red, size);
  r.size = 2u * size;
  chk("Red", "padded to 2 MB: no row", known(&r, &gu) == 0 && all_zero(&gu));
  free(d);
}

static void a_changed_anchor_is_refused(const char* who, const uint8_t* rom, uint32_t size, const RomGbUiLoc* row) {
  uint8_t* d = malloc(size);
  if (!d) { chk(who, "memory", 0); return; }
  memcpy(d, rom, size);
  int broke = 0;
  for (uint32_t a = 0; a < ROM_GBUI_ANCH_COUNT; a++) {
    if (!row->anchor[a]) continue;
    Rom r = { d, size, 0, 0 };
    RomGbUi gu;
    d[row->anchor[a]] ^= 0xFFu;
    char what[64];
    snprintf(what, sizeof what, "anchor %u changed: refused, all zero", (unsigned)a);
    chk(who, what, known(&r, &gu) == 0 && all_zero(&gu));
    d[row->anchor[a]] ^= 0xFFu;
    broke++;
  }
  chk(who, "anchors were tried", broke >= 4);
  free(d);
}

static void a_failed_read_is_refused(const uint8_t* red, uint32_t size) {
  Rom r = { red, size, 0, 0 };
  RomGbUi gu;
  chk("Red", "known open accepts", known(&r, &gu) == 1);
  uint32_t n = r.reads;
  const uint32_t at[3] = { 1u, n / 2u, n };
  for (int i = 0; i < 3; i++) {
    r.fail_at = at[i];
    char what[64];
    snprintf(what, sizeof what, "read %u of %u fails: refused, all zero", (unsigned)at[i], (unsigned)n);
    chk("Red", what, known(&r, &gu) == 0 && all_zero(&gu));
    snprintf(what, sizeof what, "no read after read %u", (unsigned)at[i]);
    chk("Red", what, r.reads == at[i]);
  }
}

/* The size compare of the shared accept step, reached through a saved record: a ROM cannot reach it, because the
 * header's size code already ties the size to the hash. A refused record costs a full scan. */
static void a_record_of_another_size_is_scanned(const uint8_t* red, uint32_t size) {
  Rom r = { red, size, 0, 0 };
  RomGbUi gu;
  RomGbUiLoc loc = rom_gbui_known[0];
  loc.size = size * 2u;
  chk("Red", "open_loc still opens", rom_gbui_open_loc(&gu, rom_read, &r, size, s_scratch, sizeof s_scratch, &loc) == 1);
  chk("Red", "a record of another size was scanned over", r.reads > 100u);
}

/* ================================================================ maps ==== */

#define SUM_LEN_MIN 1000u   /* a longer read than any matcher's or decide's is the whole-file sum's */

typedef struct {
  const uint8_t* data;
  uint32_t size, reads, sum_reads, fail_at;   /* fail_at: 1-based over all reads; 0 = none */
  uint32_t unaligned;                         /* sum reads into a buffer that is not 4-aligned */
} MRom;

/* The failing read still delivers its bytes: code that ignores the result must not be saved by stale data. */
static bool m_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  MRom* r = (MRom*)ctx;
  r->reads++;
  if (len >= SUM_LEN_MIN) r->sum_reads++;
  if (len >= SUM_LEN_MIN && ((uintptr_t)dst & 3u)) r->unaligned++;
  if (off > r->size || len > r->size - off) return false;
  memcpy(dst, r->data + off, len);
  return !(r->fail_at && r->reads == r->fail_at);
}

typedef struct { bool ok; RomGbMap1 g; RomGbMap1X x; RomGbTown t; RomGbMap2 g2; RomGbMap2Colour c; } Maps;

static int gen_of(int i) { return i < 2 ? 1 : 2; }

/* how: 0 = the scan, 1 = the known open, 2 = the visit open (a fresh visit). */
static void open_maps(int how, int gen, MRom* r, Maps* m) {
  static Gbj1Visit v1;
  static Gbj2Visit v2;
  memset(m, 0, sizeof *m);
  r->reads = r->sum_reads = 0;
  if (gen == 1) {
    memset(&v1, 0, sizeof v1);
    m->ok = how == 0 ? gbj1_open(&m->g, &m->x, &m->t, m_read, r, r->size, s_scratch, sizeof s_scratch, NULL, NULL)
          : how == 1 ? gbj1_open_known(&m->g, &m->x, &m->t, m_read, r, r->size, s_scratch, sizeof s_scratch)
                     : gbj1_visit_open(&v1, false, &m->g, &m->x, &m->t, m_read, r, r->size, s_scratch, sizeof s_scratch);
  } else {
    memset(&v2, 0, sizeof v2);
    m->ok = how == 0 ? gbj2_open(&m->g2, &m->c, &m->t, m_read, r, r->size, s_scratch, sizeof s_scratch, NULL, NULL)
          : how == 1 ? gbj2_open_known(&m->g2, &m->c, &m->t, m_read, r, r->size, s_scratch, sizeof s_scratch)
                     : gbj2_visit_open(&v2, false, &m->g2, &m->c, &m->t, m_read, r, r->size, s_scratch, sizeof s_scratch);
  }
}

static int maps_zero(const Maps* m) {
  static const Maps zero;
  return !m->ok && memcmp(m, &zero, sizeof zero) == 0;
}

static GbjKnownRow* row_of(int i) { return gen_of(i) == 1 ? &rom_gbjoin_known1[i] : &rom_gbjoin_known2[i - 2]; }

/* Both totals, written apart from the module's: the byte sum without 0x14E/0x14F (not truncated), and, over little-endian
 * words built byte by byte (the last one zero-padded), a running total of the words and a second one that is rotated left by
 * 5 before each addition of the first and multiplied by 5 after it. `rot` 0 gives the plain form, kept to show what it misses. */
static uint32_t sum_of(const uint8_t* d, uint32_t size) {
  uint32_t t = 0;
  for (uint32_t i = 0; i < size; i++)
    if (i != 0x14Eu && i != 0x14Fu) t += d[i];
  return t;
}

static uint32_t total_of(const uint8_t* d, uint32_t size, int rot) {
  uint32_t a = 0, b = 0;
  for (uint32_t i = 0; i < size; i += 4u) {
    uint32_t v = 0;
    for (uint32_t k = 0; k < 4u && i + k < size; k++) v |= (uint32_t)d[i + k] << (8u * k);
    a += v;
    b = rot ? (((b << 5) | (b >> 27)) + a) * 5u : b + a;
  }
  return b;
}

static uint32_t mix_of(const uint8_t* d, uint32_t size) { return total_of(d, size, 1); }

static uint32_t word_at(const uint8_t* d, uint32_t i) {
  return (uint32_t)d[i] | ((uint32_t)d[i + 1u] << 8) | ((uint32_t)d[i + 2u] << 16) | ((uint32_t)d[i + 3u] << 24);
}

/* How many swaps of the top bytes of two words 128 bytes apart leave both running totals as they were (the rotate comes round
 * after 32 words: without the factor about one swap in 300 does). Only the 33 words from the first to the second are run. */
static uint32_t near_swaps_kept(const uint8_t* d, uint32_t size) {
  uint32_t a = 0, b = 0, kept = 0;
  for (uint32_t i = 0; i + 132u <= size; i += 4u) {
    if (d[i + 3u] != d[i + 131u]) {
      uint32_t a1 = a, b1 = b, a2 = a, b2 = b;
      for (uint32_t k = 0; k <= 128u; k += 4u) {
        const uint32_t v = word_at(d, i + k), other = k == 0u ? d[i + 131u] : k == 128u ? d[i + 3u] : v >> 24;
        a1 += v; b1 = (((b1 << 5) | (b1 >> 27)) + a1) * 5u;
        a2 += (v & 0xFFFFFFu) | (other << 24); b2 = (((b2 << 5) | (b2 >> 27)) + a2) * 5u;
      }
      kept += a1 == a2 && b1 == b2;
    }
    a += word_at(d, i); b = (((b << 5) | (b >> 27)) + a) * 5u;
  }
  return kept;
}

/* The joined job table of a generation, in rom_gbjoin.c's order. */
static uint32_t job_table(int gen, GbShapeJob* jobs) {
  static RgtHits th; static Rgm1xHits xh; static Rgm1Hits mh1; static Rgm2cHits ch; static Rgm2Hits mh2;
  rgt_jobs((uint8_t)gen, jobs, &th);
  if (gen == 1) {
    rgm1x_jobs(jobs + RGT_JOBS, &xh);
    rgm1_jobs(jobs + RGT_JOBS + RGM1X_JOBS, &mh1);
    return RGT_JOBS + RGM1X_JOBS + RGM1_JOBS;
  }
  rgm2c_jobs(jobs + RGT_JOBS, &ch);
  rgm2_jobs(jobs + RGT_JOBS + RGM2C_JOBS, &mh2);
  return RGT_JOBS + RGM2C_JOBS + RGM2_JOBS;
}

static void map_row_is_the_scans(int i, const uint8_t* rom, uint32_t size) {
  GbShapeJob jobs[GB_SHAPE_JOBS];
  const int gen = gen_of(i);
  const uint32_t n = job_table(gen, jobs);
  MRom r = { rom, size, 0, 0, 0, 0 };
  chk(kNames[i], "maps: the joined scan runs", gb_shapescan(m_read, &r, size, s_scratch, sizeof s_scratch, jobs, n) == 1);
  const GbjKnownRow* row = row_of(i);
  chk(kNames[i], "maps: row size", row->size == size);
  chk(kNames[i], "maps: row's ordered total is the file's", row->mix == mix_of(rom, size));
  uint32_t at = 0, stored = 0;
  for (uint32_t j = 0; j < n; j++) {
    const int picked = gen == 2 && (j == RGT_JOBS + 1u || j == RGT_JOBS + 2u || j == RGT_JOBS + RGM2C_JOBS + 1u);
    char what[64];
    snprintf(what, sizeof what, "maps: job %u count", (unsigned)j);
    chk(kNames[i], what, picked ? row->n[j] == 1u : row->n[j] == jobs[j].n && jobs[j].n <= jobs[j].cap);
    for (uint32_t k = 0; k < row->n[j] && at < GBJ_KNOWN_OFFS; k++, at++) {
      int found = 0;
      for (uint32_t h = 0; h < jobs[j].n && h < jobs[j].cap; h++)
        if (jobs[j].off[h] == row->off[at] && (picked || h == k)) found = 1;
      snprintf(what, sizeof what, "maps: job %u place %u is the scan's", (unsigned)j, (unsigned)k);
      chk(kNames[i], what, found);
    }
    stored += row->n[j];
  }
  printf("  %s: %u places stored\n", kNames[i], (unsigned)stored);
}

static void map_known_is_the_scan(int i, const uint8_t* rom, uint32_t size) {
  static const uint32_t kMaxReads[NROMS] = { 278 + 1, 282 + 1, 124 + 1, 132 + 1 };
  const int gen = gen_of(i);
  MRom r = { rom, size, 0, 0, 0, 0 };
  Maps s, k, v;
  open_maps(0, gen, &r, &s);
  chk(kNames[i], "maps: the scan accepts", s.ok && (gen == 1 ? s.x.ok && s.x.hid_ok : s.c.ok && s.g2.scenes_off && s.g2.sprmove_off) && s.t.gen);
  open_maps(1, gen, &r, &k);
  printf("  %s: known maps %u reads + %u of the sum\n", kNames[i], (unsigned)(r.reads - r.sum_reads), (unsigned)r.sum_reads);
  chk(kNames[i], "maps: known accepts", k.ok);
  chk(kNames[i], "maps: known == scan in every field", memcmp(&k, &s, sizeof k) == 0);
  chk(kNames[i], "maps: reads before the sum", r.reads - r.sum_reads <= kMaxReads[i]);
  chk(kNames[i], "maps: the sum reads the file once", r.sum_reads == (size + sizeof s_scratch - 1u) / sizeof s_scratch);
  open_maps(2, gen, &r, &v);
  chk(kNames[i], "maps: visit open == scan", memcmp(&v, &s, sizeof v) == 0);
  chk(kNames[i], "maps: visit open did not scan", r.reads - r.sum_reads <= kMaxReads[i] + 1u);
}

/* Take `delta` out of the bytes at the end of the file, none at or below `floor`, so the header's sum holds again. */
static void absorb(uint8_t* d, uint32_t size, uint32_t floor, int delta) {
  for (uint32_t i = size - 1u; delta != 0 && i > floor; i--) {
    int take = delta > 0 ? (delta < d[i] ? delta : d[i]) : -(-delta < 255 - d[i] ? -delta : 255 - d[i]);
    d[i] = (uint8_t)(d[i] - take);
    delta -= take;
  }
  chk("sum", "the difference was absorbed", delta == 0);
}

/* Change d[at] to `to` with the header's sum kept. */
static void change_keeping_sum(uint8_t* d, uint32_t size, uint32_t at, uint8_t to) {
  const int delta = (int)to - (int)d[at];
  d[at] = to;
  absorb(d, size, at + 0x1000u, delta);
}

/* TOTALS_OWN: the row gets `d`'s ordered total first, so that total cannot be what refuses. */
enum { TOTALS_ROW = 0, TOTALS_OWN = 1 };

static void known_open_of(int i, const uint8_t* d, uint32_t size, int totals, Maps* k) {
  MRom r = { d, size, 0, 0, 0, 0 };
  GbjKnownRow* row = row_of(i);
  const uint32_t mix = row->mix;
  if (totals == TOTALS_OWN) row->mix = mix_of(d, size);
  open_maps(1, gen_of(i), &r, k);
  row->mix = mix;
}

/* The known open refuses `d`, and the visit open answers what the scan answers. */
static void refused_and_scanned(int i, const uint8_t* d, uint32_t size, int totals, const char* what) {
  MRom r = { d, size, 0, 0, 0, 0 };
  GbjKnownRow* row = row_of(i);
  const uint32_t mix = row->mix;
  Maps s, k, v;
  char msg[96];
  known_open_of(i, d, size, totals, &k);
  snprintf(msg, sizeof msg, "maps: %s: known says no, all zero", what);
  chk(kNames[i], msg, maps_zero(&k));
  if (totals == TOTALS_OWN) row->mix = mix_of(d, size);
  open_maps(0, gen_of(i), &r, &s);
  open_maps(2, gen_of(i), &r, &v);
  row->mix = mix;
  snprintf(msg, sizeof msg, "maps: %s: visit open == scan", what);
  chk(kNames[i], msg, v.ok == s.ok && (!s.ok || memcmp(&v, &s, sizeof v) == 0));
}

static void map_broken_places(int i, const uint8_t* rom, uint32_t size) {
  uint8_t* d = malloc(size);
  if (!d) { chk(kNames[i], "memory", 0); return; }
  GbShapeJob jobs[GB_SHAPE_JOBS];
  const uint32_t n = job_table(gen_of(i), jobs);
  const GbjKnownRow* row = row_of(i);
  uint32_t at = 0;
  for (uint32_t j = 0; j < n; j++)
    for (uint32_t k = 0; k < row->n[j]; k++, at++) {
      memcpy(d, rom, size);
      const uint32_t where = row->off[at] + jobs[j].rule->key;
      change_keeping_sum(d, size, where, (uint8_t)(d[where] ^ 0xFFu));
      char what[64];
      snprintf(what, sizeof what, "place %u broken", (unsigned)at);
      refused_and_scanned(i, d, size, TOTALS_OWN, what);
    }
  chk(kNames[i], "maps: places were tried", at >= 13u);
  memcpy(d, rom, size);
  d[size - 0x2000u] ^= 0x01u;
  refused_and_scanned(i, d, size, TOTALS_OWN, "one byte far from every place");
  free(d);
}

/* Gold: the roof colours' own routine is not a stored place; only the colour decide sees it. */
static void map_broken_roof(const uint8_t* rom, uint32_t size) {
  uint8_t* d = malloc(size);
  if (!d) { chk("Gold", "memory", 0); return; }
  memcpy(d, rom, size);
  const GbjKnownRow* row = row_of(2);
  uint32_t env2 = 0, at = 0, roof = 0;
  for (uint32_t j = 0; j <= RGT_JOBS + 2u; at += row->n[j], j++)
    if (j == RGT_JOBS + 2u) env2 = row->off[at];
  for (uint32_t o = env2 + 1u; o < env2 + 120u && !roof; o++)
    if (d[o] == 0x29 && d[o + 1] == 0x29 && d[o + 2] == 0x29 && d[o + 3] == 0x11 && d[o + 6] == 0x19) roof = o;
  chk("Gold", "maps: the roof routine was found", roof != 0);
  change_keeping_sum(d, size, roof, 0x00);
  refused_and_scanned(2, d, size, TOTALS_OWN, "roof-colour routine broken");
  free(d);
}

/* Red: the hidden-item table's first map id out of range. No stored place and no matcher reads it; only hid_ok does. */
static void map_broken_hidden_table(const uint8_t* rom, uint32_t size) {
  uint8_t* d = malloc(size);
  if (!d) { chk("Red", "memory", 0); return; }
  memcpy(d, rom, size);
  MRom r = { rom, size, 0, 0, 0, 0 };
  Maps s, broken;
  open_maps(0, 1, &r, &s);
  change_keeping_sum(d, size, s.x.hitem_off, 0xFF);
  MRom bad = { d, size, 0, 0, 0, 0 };
  open_maps(0, 1, &bad, &broken);
  chk("Red", "maps: broken hidden table: the scan keeps the map, not hid_ok", broken.ok && broken.x.ok && !broken.x.hid_ok);
  refused_and_scanned(0, d, size, TOTALS_OWN, "hidden-item table broken");
  free(d);
}

/* plan-review.md M1: a second copy of a loader, header and size kept. Once with the header's sum off; once with it
 * cancelled, which only the ordered total sees (the control: with that total matched the row is accepted). */
static void map_second_copy(const uint8_t* red, uint32_t size, uint32_t job, uint32_t look, const char* what) {
  uint8_t* d = malloc(size);
  if (!d) { chk("Red", "memory", 0); return; }
  memcpy(d, red, size);
  const GbjKnownRow* row = row_of(0);
  uint32_t at = 0;
  for (uint32_t j = 0; j < job; j++) at += row->n[j];
  const uint32_t to = 0xFC52u;
  int is_free = 1;
  for (uint32_t i = 0; i < look; i++) is_free &= d[to + i] == 0u;
  chk("Red", "maps: the space for the copy is free", is_free);
  memcpy(d + to, d + row->off[at], look);
  refused_and_scanned(0, d, size, TOTALS_OWN, what);
  absorb(d, size, to + 0x1000u, (int)(sum_of(d, size) - sum_of(red, size)));
  chk("Red", "maps: copy with a cancelled sum: the header's sum holds", sum_of(d, size) == sum_of(red, size));
  Maps k;
  known_open_of(0, d, size, TOTALS_OWN, &k);
  chk("Red", "maps: copy with a cancelled sum: the sum alone would accept it", k.ok);
  refused_and_scanned(0, d, size, TOTALS_ROW, "a second loader, its sum cancelled");
  free(d);
}

/* Two equal-size blocks swapped: every byte is still there, so only the ordered total differs. */
static void map_swapped_blocks(int i, const uint8_t* rom, uint32_t size) {
  enum { BLOCK = 256 };
  const uint32_t x = size - 0x60000u, y = size - 0x40000u;
  uint8_t* d = malloc(size);
  if (!d) { chk(kNames[i], "memory", 0); return; }
  memcpy(d, rom, size);
  chk(kNames[i], "maps: the two blocks differ", memcmp(rom + x, rom + y, BLOCK) != 0);
  memcpy(d + x, rom + y, BLOCK);
  memcpy(d + y, rom + x, BLOCK);
  chk(kNames[i], "maps: swapped blocks: the header's sum holds", sum_of(d, size) == sum_of(rom, size));
  Maps k;
  known_open_of(i, d, size, TOTALS_OWN, &k);
  chk(kNames[i], "maps: swapped blocks: nothing else refuses", k.ok);
  refused_and_scanned(i, d, size, TOTALS_ROW, "two blocks swapped");
  free(d);
}

/* The top bytes of two words `apart` bytes from each other, swapped: the header's sum holds, and so does the plain running
 * total of totals (the difference is taken a multiple of 256 words times, into bit 24 and above). */
static void map_swapped_top_bytes(int i, const uint8_t* rom, uint32_t size, uint32_t apart) {
  uint32_t x = (size - 0x50000u) | 3u;
  for (uint32_t n = 0; n < 0x1000u && rom[x] == rom[x + apart]; n++) x += 4u;
  uint8_t* d = malloc(size);
  if (!d) { chk(kNames[i], "memory", 0); return; }
  memcpy(d, rom, size);
  d[x] = rom[x + apart];
  d[x + apart] = rom[x];
  chk(kNames[i], "maps: top bytes swapped: the two differ", rom[x] != rom[x + apart]);
  chk(kNames[i], "maps: top bytes swapped: the header's sum holds", sum_of(d, size) == sum_of(rom, size));
  chk(kNames[i], "maps: top bytes swapped: the plain total misses it", total_of(d, size, 0) == total_of(rom, size, 0));
  Maps k;
  known_open_of(i, d, size, TOTALS_OWN, &k);
  chk(kNames[i], "maps: top bytes swapped: nothing else refuses", k.ok);
  char what[64];
  snprintf(what, sizeof what, "top bytes swapped %u apart", (unsigned)apart);
  refused_and_scanned(i, d, size, TOTALS_ROW, what);
  free(d);
}

/* +0x80 on two far bytes: the sum moves by 0x100, its low byte does not. */
static void map_high_byte_of_the_sum(int i, const uint8_t* rom, uint32_t size) {
  uint8_t* d = malloc(size);
  if (!d) { chk(kNames[i], "memory", 0); return; }
  memcpy(d, rom, size);
  uint32_t changed = 0;
  for (uint32_t at = size - 0x2000u; changed < 2u && at > size / 2u; at -= 0x1000u)
    if (d[at] < 0x80u) { d[at] = (uint8_t)(d[at] + 0x80u); changed++; }
  chk(kNames[i], "maps: the sum moved by exactly 0x100", sum_of(d, size) - sum_of(rom, size) == 0x100u);
  refused_and_scanned(i, d, size, TOTALS_OWN, "+0x80 on two far bytes");
  free(d);
}

/* A scratch that is not 4-aligned: the sum still reads into an aligned buffer (the ARM7 rotates an unaligned word). */
static void map_skewed_scratch(const uint8_t* red, uint32_t size) {
  MRom r = { red, size, 0, 0, 0, 0 };
  Maps s, k;
  open_maps(0, 1, &r, &s);
  memset(&k, 0, sizeof k);
  r.sum_reads = r.unaligned = 0;
  k.ok = gbj1_open_known(&k.g, &k.x, &k.t, m_read, &r, size, s_scratch + 1, sizeof s_scratch - 1u);
  chk("Red", "maps: skewed scratch: known == scan", k.ok && memcmp(&k, &s, sizeof k) == 0);
  chk("Red", "maps: skewed scratch: every sum read is 4-aligned", r.sum_reads > 0u && r.unaligned == 0u);
}

/* One table the known open demands, broken in `d` (sum kept by the caller): the scan keeps the map without it. */
enum { LOST_TOWN, LOST_SCENES, LOST_SPRMOVE };

static void table_is_demanded(int i, const uint8_t* d, uint32_t size, int which, const char* what) {
  MRom r = { d, size, 0, 0, 0, 0 };
  Maps s;
  open_maps(0, gen_of(i), &r, &s);
  const bool lost = which == LOST_TOWN ? !s.t.gen : which == LOST_SCENES ? !s.g2.scenes_off : !s.g2.sprmove_off;
  char msg[96];
  snprintf(msg, sizeof msg, "maps: %s: the scan keeps the map without it", what);
  chk(kNames[i], msg, s.ok && lost);
  refused_and_scanned(i, d, size, TOTALS_OWN, what);
}

static void map_lost_tables(const uint8_t* red, uint32_t red_size, const uint8_t* gold, uint32_t gold_size) {
  uint8_t* d = malloc(gold_size > red_size ? gold_size : red_size);
  if (!d) { chk("Red", "memory", 0); return; }
  MRom r = { red, red_size, 0, 0, 0, 0 };
  Maps s;
  open_maps(0, 1, &r, &s);
  memcpy(d, red, red_size);
  change_keeping_sum(d, red_size, s.t.rle_off, 0x00);   /* an empty Town Map stream */
  table_is_demanded(0, d, red_size, LOST_TOWN, "Gen-1 town map broken");

  MRom g = { gold, gold_size, 0, 0, 0, 0 };
  open_maps(0, 2, &g, &s);
  int16_t px, py;
  uint16_t name = 0;
  chk("Gold", "maps: Kanto's first landmark", rgt2_landmark(&s.t, s.t.kanto_first, &px, &py, &name));
  const uint32_t letter = s.t.bank_base + (uint32_t)name - 0x4000u;
  memcpy(d, gold, gold_size);
  change_keeping_sum(d, gold_size, letter, (uint8_t)(d[letter] ^ 0x01u));
  table_is_demanded(2, d, gold_size, LOST_TOWN, "Gen-2 landmarks broken");

  const GbjKnownRow* row = row_of(2);
  uint32_t at = 0;
  for (uint32_t j = 0; j < RGT_JOBS + RGM2C_JOBS + 3u; j++) at += row->n[j];
  const uint32_t scene = row->off[at], copy = row->off[at + row->n[RGT_JOBS + RGM2C_JOBS + 3u]];
  memcpy(d, gold, gold_size);
  change_keeping_sum(d, gold_size, scene + 1u, 0xFF);   /* MapScenes' bank: past the file */
  table_is_demanded(2, d, gold_size, LOST_SCENES, "MapScenes out of the file");
  memcpy(d, gold, gold_size);
  change_keeping_sum(d, gold_size, copy + 5u, 0xFF);    /* SpriteMovementData's bank: past the file */
  table_is_demanded(2, d, gold_size, LOST_SPRMOVE, "SpriteMovementData out of the file");
  free(d);
}

static void map_other_roms(const uint8_t* red, uint32_t size) {
  uint8_t* d = calloc(2u * size, 1);
  if (!d) { chk("Red", "memory", 0); return; }
  memcpy(d, red, size);
  d[0x134] ^= 0x01u;                                                 /* a title letter ... */
  d[0x14D] = (uint8_t)(d[0x14D] + ((red[0x134] & 1u) ? 1 : -1));     /* ... the header check and the file's sum kept */
  refused_and_scanned(0, d, size, TOTALS_OWN, "changed header");
  memcpy(d, red, size);
  refused_and_scanned(0, d, 2u * size, TOTALS_OWN, "padded to 2 MB");
  free(d);
}

static void map_failed_reads(const uint8_t* red, uint32_t size) {
  MRom r = { red, size, 0, 0, 0, 0 };
  Maps k;
  open_maps(1, 1, &r, &k);
  const uint32_t n = r.reads;
  const uint32_t at[3] = { 1u, n / 2u, n };
  for (int i = 0; i < 3; i++) {
    r.fail_at = at[i];
    open_maps(1, 1, &r, &k);
    char what[64];
    snprintf(what, sizeof what, "maps: read %u of %u fails: all zero", (unsigned)at[i], (unsigned)n);
    chk("Red", what, maps_zero(&k));
    snprintf(what, sizeof what, "maps: no read after read %u", (unsigned)at[i]);
    chk("Red", what, r.reads == at[i]);
  }
}

static void maps_tests(const uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  for (int i = 0; i < NROMS; i++) {
    map_row_is_the_scans(i, data[i], size[i]);
    map_known_is_the_scan(i, data[i], size[i]);
  }
  map_broken_places(0, data[0], size[0]);
  map_broken_places(2, data[2], size[2]);
  map_broken_roof(data[2], size[2]);
  map_broken_hidden_table(data[0], size[0]);
  map_other_roms(data[0], size[0]);
  map_second_copy(data[0], size[0], RGT_JOBS + 2u, 15u, "a second toggle loader");
  map_second_copy(data[0], size[0], RGT_JOBS + RGM1X_JOBS, 14u, "a second map-bank loader");
  map_swapped_blocks(0, data[0], size[0]);
  map_swapped_blocks(2, data[2], size[2]);
  for (int i = 0; i < NROMS; i++) chk(kNames[i], "sum: no top-byte swap 128 bytes apart is missed", near_swaps_kept(data[i], size[i]) == 0u);
  for (int i = 0; i < NROMS; i += 2) {
    map_swapped_top_bytes(i, data[i], size[i], 1024u);
    map_swapped_top_bytes(i, data[i], size[i], 4096u);
  }
  map_high_byte_of_the_sum(0, data[0], size[0]);
  map_high_byte_of_the_sum(2, data[2], size[2]);
  map_skewed_scratch(data[0], size[0]);
  map_lost_tables(data[0], size[0], data[2], size[2]);
  map_failed_reads(data[0], size[0]);
}

/* ------------------------------------------------- the level-up table ---- */

static uint32_t id_of(const uint8_t* d) {
  uint32_t x = 0x811C9DC5u;   /* FNV-1a over 0x100..0x14F */
  for (uint32_t i = 0; i < 0x50u; i++) x = (x ^ d[0x100u + i]) * 0x01000193u;
  return x;
}

static int learn_zero(const RomGbLearn* rl) {
  static const RomGbLearn zero;
  return memcmp(rl, &zero, sizeof zero) == 0;
}

static int learn_known(Rom* r, int i, uint32_t id, uint32_t size, RomGbLearn* rl) {
  r->reads = 0;
  memset(rl, 0xA5, sizeof *rl);
  return rom_gblearn_open_known(rl, (uint8_t)gen_of(i), id, rom_read, r, size, s_scratch, sizeof s_scratch, NULL);
}

/* The known open refuses `d` with everything zero; the search (if `searches`) still opens it at the row's place. */
static void learn_refuses(int i, const uint8_t* d, uint32_t size, int searches, const char* what) {
  Rom r = { d, size, 0, 0 };
  RomGbLearn rl;
  chk(kNames[i], what, learn_known(&r, i, id_of(d), size, &rl) == 0);
  chk(kNames[i], what, learn_zero(&rl));
  if (!searches) return;
  chk(kNames[i], what, rom_gblearn_open(&rl, (uint8_t)gen_of(i), rom_read, &r, size) == 1 &&
                       rl.table_off == rom_gblearn_known[i].off && rl.data_bank == rom_gblearn_known[i].bank);
}

static void learn_is_the_search(int i, const uint8_t* rom, uint32_t size) {
  const RomGbLearnKnownRow* row = &rom_gblearn_known[i];
  const uint8_t gen = (uint8_t)gen_of(i);
  Rom r = { rom, size, 0, 0 }, r2 = { rom, size, 0, 0 };
  RomGbLearn k, s;
  chk(kNames[i], "learn: the search accepts", rom_gblearn_open(&s, gen, rom_read, &r2, size) == 1);
  chk(kNames[i], "learn: row == fresh search", row->hash == id_of(rom) && row->size == size && row->off == s.table_off &&
                                              row->bank == s.data_bank && row->mix == mix_of(rom, size));
  const uint32_t search_reads = r2.reads;
  chk(kNames[i], "learn: known accepts", learn_known(&r, i, id_of(rom), size, &k) == 1);
  printf("  %s: level-up table: search %u reads, known %u (%u of them the sum)\n", kNames[i], (unsigned)search_reads,
         (unsigned)r.reads, (unsigned)((size + sizeof s_scratch - 1u) / sizeof s_scratch));
  chk(kNames[i], "learn: known == search", k.ok && s.ok && k.gen == s.gen && k.size == s.size && k.banks == s.banks &&
                 k.table_off == s.table_off && k.data_bank == s.data_bank && k.read == s.read);
  if (!k.ok || !s.ok) return;
  k.ctx = &r; s.ctx = &r2;
  const uint16_t n = gen == 1 ? 151u : 251u;
  unsigned bad = 0, some = 0;
  for (uint16_t dex = 1; dex <= n; dex++)
    for (unsigned lv = 5; lv <= 100; lv += 19) {
      uint8_t a[4] = { 0 }, b[4] = { 0 };
      const int na = rom_gblearn_moves_at(&k, dex, (uint8_t)lv, a), nb = rom_gblearn_moves_at(&s, dex, (uint8_t)lv, b);
      if (na < 0 || na != nb || memcmp(a, b, sizeof a) != 0) bad++;
      else if (na > 0) some++;
    }
  chk(kNames[i], "learn: every species' moves equal", bad == 0 && some > n);
}

static void learn_refusals(int i, const uint8_t* rom, uint32_t size) {
  const RomGbLearnKnownRow* row = &rom_gblearn_known[i];
  const uint8_t gen = (uint8_t)gen_of(i);
  Rom r = { rom, size, 0, 0 };
  RomGbLearn rl;
  chk(kNames[i], "learn: another header hash", learn_known(&r, i, id_of(rom) ^ 1u, size, &rl) == 0 && learn_zero(&rl));
  chk(kNames[i], "learn: another hash reads nothing", r.reads == 0);
  uint8_t* d = malloc((size_t)size * 2u);
  if (!d) { chk(kNames[i], "learn: memory", 0); return; }
  memcpy(d, rom, size);
  memset(d + size, 0, size);
  Rom big = { d, size * 2u, 0, 0 };
  chk(kNames[i], "learn: another size", learn_known(&big, i, id_of(d), size * 2u, &rl) == 0 && learn_zero(&rl));
  chk(kNames[i], "learn: another size reads nothing", big.reads == 0);

  /* a revision: the version byte changed, both header sums redone, so only the hash differs */
  d[0x14C] ^= 1u;
  d[0x14D] = (uint8_t)(d[0x14D] + (rom[0x14C] - d[0x14C]));
  const uint32_t want = sum_of(d, size);
  d[0x14E] = (uint8_t)(want >> 8); d[0x14F] = (uint8_t)want;
  learn_refuses(i, d, size, 1, "learn: changed version byte");

  /* one byte changed far from the table, the header untouched */
  memcpy(d, rom, size);
  d[size - 3u] ^= 0x5Au;
  learn_refuses(i, d, size, 1, "learn: one changed byte");

  /* two 512-byte blocks swapped: the header and its sum hold, the ordered total does not */
  memcpy(d, rom, size);
  uint32_t a = size / 2u, b = a + 512u;
  while (b + 512u <= size && memcmp(d + a, d + b, 512u) == 0) b += 512u;
  chk(kNames[i], "learn: two different blocks", b + 512u <= size);
  if (b + 512u <= size) {
    uint8_t t[512];
    memcpy(t, d + a, sizeof t); memcpy(d + a, d + b, sizeof t); memcpy(d + b, t, sizeof t);
    chk(kNames[i], "learn: swap keeps the header sum", sum_of(d, size) == sum_of(rom, size));
    learn_refuses(i, d, size, 1, "learn: swapped blocks");
  }
  free(d);

  /* the place itself */
  r.reads = 0;
  chk(kNames[i], "learn: open_at the place", rom_gblearn_open_at(&rl, gen, rom_read, &r, size, row->off, row->bank) == 1);
  chk(kNames[i], "learn: open_at a shifted place",
      rom_gblearn_open_at(&rl, gen, rom_read, &r, size, row->off + 1u, row->bank) == 0 && learn_zero(&rl));
  chk(kNames[i], "learn: open_at a bank past the file",
      rom_gblearn_open_at(&rl, gen, rom_read, &r, size, row->off, (uint8_t)(size / 0x4000u)) == 0 && learn_zero(&rl));
  chk(kNames[i], "learn: open_at a size that is no ROM",
      rom_gblearn_open_at(&rl, gen, rom_read, &r, size - 1u, row->off, row->bank) == 0 && learn_zero(&rl));

  /* a read that fails: the first ones, one in the table check, the first and last of the sum */
  chk(kNames[i], "learn: clean run", learn_known(&r, i, id_of(rom), size, &rl) == 1);
  const uint32_t all = r.reads, sum = (size + sizeof s_scratch - 1u) / sizeof s_scratch;
  const uint32_t at[] = { 1u, 2u, 3u, (all - sum) / 2u, all - sum, all - sum + 1u, all - 1u, all };
  for (unsigned k = 0; k < sizeof at / sizeof at[0]; k++) {
    r.fail_at = at[k];
    const int got = learn_known(&r, i, id_of(rom), size, &rl);
    char what[64];
    snprintf(what, sizeof what, "learn: read %u of %u fails", (unsigned)at[k], (unsigned)all);
    chk(kNames[i], what, got == 0 && learn_zero(&rl));
  }
}

static void sum_needs_a_chunk(const uint8_t* rom, uint32_t size) {
  Rom r = { rom, size, 0, 0 };
  GbReadGuard q = { rom_read, &r, 0 };
  GbjFileSum s = { 1u, 1u, true, true };
  alarm(60);   /* without the refusal the loop never advances: the alarm makes that a failure, not a hang */
  chk("sum", "512 bytes at skew 1 are refused", !gbj_file_sum_ok(&q, size, s_scratch + 1, 512u, &s) && s.a == 0u && s.b == 0u && !s.done);
  chk("sum", "nothing was read for them", r.reads == 0);
  chk("sum", "513 bytes at skew 3 hold no chunk either", !gbj_file_sum_ok(&q, size, s_scratch + 1, 514u, &s));
  chk("sum", "515 bytes at skew 1 work", gbj_file_sum_ok(&q, size, s_scratch + 1, 515u, &s) && s.b == mix_of(rom, size));
  alarm(0);
}

static void learn_tests(const uint8_t* const data[NROMS], const uint32_t size[NROMS]) {
  chk("learn", "one row per corpus ROM", ROM_GBLEARN_KNOWN_COUNT == NROMS && sizeof rom_gblearn_known == 80u);
  for (int i = 0; i < NROMS && i < (int)ROM_GBLEARN_KNOWN_COUNT; i++) {
    learn_is_the_search(i, data[i], size[i]);
    learn_refusals(i, data[i], size[i]);
  }
  sum_needs_a_chunk(data[0], size[0]);
}

int main(void) {
  const uint8_t* data[NROMS];
  uint32_t size[NROMS];
  for (int i = 0; i < NROMS; i++) {
    data[i] = load(kNames[i], &size[i]);
    if (!data[i]) return gb_corpus_missing(kNames[i]);
  }
  memcpy(rom_gbjoin_known1, gen_known1, sizeof rom_gbjoin_known1);
  memcpy(rom_gbjoin_known2, gen_known2, sizeof rom_gbjoin_known2);
  rows_are_the_scans(data, size);
  known_is_the_scan(data, size);
  other_roms_get_no_row(data[0], size[0]);
  a_changed_anchor_is_refused("Red", data[0], size[0], &rom_gbui_known[0]);
  a_changed_anchor_is_refused("Gold", data[2], size[2], &rom_gbui_known[2]);
  a_failed_read_is_refused(data[0], size[0]);
  a_record_of_another_size_is_scanned(data[0], size[0]);
  maps_tests(data, size);
  learn_tests(data, size);
  for (int i = 0; i < NROMS; i++) free((void*)data[i]);
  printf("host_gbknown: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

/* Host test for source/xfer_chain.c (B547 L1a): the per-mon transfer ledger as an append-only CHAIN of 8-entry files
 * (primary = chunk 0, overflow = /PokeDNA/xfer/more/<KEY>.NN.pds). The REAL xfer_chain.c / xfer_io.c / xfer_heal.c over the
 * REAL lib/fatfs on a RAM disk, with the fail_at / lie_after card knobs.
 *
 *   H1  the 9th entry opens more/<K>.01 and leaves the primary byte-identical; the 17th opens .02
 *   H1b a replace whose old entry is in an EARLIER file appends first and removes second (every fail point: no loss)
 *   H2  an old-format 8-entry primary reads through the chain unchanged; an 18 B empty file is valid, 0 rows
 *   H4a a crash while creating a chunk loses nothing (primary unchanged, an orphan .01.tmp's entry is kept)
 *   H4b an emptied file is kept as 18 B while a later chunk exists, unlinked when it is the last
 *   plus plain asserts: the 2,048-entry wall, chunk-name parsing, every derived path fits.
 *   H3  lookups cross chunks with the single-file rules (find_cell, resolve_home, the native restore pick / home_gen)
 *   H5  a pending promote works on its own chunk (primary untouched)
 *   H7  a transient read fault in append / replace / cache never overwrites a chunk (no loss)
 *   H8  a transient read fault in a re-key strands nothing (every serial reachable from K1 or K2)
 *   H10 the same class, widened (R6-R14): an emptied file, a mis-counted chain end, a torn draft, a refusing re-key
 *   H6  a re-key moves the whole chain, copy-all-then-unlink, with no loss at any fail point (L1b)
 *
 *   cc -std=c11 -Wall -Wextra -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf \
 *      -I tests/hostfat -I lib/fatfs -I source tests/host_xfer_chain_test.c source/xfer_chain.c source/xfer_io.c \
 *      source/xfer_reconcile.c source/gen3_clip.c source/gen12_convert.c \
 *      source/xfer_heal.c source/xfer_rec.c source/gb_sidecar.c source/bank_cell.c source/gb_edit.c source/gen1_save.c \
 *      source/gen1_write.c source/gen2_save.c source/gen2_write.c source/gen3_edit.c source/gen3_mon.c \
 *      source/gen3_box.c source/gen3_save.c source/gen3_daycare.c source/data_tables.c source/item_map_g2g3.c \
 *      source/savefile.c source/log.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c \
 *      -o /tmp/hxc && /tmp/hxc
 *
 * app_can_edit() is stubbed true (pdna_main.c is not linked). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "gb_sidecar.h"
#include "xfer_rec.h"
#include "savefile.h"
#include "xfer_io.h"
#include "xfer_heal.h"
#include "xfer_chain.h"
#include "bank_cell.h"
#include "ramdisk.h"

bool app_can_edit(void) { return true; }
void app_xv_cache_invalidate(void) {}

#define XD "/PokeDNA/xfer"
#define MD XD "/more"
#define KEY 0x0019A3F17C0B44E2ULL
#define KHEX "0019A3F17C0B44E2"
#define P0  XD "/" KHEX ".pds"
#define P1  MD "/" KHEX ".01.pds"
#define P2  MD "/" KHEX ".02.pds"

static int g_fail = 0, t_fail = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("  !! "); printf(__VA_ARGS__); printf("\n"); g_fail++; t_fail++; } } while (0)
static void verdict(const char* name) { printf("%s %s\n", t_fail ? "FAIL" : "PASS", name); t_fail = 0; }

static FATFS s_fs;
static BYTE  s_work[FF_MAX_SS * 2];
static uint8_t g_buf[GBSC_FILE_MAX + 8];

static void fresh_card(void) {
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 0 };
  f_mount(0, "", 0);
  rd_init(8192);
  CHECK(f_mkfs("", &opt, s_work, sizeof s_work) == FR_OK, "f_mkfs");
  CHECK(f_mount(&s_fs, "", 1) == FR_OK, "f_mount");
  CHECK(f_mkdir("/PokeDNA") == FR_OK, "mkdir PokeDNA");
  CHECK(f_mkdir(XD) == FR_OK, "mkdir xfer");
  xr_more_cache_reset();
}
static void cold_boot(void) { f_mount(0, "", 0); CHECK(f_mount(&s_fs, "", 1) == FR_OK, "remount"); xr_more_cache_reset(); }
static void disarm(void) { rd_fail_at = -1; rd_lie_after = -1; rd_lie_writes = 0; }

static bool exists(const char* p) { return f_stat(p, 0) == FR_OK; }
static long slurp(const char* p, uint8_t* out, uint32_t cap) {
  FIL f; UINT br = 0;
  if (f_open(&f, p, FA_READ) != FR_OK) return -1;
  FRESULT fr = f_read(&f, out, cap, &br); f_close(&f);
  return fr == FR_OK ? (long)br : -1;
}
static void put(const char* path, const void* data, unsigned n) {
  FIL f; UINT bw = 0;
  CHECK(f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK, "open %s", path);
  if (n) CHECK(f_write(&f, data, n, &bw) == FR_OK && bw == n, "write %s", path);
  f_close(&f);
}

/* an entry whose cell key (bytes 0..7 of original80) is the serial, so every serial is a distinct cell */
static void mk_entry(GbscEntry* e, uint32_t serial) {
  memset(e, 0, sizeof *e);
  e->gen = GB_GEN2; e->otid16 = 0x1234; e->kind = XR_KIND_NATIVE_HOME; e->state = XR_STATE_PENDING;
  e->direction = XR_DIR_ABROAD_G3;
  e->original80[0] = (uint8_t)serial; e->original80[1] = (uint8_t)(serial >> 8);
  e->original80[2] = (uint8_t)(serial >> 16); e->original80[3] = (uint8_t)(serial >> 24);
  e->original80[4] = 0xA5; e->original80[5] = 0x5A; e->original80[6] = 0x11; e->original80[7] = 0x22;
}
static void cell8_of(uint8_t c[8], uint32_t serial) { GbscEntry e; mk_entry(&e, serial); memcpy(c, e.original80, 8); }
static uint32_t serial_at(const uint8_t* b, uint32_t len, int i) {
  GbscEntry e; if (!gbsc_get(b, len, i, &e)) return 0;
  return (uint32_t)e.original80[0] | (uint32_t)e.original80[1] << 8 | (uint32_t)e.original80[2] << 16 | (uint32_t)e.original80[3] << 24;
}

/* a ledger file at `path` holding serials first..first+n-1 (verified write) */
static uint32_t build(uint8_t* buf, uint32_t first, int n) {
  uint32_t len = (uint32_t)gbsc_init(buf, KEY);
  for (int i = 0; i < n; i++) { GbscEntry e; mk_entry(&e, first + (uint32_t)i); CHECK(gbsc_add(buf, &len, GBSC_FILE_MAX, &e) == i, "gbsc_add"); }
  return len;
}
static void write_file(const char* path, uint32_t first, int n, bool raw) {
  uint8_t b[GBSC_FILE_MAX]; uint32_t l = build(b, first, n);
  if (raw) put(path, b, l); else CHECK(sf_write_verified(path, b, l) == SF_OK, "seed write %s", path);
}
static int count_of(const char* p) {
  static uint8_t b[GBSC_FILE_MAX + 8];
  long n = slurp(p, b, sizeof b);
  return n < 0 ? -1 : gbsc_count(b, (uint32_t)n);
}
static bool same_bytes(const char* p, const uint8_t* b, long n) {
  static uint8_t t[GBSC_FILE_MAX + 8];
  return slurp(p, t, sizeof t) == n && memcmp(t, b, (size_t)n) == 0;
}
static bool has_serial_in(const char* path, uint32_t serial) {
  static uint8_t b[GBSC_FILE_MAX + 8];
  long n = slurp(path, b, sizeof b);
  if (n < 0 || gbsc_count(b, (uint32_t)n) < 0) return false;
  for (int i = 0; i < gbsc_count(b, (uint32_t)n); i++) if (serial_at(b, (uint32_t)n, i) == serial) return true;
  return false;
}
/* boot heal of both folders, then: is `serial` anywhere in the chain (primary, .01 .. .03)? */
static void boot_heal(void) {
  static uint8_t scr[GBSC_FILE_MAX];
  (void)xh_heal_dir(XD, scr, sizeof scr, true, NULL);
  (void)xh_heal_dir(MD, scr, sizeof scr, true, NULL);
}
static bool reachable(uint32_t serial) {
  const char* paths[] = { P0, P1, P2, MD "/" KHEX ".03.pds" };
  for (int i = 0; i < 4; i++) if (has_serial_in(paths[i], serial)) return true;
  return false;
}
/* a verified orphan <path>.tmp holding `serial`? */
static bool tmp_has(const char* path, uint32_t serial) {
  char t[64]; snprintf(t, sizeof t, "%s.tmp", path);
  return has_serial_in(t, serial);
}

/* ---- H1 ----------------------------------------------------------------------------- */
static void test_h1(void) {
  uint8_t base[GBSC_FILE_MAX]; char path[GBSC_PATH_MAX]; unsigned n = 99; uint32_t len = 0;
  fresh_card();
  uint32_t bl = build(base, 1, 8);
  CHECK(sf_write_verified(P0, base, bl) == SF_OK, "seed primary");
  for (uint32_t s = 9; s <= 25; s++) {                      /* 17 appends: #9 opens .01, #17 opens .02 */
    GbscEntry e; mk_entry(&e, s);
    int idx = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
    unsigned want_n = (s - 1) / 8;                           /* 9..16 -> 1, 17..24 -> 2, 25 -> 3 */
    CHECK(idx == (int)((s - 1) % 8), "append %u: idx %d", (unsigned)s, idx);
    CHECK(n == want_n, "append %u: chunk %u want %u", (unsigned)s, n, want_n);
    CHECK(same_bytes(P0, base, (long)bl), "append %u changed the primary", (unsigned)s);
    if (s == 9) CHECK(strcmp(path, P1) == 0 && count_of(P1) == 1 && count_of(P0) == 8, "9th: %s", path);
    if (s == 16) CHECK(count_of(P1) == 8 && !exists(P2), "16th fills .01");
    if (s == 17) CHECK(strcmp(path, P2) == 0 && count_of(P2) == 1 && count_of(P1) == 8, "17th opens .02");
  }
  CHECK(xr_chain_last(KEY) == 3, "chain last %u", xr_chain_last(KEY));
  verdict("H1");
}

/* ---- H1b ---------------------------------------------------------------------------- */
#define C_SER 100u
static unsigned run_replace(void) {   /* returns 1 when the replace reported success */
  uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0;
  uint8_t cell[8]; cell8_of(cell, C_SER);
  GbscEntry e; mk_entry(&e, 300);
  if (sf_read_full(P1, g_buf, sizeof g_buf, &len) != SF_OK) return 0;
  int idx = xr_chain_replace(KEY, 1, cell, 0, -1, &e, false, g_buf, sizeof g_buf, &len, path, &n);
  return idx >= 0;
}
static void seed_h1b(void) {
  fresh_card();
  uint8_t b[GBSC_FILE_MAX]; uint32_t l = (uint32_t)gbsc_init(b, KEY);
  uint32_t ser[8] = { 1, 2, 3, C_SER, 5, 6, 7, 8 };
  for (int i = 0; i < 8; i++) { GbscEntry e; mk_entry(&e, ser[i]); (void)gbsc_add(b, &l, GBSC_FILE_MAX, &e); }
  CHECK(sf_write_verified(P0, b, l) == SF_OK, "seed primary");
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 201, 2, false);
}
static void test_h1b(void) {
  seed_h1b();
  CHECK(run_replace() == 1, "clean replace failed");
  CHECK(count_of(P1) == 3 && has_serial_in(P1, 300) && count_of(P0) == 7 && !has_serial_in(P0, C_SER), "clean: .01 %d, primary %d", count_of(P1), count_of(P0));
  { static uint8_t b[GBSC_FILE_MAX + 8]; long n = slurp(P1, b, sizeof b);
    CHECK(serial_at(b, (uint32_t)n, 2) == 300, "new entry is not last in .01"); }
  int sweeps = 0;
  for (int mode = 0; mode < 2; mode++)
    for (long k = 0; k < 90; k++) {
      seed_h1b();
      if (mode == 0) rd_fail_at = k; else rd_lie_after = k;
      unsigned ok = run_replace();
      disarm(); cold_boot(); boot_heal();
      const uint32_t keep[] = { 1, 2, 3, 5, 6, 7, 8, 201, 202 };
      for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++) CHECK(reachable(keep[i]), "mode %d k=%ld: serial %u LOST", mode, k, (unsigned)keep[i]);
      CHECK(reachable(300) || reachable(C_SER), "mode %d k=%ld: neither the old nor the new entry survives", mode, k);
      if (ok) CHECK(reachable(300), "mode %d k=%ld: reported success but the new entry is missing", mode, k);
      sweeps++;
    }
  printf("  H1b: %d fail points swept\n", sweeps);
  verdict("H1b");
}

/* ---- H2 ----------------------------------------------------------------------------- */
static void test_h2(void) {
  uint8_t b[GBSC_FILE_MAX], got[GBSC_FILE_MAX]; uint32_t len = 0, l2 = 0; char path[GBSC_PATH_MAX]; unsigned n = 9;
  fresh_card();
  uint32_t bl = build(b, 1, 8);
  CHECK(sf_write_verified(P0, b, bl) == SF_OK, "seed old-format primary");
  CHECK(!exists(MD) && xr_chain_last(KEY) == 0, "no more/ folder: chain is the primary alone");
  for (uint32_t s = 1; s <= 8; s++) {
    uint8_t c[8]; cell8_of(c, s);
    int want = gbsc_find_by_key(b, bl, c);
    int idx = xr_chain_find_cell(KEY, c, XR_CHAIN_ALL, got, sizeof got, &len, path, &n);
    CHECK(idx == want && n == 0 && len == bl && memcmp(got, b, bl) == 0 && strcmp(path, P0) == 0, "serial %u: idx %d want %d", (unsigned)s, idx, want);
  }
  { uint8_t c[8]; cell8_of(c, 77);
    CHECK(xr_chain_find_cell(KEY, c, XR_CHAIN_ALL, got, sizeof got, &len, path, &n) == -1, "absent cell found"); }
  CHECK(xr_chunk_open(KEY, 0, got, sizeof got, &l2, path) == SF_OK && l2 == bl && memcmp(got, b, bl) == 0, "chunk_open(0) != xr_open");
  /* an 18 B empty file is a valid ledger: 0 rows, no error, and a chain with no more/ */
  fresh_card();
  uint32_t el = (uint32_t)gbsc_init(b, KEY);
  put(P0, b, el);
  CHECK(el == GBSC_HEADER && count_of(P0) == 0, "empty file: count %d", count_of(P0));
  { uint8_t c[8]; cell8_of(c, 1);
    CHECK(xr_chain_find_cell(KEY, c, XR_CHAIN_ALL, got, sizeof got, &len, path, &n) == -1, "empty file yielded a row");
    CHECK(xr_chunk_open(KEY, 0, got, sizeof got, &l2, path) == SF_OK && gbsc_count(got, l2) == 0, "empty file not read as 0 rows");
    GbscEntry e; mk_entry(&e, 5);
    CHECK(xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n) == 0 && n == 0 && count_of(P0) == 1, "append into an empty primary"); }
  verdict("H2");
}

/* ---- H4a ---------------------------------------------------------------------------- */
static void test_h4a(void) {
  uint8_t base[GBSC_FILE_MAX]; uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0;
  int sweeps = 0, kept_cases = 0;
  for (int mode = 0; mode < 2; mode++)
    for (long k = 0; k < 60; k++) {
      fresh_card();
      uint32_t bl = build(base, 1, 8);
      CHECK(sf_write_verified(P0, base, bl) == SF_OK, "seed primary");
      GbscEntry a; mk_entry(&a, 900);
      if (mode == 0) rd_fail_at = k; else rd_lie_after = k;
      (void)xr_chain_append(KEY, &a, g_buf, sizeof g_buf, &len, path, &n);
      disarm(); cold_boot();
      CHECK(same_bytes(P0, base, (long)bl), "mode %d k=%ld: the primary changed", mode, k);
      bool a_kept = (exists(P1) && has_serial_in(P1, 900)) || (exists(MD) && tmp_has(P1, 900));   /* an A the card holds, in whole */
      GbscEntry b; mk_entry(&b, 901);
      int idx = xr_chain_append(KEY, &b, g_buf, sizeof g_buf, &len, path, &n);
      CHECK(idx >= 0, "mode %d k=%ld: the next append failed (%d)", mode, k, idx);
      boot_heal();
      CHECK(reachable(901), "mode %d k=%ld: the next entry is not there", mode, k);
      if (a_kept) { kept_cases++; CHECK(reachable(900), "mode %d k=%ld: the orphan chunk's entry was lost", mode, k); }
      CHECK(same_bytes(P0, base, (long)bl), "mode %d k=%ld: the primary changed after the 2nd append", mode, k);
      sweeps++;
    }
  CHECK(kept_cases > 0, "no fail point left an orphan chunk (vacuous)");
  printf("  H4a: %d fail points swept, %d left a kept chunk\n", sweeps, kept_cases);
  verdict("H4a");
}

/* ---- H4b ---------------------------------------------------------------------------- */
static void test_h4b(void) {
  uint8_t b[GBSC_FILE_MAX]; uint32_t len = 0;
  fresh_card();
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P0, 1, 1, false);
  write_file(P1, 2, 1, false);
  CHECK(sf_read_full(P0, b, sizeof b, &len) == SF_OK && gbsc_remove(b, &len, 0) == 0 && len == GBSC_HEADER, "remove primary's entry");
  CHECK(xr_ledger_store(P0, b, len) == SF_OK, "store emptied primary");
  CHECK(exists(P0) && count_of(P0) == 0 && exists(P1) && count_of(P1) == 1, "primary kept as an 18 B file while .01 exists");
  CHECK(xr_chain_last(KEY) == 1, "chain still has .01");
  CHECK(sf_read_full(P1, b, sizeof b, &len) == SF_OK && gbsc_remove(b, &len, 0) == 0, "remove .01's entry");
  CHECK(xr_ledger_store(P1, b, len) == SF_OK, "store emptied .01");
  CHECK(!exists(P1) && !exists(P1 ".tmp"), ".01 unlinked when emptied as the last chunk");
  CHECK(exists(P0) && count_of(P0) == 0, "primary stays");
  verdict("H4b");
}

/* ---- plain asserts: the wall, names, paths ---------------------------------------------- */
static void test_plain(void) {
  uint64_t k; unsigned n; char nm[XR_CHUNK_NAME_MAX]; char path[GBSC_PATH_MAX];
  CHECK(xr_chunk_name(nm, KEY, 1) && strcmp(nm, KHEX ".01.pds") == 0, "name %s", nm);
  CHECK(xr_chunk_name(nm, KEY, 255) && strcmp(nm, KHEX ".FF.pds") == 0, "name %s", nm);
  CHECK(!xr_chunk_name(nm, KEY, 0) && !xr_chunk_name(nm, KEY, 256), "name range");
  CHECK(xr_chunk_parse(KHEX ".FF.pds", &k, &n) && k == KEY && n == 255, "parse FF");
  CHECK(xr_chunk_parse(KHEX ".01.pds", &k, &n) && n == 1, "parse 01");
  CHECK(!xr_chunk_parse("0019a3f17c0b44e2.01.pds", &k, &n), "lowercase key accepted");
  CHECK(!xr_chunk_parse(KHEX ".ff.pds", &k, &n), "lowercase NN accepted");
  CHECK(!xr_chunk_parse(KHEX ".00.pds", &k, &n), "NN 00 accepted");
  CHECK(!xr_chunk_parse(KHEX ".1.pds", &k, &n) && !xr_chunk_parse(KHEX ".001.pds", &k, &n), "wrong NN length accepted");
  CHECK(!xr_chunk_parse(KHEX ".pds", &k, &n) && !xr_chunk_parse(KHEX ".01.pdx", &k, &n) && !xr_chunk_parse(KHEX ".01.pds.tmp", &k, &n), "other shapes accepted");
  CHECK(!xr_chunk_parse(NULL, &k, &n) && !xr_chunk_parse("", &k, &n), "null/empty accepted");
  /* every derived path fits */
  for (unsigned c = 1; c <= 255; c += 254) {
    CHECK(xr_chunk_path(path, ~0ULL, c), "chunk_path %u", c);
    size_t L = strlen(path);
    CHECK(L == 42 && L + 4 < GBSC_PATH_MAX && L + 4 < GBSC_PATH_MAX + 8 && L + 8 < GBSC_PATH_MAX + 12, "path length %zu", L);   /* .tmp / .bad / .tmp.bad */
  }
  fresh_card();
  CHECK(xr_path_for_name(path, KHEX ".02.pds") == false && strcmp(path, P2) == 0, "xr_path_for_name routes a chunk name to more/ (%s)", path);
  CHECK(xr_path_for_name(path, KHEX ".pds") == false && strcmp(path, P0) == 0, "xr_path_for_name keeps a primary name in xfer/");
  /* the wall: primary + 255 FULL chunks = 2,048 entries refuse the 2,049th and change nothing */
  fresh_card();
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P0, 1, 8, true);
  for (unsigned c = 1; c <= 255; c++) {
    char p[GBSC_PATH_MAX]; (void)xr_chunk_path(p, KEY, c);
    write_file(p, c * 10000u, 8, true);
  }
  CHECK(xr_chain_last(KEY) == 255, "wall chain last %u", xr_chain_last(KEY));
  { uint8_t before[GBSC_FILE_MAX]; long bn; uint32_t len = 0; char p[GBSC_PATH_MAX]; unsigned nn = 0; GbscEntry e;
    (void)xr_chunk_path(p, KEY, 255);
    bn = slurp(p, before, sizeof before);
    mk_entry(&e, 77777);
    CHECK(xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, p, &nn) == XRC_FULL, "the 2,049th entry was not refused");
    (void)xr_chunk_path(p, KEY, 255);
    CHECK(same_bytes(p, before, bn), "the wall refusal wrote");
    CHECK(xr_chain_last(KEY) == 255, "the wall refusal added a chunk"); }
  verdict("plain");
}


/* ---- H3 ----------------------------------------------------------------------------- */
#define KEY2 0x0DEC0DED12345678ULL
/* the mon every H3 lookup is for: GB_GEN2, otid 0x1234, dv4 0, empty OT name == what mk_entry's entries carry */
static void mk_mon(GbEditMon* m) {
  memset(m, 0, sizeof *m);
  m->gen = GB_GEN2; m->rec_len = 32; m->list_species = 1;
  gb_set_otid(m, 0x1234);
}
/* a G3_HOME ledger entry for mk_mon's mon, written as species `dex`, cell serial `serial` */
static void mk_home(GbscEntry* e, uint32_t serial, uint16_t dex) {
  mk_entry(e, serial);
  e->kind = XR_KIND_G3_HOME; e->state = XR_STATE_NONE; e->species_written = dex;
}
static void seed_file(const char* path, uint64_t key, const GbscEntry* es, int n) {
  uint8_t b[GBSC_FILE_MAX]; uint32_t l = (uint32_t)gbsc_init(b, key);
  for (int i = 0; i < n; i++) CHECK(gbsc_add(b, &l, GBSC_FILE_MAX, &es[i]) == i, "seed gbsc_add");
  CHECK(sf_write_verified(path, b, l) == SF_OK, "seed write %s", path);
}
/* a native Gen-1 / Gen-2 cell (the product's bc_pack), serial = bank_serial */
static void native_cell(uint8_t out80[80], uint8_t gen, uint32_t serial) {
  GbEditMon m; memset(&m, 0, sizeof m);
  m.gen = gen; m.rec_len = gen == GB_GEN1 ? 33 : 32;
  gb_set_species(&m, 25, NULL); gb_set_level(&m, 12);
  gb_set_otid(&m, 0x1234);
  CHECK(bc_pack(&m, 0, 0, 0, serial, out80) == 0 && bc_is_native(out80), "bc_pack gen %u", gen);
}
static void mk_native(GbscEntry* e, uint32_t serial, uint8_t gen) {
  mk_entry(e, serial);
  e->state = XR_STATE_NONE;                          /* a LIVE pick, not a pending one */
  native_cell(e->original80, gen, serial);
}

static void test_h3(void) {
  uint8_t got[GBSC_FILE_MAX]; uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 9;
  GbEditMon mon; mk_mon(&mon);
  GbscEntry es[8];

  /* (i) a cell only in .01 is found there, with the chunk's own bytes and path */
  fresh_card();
  write_file(P0, 1, 8, false);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 201, 2, false);
  { uint8_t c[8]; cell8_of(c, 202);
    int idx = xr_chain_find_cell(KEY, c, XR_CHAIN_ALL, got, sizeof got, &len, path, &n);
    CHECK(idx == 1 && n == 1 && strcmp(path, P1) == 0 && serial_at(got, len, idx) == 202, "(i) idx %d chunk %u %s", idx, n, path); }

  /* (ii) a species-strong match in .01 beats a weak one in the primary */
  fresh_card();
  mk_home(&es[0], 1, 10); seed_file(P0, KEY, es, 1);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  mk_home(&es[0], 2, 25); seed_file(P1, KEY, es, 1);
  { int idx = xr_chain_resolve_home(KEY, &mon, XR_KIND_G3_HOME, 25, got, sizeof got, &len, path, &n);
    CHECK(idx == 0 && n == 1 && strcmp(path, P1) == 0 && serial_at(got, len, idx) == 2, "(ii) idx %d chunk %u serial %u", idx, n, (unsigned)serial_at(got, len, 0)); }

  /* (iii) weak in both: the first chunk (the primary) wins */
  fresh_card();
  mk_home(&es[0], 1, 10); seed_file(P0, KEY, es, 1);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  mk_home(&es[0], 2, 11); seed_file(P1, KEY, es, 1);
  { int idx = xr_chain_resolve_home(KEY, &mon, XR_KIND_G3_HOME, 25, got, sizeof got, &len, path, &n);
    CHECK(idx == 0 && n == 0 && strcmp(path, P0) == 0 && serial_at(got, len, idx) == 1, "(iii) idx %d chunk %u", idx, n); }
  { int idx = xr_chain_resolve_home(KEY, &mon, XR_KIND_NATIVE_HOME, 25, got, sizeof got, &len, path, &n);
    CHECK(idx == -1, "(iii) a G3_HOME-only chain answered a NATIVE_HOME lookup (%d)", idx); }

  /* (iv) a native NATIVE_HOME entry in the primary (Gen 1) and in .01 (Gen 2): the LAST chunk wins both lookups */
  fresh_card();
  mk_native(&es[0], 1, GB_GEN1); mk_home(&es[1], 2, 25);
  seed_file(P0, KEY, es, 2);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  mk_home(&es[0], 3, 25); mk_native(&es[1], 4, GB_GEN2);
  seed_file(P1, KEY, es, 2);
  { GbscEntry pick; unsigned pn = 9; uint8_t want2[80]; native_cell(want2, GB_GEN2, 4);
    CHECK(xr_chain_native_find(KEY, got, sizeof got, &len, path, &n) == 1 && n == 1 && strcmp(path, P1) == 0, "(iv) native_find idx/chunk %u", n);
    CHECK(xr_chain_restore_pick(KEY, got, sizeof got, &len, path, &pn, &pick) == XR_PICK_LIVE && pn == 1 &&
          memcmp(pick.original80, want2, 80) == 0, "(iv) restore_pick chunk %u, wrong cell", pn);
    CHECK(xr_chain_home_gen(KEY, got, sizeof got) == GB_GEN2, "(iv) home_gen %u (primary holds a Gen 1 cell)", xr_chain_home_gen(KEY, got, sizeof got)); }
  /* a chain with only G3_HOME entries has no native entry */
  fresh_card();
  mk_home(&es[0], 1, 25); seed_file(P0, KEY, es, 1);
  CHECK(xr_chain_native_find(KEY, got, sizeof got, &len, path, &n) == -1 && xr_chain_home_gen(KEY, got, sizeof got) == 0 &&
        xr_chain_restore_pick(KEY, got, sizeof got, &len, path, &n, NULL) == XR_PICK_NONE, "(iv) no native entry must answer none");
  verdict("H3");
}

/* ---- H5 ----------------------------------------------------------------------------- */
static void test_h5(void) {
  uint8_t b0[GBSC_FILE_MAX], got[GBSC_FILE_MAX]; uint32_t l0, len = 0; GbscEntry e;
  fresh_card();
  l0 = build(b0, 1, 8);                              /* idx 0 = PENDING NATIVE_HOME ABROAD_G3 */
  CHECK(sf_write_verified(P0, b0, l0) == SF_OK, "seed primary");
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 201, 3, false);
  CHECK(xr_chain_promote(KEY, 1, 0, g_buf, sizeof g_buf) == XRP_CLAIMED, "promote (K,1,0)");
  CHECK(slurp(P1, got, sizeof got) > 0, "read .01");
  len = (uint32_t)slurp(P1, got, sizeof got);
  CHECK(gbsc_get(got, len, 0, &e) && e.state == XR_STATE_CLAIMED && serial_at(got, len, 0) == 201, ".01 idx 0 not CLAIMED");
  CHECK(gbsc_get(got, len, 1, &e) && e.state == XR_STATE_PENDING, ".01 idx 1 changed");
  CHECK(same_bytes(P0, b0, (long)l0), "promote of chunk 1 changed the primary");
  /* an entry that is not what was pending is refused and nothing is written */
  CHECK(xr_chain_promote(KEY, 1, 0, g_buf, sizeof g_buf) == XRP_MISMATCH, "a CLAIMED entry promoted again");
  CHECK(xr_chain_promote(KEY, 1, 7, g_buf, sizeof g_buf) == XRP_MISMATCH, "an absent index promoted");
  CHECK(xr_chain_promote(KEY, 2, 0, g_buf, sizeof g_buf) == XRP_READ_FAIL, "an absent chunk promoted");
  CHECK(same_bytes(P0, b0, (long)l0), "a refused promote changed the primary");
  verdict("H5");
}

/* ---- H6 ----------------------------------------------------------------------------- */
/* the serials of `key`'s chain, files read by path in chunk order until the first absent one */
static int chain_serials(uint64_t key, uint32_t* out, int cap, bool* keys_ok, uint64_t want_key) {
  static uint8_t b[GBSC_FILE_MAX + 8];
  int total = 0;
  for (unsigned c = 0; c <= 3; c++) {
    char p[GBSC_PATH_MAX]; (void)xr_chunk_path(p, key, c);
    long n = slurp(p, b, sizeof b);
    if (n < 0) break;
    if (keys_ok && gbsc_file_key(b, (uint32_t)n) != want_key) *keys_ok = false;
    for (int i = 0; i < gbsc_count(b, (uint32_t)n) && total < cap; i++) out[total++] = serial_at(b, (uint32_t)n, i);
  }
  return total;
}
static bool chain_is_17(uint64_t key, bool* keys_ok) {
  uint32_t s[40];
  int n = chain_serials(key, s, 40, keys_ok, key);
  if (n != 17) return false;
  for (int i = 0; i < 17; i++) if (s[i] != (uint32_t)(i + 1)) return false;
  return true;
}
static void seed_h6(void) {
  fresh_card();
  write_file(P0, 1, 8, false);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 9, 8, false);
  write_file(P2, 17, 1, false);
}
static void test_h6(void) {
  bool keys_ok = true;
  seed_h6();
  CHECK(chain_is_17(KEY, NULL), "seed chain is not 17 entries");
  CHECK(xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "clean rekey refused");
  CHECK(chain_is_17(KEY2, &keys_ok) && keys_ok, "K2 chain: 17 entries in order, every header carrying K2");
  CHECK(!exists(P0) && !exists(P1) && !exists(P2), "K1 files left behind");
  CHECK(!xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "rekey of an absent chain reported success");
  int sweeps = 0, completed = 0;
  for (int mode = 0; mode < 2; mode++)
    for (long k = 0; k < 160; k++) {
      seed_h6();
      if (mode == 0) rd_fail_at = k; else rd_lie_after = k;
      bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
      disarm(); cold_boot(); boot_heal();
      CHECK(chain_is_17(KEY, NULL) || chain_is_17(KEY2, NULL), "mode %d k=%ld: neither chain is whole (ok=%d)", mode, k, ok);
      if (ok) { CHECK(chain_is_17(KEY2, NULL), "mode %d k=%ld: reported success, K2 not whole", mode, k); completed++; }
      sweeps++;
    }
  printf("  H6: %d fail points swept, %d ran to the end\n", sweeps, completed);
  CHECK(completed > 0 && completed < sweeps, "the sweep must cover both failing and finishing runs");
  verdict("H6");
}

/* ---- H7 / H8: a transient READ fault (rd_fail_read_at) loses nothing (B547 L1 fix round) ----------------------------- */

/* every serial of `key` reachable through the product reader over the whole chain */
static bool prod_reach(uint64_t key, uint32_t serial) {
  uint8_t c[8]; cell8_of(c, serial);
  uint8_t b[GBSC_FILE_MAX]; uint32_t l = 0; char p[GBSC_PATH_MAX]; unsigned n = 0;
  return xr_chain_find_cell(key, c, XR_CHAIN_ALL, b, sizeof b, &l, p, &n) >= 0;
}
static void seed19(void) {          /* primary 1..8, .01 9..16, .02 17..19 */
  fresh_card();
  write_file(P0, 1, 8, false);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 9, 8, false);
  write_file(P2, 17, 3, false);
}
static int lost_in(uint64_t k1, uint64_t k2) {
  int lost = 0;
  for (uint32_t s = 1; s <= 19; s++) if (!prod_reach(k1, s) && (!k2 || !prod_reach(k2, s))) lost++;
  return lost;
}

static void test_h7(void) {            /* append, cache poison, and the writers' own replace path */
  int ran = 0;
  for (long k = 0; k < 120; k++) {     /* R1: one read fault anywhere in xr_chain_append */
    seed19(); cold_boot();
    rd_fail_read_at = k;
    uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; GbscEntry e; mk_entry(&e, 500);
    int idx = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    int lost = lost_in(KEY, 0);
    CHECK(lost == 0, "H7 append k=%ld: %d of 19 entries lost (idx %d, %s)", k, lost, idx, path);
    if (idx >= 0) CHECK(prod_reach(KEY, 500), "H7 append k=%ld: reported success, the new entry is not on the card", k);
    ran++;
  }
  for (long k = 0; k < 12; k++) {      /* R2: a failed first f_stat of more/ must not poison the cache */
    seed19(); cold_boot();
    rd_fail_read_at = k;
    (void)xr_more_present();
    rd_fail_read_at = -1;
    uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; GbscEntry e; mk_entry(&e, 600);
    (void)xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
    cold_boot();
    int lost = lost_in(KEY, 0);
    CHECK(lost == 0, "H7 cache-poison k=%ld: %d of 19 entries lost", k, lost);
    ran++;
  }
  for (long k = 0; k < 120; k++) {     /* R4: the writers' path, last_n from xr_chain_last, cross-file replace */
    seed19(); cold_boot();
    rd_fail_read_at = k;
    uint8_t cell[8]; cell8_of(cell, 4);
    unsigned last = xr_chain_last(KEY);
    uint32_t len = 0; char lp[GBSC_PATH_MAX], path[GBSC_PATH_MAX]; unsigned n = 0; int old_n = -1;
    uint8_t b[GBSC_FILE_MAX]; uint32_t bl = 0; char fp[GBSC_PATH_MAX]; unsigned fn = 0;
    if (last > 0 && xr_chain_find_cell(KEY, cell, last, b, sizeof b, &bl, fp, &fn) >= 0) old_n = (int)fn;
    (void)xr_chunk_path(lp, KEY, last);
    if (sf_read_full(lp, g_buf, sizeof g_buf, &len) == SF_OK && gbsc_count(g_buf, len) >= 0) {
      GbscEntry e; mk_entry(&e, 4); e.state = XR_STATE_NONE;
      (void)xr_chain_replace(KEY, last, cell, old_n, -1, &e, false, g_buf, sizeof g_buf, &len, path, &n);
    }
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    int lost = lost_in(KEY, 0);
    CHECK(lost == 0, "H7 replace k=%ld (last %u old_n %d): %d lost", k, last, old_n, lost);
    ran++;
  }
  printf("  H7: %d read-fault points swept\n", ran);
  verdict("H7");
}

static void test_h8(void) {            /* re-key under a read fault */
  int ran = 0, okc = 0;
  for (long k = 0; k < 200; k++) {
    seed19(); cold_boot();
    rd_fail_read_at = k;
    bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    int lost = lost_in(KEY, KEY2);
    CHECK(lost == 0, "H8 rekey k=%ld: ok=%d, %d of 19 unreachable from K1 and K2", k, ok, lost);
    if (ok) { CHECK(lost_in(KEY2, 0) == 0 && !exists(P0), "H8 rekey k=%ld: reported success but K2 not whole / K1 stays", k); okc++; }
    ran++;
  }
  CHECK(okc > 0 && okc < ran, "H8: the sweep must cover refusing and finishing runs (%d of %d ok)", okc, ran);
  printf("  H8: %d read-fault points swept, %d finished\n", ran, okc);
  verdict("H8");
}

/* ---- H9: the forgotten entry is removed by the index the caller chose, not by the first entry with the same cell ------ */
static void test_h9(void) {
  fresh_card();
  GbscEntry es[8];
  for (int i = 0; i < 8; i++) { mk_entry(&es[i], 50 + (uint32_t)i); es[i].kind = XR_KIND_G3_HOME; es[i].state = XR_STATE_NONE; es[i].species_written = 10; }
  mk_entry(&es[2], 777); es[2].kind = XR_KIND_G3_HOME; es[2].state = XR_STATE_NONE;    es[2].species_written = 10;   /* older, live */
  mk_entry(&es[5], 777); es[5].kind = XR_KIND_G3_HOME; es[5].state = XR_STATE_PENDING; es[5].species_written = 25;   /* the chosen one */
  seed_file(P0, KEY, es, 8);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 900, 1, false);
  uint8_t cell[8]; memcpy(cell, es[5].original80, 8);
  uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0;
  CHECK(sf_read_full(P1, g_buf, sizeof g_buf, &len) == SF_OK, "read .01");
  GbscEntry ne; mk_entry(&ne, 777); ne.kind = XR_KIND_G3_HOME; ne.state = XR_STATE_PENDING; ne.species_written = 25;
  int idx = xr_chain_replace(KEY, 1, cell, 0, 5, &ne, true, g_buf, sizeof g_buf, &len, path, &n);
  CHECK(idx >= 0, "replace failed (%d)", idx);
  static uint8_t b[GBSC_FILE_MAX + 8]; long bl = slurp(P0, b, sizeof b);
  int live10 = 0, pend25 = 0;
  for (int i = 0; i < gbsc_count(b, (uint32_t)bl); i++) {
    GbscEntry e; (void)gbsc_get(b, (uint32_t)bl, i, &e);
    if (serial_at(b, (uint32_t)bl, i) == 777 && e.species_written == 10) live10++;
    if (serial_at(b, (uint32_t)bl, i) == 777 && e.species_written == 25) pend25++;
  }
  CHECK(live10 == 1 && pend25 == 0, "H9: primary keeps LIVE-10 x%d (want 1), PENDING-25 x%d (want 0)", live10, pend25);
  CHECK(gbsc_count(b, (uint32_t)bl) == 7, "H9: primary has %d entries, want 7", gbsc_count(b, (uint32_t)bl));
  verdict("H9");
}

/* ---- H10: the class "a read fault is taken as a missing file, then something is deleted or misplaced" (B547 L1 fix round 2) ----
 * Probes R6-R14 of the Opus re-check (docs/B547-lanes/l1-recheck-rc_test.c), each a sweep of ONE read fault over the
 * writer, asserting no entry unreachable, no hole in the chain, no truncated re-key target. */
static int lost_serials(uint64_t k1, uint64_t k2, const uint32_t* s, int n) {
  int lost = 0;
  for (int i = 0; i < n; i++) if (!prod_reach(k1, s[i]) && (!k2 || !prod_reach(k2, s[i]))) lost++;
  return lost;
}
static const uint32_t S_TAIL[] = { 1, 2, 3, 4, 5, 6, 7, 8, 17, 18, 19 };

static void h10_emptied_files(void) {   /* R6 (replace empties a middle chunk), R7 (promote), R8 (store empties the primary) */
  static const uint32_t S8[] = { 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19 };
  for (long k = 0; k < 80; k++) {
    fresh_card(); write_file(P0, 1, 8, false); (void)f_mkdir(MD); write_file(P1, 9, 1, false); write_file(P2, 17, 3, false);
    cold_boot(); rd_fail_read_at = k;
    uint8_t cell[8]; cell8_of(cell, 9);
    uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; int idx = -9;
    if (sf_read_full(P2, g_buf, sizeof g_buf, &len) == SF_OK) {
      GbscEntry e; mk_entry(&e, 9); e.state = XR_STATE_NONE;
      idx = xr_chain_replace(KEY, 2, cell, 1, 0, &e, false, g_buf, sizeof g_buf, &len, path, &n);
    }
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(lost_serials(KEY, 0, S_TAIL, 11) == 0 && (idx < 0 || prod_reach(KEY, 9)), "H10 R6 k=%ld: replace idx %d lost entries (P1 %d P2 %d)", k, idx, exists(P1), exists(P2));
  }
  for (long k = 0; k < 80; k++) {
    fresh_card(); write_file(P0, 1, 8, false); (void)f_mkdir(MD);
    { uint8_t b[GBSC_FILE_MAX]; uint32_t l = (uint32_t)gbsc_init(b, KEY); GbscEntry e; mk_entry(&e, 9); e.kind = XR_KIND_G3_HOME; e.state = XR_STATE_PENDING;
      CHECK(gbsc_add(b, &l, GBSC_FILE_MAX, &e) == 0, "seed R7"); CHECK(sf_write_verified(P1, b, l) == SF_OK, "seed R7 write"); }
    write_file(P2, 17, 3, false);
    cold_boot(); rd_fail_read_at = k;
    XrPromote pr = xr_chain_promote(KEY, 1, 0, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(lost_serials(KEY, 0, S_TAIL, 11) == 0, "H10 R7 k=%ld: promote %d lost entries (P1 %d P2 %d)", k, (int)pr, exists(P1), exists(P2));
  }
  for (long k = 0; k < 80; k++) {
    fresh_card(); write_file(P0, 1, 1, false); (void)f_mkdir(MD); write_file(P1, 9, 8, false); write_file(P2, 17, 3, false);
    cold_boot(); rd_fail_read_at = k;
    uint32_t len = 0; SfStatus st = SF_ERR_OPEN;
    if (sf_read_full(P0, g_buf, sizeof g_buf, &len) == SF_OK && gbsc_remove(g_buf, &len, 0) == 0) st = xr_ledger_store(P0, g_buf, len);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(lost_serials(KEY, 0, S8, 11) == 0, "H10 R8 k=%ld: store %d emptied the primary and lost the later chunks (P0 %d)", k, (int)st, exists(P0));
  }
}

static void h10_placement(void) {       /* R9 under-count onto a non-full .01; R12 two faults; R13 cache after a fault; G2 */
  static const uint32_t S9[] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,17,18,19 };
  for (long k = 0; k < 120; k++) {
    fresh_card(); write_file(P0, 1, 8, false); (void)f_mkdir(MD); write_file(P1, 9, 7, false); write_file(P2, 17, 3, false);
    cold_boot(); rd_fail_read_at = k;
    uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 99; GbscEntry e; mk_entry(&e, 500);
    int idx = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(lost_serials(KEY, 0, S9, 18) == 0, "H10 R9 k=%ld: entries lost", k);
    CHECK(idx < 0 || n == 2, "H10 R9 k=%ld: the new entry landed in chunk %u, the true last is 2", k, n);
  }
  for (long k1 = 0; k1 < 40; k1++) {    /* R12 / G1: one fault under-counts xr_chain_last, a second lands inside xr_chain_replace */
    seed19(); cold_boot();
    rd_fail_read_at = k1; unsigned last = xr_chain_last(KEY); rd_fail_read_at = -1;
    if (last == 2) continue;
    for (long k2 = 0; k2 < 40; k2++) {
      seed19(); cold_boot();
      rd_fail_read_at = k1; last = xr_chain_last(KEY); rd_fail_read_at = -1;
      uint32_t len = 0; char lp[GBSC_PATH_MAX], path[GBSC_PATH_MAX]; unsigned n = 0;
      (void)xr_chunk_path(lp, KEY, last);
      if (sf_read_full(lp, g_buf, sizeof g_buf, &len) != SF_OK) continue;
      rd_fail_read_at = k2;
      GbscEntry e; mk_entry(&e, 500);
      (void)xr_chain_replace(KEY, last, NULL, -1, -1, &e, false, g_buf, sizeof g_buf, &len, path, &n);
      rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
      CHECK(lost_in(KEY, 0) == 0, "H10 R12 k1=%ld k2=%ld: entries lost", k1, k2);
    }
  }
  for (long k = 0; k < 12; k++) {       /* R13 / G2: a faulted first probe of more/ leaves the chain visible and writable */
    seed19(); cold_boot();
    rd_fail_read_at = k; (void)xr_more_present(); rd_fail_read_at = -1;
    unsigned last = xr_chain_last(KEY);
    uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; GbscEntry e; mk_entry(&e, 600);
    int idx = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
    CHECK(last == 2 && idx >= 0, "H10 R13 k=%ld: after the faulted probe last %u, append %d (want 2, >= 0)", k, last, idx);
  }
}

static void h10_last_file_and_guard(void) {   /* R11 (N3) and the old_idx guard (M4b) and the torn .tmp (M1c) */
  GbscEntry es[8], l[2], ne;
  static uint8_t b[GBSC_FILE_MAX + 8];
  for (int i = 0; i < 8; i++) { mk_entry(&es[i], 50 + (uint32_t)i); es[i].kind = XR_KIND_G3_HOME; es[i].state = XR_STATE_NONE; es[i].species_written = 10; }
  mk_entry(&es[5], 777); es[5].kind = XR_KIND_G3_HOME; es[5].state = XR_STATE_PENDING; es[5].species_written = 25;   /* chosen, in the primary */
  fresh_card(); seed_file(P0, KEY, es, 8); CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  mk_entry(&l[0], 900); l[0].kind = XR_KIND_G3_HOME; l[0].state = XR_STATE_NONE;
  mk_entry(&l[1], 777); l[1].kind = XR_KIND_G3_HOME; l[1].state = XR_STATE_NONE; l[1].species_written = 10;   /* live, same head, in the LAST file */
  seed_file(P1, KEY, l, 2);
  uint8_t cell[8]; memcpy(cell, es[5].original80, 8);
  uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0;
  CHECK(sf_read_full(P1, g_buf, sizeof g_buf, &len) == SF_OK, "read .01");
  mk_entry(&ne, 777); ne.kind = XR_KIND_G3_HOME; ne.state = XR_STATE_PENDING; ne.species_written = 25;
  int idx = xr_chain_replace(KEY, 1, cell, 0, 5, &ne, true, g_buf, sizeof g_buf, &len, path, &n);
  CHECK(idx >= 0, "H10 R11: replace %d", idx);
  long bl = slurp(P1, b, sizeof b); int live10 = 0;
  for (int i = 0; i < gbsc_count(b, (uint32_t)bl); i++) { GbscEntry e; (void)gbsc_get(b, (uint32_t)bl, i, &e);
    if (serial_at(b, (uint32_t)bl, i) == 777 && e.species_written == 10) live10++; }
  CHECK(live10 == 1, "H10 R11: the last file keeps its live same-head entry x%d (want 1)", live10);
  CHECK(count_of(P0) == 7, "H10 R11: primary has %d entries, want 7", count_of(P0));

  /* M4b: a hint that points at a DIFFERENT cell is ignored, the key search removes the right one */
  fresh_card(); write_file(P0, 1, 8, false); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 1, false);
  cell8_of(cell, 4);
  CHECK(sf_read_full(P1, g_buf, sizeof g_buf, &len) == SF_OK, "read .01");
  { GbscEntry e; mk_entry(&e, 4); e.state = XR_STATE_NONE;
    idx = xr_chain_replace(KEY, 1, cell, 0, 1, &e, false, g_buf, sizeof g_buf, &len, path, &n); }   /* hint 1 = serial 2's entry */
  CHECK(idx >= 0 && has_serial_in(P0, 2) && !has_serial_in(P0, 4) && count_of(P0) == 7, "H10 M4b: wrong hint removed the wrong entry (idx %d, P0 %d)", idx, count_of(P0));

  /* M1c: a torn-header draft of the NEXT chunk blocks creating it (the chain does not count the draft, the writer must) */
  fresh_card(); write_file(P0, 1, 8, false); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 8, false);
  put(P2 ".tmp", "torn", 4);
  { GbscEntry e; mk_entry(&e, 500); unsigned nn = 0;
    idx = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &nn);
    CHECK(idx < 0 && !exists(P2), "H10 M1c: append %d created %s over a leftover .tmp", idx, path); }
}

static void h10_rekey_rollback(void) {   /* R14 / G3: a refusing re-key never leaves a truncated K2 chain (N2, M2b) */
  char k2p[GBSC_PATH_MAX];
  int refused = 0;
  for (long k = 0; k < 200; k++) {
    seed19(); cold_boot(); rd_fail_read_at = k;
    bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    if (ok) continue;
    refused++;
    (void)xr_chunk_path(k2p, KEY2, 0);
    int k2n = 0; for (uint32_t s = 1; s <= 19; s++) k2n += prod_reach(KEY2, s);
    CHECK(!exists(k2p) || k2n == 19, "H10 R14 k=%ld: refused re-key left K2 with %d of 19", k, k2n);
    CHECK(lost_in(KEY, KEY2) == 0, "H10 R14 k=%ld: entries unreachable", k);
  }
  CHECK(refused > 0, "H10 R14: no refusing run");
  for (long k = 0; k < 200; k++) {      /* R10: a refusal whose rollback itself meets a WRITE fault still loses nothing */
    seed19(); cold_boot(); rd_fail_read_at = k;
    bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot();
    (void)xr_chunk_path(k2p, KEY2, 0);
    if (ok || exists(k2p)) continue;
    for (long w = 0; w < 40; w++) {
      seed19(); cold_boot(); rd_fail_read_at = k; rd_fail_at = w;
      (void)xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
      rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
      CHECK(lost_in(KEY, KEY2) == 0, "H10 R10 k=%ld w=%ld: entries unreachable", k, w);
    }
  }
}

/* ---- B549-H: xr_walk_more_files -- the footer shows only when an admissible file is really left unread ---------------- */
static void mk_names(int n) {   /* n one-byte .pds files in xfer/ (the helper looks at names only) */
  char p[GBSC_PATH_MAX];
  for (int i = 0; i < n; i++) { snprintf(p, sizeof p, XD "/%016llX.pds", (unsigned long long)(0x1000 + i)); put(p, "x", 1); }
}
static bool walk64_budget(bool legacy_ok, int budget) {   /* read 64 admitted names the way xfer_reconcile_walk does, then ask */
  DIR d; FILINFO fi; int got = 0;
  CHECK(f_opendir(&d, XD) == FR_OK, "opendir xfer");
  while (got < 64 && f_readdir(&d, &fi) == FR_OK && fi.fname[0])
    if (!(fi.fattrib & AM_DIR) && strlen(fi.fname) == 20 && strcmp(fi.fname + 16, ".pds") == 0) got++;
  bool r = xr_walk_more_files(&d, &fi, 0, legacy_ok, budget);
  f_closedir(&d);
  return r;
}
static bool walk64_then_more(bool legacy_ok) { return walk64_budget(legacy_ok, 256); }
static void test_b549(void) {
  fresh_card(); mk_names(64);
  CHECK(!walk64_then_more(true), "B549 (i): exactly 64 files in xfer/ must NOT report more");
  fresh_card(); mk_names(65);
  CHECK(walk64_then_more(true), "B549 (ii): 65 files in xfer/ must report more");
  fresh_card(); mk_names(64); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 1, true);
  CHECK(walk64_then_more(true), "B549 (iii): 64 in xfer/ + a chunk in more/ must report more");
  fresh_card(); mk_names(64);   /* (iv): a draft, a junk name in more/, and a legacy twin of a listed name: none counts */
  put(XD "/00000000000000AA.pds.tmp", "x", 1);
  CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); put(MD "/readme.txt", "x", 1); put(MD "/" KHEX ".00.pds", "x", 1);
  CHECK(f_mkdir("/PokeDNA/sidecar") == FR_OK, "mkdir sidecar");
  put("/PokeDNA/sidecar/0000000000001000.pds", "x", 1);
  CHECK(!walk64_then_more(true), "B549 (iv): draft + junk + a twin of a listed name must NOT report more");
  fresh_card(); mk_names(64); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); CHECK(f_mkdir(MD "/" KHEX ".05.pds") == FR_OK, "mkdir folder");
  CHECK(!walk64_then_more(true), "B549 (v): a FOLDER named like a chunk must NOT report more");
  fresh_card(); mk_names(64); CHECK(f_mkdir("/PokeDNA/sidecar") == FR_OK, "mkdir sidecar");
  put("/PokeDNA/sidecar/0000000000002000.pds", "x", 1);
  CHECK(!walk64_then_more(false), "B549 (vi): a migrated card (legacy_ok=false) does not scan /sidecar");
  CHECK(walk64_then_more(true), "B549 (vi): the same card with legacy_ok=true reports more");
  fresh_card(); mk_names(64); put(XD "/readme.txt", "x", 1);
  CHECK(walk64_budget(true, 1), "B549 (vii): a budget spent on junk before an answer reports more (true)");
  verdict("B549-H");
}

/* ---- PRIM-H: a RE-KEY of a chunk row targets the chain primary --------------------------------------------------------- */
static void test_prim(void) {
  char out[GBSC_PATH_MAX];
  fresh_card(); CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P0, 1, 8, false); write_file(P1, 9, 1, false);
  CHECK(xr_chain_primary_of(out, MD "/" KHEX ".03.pds") && strcmp(out, P0) == 0, "PRIM-H: more/<K>.03.pds -> primary (got %s)", out);
  strcpy(out, MD "/" KHEX ".01.pds");   /* in place, as the RE-KEY loop calls it */
  CHECK(xr_chain_primary_of(out, out) && strcmp(out, P0) == 0, "PRIM-H: in-place chunk path -> primary (got %s)", out);
  CHECK(xr_chain_primary_of(out, P0) && strcmp(out, P0) == 0, "PRIM-H: a primary path is copied unchanged");
  CHECK(!xr_chain_primary_of(out, MD "/0DEC0DED12345678.01.pds"), "PRIM-H: chunk without a primary -> false");
  verdict("PRIM-H");
}

/* ---- F1 / F2 (L2 fix round): a re-key never touches a target it did not read whole; a chunk without a primary is made visible ---- */
static bool file_is(const char* p, const uint8_t* b, long n) { return n >= 0 && same_bytes(p, b, n); }
static void test_f1(void) {
  char k2p0[GBSC_PATH_MAX], k2p1[GBSC_PATH_MAX];
  CHECK(xr_chunk_path(k2p0, KEY2, 0) && xr_chunk_path(k2p1, KEY2, 1), "k2 paths");
  uint8_t a[GBSC_FILE_MAX], b[GBSC_FILE_MAX]; long la, lb;
  /* (a) the target has .01 but no primary: refused, the target's bytes unchanged, the source chain whole */
  seed19(); write_file(k2p1, 101, 8, false);
  la = slurp(k2p1, a, sizeof a);
  CHECK(!xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "F1a: a re-key onto a target with only .01 reported success");
  CHECK(file_is(k2p1, a, la), "F1a: the target's .01 was changed or removed");
  CHECK(!exists(k2p0), "F1a: a primary appeared under the target");
  CHECK(lost_in(KEY, 0) == 0, "F1a: the source chain lost entries");
  /* (b) the target is whole; one read fault at every index: nothing lost, never "success" */
  int swept = 0;
  for (long k = 0; k < 400; k++) {
    seed19(); write_file(k2p0, 201, 8, false); write_file(k2p1, 101, 8, false);
    la = slurp(k2p0, a, sizeof a); lb = slurp(k2p1, b, sizeof b); cold_boot();
    rd_fail_read_at = k;
    bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(!ok, "F1b k=%ld: a re-key onto a whole target reported success", k);
    CHECK(file_is(k2p0, a, la) && file_is(k2p1, b, lb), "F1b k=%ld: the target's entries changed", k);
    CHECK(lost_in(KEY, 0) == 0, "F1b k=%ld: the source lost entries", k);
    swept++;
  }
  printf("  F1: %d read-fault points swept\n", swept);
  verdict("F1");
}

static void seed_orphan(void) {   /* an older build left it: the primary deleted (count hit 0), .01 kept with 9..11 */
  fresh_card(); CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P1, 9, 3, false);
}
static void test_f2(void) {
  uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; GbscEntry e;
  seed_orphan();
  CHECK(!exists(P0), "F2: seed has a primary");
  CHECK(xr_chain_primary_ensure(KEY), "F2: ensure refused");
  CHECK(exists(P0) && count_of(P0) == 0, "F2: ensure did not write an empty primary");
  CHECK(xr_chain_primary_ensure(KEY), "F2: ensure on a present primary must be true");
  /* the writer path: append to the orphan chain, then every entry is found, and RE-KEY moves the whole chain */
  seed_orphan(); mk_entry(&e, 500); cold_boot();
  int idx = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
  CHECK(idx >= 0, "F2: append onto the orphan chain failed (%d)", idx);
  CHECK(exists(P0), "F2: the append left no primary");
  for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY, sv), "F2: old entry %u not found after the append", (unsigned)sv);
  CHECK(prod_reach(KEY, 500), "F2: the appended entry is not found");
  CHECK(xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "F2: RE-KEY of the repaired chain refused");
  for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY2, sv), "F2: entry %u missing under the new key", (unsigned)sv);
  CHECK(prod_reach(KEY2, 500) && !exists(P0) && !exists(P1), "F2: the chain did not move whole");
  /* the RE-KEY row's own repair (what the Transfers loop calls): ensure, then the chain moves */
  seed_orphan();
  CHECK(xr_chain_primary_ensure(KEY) && xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "F2: ensure + rekey from a chunk row");
  for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY2, sv), "F2: row path: entry %u missing under K2", (unsigned)sv);
  /* (c) power cut / write fault / lying card at every write of the changed paths: 0 lost, the retry works */
  int swept = 0, done = 0;
  for (int mode = 0; mode < 2; mode++)
    for (long k = 0; k < 60; k++) {
      seed_orphan(); mk_entry(&e, 500);
      if (mode == 0) rd_fail_at = k; else rd_lie_after = k;
      int r = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
      disarm(); cold_boot(); boot_heal();
      for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY, sv) || has_serial_in(P1, sv), "F2 cut mode %d k=%ld: entry %u lost", mode, k, (unsigned)sv);
      if (r >= 0) { CHECK(prod_reach(KEY, 500), "F2 cut mode %d k=%ld: success, entry 500 not found", mode, k); done++; }
      else {   /* retry with a healthy card must work */
        cold_boot();
        r = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n);
        CHECK(r >= 0 && prod_reach(KEY, 500), "F2 cut mode %d k=%ld: the retry failed", mode, k);
        for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY, sv), "F2 cut mode %d k=%ld: entry %u not found after retry", mode, k, (unsigned)sv);
      }
      swept++;
    }
  /* RE-KEY of an orphan under the same cuts: either chain whole */
  for (int mode = 0; mode < 2; mode++)
    for (long k = 0; k < 80; k++) {
      seed_orphan();
      if (mode == 0) rd_fail_at = k; else rd_lie_after = k;
      bool ok = xr_chain_primary_ensure(KEY) && xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
      disarm(); cold_boot(); boot_heal();
      for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY, sv) || prod_reach(KEY2, sv) || has_serial_in(P1, sv) || has_serial_in(MD "/" "0DEC0DED12345678.01.pds", sv), "F2 rekey cut mode %d k=%ld: entry %u lost (ok=%d)", mode, k, (unsigned)sv, ok);
      swept++;
    }
  printf("  F2: %d cut points swept, %d appends ran to the end\n", swept, done);
  CHECK(done > 0, "F2: the sweep must include finishing runs");
  verdict("F2");
}

/* ---- D1-D3 (L2d, the re-check's patch): a re-key writes only where every file is SURELY absent, to xfer/, never where a faulted
 * lookup points; a primary is never hidden behind an empty one; a chunk row past a gap is not "re-keyed" ---- */
#define K2HEX "0DEC0DED12345678"
#define SD    "/PokeDNA/sidecar"
#define K2L   SD "/" K2HEX ".pds"            /* the target key's LEGACY (sidecar) file */
#define KL    SD "/" KHEX ".pds"             /* the source key's legacy file */
static void mark_migrated(void) { put(XD "/MIGRATED", "1", 1); }
static void mk_sidecar(void) { CHECK(f_mkdir(SD) == FR_OK, "mkdir sidecar"); }
/* a 3-file source onto a target that holds `tpaths`: one read fault at every index below maxk, never success, nothing changed */
static void fault_swept_refused(const char* name, const char* const* tpaths, int nt, long maxk) {
  static uint8_t keep[2][GBSC_FILE_MAX]; long kl[2] = {0}; int swept = 0;
  for (long k = 0; k < maxk; k++) {
    seed19(); mk_sidecar();
    for (int i = 0; i < nt && i < 2; i++) { write_file(tpaths[i], 201 + (uint32_t)i * 8, 8, false); kl[i] = slurp(tpaths[i], keep[i], sizeof keep[i]); }
    cold_boot();
    rd_fail_read_at = k;
    bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(!ok, "%s k=%ld: a re-key onto a live target reported success", name, k);
    for (int i = 0; i < nt && i < 2; i++) CHECK(file_is(tpaths[i], keep[i], kl[i]), "%s k=%ld: target file %d changed", name, k, i);
    CHECK(lost_in(KEY, 0) == 0, "%s k=%ld: the source lost entries", name, k);
    swept++;
  }
  printf("  %s: %d read-fault points swept\n", name, swept);
}
static void test_d1(void) {
  char k2[4][GBSC_PATH_MAX]; const char* one[1];
  for (unsigned i = 0; i < 4; i++) CHECK(xr_chunk_path(k2[i], KEY2, i), "k2 path %u", i);
  uint8_t a[GBSC_FILE_MAX]; long la;
  /* D1a: a target with ONLY .02 (a deleted middle chunk), a 3-file source: refused, bytes unchanged, the source whole */
  seed19(); write_file(k2[2], 101, 8, false); la = slurp(k2[2], a, sizeof a);
  CHECK(!xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "D1a: a re-key onto a target with only .02 reported success");
  CHECK(file_is(k2[2], a, la), "D1a: the target's .02 was changed");
  CHECK(!exists(k2[0]) && !exists(k2[1]), "D1a: a file appeared under the target");
  CHECK(lost_in(KEY, 0) == 0, "D1a: the source lost entries");
  /* D1a2: only .03 (one past the last file the re-key would write): the loop bound of rekey_target_free */
  seed19(); write_file(k2[3], 101, 8, false); la = slurp(k2[3], a, sizeof a);
  CHECK(!xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "D1a2: a re-key onto a target with only .03 reported success");
  CHECK(file_is(k2[3], a, la) && lost_in(KEY, 0) == 0, "D1a2: a file changed");
  /* a VALID draft of the target's primary and nothing else: refused, the draft kept (the chunk_absent_sure probe) */
  seed19(); { char tmp[GBSC_PATH_MAX + 8]; snprintf(tmp, sizeof tmp, "%s.tmp", k2[0]); write_file(tmp, 101, 4, true);
    la = slurp(tmp, a, sizeof a);
    CHECK(!xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf), "D1t: a re-key onto a target with a valid primary draft reported success");
    CHECK(file_is(tmp, a, la) && !exists(k2[0]) && lost_in(KEY, 0) == 0, "D1t: the draft changed / a primary appeared"); }
  /* a primary-only target, one read fault at every index (a faulted stat must never read as "absent") */
  one[0] = k2[0];
  fault_swept_refused("D1p", one, 1, 300);
  /* D1b: MIGRATED card, a FROZEN /sidecar twin of the target key, one read fault at every index: whole under K2 or refused */
  int ran = 0, fin = 0;
  for (long k = 0; k < 400; k++) {
    seed19(); mk_sidecar(); mark_migrated(); write_file(K2L, 301, 5, false);
    static uint8_t twin[GBSC_FILE_MAX]; long tl = slurp(K2L, twin, sizeof twin); cold_boot();
    rd_fail_read_at = k;
    bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
    rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
    CHECK(file_is(K2L, twin, tl), "D1b k=%ld: the frozen twin was overwritten (ok=%d)", k, ok);
    CHECK(lost_in(KEY, KEY2) == 0, "D1b k=%ld: %d of 19 unreachable from K1 and K2 (ok=%d)", k, lost_in(KEY, KEY2), ok);
    if (ok) { CHECK(lost_in(KEY2, 0) == 0 && !exists(P0), "D1b k=%ld: success, but K2 is not whole under xfer/ (%d unreachable)", k, lost_in(KEY2, 0)); fin++; }
    ran++;
  }
  CHECK(fin > 0 && fin < ran, "D1b: the sweep must cover refusing and finishing runs (%d of %d)", fin, ran);
  printf("  D1b: %d read-fault points swept, %d finished\n", ran, fin);
  /* D1d: a write fault inside the copy (rollback) combined with a read fault anywhere: the frozen twin of the target is never
   * unlinked or overwritten (the rollback names its files through xfer/, not through the faultable resolver). A 2-entry source. */
  int rb = 0, rbfail = 0;
  for (long j = 0; j < 14; j++)
    for (long k = 0; k < 70; k++) {
      fresh_card(); mk_sidecar(); mark_migrated(); write_file(P0, 1, 2, false); write_file(K2L, 301, 3, false);
      static uint8_t twin[GBSC_FILE_MAX]; long tl = slurp(K2L, twin, sizeof twin); cold_boot();
      rd_fail_at = j; rd_fail_read_at = k;
      bool ok = xr_chain_rekey(KEY, KEY2, g_buf, sizeof g_buf);
      rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
      CHECK(file_is(K2L, twin, tl), "D1d j=%ld k=%ld: the frozen twin changed or was unlinked (ok=%d)", j, k, ok);
      CHECK(prod_reach(KEY, 1) || prod_reach(KEY2, 1), "D1d j=%ld k=%ld: entry 1 reachable from neither key (ok=%d)", j, k, ok);
      CHECK(prod_reach(KEY, 2) || prod_reach(KEY2, 2), "D1d j=%ld k=%ld: entry 2 reachable from neither key (ok=%d)", j, k, ok);
      rb++; if (!ok) rbfail++;
    }
  CHECK(rbfail > 0 && rbfail < rb, "D1d: the grid must cover refusing and finishing runs (%d of %d refused)", rbfail, rb);
  printf("  D1d: %d (write fault x read fault) points, %d refused\n", rb, rbfail);
  /* D1c: UNMIGRATED card, a live legacy file of the target key: refused at every index, the legacy bytes unchanged */
  one[0] = K2L;
  fault_swept_refused("D1c", one, 1, 300);
  verdict("D1");
}

static void test_d2(void) {
  uint32_t len = 0; char path[GBSC_PATH_MAX]; unsigned n = 0; GbscEntry e; int swept = 0, wrote = 0;
  /* (A) unmigrated, the primary is LIVE in /sidecar (1..8), .01 holds 9..11: one read fault at every index in an append and in
   * a bare ensure; the real entries stay findable, an empty xfer primary never covers them */
  /* no fault: (A) a live legacy primary is "present" (ensure true, nothing written to xfer/), (B) an orphan .01 gets its empty primary */
  fresh_card(); mk_sidecar(); write_file(KL, 1, 8, false); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 3, false); cold_boot();
  CHECK(xr_chain_primary_ensure(KEY) && !exists(P0), "D2A: ensure on a live legacy primary must be true and write nothing");
  fresh_card(); mk_sidecar(); mark_migrated(); write_file(KL, 1, 8, false); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 3, false); cold_boot();
  CHECK(xr_chain_primary_ensure(KEY) && exists(P0) && count_of(P0) == 0 && prod_reach(KEY, 9), "D2B: ensure on a migrated card must write the empty primary");
  for (int what = 0; what < 2; what++)
    for (long k = 0; k < 300; k++) {
      fresh_card(); mk_sidecar(); write_file(KL, 1, 8, false); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 3, false);
      mk_entry(&e, 500); cold_boot();
      rd_fail_read_at = k;
      int r = 0; bool eok = false;
      if (what == 0) r = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n); else eok = xr_chain_primary_ensure(KEY);
      rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
      for (uint32_t sv = 1; sv <= 11; sv++) CHECK(prod_reach(KEY, sv), "D2A what=%d k=%ld: entry %u hidden (r=%d ensure=%d, xfer primary %s)", what, k, (unsigned)sv, r, eok, exists(P0) ? "exists" : "absent");
      if (what == 0 && r >= 0) { CHECK(prod_reach(KEY, 500), "D2A k=%ld: success but the entry is not findable", k); wrote++; }
      swept++;
    }
  /* (B) migrated, a frozen /sidecar twin (inert), an orphan .01 (9..11) and no primary: a marker fault must not read as
   * "a primary is present"; success means the entries are findable */
  for (int what = 0; what < 2; what++)
    for (long k = 0; k < 300; k++) {
      fresh_card(); mk_sidecar(); mark_migrated(); write_file(KL, 1, 8, false); CHECK(f_mkdir(MD) == FR_OK, "mkdir more"); write_file(P1, 9, 3, false);
      mk_entry(&e, 500); cold_boot();
      rd_fail_read_at = k;
      int r = 0; bool eok = false;
      if (what == 0) r = xr_chain_append(KEY, &e, g_buf, sizeof g_buf, &len, path, &n); else eok = xr_chain_primary_ensure(KEY);
      rd_fail_read_at = -1; disarm(); cold_boot(); boot_heal();
      if (what == 0 && r >= 0) { for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY, sv), "D2B append k=%ld: success, entry %u not findable", k, (unsigned)sv);
        CHECK(prod_reach(KEY, 500), "D2B append k=%ld: success, the new entry is not findable", k); wrote++; }
      if (what == 1 && eok) for (uint32_t sv = 9; sv <= 11; sv++) CHECK(prod_reach(KEY, sv), "D2B ensure k=%ld: true, entry %u not findable (no primary written)", k, (unsigned)sv);
      swept++;
    }
  CHECK(wrote > 0, "D2: the sweeps must include finishing appends");
  printf("  D2: %d read-fault points swept, %d appends finished\n", swept, wrote);
  verdict("D2");
}

static void test_d3(void) {   /* the RE-KEY loop's predicate: a row in chunk cn is repairable only if chunks 1..cn all exist */
  fresh_card(); CHECK(f_mkdir(MD) == FR_OK, "mkdir more");
  write_file(P2, 17, 3, false);                       /* an orphan .02, no .01, no primary */
  CHECK(xr_chain_last(KEY) < 2, "D3: an orphan .02 alone must not count as reaching chunk 2 (last=%u)", xr_chain_last(KEY));
  write_file(P1, 9, 8, false);
  CHECK(xr_chain_last(KEY) >= 2, "D3: .01 + .02 reach chunk 2 (last=%u)", xr_chain_last(KEY));
  verdict("D3");
}

static void test_h10(void) {
  h10_emptied_files();
  h10_placement();
  h10_last_file_and_guard();
  h10_rekey_rollback();
  verdict("H10");
}

int main(void) {
  test_h1(); test_h1b(); test_h2(); test_h3(); test_h4a(); test_h4b(); test_h5(); test_h6(); test_h7(); test_h8(); test_h9(); test_h10(); test_b549(); test_prim(); test_f1(); test_f2(); test_d1(); test_d2(); test_d3(); test_plain();
  printf(g_fail ? "host_xfer_chain_test: %d FAILED\n" : "host_xfer_chain_test: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}

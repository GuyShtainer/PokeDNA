/* P450-S3 part B: sector-load accounting of the whole-game scanner and the list paints, over the
 * REAL lib/fatfs on a RAM disk (MAP-LISTS-DESIGN 2.6). The ROM is the user's own Emerald,
 * copied onto the RAM disk; the read callback is the f_lseek+f_read shape of rom_fatfs_read
 * (pdna_map.c:108-123). rd_reads counts SECTORS delivered by disk_read. A missing ROM SKIPs.
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_maplist_reads_test.c source/rom_script.c source/rom_map.c source/rom_trainer.c source/rom_maplist.c source/rom_gift.c source/obj_group.c source/obj_role.c \
 *      source/data_tables.c source/gen3_flags.c source/gen3_items.c source/fastseek.c source/savefile.c source/log.c lib/fatfs/ff.c lib/fatfs/ffunicode.c \
 *      tests/hostfat/ramdisk.c -o /tmp/hmlr && /tmp/hmlr <rom.gba>...
 */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fastseek.h"
#include "ff.h"
#include "ramdisk.h"
#include "rom_maplist.h"
#include "rom_trainer.h"

#define A4_CEIL 23200ul   /* measured 23,074 (Emerald, 4 KiB clusters, unarmed; was 22,298 before B509 L1: the daily-gate walk, +3.5%) */
#define AF_CEIL 23200ul   /* measured 23,097 (4 KiB, >64 fragments; was 22,318 before B509 L1) */
static int fails = 0, checks = 0;
#define CHK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static FATFS s_fs;
static FIL s_fil;
static bool s_open;
static uint8_t s_buf[20000] __attribute__((aligned(4)));
static BYTE s_work[FF_MAX_SS * 2];

/* The same shape as rom_fatfs_read: seek only when not already there, then read. */
static bool fat_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FIL* f = (FIL*)ctx; UINT br = 0;
  if (!s_open) return false;
  if (off != f->fptr && f_lseek(f, off) != FR_OK) return false;
  if (f_read(f, dst, (UINT)len, &br) != FR_OK) return false;
  return br == len;
}

/* au = cluster size in bytes. frag: write the ROM in 64 KiB runs interleaved with a filler file, so the ROM's
 * cluster chain breaks into >64 fragments (fastseek_arm refuses a chain it cannot map in 64 pairs). */
static bool load_card(const uint8_t* rom, uint32_t n, uint32_t au, bool frag) {
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, au };
  rd_init(40000);
  if (f_mkfs("", &opt, s_work, sizeof s_work) != FR_OK || f_mount(&s_fs, "", 1) != FR_OK) return false;
  FIL w, fill; UINT bw;
  static const uint8_t pad[4096] = { 1 };
  if (f_open(&w, "e.gba", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  if (frag && f_open(&fill, "fill.bin", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  uint32_t step = frag ? 65536u : 32768u;
  for (uint32_t o = 0; o < n; o += step) {
    UINT k = n - o < step ? n - o : step;
    if (f_write(&w, rom + o, k, &bw) != FR_OK || bw != k) { f_close(&w); return false; }
    if (frag) {
      if (f_write(&fill, pad, sizeof pad, &bw) != FR_OK || bw != sizeof pad) return false;
      if (f_sync(&fill) != FR_OK || f_sync(&w) != FR_OK) return false;
    }
  }
  if (frag && f_close(&fill) != FR_OK) return false;
  return f_close(&w) == FR_OK;
}

typedef struct { unsigned long scan, page_t, page_p, search_t, search_p; int rows, prow, frags; } Res;

static bool run(const char* tag, bool armed, Res* out) {
  memset(out, 0, sizeof *out);
  if (f_open(&s_fil, "e.gba", FA_READ) != FR_OK) return false;
  s_open = true;
  RomCtx c;
  FILINFO fi; f_stat("e.gba", &fi);
  if (!rom_open(&c, fat_read, &s_fil, (uint32_t)fi.fsize)) { s_open = false; f_close(&s_fil); return false; }
  MlLayout L; ml_layout(&c, &L);
  memset(s_buf, 0xA5, sizeof s_buf);
  memset(s_buf + L.off_fastseek, 0, L.off_window - L.off_fastseek);       /* the caller zeroes the table ... */
  if (armed) {
    int fr = fastseek_arm(&s_fil, (DWORD*)(void*)(s_buf + L.off_fastseek), (L.off_window - L.off_fastseek) / 4, "rom");
    out->frags = fr;
    printf("  %s: fastseek_arm returned %d (fragments, 0 = refused)\n", tag, fr);
  }
  unsigned long r0 = rd_reads, k0 = rd_read_calls;
  int n = ml_scan_stats(&c, s_buf, ML_BORROW_BYTES, 0, 0, 0);
  out->scan = rd_reads - r0; out->rows = n;
  CHK(n == 1219, "%s: scan rows %d", tag, n);
  printf("  %s: Emerald scan = %lu sector loads in %lu transfers, %d rows\n", tag, out->scan, rd_read_calls - k0, n);
  if (armed && out->frags > 0) { /* the scan must not have disturbed the armed table (cltbl still points into the buffer) */
    CHK(s_fil.cltbl == (DWORD*)(void*)(s_buf + L.off_fastseek), "%s: cltbl intact after the scan", tag);
  }
  if (n < 0) { s_open = false; f_close(&s_fil); return false; }

  int nrow; const MlRow* r = ml_rows(&c, s_buf, &nrow);
  RomScriptWin* w = ml_window(&c, s_buf);
  char nb[64];
  /* every 15-row page of Trainers and People: the worst page is the pin */
  for (int lst = ML_LIST_TRAINERS; lst <= ML_LIST_PEOPLE; lst++) {
    unsigned long worst = 0; int cnt = 0, in = 0; unsigned long p0 = rd_reads;
    for (int i = 0; i < nrow; i++) {
      if (ML_ROW_LIST(&r[i]) != lst) continue;
      if (in == 0) p0 = rd_reads;
      ml_row_name(&c, w, NULL, &r[i], "Place", ml_trainers_ok(s_buf), nb, sizeof nb);
      cnt++;
      if (++in == 15) { if (rd_reads - p0 > worst) worst = rd_reads - p0; in = 0; }
    }
    if (in && rd_reads - p0 > worst) worst = rd_reads - p0;
    if (lst == ML_LIST_TRAINERS) out->page_t = worst; else { out->page_p = worst; out->prow = cnt; }
  }
  /* a trainer search for "ROX" (one streamed pass) and a People "search" (every row's name) */
  { static uint8_t bm[1024]; unsigned long s0 = rd_reads;
    int hits = ml_search_trainers(&c, w, "ROX", bm, ml_trainers_ok(s_buf));
    out->search_t = rd_reads - s0;
    CHK(hits >= 1 && (bm[265 >> 3] & (1u << (265 & 7))), "%s: search ROX hits %d, Roxanne's bit", tag, hits); }
  { unsigned long s0 = rd_reads;
    for (int i = 0; i < nrow; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_PEOPLE) ml_row_name(&c, w, NULL, &r[i], "Place", ml_trainers_ok(s_buf), nb, sizeof nb);
    out->search_p = rd_reads - s0; }
  printf("  %s: worst trainer page %lu, worst People page %lu, trainer search %lu, People search %lu (%d rows)\n",
         tag, out->page_t, out->page_p, out->search_t, out->search_p, out->prow);
  s_fil.cltbl = 0; s_open = false; f_close(&s_fil);
  return true;
}

int main(int argc, char** argv) {
  uint8_t* rom = 0; uint32_t n = 0;
  for (int i = 1; i < argc && !rom; i++) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) continue;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = (uint8_t*)malloc((size_t)sz);
    if (b && fread(b, 1, (size_t)sz, f) == (size_t)sz && sz > 0xAC && memcmp(b + 0xAC, "BPEE", 4) == 0) { rom = b; n = (uint32_t)sz; }
    else free(b);
    fclose(f);
  }
  if (!rom) { printf("SKIP (no Emerald ROM supplied/found)\n"); return 0; }
  /* MAJOR-4: the card geometry decides the unarmed FAT-walk cost, so the pin runs at 32 KiB AND 4 KiB clusters,
   * with fastseek unarmed and armed, and on a fragmented ROM (>64 fragments: fastseek_arm refuses). */
  Res a32, a4, b4, af, bf;
  CHK(load_card(rom, n, 32768, false), "ROM onto the 32 KiB-cluster RAM disk");
  CHK(run("32K unarmed ", false, &a32), "32K unarmed run");
  CHK(run("32K armed   ", true, &b4), "32K armed run");
  CHK(b4.frags >= 1 && b4.frags <= 64, "32K: ROM maps in %d fragments (1..64)", b4.frags);
  CHK(a32.scan <= 7600, "pin1: 32 KiB clusters, unarmed: scan %lu <= 7600 (measured 7516; was 7128 before B509 L1, +5.4%: the daily-gate walk)", a32.scan);
  CHK(b4.scan <= a32.scan, "pin1: fastseek does not add loads (%lu vs %lu)", b4.scan, a32.scan);
  CHK(load_card(rom, n, 4096, false), "ROM onto the 4 KiB-cluster RAM disk");
  CHK(run("4K unarmed  ", false, &a4), "4K unarmed run");
  CHK(run("4K armed    ", true, &b4), "4K armed run");
  CHK(b4.frags >= 1 && b4.frags <= 64, "4K: ROM maps in %d fragments (1..64)", b4.frags);
  CHK(a4.scan >= 2ul * b4.scan, "pin1: 4 KiB clusters cost the unarmed scan >= 2x the armed one (%lu vs %lu)", a4.scan, b4.scan);
  CHK(a4.scan <= A4_CEIL, "pin1: 4 KiB clusters, unarmed: scan %lu <= %lu (measured)", a4.scan, (unsigned long)A4_CEIL);
  CHK(b4.scan <= 9200, "pin1: 4 KiB clusters, armed: scan %lu <= 9200 (the plan's bound holds only with fastseek)", b4.scan);
  CHK(load_card(rom, n, 4096, true), "fragmented ROM onto the 4 KiB RAM disk");
  CHK(run("frag unarmed", false, &af), "fragmented unarmed run");
  CHK(run("frag armed  ", true, &bf), "fragmented armed run");
  CHK(bf.frags == 0, "pin1: >64 fragments: fastseek_arm refuses (returned %d)", bf.frags);
  CHK(af.scan <= AF_CEIL && bf.scan <= AF_CEIL, "pin1: fragmented 4 KiB card: scan %lu / %lu <= %lu (measured)", af.scan, bf.scan, (unsigned long)AF_CEIL);
  CHK(af.scan >= a4.scan, "pin1: fragments never make the walk cheaper (%lu vs %lu)", af.scan, a4.scan);
  const Res* rs[5] = { &a32, &a4, &b4, &af, &bf };
  for (int i = 0; i < 5; i++) {
    if (i == 1 || i == 3 || i == 4) continue;           /* unarmed small-cluster and refused-arm runs: the scan pins above */
    /* The plan says <=30 (15 records + 15 class names). The one-sector window alternates record
     * and class-name sectors, so 30 is the floor and up to 3 sector straddles add to it: measured 33. */
    CHK(rs[i]->page_t <= 33, "pin3: trainer page %lu <= 33 (plan 30)", rs[i]->page_t);
    CHK(rs[i]->page_p <= 30, "pin3: People page %lu <= 30", rs[i]->page_p);
    CHK(rs[i]->search_t <= 70, "pin3: trainer search %lu <= 70", rs[i]->search_t);
    CHK(rs[i]->search_p <= 2ul * (unsigned long)rs[i]->prow, "pin3: People search %lu <= 2 x %d", rs[i]->search_p, rs[i]->prow);
  }
  printf("\n%d checks, %d failed\n", checks, fails);
  if (!fails) printf("OK: host_maplist_reads_test (0 failures)\n");
  return fails ? 1 : 0;
}

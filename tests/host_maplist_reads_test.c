/* P450-S3 part B: sector-load accounting of the whole-game scanner and the list paints, over the
 * REAL lib/fatfs on a RAM disk (MAP-LISTS-DESIGN 2.6). The ROM is the user's own Emerald,
 * copied onto the RAM disk; the read callback is the f_lseek+f_read shape of rom_fatfs_read
 * (pdna_map.c:108-123). rd_reads counts SECTORS delivered by disk_read. A missing ROM SKIPs.
 * RUN_HOST_TESTS: WANTS_ROM_ARGV
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_maplist_reads_test.c source/rom_script.c source/rom_map.c source/rom_trainer.c source/rom_maplist.c \
 *      source/data_tables.c source/gen3_flags.c source/fastseek.c source/log.c lib/fatfs/ff.c lib/fatfs/ffunicode.c \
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

static bool load_card(const uint8_t* rom, uint32_t n) {
  MKFS_PARM opt = { FM_FAT | FM_SFD, 1, 1, 0, 32768 };
  rd_init(40000);
  if (f_mkfs("", &opt, s_work, sizeof s_work) != FR_OK || f_mount(&s_fs, "", 1) != FR_OK) return false;
  FIL w; UINT bw;
  if (f_open(&w, "e.gba", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  for (uint32_t o = 0; o < n; o += 32768) {
    UINT k = n - o < 32768 ? n - o : 32768;
    if (f_write(&w, rom + o, k, &bw) != FR_OK || bw != k) { f_close(&w); return false; }
  }
  return f_close(&w) == FR_OK;
}

typedef struct { unsigned long scan, page_t, page_p, search_t, search_p; int rows, prow; } Res;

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
    CHK(fr > 0, "%s: fastseek_arm returned %d", tag, fr);
    CHK(fr <= 64, "%s: %d fragments fit the 64-fragment table", tag, fr);
    printf("  %s: fastseek armed, %d fragment(s)\n", tag, fr);
  }
  unsigned long r0 = rd_reads, k0 = rd_read_calls;
  int n = ml_scan_stats(&c, s_buf, ML_BORROW_BYTES, 0, 0, 0);
  out->scan = rd_reads - r0; out->rows = n;
  CHK(n == 1212, "%s: scan rows %d", tag, n);
  printf("  %s: Emerald scan = %lu sector loads in %lu transfers, %d rows\n", tag, out->scan, rd_read_calls - k0, n);
  if (armed) { /* the scan must not have disturbed the armed table (cltbl still points into the buffer) */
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
      ml_row_name(&c, w, &r[i], "Place", ml_trainers_ok(s_buf), nb, sizeof nb);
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
    for (int i = 0; i < nrow; i++) if (ML_ROW_LIST(&r[i]) == ML_LIST_PEOPLE) ml_row_name(&c, w, &r[i], "Place", ml_trainers_ok(s_buf), nb, sizeof nb);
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
  CHK(load_card(rom, n), "ROM onto the RAM disk");
  Res a, b;
  CHK(run("unarmed", false, &a), "unarmed run");
  CHK(run("armed  ", true, &b), "armed run");
  CHK(a.scan <= 9200, "pin1: scan without fastseek %lu <= 9200 (the plan's model)", a.scan);
  CHK(b.scan <= a.scan, "pin1: fastseek does not add loads (%lu vs %lu)", b.scan, a.scan);
  const Res* rs[2] = { &a, &b };
  for (int i = 0; i < 2; i++) {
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

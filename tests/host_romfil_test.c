/* P8 4350 + D3: rom_fil_read.c over the REAL lib/fatfs on the RAM disk.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_romfil_test.c source/rom_fil_read.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c -o /tmp/hromfil
 *
 * Proves: one transient read error no longer latches the handle (second read returns the
 * right bytes); the retry is capped per session; FR_INT_ERR is never cleared; a re-mount
 * (fs->id moves) is survived by one reopen that is NOT counted in the cap; romfil_stale
 * matches FatFs's own validate().  Each assertion has a mutant (see the report). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "ff.h"
#include "ramdisk.h"
#include "rom_fil_read.h"

static int checks, fails;
#define CHK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static char s_log[16][96]; static int s_nlog;
void log_line(const char* fmt, ...) {
  va_list ap; va_start(ap, fmt);
  if (s_nlog < 16) vsnprintf(s_log[s_nlog], sizeof s_log[0], fmt, ap);
  s_nlog++; va_end(ap);
}
static int log_has(const char* sub) { for (int i = 0; i < s_nlog && i < 16; i++) if (strstr(s_log[i], sub)) return 1; return 0; }

static FATFS s_fs; static BYTE s_work[FF_MAX_SS * 2];
#define SZ 65536u
static uint8_t s_data[SZ], s_got[SZ];
static FIL s_fil; static int s_reopens;

static bool reopen_cb(void* ctx) {
  (void)ctx; s_reopens++;
  s_fil.cltbl = 0;
  return f_open(&s_fil, "/rom.gba", FA_READ) == FR_OK;
}
static void fresh(void) {
  MKFS_PARM o = { FM_FAT | FM_SFD, 1, 0, 0, 4096 };
  f_mount(0, "", 0); rd_init(2048);
  if (f_mkfs("", &o, s_work, sizeof s_work) != FR_OK) { printf("mkfs fail\n"); exit(1); }
  f_mount(&s_fs, "", 1);
  for (uint32_t i = 0; i < SZ; i++) s_data[i] = (uint8_t)(i * 31u + (i >> 8));
  FIL f; UINT bw; f_open(&f, "/rom.gba", FA_WRITE | FA_CREATE_ALWAYS); f_write(&f, s_data, SZ, &bw); f_close(&f);
  f_open(&s_fil, "/rom.gba", FA_READ);
  s_nlog = 0; s_reopens = 0;
}
static bool rd(uint32_t off, uint32_t len, uint8_t* retries) {
  memset(s_got, 0xEE, len);
  return rom_fil_read(&s_fil, off, s_got, len, retries, reopen_cb, 0) && !memcmp(s_got, s_data + off, len);
}

int main(void) {
  /* 1. a one-shot read error: the SECOND attempt (inside the call) succeeds with right bytes */
  fresh(); uint8_t r = 0;
  CHK(rd(0, 512, &r), "healthy first read");
  rd_fail_read_at = 0;                        /* the very next disk_read fails once */
  CHK(rd(8192, 512, &r), "one transient read error must be absorbed by the retry");
  CHK(r == 1, "retry counted once (got %u)", r);
  CHK(rd(20000, 512, &r), "the handle must keep working after the retry (err cleared)");
  CHK(log_has("retry 1"), "retry logged");

  /* 2. cap: reads that keep failing stop after ROMFIL_DISKERR_MAX retries */
  fresh(); r = 0;
  rd_fail_reads_after = 0;
  for (int i = 0; i < 6; i++) (void)rd(4096u * (uint32_t)(i + 1), 512, &r);
  CHK(r == ROMFIL_DISKERR_MAX, "cap holds at %d (got %u)", ROMFIL_DISKERR_MAX, r);
  rd_fail_reads_after = -1;

  /* 3. FR_INT_ERR is never cleared */
  fresh(); r = 0;
  s_fil.err = FR_INT_ERR;
  CHK(!rd(0, 512, &r), "a latched FR_INT_ERR must stay an error");
  CHK(r == 0 && s_fil.err == FR_INT_ERR, "FR_INT_ERR neither retried nor cleared");

  /* 4. re-mount survival: held handle is stale; one reopen, right bytes, cap untouched */
  fresh(); r = 0;
  CHK(!romfil_stale(&s_fil), "fresh handle is not stale");
  CHK(rd(12288, 512, &r), "read before the re-mount");
  CHK(f_mount(&s_fs, "", 1) == FR_OK, "re-mount the same fs");
  CHK(romfil_stale(&s_fil), "handle is stale after re-mount");
  { UINT br; FRESULT fr = f_read(&s_fil, s_got, 16, &br);
    CHK(fr == FR_INVALID_OBJECT, "FatFs itself refuses the held handle (got %d)", (int)fr); }
  CHK(rd(12288, 512, &r), "read after re-mount must succeed via the reopen");
  CHK(s_reopens == 1, "exactly one reopen (got %d)", s_reopens);
  CHK(r == 0, "the reopen is not counted in the FR_DISK_ERR cap (got %u)", r);
  CHK(log_has("reopen after card re-mount"), "reopen logged");
  CHK(rd(40000, 512, &r) && s_reopens == 1, "no second reopen on a live handle");

  /* 5. unmount (fs_type 0) is stale too; a failing reopen fails the read, no crash */
  fresh(); r = 0;
  f_mount(0, "", 0);
  CHK(romfil_stale(&s_fil), "unmounted fs is stale");
  CHK(!rd(0, 512, &r), "no mount: reopen fails, read fails");
  f_mount(&s_fs, "", 1);
  CHK(rd(0, 512, &r), "after the card is back the next read reopens and works");

  /* 6. a stale handle with no reopen function fails cleanly */
  fresh(); r = 0; f_mount(&s_fs, "", 1);
  CHK(!rom_fil_read(&s_fil, 0, s_got, 16, &r, 0, 0), "stale + no reopen = false");

  printf("romfil: %d checks, %d failure(s)\n", checks, fails);
  return fails ? 1 : 0;
}

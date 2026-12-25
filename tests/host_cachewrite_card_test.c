/* B574: the small cache files (.loc) on a card that stops taking writes -- the real sf_cache_write (source/savefile.c) over
 * lib/fatfs on a RAM disk (FAT16 / FAT32 / exFAT), the flag it shares with the file of found places (source/pdna_gbplaces.c).
 *   every sector of the write, file absent and present: the ROM reads through the SAME open FIL, the save reads, a handle
 *   that was not passed heals in rom_fil_read, no second try, one re-mount at most.  A protected card: the open itself fails.
 *   One flag: a failed cache write stops the places file and the other way round.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_cachewrite_card_test.c source/pdna_gbplaces.c source/rom_gbplaces.c source/savefile.c source/fuse_write.c source/fuse_core.c \
 *      source/rom_map.c source/pdna_romver.c source/icon_store.c source/rom_fil_read.c source/art_icons_cache.c source/fastseek.c \
 *      source/rom_mon.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hcachew && /tmp/hcachew
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "log.h"
#include "pdna_gbplaces.h"
#include "ramdisk.h"
#include "savefile.h"
#include "xcheck.h"
#include "fatfix.h"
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

#include "rom_fil_read.h"
void log_line(const char* fmt, ...) { (void)fmt; }

#define LOC "/PokeDNA/gbui1.loc"
static unsigned char s_rom[20000], s_sav[32768], s_scr[32769], s_loc[96], s_old[96];

static bool reopen_rom(void* ctx) {
  FIL* f = (FIL*)ctx;
  (void)f_close(f);
  memset(f, 0, sizeof *f);
  return f_open(f, "/rom.gb", FA_READ) == FR_OK;
}

/* a read in the middle and one at the start, through the handle as it is */
static int fil_reads(FIL* f) {
  UINT br = 0;
  if (f_lseek(f, 9000u) != FR_OK || f_read(f, s_scr, 700u, &br) != FR_OK || br != 700u || memcmp(s_scr, s_rom + 9000, 700)) return 0;
  return f_lseek(f, 0) == FR_OK && f_read(f, s_scr, 1024u, &br) == FR_OK && br == 1024u && !memcmp(s_scr, s_rom, 1024);
}

static void reset_session(void) { gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset(); }

static void volume(const char* who, int fi, int present) {
  chk(who, "a volume", fx_fresh(fi));
  sf_set_volume(&fx_fs);
  reset_session();
  for (unsigned i = 0; i < sizeof s_rom; i++) s_rom[i] = (unsigned char)(i * 31u + (i >> 9));
  for (unsigned i = 0; i < sizeof s_sav; i++) s_sav[i] = (unsigned char)(i * 7u + (i >> 8));
  for (unsigned i = 0; i < sizeof s_loc; i++) { s_loc[i] = (unsigned char)(i + 3u); s_old[i] = (unsigned char)(200u - i); }
  chk(who, "the files", f_mkdir("/PokeDNA") == FR_OK && fx_wr("/rom.gb", s_rom, sizeof s_rom) && fx_wr("/Red.sav", s_sav, sizeof s_sav));
  if (present) chk(who, "the old cache", fx_wr(LOC, s_old, sizeof s_old));
  fx_remount();
}

static void healthy(int fi, int present) {
  char who[64];
  snprintf(who, sizeof who, "%s %s healthy", fx_name[fi], present ? "present" : "absent");
  volume(who, fi, present);
  chk(who, "written", sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL) && fx_holds(LOC, s_loc, sizeof s_loc, s_scr));
  chk(who, "no flag, no re-mount", !sf_cache_refused() && sf_remount_count() == 0u);
}

/* the card stops taking writes at sector k of the write and stays that way */
static void stops(int fi, int present, int pass) {
  char who[80];
  snprintf(who, sizeof who, "%s %s %s", fx_name[fi], present ? "present" : "absent", pass ? "handle passed" : "no handle");
  volume(who, fi, present);
  rd_snapshot();
  int points = 0, said = 0, rom = 0, sav = 0, other = 0, again = 0, mounts = 0, remounted = 0, whole = 0;
  for (long k = 0; k < 60; k++) {
    fx_knobs_off(); rd_restore(); fx_remount(); reset_session();
    FIL rf, held;
    memset(&rf, 0, sizeof rf); memset(&held, 0, sizeof held);
    chk(who, "open", f_open(&rf, "/rom.gb", FA_READ) == FR_OK && f_open(&held, "/rom.gb", FA_READ) == FR_OK);
    if (!pass) f_close(&rf);
    rd_cut_sectors = k;
    const bool ok = sf_cache_write(LOC, s_loc, sizeof s_loc, pass ? &rf : NULL, pass ? "/rom.gb" : NULL);
    if (!rd_cut_fired) break;
    /* "written" with a refused sector: only FatFs's own FSInfo write at the end of a FAT32 close, whose result it drops */
    if (ok) { if (!fx_holds(LOC, s_loc, sizeof s_loc, s_scr) || sf_cache_refused()) said++; whole++; }
    else { points++; if (!sf_cache_refused()) said++; }
    if (sf_remount_count() > 1u) mounts++;
    if (sf_remount_count()) remounted++;
    /* everything below runs with the card still refusing */
    if (pass ? !fil_reads(&rf) : !fx_holds("/rom.gb", s_rom, sizeof s_rom, s_scr)) rom++;
    if (!fx_holds("/Red.sav", s_sav, sizeof s_sav, s_scr)) sav++;
    uint8_t retries = 0, ev = 0, got[64];
    if (!rom_fil_read(&held, 5000u, got, sizeof got, &retries, &ev, reopen_rom, &held) || memcmp(got, s_rom + 5000, sizeof got)) other++;
    f_close(&held);
    if (pass) f_close(&rf);
    fx_knobs_off();   /* the card takes writes again: still no second try */
    const unsigned long w = rd_writes;
    if (!ok && (sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL) || gbplaces_may_keep(true) || rd_writes != w)) again++;
  }
  chk(who, "points were tried", points >= 3);
  chk(who, "a lost FSInfo sector is the only whole write", whole <= (fx_fmt[fi] == FM_FAT32 ? 1 : 0));
  chk(who, "failure is told and flagged", said == 0);
  chk(who, "the ROM reads through its own handle", rom == 0);
  chk(who, "the save reads", sav == 0);
  chk(who, "a handle held elsewhere heals in rom_fil_read", other == 0);
  chk(who, "one re-mount at most", mounts == 0);
  chk(who, "a re-mount did happen", remounted > 0);
  chk(who, "no second try", again == 0);
}

/* the open itself fails */
static void protected_card(int fi) {
  const char* const who = fx_name[fi];
  volume(who, fi, 1);
  rd_protect = 1; fx_remount();
  chk(who, "protected: told and flagged", !sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL) && sf_cache_refused());
  fx_knobs_off(); fx_remount();
  chk(who, "protected: the old cache is whole", fx_holds(LOC, s_old, sizeof s_old, s_scr));
  sf_cache_session_reset();
  chk(who, "a new session tries again", sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL));
}

/* one flag both ways */
static void shared_flag(int fi) {
  static GbPlaces p;
  const char* const who = fx_name[fi];
  volume(who, fi, 0);
  memset(&p, 0, sizeof p);
  rd_cut_sectors = 0;
  gbplaces_done(1u, &p, GBPL_PUT);
  chk(who, "the places write met the fault", rd_cut_fired != 0);
  fx_knobs_off();
  const unsigned long w = rd_writes;
  chk(who, "places failed: no cache write either", !sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL) && rd_writes == w);
}

/* two refused writes spent their re-mounts: the third is a SAVE's, so no settings or cache writer may write or use it */
static void last_remount_kept(int fi) {
  static GbPlaces p;
  const char* const who = fx_name[fi];
  volume(who, fi, 0);
  rd_snapshot();
  for (unsigned n = 1; n <= 2; n++) {
    fx_knobs_off(); rd_restore(); fx_remount();
    sf_cache_session_reset(); gbplaces_session_reset();
    rd_cut_sectors = 0;
    chk(who, "a refused write", !sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL) && rd_cut_fired);
    chk(who, "its re-mount", sf_remount_count() == n);
  }
  fx_knobs_off(); rd_restore(); fx_remount();
  sf_cache_session_reset(); gbplaces_session_reset();
  const unsigned long w = rd_writes;
  chk(who, "the cache writer leaves the last re-mount", !sf_cache_write(LOC, s_loc, sizeof s_loc, NULL, NULL) && rd_writes == w);
  memset(&p, 0, sizeof p);
  gbplaces_done(1u, &p, GBPL_PUT);
  chk(who, "the places writer leaves the last re-mount", rd_writes == w && sf_remount_count() == 2u);
}

int main(void) {
  for (int fi = 0; fi < FX_NFMT; fi++) {
    for (int present = 0; present < 2; present++) {
      healthy(fi, present);
      for (int pass = 0; pass < 2; pass++) stops(fi, present, pass);
    }
    protected_card(fi);
    shared_flag(fi);
    last_remount_kept(fi);
  }
  printf("host_cachewrite_card_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

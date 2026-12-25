/* B575: the log and the journal on a card that refuses writes -- the real source/log.c and source/journal_fs.c over lib/fatfs on a
 * RAM disk (FAT16 / FAT32 / exFAT).  FatFs keeps a refused sector and tries it again before every other read, so one refused log
 * line made the ROM and the save unreadable until a restart; f_drop_window (lib/fatfs/ff.c) ends that.
 *   Every sector of every kind of write is refused, two ways:
 *     stays  from that sector on, for good: with the card STILL refusing, a file held open and fresh opens of the ROM and the save
 *            read right, with no re-mount; once the card takes writes again, the same step and a new file work;
 *     once   that one write only: nothing on the volume is damaged, and the refused sector gets one more try (one_more_try).
 *   Then the volume itself: no cross-link, no broken chain (a rename cut in half may leave two names, the next rotation heals it).
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_logjrn_card_test.c source/log.c source/journal_fs.c source/journal.c source/journal_undo.c source/savefile.c \
 *      lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hljc && /tmp/hljc
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "journal_fs.h"
#include "log.h"
#include "ramdisk.h"
#include "savefile.h"
#include "xcheck.h"
#include "fatfix.h"

static int g_fail = 0, g_check = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}
void rumble_io_suspend(void) {}
void rumble_io_resume(void) {}

#define LOGP "/PokeDNA/log.txt"
#define ROOT "/PokeDNA/journal"
#define KEY  0x1122334455667788ull
#define DIR_ ROOT "/1122334455667788"
#define SEG  DIR_ "/0001.pdj"
#define SEGN 6000u
static unsigned char s_rom[20000], s_sav[32768], s_scr[32769], s_body[1500];
static const unsigned char s_old[] = "an older run\n";

/* ---- the steps: 0 = the step says it worked ---- */
static int op_flush(void)  { log_line("one line for the card"); return log_flush_to_sd(LOGP); }
static int op_rotate(void) { log_begin_run(LOGP); return log_rotation() == LOG_ROT_REFUSED; }
static int op_mkdir(void)  { return jrn_fatfs.mkdir(0, ROOT "/r"); }
static int op_write(void)  { return jrn_fatfs.write(0, SEG, 700u, s_body, sizeof s_body); }
static int op_alloc(void)  { return jrn_fatfs.alloc(0, DIR_ "/0002.pdj", SEGN, 512u); }
static int op_zero(void)   { return jrn_fatfs.zero(0, SEG, 512u, 4096u); }
static int op_create(void) { return jrn_fatfs.create_zero(0, DIR_ "/0002.pdj", 3000u, s_body, 64u); }
static int op_clear(void)  { return jrnfs_clear_key(ROOT, KEY) < 0; }
static int op_sweep(void)  { return jrnfs_sweep_key(ROOT, KEY) != 1; }

enum { HAS_LOG = 1, HAS_PREV = 2, HAS_SEG = 4, QUIET = 8, RENAMES = 16 };   /* QUIET: the step may lose a refused write without saying so */
static const struct { const char* name; int (*op)(void); int has; } OPS[] = {
  { "log, new file", op_flush, 0 },
  { "log, append", op_flush, HAS_LOG },
  { "log, rotation", op_rotate, HAS_LOG | HAS_PREV | QUIET | RENAMES },
  { "journal mkdir", op_mkdir, 0 },
  { "journal write", op_write, HAS_SEG },
  { "journal alloc", op_alloc, HAS_SEG },
  { "journal zero", op_zero, HAS_SEG },
  { "journal create_zero", op_create, HAS_SEG },
  { "clear history", op_clear, HAS_SEG | QUIET },
  { "orphan sweep", op_sweep, HAS_SEG },
};
#define NOPS (sizeof OPS / sizeof OPS[0])

static int held_reads(FIL* f) {
  UINT br = 0;
  if (f_lseek(f, 9000u) != FR_OK || f_read(f, s_scr, 700u, &br) != FR_OK || br != 700u || memcmp(s_scr, s_rom + 9000, 700)) return 0;
  return f_lseek(f, 0) == FR_OK && f_read(f, s_scr, 1024u, &br) == FR_OK && br == 1024u && !memcmp(s_scr, s_rom, 1024);
}

static void volume(const char* who, int fi, int has) {
  chk(who, "a volume", fx_fresh(fi));
  sf_set_volume(&fx_fs);
  chk(who, "the files", f_mkdir("/PokeDNA") == FR_OK && f_mkdir(ROOT) == FR_OK && fx_wr("/rom.gb", s_rom, sizeof s_rom) && fx_wr("/Red.sav", s_sav, sizeof s_sav));
  if (has & HAS_LOG) chk(who, "a log", fx_wr(LOGP, s_old, sizeof s_old - 1u));
  if (has & HAS_PREV) chk(who, "older logs", fx_wr("/PokeDNA/log.prev1.txt", s_old, 5u) && fx_wr("/PokeDNA/log.prev2.txt", s_old, 7u));
  if (has & HAS_SEG)
    chk(who, "a ring", f_mkdir(DIR_) == FR_OK && f_mkdir(ROOT "/r") == FR_OK && fx_wr(SEG, s_sav, SEGN) &&
                       fx_wr(ROOT "/r/1122334455667788.pdp", s_old, 9u) && fx_wr(ROOT "/r/1122334455667788.pdo", s_old, 9u));
  fx_remount();
  rd_snapshot();
}

static void begin(FIL* held) {
  fx_knobs_off(); rd_restore(); fx_remount();
  log_clear(); sf_alias_heal_session_reset(); sf_remount_session_reset();
  memset(held, 0, sizeof *held);
}

static void sweep(int fi, unsigned o, int once) {
  char who[80];
  FIL held;
  int points = 0, silent = 0, rom = 0, sav = 0, open_ = 0, mounts = 0, again = 0, fresh = 0, damaged = 0;
  long k;
  snprintf(who, sizeof who, "%s, %s, %s", fx_name[fi], OPS[o].name, once ? "once" : "stays");
  volume(who, fi, OPS[o].has);
  begin(&held);
  chk(who, "a healthy card: the step works", OPS[o].op() == 0 && fx_xcheck(who).errors == 0);
  for (k = 0; k < 200; k++) {
    int r, hit;
    begin(&held);
    chk(who, "the ROM opens", f_open(&held, "/rom.gb", FA_READ) == FR_OK);
    const unsigned long w = rd_writes;
    if (once) rd_fail_at = k; else rd_cut_sectors = k;
    r = OPS[o].op();
    hit = once ? rd_writes - w >= (unsigned long)k && rd_fail_at < 0 : rd_cut_fired;
    if (!hit) break;
    points++;
    if (!once && r == 0 && !(OPS[o].has & QUIET)) silent++;
    /* with the card still refusing (stays) */
    if (!held_reads(&held)) open_++;
    if (!fx_holds("/rom.gb", s_rom, sizeof s_rom, s_scr)) rom++;
    if (!fx_holds("/Red.sav", s_sav, sizeof s_sav, s_scr)) sav++;
    if (sf_remount_count()) mounts++;
    fx_knobs_off();                                              /* the card takes writes again, on the same mount */
    if (OPS[o].op() != 0) again++;
    if (!fx_wr("/new.bin", s_sav, 5000u) || !fx_holds("/new.bin", s_sav, 5000u, s_scr)) fresh++;
    f_close(&held);
    if (OPS[o].has & RENAMES) { fx_remount(); sf_alias_heal_session_reset(); log_clear(); (void)OPS[o].op(); (void)OPS[o].op(); }
    if (fx_xcheck(who).errors || !fx_holds("/rom.gb", s_rom, sizeof s_rom, s_scr) || !fx_holds("/Red.sav", s_sav, sizeof s_sav, s_scr)) damaged++;
  }
  printf("  %-42s %3d points\n", who, points);
  chk(who, "points were tried", points >= 1 && k < 200);
  chk(who, "a refused step says so", silent <= (fx_fmt[fi] == FM_FAT32 ? 1 : 0));   /* FAT32: only FatFs's own FSInfo write, whose result it drops */
  chk(who, "the file held open reads", open_ == 0);
  chk(who, "the ROM reads", rom == 0);
  chk(who, "the save reads", sav == 0);
  chk(who, "no re-mount was used", mounts == 0);
  chk(who, "the step works once the card does", again == 0);
  chk(who, "a new file works once the card does", fresh == 0);
  chk(who, "no cross-link, no broken chain, nothing else changed", damaged == 0);
}

/* one refusal, then a card that is fine: the last sector of an append (the folder's record of the new size) gets its one more try, so
 * the line IS on the card although the flush said it failed. Forgetting at once would lose it. */
static void one_more_try(int fi) {
  FIL held;
  long k, kept = 0;
  volume(fx_name[fi], fi, HAS_LOG);
  for (k = 0; k < 10; k++) {
    FILINFO fno;
    int r;
    begin(&held);
    rd_fail_at = k;
    r = op_flush();
    if (rd_fail_at >= 0) break;
    fx_knobs_off(); fx_remount();
    if (r != 0 && f_stat(LOGP, &fno) == FR_OK && fno.fsize > sizeof s_old - 1u) kept++;
  }
  chk(fx_name[fi], "a single refusal gets one more try", kept > 0);
}

int main(void) {
  unsigned i, o;
  for (i = 0; i < sizeof s_rom; i++) s_rom[i] = (unsigned char)(i * 31u + (i >> 9));
  for (i = 0; i < sizeof s_sav; i++) s_sav[i] = (unsigned char)(i * 7u + (i >> 8) + 1u);
  for (i = 0; i < sizeof s_body; i++) s_body[i] = (unsigned char)(i * 13u + 5u);
  for (int fi = 0; fi < FX_NFMT; fi++)
    for (o = 0; o < NOPS; o++)
      for (int once = 0; once < 2; once++) sweep(fi, o, once);
  for (int fi = 0; fi < FX_NFMT; fi++) one_more_try(fi);
  printf("%d checks, %d failed\n", g_check, g_fail);
  return g_fail != 0;
}

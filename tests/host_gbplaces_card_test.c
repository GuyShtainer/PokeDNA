/* B571: the card side of the file of found places -- the real source/pdna_gbplaces.c over the real source/savefile.c and
 * lib/fatfs on a RAM disk (FAT16 / FAT32 / exFAT).
 *   names: each generation its own file.  lengths: 0, 431, 433 bytes and no file read as nothing.
 *   9)  a power cut (shorn and torn), one refused write, or a card that starts lying, at every sector, for a first file and
 *       for one that replaces another: what reads back good is the old file or the new one, never a mix; "saved" is logged
 *       only when the card holds the new one.
 *   12) a write-protected card: no file, one log line.
 *   13) without the right to edit: no write at all; the file is still read.
 *   neighbours: a clean or torn power cut harms no other file (a torn sector with a garbage tail can: a known limit of
 *       any FatFs write, not a row); left-over .tmp/.wip files are never healed into a wrong file.
 *   full card: "saved" or "not saved" tells the truth, the ROM reads, the neighbours are whole.
 *   learn: the level-up table's open (pdna_gblearn.c) writing onto a file that holds a map row, the card stopping or
 *       refusing at every sector: the ROM file is closed for the write and reads again after it; old or new, never a mix.
 *
 *   cc -std=c11 -DFF_USE_MKFS=1 -Dsiprintf=sprintf -Dsniprintf=snprintf -Dvsniprintf=vsnprintf -I tests/hostfat -I lib/fatfs -I source \
 *      tests/host_gbplaces_card_test.c source/pdna_gbplaces.c source/rom_gbplaces.c source/savefile.c source/fuse_write.c source/fuse_core.c \
 *      source/rom_map.c source/pdna_romver.c source/icon_store.c source/rom_fil_read.c source/art_icons_cache.c source/fastseek.c \
 *      source/rom_mon.c source/pdna_gblearn.c source/rom_gblearn.c source/rom_gblearn_known.c source/rom_gblearn_places.c \
 *      source/rom_gbjoin.c source/gb_shapescan.c source/gb_sprite_codec.c source/rom_gbmap.c source/rom_gbmap2.c source/rom_gbtown.c source/gb_edit.c \
 *      source/data_tables.c source/gb_session.c source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c lib/fatfs/ff.c lib/fatfs/ffunicode.c tests/hostfat/ramdisk.c tests/hostfat/xcheck.c -o /tmp/hgbplc && /tmp/hgbplc
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ff.h"
#include "log.h"
#include "pdna_gblearn.h"
#include "pdna_gbplaces.h"
#include "rom_gblearn_places.h"
#include "gbsynth.h"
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
static FIL s_fil;                 /* the open ROM of the learn rows */
static int g_rom_open_at_ask;     /* was it open at the last ask (the last one comes right before a write) */
bool app_can_edit(void) { g_rom_open_at_ask = s_fil.obj.fs != NULL; return g_can_edit; }

/* the "places:" lines, and only those */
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

#define P1 "/PokeDNA/gbmap1.loc"
#define P2 "/PokeDNA/gbmap2.loc"
static GbPlaces s_old, s_new, s_got, s_zero;

static void make(GbPlaces* f, uint8_t gen, uint32_t seed) {
  GbPlacesRec r;
  memset(&r, 0, sizeof r);
  r.row.hash = 0x1000u + seed;
  r.row.size = 0x100000u;
  r.row.mix = seed * 7u;
  r.a = seed * 11u;
  for (uint32_t i = 0; i < GBJ_KNOWN_OFFS; i++) r.row.off[i] = seed * 100u + i;
  gbpl_put(f, gen, &r);
}

static bool good(const GbPlaces* f, const GbPlaces* want) { return !memcmp(f, want, sizeof *f); }

/* The open ROM: a file the fault must never make unreadable. */
static unsigned char s_rom[70000], s_scr[70001];

static int rom_put(void) {
  for (unsigned i = 0; i < sizeof s_rom; i++) s_rom[i] = (unsigned char)(i * 31u + (i >> 9));
  return fx_wr("/rom.gb", s_rom, sizeof s_rom);
}
static int rom_reads(void) { return fx_holds("/rom.gb", s_rom, sizeof s_rom, s_scr); }

static void names_and_lengths(int fi) {
  const char* const who = fx_name[fi];
  chk(who, "a volume", fx_fresh(fi));
  gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
  memset(&s_got, 0xA5, sizeof s_got);
  gbplaces_read(1u, &s_got);
  chk(who, "no file reads as nothing", good(&s_got, &s_zero));
  memset(&s_old, 0, sizeof s_old); make(&s_old, 1u, 1u);
  memset(&s_new, 0, sizeof s_new); make(&s_new, 2u, 2u);
  g_lines = 0;
  gbplaces_done(1u, &s_old, GBPL_PUT);
  chk(who, "Gen 1 written, one line", fx_exists(P1) && !fx_exists(P2) && g_lines == 1 && !strcmp(g_last, "places: saved"));
  gbplaces_done(2u, &s_new, GBPL_PUT);
  gbplaces_read(1u, &s_got);
  chk(who, "Gen 1 reads its own", good(&s_got, &s_old));
  gbplaces_read(2u, &s_got);
  chk(who, "Gen 2 reads its own", good(&s_got, &s_new));

  static unsigned char raw[sizeof(GbPlaces) + 1];
  memcpy(raw, &s_old, sizeof s_old);
  raw[sizeof s_old] = 0x5Au;
  const unsigned lens[3] = { 0u, sizeof(GbPlaces) - 1u, sizeof(GbPlaces) + 1u };
  for (int i = 0; i < 3; i++) {
    char what[48];
    snprintf(what, sizeof what, "a file of %u bytes reads as nothing", lens[i]);
    chk(who, what, fx_wr(P1, raw, lens[i]));
    memset(&s_got, 0xA5, sizeof s_got);
    gbplaces_read(1u, &s_got);
    chk(who, what, good(&s_got, &s_zero));
  }

  g_lines = 0;
  rd_snapshot();
  const unsigned long w = rd_writes;
  gbplaces_done(1u, &s_old, GBPL_USED);
  gbplaces_done(1u, &s_old, GBPL_NOT_KEPT);
  gbplaces_done(1u, &s_old, GBPL_NONE);
  chk(who, "used / not kept: a line each, no write", g_lines == 2 && rd_writes == w);
}

static void no_right(int fi) {
  const char* const who = fx_name[fi];
  chk(who, "a volume", fx_fresh(fi));
  memset(&s_old, 0, sizeof s_old); make(&s_old, 1u, 1u);
  s_new = s_old; make(&s_new, 1u, 2u);
  gbplaces_done(1u, &s_old, GBPL_PUT);
  g_can_edit = false;
  g_lines = 0;
  const unsigned long w = rd_writes;
  gbplaces_done(1u, &s_new, GBPL_PUT);
  chk(who, "no right: nothing written, one line", rd_writes == w && g_lines == 1 && !strcmp(g_last, "places: not saved"));
  gbplaces_read(1u, &s_got);
  chk(who, "no right: the file is still read", good(&s_got, &s_old));
  g_can_edit = true;

  chk(who, "a volume", fx_fresh(fi));
  rd_protect = 1;
  g_lines = 0;
  gbplaces_done(1u, &s_new, GBPL_PUT);
  chk(who, "protected card: one line, not saved", g_lines == 1 && !strcmp(g_last, "places: not saved"));
  rd_protect = 0;
  fx_remount();
  chk(who, "protected card: no file", !fx_exists(P1));
}

enum { CUT, CUT_TORN, REFUSED, LIES, NFAULT };
static const char* const k_fault[NFAULT] = { "power cut", "torn power cut", "refused write", "lying card" };

/* one fault at every sector write until a run gets through without meeting it */
static void sweep(int fi, int replace, int fault) {
  char who[64];
  snprintf(who, sizeof who, "%s %s %s", fx_name[fi], replace ? "replace" : "first", k_fault[fault]);
  chk(who, "a volume", fx_fresh(fi));
  sf_set_volume(&fx_fs);
  chk(who, "a ROM file", rom_put());
  memset(&s_old, 0, sizeof s_old); make(&s_old, 1u, 1u);
  if (replace) { s_new = s_old; make(&s_new, 1u, 2u); gbplaces_done(1u, &s_old, GBPL_PUT); }
  else { memset(&s_new, 0, sizeof s_new); make(&s_new, 1u, 2u); f_mkdir("/PokeDNA"); }
  fx_remount();
  rd_snapshot();
  int mixes = 0, liars = 0, points = 0, saved_runs = 0, dead = 0;
  for (long k = 0; k < 400; k++) {
    fx_knobs_off();
    rd_restore();
    fx_remount();
    if (fault == CUT) rd_cut_sectors = k;
    else if (fault == CUT_TORN) { rd_cut_sectors = k; rd_cut_torn = 200; }
    else if (fault == REFUSED) rd_fail_at = k;
    else rd_lie_after = k;
    gbplaces_session_reset();
    sf_alias_heal_session_reset();
    sf_remount_session_reset();
    const unsigned long before = rd_writes;
    g_lines = 0;
    g_last[0] = 0;
    gbplaces_done(1u, &s_new, GBPL_PUT);
    const bool said = !strcmp(g_last, "places: saved");
    if (!rom_reads()) dead++;   /* before any remount: the fault is still on */
    fx_knobs_off();
    fx_remount();
    gbplaces_read(1u, &s_got);
    if (gbpl_ok(&s_got, 1u) && !good(&s_got, &s_new) && !(replace && good(&s_got, &s_old))) mixes++;
    if (said && !good(&s_got, &s_new) && (fault == REFUSED || fault == LIES)) liars++;
    if (said) saved_runs++;
    points++;
    if (rd_writes - before < (unsigned long)k && fault != LIES) break;   /* the write finished before the fault point */
    if (k > 40) break;                                                   /* a 432-byte write is far shorter */
  }
  chk(who, "never a mix", mixes == 0);
  chk(who, "the ROM reads with no restart", dead == 0);
  chk(who, "\"saved\" only when the card holds it", liars == 0);
  chk(who, "points were tried and the last run saved", points > 4 && saved_runs > 0);
}

/* row 12: the card stops taking writes at every point of this write and stays that way. The ROM must still be readable
 * with no restart, the user's save too, and a second visit must not try the write again. */
static void card_stops(int fi, int replace) {
  static unsigned char sav[32768], sav2[32768], scr[32769];
  char who[64];
  snprintf(who, sizeof who, "%s %s card stops", fx_name[fi], replace ? "replace" : "first");
  chk(who, "a volume", fx_fresh(fi));
  sf_set_volume(&fx_fs);
  gbplaces_session_reset();
  for (unsigned i = 0; i < sizeof sav; i++) { sav[i] = (unsigned char)(i * 7u + (i >> 8)); sav2[i] = (unsigned char)(sav[i] ^ 0x5Au); }
  chk(who, "a ROM file", rom_put());
  chk(who, "a save file", fx_wr("/Red.sav", sav, sizeof sav));
  memset(&s_old, 0, sizeof s_old); make(&s_old, 1u, 1u);
  s_new = s_old; make(&s_new, 1u, 2u);
  if (replace) gbplaces_done(1u, &s_old, GBPL_PUT);
  fx_remount();
  rd_snapshot();
  chk(who, "a session that cannot edit keeps no places", gbplaces_may_keep(true) && !gbplaces_may_keep(false));
  int points = 0, dead = 0, again = 0, lines = 0, no_save = 0, false_ok = 0, after = 0, links = 0;
  for (long k = 0; k < 60; k++) {
    fx_knobs_off(); rd_restore(); fx_remount();
    gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
    rd_cut_sectors = k;
    g_lines = 0;
    gbplaces_done(1u, &s_new, GBPL_PUT);
    if (!rd_cut_fired) break;
    points++;
    if (g_lines != 1 || strcmp(g_last, "places: not saved")) lines++;
    if (!rom_reads()) dead++;
    if (!fx_holds("/Red.sav", sav, sizeof sav, scr)) no_save++;
    if (gbplaces_may_keep(true) || sf_remount_count() > 1u) again++;
    const unsigned long w = rd_writes;
    gbplaces_done(1u, &s_new, GBPL_PUT);
    if (rd_writes != w || !rom_reads()) again++;
    bool backed = false;
    if (sf_save_rolling("/Red.sav", sav2, sizeof sav2, &backed) == SF_OK) false_ok++;
    fx_knobs_off();   /* the card takes writes again, no remount: a SAVE now */
    if (sf_save_rolling("/Red.sav", sav2, sizeof sav2, &backed) != SF_OK || !backed) after++;
    fx_remount();
    if (!fx_holds("/Red.sav", sav2, sizeof sav2, scr) || !fx_holds("/Red.sav.bak", sav, sizeof sav, scr)) after++;
    /* exFAT, a file replaced: 2 cross-link reports on the write's own .tmp name, a known limit (l12 review, finding 1) */
    if (fx_fmt[fi] != FM_EXFAT && fx_xcheck("healed").errors) links++;
  }
  fx_knobs_off();
  gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
  chk(who, "points were tried", points > 4);
  chk(who, "the ROM still reads", dead == 0);
  chk(who, "the save still reads", no_save == 0);
  chk(who, "no SAVE says ok while the card refuses", false_ok == 0);
  chk(who, "a SAVE after the card recovers, with its backup", after == 0);
  chk(who, "no cross-link after it (FAT)", links == 0);
  chk(who, "one line, not saved", lines == 0);
  chk(who, "no second try, one re-mount at most", again == 0);
}

/* ---- the level-up table's own write ---- */
static uint8_t s_syn[GBSYNTH_SIZE], s_scr_learn[2048] __attribute__((aligned(4)));

static bool fil_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  UINT br = 0;
  return f_lseek((FIL*)ctx, off) == FR_OK && f_read((FIL*)ctx, dst, len, &br) == FR_OK && br == len;
}

static bool syn_reads(void) {
  uint8_t t[64];
  return fil_read(&s_fil, GBSYNTH_TABLE, t, sizeof t) && !memcmp(t, s_syn + GBSYNTH_TABLE, sizeof t);
}

/* `how`: 0 = the card stops and stays stopped, 1 = one refused write */
static void learn_stops(int fi, int how) {
  static unsigned char sav[32768], scr[32769];
  static GbPlaces old, want;
  char who[64];
  snprintf(who, sizeof who, "%s learn onto a map row, %s", fx_name[fi], how ? "one refused write" : "card stops");
  chk(who, "a volume", fx_fresh(fi));
  sf_set_volume(&fx_fs);
  gbsynth_make(s_syn);
  chk(who, "a ROM file", fx_wr("/syn.gb", s_syn, sizeof s_syn));
  for (unsigned i = 0; i < sizeof sav; i++) sav[i] = (unsigned char)(i * 7u + (i >> 8));
  chk(who, "a save file", fx_wr("/Red.sav", sav, sizeof sav));
  GblPass pass;
  memset(&pass, 0, sizeof pass);
  chk(who, "open", f_open(&s_fil, "/syn.gb", FA_READ) == FR_OK);
  chk(who, "totals", gbl_pass(&pass, fil_read, &s_fil, GBSYNTH_SIZE, s_scr_learn, sizeof s_scr_learn));
  GbPlacesRec r;
  memset(&r, 0, sizeof r);
  r.row.hash = gbsynth_hash(s_syn); r.row.size = GBSYNTH_SIZE; r.row.mix = pass.s.b; r.a = pass.s.a;
  r.row.n[0] = 1u; r.row.off[0] = 0x1234u;   /* a map row; a learn put must keep it */
  memset(&old, 0, sizeof old); gbpl_put(&old, 1u, &r);
  want = old;
  GbPlacesRec l = r;
  memset(&l.row.n, 0, sizeof l.row.n); memset(&l.row.off, 0, sizeof l.row.off);
  gbpl_learn_set(&l, GBSYNTH_TABLE, GBSYNTH_BANK);
  gbpl_put(&want, 1u, &l);
  chk(who, "the new file holds both halves", want.count == 1u && gbpl_has_row(&want.rec[0]) && want.rec[0].row.off[0] == 0x1234u &&
      want.rec[0].learn[4] == GBSYNTH_BANK);
  gbplaces_session_reset(); sf_remount_session_reset();
  gbplaces_done(1u, &old, GBPL_PUT);
  f_close(&s_fil);
  fx_remount();
  rd_snapshot();

  const GblRom rom = { fil_read, &s_fil, &s_fil, "/syn.gb" };
  RomGbLearn rl;
  int points = 0, lost = 0, dead = 0, mix = 0, open_write = 0, no_save = 0, ran_clean = 0;
  for (long k = 0; k < 60; k++) {
    fx_knobs_off(); rd_restore(); fx_remount();
    gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
    chk(who, "open", f_open(&s_fil, "/syn.gb", FA_READ) == FR_OK);
    if (how) rd_fail_at = k; else rd_cut_sectors = k;
    g_lines = 0; g_last[0] = 0;
    const unsigned long w = rd_writes;
    g_rom_open_at_ask = -1;
    const bool ok = gblearn_open(&rl, 1u, r.row.hash, GBSYNTH_SIZE, &rom, s_scr_learn, sizeof s_scr_learn, true);
    const bool said = !strcmp(g_last, "places: saved");
    if (!ok || rl.table_off != GBSYNTH_TABLE || rl.data_bank != GBSYNTH_BANK) lost++;
    if (ok && !syn_reads()) dead++;
    if (g_rom_open_at_ask != 0) open_write++;
    fx_knobs_off();
    if (ok) f_close(&s_fil);
    fx_remount();
    gbplaces_read(1u, &s_got);
    if (!good(&s_got, &old) && !good(&s_got, &want) && gbpl_ok(&s_got, 1u)) mix++;
    if (said && !good(&s_got, &want)) mix++;
    if (!fx_holds("/Red.sav", sav, sizeof sav, scr)) no_save++;
    points++;
    if (said) ran_clean++;
    if (rd_writes - w < (unsigned long)k || k > 40) break;
  }
  fx_knobs_off();
  gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
  chk(who, "points were tried and the last run saved", points > 4 && ran_clean > 0);
  chk(who, "the table opens at every point", lost == 0);
  chk(who, "the ROM file reads again", dead == 0);
  chk(who, "the ROM file is closed at the write", open_write == 0);
  chk(who, "the old file or the new one, whole", mix == 0);
  chk(who, "the save still reads", no_save == 0);

  /* a file that does not open again is said so, and the open fails */
  fx_knobs_off(); rd_restore(); fx_remount();
  gbplaces_session_reset(); sf_remount_session_reset();
  chk(who, "open", f_open(&s_fil, "/syn.gb", FA_READ) == FR_OK);
  const GblRom gone = { fil_read, &s_fil, &s_fil, "/gone.gb" };
  g_lines = 0; g_last[0] = 0;
  chk(who, "a ROM that does not open again: no table",
      !gblearn_open(&rl, 1u, r.row.hash, GBSYNTH_SIZE, &gone, s_scr_learn, sizeof s_scr_learn, true));
  chk(who, "... one line says it", !strcmp(g_last, "places: the rom did not open again") && g_lines == 2);
  chk(who, "... and the file is closed", s_fil.obj.fs == NULL);
}

/* The files that lie beside the write, and the user's save. `dir`: /PokeDNA was there before. */
static unsigned char s_nb[4][5000];
static const char* const k_nb[4] = { "/PokeDNA/icons.bin", "/PokeDNA/pokedna.log", "/PokeDNA/a long neighbour name.dat",
                                     "/Red.sav.bak" };

static unsigned nb_len(int i) { return 1000u + 900u * (unsigned)i; }

static void neighbours_put(const char* who, int fi, int dir) {
  chk(who, "a volume", fx_fresh(fi));
  sf_set_volume(&fx_fs);
  gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
  if (dir) f_mkdir("/PokeDNA");
  int ok = rom_put();
  for (int i = 0; i < 4; i++) {
    for (unsigned b = 0; b < sizeof s_nb[i]; b++) s_nb[i][b] = (unsigned char)(b * 3u + (unsigned)i);
    if (dir || i == 3) ok &= fx_wr(k_nb[i], s_nb[i], nb_len(i));
  }
  chk(who, "the neighbours", ok);
}

static int neighbours_whole(int dir) {
  static unsigned char tmp[5001];
  int ok = rom_reads();
  for (int i = 0; i < 4; i++)
    if (dir || i == 3) ok &= fx_holds(k_nb[i], s_nb[i], nb_len(i), tmp);
  return ok;
}

/* /PokeDNA there or not, a first file or a replaced one; with a replaced one, left-over .tmp and .wip of other content. */
static void cut_neighbours(int fi, int dir, int replace, int torn) {
  char who[80];
  snprintf(who, sizeof who, "%s dir%d rep%d %s cut", fx_name[fi], dir, replace, torn ? "torn" : "clean");
  neighbours_put(who, fi, dir);
  memset(&s_old, 0, sizeof s_old); make(&s_old, 1u, 1u);
  s_new = s_old; make(&s_new, 1u, 2u);
  if (replace) {
    gbplaces_done(1u, &s_old, GBPL_PUT);
    chk(who, "left-overs", fx_wr(P1 ".tmp", s_nb[0], sizeof(GbPlaces)) && fx_wr(P1 ".wip", s_nb[1], 100u));
  }
  fx_remount();
  rd_snapshot();
  int points = 0, harm = 0, mix = 0, lost = 0;
  for (long k = 0; k < 60; k++) {
    fx_knobs_off(); rd_restore(); fx_remount();
    gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
    rd_cut_sectors = k;
    rd_cut_torn = torn ? 200 : 0;
    gbplaces_done(1u, &s_new, GBPL_PUT);
    if (!rd_cut_fired) break;
    points++;
    fx_knobs_off(); fx_remount();   /* the next start */
    gbplaces_session_reset(); sf_alias_heal_session_reset(); sf_remount_session_reset();
    if (!neighbours_whole(dir)) harm++;
    gbplaces_read(1u, &s_got);
    if (gbpl_ok(&s_got, 1u) && !good(&s_got, &s_new) && !(replace && good(&s_got, &s_old))) mix++;
    gbplaces_done(1u, &s_new, GBPL_PUT);
    fx_remount();
    gbplaces_read(1u, &s_got);
    if (!good(&s_got, &s_new)) lost++;
    if (!neighbours_whole(dir)) harm++;
  }
  chk(who, "points were tried", points > 4);
  chk(who, "no neighbour is harmed", harm == 0);
  chk(who, "never a mix", mix == 0);
  chk(who, "the next write lands", lost == 0);
}

static void full_card(int fi, int dir, int replace) {
  char who[80];
  snprintf(who, sizeof who, "%s dir%d rep%d full card", fx_name[fi], dir, replace);
  neighbours_put(who, fi, dir);
  memset(&s_old, 0, sizeof s_old); make(&s_old, 1u, 1u);
  s_new = s_old; make(&s_new, 1u, 2u);
  if (replace) gbplaces_done(1u, &s_old, GBPL_PUT);
  FIL z;
  UINT w = 0;
  chk(who, "a filler", f_open(&z, "/full", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK);
  for (;;)
    if (f_write(&z, s_rom, 65536u, &w) != FR_OK || w < 65536u) break;
  f_close(&z);
  g_lines = 0;
  g_last[0] = 0;
  gbplaces_done(1u, &s_new, GBPL_PUT);
  const bool said = !strcmp(g_last, "places: saved");
  chk(who, "one line", g_lines == 1 && (said || !strcmp(g_last, "places: not saved")));
  chk(who, "the ROM reads with no restart", rom_reads());
  fx_remount();
  gbplaces_read(1u, &s_got);
  chk(who, "\"saved\" and the file agree", said == good(&s_got, &s_new));
  chk(who, "not saved: the old file or none", said || (replace ? good(&s_got, &s_old) || good(&s_got, &s_zero) : good(&s_got, &s_zero)));
  chk(who, "the neighbours are whole", neighbours_whole(dir));
  chk(who, "no cross-link", fx_xcheck("full").errors == 0);
}

int main(void) {
  for (int fi = 0; fi < FX_NFMT; fi++) {
    names_and_lengths(fi);
    no_right(fi);
    gbplaces_session_reset();
    for (int replace = 0; replace < 2; replace++) card_stops(fi, replace);
    for (int how = 0; how < 2; how++) learn_stops(fi, how);
    for (int replace = 0; replace < 2; replace++)
      for (int fault = 0; fault < NFAULT; fault++) sweep(fi, replace, fault);
    for (int dir = 0; dir < 2; dir++)
      for (int replace = 0; replace <= dir; replace++) {   /* no folder, no file to replace */
        for (int torn = 0; torn < 2; torn++) cut_neighbours(fi, dir, replace, torn);
        full_card(fi, dir, replace);
      }
  }
  printf("host_gbplaces_card: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

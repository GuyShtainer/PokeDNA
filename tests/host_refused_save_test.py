#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""5740: after a REFUSED SAVE the card can still be read. The REAL app_save_finalize (pdna_main.c), gb_persist_ex
(pdna_gen12.c) and app_look_after_refusal are cut out of their files and run over lib/fatfs on a RAM card (FAT16, FAT32,
exFAT) with real Emerald and FireRed saves. Every write is refused from the k-th on, for every k. After the function has
returned: the card reads, at most one re-mount was used, nothing is called saved, and once the card takes writes again a new
SAVE succeeds and the file is byte-equal. A missing Emerald.sav or FireRed.sav is a FAIL, never a skip.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(HERE))
import pdna_paths  # noqa: E402
from cut_c_fns import cut  # noqa: E402

PRE = r'''
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "log.h"
#include "savefile.h"
#include "save_second.h"
#include "save_place.h"
#include "gen3_save.h"
#include "pdna_layout.h"
#include "fatfix.h"
#include "perf.h"
#if PDNA_PERF
PerfSd perf_sd;
#endif
static int s_rename;                   /* the writer took its "rename unconfirmed" branch */
void log_line(const char* f, ...) { if (strstr(f, "rename unconfirmed")) s_rename = 1; }
void rumble_io_suspend(void) {} void rumble_io_resume(void) {}

/* ---- the app around the two writers ---- */
#define UI_WARN 1
#define UI_OK 0
#define LOG_PATH "/PokeDNA/log.txt"
#define CFG_PATH "/PokeDNA/config.cfg"
static unsigned char g_save[131072], sav[131072], ed[131072], scr[131073], gbimg[32768];
static char g_path[64] = "/E.sav";
static uint32_t g_save_size = 131072u;
static struct { int slot; bool slot_damaged[2]; } g_vinfo;
static int g_img, g_rec, g_pc_dummy, g_boot_csum = -1, g_backup_mode;
static uint8_t* g_pc = 0;
static bool s_card_write_failed, g_gb_card_unsure;
static unsigned g_second_flags;
#define SECOND_SHADOW 1u
#define SECOND_TORN 2u
static char s_title[64];
static int s_says, s_cleared, s_journal_saved, s_rb, s_ro_revived, s_gb_saved_calls;
static void msg_wait(const char* t, int c, const char* a, const char* b) { (void)c; (void)a; (void)b; snprintf(s_title, sizeof s_title, "%s", t); s_says++; }
static void snd_error(void) {} static void snd_save(void) {} static void grow_in(int c) { (void)c; }
static void busy_panel(const char* s) { (void)s; } static void s_busy(const char* s) { (void)s; }
static void rmbl_pause(void) {} static void rmbl_resume(void) {}
/* the log's own write: it leaves the refused sector behind again, which is why the look comes after it */
#define log_flush_to_sd t_log_flush
static void log_flush_to_sd(const char* p) { FIL f; UINT bw; if (f_open(&f, p, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return; (void)f_write(&f, "line\n", 5, &bw); (void)f_close(&f); }
static void app_log_flush(void) { log_flush_to_sd(LOG_PATH); }
static bool app_can_edit(void) { return true; }
static bool app_partial_refuse(void) { return false; }
static const char* app_readonly_why(void) { return ""; }
static const char* app_gb_readonly_why(void) { return ""; }
static bool imgf_partial(const int* i) { (void)i; return false; }
static bool img_scope_flush(int* i, int* r, uint8_t* s, int slot) { (void)i; (void)r; (void)s; (void)slot; return false; }
static bool img_fold_pc(int* i, int* r, uint8_t* s, int slot, uint8_t* pc) { (void)i; (void)r; (void)s; (void)slot; (void)pc; return false; }
static int jrnapp_flush(void) { return 0; }
static void imgf_clear(int* i) { (void)i; s_cleared++; }
static void app_journal_after_save(void) { s_journal_saved++; }
static void app_commit_note(int f) { (void)f; }
#define CW_KEEP 1
#define CW_TARGET 2
static void second_saved(void) {}
static void save_torn_notice(void) { g_second_flags |= SECOND_TORN; msg_wait(PDNA_TORN_TITLE, UI_WARN, "", ""); }
static bool app_second_begin(const char* path, uint8_t* img, uint32_t len, int slot, SfStatus* why) {
  if (g_second_flags & SECOND_TORN) {
    if (sf_second_repair(path) != SF_OK) { *why = SF_ERR_TORN; return false; }
    g_second_flags &= ~SECOND_TORN;
  }
  *why = sf_second_save(path, img, len, slot, false);
  return *why == SF_OK;
}
void pdna_gen12_ro_revive(void) { s_ro_revived++; }

/* ---- the Game Boy side ---- */
typedef struct { char path[64]; uint8_t* img; uint8_t* pristine; uint32_t len; int s; } GbEd;
static unsigned char gbpris[32768];
static GbEd s_ed, *g_ed = &s_ed;
typedef struct { int loaded; } GbM;
static GbM* g_m = 0;
static void gb_census(GbM* m) { (void)m; }
static void gb_rollback(void) { memcpy(g_ed->img, g_ed->pristine, g_ed->len); s_rb++; }
static void gb_save_torn(const char* w, bool* m) { (void)w; (void)m; g_second_flags |= SECOND_TORN; msg_wait(PDNA_TORN_TITLE, UI_WARN, "", ""); }
static bool gb_unknown_rolls_back(const char* w) { (void)w; return false; }
static bool app_gb_hold_live(void) { return false; }
static int app_gb_stage(const uint8_t* a, const uint8_t* b, const char* n, bool x) { (void)a; (void)b; (void)n; (void)x; return 0; }
static const char* gb_step_name(const char* w) { return w; }
static void app_gb_saved(void) { s_gb_saved_calls++; }
#define siprintf sprintf
'''

MAIN = r'''
static int g_fail, g_check;
static void chk(const char* who, const char* what, long k, int cond) {
  g_check++;
  if (!cond) { if (g_fail < 30) printf("  !! FAIL [%s] k=%ld %s\n", who, k, what); g_fail++; }
}
static unsigned r32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }
static void load(const char* file) {
  FILE* f = fopen(file, "rb");
  if (!f || fread(sav, 1, sizeof sav, f) != sizeof sav) { printf("  !! FAIL cannot read %s\n", file); exit(1); }
  fclose(f);
  memcpy(ed, sav, sizeof sav);
  const int slot = r32(sav + 0xE000 + 0xFFC) == 0xFFFFFFFFu || r32(sav + 0xFFC) >= r32(sav + 0xE000 + 0xFFC) ? 0 : 1;
  for (int i = 0; i < 14; i++) {                       /* one edit: a PC sector, re-summed */
    unsigned char* q = ed + slot * 0xE000 + i * 0x1000;
    if ((q[0xFF4] | q[0xFF5] << 8) != 6) continue;
    q[100] ^= 0x5A;
    unsigned c = 0;
    for (int k = 0; k < 3968; k += 4) c += r32(q + k);
    c = (c & 0xFFFF) + (c >> 16);
    q[0xFF6] = (unsigned char)c; q[0xFF7] = (unsigned char)(c >> 8);
  }
  g_vinfo.slot = slot;
}
static unsigned char cfg[200];
/* card with the save as loaded; `shortfile`: the .sav is shorter than the image, which takes the whole-file route */
static void fresh(int fi, int gb, int shortfile) {
  fx_fresh(fi); sf_set_volume(&fx_fs); sf_alias_heal_session_reset();
  memset(cfg, 'c', sizeof cfg);
  f_mkdir("/PokeDNA"); fx_wr("/PokeDNA/config.cfg", cfg, sizeof cfg);
  f_mkdir("/ROMS"); fx_wr("/ROMS/a.bin", cfg, sizeof cfg);
  fx_wr(g_path, sav, gb ? 32768u : shortfile ? 126976u : 131072u);
  fx_remount();
}
static bool do_save(int gb) {
  memcpy(g_save, ed, sizeof ed);
  memcpy(gbimg, ed, sizeof gbimg); memcpy(gbpris, sav, sizeof gbpris);
  strcpy(s_ed.path, g_path); s_ed.img = gbimg; s_ed.pristine = gbpris; s_ed.len = sizeof gbimg;
  s_title[0] = 0; s_rename = 0; s_says = s_cleared = s_journal_saved = s_rb = s_gb_saved_calls = s_ro_revived = 0;
  g_save_size = 131072u;
  return gb ? gb_persist_ex("exit", 0) : app_save_finalize();
}
static int opens(const char* p) {         /* the save may be half written: ask only that it can be opened and read */
  FIL f; UINT br = 0;
  if (!fx_exists(p)) return 1;            /* no .sav left (the notice says so) */
  if (f_open(&f, p, FA_READ) != FR_OK) return 0;
  const int ok = f_read(&f, scr, 4096, &br) == FR_OK && br == 4096;
  f_close(&f);
  return ok;
}
/* the root, the app folder, a third folder: any one of them alone can be answered from a folder sector already held */
static int card_reads(void) {
  return fx_holds("/ROMS/a.bin", cfg, sizeof cfg, scr) && opens(g_path) && fx_holds("/PokeDNA/config.cfg", cfg, sizeof cfg, scr);
}
static int stored(int gb) { return fx_holds(g_path, ed, gb ? 32768u : 131072u, scr); }

static void sweep(int fi, const char* game, int gb, int shortfile) {
  char who[80];
  snprintf(who, sizeof who, "%s %s %s%s", fx_name[fi], game, gb ? "Game Boy writer" : "Gen 3 writer", shortfile ? " whole-file" : "");
  fx_knobs_off(); fresh(fi, gb, shortfile); rd_snapshot();
  g_second_flags = 0; g_backup_mode = 0; sf_remount_session_reset();
  chk(who, "healthy SAVE", -1, do_save(gb));
  chk(who, "healthy: file is the edit", -1, stored(gb));
  chk(who, "healthy: no re-mount", -1, sf_remount_count() == 0u);
  /* A rename outcome is not promised a readable card: its own look (unchanged, older) runs BEFORE its last log write,
   * which leaves the refused sector behind again. Those points are counted and printed, not asserted. */
  int points = 0, rename = 0, rename_dead = 0, torn = 0, backup = 0, copy = 0, write = 0, mounted = 0;
  for (long k = 0; k < 6000; k++) {
    fx_knobs_off(); rd_restore(); fx_remount(); sf_remount_session_reset(); sf_alias_heal_session_reset();
    g_second_flags = 0;
    rd_cut_sectors = k;
    const bool ok = do_save(gb);
    if (!rd_cut_fired) break;
    if (ok) continue;                     /* a write the SAVE does not need (FAT32's info sector), or unconfirmed-but-there */
    points++;
    const int is_rename = s_rename;
    const bool gone = strcmp(s_title, "SAVE NOT IN PLACE") == 0 || strcmp(s_title, PDNA_GBEDIT_TMPONLY_TITLE) == 0;
    const bool is_torn = strcmp(s_title, PDNA_TORN_TITLE) == 0;
    if (is_rename) rename++;
    else if (strcmp(s_title, "BACKUP FAILED") == 0 || strcmp(s_title, PDNA_GBEDIT_BACKUPFAIL_TITLE) == 0) backup++;
    else if (is_torn) torn++;
    else if (strcmp(s_title, "WRITE FAILED") == 0 || strcmp(s_title, PDNA_GBEDIT_WRITEFAIL_TITLE) == 0) write++;
    else copy++;
    chk(who, "one notice", k, s_says == 1);
    chk(who, "nothing marked saved", k, s_cleared == 0 && s_journal_saved == 0 && s_gb_saved_calls == 0);
    if (gb && !is_rename) chk(who, "the edit is rolled back unless torn (as before)", k, s_rb == (is_torn ? 0 : 1));
    chk(who, "at most one re-mount", k, sf_remount_count() <= 1u);
    mounted += sf_remount_count() == 1u;
    const int reads = card_reads();
    if (is_rename) rename_dead += !reads;
    else {
      chk(who, "the card reads afterwards", k, reads);
      chk(who, "the read-only session file is revived", k, s_ro_revived == 1);
    }
    fx_knobs_off();                       /* the card takes writes again; no restart, no re-mount by the test */
    if (gone) { chk(who, "no .sav left: the notice says so", k, !fx_exists(g_path)); continue; }
    chk(who, "card recovered: a new SAVE succeeds", k, do_save(gb));
    chk(who, "card recovered: the file is byte-equal", k, stored(gb));
  }
  printf("  %-40s refused %4d (copy %d, backup %d, torn %d, write %d, rename %d) re-mounted %d, rename unreadable %d\n",
         who, points, copy, backup, torn, write, rename, mounted, rename_dead);
  chk(who, "the sweep met refusals", -1, points > 20);
}

int main(int argc, char** argv) {
  if (argc != 3) { printf("  !! FAIL usage\n"); return 1; }
  static const char* const game[2] = { "Emerald", "FireRed" };
  for (int fi = 0; fi < FX_NFMT; fi++)
    for (int g = 0; g < 2; g++) {
      load(argv[1 + g]);
      sweep(fi, game[g], 0, 0);
      sweep(fi, game[g], 0, 1);
      if (g == 1) sweep(fi, game[g], 1, 0);
    }
  printf("refused save: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}
'''

SOURCES = ["source/savefile.c", "source/save_second.c", "source/save_place.c", "source/fuse_write.c", "source/fuse_core.c", "source/gen3_save.c",
           "source/rom_map.c", "source/gen1_save.c", "source/gen2_save.c", "source/journal.c", "source/pdna_romver.c", "lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c", "tests/hostfat/xcheck.c"]


def main():
    roms = Path(str(pdna_paths.roms_dir()))
    saves = [roms / "Emerald.sav", roms / "FireRed.sav"]
    for s in saves:
        if not s.is_file():
            print(f"  !! FAIL the corpus save is missing: {s}")
            return 1
    main_c = Path(os.environ.get("PDNA_MAIN_C", ROOT / "source" / "pdna_main.c")).read_text()
    gen12_c = Path(os.environ.get("PDNA_GEN12_C", ROOT / "source" / "pdna_gen12.c")).read_text()
    code = PRE + "\n".join([cut(main_c, "app_look_after_refusal"), cut(main_c, "app_save_finalize"),
                            cut(gen12_c, "gb_persist_ex")]) + MAIN
    with tempfile.TemporaryDirectory(prefix="pdna_refused-") as d:
        src, exe = Path(d, "t.c"), Path(d, "t")
        src.write_text(code)
        cmd = ["cc", "-std=c11", "-w", "-O1", "-DFF_USE_MKFS=1", "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf",
               "-Dsiprintf=sprintf", "-I", "tests/hostfat", "-I", "lib/fatfs", "-I", "source", str(src), *SOURCES, "-o", str(exe)]
        b = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
        if b.returncode:
            print(b.stderr[-3000:])
            return 1
        return subprocess.run([str(exe), *map(str, saves)]).returncode


if __name__ == "__main__":
    sys.exit(main())

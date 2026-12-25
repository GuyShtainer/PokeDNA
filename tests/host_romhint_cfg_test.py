#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_romhint_cfg_test.py -- lane romhint fix2 (A8): a REAL host round trip of config.cfg's code.

Dual-compiles the CFG block of source/pdna_main.c (from `#define CFG_PATH` up to sort_label) on the PC with FatFs, the savefile
verified-write, rumble and the app globals stubbed over an in-memory file, then asserts:
  1. the first-launch welcome's cfg_save_ex("romask","1") adds EXACTLY the line `romask=1` and nothing else;
  2. a config holding EVERY key (non-default values, incl. rstr/rdur and sprite-era lines) is byte-identical after cfg_load + cfg_save;
  3. an answered card stays answered across an unrelated cfg_save;
  5. (B574) a refused write is followed by one look for the bytes (that re-mounts the card); after two re-mounts nothing is written;
  4. romask=0 / empty / no value / malformed / an absent file all read UNANSWERED (and never get written back as answered).
It then recompiles MUTANTS of the extracted block and requires each to FAIL the harness (M3 inverted rom_welcome_asked, M4 the old-key harvest
forced false, M9 the pre-fix cfg_load that ignored rstr/rdur). A mutant that still passes is a defect. Needs a C compiler (`cc`); skips if none.
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"

PRE = r'''
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>
#include "sprite_era.h"
#define PATH_MAX 256
#define GB_ROM_PATH_MAX 128
#define PDNA_DIR "/PokeDNA"
#define APP_ROM_SLOTS 5
#define HIST_CAP_SHIFT 24u
#define sniprintf snprintf
#define siprintf sprintf
typedef enum { PK_RS = 0, PK_EMERALD, PK_FRLG } PkGame;
enum { PDNA_GEN1 = 1, PDNA_GEN2 = 2 };
enum { ANIM_BOX, ANIM_PARTY, ANIM_DEX, ANIM_DAYCARE, ANIM_SUMMARY, ANIM_COUNT };
typedef enum { SORT_NAME = 0, SORT_SIZE = 1, SORT_DATE = 2 } BrSortKey;
typedef unsigned UINT;
typedef enum { FR_OK = 0, FR_NO_FILE = 4 } FRESULT;
typedef struct { int pos; } FIL;
typedef struct { int x; } DIR;
#define FA_READ 1
typedef enum { SF_OK = 0, SF_FAIL } SfStatus;

static char mem_file[4096]; static int mem_len = 0; static bool mem_exists = false;
static BrSortKey g_sort = SORT_NAME; static bool g_sortrev, g_show_all, g_show_hidden, g_yard_visitors, g_rom_art_off;
static int g_backup_mode, g_pc_last_box, gb_scale_mode;
static unsigned g_anim_mask = 0x0Bu;
static char g_cwd[PATH_MAX] = "/";
static char g_rom_path[APP_ROM_SLOTS][GB_ROM_PATH_MAX];
static SeSetting g_era;
static unsigned s_mask = 0, s_str = 3, s_dur = 3;
static unsigned rmbl_get_mask(void) { return s_mask; }
static void rmbl_set_mask(unsigned m) { s_mask = m; }
static int rmbl_get_strength(void) { return (int)s_str; }
static void rmbl_set_strength(int l) { s_str = l < 1 ? 1 : (l > 5 ? 5 : l); }
static int rmbl_get_duration(void) { return (int)s_dur; }
static void rmbl_set_duration(int l) { s_dur = l < 1 ? 1 : (l > 5 ? 5 : l); }
static void rmbl_pause(void) {} static void rmbl_resume(void) {}
static bool app_can_edit(void) { return true; }
static int gb_gen_slot(uint8_t g) { return g == PDNA_GEN1 ? 3 : g == PDNA_GEN2 ? 4 : -1; }
static bool app_rom_path_set(PkGame g, const char* p) { if (strlen(p) >= GB_ROM_PATH_MAX) return false; strcpy(g_rom_path[(int)g], p); return true; }
static bool app_gb_rom_path_set(uint8_t g, const char* p) { if (strlen(p) >= GB_ROM_PATH_MAX) return false; strcpy(g_rom_path[gb_gen_slot(g)], p); return true; }
static int n_log = 0;
static void log_line(const char* f, ...) { (void)f; n_log++; }
static const char* sf_status_str(SfStatus s) { (void)s; return "x"; }
static bool w_refuse = false; static int n_write = 0, n_look = 0; static unsigned n_remount = 0;
static unsigned sf_remount_count(void) { return n_remount; }
static int n_rev = 0; static void pdna_gen12_ro_revive(void) { n_rev++; }
static int sf_where_are_the_bytes(const char* path, const uint8_t* d, uint32_t n) { (void)path; (void)d; (void)n; n_look++; return 0; }
static SfStatus sf_write_verified(const char* path, const uint8_t* d, uint32_t n) {
  (void)path; n_write++; if (w_refuse) return SF_FAIL; if (n >= sizeof mem_file) return SF_FAIL; memcpy(mem_file, d, n); mem_len = (int)n; mem_exists = true; return SF_OK; }
static FRESULT f_open(FIL* f, const char* p, int m) { (void)p; (void)m; if (!mem_exists) return FR_NO_FILE; f->pos = 0; return FR_OK; }
static FRESULT f_read(FIL* f, void* b, UINT n, UINT* br) { int left = mem_len - f->pos; UINT k = (UINT)(left < (int)n ? left : (int)n); memcpy(b, mem_file + f->pos, k); f->pos += (int)k; *br = k; return FR_OK; }
static void f_close(FIL* f) { (void)f; }
static FRESULT f_opendir(DIR* d, const char* p) { (void)d; (void)p; return FR_OK; }
static void f_closedir(DIR* d) { (void)d; }
'''

DRV = r'''
static int fails = 0;
#define CHK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)
static void reset(void) {
  g_sort = SORT_NAME; g_sortrev = g_show_all = g_show_hidden = g_yard_visitors = g_rom_art_off = false;
  g_backup_mode = g_pc_last_box = gb_scale_mode = 0; g_anim_mask = 0x0Bu; strcpy(g_cwd, "/");
  memset(g_rom_path, 0, sizeof g_rom_path); memset(&g_era, 0, sizeof g_era); s_mask = 0; s_str = s_dur = 3;
  mem_exists = false; mem_len = 0; memset(mem_file, 0, sizeof mem_file);
}
static void put(const char* t) { size_t n = strlen(t); memcpy(mem_file, t, n); mem_len = (int)n; mem_exists = true; }
static bool asked_with(const char* t) { reset(); put(t); return rom_welcome_asked(); }


/* P470-FF1 byte pins: the exact config.cfg bytes cfg_save_ex writes, per active_key x global state. The Python side owns the
 * literals (PINS) and compares; this side only stages each case and dumps the file between @@CASE / @@END markers. */
static void build_full(char* full, size_t cap) {
  SeSetting e; memset(&e, 0, sizeof e);
  se_config_apply(&e, "era_em_party", "rs"); se_config_apply(&e, "era_g1_sum", "g2"); se_config_apply(&e, "era_fr_bank", "em");
  char eras[512]; bool tr = false; int en = se_config_write(&e, eras, (int)sizeof eras, &tr); eras[en] = 0;
  snprintf(full, cap,
    "dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=%u\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\n"
    "romask=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\n"
    "romgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\n%s", (1u << 24) | 5u, eras);
}
static void dump_case(const char* name) {
  printf("@@CASE %s\n", name); fwrite(mem_file, 1, (size_t)mem_len, stdout); printf("@@END\n");
}
/* state D = compiled defaults, no file; state F = every key non-default, loaded from a real file (cfg_load), old dir keys harvested. */
static void stage(int full_state) {
  reset();
  if (full_state) { char full[2048]; build_full(full, sizeof full); put(full); cfg_load(); }
}
static void pin_cases(void) {
  static const char* const keys[6] = { NULL, "dir_rom", "dir_gb", "dir_gbsav", "romask", "icdecl" };
  static const char* const vals[6] = { NULL, "/NewRom", "/NewGb", "/NewGbSav", "1", "1" };
  static const char* const lab[6] = { "null", "dir_rom", "dir_gb", "dir_gbsav", "romask", "icdecl" };
  for (int st = 0; st < 2; st++)
    for (int k = 0; k < 6; k++) {
      char nm[64]; snprintf(nm, sizeof nm, "%c.%s", st ? 'F' : 'D', lab[k]);
      stage(st); cfg_save_ex(keys[k], vals[k], NULL); dump_case(nm);
    }
  stage(0); cfg_save_ex(NULL, NULL, "/SavDir"); dump_case("D.null.dirval");
  stage(0); cfg_save_ex("dir_rom", "/NewRom", "/SavDir"); dump_case("D.dir_rom.dirval");
  stage(1); cfg_save_ex("dir_gb", "/NewGb", "/SavDir"); dump_case("F.dir_gb.dirval");
  stage(1); cfg_save_ex("romask", "0", NULL); dump_case("F.romask0");
  stage(1); cfg_save_ex("icdecl", "0", NULL); dump_case("F.icdecl0");
  stage(1); cfg_save_ex("dir_rom", "", NULL); dump_case("F.dir_rom_empty");
}

int main(void) {
  /* 1. welcome adds ONLY romask=1 */
  reset(); cfg_save();
  char before[4096]; int blen = mem_len; memcpy(before, mem_file, (size_t)mem_len); before[blen] = 0;
  CHK(!rom_welcome_asked(), "fresh default config reads unanswered");
  CHK(strstr(before, "romask") == NULL, "a default config has no romask key (old files stay byte-identical)");
  cfg_save_ex("romask", "1", NULL);
  char after[4096]; memcpy(after, mem_file, (size_t)mem_len); after[mem_len] = 0;
  CHK(rom_welcome_asked(), "after the welcome the key reads answered");
  { char* at = strstr(after, "romask=1\n"); CHK(at != NULL, "romask=1 line present");
    if (at) { char rest[4096]; size_t pre = (size_t)(at - after); memcpy(rest, after, pre); strcpy(rest + pre, at + 9);
      CHK(strcmp(rest, before) == 0, "the welcome adds ONLY romask=1 (everything else byte-identical)"); } }
  /* 3. answered card stays answered across an unrelated save */
  g_backup_mode = 2; g_yard_visitors = true; cfg_save();
  CHK(rom_welcome_asked(), "answered card stays answered across an unrelated cfg_save");
  CHK(strstr(mem_file, "romask=1\n") != NULL, "romask=1 survives in the file");
  /* 4. unanswered readings */
  CHK(!asked_with("romask=0\n"), "romask=0 is unanswered");
  CHK(!asked_with(""), "empty file is unanswered");
  CHK(!asked_with("romask=\n"), "romask= (no value) is unanswered");
  CHK(!asked_with("romask\n"), "romask (no =) is unanswered");
  CHK(!asked_with("romask=x\n"), "romask=x is unanswered");
  CHK(!asked_with("xromask=1\n"), "xromask=1 is not our key");
  CHK(asked_with("dir=/\nromask=1\n"), "romask=1 after other keys reads answered");
  reset(); CHK(!rom_welcome_asked(), "absent file is unanswered");
  reset(); put("romask=0\nanim=3\n"); cfg_load(); cfg_save();
  CHK(strstr(mem_file, "romask") == NULL, "romask=0 is never written back as answered");
  /* 2. every key, non-default, byte-identical through cfg_load + cfg_save */
  reset();
  /* era lines come from the real sprite_era code so the expected text cannot drift from it */
  SeSetting e; memset(&e, 0, sizeof e);
  CHK(se_config_apply(&e, "era_em_party", "rs") && se_config_apply(&e, "era_g1_sum", "g2") && se_config_apply(&e, "era_fr_bank", "em"), "era keys apply");
  char eras[512]; bool tr = false; int en = se_config_write(&e, eras, (int)sizeof eras, &tr); eras[en] = 0;
  CHK(en > 0 && !tr, "era lines written");
  char full[2048];
  snprintf(full, sizeof full,
    "dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=%u\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\n"
    "romask=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\n"
    "romgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\n%s", (1u << 24) | 5u, eras);
  reset(); put(full);
  /* dir_* keys are harvested from the file by cfg_save_ex itself; the rest is applied by cfg_load */
  cfg_load();
  CHK(s_str == 4 && s_dur == 2, "cfg_load applies rstr/rdur (rumble strength 4, duration 2)");
  cfg_save();
  { char got[4096]; memcpy(got, mem_file, (size_t)mem_len); got[mem_len] = 0;
    if (strcmp(got, full) != 0) { printf("--- expected ---\n%s--- got ---\n%s", full, got); }
    CHK(strcmp(got, full) == 0, "a config holding EVERY key round-trips byte-identical through cfg_load + cfg_save"); }
  /* rstr/rdur edge: out-of-range clamps, never crashes */
  reset(); put("rstr=99\nrdur=0\n"); cfg_load(); CHK(s_str == 5 && s_dur == 1, "rstr=99 clamps to 5, rdur=0 to 1");
  /* 5. B574: the card refuses the write */
  reset(); n_write = n_look = n_rev = 0; cfg_save(); CHK(n_write == 1 && n_look == 0 && n_rev == 0, "an accepted write looks for nothing");
  n_write = n_look = n_rev = 0; w_refuse = true; n_remount = 1; cfg_save(); CHK(n_write == 1 && n_look == 1 && n_rev == 1, "a refused write is followed by one look for the bytes and the revive");
  n_write = n_look = 0; n_remount = 2; cfg_save(); CHK(n_write == 0 && n_look == 0, "after two re-mounts the settings write leaves the card alone");
  w_refuse = false; n_remount = 0;
  printf(fails ? "RESULT: %d FAILED\n" : "RESULT: ALL PASS\n", fails);
  pin_cases();
  return fails ? 1 : 0;
}
'''


# P470-FF1 step 1: exact config.cfg bytes per (global state x active_key), taken from the UNSPLIT cfg_save_ex at affd0e7c.
# D = defaults, no file; F = every key non-default (3 Gen-3 ROM paths, romgb1/2, sprite-era lines) loaded from a file.
PINS = {
    'D.null':
        'dir=/\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\n',
    'D.dir_rom':
        'dir=/\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\ndir_rom=/NewRom\n',
    'D.dir_gb':
        'dir=/\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\ndir_gb=/NewGb\n',
    'D.dir_gbsav':
        'dir=/\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\ndir_gbsav=/NewGbSav\n',
    'D.romask':
        'dir=/\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\nromask=1\n',
    'D.icdecl':
        'dir=/\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\nicdecl=1\n',
    'F.null':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.dir_rom':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/NewRom\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.dir_gb':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/Roms\ndir_gb=/NewGb\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.dir_gbsav':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/NewGbSav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.romask':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.icdecl':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\nicdecl=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'D.null.dirval':
        'dir=/SavDir\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\n',
    'D.dir_rom.dirval':
        'dir=/SavDir\nsort=0\nrev=0\nall=0\nhidden=0\nanim=11\nrumble=0\nrstr=3\nrdur=3\npcbox=0\nyard=0\nbak=0\nromoff=0\ngbscale=0\ndir_rom=/NewRom\n',
    'F.dir_gb.dirval':
        'dir=/SavDir\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/Roms\ndir_gb=/NewGb\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.romask0':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.icdecl0':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_rom=/Roms\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
    'F.dir_rom_empty':
        'dir=/Saves/Gen3\nsort=2\nrev=1\nall=1\nhidden=1\nanim=16777221\nrumble=21\nrstr=4\nrdur=2\npcbox=7\nyard=1\nbak=2\nromoff=1\ngbscale=1\nromask=1\ndir_gb=/GB\ndir_gbsav=/GBsav\nromrs=/Roms/Ruby.gba\nromem=/Roms/Emerald.gba\nromfr=/Roms/FireRed.gba\nromgb1=/GB/Red.gb\nromgb2=/GB/Crystal.gbc\nera_em_party=rs\nera_fr_bank=em\nera_g1_sum=g2\n',
}


def pin_failures(stdout):
    got = dict(re.findall(r"@@CASE (\S+)\n(.*?)@@END\n", stdout, re.S))
    bad = []
    for name, want in PINS.items():
        if name not in got:
            bad.append(f"byte pin {name}: case missing from the harness output")
        elif got[name] != want:
            bad.append(f"byte pin {name}: config.cfg bytes differ (got {got[name]!r})")
    for name in got:
        if name not in PINS:
            bad.append(f"byte pin {name}: harness case has no pinned literal")
    return bad


def extract():
    t = (SRC / "pdna_main.c").read_text(encoding="utf-8")
    i = t.index("#define CFG_PATH")
    j = t.index("static const char* sort_label(void)")
    return t[i:j]


def build_run(block, tmp, tag):
    c = tmp / f"cfg_{tag}.c"
    c.write_text(PRE + block + DRV, encoding="utf-8")
    exe = tmp / f"cfg_{tag}"
    cc = subprocess.run(["cc", "-std=gnu11", "-w", "-O0", "-I", str(SRC), str(c), str(SRC / "sprite_era.c"), "-o", str(exe)],
                        capture_output=True, text=True)
    if cc.returncode != 0:
        return None, cc.stderr[-1500:]
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
    return r, ""


def main():
    if not shutil.which("cc"):
        print("host_romhint_cfg_test: SKIP (no cc)")
        return 0
    blk = extract()
    mutants = {}
    m3 = blk.replace("&& v[0] == '1';", "&& v[0] != '1';", 1)
    mutants["M3 rom_welcome_asked inverted"] = m3
    key = "*romask = find_key_in_text(buf, br, \"romask\", ask, (int)sizeof ask) && ask[0] == '1';"
    mutants["M4 old-key harvest forces *romask=false"] = blk.replace(key, key + "\n  *romask = false;", 1)
    mutants["M9 cfg_load ignores rstr/rdur (the pre-fix parser)"] = re.sub(
        r'      else if \(!strcmp\(k, "rstr"\)\).*\n      else if \(!strcmp\(k, "rdur"\)\).*\n', "", blk, count=1)
    look = "(void)sf_where_are_the_bytes("
    mutants["B574a no look for the bytes after a refused write"] = blk.replace(look, "if (0) (void)sf_where_are_the_bytes(", 1)
    mutants["B574c no revive after that look"] = blk.replace("pdna_gen12_ro_revive();", "", 1)
    mutants["B574b the settings may take the last re-mount"] = blk.replace("sf_remount_count() >= 2u", "sf_remount_count() >= 3u", 1)
    fails = []
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        r, err = build_run(blk, tmp, "real")
        if r is None:
            print("host_romhint_cfg_test: the extracted CFG block did not compile:\n" + err); return 1
        print(r.stdout.split("@@CASE")[0].strip())
        if r.returncode != 0 or "ALL PASS" not in r.stdout:
            fails.append("real source: harness not green")
        fails.extend(pin_failures(r.stdout))
        print(f"  byte pins: {len(PINS)} cases compared, {sum(1 for f in fails if f.startswith('byte pin'))} differ")
        for name, mb in mutants.items():
            if mb == blk:
                fails.append("mutant is a no-op: " + name); continue
            rm, e2 = build_run(mb, tmp, re.sub(r"\W", "_", name)[:12])
            if rm is None:
                fails.append(f"mutant did not compile ({name}): {e2}"); continue
            red = [l for l in rm.stdout.splitlines() if l.startswith("FAIL")]
            if rm.returncode == 0 and not pin_failures(rm.stdout):
                fails.append("harness stays GREEN on mutant: " + name)
            else:
                print(f"  RED on {name}: {len(red)} failing check(s), e.g. {red[0] if red else rm.stdout.strip().splitlines()[-1]}")
    if fails:
        for f in fails: print("FAIL:", f)
        return 1
    print("host_romhint_cfg_test: harness green on source and red on every mutant")
    return 0


if __name__ == "__main__":
    sys.exit(main())

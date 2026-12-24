#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B542b sites pin: the Gen-1 map asks which game the save is from (once per save, kept in the transfer's .og file),
explains how to tell on "I don't know", and the info page's SEL changes it.

Pins:
  * gb12_game_set writes the file only under app_can_edit() (the cache always); gb12_game_get checks the fingerprint;
  * the picker's default row is the stored game, else the file name's game, else "I DON'T KNOW";
  * gbmap1_game_ask: skips a detector-sure Yellow save, skips a fused OK arm, stores nothing on B, shows the three screens on 0;
  * the SD want maps 0/-1 to GBRT_GEN1_ANY; the fused want never does;
  * pdna_gbmap_gen1 asks once before the visit loop and again on GBMAPINFO_GAME; the info page offers SEL only when `game`;
  * a C run: gb_game_from_name (5 name shapes) and the GEN1_ANY class (RO, RO, WRONG).
Usage: host_b542b_sites_test.py [gbmap.c [gen12.c [gb_romtitle.c]]]   |   --mutants   runs every mutant on a scratch copy (each must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
args = [a for a in sys.argv[1:] if not a.startswith("--")]
PM = Path(args[0]) if args else SRC / "pdna_gbmap.c"
PG = Path(args[1]) if len(args) > 1 else SRC / "pdna_gen12.c"
PR = Path(args[2]) if len(args) > 2 else SRC / "gb_romtitle.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def strip(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return strip(m.group(0)) if m else ""


def squash(s):
    return re.sub(r"\s+", " ", s)


C = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "gb_romtitle.h"
typedef struct { uint8_t rom[0x200]; uint32_t n; } R;
static bool rd(void* c, uint32_t off, void* d, uint32_t len) { R* r = c; if (off + len > r->n) return false; memcpy(d, r->rom + off, len); return true; }
static int bad;
static void ex(const char* nm, int got, int want) { if (got != want) { printf("MISMATCH %s got %d want %d\n", nm, got, want); bad++; } }
static void mk(R* r, const char* t, int n) { memset(r, 0, sizeof *r); r->n = 0x200; memcpy(r->rom + 0x134, t, n); }
int main(void) {
  R r;
  ex("n1", gb_game_from_name("/GBA/Pokemon/Red.sav"), 1);
  ex("n2", gb_game_from_name("Pokemon Blue.SAV"), 2);
  ex("n3", gb_game_from_name("yellow.sav"), 3);
  ex("n4", gb_game_from_name("/red/save.sav"), 0);
  ex("n5", gb_game_from_name("save.sav"), 0);
  ex("n6", gb_game_from_name(0), 0);
  ex("e1 Restored", gb_game_from_name("Pokemon (Restored).sav"), 0);
  ex("e2 Shared", gb_game_from_name("Shared.sav"), 0);
  ex("e3 Fred", gb_game_from_name("Fred.sav"), 0);
  ex("e4 Altered", gb_game_from_name("Pokemon - Altered.sav"), 0);
  ex("e5 ordered", gb_game_from_name("my_game_ordered.sav"), 0);
  ex("e6 Bluetooth", gb_game_from_name("Pokemon_Gen1_Bluetooth.sav"), 0);
  ex("e7 PokemonBlue", gb_game_from_name("PokemonBlue.sav"), 2);
  ex("e8 Pokemon_Red", gb_game_from_name("Pokemon_Red_v2.sav"), 1);
  ex("e9 Red2", gb_game_from_name("Red2.sav"), 1);
  ex("e10 YELLOW", gb_game_from_name("POKEMON YELLOW.SAV"), 3);
  mk(&r, "POKEMON RED", 11);        ex("a1 red/any", gb_romtitle_gen1_class(rd, &r, GBRT_GEN1_ANY), GB1RC_RO);
  mk(&r, "POKEMON YELLOW", 14);     ex("a2 yellow/any", gb_romtitle_gen1_class(rd, &r, GBRT_GEN1_ANY), GB1RC_RO);
  mk(&r, "POKEMON_GLDAAUE", 15);    ex("a3 gold/any", gb_romtitle_gen1_class(rd, &r, GBRT_GEN1_ANY), GB1RC_WRONG);
  ex("a4 any never matches", gb_romtitle_matches(rd, &r, GBRT_GEN1_ANY), 0);
  mk(&r, "POKEMON RED", 11);        ex("a5 any matches nothing", gb_romtitle_matches(rd, &r, GBRT_GEN1_ANY), 0);
  printf(bad ? "C FAIL\n" : "C OK\n");
  return bad;
}
'''


def main():
    t = strip(PM.read_text())
    tg = strip(PG.read_text())
    ti = strip((SRC / "pdna_gbmapinfo.c").read_text())
    s_set = squash(body("gb12_game_set", tg))
    check("if (!app_can_edit()) return true;" in s_set and s_set.find("app_can_edit()") < s_set.find("f_mkdir(") < s_set.find("sf_write_verified("),
          "(a) gb12_game_set writes the file only under app_can_edit(); the cache is set first")
    check(s_set.find("s_gm.set = true") < s_set.find("app_can_edit()"), "the cache is updated before the write gate")
    s_get = squash(body("gb12_game_get", tg))
    check("stored == fp" in s_get and "buf[0] <= BC_ORIGIN_YELLOW" in s_get and "len >= 6 && buf[5] == GB_GAME_MAP_MARK" in s_get, "(f) gb12_game_get tests the fingerprint, the value, the length and the map's mark")
    s_set6 = s_set
    check("b[5] = GB_GAME_MAP_MARK;" in s_set6 and "uint8_t b[6];" in s_set6 and "#define GB_GAME_MAP_MARK 0x4Du" in tg, "(A) gb12_game_set writes 6 bytes ending in the map mark")
    check("sf_write_verified(path, b, sizeof b)" in s_set and "sf_read_full(path, buf, sizeof buf, &len)" in s_get,
          "(A) the map writes and reads the whole 6-byte record (sizeof, never a literal 5)")
    check("s_gm.fp == fp" in s_get and "s_gm.key == key" in s_get, "the cache is matched on key and fingerprint")
    check("int v = -1;" in s_get and "if (!g_m || !sp) return -1;" in s_get, "(D) absent / unreadable / no mount = never asked (-1), never editable")
    check("static EWRAM_BSS GbGameMemo s_gm;" in tg and "typedef struct { uint32_t key; uint32_t fp; int8_t v; bool set; } GbGameMemo;" in tg, "(C) s_gm is a typedef'd struct with EWRAM_BSS before the name (not on the type)")
    check("v > BC_ORIGIN_YELLOW" in s_set, "(D) gb12_game_set refuses a value above 3")
    pk = squash(body("gb12_pick_gen1_game", tg))
    check("PDNA_GB1GAME_DONTKNOW" in pk and "gb_game_from_name(gb_game_path())" in pk and ": 3;" in pk and "(g >= 1 && g <= 3) ? g - 1 : 3" in pk,
          "(g) the picker starts on the stored game, else the name's game, else I DON'T KNOW (row 3)")
    check("gb_pick_origin_rows(names, vals, 4, sel)" in pk and "gb_pick_origin_rows(names, vals, n, sel)" in squash(body("gb_pick_origin", tg)),
          "the transfer picker and the map picker share one draw/key loop")
    i0 = squash(body("gbmap1_info", t))
    w = squash(body("gbmap_want", t))
    check("return (g == 1 || g == 2) ? GBRT_RED_BLUE : GBRT_GEN1_ANY;" in w, "(e) the SD want maps 0 / -1 to GBRT_GEN1_ANY")
    check("if (fused) return (g == 3) ? GBRT_YELLOW : (g == 0) ? GBRT_GEN1_ANY : GBRT_RED_BLUE;" in w, "(B) the fused want returns GEN1_ANY only for a stored 0 (I don't know); never asked = the image's game")
    check("cls == GB1RC_OK && rom.fused && gb12_game_get() < 0) siprintf(out->game_line, \"%s\", PDNA_GBINFO_GAME_BUILTIN)" in i0 and "#define PDNA_GBINFO_GAME_BUILTIN" in (SRC / "pdna_layout.h").read_text(), "(B) a fused OK map never asked says the game is the built-in ROM's")
    o = squash(body("gbmap_rom_open", t))
    check("want = gbmap_want(s, false);" in o and "fwant = gbmap_want(s, true);" in o and "fused_gb_slice_read, &t, fwant)" in o and "gbmap_rom_read, r, want)" in o,
          "each arm is classified against its own want")
    a = squash(body("gbmap1_game_ask", t))
    check("if (!s || gbmap1_is_yellow(s)) return;" in a, "(d) a detector-sure Yellow save is never asked")
    check("if (!force) {" in a and "gb12_game_get() >= 0) return;" in a and "gb_romtitle_gen1_class(fused_gb_slice_read, &t, gbmap_want(s, true)) == GB1RC_OK) return;" in a,
          "(c) not forced: asked once, and never when the fused arm is OK")
    check("v = gb12_pick_gen1_game(force ? gb12_game_get() : -1); if (v < 0) return; (void)gb12_game_set((uint8_t)v);" in a,
          "(b) B stores nothing (return before gb12_game_set)")
    check("if (v != 0) return;" in a and a.count("s_msg(") == 3 and a.find("gb12_game_set") < a.find("PDNA_GB1GAME_HOW_T"), "'I don't know' shows the three screens after storing")
    g = squash(body("pdna_gbmap_gen1", t))
    check(0 <= g.find("gbmap1_game_ask(s, false);") < g.find("for (int visit"), "the first open asks, before the visit loop")
    check("if (ans == GBMAPINFO_GAME) { gbmap1_game_ask(s, true); memset(&vc, 0, sizeof vc); continue; }" in g and g.find("GBMAPINFO_GAME") < g.find("GBMAPINFO_LISTS"), "SEL on the page asks again (forced)")
    check("gbmap1_unset(s) ? PDNA_GBMAP1_RO_UNSET_WHY : PDNA_GBMAP1_RO_ROM_WHY" in g and "pick.ro_rom ?" in g, "the deny body names the unset cause or the other-game cause")
    i = squash(body("gbmap1_info", t))
    check("if (cls == GB1RC_RO && !gbmap1_unset(s)) out->note = PDNA_GBMAP1_RO_NOTE;" in i and "out->game = true;" in i and "!gbmap1_is_yellow(s)" in i,
          "gbmap1_info: SEL offered unless Yellow; the note names the cause")
    pi = squash(body("gbmapinfo_page", ti))
    check("KEY_SELECT" in pi and "if (in->game) return GBMAPINFO_GAME;" in pi and "in->game ? PDNA_GBINFO_FOOT_GAME : PDNA_GBINFO_FOOT" in pi,
          "the page waits on SELECT, returns GAME only when offered, and shows the SEL footer only then")
    lay = (SRC / "pdna_layout.h").read_text()
    for nm in ("PDNA_GBINFO_GAME_BUILTIN", "PDNA_GBINFO_GAME_UNSET"):
        mm = re.search(r'#define ' + nm + r'\s+"([^"]*)"', lay)
        check(mm is not None and len(mm.group(1)) <= 29, f"{nm} fits one info row (<= 29 chars)")
    check("gb_pick_origin_default" not in pk, "the map picker never calls gb_pick_origin_default (it reads g_ed)")
    print("C run")
    with tempfile.TemporaryDirectory() as d:
        cf, exe = Path(d) / "t.c", Path(d) / "t"
        cf.write_text(C)
        cc = subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", str(SRC), str(cf), str(PR), "-o", str(exe)], capture_output=True, text=True)
        check(cc.returncode == 0, "harness compiles" + ("" if cc.returncode == 0 else ": " + cc.stderr[:300]))
        if cc.returncode == 0:
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            check(run.returncode == 0 and "C OK" in run.stdout, "gb_game_from_name 1,2,3,0,0; GEN1_ANY = RO,RO,WRONG " + run.stdout.replace("\n", " ")[:120])


MUT_GBMAP = {
    "q-info-note-on-unset": ("if (cls == GB1RC_RO && !gbmap1_unset(s)) out->note = PDNA_GBMAP1_RO_NOTE;", "if (cls == GB1RC_RO) out->note = PDNA_GBMAP1_RO_NOTE;"),
    "c-prompt-runs-when-fused-ok": ("    if (fused_gb_rom(PDNA_GEN1, &t.base, &t.size) &&\n        gb_romtitle_gen1_class(fused_gb_slice_read, &t, gbmap_want(s, true)) == GB1RC_OK) return;\n", ""),
    "d-prompt-runs-for-yellow": ("if (!s || gbmap1_is_yellow(s)) return;", "if (!s) return;"),
    "b-cancel-stores": ("  if (v < 0) return;\n  (void)gb12_game_set", "  if (v < 0) v = 0;\n  (void)gb12_game_set"),
    "k-fused-ignores-dont-know": ("(g == 0) ? GBRT_GEN1_ANY : GBRT_RED_BLUE;   /* never asked", "GBRT_RED_BLUE;   /* never asked"),
    "e-sd-want-red-blue": ("return (g == 1 || g == 2) ? GBRT_RED_BLUE : GBRT_GEN1_ANY;", "return GBRT_RED_BLUE;"),
}
MUT_GEN12 = {
    "r-set-writes-5": ('if (sf_write_verified(path, b, sizeof b) != SF_OK) { log_line("gen12: game answer', 'if (sf_write_verified(path, b, 5) != SF_OK) { log_line("gen12: game answer'),
    "a-set-skips-edit-gate": ("  if (!app_can_edit()) return true;   /* EverDrive", "  /* EverDrive"),
    "f-get-skips-fingerprint": ("if (stored == fp) v = (int)buf[0];", "v = (int)buf[0];"),
    "j-get-trusts-transfer-answer": ("len >= 6 && buf[5] == GB_GAME_MAP_MARK && buf[0]", "len >= 5 && buf[0]"),
    "h-get-absent-editable": ("  int v = -1;\n", "  int v = 1;\n"),
    "i-get-nomount-editable": ("  if (!g_m || !sp) return -1;\n  uint32_t key", "  if (!g_m || !sp) return 1;\n  uint32_t key"),
    "m-set-no-range-guard": ("if (!g_m || !sp || v > BC_ORIGIN_YELLOW) return false;", "if (!g_m || !sp) return false;"),
    "n-memo-attr-on-type": ("static EWRAM_BSS GbGameMemo s_gm;", "static GbGameMemo EWRAM_BSS s_gm;"),
    "g-default-row-red": ("int sel = (g >= 1 && g <= 3) ? g - 1 : 3;", "int sel = (g >= 1 && g <= 3) ? g - 1 : 0;"),
}
MUT_RT = {
    "o-name-substring-match": ("if (lead && !gbrt_alpha((uint8_t)s[k + n])) return true;", "return true;"),
    "p-name-no-trailing-boundary": ("!gbrt_alpha((uint8_t)s[k + n])) return true;", "1) return true;"),
}
if __name__ == "__main__":
    main()
    if "--mutants" in sys.argv:
        print("mutants:")
        (ROOT / "tmp").mkdir(exist_ok=True)   # a fresh worktree has no tmp/ (B542fix G)
        with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
            for table, real, idx in ((MUT_GBMAP, SRC / "pdna_gbmap.c", 0), (MUT_GEN12, SRC / "pdna_gen12.c", 1), (MUT_RT, SRC / "gb_romtitle.c", 2)):
                raw = real.read_text()
                for name, (old, new) in table.items():
                    if raw.count(old) != 1:
                        check(False, f"mutant {name}: the target text occurs {raw.count(old)} times")
                        continue
                    f = Path(td) / (name + ".c")
                    f.write_text(raw.replace(old, new))
                    cmd = [sys.executable, str(Path(__file__)), str(f) if idx == 0 else str(SRC / "pdna_gbmap.c"),
                           str(f) if idx == 1 else str(SRC / "pdna_gen12.c"), str(f) if idx == 2 else str(SRC / "gb_romtitle.c")]
                    rc = subprocess.run(cmd, capture_output=True, text=True).returncode
                    check(rc == 1, f"mutant {name} -> RED (rc={rc})")
    print(f"host_b542b_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
    sys.exit(1 if fails else 0)

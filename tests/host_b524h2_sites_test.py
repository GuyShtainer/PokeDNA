#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B524-H2 sites pin: the Gen-1 / Gen-2 map readers and the gen12 ROM payload read a fused Game Boy
ROM first, then the SD file, in EVERY build (source/pdna_gbmap.c, pdna_gbmap2.c, pdna_gen12.c,
the shared title matcher source/gb_romtitle.c).

Pins:
  * every former SD-only ROM site goes through the helper (gbmap_rom_open / gbmap2_rom_open) and
    every gbj*_visit_open reader argument is the helper's reader, never an SD shim;
  * the helper tries fused_gb_rom FIRST, the SD f_open only after it;
  * the fused branch is gated on gb_romtitle_matches (a wrong fused ROM falls through, never read);
  * the Gen-2 SD arm keeps its title check (GM2R_WRONG);
  * no PDNA_DELTA remains in the two map files (saves are the only delta-gated thing, and they are
    not in these files); the gen12 ROM locate/learn/create sites are fused-first with no ifdef;
  * a real C run of gb_romtitle_matches over a stub reader: Red vs Yellow vs Blue, Gold/Silver vs
    Crystal, short read, wrong game.
Usage: host_b524h2_sites_test.py [gbmap.c [gbmap2.c [gen12.c [gb_romtitle.c]]]]  (paths for mutant runs)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
P1 = Path(sys.argv[1]) if len(sys.argv) > 1 else SRC / "pdna_gbmap.c"
P2 = Path(sys.argv[2]) if len(sys.argv) > 2 else SRC / "pdna_gbmap2.c"
PG = Path(sys.argv[3]) if len(sys.argv) > 3 else SRC / "pdna_gen12.c"
PT = Path(sys.argv[4]) if len(sys.argv) > 4 else SRC / "gb_romtitle.c"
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


def main():
    t1, t2, tg = (strip(p.read_text()) for p in (P1, P2, PG))

    print("Gen-1 map file")
    check("PDNA_DELTA" not in t1, "no PDNA_DELTA left in pdna_gbmap.c")
    h1 = body("gbmap_rom_open", t1)
    check(bool(h1), "gbmap_rom_open found")
    i_f, i_s = h1.find("fused_gb_rom("), h1.find("f_open(")
    check(0 <= i_f < i_s, "Gen-1 helper tries fused_gb_rom before the SD f_open")
    check("gb_romtitle_gen1_class(fused_gb_slice_read" in h1 and "gb_romtitle_gen1_class(gbmap_rom_read" in h1,
          "Gen-1 helper classifies BOTH arms through gb_romtitle_gen1_class")
    check("gb_romtitle_gen1_best(" in h1 and h1.rfind("gb_romtitle_gen1_best(") > h1.find("f_open("),
          "Gen-1 helper ends in gb_romtitle_gen1_best")
    check(h1.find("gb_romtitle_gen1_class(fused_gb_slice_read") < h1.find("r->fused = true"),
          "Gen-1 fused arm is classified before it is taken")
    check("gb12_rom_want(" in body("gbmap_want", t1) and "gbmap_want(" in h1, "Gen-1 helper derives the wanted game from the open save")
    users = [n for n in re.findall(r"\b(gbmap_rom_open|gbmap_sd_read)\b", re.sub(r"static [^\n]*\{", "", t1))]
    sites = [f for f in ("gbmap_xbuild", "gbmap1_view", "gbmap1_info", "gbmap1_lists") if "gbmap_rom_open(" in body(f, t1)]
    check(len(sites) == 4, f"all four Gen-1 ROM sites call the helper ({len(sites)}/4)")
    opens = re.findall(r"\bgbj1_visit_open\(([^;]*?)\)\s*[;&|)]", t1)
    check(all("gbmap_rom_read" in a for a in opens) and len(opens) >= 3,
          f"every gbj1_visit_open reader argument is gbmap_rom_read ({len(opens)} calls)")
    check("gbmap_sd_read(" not in re.sub(r"static bool gbmap_sd_read.*?\n}\n", "", re.sub(r"static bool gbmap_rom_read.*?\n}\n", "", t1, flags=re.S), flags=re.S),
          "gbmap_sd_read is reached only inside gbmap_rom_read")

    print("Gen-2 map file")
    check("PDNA_DELTA" not in t2, "no PDNA_DELTA left in pdna_gbmap2.c")
    h2 = body("gbmap2_rom_open", t2)
    check(bool(h2), "gbmap2_rom_open found")
    j_f, j_s = h2.find("fused_gb_rom("), h2.find("f_open(")
    check(0 <= j_f < j_s, "Gen-2 helper tries fused_gb_rom before the SD f_open")
    check(h2.find("gb_romtitle_matches(fused_gb_slice_read") != -1 and h2.find("gb_romtitle_matches") < h2.find("r->fused = true"),
          "Gen-2 fused arm is gated on the title match before it is taken")
    check("gb_romtitle_matches(gbmap2_rom_read" in h2 and "GM2R_WRONG" in h2, "Gen-2 SD arm keeps its title check (GM2R_WRONG)")
    check("gbmap2_title_matches" not in t2, "the private Gen-2 matcher is gone (shared gb_romtitle only)")
    sites2 = [f for f in ("gbmap2_xbuild", "gbmap2_view", "gbmap2_info", "gbmap2_lists") if "gbmap2_rom_open(" in body(f, t2)]
    check(len(sites2) == 4, f"all four Gen-2 ROM sites call the helper ({len(sites2)}/4)")
    opens2 = re.findall(r"\bgbj2_visit_open\(([^;]*?)\)\s*[;&|)]", t2)
    check(len(opens2) >= 4 and all("gbmap2_rom_read" in a or "rd" in a for a in opens2),
          f"every gbj2_visit_open reader argument is gbmap2_rom_read ({len(opens2)} calls)")
    check("gbmap2_sd_read(" not in re.sub(r"static bool gbmap2_sd_read.*?\n}\n", "", re.sub(r"static bool gbmap2_rom_read.*?\n}\n", "", t2, flags=re.S), flags=re.S),
          "gbmap2_sd_read is reached only inside gbmap2_rom_read")

    print("gen12")
    fm = body("gb_fused_match", tg)
    check(bool(fm) and "gb12_rom_want(" in fm and "gb_romtitle_matches(fused_gb_slice_read" in fm and "fused_gb_rom(" in fm,
          "gb_fused_match = want + fused_gb_rom + title match")
    check("s.gen" in fm, "gb_fused_match refuses a slice of the wrong generation")
    for fn in ("gb_create_rom_available", "gb_gen1_locate_rom", "gb_create_locate_rom"):
        b = body(fn, tg)
        k = b.find("gb_fused_match(")
        sd = min([x for x in (b.find("f_open("), b.find("gb_resolve_rom"), b.find("gb_probe_rom"), b.find("registered")) if x >= 0] or [10**9])
        check(bool(b) and 0 <= k < sd and "PDNA_DELTA" not in b, f"{fn}: fused-first, no PDNA_DELTA")
    check("learn" in tg and "s_gb_rom_fused" in body("gb_learn_begin", tg), "gb_learn_begin branches on the fused flag")
    lb = " ".join(body("gb_learn_begin", tg).split())
    check("{ rd, ctx, fused ? NULL : &g_ed->romfil, fused ? NULL : g_ed->romspath }" in lb and "sizeof g_ed->romscan, g_ed->s.img != 0)" in lb,
          "gb_learn_begin hands over the open ROM file (closed around the places write) and the session's right to keep")
    for t, g in ((t1, 1), (t2, 2)):
        check(f"places_read = loan.file && gbplaces_read({g}u, loan.file);" in t and "places_read && gbplaces_may_keep(s->img != 0)" in t,
              f"gbmap{g}: a places file the card failed to read is not written over")
    check("s_gb_rom_fused" in body("gb_create_base1", tg) and "s_gb_rom_fused" in body("gb_create_base2", tg),
          "gb_create_base1/2 read the fused slice when the located ROM is fused")
    check(re.search(r"EWRAM_BSS\s+static[^;]*s_gb_create_slice|static[^;]*EWRAM_BSS[^;]*s_gb_create_slice", tg) is not None,
          "s_gb_create_slice is EWRAM_BSS")

    print("matcher (C run)")
    c = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "gb_romtitle.h"
typedef struct { uint8_t rom[0x200]; uint32_t n; } R;
static bool rd(void* c, uint32_t off, void* d, uint32_t len) { R* r = c; if (off + len > r->n) return false; memcpy(d, r->rom + off, len); return true; }
static int bad;
static void ex(const char* nm, bool got, bool want) { if (got != want) { printf("MISMATCH %s\n", nm); bad++; } }
static void mk(R* r, const char* t, int n, uint8_t after1, uint8_t after2) { memset(r, 0, sizeof *r); r->n = 0x200; memcpy(r->rom + 0x134, t, n); r->rom[0x134 + n] = after1; if (n + 1 < 12) r->rom[0x134 + n + 1] = after2; }
int main(void) {
  R r;
  mk(&r, "POKEMON RED", 11, 0, 0);       ex("red/red", gb_romtitle_matches(rd, &r, GBRT_RED_BLUE), 1); ex("red/yellow", gb_romtitle_matches(rd, &r, GBRT_YELLOW), 0);
  mk(&r, "POKEMON BLUE", 12, 0, 0);      ex("blue/rb", gb_romtitle_matches(rd, &r, GBRT_RED_BLUE), 1);
  mk(&r, "POKEMON YELLOW", 14, 0, 0x80); ex("yellow/yellow", gb_romtitle_matches(rd, &r, GBRT_YELLOW), 1); ex("yellow/rb", gb_romtitle_matches(rd, &r, GBRT_RED_BLUE), 0);
  mk(&r, "POKEMON REDX", 12, 0, 0);      ex("redx/rb", gb_romtitle_matches(rd, &r, GBRT_RED_BLUE), 0);
  mk(&r, "POKEMON_GLDAAUE", 15, 0, 0);   ex("gold/gs", gb_romtitle_matches(rd, &r, GBRT_GOLD_SILVER), 1); ex("gold/crystal", gb_romtitle_matches(rd, &r, GBRT_CRYSTAL), 0);
  mk(&r, "POKEMON_SLVAAXE", 15, 0, 0);   ex("silver/gs", gb_romtitle_matches(rd, &r, GBRT_GOLD_SILVER), 1);
  mk(&r, "PM_CRYSTAL", 10, 0, 0);        ex("crystal/crystal", gb_romtitle_matches(rd, &r, GBRT_CRYSTAL), 1); ex("crystal/gs", gb_romtitle_matches(rd, &r, GBRT_GOLD_SILVER), 0);
  mk(&r, "TETRIS", 6, 0, 0);             ex("tetris/rb", gb_romtitle_matches(rd, &r, GBRT_RED_BLUE), 0); ex("tetris/crystal", gb_romtitle_matches(rd, &r, GBRT_CRYSTAL), 0);
  r.n = 0x100;                           ex("short", gb_romtitle_matches(rd, &r, GBRT_RED_BLUE), 0);
  ex("nullread", gb_romtitle_matches(0, &r, GBRT_RED_BLUE), 0);
  /* B542a rows 1-6: the Gen-1 class rule and the arm order */
  mk(&r, "POKEMON RED", 11, 0, 0);       ex("c1 red/yellow=RO", gb_romtitle_gen1_class(rd, &r, GBRT_YELLOW) == GB1RC_RO, 1);
                                         ex("c4 red/rb=OK", gb_romtitle_gen1_class(rd, &r, GBRT_RED_BLUE) == GB1RC_OK, 1);
  mk(&r, "POKEMON BLUE", 12, 0, 0);      ex("c4 blue/rb=OK", gb_romtitle_gen1_class(rd, &r, GBRT_RED_BLUE) == GB1RC_OK, 1);
  mk(&r, "POKEMON YELLOW", 14, 0, 0x80); ex("c2 yellow/yellow=OK", gb_romtitle_gen1_class(rd, &r, GBRT_YELLOW) == GB1RC_OK, 1);
                                         ex("c3 yellow/rb=RO", gb_romtitle_gen1_class(rd, &r, GBRT_RED_BLUE) == GB1RC_RO, 1);
  mk(&r, "POKEMON_GLDAAUE", 15, 0, 0);   ex("c5 gold=WRONG", gb_romtitle_gen1_class(rd, &r, GBRT_RED_BLUE) == GB1RC_WRONG, 1);
                                         ex("c5 gold gen2 want=WRONG", gb_romtitle_gen1_class(rd, &r, GBRT_GOLD_SILVER) == GB1RC_WRONG, 1);
  mk(&r, "POKEMON RED", 11, 0, 0); r.n = 0x100;
                                         ex("c5 unreadable=WRONG", gb_romtitle_gen1_class(rd, &r, GBRT_RED_BLUE) == GB1RC_WRONG, 1);
                                         ex("c5 null read=WRONG", gb_romtitle_gen1_class(0, &r, GBRT_RED_BLUE) == GB1RC_WRONG, 1);
  { bool uf = false; int b;
    b = gb_romtitle_gen1_best(GB1RC_RO, GB1RC_OK, &uf);     ex("o1 RO,OK = SD-OK", b == GB1RC_OK && !uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_OK, GB1RC_RO, &uf);     ex("o2 OK,RO = fused-OK", b == GB1RC_OK && uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_RO, GB1RC_NONE, &uf);   ex("o3 RO,NONE = fused-RO", b == GB1RC_RO && uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_WRONG, GB1RC_RO, &uf);  ex("o4 WRONG,RO = SD-RO", b == GB1RC_RO && !uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_NONE, GB1RC_NONE, &uf); ex("o5 NONE,NONE = NONE", b == GB1RC_NONE && !uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_NONE, GB1RC_RO, &uf);   ex("o6 NONE,RO = SD-RO", b == GB1RC_RO && !uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_RO, GB1RC_RO, &uf);     ex("o7 RO,RO = fused", b == GB1RC_RO && uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_WRONG, GB1RC_WRONG, &uf); ex("o8 WRONG,WRONG = fused", b == GB1RC_WRONG && uf, 1);
    b = gb_romtitle_gen1_best(GB1RC_NONE, GB1RC_WRONG, &uf); ex("o9 NONE,WRONG = SD-WRONG", b == GB1RC_WRONG && !uf, 1); }
  printf(bad ? "C FAIL\n" : "C OK\n");
  return bad;
}
'''
    with tempfile.TemporaryDirectory() as d:
        cf, exe = Path(d) / "t.c", Path(d) / "t"
        cf.write_text(c)
        cc = subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-I", str(SRC), str(cf), str(PT), "-o", str(exe)],
                            capture_output=True, text=True)
        check(cc.returncode == 0, "matcher harness compiles" + ("" if cc.returncode == 0 else ": " + cc.stderr[:300]))
        if cc.returncode == 0:
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            check(run.returncode == 0 and "C OK" in run.stdout, "matcher C run: Red/Blue/Yellow/Gold/Silver/Crystal/short/null" + run.stdout.replace("\n", " ")[:120])

    print(f"{'PASS' if not fails else 'FAIL'}: {fails} failure(s)")
    return 1 if fails else 0


sys.exit(main())

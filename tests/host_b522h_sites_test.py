#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B522-H sites pin: boxoam_glove_pal gives the FALLBACK glove (no ROM palette) its fixed orange table
(hand_oam_pal_orange) and keeps the luma tint for the ROM glove; the table is declared in hand_oam.h and
defined (weak) next to the fallback white palette.
Usage: host_b522h_sites_test.py [root-dir]   |   --mutants"""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
BASE = Path(ARGS[0]) if ARGS else ROOT


def body(t):
    a = t.index("void boxoam_glove_pal(")
    return t[a:t.index("\n}\n", a)]


def pins(root):
    f = []
    t = (root / "source" / "box_oam.c").read_text()
    b = body(t)
    if "hand_oam_pal_orange" not in b:
        f.append("boxoam_glove_pal never uses hand_oam_pal_orange")
    m = re.search(r"if \((\w+(?: && !\w+)?)\) \{\s*for \(int i = 0; i < 16; i\+\+\) dst16\[i\] = hand_oam_pal_orange\[i\];\s*return;", b)
    if not m or m.group(1) != "orange && !rom_pal":
        f.append("the orange table is not chosen exactly when `orange && !rom_pal` (fallback glove only)")
    if not re.search(r"pal\[i\] = romhandpal\[i\]; rom_pal = 1;", b):
        f.append("rom_pal is not set where the ROM palette is copied")
    if m and b.index("hand_oam_pal_orange") > b.index("#endif"):
        f.append("the orange table is outside the #if !PDNA_HAND_ART_COMPILED block (compiled-art build keeps the tint)")
    if "lum + 6" not in b:
        f.append("the luma tint for the ROM glove is gone")
    if b.count("hand_oam_pal_orange") != 1:
        f.append("hand_oam_pal_orange is read in more than one place of boxoam_glove_pal")
    for fn in ("map_oam.c", "gb_glove.c"):
        if "hand_oam_pal_orange" in (root / "source" / fn).read_text():
            f.append("%s reads hand_oam_pal_orange directly (the one place is boxoam_glove_pal)" % fn)
    if "hand_oam_pal_orange[16]" not in (root / "source" / "hand_oam.h").read_text():
        f.append("hand_oam.h does not declare hand_oam_pal_orange")
    if "weak)) const uint16_t hand_oam_pal_orange[16]" not in (root / "source" / "art_fallbacks.c").read_text():
        f.append("art_fallbacks.c does not define hand_oam_pal_orange (weak)")
    return f


def mut_tint(t):   # the fallback path falls back to the tint: drop the early return
    return t.replace("    return;\n  }\n#endif\n  (void)rom_pal;", "  }\n#endif\n  (void)rom_pal;", 1).replace(
        "dst16[i] = hand_oam_pal_orange[i];", "(void)hand_oam_pal_orange[i];", 1)


def mut_always(t):  # the ROM glove would be repainted with the fallback table
    return t.replace("if (orange && !rom_pal) {", "if (orange) {", 1)


def mut_romflag(t):  # rom_pal never set
    return t.replace("pal[i] = romhandpal[i]; rom_pal = 1;", "pal[i] = romhandpal[i];", 1)


MUTANTS = [("a fallback path uses the tint", mut_tint, "orange table"), ("b ROM glove gets the table", mut_always, "orange && !rom_pal"),
           ("c rom_pal never set", mut_romflag, "rom_pal is not set")]


def main():
    if "--mutants" not in sys.argv:
        f = pins(BASE)
        for m in f: print("FAIL", m)
        print("host_b522h_sites: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, fn, want in MUTANTS:
        d = Path(tempfile.mkdtemp())
        (d / "source").mkdir()
        for n in ("box_oam.c", "map_oam.c", "gb_glove.c", "hand_oam.h", "art_fallbacks.c"):
            shutil.copy(BASE / "source" / n, d / "source" / n)
        t = (d / "source" / "box_oam.c").read_text()
        t2 = fn(t)
        assert t2 != t, name
        (d / "source" / "box_oam.c").write_text(t2)
        fails = pins(d)
        ok = any(want in x for x in fails)
        print("  mutant", name, "RED" if ok else "SURVIVED", "(%d findings)" % len(fails)); bad += not ok
        shutil.rmtree(d)
    return 1 if bad else 0


sys.exit(main())

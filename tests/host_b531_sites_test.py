#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B531 pin: d_away calls the unknown-id warning (dc_placed_bad > 0 -> d_msg with the layout strings),
and the warning line fits the panel (<= 24 chars in the 8 px font).
Usage: host_b531_sites_test.py [source-dir]   |   --mutants"""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
CALL = "if (dc_placed_bad(s->sb1, s->g) > 0) { snd_deny(); d_msg(UI_WARN, PDNA_B531_DECOR_BAD_L1, PDNA_B531_DECOR_BAD_L2); }"
MAXCH = 24


def pins(src):
    f = []
    t = (Path(src) / "pdna_decor.c").read_text()
    m = re.search(r"static void d_away\(void\) \{(.*?)\n\}\n", t, re.S)
    if not m:
        return ["d_away not found"]
    if m.group(1).count(CALL) != 1:
        f.append("d_away lacks the exactly-once unknown-id warning call")
    if m.group(1).find(CALL) > m.group(1).find("dc_placed_list"):
        f.append("warning must come before the list loop")
    h = (Path(src) / "pdna_layout.h").read_text()
    for k in ("L1", "L2"):
        mm = re.search(r'#define PDNA_B531_DECOR_BAD_%s\s+"([^"]*)"' % k, h)
        if not mm:
            f.append("layout string %s missing" % k)
        elif len(mm.group(1)) > MAXCH:
            f.append("layout string %s is %d chars (> %d)" % (k, len(mm.group(1)), MAXCH))
    return f


def pins_dir(d):
    return pins(d)


MUTANTS = [
 ("a remove the warning call", CALL, "", "pdna_decor.c"),
 ("b warning dropped to a comment-free no-op", "dc_placed_bad(s->sb1, s->g) > 0", "0", "pdna_decor.c"),
 ("c warning too long", '"Unknown ids are hidden"', '"Unknown placed ids are hidden"', "pdna_layout.h"),
]


def main():
    if "--mutants" not in sys.argv:
        f = pins(SRCDIR)
        for m in f: print("FAIL", m)
        print("host_b531: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, old, new, fn in MUTANTS:
        d = Path(tempfile.mkdtemp())
        for x in ("pdna_decor.c", "pdna_layout.h"):
            shutil.copy(SRCDIR / x, d / x)
        t = (d / fn).read_text()
        if old not in t:
            print("  mutant", name, "pattern not found FAIL"); bad += 1; continue
        (d / fn).write_text(t.replace(old, new, 1))
        red = bool(pins(d))
        print("  mutant", name, "RED" if red else "SURVIVED"); bad += not red
        shutil.rmtree(d)
    return 1 if bad else 0

sys.exit(main())

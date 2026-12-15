#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B521 pin: the chord undo/redo repaint paints OVER the grid (paint_over = true), never the wiping clear.
Usage: host_b521_sites_test.py [source-dir]   |   --mutants"""
import shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
CALL = "      int cr = box_chord_action(cev, toast, &need_full);\n"
FIX = "      if (need_full) paint_over = true;"


def pins(src):
    f = []
    t = (Path(src) / "pdna_box.c").read_text()
    if t.count(CALL) != 1:
        return ["chord call site not found exactly once"]
    after = t[t.index(CALL) + len(CALL):]
    nxt = after.split("      continue;", 1)[0]
    if FIX not in nxt:
        f.append("chord branch: need_full does not set paint_over (black flash)")
    if "bool clr = !paint_over;" not in t:
        f.append("loop top no longer derives clr from paint_over")
    return f


MUTANTS = [
 ("a drop the chord paint_over", FIX, "      if (need_full) { }"),
 ("b paint_over only on exit", FIX, "      if (!need_full) paint_over = true;"),
 ("c clr ignores paint_over", "bool clr = !paint_over;", "bool clr = true;"),
]


def main():
    if "--mutants" not in sys.argv:
        f = pins(SRCDIR)
        for m in f: print("FAIL", m)
        print("host_b521: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, old, new in MUTANTS:
        d = Path(tempfile.mkdtemp())
        shutil.copy(SRCDIR / "pdna_box.c", d / "pdna_box.c")
        t = (d / "pdna_box.c").read_text()
        if old not in t:
            print("  mutant", name, "pattern not found FAIL"); bad += 1; continue
        (d / "pdna_box.c").write_text(t.replace(old, new, 1))
        red = bool(pins(d))
        print("  mutant", name, "RED" if red else "SURVIVED"); bad += not red
        shutil.rmtree(d)
    return 1 if bad else 0

sys.exit(main())

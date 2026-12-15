#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B534 source pins: the Red/Yellow shell bag shows the L/R pocket hint Gold's pack shows ("<> POCKET").
The hint is two ui_ptext calls under the 1:1 legend (left bar "L/R", right bar "POCKET"), painted right after every
gbscr_flush of the Gen-1 bag screen (the flush refills the side bars), and not in stretched mode (no free bar).
Usage: host_b534_bag_hint_test.py [--mutants]   (each mutant is a scratch copy that must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRC = Path(ARGS[0]) if ARGS else ROOT / "source" / "pdna_gbbag.c"
src = SRC.read_text()
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


m = re.search(r"^static void g1bag_pocket_hint\(void\) \{\n.*?^}\n", src, re.S | re.M)
hint = m.group(0) if m else ""
check(bool(hint), "g1bag_pocket_hint exists")
check("gb_scale_mode != 0) return;" in hint, "no hint in stretched mode (no free side bar)")
check('ui_ptext(2, 64, UI_TEXT, "L/R");' in hint and 'GBSCR_ORIGIN_X + GBSCR_COLS * 8 + 2, 64, UI_TEXT, "POCKET");' in hint,
      "left bar L/R and right bar POCKET, under the legend rows")
scr = re.search(r"^[^\n]*pdna_gbbag_gen1_screen\([^;{]*\{\n.*?^}\n", src, re.S | re.M)
scr = scr.group(0) if scr else ""
flushes = [mm.start() for mm in re.finditer(r"gbscr_flush\(gs, 0\);", scr)]
check(len(flushes) == 2 and all(scr.startswith("g1bag_pocket_hint();", f + len("gbscr_flush(gs, 0);") + 1) or
                                 re.match(r"\s*g1bag_pocket_hint\(\);", scr[f + len("gbscr_flush(gs, 0);"):]) is not None
                                 for f in flushes),
      "the hint is painted right after BOTH gbscr_flush calls of the Gen-1 bag screen")
check(src.count("g1bag_pocket_hint();") == 2, "no other call site")

MUTANTS = {
    "hint-after-nothing": ("static void g1bag_pocket_hint(void) {\n  if (gb_scale_mode != 0) return;", "static void g1bag_pocket_hint(void) {\n  if (gb_scale_mode == 0) return;"),
    "drop-right-word": ('"POCKET");', '"");'),
    "drop-blink-repaint": ("        g1bag_pocket_hint();\n", ""),
}
if "--mutants" in sys.argv:
    print("mutants:")
    (ROOT / "tmp").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (old, new) in MUTANTS.items():
            if src.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {src.count(old)} times")
                continue
            mp = Path(td) / (name + ".c")
            mp.write_text(src.replace(old, new))
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(mp)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")
print("host_b534_bag_hint_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-FX-S sites pin: Game Boy bag/pack pocket key, footers, Fly confirm, Day-Care slot keys.

Pins (Gen 3 is the reference; GB keeps its old keys and adds Gen 3's):
  * Red/Yellow bag and Gold/Crystal pack (plain screens): LEFT/RIGHT and L/R switch the pocket like Gen 3's art bag
    (pdna_bag.c; Guy 2026-12-08: "changes pockets with left right. Not select"), SELECT is no pocket key;
    bag: ITEMS <-> PC; pack: four pockets, then the PC, then round; footers "A edit  L/R pocket  B save";
  * the pack's START still toggles the PC;
  * the GB Fly confirm reads "Mark all towns visited?" like Gen 3's;
  * Day-Care: L/R (beside LEFT/RIGHT) switch the slot on Gen 2 only; the footer is PDNA_DCY_HINT_PAIR on Gen 2
    and "A menu  B back" on Gen 1.
Usage: host_p472fxs_sites_test.py [source_dir]  (the dir is for the mutant runs)."""
import re, sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "source"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(text, name):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return m.group(0) if m else ""


bag = (SRC / "pdna_gbbag.c").read_text()
pack = (SRC / "pdna_gbpack.c").read_text()
fly = (SRC / "pdna_gbfly.c").read_text()
dcy = (SRC / "pdna_gbdaycare.c").read_text()

b, p = body(bag, "pdna_gbbag_plain"), body(pack, "pdna_gbpack_plain")
check(bool(b and p), "pdna_gbbag_plain and pdna_gbpack_plain exist")
def wait_mask(t):
    m = re.search(r"s_wait\(([^)]*)\)", t)
    return {x.strip() for x in m.group(1).split("|")} if m else set()


check({"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R"} <= wait_mask(b) and "KEY_SELECT" not in wait_mask(b), "bag: s_wait holds LEFT, RIGHT, L, R and not SELECT (whole tokens)")
check({"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R", "KEY_START"} <= wait_mask(p) and "KEY_SELECT" not in wait_mask(p), "pack: s_wait holds LEFT, RIGHT, L, R, START and not SELECT (whole tokens)")
bm = re.search(r"if \(k & \(([^)]*)\)\) \{[^\n]*\n\s*pocket = \(pocket == GBB_POCKET_ITEMS\)(.*?)continue;", b, re.S)
check(bm is not None and {x.strip() for x in bm.group(1).split("|")} == {"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R"} and "sel = 0; top = 0;" in bm.group(2),
      "bag: exactly LEFT | RIGHT | L | R toggle ITEMS <-> PC and reset sel/top")
m = re.search(r"if \(k & \(([^)]*)\)\) \{[^\n]*\n(\s*int c5 = in_pc \? 4 : pcyc;.*?)continue;", p, re.S)
sel = m.group(2) if m else ""
check(m is not None and {x.strip() for x in m.group(1).split("|")} == {"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R"}, "pack: exactly LEFT | RIGHT | L | R cycle the pockets")
check("(k & (KEY_RIGHT | KEY_R)) ? 1 : 4)) % 5;" in sel and "in_pc = (c5 == 4);" in sel and "if (!in_pc) pcyc = c5;" in sel,
      "pack: the cycle is the four pockets then the PC then round (R/RIGHT +1, L/LEFT +4 mod 5), as pdna_bag.c")
check("sel = 0; top = 0;" in sel, "pack: a pocket switch resets sel and top")
check("KEY_SELECT" not in b.replace("s_wait", "") and "KEY_SELECT" not in p, "bag and pack plain screens never read SELECT")
check('siprintf(pk, "%s (%d)", kPocketNames[in_pc ? 4 : pcyc], total > 0 ? total - 1 : 0);' in p and "ui_ptext_right(236, 2, UI_DIM, pk);" in p,
      "pack: title shows the current pocket name and count")
check('siprintf(pk, "%s (%d)", pocket == GBB_POCKET_PC ? "PC ITEM STORE" : "ITEMS", n);' in b and "ui_ptext_right(236, 2, UI_DIM, pk);" in b,
      "bag: title shows the current pocket name and count")
check("KEY_START" in p and "in_pc = !in_pc" in p, "pack: START still toggles the PC")
check('"A edit  L/R pocket  B save"' in b and '"A edit  L/R pocket  B save"' in p, "bag and pack footers read 'A edit  L/R pocket  B save'")
check("SEL pocket" not in bag and "SEL pocket" not in pack and "L/R store" not in bag, "the old footers are gone")
check("app_gb_readonly_footer()" in b and "app_gb_readonly_footer()" in p, "read-only footer unchanged")
check('"Mark all towns visited?"' in fly and "Mark all destinations" not in fly and '"Skips story order."' in fly,
      "Fly confirm reads 'Mark all towns visited?' / 'Skips story order.'")

mask = re.search(r"fresh = key_hit\(([^;]*)\);", dcy)
mk = {t.strip() for t in mask.group(1).split("|")} if mask else set()
check({"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R", "KEY_UP", "KEY_DOWN"} <= mk,
      "Day-Care main loop mask has L/R and LEFT/RIGHT beside U/D")
check(re.search(r"\(k & \(KEY_LEFT \| KEY_RIGHT \| KEY_L \| KEY_R\)\) && !dc->gen1 && sel < 2\) \{ sel \^= 1;", dcy)
      is not None, "L/R flips the slot on Gen 2 only, never from the egg row")
check('dc->gen1 ? "A menu  B back" : PDNA_DCY_HINT_PAIR' in dcy, "footer: Gen 1 'A menu  B back', Gen 2 PDNA_DCY_HINT_PAIR")
check('dc->gen1 ? "Boarder" : (sel == 0 ? "Man" : "Lady"),' in dcy and re.search(r'siprintf\(line, "%s \(empty\)  %s",[^;]*dc->gen1 \? "A menu  B back" : PDNA_DCY_HINT_PAIR\);', dcy) is not None,
      "F5: the empty-slot footer carries PDNA_DCY_HINT_PAIR on Gen 2 and 'A menu  B back' on Gen 1")
check('"A menu  U/D move  B back"' not in dcy, "the old 'U/D move' footer is gone")
lay = (SRC / "pdna_layout.h").read_text()
check(re.search(r'char line\[48\];\s*siprintf\(line, "%s \(empty\)  %s"', dcy) is not None,
      "D1: the empty-slot footer buffer is line[48] (the 'Lady (empty)  A menu  L/R boarder  B back' line is 40 chars + NUL)")
check('#define PDNA_DCY_HINT_PAIR "A menu  L/R boarder  B back"' in lay, "PDNA_DCY_HINT_PAIR is Gen 3's 'A menu  L/R boarder  B back'")
print(f"host_p472fxs_sites_test: {'FAILED ' + str(fails) if fails else 'all ok'}")
sys.exit(1 if fails else 0)

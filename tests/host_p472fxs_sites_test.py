#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-FX-S sites pin: Game Boy bag/pack pocket key, footers, Fly confirm, Day-Care slot keys.

Pins (Gen 3 is the reference; GB keeps its old keys and adds Gen 3's):
  * Red/Yellow bag and Gold/Crystal pack: KEY_SELECT in the s_wait mask, SEL switches the pocket
    (bag: ITEMS <-> PC; pack: four pockets, then the PC, then round), footers "A edit  SEL pocket  B save";
  * LEFT/RIGHT (and the pack's START) still work;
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
check(re.search(r"s_wait\([^)]*KEY_SELECT[^)]*\)", b) is not None, "bag: KEY_SELECT is in the s_wait mask")
check(re.search(r"s_wait\([^)]*KEY_SELECT[^)]*\)", p) is not None, "pack: KEY_SELECT is in the s_wait mask")
check("(KEY_LEFT | KEY_RIGHT | KEY_SELECT)" in b and "pocket = (pocket == GBB_POCKET_ITEMS)" in b,
      "bag: SELECT joins LEFT/RIGHT on the ITEMS <-> PC toggle")
m = re.search(r"if \(k & KEY_SELECT\) \{(.*?)continue;\s*\}", p, re.S)
sel = m.group(1) if m else ""
check("if (in_pc) { in_pc = false; pcyc = 0; }" in sel and "else if (pcyc == 3) in_pc = true;" in sel
      and "else pcyc++;" in sel, "pack: SELECT cycles pocket 0..3, then the PC, then back to pocket 0")
check("sel = 0; top = 0;" in sel, "pack: SELECT resets sel and top")
bm = re.search(r"\(KEY_LEFT \| KEY_RIGHT \| KEY_SELECT\)\) \{(.*?)continue;", b, re.S)
check(bm is not None and "sel = 0; top = 0;" in bm.group(1), "bag: pocket toggle resets sel and top")
check('siprintf(pk, "%s (%d)", kPocketNames[in_pc ? 4 : pcyc], total > 0 ? total - 1 : 0);' in p and "ui_ptext_right(236, 2, UI_DIM, pk);" in p,
      "pack: title shows the current pocket name and count")
check('siprintf(pk, "%s (%d)", pocket == GBB_POCKET_PC ? "PC ITEM STORE" : "ITEMS", n);' in b and "ui_ptext_right(236, 2, UI_DIM, pk);" in b,
      "bag: title shows the current pocket name and count")
check("KEY_START" in p and "in_pc = !in_pc" in p and "KEY_LEFT | KEY_RIGHT" in p,
      "pack: START and LEFT/RIGHT still work")
check('"A edit  SEL pocket  B save"' in b and '"A edit  SEL pocket  B save"' in p, "bag and pack footers read 'A edit  SEL pocket  B save'")
check("L/R store" not in bag and "L/R pocket" not in pack, "the old footers are gone")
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
      "D1: the empty-slot footer buffer is line[48] (the 'Lady (empty)  A menu  L/R your 2  B back' line is 40 chars + NUL)")
check('#define PDNA_DCY_HINT_PAIR "A menu  L/R your 2  B back"' in lay, "PDNA_DCY_HINT_PAIR is Gen 3's 'A menu  L/R your 2  B back'")
print(f"host_p472fxs_sites_test: {'FAILED ' + str(fails) if fails else 'all ok'}")
sys.exit(1 if fails else 0)

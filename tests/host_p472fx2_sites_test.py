#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-FX2 F1 sites pin: the ROM-fused Game Boy bag/pack shells use Gen 3's keys.

Gen 3's bags: the editor bag's SEL switches pocket (pdna_main.c "A edit  SEL pocket  B done"); the art bag's
L/R and LEFT/RIGHT switch pocket (pdna_bag.c). Gen 3 has NO size toggle in either, so the shell's SIZE moves to
the shoulder keys L/R and SEL becomes the pocket key (legend row 2 reads POCKET):
  * the shell key mask holds KEY_L, KEY_R, KEY_SELECT, KEY_LEFT, KEY_RIGHT (whole tokens: KEY_L is inside KEY_LEFT);
  * a branch on exactly KEY_L | KEY_R calls gbscr_toggle_scale; KEY_SELECT never does;
  * SEL switches the pocket (bag: ITEMS <-> PC beside LEFT/RIGHT; pack: four pockets, PC, round);
  * the shell legends carry PDNA_GBSCR_ACT_POCKET and no longer SIZE.
Usage: host_p472fx2_sites_test.py [source_dir]  (the dir is for the mutant runs)."""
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


def tokens(expr):
    return {t.strip() for t in expr.split("|")}


for fname, fn in (("pdna_gbbag.c", "pdna_gbbag_gen1_screen"), ("pdna_gbpack.c", "pdna_gbpack_gen2_screen")):
    text = (SRC / fname).read_text()
    b = body(text, fn)
    check(bool(b), f"{fname}: {fn} exists")
    m = re.search(r"k = key_hit\(([^;]*)\);", b)
    mask = tokens(m.group(1)) if m else set()
    check({"KEY_L", "KEY_R", "KEY_SELECT", "KEY_LEFT", "KEY_RIGHT", "KEY_UP", "KEY_DOWN", "KEY_A", "KEY_B", "KEY_START"} <= mask,
          f"{fname}: shell key mask holds L, R, SELECT, LEFT, RIGHT (whole tokens)")
    sz = re.search(r"if \(k & \(([^)]*)\)\) \{ gbscr_toggle_scale\(gs\); continue; \}", b)
    check(sz is not None and tokens(sz.group(1)) == {"KEY_L", "KEY_R"}, f"{fname}: SIZE is exactly KEY_L | KEY_R")
    check(b.count("gbscr_toggle_scale(") == 1, f"{fname}: the size toggle appears once, never on SELECT")
    check("PDNA_GBSCR_ACT_POCKET" in b and "PDNA_GBSCR_ACT_SIZE" not in b, f"{fname}: legend row 2 says POCKET, not SIZE")

bag = body((SRC / "pdna_gbbag.c").read_text(), "pdna_gbbag_gen1_screen")
bm = re.search(r"if \(k & \(([^)]*)\)\) \{\s*pocket = \(pocket == GBB_POCKET_ITEMS\)", bag)
check(bm is not None and tokens(bm.group(1)) == {"KEY_LEFT", "KEY_RIGHT", "KEY_SELECT"},
      "bag shell: exactly LEFT | RIGHT | SELECT switch ITEMS <-> PC")
pack = body((SRC / "pdna_gbpack.c").read_text(), "pdna_gbpack_gen2_screen")
pm = re.search(r"if \(k & KEY_SELECT\) \{(.*?)continue;\s*\}", pack, re.S)
sel = pm.group(1) if pm else ""
check("if (in_pc) { in_pc = false; cyc = 0; }" in sel and "else if (cyc == 3) in_pc = true;" in sel and "else cyc++;" in sel,
      "pack shell: SELECT cycles pocket 0..3, then the PC, then round")
check("sel = 0; top = 0;" in sel and "g2_pack_swap_active = false;" in sel and "g2pack_paint_list(" in sel and "g2pack_desc_label(gs, in_pc);" in sel,
      "pack shell: SELECT resets the cursor, disarms a swap, repaints list and label")
lay = (SRC / "pdna_layout.h").read_text()
check(re.search(r'#define PDNA_GBSCR_ACT_POCKET\s+"POCKET"', lay) is not None, 'PDNA_GBSCR_ACT_POCKET is "POCKET"')
print(f"host_p472fx2_sites_test: {'FAILED ' + str(fails) if fails else 'all ok'}")
sys.exit(1 if fails else 0)

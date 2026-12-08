#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-FX2 F1 sites pin: the ROM-fused Game Boy bag/pack shells use Gen 3's keys (Guy 2026-12-08).

Gen 3's art bag (pdna_bag.c) switches pocket on L, R, LEFT and RIGHT; Guy: "Gen 3 bag editor changes pockets with
left right. Not select. Other gens are the same." So in the shells:
  * the shell key mask holds KEY_L, KEY_R, KEY_SELECT, KEY_LEFT, KEY_RIGHT (whole tokens: KEY_L is inside KEY_LEFT);
  * the size toggle is exactly KEY_SELECT (gbscr_toggle_scale, once) and L/R never reach it;
  * the pocket branch is exactly LEFT | RIGHT | L | R (bag: ITEMS <-> PC; pack: four pockets, the PC, round) and
    SELECT never switches a pocket;
  * the shell legends carry PDNA_GBSCR_ACT_SIZE in row 2 and no POCKET define survives.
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
    sz = re.search(r"if \(k & ([A-Z_]+)\) \{ gbscr_toggle_scale\(gs\); continue; \}", b)
    check(sz is not None and sz.group(1) == "KEY_SELECT", f"{fname}: SIZE is exactly KEY_SELECT")
    check(b.count("gbscr_toggle_scale(") == 1, f"{fname}: the size toggle appears once, never on L/R")
    check("PDNA_GBSCR_ACT_SIZE" in b and "PDNA_GBSCR_ACT_POCKET" not in b, f"{fname}: legend row 2 says SIZE")
    pk = re.search(r"if \(k & \(([^)]*)\)\) \{[^\n]*\n\s*(?:pocket = \(pocket == GBB_POCKET_ITEMS\)|int c5 = in_pc)", b)
    check(pk is not None and tokens(pk.group(1)) == {"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R"},
          f"{fname}: exactly LEFT | RIGHT | L | R switch the pocket (no SELECT)")

pack = body((SRC / "pdna_gbpack.c").read_text(), "pdna_gbpack_gen2_screen")
check("(k & (KEY_RIGHT | KEY_R)) ? 1 : 4)) % 5;" in pack and "in_pc = (c5 == 4);" in pack and "if (!in_pc) cyc = c5;" in pack,
      "pack shell: pockets 0..3, then the PC, then round; R/RIGHT forward, L/LEFT back")
check("sel = 0; top = 0;" in pack and "g2_pack_swap_active = false;" in pack and "g2pack_pic_column(gs, cyc, in_pc, female);" in pack and "g2pack_desc_label(gs, in_pc);" in pack,
      "pack shell: a pocket switch resets the cursor, disarms a swap, redraws pic column and label")
lay = (SRC / "pdna_layout.h").read_text()
check("PDNA_GBSCR_ACT_POCKET" not in lay, "no PDNA_GBSCR_ACT_POCKET define left")
print(f"host_p472fx2_sites_test: {'FAILED ' + str(fails) if fails else 'all ok'}")
sys.exit(1 if fails else 0)

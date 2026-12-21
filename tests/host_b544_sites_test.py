#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b544_sites_test.py -- B544: the glove keeps its own palette bank, each pin shown RED on a mutant every run.

  P1 box_oam.c stores no colour into the glove bank (pal_obj_mem[PB_HAND * 16 + n]); the only writer is boxoam_glove_pal.
     (The Ruby/Sapphire ROM glove uses slots 2,3,4,5,7; the old item-glyph stores overwrote 4 and 5.)
  P2 every use of bank PB_HAND is the glove: place_hand's bank is PB_HAND or PB_HANDORG and draws TID_HAND, the grab fist
     is TID_GRAB, and boxoam_glove_pal is the only palette writer. Any other PB_HAND use is a new drawer to review.
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "source"
fails: list[str] = []


def strip(t: str) -> str:
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t: str, fn: str) -> str:
    m = re.search(r"(?m)^[A-Za-z_][^;{}\n]*\b" + re.escape(fn) + r"\s*\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(t) and d:
        d += (t[i] == "{") - (t[i] == "}")
        i += 1
    return t[m.start():i]


def p1(t: str) -> bool:
    t = strip(t)
    return not re.search(r"pal_obj_mem\s*\[\s*PB_HAND\s*\*\s*16\s*\+\s*[^\]]+\]", t)


def p2(t: str) -> bool:
    t = strip(t)
    ph = body(t, "place_hand")
    if not ph:
        return False
    ok = bool(re.search(r"int\s+bank\s*=\s*\(mode\s*==\s*BOXOAM_HAND_MOVE\)\s*\?\s*PB_HANDORG\s*:\s*PB_HAND\s*;", ph))
    ok = ok and bool(re.search(r"ATTR2_ID\(TID_HAND\)[^;]*ATTR2_PALBANK\(bank\)", ph))
    # outside place_hand: PB_HAND only at the define, the glove palette call, the grab fist, and the bank-13 reserve comment-free uses
    rest = t.replace(ph, "")
    uses = [m for m in re.finditer(r"\bPB_HAND\b", rest)]
    allowed = 0
    for m in uses:
        line = rest[rest.rfind("\n", 0, m.start()) + 1: rest.find("\n", m.end())]
        stmt = rest[rest.rfind(";", 0, m.start()) + 1: rest.find(";", m.end())]
        if line.lstrip().startswith("#define PB_HAND"):
            allowed += 1
        elif "boxoam_glove_pal(&pal_obj_mem[PB_HAND * 16]" in line:
            allowed += 1
        elif "ATTR2_ID(TID_GRAB)" in stmt and "ATTR2_PALBANK(PB_HAND)" in stmt:
            allowed += 1
    return ok and allowed == len(uses) and len(uses) >= 3


def check(name, ok):
    print(f"  {'ok  ' if ok else 'FAIL'} {name}")
    if not ok:
        fails.append(name)


oam = (SRC / "box_oam.c").read_text()
check("P1 no store into glove bank slots", p1(oam))
check("P2 every PB_HAND use is the glove (hand/grab/glove_pal)", p2(oam))

# mutants of the real text
m1 = oam.replace("  boxoam_glove_pal(&pal_obj_mem[PB_HAND * 16], 0);\n",
                 "  boxoam_glove_pal(&pal_obj_mem[PB_HAND * 16], 0);\n  pal_obj_mem[PB_HAND * 16 + 4] = RGB15(28, 24, 6);\n  pal_obj_mem[PB_HAND * 16 + 5] = RGB15(8, 6, 1);\n")
check("M1 item-glyph stores back goes RED", m1 != oam and p1(m1) is False)
m2 = oam.replace("ATTR2_ID(TID_GRAB) | ATTR2_PRIO(0) | ATTR2_PALBANK(PB_HAND)", "ATTR2_ID(TID_CITEM) | ATTR2_PRIO(0) | ATTR2_PALBANK(PB_HAND)")
check("M2 another tile drawn with bank 13 goes RED", m2 != oam and p2(m2) is False)
m3 = oam.replace("  boxoam_glove_pal(&pal_obj_mem[PB_HANDORG * 16], 1);\n",
                 "  boxoam_glove_pal(&pal_obj_mem[PB_HANDORG * 16], 1);\n  obj_set_attr(oe(OE_MARK0), 0, 0, ATTR2_ID(TID_CITEM) | ATTR2_PALBANK(PB_HAND));\n")
check("M3 a new bank-13 drawer goes RED", m3 != oam and p2(m3) is False)

print("FAILED" if fails else "all ok")
sys.exit(1 if fails else 0)

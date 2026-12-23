#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b541_sites_test.py -- B541: source pins, each shown RED on a mutant of the real text every run.

  S1 the box panel status tag is drawn on the Lv line (PDNA_BOX_LV_Y, x after the level text's pen), never at a row of its own.
  S2 the Gen-1/2 map panel dialogs (gb1p_ask / gb2p_ask) hide the glove before they draw, and the panel's erase puts it back.
  S3 box_oam.c's s_romhand_pal_ready reset in boxoam_enter is inside the !PDNA_HAND_ART_COMPILED guard that declares it.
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
    t = strip(t)
    m = re.search(r"(?m)^[A-Za-z_][^;{}\n]*\b" + re.escape(fn) + r"\s*\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(t) and d:
        d += (t[i] == "{") - (t[i] == "}")
        i += 1
    return t[m.start():i]


def tag_ok(box: str) -> bool:
    return (bool(re.search(r"ui_ptext\(\s*lv_end\s*\+\s*PDNA_BOX_ST_GAP\s*,\s*PDNA_BOX_LV_Y\s*,\s*UI_WARN", box))
            and bool(re.search(r"lv_end\s*=\s*ui_ptext\(\s*PDNA_BOX_LV_X\s*,\s*PDNA_BOX_LV_Y", box))
            and "PDNA_BOX_ST_Y" not in box)


def glove_ok(t1: str, t2: str, ask1: str, er1: str, ask2: str, er2: str) -> bool:
    def first_before(b: str, a: str, z: str) -> bool:
        return a in b and z in b and b.index(a) < b.index(z)
    return (first_before(ask1, "gbglove_dialog_hide()", "ui_clear()") and first_before(ask2, "gbglove_dialog_hide()", "ui_clear()")
            and "gbglove_panel(h->wide)" in er1 and "gbglove_panel(h->wide)" in er2
            and "gbglove_dialog_end();" in body((SRC / "gb_glove.c").read_text(), "gbglove_panel"))   # B567: it restores only clear of the text


def oam_ok(t: str) -> bool:
    t = strip(t)
    return bool(re.search(r"#if !PDNA_HAND_ART_COMPILED\s*\n\s*s_romhand_pal_ready\s*=\s*0;\s*\n\s*#endif\s*\n\s*boxoam_glove_pal\(&pal_obj_mem\[PB_HANDORG", t))


def run(box, g1, g2, oam):
    return (tag_ok(strip(box)),
            glove_ok(g1, g2, body(g1, "gb1p_ask"), body(g1, "gb1p_erase"), body(g2, "gb2p_ask"), body(g2, "gb2p_erase")),
            oam_ok(oam))


def check(name, ok):
    print(f"  {'ok  ' if ok else 'FAIL'} {name}")
    if not ok:
        fails.append(name)


box = (SRC / "pdna_box.c").read_text()
g1 = (SRC / "pdna_gbmap.c").read_text()
g2 = (SRC / "pdna_gbmap2.c").read_text()
oam = (SRC / "box_oam.c").read_text()

s1, s2, s3 = run(box, g1, g2, oam)
check("S1 tag on the Lv line", s1)
check("S2 glove hidden under panel dialogs, restored by the erase", s2)
check("S3 s_romhand_pal_ready reset inside its guard", s3)

# mutants: each must flip exactly its pin RED
m1 = box.replace("ui_ptext(lv_end + PDNA_BOX_ST_GAP, PDNA_BOX_LV_Y,", "ui_text(PDNA_BOX_LV_X, PDNA_BOX_ST_Y,")
check("M1 tag back on its own row goes RED", run(m1, g1, g2, oam)[0] is False and m1 != box)
m2 = g1.replace("gbglove_dialog_hide();", "")
check("M2 Gen-1 dialog without the hide goes RED", run(box, m2, g2, oam)[1] is False and m2 != g1)
m2b = g2.replace("gbglove_dialog_hide();", "")
check("M2b Gen-2 dialog without the hide goes RED", run(box, g1, m2b, oam)[1] is False and m2b != g2)
m3 = oam.replace("#if !PDNA_HAND_ART_COMPILED\n  s_romhand_pal_ready = 0;\n#endif\n", "  s_romhand_pal_ready = 0;\n")
check("M3 unguarded reset goes RED", run(box, g1, g2, m3)[2] is False and m3 != oam)

print(f"{'FAILED' if fails else 'all ok'}")
sys.exit(1 if fails else 0)

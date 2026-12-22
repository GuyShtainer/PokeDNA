#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b555ui_sites_test.py -- B555-UI site pins (text-level; pdna_main.c / pdna_gbmap.c do not build on the host).
1. The Transfers APPLY confirm line comes from xrc_apply_line (no raw "%d changes" siprintf left).
2. The Transfers list picks a row's ink through xrc_row_ink (a pending row keeps its mark under the cursor bar).
3. gbmk_draw skips an emblem over the place name on row 0 (gbmk_over_text(.., 0, 1, pcols)) as well as over the HUD pair."""
import re, sys
from pathlib import Path
R = Path(__file__).resolve().parent.parent / "source"

def code(p):
    s = (R / p).read_text()
    s = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)

def body(src, head):
    i = src.find(head)
    if i < 0: return ""
    j = src.find("{", i); d = 0
    for k in range(j, len(src)):
        d += src[k] == "{"; d -= src[k] == "}"
        if d == 0: return src[i:k + 1]
    return ""

fails = []
main, gm = code("pdna_main.c"), code("pdna_gbmap.c")
if '"%d changes' in main or "changes, %d deletes" in main: fails.append("pdna_main.c: a raw plural apply line is back")
if not re.search(r"xrc_apply_line\(l1, n, ndel\)", main): fails.append("pdna_main.c: the apply confirm does not use xrc_apply_line")
pl = body(main, "static void __attribute__((noinline)) xrc_paint_list(")
if "xrc_row_ink(s, pending, kept)" not in pl: fails.append("xrc_paint_list: the ink is not xrc_row_ink(selected, pending, kept)")
if re.search(r"s \? UI_SELTEXT : \(pending", pl): fails.append("xrc_paint_list: the cursor ink beats the pending ink again")
dr = body(gm, "static void gbmk_draw(")
if not re.search(r"gbmk_over_text\(cx, cy, msz, 0, 1, pcols\)\) continue", dr): fails.append("gbmk_draw: no skip over the place name on row 0")
if not re.search(r"gbmk_over_text\(cx, cy, msz, st->hud_row, 2, hcols\)\) continue", dr): fails.append("gbmk_draw: the HUD-pair skip is gone")
if not re.search(r"pcols = gbscr_text_cols\(PDNA_GEN1, st->pl\)", dr): fails.append("gbmk_draw: pcols is not the place name's own width")
print("host_b555ui_sites: %d failed" % len(fails))
for f in fails: print("FAIL:", f)
sys.exit(1 if fails else 0)

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b555ui_sites_test.py -- B555-UI site pins (text-level; pdna_main.c / pdna_gbmap.c do not build on the host).
1. The Transfers APPLY confirm line comes from xrc_apply_line (no raw "%d changes" siprintf left).
2. The Transfers list picks a row's ink through xrc_row_ink (a pending row keeps its mark under the cursor bar).
3. gbmk_draw (and gbmk2_draw, Gen 2) keeps the place name, hint and zoom label an OPAQUE box (r3): every gbmk_emblem call gets the text rects, and
   gbmk_in_text drops every emblem pixel inside a rect whatever lies under it (no framebuffer read), and the older HUD-pair skip stays as it was; no row-0 skip is left.
5. (B558-F6) while the "off the next map" note is up (st->seam_note, set where the note is painted, cleared at the next key) its two rows
   (GBSCR_ROWS - 3 and - 2) join the opaque text rects in gbmk_draw / gbmk2_draw; the rect array holds the five boxes.
4. The discard confirm comes from xrc_choices_line (no raw "%d choices lost" left)."""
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
main, gm, gm2 = code("pdna_main.c"), code("pdna_gbmap.c"), code("pdna_gbmap2.c")
if '"%d changes' in main or "changes, %d deletes" in main: fails.append("pdna_main.c: a raw plural apply line is back")
if not re.search(r"xrc_apply_line\(l1, n, ndel\)", main): fails.append("pdna_main.c: the apply confirm does not use xrc_apply_line")
pl = body(main, "static void __attribute__((noinline)) xrc_paint_list(")
if "xrc_row_ink(s, pending, kept)" not in pl: fails.append("xrc_paint_list: the ink is not xrc_row_ink(selected, pending, kept)")
if re.search(r"s \? UI_SELTEXT : \(pending", pl): fails.append("xrc_paint_list: the cursor ink beats the pending ink again")
dr = body(gm, "static void gbmk_draw(")
if "gbmk_over_text" in gm or "gbmk_clip" in gm: fails.append("pdna_gbmap.c: the row-0 skip (gbmk_clip) is back")
if not re.search(r"cy < st->hud_row \+ 2 && cy \+ msz > st->hud_row && cx < hcols\) continue", dr): fails.append("gbmk_draw: the HUD-pair skip is not the original rule")
if len(re.findall(r"gbmk_emblem\([^;]*?txt, nt\)", dr, flags=re.S)) != 5: fails.append("gbmk_draw: not every emblem call gets the text rects")
if "GBSCR_ROWS - 1, gbscr_text_cols(PDNA_GEN1, PDNA_GBMAP_HINT)" not in dr: fails.append("gbmk_draw: the hint row is not a text rect")
if "gbscr_text_cols(PDNA_GEN1, st->pl)" not in dr: fails.append("gbmk_draw: the place name is not a text rect")
ink = body(gm, "static bool gbmk_in_text(")
if "return true;" not in ink or "m3_mem" in ink or "RGB15" in ink: fails.append("gbmk_in_text: not an opaque box any more (a framebuffer read or colour compare is back)")
em = body(gm, "static void gbmk_emblem(")
if "gbmk_in_text(t, nt, x0 + x, y0 + y)" not in em: fails.append("gbmk_emblem: the per-pixel text check is gone")
if '"%d choices lost"' in main or not re.search(r"xrc_choices_line\(l1, pending\)", main): fails.append("pdna_main.c: the discard confirm does not use xrc_choices_line")
d2 = body(gm2, "static void gbmk2_draw(")
if len(re.findall(r"gbmk2_emblem\([^;]*?txt, nt\)", d2, flags=re.S)) != 5: fails.append("gbmk2_draw: not every emblem call gets the text rects")
if "gbscr_text_cols(PDNA_GEN2, st->pl)" not in d2 or "GBSCR_ROWS - 1, gbscr_text_cols(PDNA_GEN2, PDNA_GBMAP_HINT)" not in d2: fails.append("gbmk2_draw: the place name / hint row is not a text rect")
if "GBMAP2_ZOOM_HINT_COL, GBSCR_ROWS - 1" not in d2: fails.append("gbmk2_draw: the zoom label is not a text rect")
i2 = body(gm2, "static bool gbmk2_in_text(")
if "return true;" not in i2 or "m3_mem" in i2 or "RGB15" in i2: fails.append("gbmk2_in_text: not an opaque box any more (a framebuffer read or colour compare is back)")
if "gbmk2_in_text(t, nt, x0 + x, y0 + y)" not in body(gm2, "static void gbmk2_emblem("): fails.append("gbmk2_emblem: the per-pixel text check is gone")
for nm, src, dr_, cols, gen in (("gbmk_draw", gm, dr, "gbmk", "PDNA_GEN1"), ("gbmk2_draw", gm2, d2, "gbmk2", "PDNA_GEN2")):
    sq = re.sub(r"\s+", " ", dr_)
    for row, ln in ((3, "L1"), (2, "L2")):
        want = f"if (st->seam_note) {{" if row == 3 else ""
        if not re.search(r"gbscr_cell_rect\(0, GBSCR_ROWS - %d, gbscr_text_cols\(%s, PDNA_GBMAP_SEAM_%s\), 1, &txt\[nt\]\.x0" % (row, gen, ln), sq):
            fails.append(f"{nm}: the note row GBSCR_ROWS - {row} is not an opaque text rect (B558-F6)")
    if not re.search(r"if \(st->seam_note\) \{[^}]*GBSCR_ROWS - 3[^}]*GBSCR_ROWS - 2[^}]*\}", sq): fails.append(f"{nm}: the note rects are not gated on st->seam_note (B558-F6)")
    if not re.search(r"txt\[5\]", sq): fails.append(f"{nm}: the rect array does not hold the five boxes (B558-F6)")
for nm, src, fn in (("gbmap", gm, "gbmap_seam_note(&gs); st.seam_note = true;"), ("gbmap2", gm2, "gbmap2_seam_note(&gs); st.seam_note = true;")):
    if fn not in src or "st.seam_note = false;" not in src: fails.append(f"pdna_{nm}.c: the note flag is not set with the note and cleared at the next key (B558-F6)")
BOX = "x >= t[i].x0 && x < t[i].x1 && y >= t[i].y0 && y < t[i].y1"
if BOX not in ink: fails.append("gbmk_in_text: the box test is not the half-open rect x0<=x<x1, y0<=y<y1")
if BOX not in i2: fails.append("gbmk2_in_text: the box test is not the half-open rect x0<=x<x1, y0<=y<y1")
print("host_b555ui_sites: %d failed" % len(fails))
for f in fails: print("FAIL:", f)
sys.exit(1 if fails else 0)

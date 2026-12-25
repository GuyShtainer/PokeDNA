#!/usr/bin/env python3
"""B567-F6 sites: rows 5, 6, 8 and 11 live in tonc drawing code no host build can run.

Each pin is shown RED on a mutated copy of the source, so a pin that matches nothing fails the test.
    python3 tests/host_b567_f6_sites_test.py
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = {n: open(os.path.join(HERE, "..", "source", n)).read() for n in ("pdna_main.c", "pdna_hist.c", "pdna_bag.c", "pdna_gen12.c", "bag_bg.h")}


def body(src, head):
    """The function starting at `head`, up to its closing brace in column 0."""
    i = src.find(head)
    if i < 0:
        return ""
    j = src.find("\n}", i)
    return src[i:j] if j > 0 else ""


def popups_share_arrows(s):
    ro = body(s["pdna_main.c"], "static bool app_mon_menu_readonly(uint8_t* rec, bool is_party, const PkMon* m0, RoMode mode) {")
    full = s["pdna_main.c"]
    return ("popup_more_arrows(mx, y + PDNA_ROMENU_HEAD_PAD, top, vis, n);" in ro
            and full.count("popup_more_arrows(mx, my + PDNA_MONMENU_HEAD, top, vis, n);") == 1)


def arrows_both_ways(s):
    b = body(s["pdna_main.c"], "static void __attribute__((noinline)) popup_more_arrows(")
    return "if (top > 0)" in b and "if (top + vis < n)" in b


def copy_needs_a_paste(s):
    ro = body(s["pdna_main.c"], "static bool app_mon_menu_readonly(uint8_t* rec, bool is_party, const PkMon* m0, RoMode mode) {")
    g = s["pdna_gen12.c"]
    hook = lambda name: ".editable = gb_editable_hook" in g.split("static const AppSrcOps %s = {" % name, 1)[1].split("};", 1)[0]
    return ("if (!locked && !(g_src_ops && g_src_ops->editable)) { lab[n] = PDNA_LBL_COPY;" in ro
            and hook("k_gb_ops_gen1") and hook("k_gb_ops_gen2") and not hook("k_gb_ops_ro")   # the hook must be set, or the row never hides
            and "if (app_gen3_pc_live()) { lab[n]=PDNA_LBL_COPY; act[n++]=A_COPY; }" in s["pdna_main.c"])


def root_marked(s):
    b = body(s["pdna_hist.c"], "static void h_row(")
    i = b.find("} else if (has_root) {")
    return i > 0 and re.search(r'if \(jrnapp_cursor\(\) == 0\) ui_ptext\(4, y, [^;]*">"\);', b[i:]) is not None


def frlg_unruled(s):
    lst = body(s["pdna_bag.c"], "static void draw_list(")
    cur = body(s["pdna_bag.c"], "static void __attribute__((noinline)) box_off(")
    move = body(s["pdna_bag.c"], "static void draw_cursor(")
    pane = body(s["pdna_bag.c"], "static void __attribute__((noinline)) pane_unrule(")
    put = body(s["pdna_bag.c"], "static void pane_restore(")
    row = "pane_restore(bg, L, g, y - BAG_ROW_TEXT, BAG_ROW_H);" in body(s["pdna_bag.c"], "static void __attribute__((noinline)) draw_row(")
    row = row and "box_off(bg, L, g, old - top);" in move
    below = "pane_restore(bg, L, g, below," in lst
    cursor = cur.count("pane_restore(bg, L, g, y") == 2 and "if (g == PK_FRLG) pane_unrule(L, L->list_x0, y," in put
    flat = "const u16 flat = vid_mem[" in pane and "line[L->list_x0] == flat && line[L->list_x1 - 1] == flat" in pane
    return bool(row and below and cursor and flat)


def desc_clear_of_box(s):
    """The description is painted after the list, so its rect may not reach the box's sides (list_x0 - 1, list_x1)."""
    rows = re.findall(r"/\* PK_\w+\s*\*/ \{\s*([\d,\s]+)", s["bag_bg.h"])
    if len(rows) != 3:
        return False
    for row in rows:
        lx0, ly0, lx1, ly1, dx0, dy0, dx1, dy1 = [int(v) for v in row.replace("\n", " ").split(",")[:8]]
        if dx0 <= lx1 and dx1 > lx0 - 1 and dy0 <= ly1 and dy1 > ly0:
            return False
    return True


PINS = [
    ("row 5: both mon popups draw the more-rows arrows", popups_share_arrows, "pdna_main.c",
     "    popup_more_arrows(mx, y + PDNA_ROMENU_HEAD_PAD, top, vis, n);\n", ""),
    ("row 5: the helper still draws the up and the down arrow", arrows_both_ways, "pdna_main.c",
     "    if (top + vis < n)\n      ui_fill_rect(mx + PDNA_MONMENU_ARROW_X", "    if (0)\n      ui_fill_rect(mx + PDNA_MONMENU_ARROW_X"),
    ("row 6: no COPY on a resident Game Boy save", copy_needs_a_paste, "pdna_main.c",
     "if (!locked && !(g_src_ops && g_src_ops->editable)) { lab[n]", "if (!locked) { lab[n]"),
    ("row 6: no COPY on the Bank visited from one", copy_needs_a_paste, "pdna_main.c",
     "if (app_gen3_pc_live()) { lab[n]=PDNA_LBL_COPY; act[n++]=A_COPY; }", "lab[n]=PDNA_LBL_COPY; act[n++]=A_COPY;"),
    ("row 8: History's root row is marked at cursor 0 only", root_marked, "pdna_hist.c",
     "if (jrnapp_cursor() == 0) ui_ptext(4, y,", "if (jrnapp_cursor() != 0) ui_ptext(4, y,"),
    ("row 11: FireRed rows are unruled", frlg_unruled, "pdna_bag.c",
     "  pane_restore(bg, L, g, y - BAG_ROW_TEXT, BAG_ROW_H);\n", "  bg_restore(bg, L->list_x0, y - BAG_ROW_TEXT, 120, BAG_ROW_H);\n"),
    ("row 11: the strip under the last row too", frlg_unruled, "pdna_bag.c",
     "  if (below < L->list_y1) pane_restore(bg, L, g, below, L->list_y1 - below);\n", ""),
    ("row 11: the box's lines too", frlg_unruled, "pdna_bag.c",
     "  if (g == PK_FRLG) pane_unrule(L, L->list_x0, y,", "  if (0) pane_unrule(L, L->list_x0, y,"),
    ("the bag's description stays clear of the selection box", desc_clear_of_box, "bag_bg.h",
     "0, 104, 111, 152,", "0, 104, 112, 152,"),
]

bad = 0
for what, pin, name, old, new in PINS:
    ok = pin(SRC)
    if SRC[name].count(old) != 1:
        red = False
    else:
        red = not pin(dict(SRC, **{name: SRC[name].replace(old, new)}))
    bad += not (ok and red)
    print("%-4s %s (mutant %s)" % ("ok" if ok and red else "FAIL", what, "RED" if red else "NOT red"))
print("b567-f6 sites: %d pins, %d bad" % (len(PINS), bad))
sys.exit(1 if bad else 0)

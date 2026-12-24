#!/usr/bin/env python3
"""B567-F6 sites: rows 5, 6, 8 and 11 live in tonc drawing code no host build can run.

Each pin is shown RED on a mutated copy of the source, so a pin that matches nothing fails the test.
    python3 tests/host_b567_f6_sites_test.py
"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = {n: open(os.path.join(HERE, "..", "source", n)).read() for n in ("pdna_main.c", "pdna_hist.c", "pdna_bag.c")}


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
    return ("if (!locked && !(g_src_ops && g_src_ops->edit)) { lab[n] = PDNA_LBL_COPY;" in ro
            and "if (app_gen3_pc_live()) { lab[n]=PDNA_LBL_COPY; act[n++]=A_COPY; }" in s["pdna_main.c"])


def root_marked(s):
    b = body(s["pdna_hist.c"], "static void h_row(")
    i = b.find("} else if (has_root) {")
    return i > 0 and re.search(r'if \(jrnapp_cursor\(\) == 0\) ui_ptext\(4, y, [^;]*">"\);', b[i:]) is not None


def frlg_unruled(s):
    lst = body(s["pdna_bag.c"], "static void draw_list(")
    cur = body(s["pdna_bag.c"], "static void draw_cursor(")
    pane = body(s["pdna_bag.c"], "static void __attribute__((noinline)) pane_unrule(")
    row = re.search(r"bg_restore\(bg, L->list_x0, y - 1, [^;]*;\s*if \(g == PK_FRLG\) pane_unrule\(L, L->list_x0, y - 1,", lst)
    below = re.search(r"bg_restore\(bg, L->list_x0, below, [^;]*;\s*if \(g == PK_FRLG\) pane_unrule\(L, L->list_x0, below,", lst)
    cursor = "if (g == PK_FRLG) pane_unrule(L, L->list_x0 + BAG_CUR_DX, L->list_y0," in cur
    flat = "const u16 flat = vid_mem[" in pane and "line[L->list_x0] == flat && line[L->list_x1 - 1] == flat" in pane
    return bool(row and below and cursor and flat)


PINS = [
    ("row 5: both mon popups draw the more-rows arrows", popups_share_arrows, "pdna_main.c",
     "    popup_more_arrows(mx, y + PDNA_ROMENU_HEAD_PAD, top, vis, n);\n", ""),
    ("row 5: the helper still draws the up and the down arrow", arrows_both_ways, "pdna_main.c",
     "    if (top + vis < n)\n      ui_fill_rect(mx + PDNA_MONMENU_ARROW_X", "    if (0)\n      ui_fill_rect(mx + PDNA_MONMENU_ARROW_X"),
    ("row 6: no COPY on a resident Game Boy save", copy_needs_a_paste, "pdna_main.c",
     "if (!locked && !(g_src_ops && g_src_ops->edit)) { lab[n]", "if (!locked) { lab[n]"),
    ("row 6: no COPY on the Bank visited from one", copy_needs_a_paste, "pdna_main.c",
     "if (app_gen3_pc_live()) { lab[n]=PDNA_LBL_COPY; act[n++]=A_COPY; }", "lab[n]=PDNA_LBL_COPY; act[n++]=A_COPY;"),
    ("row 8: History's root row is marked at cursor 0 only", root_marked, "pdna_hist.c",
     "if (jrnapp_cursor() == 0) ui_ptext(4, y,", "if (jrnapp_cursor() != 0) ui_ptext(4, y,"),
    ("row 11: FireRed rows are unruled", frlg_unruled, "pdna_bag.c",
     "if (g == PK_FRLG) pane_unrule(L, L->list_x0, y - 1,", "if (g == PK_RS) pane_unrule(L, L->list_x0, y - 1,"),
    ("row 11: the strip under the last row too", frlg_unruled, "pdna_bag.c",
     "    if (g == PK_FRLG) pane_unrule(L, L->list_x0, below, L->list_x1 - L->list_x0, L->list_y1 - below);\n", ""),
    ("row 11: the cursor column too", frlg_unruled, "pdna_bag.c",
     "  if (g == PK_FRLG) pane_unrule(L, L->list_x0 + BAG_CUR_DX,", "  if (0) pane_unrule(L, L->list_x0 + BAG_CUR_DX,"),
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

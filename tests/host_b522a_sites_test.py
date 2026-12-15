#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B522-A sites pin: the glove on the party panel and CANCEL, the carried mon riding it, the tab glove right of its
label (tab_glove_xy), and the glove export the maps use (boxoam_glove_pal / boxoam_glove_upload).

Usage: host_b522a_sites_test.py [source-dir]   |   --mutants   (each named mutant, on a scratch copy, must go RED)."""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"


def strip(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def body(name, text):
    """Function body (comment-stripped) of the definition `name(...) {` at line start, brace-matched."""
    m = re.search(r"^[A-Za-z_][^\n;{]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", text, re.M)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(text) and d:
        d += (text[i] == "{") - (text[i] == "}")
        i += 1
    return strip(text[m.start():i])


def pins(src):
    f = []
    box = (Path(src) / "pdna_box.c").read_text()
    oam = (Path(src) / "box_oam.c").read_text()
    hdr = (Path(src) / "box_oam.h").read_text()
    sbox, soam = strip(box), strip(oam)

    ov = body("party_strip_overlay", box)
    if not re.search(r"if \(focus == PCP_FOCUS_PANEL\)\s*pcp_glove\(sel, rows\);", ov):
        f.append("PANEL branch does not call pcp_glove(sel, rows)")
    if "boxoam_strip_hide_cursor();" in ov:
        f.append("party_strip_overlay still calls boxoam_strip_hide_cursor (the hide came back)")
    pg = body("pcp_glove", box)
    if "gx = x0 + PDNA_PCP_ICON_DX + 3;" not in pg:
        f.append("panel glove x is not icon_x + 3")
    if "gy = y0 + PDNA_PCP_ICON_DY - 12;" not in pg:
        f.append("panel glove y is not icon_y - 12")
    if "gx = PDNA_PCP_CANCEL_X0 + 8 - BOXOAM_GLOVE_TIP_X;" not in pg or \
       "gy = PDNA_PCP_CANCEL_Y0 + 6 - BOXOAM_GLOVE_TIP_Y;" not in pg:
        f.append("CANCEL glove anchor is not (X0+8-3, Y0+6-19)")
    if "boxoam_panel_glove(gx, gy," not in pg:
        f.append("pcp_glove does not call boxoam_panel_glove at the anchor")
    if "boxoam_carry_held_at(gx, gy," not in pg or "boxoam_carry_badge_at(gx, gy," not in pg:
        f.append("carried mon/badge do not ride the panel glove anchor (_at calls)")

    if not body("tab_glove_xy", oam):
        f.append("tab_glove_xy missing")
    for fn in ("boxoam_cursor", "boxoam_carry_held", "boxoam_carry_badge"):
        b = body(fn, oam)
        if "tab_glove_xy(label_cx, label_w, title_row, &hx, &hy)" not in b:
            f.append(fn + " does not go through tab_glove_xy")
        if "label_cx - 13" in b:
            f.append(fn + " still anchors on label_cx - 13")
    if "boxoam_carry_held_at(fx, fy," not in body("boxoam_carry_held", oam):
        f.append("boxoam_carry_held does not call boxoam_carry_held_at")
    if "boxoam_carry_badge_at(fx, fy," not in body("boxoam_carry_badge", oam):
        f.append("boxoam_carry_badge does not call boxoam_carry_badge_at")
    if "boxoam_panel_glove(int x, int y, int mode)" not in oam or "hide(OE_HAND)" not in body("boxoam_panel_glove", oam):
        f.append("boxoam_panel_glove missing or does not hide the box cursor sprites")

    if not re.search(r"#define BOXOAM_GLOVE_TIP_X 3\b", hdr) or not re.search(r"#define BOXOAM_GLOVE_TIP_Y 19\b", hdr):
        f.append("BOXOAM_GLOVE_TIP_X/Y are not 3/19")
    gp = body("boxoam_glove_pal", oam)
    if not re.search(r"if \(s_romhand\) \{.*s_romhand_pal_ready = rom_hand_pal\(s_romhand", gp, re.S):
        f.append("boxoam_glove_pal does not set s_romhand_pal_ready from rom_hand_pal when s_romhand is set")
    en = body("boxoam_enter", oam)
    if en.count("boxoam_glove_pal(") < 2:
        f.append("boxoam_enter does not call boxoam_glove_pal for both banks")
    if soam.count("rom_hand_pal(") != 1:
        f.append("rom_hand_pal is read in more than one place in box_oam.c (second inline copy)")
    if not re.search(r"MUST call boxoam_glove_pal before\s*\*?\s*boxoam_glove_upload", hdr):
        f.append("box_oam.h lost the pal-before-upload note")
    return f


def last_replace(old, new):
    def fn(t):
        i = t.rindex(old)
        return t[:i] + new + t[i + len(old):]
    return fn


def rep(old, new):
    return lambda t: t.replace(old, new, 1)


TAB = "tab_glove_xy(label_cx, label_w, title_row, &hx, &hy);"
MUTANTS = [
    ("a restore the hide call", "pdna_box.c", rep("      pcp_glove(sel, rows);", "      boxoam_strip_hide_cursor();")),
    ("b icon_y-12 -> -8", "pdna_box.c", rep("gy = y0 + PDNA_PCP_ICON_DY - 12;", "gy = y0 + PDNA_PCP_ICON_DY - 8;")),
    ("c CANCEL x +8", "pdna_box.c", rep("PDNA_PCP_CANCEL_X0 + 8 - BOXOAM_GLOVE_TIP_X", "PDNA_PCP_CANCEL_X0 + 16 - BOXOAM_GLOVE_TIP_X")),
    ("d one tab caller back to label_cx-13", "box_oam.c", last_replace(TAB, "{ hx = label_cx - 13; hy = 2; }")),
    ("e TIP_Y 19 -> 0", "box_oam.h", rep("#define BOXOAM_GLOVE_TIP_Y 19", "#define BOXOAM_GLOVE_TIP_Y 0")),
    ("f drop the s_romhand_pal_ready set", "box_oam.c", rep("s_romhand_pal_ready = rom_hand_pal(s_romhand", "int ok_unused = rom_hand_pal(s_romhand")),
    ("g carry badge stops using _at", "box_oam.c", rep("boxoam_carry_badge_at(fx, fy, mark, color);", "")),
    ("h enter reads the palette inline again", "box_oam.c", rep("  boxoam_glove_pal(&pal_obj_mem[PB_HAND * 16], 0);", "  uint16_t q[16]; (void)rom_hand_pal(s_romhand, q);")),
    ("i drop the pal-before-upload note", "box_oam.h", rep("MUST call boxoam_glove_pal before", "may call")),
]


def main():
    if "--mutants" not in sys.argv:
        f = pins(SRCDIR)
        for m in f:
            print("FAIL", m)
        print("host_b522a: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, fname, fn in MUTANTS:
        d = Path(tempfile.mkdtemp())
        for n in ("pdna_box.c", "box_oam.c", "box_oam.h"):
            shutil.copy(SRCDIR / n, d / n)
        t = (d / fname).read_text()
        t2 = fn(t)
        if t2 == t:
            print("  mutant", name, "pattern not found FAIL")
            bad += 1
            continue
        (d / fname).write_text(t2)
        red = bool(pins(d))
        print("  mutant", name, "RED" if red else "SURVIVED")
        bad += not red
        shutil.rmtree(d)
    return 1 if bad else 0


sys.exit(main())

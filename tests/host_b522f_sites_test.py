#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B522-F sites pin: the glove sprite is the cursor on the Gen-1 and Gen-2 maps (gb_glove.c), the yellow cursor block is gone
(red player and green placing frames stay), the glove tip is the block's quarter point, orange only on a DRAWN marker,
gbglove_hide opens every loop iteration, gbglove_off runs on the exit.

Usage: host_b522f_sites_test.py [source-dir]   |   --mutants   (each named mutant, on a scratch copy, must go RED)."""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
FILES = ("pdna_gbmap.c", "pdna_gbmap2.c", "gb_glove.c", "gb_glove.h")


def strip(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def body(name, text):
    m = re.search(r"^[A-Za-z_][^\n;{]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", text, re.M)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(text) and d:
        d += (text[i] == "{") - (text[i] == "}")
        i += 1
    return strip(text[m.start():i])


def loop_of(view):
    """The view's main `for (;;) {` body (first one after gbglove_on)."""
    i = view.index("gbglove_on();")
    j = view.index("for (;;) {", i)
    k, d = j + len("for (;;) {"), 1
    while k < len(view) and d:
        d += (view[k] == "{") - (view[k] == "}")
        k += 1
    return view[j:k], view[k:]


def pins(src):
    f = []
    s1 = (Path(src) / "pdna_gbmap.c").read_text()
    s2 = (Path(src) / "pdna_gbmap2.c").read_text()
    gg = (Path(src) / "gb_glove.c").read_text()
    for tag, s, ov, glove, drawn, kinds, view_name in (
        ("Gen 1", s1, "gbmap1_overlay", "gbmap1_glove", "gbmk_drawn", ("PERSON", "TRAINER", "ITEM", "HIDDEN", "COIN", "DOOR"), "pdna_gbmap_view"),
        ("Gen 2", s2, "gbmap2_overlay", "gbmap2_glove", "gbmk2_drawn", ("PERSON", "TRAINER", "ITEM", "HIDDEN", "DOOR"), None),
    ):
        o = body(ov, s)
        if not o:
            f.append(tag + ": overlay missing")
        if "RGB15(31, 29, 4)" in strip(s):
            f.append(tag + ": the yellow cursor colour RGB15(31, 29, 4) is back")
        if "RGB15(31, 4, 4)" not in o:
            f.append(tag + ": red player frame gone from the overlay")
        if "RGB15(4, 31, 4)" not in o:
            f.append(tag + ": green placing frame gone from the overlay")
        g = body(glove, s)
        if not g:
            f.append(tag + ": glove helper missing")
        if not re.search(r"gbglove_place\(x0 \+ \(x1 - x0\) / 4, y0 \+ \(y1 - y0\) / 4, hot\)", g):
            f.append(tag + ": the tip is not the block's quarter point")
        if "gbscr_cell_rect(rx * cs, ry * cs, cs, cs," not in g:
            f.append(tag + ": the glove rect is not the cursor block's gbscr_cell_rect with cs")
        d = body(drawn, s)
        if not re.search(r"m->gone", d):
            f.append(tag + ": the shared drawn predicate lost the gone check")
        if not re.search(r"\bhot\b\s*=\s*m && " + drawn + r"\(m\)", g.replace("const bool hot =", "hot =")):
            f.append(tag + ": the orange predicate does not require a drawn marker")
        for k in kinds:
            if re.search(r"GBMK2?_" + k + r"\b", g) is None:
                f.append(tag + ": the orange predicate lacks kind " + k)
        if tag == "Gen 2" and "COIN" in g:
            f.append("Gen 2 names a coin kind")
        dr = body("gbmk_draw" if tag == "Gen 1" else "gbmk2_draw", s)
        if "!" + drawn + "(m)) continue;" not in dr:
            f.append(tag + ": the marker drawing does not use the shared drawn predicate")
        if tag == "Gen 1":
            pass
        vi = s.index("gbglove_on();")
        view = s[: s.index("\n}\n", vi) + 3]
        loop, tail = loop_of(view)
        first = re.search(r"\w+\(", loop)
        if not first or first.group(0) != "gbglove_hide(":
            f.append(tag + ": gbglove_hide is not the first call of the loop iteration")
        if view.count("gbglove_on();") != 1:
            f.append(tag + ": gbglove_on is not called exactly once")
        ovi = loop.find(ov + "(&st")
        gli = loop.find(glove + "(&st")
        if ovi < 0 or gli < ovi:
            f.append(tag + ": gbglove helper is not called after the overlay")
        pi = loop.find("if (panel_now) {")
        if not (0 <= gli < pi):
            f.append(tag + ": the glove is not placed before the panel opens (the panel must keep it)")
        if "gbglove_off();" not in tail or tail.index("gbglove_off();") > (tail.index("gbscr_close(&gs);") if "gbscr_close(&gs);" in tail else 10**9):
            f.append(tag + ": gbglove_off is not called before gbscr_close on the exit")

    gon = body("gbglove_on", gg)
    if not gon:
        f.append("gbglove_on missing")
    pi, ui = gon.find("boxoam_glove_pal("), gon.find("boxoam_glove_upload(")
    if not (0 <= pi < ui):
        f.append("gb_glove.c: boxoam_glove_pal does not come before boxoam_glove_upload")
    if gon.count("boxoam_glove_pal(") != 2 or "PB" in gon and False:
        f.append("gb_glove.c: gbglove_on does not source both palette banks")
    if "app_gb_wallpaper_rom_open" in strip(gg):
        f.append("gb_glove.c calls app_gb_wallpaper_rom_open")
    if "boxoam_glove_upload(GG_TID, 0)" not in gon or not re.search(r"#define GG_TID\s+512\b", gg):
        f.append("gb_glove.c: the tiles do not go to OBJ tile 512 (the first Mode-3 tile)")
    if "DCNT_OBJ" not in gon or "DCNT_OBJ" not in body("gbglove_off", gg):
        f.append("gb_glove.c: OBJ not switched on/off")
    if "gbglove_hide();" not in body("gbglove_off", gg) or "&= ~DCNT_OBJ" not in body("gbglove_off", gg):
        f.append("gbglove_off does not hide and clear DCNT_OBJ")
    if "- BOXOAM_GLOVE_TIP_X" not in body("gbglove_place", gg) or "- BOXOAM_GLOVE_TIP_Y" not in body("gbglove_place", gg):
        f.append("gbglove_place does not subtract the glove tip offset")
    if not re.search(r"orange \? GG_BANK_OR : GG_BANK_WH", gg):
        f.append("gb_glove.c: orange does not pick bank 14")
    return f


def rep(old, new, last=False):
    def fn(t):
        i = t.rindex(old) if last else t.index(old)
        return t[:i] + new + t[i + len(old):]
    return fn


MUTANTS = [
    ("a yellow block back (Gen 1)", "pdna_gbmap.c", rep("  if (!placing) return;\n", "  m3_frame(0, 0, 3, 3, RGB15(31, 29, 4));\n  if (!placing) return;\n")),
    ("b yellow block back (Gen 2)", "pdna_gbmap2.c", rep("  if (placing) gbmap2_frame(st, cbx, cby, RGB15(4, 31, 4));", "  gbmap2_frame(st, cbx, cby, placing ? RGB15(4, 31, 4) : RGB15(31, 29, 4));")),
    ("c drop the gone check (Gen 1)", "pdna_gbmap.c", rep("const bool hot = m && gbmk_drawn(m) &&", "const bool hot = m &&")),
    ("d drop the gone check (Gen 2)", "pdna_gbmap2.c", rep("const bool hot = m && gbmk2_drawn(m) &&", "const bool hot = m &&")),
    ("e skip gbglove_off (Gen 1)", "pdna_gbmap.c", rep("  gbglove_off();   /* B522-F: OBJ back off", "  /* B522-F: OBJ back off")),
    ("f skip gbglove_off (Gen 2)", "pdna_gbmap2.c", rep("  gbglove_off();   /* B522-F: OBJ back off", "  /* B522-F: OBJ back off")),
    ("g tip at the rect centre (Gen 1)", "pdna_gbmap.c", rep("gbglove_place(x0 + (x1 - x0) / 4, y0 + (y1 - y0) / 4, hot);", "gbglove_place(x0 + (x1 - x0) / 2, y0 + (y1 - y0) / 2, hot);")),
    ("h tip at the rect centre (Gen 2)", "pdna_gbmap2.c", rep("gbglove_place(x0 + (x1 - x0) / 4, y0 + (y1 - y0) / 4, hot);", "gbglove_place(x0 + (x1 - x0) / 2, y0 + (y1 - y0) / 2, hot);")),
    ("i drop the loop-top hide (Gen 1)", "pdna_gbmap.c", rep("    gbglove_hide();   /* B522-F: first,", "    /* B522-F: first,")),
    ("j drop the loop-top hide (Gen 2)", "pdna_gbmap2.c", rep("    gbglove_hide();   /* B522-F: first,", "    /* B522-F: first,")),
    ("k upload before pal", "gb_glove.c", rep("  boxoam_glove_pal(&pal_obj_mem[GG_BANK_OR * 16], 1);\n  boxoam_glove_pal(&pal_obj_mem[GG_BANK_WH * 16], 0);\n  boxoam_glove_upload(GG_TID, 0);",
                                                "  boxoam_glove_upload(GG_TID, 0);\n  boxoam_glove_pal(&pal_obj_mem[GG_BANK_OR * 16], 1);\n  boxoam_glove_pal(&pal_obj_mem[GG_BANK_WH * 16], 0);")),
    ("l call app_gb_wallpaper_rom_open", "gb_glove.c", rep("  boxoam_glove_upload(GG_TID, 0);", "  app_gb_wallpaper_rom_open();\n  boxoam_glove_upload(GG_TID, 0);")),
    ("m drop the red player frame (Gen 2)", "pdna_gbmap2.c", rep("gbmap2_frame(st, pbx, pby, RGB15(31, 4, 4));", "(void)pbx;")),
    ("n glove placed before the overlay (Gen 1)", "pdna_gbmap.c", rep("    gbmap1_overlay(&st, mk, map_id, block_px, block_py, cur_bx, cur_by, placing);\n    gbmap1_glove(&st, mk, cur_bx, cur_by);",
                                                                       "    gbmap1_glove(&st, mk, cur_bx, cur_by);\n    gbmap1_overlay(&st, mk, map_id, block_px, block_py, cur_bx, cur_by, placing);")),
    ("o hide rule copied not shared (Gen 1)", "pdna_gbmap.c", rep("if (!gbmk_drawn(m)) continue;", "if (m->gone && m->kind != GBMK_HIDDEN && m->kind != GBMK_COIN) continue;")),
]


def main():
    if "--mutants" not in sys.argv:
        f = pins(SRCDIR)
        for m in f:
            print("FAIL", m)
        print("host_b522f: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, fname, fn in MUTANTS:
        d = Path(tempfile.mkdtemp())
        for n in FILES:
            shutil.copy(SRCDIR / n, d / n)
        t = (d / fname).read_text()
        try:
            t2 = fn(t)
        except ValueError:
            t2 = t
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

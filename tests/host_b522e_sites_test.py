#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B522-E sites pin: the Gen-3 map pointer is the box glove (boxoam_glove_pal then boxoam_glove_upload), the fingertip sits
on the START tile (ppt/4 in from its corner), and the glove turns orange over a door / entrance / NPC / marker.

Usage: host_b522e_sites_test.py [source-dir]   |   --mutants   (each named mutant, on a scratch copy, must go RED)."""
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
    oam = (Path(src) / "map_oam.c").read_text()
    mp = (Path(src) / "pdna_map.c").read_text()
    soam = strip(oam)

    mi = body("moam_init", oam)
    if not mi:
        f.append("moam_init not found")
    ups = [m.start() for m in re.finditer(r"boxoam_glove_upload\(", mi)]
    pals = [m.start() for m in re.finditer(r"boxoam_glove_pal\(", mi)]
    if len(ups) != 2:
        f.append("moam_init calls boxoam_glove_upload %d times, want 2 (cursor + grab)" % len(ups))
    if len(pals) < 2:
        f.append("moam_init does not call boxoam_glove_pal for both white and orange")
    if ups and pals and max(pals) > min(ups):
        f.append("moam_init uploads a glove frame before boxoam_glove_pal has run (review F1)")
    if "hand_oam_cursor_tiles" in soam or "hand_oam_grab_tiles" in soam or "hand_oam_pal" in soam:
        f.append("map_oam.c still reads hand_oam_* directly (the drawn glove would shadow the ROM one)")
    if not re.search(r"boxoam_glove_upload\(\(uint16_t\)TID_HAND,\s*0", mi) or \
       not re.search(r"boxoam_glove_upload\(\(uint16_t\)TID_HAND_GRAB,\s*3", mi):
        f.append("moam_init does not upload CURSOR(0) to TID_HAND and GRAB(3) to TID_HAND_GRAB")
    if not re.search(r"s_hand_st\s*=\s*HAND_OK\s*;", mi):
        f.append("moam_init does not reset the hover cache (s_hand_st = HAND_OK clears HOVER_KNOWN)")

    ph = body("place_hand", oam)
    if "tip_x = 120 - s_ppt / 2 + s_ppt / 4" not in ph or "tip_y =  80 - s_ppt / 2 + s_ppt / 4" not in re.sub(r"\s+", " ", ph).replace("tip_y = 80", "tip_y =  80"):
        f.append("place_hand tip is not (120 - ppt/2 + ppt/4, 80 - ppt/2 + ppt/4)")
    if "hx = tip_x - BOXOAM_GLOVE_TIP_X;" not in ph or "hy = tip_y - BOXOAM_GLOVE_TIP_Y;" not in ph:
        f.append("place_hand does not subtract BOXOAM_GLOVE_TIP_X/Y")
    if "- 20" in ph:
        f.append("place_hand still has the old '- 20' offset")
    if "s_ppt < 16" not in ph or "s_carry" not in ph:
        f.append("place_hand lost the ppt<16 hide or the carry branch")

    mh = body("moam_hover", oam)
    if not re.search(r"\(s_hand_st & HOVER_KNOWN\)\s*&&\s*\(s_hand_st & HOVER_ON\)\s*==\s*want\)\s*return", mh):
        f.append("moam_hover does not return early when the state is unchanged")
    if "hand_pal_copy(" not in mh:
        f.append("moam_hover does not copy a parked palette into bank 13")
    hc = body("hand_pal_copy", oam)
    if "PB_HAND * 16" not in hc or "i < 16" not in hc:
        f.append("hand_pal_copy is not 16 halfwords into PB_HAND")

    hv = re.search(r"moam_hover\((.*?)\);", strip(mp), re.S)
    h = hv.group(1) if hv else ""
    for need in ("!v->carrying", "warp_at(v->cx, v->cy)", "sb_entrance_at(v->cx, v->cy)",
                 "moam_npc_at(v->cx, v->cy) != 0", "moam_marker_at(v->cx, v->cy, &"):
        if need not in h:
            f.append("pdna_map.c hover expression lacks " + need)
    return f


def rep(old, new):
    return lambda t: t.replace(old, new, 1)


MUTANTS = [
    ("a hy back to - 20", "map_oam.c", rep("hy = tip_y - BOXOAM_GLOVE_TIP_Y;", "hy = tip_y - 20;")),
    ("b drop moam_npc_at from hover", "pdna_map.c", rep("moam_npc_at(v->cx, v->cy) != 0 || moam_marker_at(v->cx, v->cy, &hvf)", "moam_marker_at(v->cx, v->cy, &hvf)")),
    ("c hover writes every frame", "map_oam.c", rep("if ((s_hand_st & HOVER_KNOWN) && (s_hand_st & HOVER_ON) == want) return;", "")),
    ("d restore memcpy32 of hand_oam tiles", "map_oam.c", rep("  boxoam_glove_upload((uint16_t)TID_HAND, 0 /* CURSOR */);", "  memcpy32((void*)0x06010000u, hand_oam_cursor_tiles, sizeof(hand_oam_cursor_tiles) / 4);\n  boxoam_glove_upload((uint16_t)TID_HAND, 0 /* CURSOR */);")),
    ("e drop hover-cache reset in moam_init", "map_oam.c", rep("s_hand_st = HAND_OK;      /* HOVER_KNOWN", "s_hand_st |= HAND_OK;      /* HOVER_KNOWN")),
    ("f upload before pal", "map_oam.c", rep("  boxoam_glove_upload((uint16_t)TID_HAND, 0 /* CURSOR */);\n  boxoam_glove_upload((uint16_t)TID_HAND_GRAB, 3 /* GRAB: fist */);\n",
                                             "")),
    ("g tip ppt/4 -> ppt/2", "map_oam.c", rep("int tip_x = 120 - s_ppt / 2 + s_ppt / 4;", "int tip_x = 120 - s_ppt / 2 + s_ppt / 2;")),
    ("h carry no longer forces white", "pdna_map.c", rep("moam_hover(!v->carrying &&", "moam_hover(")),
]


def mutant_f(t):
    """Move the two uploads ahead of the first boxoam_glove_pal call."""
    ups = "  boxoam_glove_upload((uint16_t)TID_HAND, 0 /* CURSOR */);\n  boxoam_glove_upload((uint16_t)TID_HAND_GRAB, 3 /* GRAB: fist */);\n"
    t2 = t.replace(ups, "", 1)
    k = t2.index("  boxoam_glove_pal((volatile")
    return t2[:k] + ups + t2[k:]


def main():
    if "--mutants" not in sys.argv:
        f = pins(SRCDIR)
        for m in f:
            print("FAIL", m)
        print("host_b522e: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, fname, fn in MUTANTS:
        if name.startswith("f "):
            fn = mutant_f
        d = Path(tempfile.mkdtemp())
        for n in ("map_oam.c", "pdna_map.c"):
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

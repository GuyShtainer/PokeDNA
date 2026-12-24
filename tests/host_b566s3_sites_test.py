#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b566s3_sites_test.py -- B566 slice 3: moving the own Secret Base from the map view, pinned with teeth.

The bytes of the move are pure C (tests/host_secretbase_test.c row 9). The wiring in pdna_map.c cannot be host-run, so it
is pinned on comment-stripped function bodies, and every pin is shown to FAIL on a mutant of the real source on every run:

  M1  the visit's switches are staged first, then the warp snapshot, then the move
  M2  the landing is read before anything changes
  M3  a refusal restores the warp and re-reads SaveBlock1; one held step "Move base"
  M4  a landing at the door moves the character's home; the remembered SELECT place is dropped
  M5  the ask: view-only/carrying keeps the old dialog, no base and STUCK stop, both questions honour B
  M6  a vacant entrance calls the two functions with a copy of the id; the HUD offers it only when it can be done
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

SRC = (Path(__file__).resolve().parent.parent / "source" / "pdna_map.c").read_text()


def strip(text: str) -> str:
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(text: str, name: str) -> str:
    """The body of the DEFINITION of `name` (a declaration or call is skipped)."""
    m = re.search(r"^[A-Za-z_][^\n;=]*\b" + name + r"\s*\([^;{]*\)\s*\{", text, flags=re.M)
    if not m:
        return ""
    depth, i = 1, m.end()
    while depth and i < len(text):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def before(b: str, first: str, then: str) -> bool:
    a, z = b.find(first), b.find(then)
    return 0 <= a < z


def m1(t):
    b = body(t, "base_move_do")
    return (before(b, "mgfx_exit();", "map_flags_stage();")
            and before(b, "map_flags_stage();", "g3warp_snapshot(v->sb1, v->sb2, snap);")
            and before(b, "g3warp_snapshot(v->sb1, v->sb2, snap);", "sb_move_own(")
            and before(b, "mgfx_enter();", "sprites_rearm();") and before(b, "sprites_rearm();", "map_switch("))


def m2(t):
    b = body(t, "base_move_do")
    return (before(b, "sb_landing(v->sb1, v->sb2, v->game, 0, SB_GONE, &w)", "sb_move_own(")
            and before(b, "sb_landing(", "map_flags_stage();"))


def m3(t):
    b = body(t, "base_move_do")
    no = b[b.find("} else {"):]
    return ('&& app_hold_sb12("Move base");' in b
            and "(!warp || g3warp_apply(v->sb1, v->sb2, v->game, &w))" in b
            and "const bool warp = land == SB_LAND_SAME || land == SB_LAND_DOOR;" in b
            and before(no, "g3warp_restore(v->sb1, v->sb2, snap);", "app_sb1_reload();")
            and "app_sb1_reload();" in no)


def m4(t):
    b = body(t, "base_move_do")
    ok = b[b.find("if (ok) {"):b.find("} else {")]
    return ("if (land == SB_LAND_DOOR) {" in ok
            and "v->home_group = w.group; v->home_num = w.num;" in ok
            and "v->home_x = w.x; v->home_y = w.y;" in ok
            and "v->have_away = false;" in ok
            and before(b, "v->have_away = false;", "sprites_rearm();"))


def m5(t):
    b = body(t, "base_move_ask")
    can = body(t, "base_move_can")
    return ("if (v->carrying || !app_can_edit() || !v->sb1) {" in b
            and "if (!base_move_can()) {" in b
            and "return !s_mv.carrying && app_can_edit() && own && own[0];" in can
            and "if (land == SB_LAND_STUCK) {" in b
            and len(re.findall(r"& KEY_A\)\) \{\s*dialog_done\(\);\s*return false;", b)) == 2
            and len(re.findall(r"return false;", b)) == 5 and b.count("return true;") == 1
            and "sb_move_own(" not in b and "app_hold_sb" not in b)


def m6(t):
    v = body(t, "map_view")
    return (re.search(r"const uint8_t id = se->id;\s*if \(base_move_ask\(id\)\) base_move_do\(id\);", v) is not None
            and 'se->occupied ? "START enter" : base_move_can() ? PDNA_SBM_HUD : "no base here"' in v)


def sub(old, new, nth=0):
    """A mutant: replace the nth occurrence of `old`; the run fails loudly if the anchor is gone."""
    def f(t):
        i = -1
        for _ in range(nth + 1):
            i = t.find(old, i + 1)
            if i < 0:
                raise SystemExit(f"mutant anchor gone: {old!r}")
        return t[:i] + new + t[i + len(old):]
    return f


def chain(*fs):
    def f(t):
        for g in fs:
            t = g(t)
        return t
    return f


PINS = (("M1", m1), ("M2", m2), ("M3", m3), ("M4", m4), ("M5", m5), ("M6", m6))
STAGE = "  map_flags_stage();\n  g3warp_snapshot(v->sb1, v->sb2, snap);"
LAND = "  const SbLand land = sb_landing(v->sb1, v->sb2, v->game, 0, SB_GONE, &w);\n  const uint32_t off"
MUTANTS = [
    ("M1", m1, "map_flags_stage after the move",
     chain(sub(STAGE, "  g3warp_snapshot(v->sb1, v->sb2, snap);"), sub('app_hold_sb12("Move base");', 'app_hold_sb12("Move base"); map_flags_stage();'))),
    ("M2", m2, "sb_landing after sb_move_own",
     chain(sub(LAND, "  SbLand land = SB_LAND_NONE;\n  const uint32_t off"),
           sub('app_hold_sb12("Move base");', 'app_hold_sb12("Move base"); land = sb_landing(v->sb1, v->sb2, v->game, 0, SB_GONE, &w);'))),
    ("M3", m3, "no restore on refusal",
     sub("    g3warp_restore(v->sb1, v->sb2, snap);\n    app_sb1_reload();\n    s_msg", "    app_sb1_reload();\n    s_msg")),
    ("M4", m4, "no home_* on DOOR", sub("      v->home_group = w.group; v->home_num = w.num;\n      v->home_x = w.x; v->home_y = w.y;\n", "")),
    ("M4", m4, "the SELECT place is kept", sub("    v->have_away = false;                        ", "    ")),
    ("M5", m5, "view-only may move", sub("if (v->carrying || !app_can_edit() || !v->sb1) {", "if (v->carrying || !v->sb1) {")),
    ("M5", m5, "B still moves", sub("!(map_dialog(PDNA_SBM_ASK, l1, l2, PDNA_SBM_GO, KEY_A | KEY_B) & KEY_A)", "!map_dialog(PDNA_SBM_ASK, l1, l2, PDNA_SBM_GO, KEY_A | KEY_B)")),
    ("M6", m6, "the HUD offers it always", sub("base_move_can() ? PDNA_SBM_HUD", "1 ? PDNA_SBM_HUD")),
]


def main() -> int:
    real = strip(SRC)
    bad = 0
    for name, pin in PINS:
        ok = pin(real)
        bad += not ok
        print(f"  {'ok  ' if ok else 'FAIL'} {name} on the source")
    for name, pin, what, mut in MUTANTS:
        red = not pin(strip(mut(SRC)))
        bad += not red
        print(f"  {'ok  ' if red else 'FAIL'} {name} mutant '{what}' {'RED' if red else 'SURVIVED'}")
    print("host_b566s3_sites_test: " + ("all pins hold, every mutant red" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

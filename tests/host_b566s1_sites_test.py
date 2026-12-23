#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b566s1_sites_test.py -- B566 slice 1: the Secret Base screen's wiring, pinned with teeth.

The record logic is pure C and pinned by tests/host_secretbase_test.c. The wiring in pdna_main.c cannot be
host-run, so it is pinned on comment-stripped function bodies, and every pin is shown to FAIL on a mutant of
the real source on every run:

  P1  the list keeps no array of parsed records (g_sb_recs is gone)
  P2  Clear asks sb_landing (SB_GONE) BEFORE sb_clear zeroes the record, refuses STUCK before it, and stages
      through sb_hold
  P3  sb_hold puts SB2's warp and SB1 back when the stage is refused
  P4  the own-team message comes before every write to a team (editor, add, remove)
  P5  the owner picker is reached only through the "new look changes the ID" question
  P6  Clear from inside the base asks before anything is zeroed
  P7  an edit made inside the base lets the room draw again on the reload (var 0x4089 to 0, before the stage)
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

SRC = (Path(__file__).resolve().parent.parent / "source" / "pdna_main.c").read_text()


def strip(text: str) -> str:
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(text: str, name: str) -> str:
    m = re.search(r"\b" + name + r"\s*\([^;{)]*(?:\([^)]*\))?[^;{]*\)\s*\{", text)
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


def p1(t):
    return "g_sb_recs" not in t and not re.search(r"SbRecord\s+\w+\s*\[", t)


def p2(t):
    b = body(t, "pdna_secretbase")
    return (before(b, "slot, SB_GONE, &w)", "sb_clear(") and before(b, "SB_LAND_STUCK", "sb_clear(")
            and "sb_hold(slot, SB_GONE, land, &w" in b and "app_hold_sb1(" not in b)


def p3(t):
    b = body(t, "sb_hold")
    fail = b[b.find("if (!ok)"):] if "if (!ok)" in b else ""
    return before(b, "g3warp_snapshot(", "g3warp_apply(") and "g3warp_restore(g_sb1, g_sb2, snap)" in fail \
        and "gen3_read_saveblock1(" in fail


def p4(t):
    return all(before(body(t, fn), "sb_own_warn(", w) for fn, w in
               (("sb_mon_edit", "sb_write_mon("), ("sb_add_mon", "sb_write_mon("),
                ("sb_select_menu", "sb_remove_mon(")))


def p5(t):
    return (len(re.findall(r"\bsb_owner_pick\s*\(b,", t)) == 1
            and "if (app_confirm(PDNA_SB_LOOK_TITLE, PDNA_SB_LOOK_ASK)) sb_owner_pick(b," in body(t, "sb_select_menu"))


def p6(t):
    return before(body(t, "pdna_secretbase"),
                  "if (land == SB_LAND_DOOR && !app_confirm(PDNA_SB_INSIDE_L1, PDNA_SB_INSIDE_L2)) continue;",
                  "sb_clear(")


def p7(t):
    b = body(t, "sb_hold")
    call = re.search(r"if \(what == SB_EDITED && sb_me_in\(g_sb1, g_sb2, g_game, slot, &mx, &my\)\)\s*"
                     r"sb_redraw_on_load\(g_sb1, g_game\);", b)
    return bool(call) and before(b, call.group(0), "app_hold_sb12(") and before(b, call.group(0), "app_hold_sb1(")


def sub(old, new, nth=0):
    """A mutant: replace the nth occurrence of `old`; the pin fails loudly if the anchor is gone."""
    def f(t):
        i = -1
        for _ in range(nth + 1):
            i = t.find(old, i + 1)
            if i < 0:
                raise AssertionError("mutant anchor gone: " + old)
        return t[:i] + new + t[i + len(old):]
    return f


MUTANTS = [
    ("P1", p1, "array back", sub("static EWRAM_BSS SbRecord g_sb_rec;", "static EWRAM_BSS SbRecord g_sb_recs[SB_COUNT];")),
    ("P2", p2, "record zeroed before the landing is asked",
     sub("SbLand land = sb_landing(g_sb1, g_sb2, g_game, slot, SB_GONE, &w);",
         "sb_clear(g_sb1, off, slot); SbLand land = sb_landing(g_sb1, g_sb2, g_game, slot, SB_GONE, &w);")),
    ("P2", p2, "Clear stages without the warp", sub("if (sb_hold(slot, SB_GONE, land, &w,", "if (app_hold_sb1(")),
    ("P3", p3, "no warp restore", sub("if (warped) g3warp_restore(g_sb1, g_sb2, snap);", "")),
    ("P3", p3, "no SB1 re-read", sub("gen3_read_saveblock1(g_save, g_vinfo.slot, g_sb1);  /* restore", "/* restore")),
    ("P4", p4, "editor writes unwarned", sub("sb_own_warn(b, told);\n        sb_write_mon", "sb_write_mon")),
    ("P4", p4, "add writes unwarned", sub("  sb_own_warn(b, told);\n  sb_write_mon", "  sb_write_mon")),
    ("P4", p4, "remove unwarned", sub("if (b->partyCount > 1) sb_own_warn(b, told);", "")),
    ("P5", p5, "picker without the question",
     sub("if (app_confirm(PDNA_SB_LOOK_TITLE, PDNA_SB_LOOK_ASK)) sb_owner_pick(b,", "sb_owner_pick(b,")),
    ("P7", p7, "no redraw call", sub("sb_redraw_on_load(g_sb1, g_game);", ";")),
    ("P7", p7, "redraw wherever the save stands",
     sub("what == SB_EDITED && sb_me_in(g_sb1, g_sb2, g_game, slot, &mx, &my))", "what == SB_EDITED)")),
    ("P7", p7, "only on SB_LAND_SAME", sub("sb_me_in(g_sb1, g_sb2, g_game, slot, &mx, &my)", "land == SB_LAND_SAME")),
    ("P6", p6, "no inside question",
     sub("if (land == SB_LAND_DOOR && !app_confirm(PDNA_SB_INSIDE_L1, PDNA_SB_INSIDE_L2)) continue;", "")),
]


def main() -> int:
    real = strip(SRC)
    bad = 0
    for name, pin in (("P1", p1), ("P2", p2), ("P3", p3), ("P4", p4), ("P5", p5), ("P6", p6), ("P7", p7)):
        ok = pin(real)
        bad += not ok
        print(f"  {'ok  ' if ok else 'FAIL'} {name} on the source")
    for name, pin, what, mut in MUTANTS:
        red = not pin(strip(mut(SRC)))
        bad += not red
        print(f"  {'ok  ' if red else 'FAIL'} {name} mutant '{what}' {'RED' if red else 'SURVIVED'}")
    print("host_b566s1_sites_test: " + ("all pins hold, every mutant red" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

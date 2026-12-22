#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b561_l3_sites_test.py -- B561-L3 pins on data_editor_tab (pure text). Each pin is checked on the real
source and on a MUTANT that must turn it red:
  - a Legends flag change goes through app_confirm BEFORE pk_flag_set, and shows no CAUTION box
  - the three exits: powder+other -> app_hold_sb12, powder alone -> app_hold_sb2, otherwise app_hold_sb1
  - powder sets dirty2 only when the stored value changed
  - the counter rows come from pk_counter_row(s) in all three places (draw, row count, A press)."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []
SRC = (ROOT / "source" / "pdna_main.c").read_text(encoding="utf-8")


def editor(t):
    a = t.index("static bool data_editor_tab(int only) {")
    return t[a:t.index("static bool data_editor(void)", a)]


def draw_row(t):
    a = t.index("static void ct_draw_row(")
    return t[a:t.index("static void ct_row_repaint(", a)]


def legends_branch(t):
    e = editor(t)
    a = e.find('else if (ff_in_section(nf, sel, "Legends")) {')
    if a < 0:
        return ""
    b = e.find("} else {", a)           # the CAUTION branch follows
    return e[a:b if b > 0 else len(e)]


def confirm_before_set(t):
    b = legends_branch(t)
    i, j = b.find("app_confirm("), b.find("pk_flag_set(")
    return 0 <= i < j and "msg_wait" not in b and "ff_legend_confirm(" in b and "if (yes)" in b


def legends_before_caution(t):
    e = editor(t)
    a, c = e.find('ff_in_section(nf, sel, "Legends")'), e.find('msg_wait("CAUTION"')
    return 0 <= a < c


def exits(t):
    e = editor(t)
    tail = e[e.rindex("if (dirty && dirty2)"):]
    return (re.search(r"if \(dirty && dirty2\)\s+return app_hold_sb12\(\"Flags and counters\"\);\s*\n"
                      r"\s*if \(dirty2\)\s+return app_hold_sb2\(\"Flags and counters\"\);\s*\n"
                      r"\s*if \(dirty\) return app_hold_sb1\(tab == 1 \? \"Bag\" : \"Flags and counters\"\);", tail)
            is not None)


def powder_dirty2(t):
    e = editor(t)
    return ("uint32_t was = pk_powder(g_sb2, g_game);" in e
            and "if (pk_powder(g_sb2, g_game) != was) dirty2 = true;" in e
            and e.count("dirty2 = true") == 1 and "dirty2 = false" in e)


def rows_from_helper(t):
    e = editor(t)
    d = draw_row(t)
    return ("pk_counter_row(g_game, r, &st)" in d and "pk_game_stat_count(g_game) + 2" not in e
            and "N = pk_counter_rows(g_game);" in e and "pk_counter_row(g_game, sel, &st)" in e
            and "pk_game_stat_name(r - 2)" not in d and "int st = sel - 2;" not in e)


def legends_direction(t):
    b = legends_branch(t)
    return ("bool nv = !pk_flag_get(g_sb1, g_game, nf[sel].num);" in b and "ff_legend_confirm(nf[sel].name, nv)" in b
            and "pk_flag_set(g_sb1, g_game, nf[sel].num, nv); dirty = true;" in b)


def ash_edit(t):
    e = editor(t)
    return ('osk_number("ASH STEPS", pk_ash(g_sb1, g_game), PK_ASH_MAX)' in e
            and "pk_set_ash(g_sb1, g_game, (uint16_t)v); dirty = true;" in e)


def titles(t):
    e = editor(t)
    return '"BERRY POWDER"' in e and '"ASH STEPS"' in e and '"Berry Powder"' in draw_row(t) and '"Volcanic ash steps"' in draw_row(t)


PINS = [
    ("Legends: the question speaks for the new value", legends_direction,
     lambda t: t.replace("bool nv = !pk_flag_get(g_sb1, g_game, nf[sel].num);", "bool nv = pk_flag_get(g_sb1, g_game, nf[sel].num);")),
    ("ash edit marks the save changed", ash_edit,
     lambda t: t.replace("pk_set_ash(g_sb1, g_game, (uint16_t)v); dirty = true;", "pk_set_ash(g_sb1, g_game, (uint16_t)v);")),
    ("ash keyboard limit", ash_edit,
     lambda t: t.replace("pk_ash(g_sb1, g_game), PK_ASH_MAX)", "pk_ash(g_sb1, g_game), 0xFFFFFFFFu)")),
    ("Legends: confirm before set", confirm_before_set,
     lambda t: t.replace("bool yes = app_confirm(nf[sel].name, ff_legend_confirm(nf[sel].name, nv));\n          f_valid = false;                        /* the question overlaid the list */\n          if (yes) { pk_flag_set(g_sb1, g_game, nf[sel].num, nv); dirty = true; }",
                         "pk_flag_set(g_sb1, g_game, nf[sel].num, nv); dirty = true; bool yes = app_confirm(nf[sel].name, ff_legend_confirm(nf[sel].name, nv)); (void)yes;")),
    ("Legends: confirm bypassed", confirm_before_set,
     lambda t: t.replace("bool yes = app_confirm(nf[sel].name, ff_legend_confirm(nf[sel].name, nv));", "bool yes = true;")),
    ("Legends branch ahead of the CAUTION branch", legends_before_caution,
     lambda t: t.replace('else if (ff_in_section(nf, sel, "Legends")) {', 'else if (0) {', 1)
                .replace('"soft-lock the save.");', '"soft-lock the save."); /* ff_in_section(nf, sel, "Legends") */', 1)),
    ("three exits", exits,
     lambda t: t.replace('if (dirty && dirty2) return app_hold_sb12("Flags and counters");', 'if (dirty && dirty2) return app_hold_sb1("Flags and counters");')),
    ("exit: powder alone stages SaveBlock2", exits,
     lambda t: t.replace('if (dirty2)          return app_hold_sb2("Flags and counters");', 'if (dirty2)          return false;')),
    ("exit: sb1 alone kept", exits,
     lambda t: t.replace('if (dirty) return app_hold_sb1(tab == 1 ? "Bag" : "Flags and counters");', 'if (dirty) return app_hold_sb12("Flags and counters");')),
    ("powder sets dirty2 only when changed", powder_dirty2,
     lambda t: t.replace("if (pk_powder(g_sb2, g_game) != was) dirty2 = true;", "dirty2 = true;")),
    ("counter rows from the helper in all three places", rows_from_helper,
     lambda t: t.replace("N = pk_counter_rows(g_game);", "N = pk_game_stat_count(g_game) + 2;")),
    ("A press uses the helper", rows_from_helper,
     lambda t: t.replace("pk_counter_row(g_game, sel, &st)", "pk_counter_row(g_game, sel - 1, &st)")),
    ("labels and osk titles", titles,
     lambda t: t.replace('"ASH STEPS"', '"STAT VALUE"')),
]
for name, pred, mut in PINS:
    try:
        ok = pred(SRC)
    except ValueError:
        ok = False
    if not ok:
        fails.append("RED on real source: " + name)
    m = mut(SRC)
    if m == SRC:
        fails.append("mutant is a no-op: " + name)
        continue
    try:
        still = pred(m)
    except ValueError:
        still = False
    if still:
        fails.append("pin stays GREEN on its mutant: " + name)

if fails:
    print("host_b561_l3_sites_test: FAIL"); [print(" ", f) for f in fails]; raise SystemExit(1)
print("host_b561_l3_sites_test: ok (%d pins + mutants)" % len(PINS))

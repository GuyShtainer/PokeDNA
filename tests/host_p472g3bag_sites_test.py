#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p472g3bag_sites_test.py -- P472-G3BAG pins (pure text). The plain Gen-3 bag (data_editor_tab(1)) changes
pocket on L/R/LEFT/RIGHT, never SELECT (Guy 2026-12-08). Each pin is checked on the real source and on a MUTANT."""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []
SRC = (ROOT / "source" / "pdna_main.c").read_text(encoding="utf-8")


def toks(expr):
    return {t.strip() for t in expr.split("|")}


def bag_lines(t):
    return [l for l in t.splitlines() if "tab == 1 &&" in l and "pocket = (" in l]


def sel_switch(t):
    return [l for l in bag_lines(t) if "KEY_SELECT" in l]


def mask_ok(t):
    ms = re.findall(r"u16 k = wait_keys\(([^)]*KEY_SELECT[^)]*)\);\s*\n\s*if \(k & KEY_B\) break;\s*\n\s*else if \(!lock", t)
    return len(ms) == 1 and {"KEY_LEFT", "KEY_RIGHT", "KEY_L", "KEY_R"} <= toks(ms[0])


def key_set(line):
    m = re.search(r"\(k & \(([^)]*)\)\)", line)
    return toks(m.group(1)) if m else set()


def fwd_back(t):
    ls = bag_lines(t)
    back = [l for l in ls if "+ POCKET_COUNT)" in l]
    fwd = [l for l in ls if "pocket + 1)" in l]
    return (len(back) == 1 and key_set(back[0]) == {"KEY_L", "KEY_LEFT"}
            and len(fwd) == 1 and key_set(fwd[0]) == {"KEY_R", "KEY_RIGHT"})


PINS = [
    ("no SELECT pocket switch", lambda t: len(bag_lines(t)) == 2 and not sel_switch(t),
     lambda t: t.replace("(k & (KEY_R | KEY_RIGHT))", "(k & (KEY_R | KEY_RIGHT | KEY_SELECT))")),
    ("L/LEFT back, R/RIGHT forward", fwd_back,
     lambda t: t.replace("(k & (KEY_L | KEY_LEFT))", "(k & (KEY_L))")),
    ("RIGHT missing is caught", fwd_back,
     lambda t: t.replace("(k & (KEY_R | KEY_RIGHT))", "(k & (KEY_R))")),
    ("wait_keys mask carries LEFT and RIGHT", mask_ok,
     lambda t: t.replace("KEY_SELECT | KEY_LEFT | KEY_RIGHT);", "KEY_SELECT | KEY_RIGHT);")),
    ("footer reads L/R pocket", lambda t: '"A edit  L/R pocket  B done"' in t and "SEL pocket" not in t,
     lambda t: t.replace('"A edit  L/R pocket  B done"', '"A edit  SEL pocket  B done"')),
]
for name, pred, mut in PINS:
    if not pred(SRC):
        fails.append("RED on real source: " + name)
    m = mut(SRC)
    if m == SRC:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)

# tabs 0/2 keep LEFT/RIGHT as no-ops: no other branch of the loop names them
loop = SRC[SRC.index("u16 k = wait_keys(KEY_UP | KEY_DOWN | KEY_L | KEY_R | KEY_A | KEY_B | KEY_SELECT | KEY_LEFT"):]
loop = loop[:loop.index("return false;\n}")]
for l in loop.splitlines():
    if ("KEY_LEFT" in l or "KEY_RIGHT" in l) and "tab == 1" not in l and "wait_keys" not in l:
        fails.append("LEFT/RIGHT used outside the bag branch: " + l.strip())

# footer fits the 240 px screen at 6 px per glyph
if len("A edit  L/R pocket  B done") * 6 > 232:
    fails.append("footer too wide")

if fails:
    print("host_p472g3bag_sites_test: FAIL"); [print(" ", f) for f in fails]; raise SystemExit(1)
print("host_p472g3bag_sites_test: ok (%d pins + mutants)" % len(PINS))

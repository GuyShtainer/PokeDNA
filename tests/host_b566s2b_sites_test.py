#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b566s2b_sites_test.py -- B566 slice 2b: moving decorations on the map, pinned with teeth.

The placement rules are pure C (tests/host_sbplace_test.c). The wiring in pdna_map.c / pdna_main.c / pdna_decor.c
cannot be host-run, so it is pinned on comment-stripped function bodies, and every pin is shown to FAIL on a mutant
of the real source on every run:

  F1  SELECT swaps the base identity with the place, and home is drawn with none (F-j)
  F2  the door's record is used only on that record's own room, else the save's var
  F3  outside group 25 no base identity survives; base_slot starts at -1 on every load
  F4  the list panel and the full lists put the base identity back before they return to where they started
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "source"
SRC = {n: (ROOT / n).read_text() for n in ("pdna_map.c", "pdna_main.c", "pdna_decor.c")}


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


def f1(t):
    b = body(t["pdna_map.c"], "map_select_swap")
    fail = b[b.find("!map_switch("):]
    return ("v->base_id = to.base;" in b and "to.base == here.base" in b
            and "(MvPlace){ v->home_group, v->home_num, 0, 0, 0, false," in b
            and "v->away_base = here.base;" in b
            and "v->base_id = here.base;" in fail and "v->away_base = was_away.base;" in fail
            and "map_select_swap();" in body(t["pdna_map.c"], "map_view"))


def f2(t):
    return "if (v->base_id && sbmap_interior(v->base_id) == (int)v->num) {" in body(t["pdna_map.c"], "apply_base_decor")


def f3(t):
    a = body(t["pdna_map.c"], "apply_base_decor")
    return (before(a, "v->base_slot = -1;", "v->group != SB_INTERIOR_GROUP")
            and before(a, "if (!rec) {", "v->base_slot = (int8_t)slot;")
            and "if (ng != SB_INTERIOR_GROUP) v->base_id = 0;" in body(t["pdna_map.c"], "map_switch"))


def f4(t):
    p = body(t["pdna_map.c"], "map_open_panel_run")
    full = body(t["pdna_map.c"], "map_open_lists")
    n_switch = len(re.findall(r"map_switch\(og, on, ox, oy\)", p))
    n_put = len(re.findall(r"v->base_id = bid;(?:(?!map_switch).)*?map_switch\(og, on, ox, oy\)", p, flags=re.S))
    return ("const uint8_t bid = v->base_id;" in p and "const uint8_t bid = v->base_id;" in full
            and n_switch == 3 and n_put == 2       # the third runs only when base_id == bid already
            and "v->num != on || v->base_id != bid)" in p
            and "if (lost) v->base_id = bid;" in p and "if (c.flipped || lost) {" in p
            and before(full, "v->base_id = bid;", "map_switch(og, on, ox, oy)"))


def sub(file, old, new, nth=0):
    """A mutant: replace the nth occurrence of `old` in `file`; the run fails loudly if the anchor is gone."""
    def f(t):
        i = -1
        for _ in range(nth + 1):
            i = t[file].find(old, i + 1)
            if i < 0:
                raise SystemExit(f"mutant anchor gone: {old!r}")
        out = dict(t)
        out[file] = t[file][:i] + new + t[file][i + len(old):]
        return out
    return f


M = "pdna_map.c"
PINS = (("F1", f1), ("F2", f2), ("F3", f3), ("F4", f4))
MUTANTS = [
    ("F1", f1, "swap line removed", sub(M, "v->base_id = to.base; ", "")),
    ("F1", f1, "home keeps the base", sub(M, "v->home_num, 0, 0, 0, false,", "v->home_num, here.base, 0, 0, false,")),
    ("F1", f1, "a failed switch keeps the new base", sub(M, "v->base_id = here.base; ", "")),
    ("F2", f2, "interior check removed", sub(M, " && sbmap_interior(v->base_id) == (int)v->num", "")),
    ("F3", f3, "base kept outside 25", sub(M, "if (ng != SB_INTERIOR_GROUP) v->base_id = 0;", "")),
    ("F3", f3, "stale slot", sub(M, "v->base_slot = -1;\n", "")),
    ("F4", f4, "panel B restore removed", sub(M, "    v->base_id = bid;\n    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }\n  } else if", "    if (!map_switch(og, on, ox, oy)) { v->fatal = true; return; }\n  } else if")),
    ("F4", f4, "panel B ignores the lost base", sub(M, " || v->base_id != bid)", ")")),
    ("F4", f4, "lists restore removed", sub(M, "    v->base_id = bid;\n    if (!jumped", "    if (!jumped")),
]


def main() -> int:
    real = {k: strip(v) for k, v in SRC.items()}
    bad = 0
    for name, pin in PINS:
        ok = pin(real)
        bad += not ok
        print(f"  {'ok  ' if ok else 'FAIL'} {name} on the source")
    for name, pin, what, mut in MUTANTS:
        red = not pin({k: strip(v) for k, v in mut(SRC).items()})
        bad += not red
        print(f"  {'ok  ' if red else 'FAIL'} {name} mutant '{what}' {'RED' if red else 'SURVIVED'}")
    print("host_b566s2b_sites_test: " + ("all pins hold, every mutant red" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

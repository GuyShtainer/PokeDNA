#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b553_sites_test.py -- B553: a fused-first open must finish like every other open.

pdna_gbscreen.c's gbscr_open_inner() has a fused-first early exit (B524-H1).  It used to `return true` straight away,
skipping the shared tail (`gs->ok = true; gbscr_mark_all_dirty(gs);`), so on the cart build (a fused ROM, SD leg) the
Gen-1 map view opened "not ok" and clean, and never drew.  The pin: the success branch of that early exit sets gs->ok and
marks the screen dirty before it returns.  Run: python3 tests/host_b553_sites_test.py   (self-mutants included)."""
from __future__ import annotations

import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "source" / "pdna_gbscreen.c"


def fused_exit(text: str) -> str:
    """The `if (gb_art_fused_slice(...) && gbscr_open_fused(...)) { ... }` block of gbscr_open_inner, braces included."""
    m = re.search(r"if \(gb_art_fused_slice\(gen, &fs\) && gbscr_open_fused\([^)]*\)\)\s*", text)
    if not m:
        return ""
    rest = text[m.end():]
    if not rest.startswith("{"):
        return rest.split(";", 1)[0] + ";"
    depth = 0
    for i, ch in enumerate(rest):
        depth += ch == "{"
        depth -= ch == "}"
        if depth == 0:
            return rest[:i + 1]
    return ""


def problems(text: str) -> list[str]:
    blk = fused_exit(text)
    out = []
    if not blk:
        return ["vacuous: the fused-first early exit was not found"]
    if "return true" not in blk:
        out.append("fused-first exit has no return true")
    if not re.search(r"gs->ok\s*=\s*true", blk):
        out.append("fused-first exit does not set gs->ok before returning")
    if "gbscr_mark_all_dirty(gs)" not in blk:
        out.append("fused-first exit does not mark the screen dirty before returning")
    return out


def main() -> int:
    text = SRC.read_text()
    bad = problems(text)
    for p in bad:
        print("FAIL", p)
    muts = {
        "M1 old bare return (the bug)": re.sub(r"\{\s*gs->ok = true;[^}]*?gbscr_mark_all_dirty\(gs\);[^}]*?return true;\s*\}", "\n      return true;", text, count=1),
        "M2 ok dropped": text.replace("gs->ok = true;                 /* B553", "/* B553", 1),
        "M3 dirty dropped": text.replace("gbscr_mark_all_dirty(gs);      /* \"not ok\"", "/* \"not ok\"", 1),
    }
    survived = 0
    for label, mt in muts.items():
        red = bool(problems(mt)) and mt != text
        print(f"  {label}: {'RED' if red else 'SURVIVED'}")
        survived += 0 if red else 1
    print(f"host_b553_sites: {'FAIL' if bad or survived else 'PASS'}")
    return 1 if bad or survived else 0


if __name__ == "__main__":
    sys.exit(main())

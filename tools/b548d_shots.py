#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b548d_shots.py -- B548-D: the RELATED FLAGS ask for a MAP-SCRIPT trainer (Yellow, Silph Co. 11F Giovanni).

Corpus Yellow.sav (after the win) + `warp1x 235 4 4`, fused into pokedna-delta-artless.gba; START, DOWN x16, A, A (view),
START (panel), RIGHT (Trainers), DOWN xN to Giovanni, A (STORY warning), A -> "Also clear 47 related flags:".  Then A (apply:
48 keys > GB1FL_MAX 16, so the panel commits at once) and B out; the mGBA log line is printed by gb_shots.  Retail art, never committed.

    PDNA_B533_OUT=<dir> /usr/local/bin/python3 tools/b548d_shots.py [DOWNS]
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_story_shots as gss  # noqa: E402

WARP = ["warp1x", "235", "4", "4"]


def main() -> int:
    downs = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    gss.OUT.mkdir(parents=True, exist_ok=True)
    img = gss.placed_image("yellow", WARP, "s_yellow_silph")
    r = gss.Rig("yellow", img, "s_yellow_silph")
    r.open_panel()
    r.key("RIGHT", settle=300)
    r.key("DOWN", n=downs, settle=60)
    r.shot("01_trainers", f"Silph Co. 11F Trainers tab, cursor down x{downs}")
    r.key("A", settle=300)
    r.shot("02_warn", "after A: the STORY warning")
    r.key("A", settle=300)
    r.shot("03_ask", "Silph 11F Giovanni un-beat ask: clear 47 related flags (41 objects shown again, 6 hidden) (Q5)")
    r.save_state("yellow-silph-related-ask", "Yellow Silph Co. 11F map panel: Giovanni's row flipped, the RELATED FLAGS ask over it (47 flags: 41 objects shown again, 6 hidden) (B548-D)",
                 f"Yellow.sav + {' '.join(WARP)}; boot, START, DOWN x16, A, A (view), START (panel), RIGHT (Trainers), DOWN x{downs} to Giovanni, A (STORY warning), A")
    if len(sys.argv) > 2 and sys.argv[2] == "apply":
        r.key("A", settle=400)
        r.shot("04_caution", "after A (all): the one-time CAUTION 'Toggling story flags can soft-lock the save' (press A)")
        r.key("A", settle=500)
        r.shot("05_applied", "after the caution A: all 47 related flags + the event written, the row now reads ready")
        r.key("B", settle=600)
        r.shot("06_out", "after B: out of the panel (48 keys exceed GB1FL_MAX 16: committed at once)")
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(r.frames, gss.OUT / "sheet_silph.png", scale=3, cols=3)
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b548c2_shots.py -- B548-C: the RELATED FLAGS ask on Red, shot headlessly in mGBA.

Cinnabar Gym (map 166), Trainers tab, Blaine (beaten in the corpus Red.sav): A on his row opens the STORY warning, A again
opens "Also clear N related flags:".  Vehicle: pokedna-delta-artless.gba fused with Red.gb and the corpus save that
`hgbsurg --op warp1x 166 8 8` placed (b548a_shots.WARP).  Retail art, never committed.

    PDNA_B533_OUT=<dir> /usr/local/bin/python3 tools/b548c2_shots.py [DOWNS]
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_story_shots as gss  # noqa: E402
import b548a_shots as a  # noqa: E402


def main() -> int:
    downs = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    gss.OUT.mkdir(parents=True, exist_ok=True)
    base = gss.OUT / "img"
    base.mkdir(parents=True, exist_ok=True)
    tag = "s_red_cinnabar_rel"
    src = base / f"{tag}-in.sav"
    src.write_bytes((gss.CORPUS / "Red.sav").read_bytes())
    img = a.placed(tag, src)
    r = gss.Rig("red", img, tag)
    r.open_panel(("LEFT",))
    r.key("RIGHT", settle=300)
    r.key("DOWN", n=downs, settle=60)
    r.shot("01_trainers", f"Cinnabar Gym Trainers tab, cursor down x{downs}")
    r.key("A", settle=300)
    r.shot("02_warn", "after A: the STORY warning")
    r.key("A", settle=300)
    r.shot("03_ask", "Blaine un-beat: the RELATED FLAGS ask")
    r.save_state("red-blaine-related-ask", "Red Cinnabar Gym map panel: Blaine's row flipped, the RELATED FLAGS ask over it ('Also clear N related flags:', kinds, the TM line) (B548-C)",
                 "Red.sav + warp1x 166 8 8; boot, START, DOWN x16, A, A (view), LEFT, START (panel), RIGHT (Trainers), cursor to Blaine, A (STORY warning), A")
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(r.frames, gss.OUT / "sheet_blaine.png", scale=3, cols=3)
    return 0


if __name__ == "__main__":
    sys.exit(main())

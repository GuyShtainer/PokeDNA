#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b541_glove_shots.py -- B541 part 3: the Game Boy map glove is hidden under the map panel's dialogs and back afterwards.

Reuses tools/gb_story_shots.py's rig (surgery warp + fuse + boot + panel keys). Two paths, one per engine:
  red   Pewter Gym panel (gb1p_ask): Trainers tab, A on the STORY leader row -> the STORY TRAINER dialog; B -> the panel again.
  gold  Route 29 panel (gb2p_ask):   Trees tab, A on the Fruit tree row -> the FRUIT TREE dialog; B -> the panel again.
Each frame is shot as the panel (glove up), the dialog (no glove pixels over the text) and the panel after B (glove back).
The dialog frame is checked for its title text; the absence of the glove is read off the frame (sheet.png).

    /usr/local/bin/python3 tools/b541_glove_shots.py [OUTDIR]     (env: see tools/gb_story_shots.py; VEHICLE = ./pokedna-delta-artless.gba)
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_story_shots as g  # noqa: E402


def run(game: str, warp: list[str], moves: tuple, to_row: list[str], dlg_text: str, tag: str, out_frames: list) -> list[str]:
    import gb_claims
    fails: list[str] = []
    r = g.Rig(game, g.placed_image(game, warp, tag), tag)
    r.open_panel(moves)
    for k in to_row:
        r.key(k, settle=300)
    r.shot(f"{game}_a_panel", f"{game}: the map panel before the dialog (glove still up beside it)")
    r.key("A", settle=120)
    r.shot(f"{game}_b_dialog", f"{game}: {dlg_text} dialog open: no glove over the dialog text")
    f = r.frame()
    if not gb_claims.find(f, dlg_text, proportional=None):
        fails.append(f"{game}: '{dlg_text}' not on the dialog frame")
    r.key("B", settle=300)
    r.shot(f"{game}_c_back", f"{game}: after B: the panel is back and the glove returns with it")
    out_frames.extend(r.frames)
    return fails


def main() -> int:
    fails: list[str] = []
    frames: list = []
    fails += run("red", *g.GYM["red"][:1], g.GYM["red"][1], ["RIGHT"], "STORY TRAINER", "b541_red", frames)
    fails += run("gold", ["warp2x", "24", "3", "20", "1"], (), ["RIGHT"], "FRUIT TREE", "b541_gold", frames)
    import gb_contact_sheet
    g.OUT.mkdir(parents=True, exist_ok=True)
    gb_contact_sheet.render_sheet(frames, g.OUT / "sheet.png", scale=3, cols=3)
    print("FAIL: " + "; ".join(fails) if fails else "PASS")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

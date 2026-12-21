#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b546_shots.py -- B546: the Gen-1 map HUD's trainer word, shot headlessly in mGBA (Pewter Gym, Red).

Vehicle: this tree's pokedna-delta-artless.gba fused with Red.gb and Red.sav + warp1x 54 2 6 (as gb_story_shots).
    b546_shots.py explore [--ups N ...]    one frame per cursor move from the door, to find the leader / the trainer
    b546_shots.py shots --leader UPS... --trainer MOVES...   the two proof frames + states
Output: <MAIN>/tmp/b546-out/ (retail art, never committed)."""
from __future__ import annotations
import os, sys
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pdna_paths  # noqa: E402
os.environ.setdefault("PDNA_B533_OUT", str(pdna_paths.main_checkout() / "tmp" / "b546-out"))
import gb_story_shots as g  # noqa: E402

WARP = ["warp1x", "54", "2", "6"]


def open_view(tag: str):
    r = g.Rig("red", g.placed_image("red", WARP, tag), tag)
    s = r.s
    s.tap("START", settle=r.gs.BIG_SETTLE)
    s.press_n("DOWN", 16, settle=r.gs.SETTLE)
    s.tap("A", settle=g.COLD)
    s.tap("A", settle=g.COLD)
    s.run(3000)
    return r


def main() -> int:
    mode = sys.argv[1]
    r = open_view("s_red_gym")
    if mode == "explore":
        r.shot("00_view", "view at the door")
        for i, k in enumerate(sys.argv[2:]):
            r.key(k, settle=60)
            r.shot(f"{i + 1:02d}_{k}", f"after {k} #{i + 1}")
        return 0
    if mode == "shots":
        proof("red-gym-hud-leader", ["UP"] * 6, "Pewter Gym, glove on Brock: HUD 'Trainer <c>-<s>' / '!beaten' (script trainer, story)", "Pewter Gym map view, cursor on Brock: HUD Trainer 234-1 / !beaten (B546)", True)
        return 0
    if mode == "trainer":
        proof("red-gym-hud-trainer", ["UP", "UP", "UP", "LEFT"], "Pewter Gym, glove on the Camper: HUD 'Trainer 205-1' / 'beaten' (header trainer)", "Pewter Gym map view, cursor on the gym's other trainer: HUD Trainer 205-1 / beaten (B546)", True)
        return 0
    return 2


def proof(name: str, keys: list[str], cap: str, what: str, panel: bool) -> Path:
    r = open_view("s_red_gym")
    for k in keys:
        r.key(k, settle=60)
    r.s.run(60)
    p = r.shot(name, cap)
    r.save_state(name, what, "boot, START, DOWN x16, A, A (view), " + ", ".join(keys))
    if panel:                                  # the panel row of the same save: "done" == HUD "beaten"
        r.key("START", settle=120)
        r.s.run(2200)
        r.key("RIGHT", settle=300)
        r.shot(name + "-panel", "the same save's Trainers panel (for the row match)")
    return p


if __name__ == "__main__":
    sys.exit(main())

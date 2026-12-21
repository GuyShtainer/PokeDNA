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


def placed(ops: list[list[str]], tag: str) -> Path:
    """Red.sav + every op in `ops` (warp1x, flagset ...), fused with Red.gb into OUT/img/<tag>.gba."""
    import gb_retail_gate as grg, subprocess
    img_dir = g.OUT / "img"; img_dir.mkdir(parents=True, exist_ok=True)
    sav = img_dir / f"{tag}.sav"
    rc, _so, se = grg.run_surgery(grg.build_tool(img_dir), g.CORPUS / "Red.sav", sav, ops, rom=g.CORPUS / "Red.gb")
    if rc:
        raise SystemExit(f"surgery failed: {se.strip()}")
    img = img_dir / f"{tag}.gba"
    r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(g.VEHICLE), str(g.CORPUS / "Red.gb"), str(sav), "-o", str(img), "--force"], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("fuse failed: " + r.stderr[-400:])
    return img


def open_view(tag: str, ops=None):
    r = g.Rig("red", placed(ops or [WARP], tag), tag)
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
    if mode == "ready":     # Brock's event 119 cleared in a scratch save: HUD !ready, and the panel row says !ready too
        ops = [WARP, ["flagset", "119", "0"]]
        r = open_view("s_red_gym_ready", ops)
        for k in ["UP"] * 6:
            r.key(k, settle=60)
        r.s.run(60)
        r.shot("red-gym-hud-ready", "Pewter Gym, Brock's flag cleared: HUD 'Trainer 234-1' / '!ready'")
        r.save_state("red-gym-hud-ready", "Pewter Gym map view, Brock's event 119 cleared, cursor on Brock: HUD Trainer 234-1 / !ready (B546)",
                     "Red.sav + warp1x 54 2 6 + flagset 119 0; boot, START, DOWN x16, A, A (view), UP x6")
        r2 = g.Rig("red", placed(ops, "s_red_gym_ready"), "s_red_gym_ready_p")
        r2.open_panel(("UP", "UP"))
        r2.key("RIGHT", settle=300)
        r2.shot("red-gym-ready-panel", "the same scratch save's Trainers panel: Brock row !ready")
        return 0
    if mode == "toggle":    # Gen-1 map 207, object 1 (header trainer with a toggle id): the word joins line a
        ops = [["warp1x", "207", "2", "6"]]
        r = open_view("s_red_207", ops)
        for k in sys.argv[2:]:
            r.key(k, settle=60)
        r.s.run(60)
        r.shot("red-map207-hud-toggle", "map 207, glove on the toggled trainer: line a 'Trainer c-s <word>', line c the toggle text")
        r.save_state("red-map207-hud-toggle", "Red map 207 view, cursor on the toggled header trainer: word on line a, toggle text on line c (B546)",
                     "Red.sav + warp1x 207 2 6; boot, START, DOWN x16, A, A (view), " + ", ".join(sys.argv[2:]))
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

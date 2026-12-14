#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b519_shots.py -- B519-B shots: Yellow's gift rows behind the bank-switch hop (Route 1 Youngster, Viridian TM42 giver) in the map panel.

Vehicle: this tree's pokedna-delta-artless.gba fused with retail Yellow and a corpus save warped onto the map (`warp1x MAP X Y`).
Same session helpers as b514g_shots.py (Red); frames + states go under OUT (b519-b-out), states into states/gb-map.

    /usr/local/bin/python3 tools/b519_shots.py shots
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b509_crystal_proofs as bp  # noqa: E402
import b514g_shots as g  # noqa: E402

g.OUT = bp.MAIN / "tmp" / "b519-b-out" / "shots"


def placed_yellow(name: str, mp: str, bx: str, by: str) -> Path:
    import gb_retail_gate as grg
    g.OUT.mkdir(parents=True, exist_ok=True)
    dst = g.OUT / f"{name}.sav"
    rc, _so, se = grg.run_surgery(grg.build_tool(g.OUT), bp.CORPUS / "Yellow.sav", dst, [["warp1x", mp, bx, by]], rom=bp.CORPUS / "Yellow.gb")
    if rc:
        raise SystemExit(f"surgery failed: {se.strip()}")
    return dst


class PanelY(g.Panel1):
    def __init__(self, sav: Path, tag: str) -> None:
        import gb_shots
        import dgb_shots
        self.gs, self.ds, self.tag, self.out = gb_shots, dgb_shots, tag, g.OUT
        self.img = g.OUT / f"{tag}_yellow.gba"
        r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(g.ROOT / "pokedna-delta-artless.gba"), str(bp.CORPUS / "Yellow.gb"),
                            str(sav), "-o", str(self.img), "--force"], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + r.stderr[-400:])
        cm, im = gb_shots.load_mgba()
        self.s = gb_shots.Session(cm, im, self.img, g.OUT, tag + "_")
        dgb_shots.boot_to_gb_session(self.s, self.img, which="yellow")
        self.frames = []


def cmd_shots(argv) -> int:
    boot = "boot, START, DOWN x16, A, A (view), START (panel)"
    p = PanelY(placed_yellow("y12", "12", "2", "13"), "y1")
    p.open_panel()
    p.shot("01_panel", "Yellow Route 1: panel, People, this map; cursor on the Youngster GIFT row")
    p.save_state("yellow-route1-gift-panel", "Yellow Route 1 map panel, People, Youngster GIFT row (Potion, flag 960, behind the bank-switch hop)", "y12.sav = Yellow.sav + warp1x 12 2 13 (fused y1_yellow.gba, delta-artless): " + boot)
    p.key("A", settle=60)
    p.shot("02_dialog", "Yellow: A on the Youngster row (one-time gift switch dialog)")
    q = PanelY(placed_yellow("y1", argv[0], argv[1], argv[2]), "y2")
    q.open_panel()
    q.shot("01_panel", f"Yellow map {argv[0]}: panel, People, this map (Viridian)")
    for i in range(int(argv[3])):
        q.key("DOWN")
        q.shot(f"r{i + 1:02d}", f"row {i + 1}")
        if i + 1 == 7:
            q.save_state("yellow-tm42-panel", "Yellow Viridian City map panel, People, cursor on the Fisher GIFT row (the TM42 giver, map 1 obj 5; not given yet, ready)",
                         "y1.sav = Yellow.sav + warp1x 1 18 12 (fused y2_yellow.gba, delta-artless): " + boot + ", DOWN x7")
    return 0


if __name__ == "__main__":
    sys.exit(cmd_shots(sys.argv[2:]) if sys.argv[1:2] == ["shots"] else 2)

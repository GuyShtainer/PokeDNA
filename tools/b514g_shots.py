#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b514g_shots.py -- B514-G2 shots: the Gen-1 gift rows (Red Route 1 Youngster, an HM giver) in the map panel and the full lists.

Vehicle: this tree's pokedna-delta-artless.gba fused with retail Red and a corpus save placed on Route 1 (`warp1x 12 2 13`).
The delta vehicle has no SD, so a flip lives in the resident image only.  Frames and states go under OUT (never the repo).

    /usr/local/bin/python3 tools/b514g_shots.py explore red MAP BX BY [rows]
    /usr/local/bin/python3 tools/b514g_shots.py shots
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b509_crystal_proofs as bp  # noqa: E402

ROOT = HERE.parent
OUT = bp.MAIN / "tmp" / "b513-g2-out" / "shots"


def placed_save(name: str, mp: str, bx: str, by: str) -> Path:
    import gb_retail_gate as grg
    OUT.mkdir(parents=True, exist_ok=True)
    dst = OUT / f"{name}.sav"
    binary = grg.build_tool(OUT)
    rc, _so, se = grg.run_surgery(binary, bp.CORPUS / "Red.sav", dst, [["warp1x", mp, bx, by]], rom=bp.CORPUS / "Red.gb")
    if rc:
        raise SystemExit(f"surgery failed: {se.strip()}")
    return dst


class Panel1:
    def __init__(self, sav: Path, tag: str) -> None:
        import gb_shots
        import dgb_shots
        self.gs, self.ds = gb_shots, dgb_shots
        self.tag, self.out = tag, OUT
        self.img = OUT / f"{tag}_red.gba"
        r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(ROOT / "pokedna-delta-artless.gba"), str(bp.CORPUS / "Red.gb"),
                            str(sav), "-o", str(self.img), "--force"], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + r.stderr[-400:])
        cm, im = gb_shots.load_mgba()
        self.s = gb_shots.Session(cm, im, self.img, OUT, tag + "_")
        dgb_shots.boot_to_gb_session(self.s, self.img, which="red")
        self.frames: list = []

    def shot(self, name: str, cap: str) -> Path:
        p = self.s.shot(name, cap, allow_same=True)
        self.frames.append((p, cap))
        return p

    def open_panel(self) -> None:
        s = self.s
        s.tap("START", settle=self.gs.BIG_SETTLE)
        s.press_n("DOWN", 16, settle=self.gs.SETTLE)
        s.tap("A", settle=self.ds.GB_ART_COLD_SETTLE)
        s.tap("A", settle=self.ds.GB_ART_COLD_SETTLE)
        s.run(3000)
        s.tap("START", settle=2)
        s.run(2200)

    def key(self, k: str, n: int = 1, settle: int = 40) -> None:
        for _ in range(n):
            self.s.tap(k, settle=settle)

    def save_state(self, name: str, what: str, recipe: str) -> None:
        import b509_shots as b9
        class R:
            pass
        r = R()
        r.s, r.image = self.s, self.img
        b9.save_state(r, "gb-map", name, what, recipe)


def cmd_explore(mp: str, bx: str, by: str, rows: int) -> int:
    p = Panel1(placed_save(f"m{mp}", mp, bx, by), "x")
    p.open_panel()
    p.shot("00_panel", f"map {mp}: panel, People, this map")
    for i in range(rows):
        p.key("DOWN")
        p.shot(f"r{i + 1:02d}", f"row {i + 1}")
    return 0


def cmd_shots() -> int:
    boot = "boot, START, DOWN x16, A, A (view), START (panel)"
    p = Panel1(placed_save("m12", "12", "2", "13"), "s")
    p.open_panel()
    p.shot("01_panel", "Red Route 1: panel, People, this map; cursor on the Youngster GIFT row (given, A=give again)")
    p.save_state("red-gift-panel-route1", "Red Route 1 map panel, People, cursor on the Youngster GIFT row (Potion, flag 960 set)", boot)
    for k, n in enumerate(["dialog", "caution"]):
        p.key("A", settle=60)
        p.shot(f"02_{n}", f"Red: A on the Youngster row, step {k + 1} ({n})")
        if k == 0:
            p.save_state("red-gift-dialog-route1", "Red Route 1 panel: the one-time gift switch dialog after A on the Youngster row", boot + ", A")
    p.key("A", settle=60); p.s.run(300)
    p.shot("03_flipped", "Red: the Youngster row after the flip (state word changed)")
    p.key("A", settle=60); p.key("A", settle=60); p.s.run(300)
    p.shot("04_back", "Red: the row after flipping back")
    return 0


def cmd_hm(mp: str, bx: str, by: str) -> int:
    p = Panel1(placed_save(f"m{mp}", mp, bx, by), "h")
    p.open_panel()
    p.shot("01_panel", f"Red map {mp}: panel, People, this map (HM giver)")
    p.save_state("red-gift-hm-panel", "Red Route 16 house map panel, People: the HM02 giver (Girl) row is explain-only ('Story gift: no switch')", "Red.sav + warp1x 188 2 3; boot, START, DOWN x16, A, A (view), START (panel)")
    p.key("A", settle=60)
    p.shot("02_a", "Red: A on the row")
    p.key("SEL", settle=60); p.key("A", settle=40); p.key("B", settle=60); p.s.run(2500)
    p.shot("03_lists", "Red: the full lists view")
    return 0


def main(argv) -> int:
    if argv and argv[0] == "shots":
        return cmd_shots()
    if argv and argv[0] == "hm":
        return cmd_hm(*argv[1:4])
    if len(argv) >= 2 and argv[0] == "explore":
        return cmd_explore(argv[1], argv[2], argv[3], int(argv[4]) if len(argv) > 4 else 6)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

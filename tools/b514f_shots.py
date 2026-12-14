#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b514f_shots.py -- B514-F shots: the Gen-2 fruit-tree rows in the map panel and the full lists (mGBA, test tooling only).

The vehicle is this tree's pokedna-delta-artless.gba fused with retail Gold / Crystal and a corpus save placed on Route 29 by
the surgery tool (`warp2x 24 3 20 1`).  The PokeDNA delta vehicle has no SD, so a flip lives in the resident image only (the
retail re-pick proof is lane R's).  Frames and states are written under OUT (never the repo).

    /usr/local/bin/python3 tools/b514f_shots.py explore gold|crystal [rows]
    /usr/local/bin/python3 tools/b514f_shots.py shots   gold|crystal DOWNS_PANEL
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b509_crystal_proofs as bp  # noqa: E402

ROOT = HERE.parent
OUT = bp.MAIN / "tmp" / "b513-f-out" / "shots"
GAMES = {"gold": ("Gold.gbc", "Gold.sav", "gold"), "crystal": ("Crystal.gbc", "Crystal.sav", "crystal")}


def surgery(game: str, src: Path, dst: Path, ops: list) -> None:
    import gb_retail_gate as grg
    binary = grg.build_tool(dst.parent)
    rc, _so, se = grg.run_surgery(binary, src, dst, ops, rom=bp.CORPUS / GAMES[game][0])
    if rc:
        raise SystemExit(f"surgery {ops} failed: {se.strip()}")


class Panel2:
    """This tree's delta-artless image fused with `game` + a save, booted to the GB session; drives the map panel."""

    def __init__(self, game: str, sav: Path, out: Path, tag: str) -> None:
        import subprocess
        import gb_shots
        import dgb_shots
        self.gs, self.ds = gb_shots, dgb_shots
        out.mkdir(parents=True, exist_ok=True)
        self.out, self.tag, self.game = out, tag, game
        rom = bp.CORPUS / GAMES[game][0]
        img = out / f"{tag}_{game}.gba"
        r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(ROOT / "pokedna-delta-artless.gba"), str(rom), str(sav),
                            "-o", str(img), "--force"], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + r.stderr[-400:])
        cm, im = gb_shots.load_mgba()
        self.s = gb_shots.Session(cm, im, img, out, tag + "_")
        dgb_shots.boot_to_gb_session(self.s, img, which=GAMES[game][2])

    def shot(self, name: str, cap: str) -> Path:
        return self.s.shot(name, cap, allow_same=True)

    def open_view(self) -> None:
        s = self.s
        s.tap("START", settle=self.gs.BIG_SETTLE)
        s.press_n("DOWN", 16, settle=self.gs.SETTLE)
        s.tap("A", settle=self.ds.GB_ART_COLD_SETTLE)
        s.tap("A", settle=self.ds.GB_ART_COLD_SETTLE)
        s.run(3000)

    def open_panel(self) -> None:
        self.open_view()
        self.s.tap("START", settle=2)
        self.s.run(2200)

    def key(self, k: str, n: int = 1, settle: int = 40) -> None:
        for _ in range(n):
            self.s.tap(k, settle=settle)


def placed_save(game: str, name: str = "route29") -> Path:
    out = OUT / game
    out.mkdir(parents=True, exist_ok=True)
    dst = out / f"{name}.sav"
    surgery(game, bp.CORPUS / GAMES[game][1], dst, [["warp2x", "24", "3", "20", "1"]])
    return dst


def cmd_explore(game: str, rows: int = 8) -> int:
    sav = placed_save(game)
    p = Panel2(game, sav, OUT / game, "x")
    p.open_panel()
    p.shot("00_panel", f"{game}: panel, People, this map")
    for i in range(rows):
        p.key("DOWN")
        p.shot(f"r{i + 1:02d}", f"row {i + 1}")
    return 0


def cmd_tabs(game: str) -> int:
    sav = placed_save(game)
    p = Panel2(game, sav, OUT / game, "t")
    p.open_panel()
    for i in range(1, 9):
        p.key("RIGHT", settle=60)
        p.shot(f"t{i:02d}", f"{game}: RIGHT x{i}")
    return 0


def save_state(p: "Panel2", name: str, what: str, recipe: str) -> None:
    import b509_shots as b9
    class R:  # the bits of b509_shots.Rig that save_state reads
        pass
    r = R()
    r.s, r.image = p.s, p.out / f"{p.tag}_{p.game}.gba"
    b9.save_state(r, "gb-map", name, what, recipe)


def flip(p: "Panel2", tag: str, what: str, names: list, shoot: bool) -> None:
    """A on the row, then A through each prompt in `names` (the caution shows once per visit), shooting each."""
    for k, n in enumerate(names):
        p.key("A", settle=60)
        if shoot:
            p.shot(f"{tag}{k + 1}_{n}", f"{p.game}: {what}, step {k + 1} ({n})")
    p.key("A", settle=60)
    p.s.run(300)


def cmd_shots(game: str) -> int:
    sav = placed_save(game)
    p = Panel2(game, sav, OUT / game, "s")
    boot = "boot, START, DOWN x16, A, A (view), START (panel)"
    p.open_panel()
    p.shot("01_people", f"{game}: the map panel on Route 29, People tab (the opening tab)")
    p.key("RIGHT", settle=60)
    p.shot("02_trees_row", f"{game}: Trees tab, cursor on the Fruit tree row, word 'ready'")
    save_state(p, f"{game}-fruit-panel-people", f"{game} Route 29 map panel, Trees tab on the Fruit tree row (ready)",
               boot + ", RIGHT x1")
    flip(p, "03", "panel flip", ["dialog", "caution"], True)
    p.shot("04_trees_flipped", f"{game}: panel row after the flip")
    flip(p, "05", "panel flip back", ["dialog"], True)
    p.shot("06_trees_back", f"{game}: panel row after flipping back")
    p.key("SEL", settle=60)
    p.key("A", settle=40)
    p.key("B", settle=60)
    p.s.run(2500)
    p.key("DOWN", 3)
    p.key("A", settle=60)
    p.s.run(2500)
    p.shot("07_lists_people", f"{game}: full People list, first row Fruit tree, ready")
    save_state(p, f"{game}-fruit-lists-people", f"{game} full-screen Gen-2 People list, Route 29, Fruit tree row first",
               boot + ", RIGHT, SEL, A (View: full screen), B, DOWN x3, A")
    flip(p, "08", "list flip", ["dialog", "caution"], True)
    p.shot("09_lists_flipped", f"{game}: full-list row after the flip")
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    a = sys.argv[1:]
    if a and a[0] == "shots":
        sys.exit(cmd_shots(a[1]))
    a = sys.argv[1:]
    if a and a[0] == "explore":
        sys.exit(cmd_explore(a[1], int(a[2]) if len(a) > 2 else 8))
    if a and a[0] == "tabs":
        sys.exit(cmd_tabs(a[1]))
    raise SystemExit(__doc__)

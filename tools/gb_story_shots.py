#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""gb_story_shots.py -- B533 part C: the story classes on the Game Boy map lists, shot headlessly in mGBA.

Vehicle: this tree's pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`), fused per game with the corpus ROM and a
corpus save that `hgbsurg --op warp1x/warp2x` placed in front of the screen under test (tools/fuse_gb.py).  The delta
vehicle has no SD, so a flip lives in the resident image only (the real write path is the retail gate's mlflip cases).

Shots (one game per engine pair, Guy 2026-12-16: Red stands for Yellow, Gold for Crystal; per-game data is pinned by the
host tests).  Each frame proves one behaviour and the script asserts the "!" mark with a pixel crop (plan C2):
  red   Pewter Gym (map 54): Trainers, the STORY row wears "!"; A -> the STORY TRAINER warning; the flip (resident image)
        shows READY.  Oak's Lab (map 40): Other tab, the OBJECT ball rows wear "!", the plain Pokedex control does not
  gold  Violet Gym (group 10 num 7): Trainers, the STORY row wears "!" (cursor moved off it, a marquee row has no stable
        crop); A -> the STORY TRAINER warning is asserted by text, no frame.  Elm's lab (24.5): OBJECT ball rows

    /usr/local/bin/python3 tools/gb_story_shots.py shots [--only red gold]
    /usr/local/bin/python3 tools/gb_story_shots.py explore GAME warp-args... [--keys K K K]

Output: <MAIN>/tmp/b533-c-out/ (frames, images, sheet.png: retail art, never committed).  Exit 1 when a pixel assert fails.
The "!" assert: gb_claims.find() locates the row's name text without its mark, then the 8x8 cell to its left must be
exactly the rendered "!" glyph (a crop compare, not a text search), and the same cell on a PLAIN row must not be."""
from __future__ import annotations

import argparse
import datetime
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pdna_paths  # noqa: E402
import os  # noqa: E402
import numpy as np  # noqa: E402

ROOT = HERE.parent
MAIN = pdna_paths.main_checkout()
OUT = Path(os.environ["PDNA_B533_OUT"]) if os.environ.get("PDNA_B533_OUT") else MAIN / "tmp" / "b533-c-out"   # B533 fix1: the output dir can move
os.environ.setdefault("PDNA_STATES_DIR", str(OUT / "states"))   # the main loop copies states/gb-map/ into the library
CORPUS = pdna_paths.roms_dir() / "gb"
VEHICLE = ROOT / "pokedna-delta-artless.gba"
GAMES = ("red", "yellow", "gold", "crystal")
ROM = {"red": "Red.gb", "yellow": "Yellow.gb", "gold": "Gold.gbc", "crystal": "Crystal.gbc"}
COLD = 22500           # a cold ROM scan (dgb_shots.GB_ART_COLD_SETTLE)
SET_NAME = "gb-map"
STATES_NOTE = "B533-C build"


def placed_image(game: str, warp: list[str], tag: str) -> Path:
    """Surgery (warp to the screen under test) then fuse: OUT/img/<tag>.gba for the single-ROM image."""
    import gb_retail_gate as grg
    img_dir = OUT / "img"
    img_dir.mkdir(parents=True, exist_ok=True)
    sav = img_dir / f"{tag}.sav"
    binary = grg.build_tool(img_dir)
    rc, _so, se = grg.run_surgery(binary, CORPUS / f"{game.capitalize()}.sav", sav, [warp], rom=CORPUS / ROM[game])
    if rc:
        raise SystemExit(f"surgery {warp} failed: {se.strip()}")
    img = img_dir / f"{tag}.gba"
    r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(VEHICLE), str(CORPUS / ROM[game]), str(sav),
                        "-o", str(img), "--force"], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("fuse failed: " + r.stderr[-400:])
    return img


class Rig:
    """One booted session with the panel moves and a numbered-shot log."""

    def __init__(self, game: str, img: Path, tag: str) -> None:
        import gb_shots
        import dgb_shots
        self.gs, self.ds, self.game, self.img, self.tag = gb_shots, dgb_shots, game, img, tag
        cm, im = gb_shots.load_mgba()
        (OUT / "shots").mkdir(parents=True, exist_ok=True)
        self.s = gb_shots.Session(cm, im, img, OUT / "shots", tag + "_")
        dgb_shots.boot_to_gb_session(self.s, img, which=game)
        self.frames: list[tuple[Path, str]] = []

    def open_panel(self, moves: tuple = ()) -> None:
        """START (nav), DOWN x16 (Map), A (info), A (view), `moves` (cursor off a door), START (the list panel)."""
        s = self.s
        s.tap("START", settle=self.gs.BIG_SETTLE)
        s.press_n("DOWN", 16, settle=self.gs.SETTLE)
        s.tap("A", settle=COLD)
        s.tap("A", settle=COLD)
        s.run(3000)
        for k in moves:
            s.tap(k, settle=self.gs.SETTLE)
        s.tap("START", settle=2)
        s.run(2200)

    def key(self, k: str, n: int = 1, settle: int = 40) -> None:
        for _ in range(n):
            self.s.tap(k, settle=settle)

    def shot(self, name: str, cap: str) -> Path:
        p = self.s.shot(name, cap, allow_same=True)
        self.frames.append((p, cap))
        return p

    def frame(self):
        return self.s.screen.to_pil().convert("RGB")

    def save_state(self, name: str, what: str, recipe: str) -> None:
        import pdna_states as ps
        self.s.run(2)
        path = ps.state_path(SET_NAME, name)
        ps.atomic_write(path, bytes(self.s.core.save_raw_state()))
        ps.write_map_row(SET_NAME, {
            "name": name, "what it shows": what, "kind": "own-rom", "fits": ps.fingerprint("own-rom", self.img),
            "recipe": f"{self.img.stem}.sav (fused {self.img.name}, delta-artless): {recipe}".replace("|", "/"),
            "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()})
        self.frame().save(path.with_suffix(".png"))
        print(f"  [state] {SET_NAME}/{name}")


# ---------------------------------------------------------------- the "!" pixel assert (plan C2, mutant M9) -------------
def bang_cells(frame, stem: str) -> "tuple[list, list]":
    """(marked, plain): the top-left (x, y) of every row whose name starts with `stem` WITH a "!" cell right before it (the
    crop just left of the stem equals the rendered "!" glyph, pixel for pixel, in the stem's own colour), and every other
    occurrence of `stem` (a row of the same kind with no mark).  The font is the UI's own (tools/gb_claims.py renders it)."""
    import gb_claims
    arr = np.asarray(frame)
    marked, plain = [], []
    for prop in (True, False):
        bang = gb_claims.render("!", proportional=prop)
        for (x, y, col) in gb_claims.find(frame, stem, proportional=prop):
            x0 = x - bang.shape[1]
            if x0 < 0:
                plain.append((x, y))
                continue
            plane = np.all(arr == np.array(col), axis=-1)
            crop = plane[y:y + bang.shape[0], x0:x]
            (marked if crop.shape == bang.shape and np.array_equal(crop, bang) else plain).append((x, y))
    return sorted(set(marked)), sorted(set(plain))


class Assert:
    def __init__(self) -> None:
        self.fails: list[str] = []
        self.n = 0

    def check(self, ok: bool, what: str) -> None:
        self.n += 1
        print(f"  [{'ok' if ok else 'FAIL'}] {what}")
        if not ok:
            self.fails.append(what)

    def mark(self, frame, stem: str, want_marked: int, want_plain_min: int, label: str) -> None:
        """The "!" pixel assert: exactly `want_marked` rows of `stem` carry the "!" cell, at least `want_plain_min` do not."""
        marked, plain = bang_cells(frame, stem)
        self.check(len(marked) == want_marked and len(plain) >= want_plain_min,
                   f"{label}: '!' cell before '{stem}': marked={marked} (want {want_marked}), unmarked={plain} (want >= {want_plain_min})")

    def has(self, frame, text: str, label: str) -> None:
        import gb_claims
        self.check(bool(gb_claims.find(frame, text, proportional=None)), f"{label}: the frame shows '{text}'")


# game: (warp args, cursor moves off the door, panel key sequence to the Trainers tab or None)
GYM = {"red": (["warp1x", "54", "2", "6"], ("UP", "UP")), "yellow": (["warp1x", "54", "2", "6"], ("UP", "UP")),
       "gold": (["warp2x", "10", "7", "2", "6"], ("UP", "UP")), "crystal": (["warp2x", "10", "7", "2", "6"], ("UP", "UP"))}
LAB = {"red": (["warp1x", "40", "2", "3"], ()), "yellow": (["warp1x", "40", "2", "3"], ()),
       "gold": (["warp2x", "24", "5", "2", "4"], ()), "crystal": (["warp2x", "24", "5", "2", "4"], ()) }
BOOT = "boot, START, DOWN x16, A, A (view), {moves}START (panel)"


def recipe(game: str, moves: tuple, rest: str) -> str:
    mv = "".join(f"{m}, " for m in moves)
    return f"{game.capitalize()}.sav + {{warp}}; " + BOOT.format(moves=mv) + (", " + rest if rest else "")


def crystal_panel_flow(a: Assert, frames: list) -> None:
    """B533 fix1 (C1 fixed): Crystal's map panel opens on a list (it showed 'List full' before the row budget fix)."""
    warp, moves = GYM["crystal"]
    r = Rig("crystal", placed_image("crystal", warp, "s_crystal_gym"), "s_crystal_gym")
    r.open_panel(moves)
    r.key("RIGHT", settle=300)                      # People -> Trainers
    r.shot("01_panel", "Crystal Violet Gym: the map panel opens on the Trainers list (no 'List full'; 1,030 rows fit the panel's arena)")
    import gb_claims
    f = r.frame()
    a.check(not gb_claims.find(f, "List full: too many", proportional=None), "Crystal panel does not show List full")
    a.has(f, "TRAINERS", "crystal panel list")
    r.save_state("crystal-panel-trainers", "Crystal Violet Gym map panel open on the Trainers list (B533 fix1: the panel fits Crystal's 1,030 rows)",
                 recipe("crystal", moves, "RIGHT").format(warp=" ".join(warp)))
    frames.extend(r.frames)


def trainers_flow(game: str, a: Assert, frames: list, strict: bool) -> None:
    warp, moves = GYM[game]
    tag = f"s_{game}_gym"
    r = Rig(game, placed_image(game, warp, tag), tag)
    r.open_panel(moves)
    w = " ".join(warp)
    r.key("RIGHT", settle=300)                      # People -> Trainers (3/8)
    if game in ("gold",):
        r.key("DOWN", settle=300)                   # off the cursor row: a cursor row scrolls its name
    name = "Gym" if game in ("red", "yellow") else "Violet Gym"
    r.shot("01_trainers", f"{game.capitalize()} {name}: Trainers tab, the leader's row wears '!' (STORY)" + (", cursor one row down" if game == "gold" else ""))
    f = r.frame()
    a.mark(f, "Trainer", 1, 1, f"{game} trainers tab")
    a.has(f, "TRAINERS", f"{game}")
    r.save_state(f"{game}-story-trainers", f"{game.capitalize()} {name} map panel, Trainers tab: the STORY leader row shows '!' before the name",
                 recipe(game, moves, "RIGHT" + (", DOWN" if game == "gold" else "")).format(warp=w))
    if game == "gold":
        r.key("UP", settle=300)
    r.key("A", settle=120)
    if game == "gold":                              # Gen-2 row reaches the same ml_sw_kind dialog: assert only, no frame
        a.has(r.frame(), "STORY TRAINER", "gold warn (no frame kept)")
        frames.extend(r.frames)
        return
    r.shot("02_warn", "Red: A on the Brock row: the STORY TRAINER warning dialog")
    a.has(r.frame(), "STORY TRAINER", f"{game} warn")
    r.save_state(f"{game}-story-warn", f"{game.capitalize()} {name}: A on the '!' leader row opens the STORY TRAINER warning (A switch / B cancel)",
                 recipe(game, moves, "RIGHT" + (", DOWN, UP" if game == "gold" else "") + ", A").format(warp=w))
    if game == "red":                               # the flip in the emulator: A past the warning and the CAUTION flips the row
        r.key("A", settle=120)                      # (the CAUTION frame is the shared Gen-3 dialog: not re-shot)
        r.key("A", settle=300)
        r.shot("04_flipped", "Red: after A, A: the Brock row flipped to ready in the resident image (the delta vehicle has no SD)")
        a.has(r.frame(), "ready", "red flipped row state")
    frames.extend(r.frames)


def object_flow(game: str, a: Assert, frames: list, strict: bool) -> None:
    warp, moves = LAB[game]
    tag = f"s_{game}_lab"
    r = Rig(game, placed_image(game, warp, tag), tag)
    r.open_panel(moves)
    w = " ".join(warp)
    r.key("RIGHT", settle=300)                      # People -> Other (8/8), where the ball objects sit
    if game == "yellow":
        r.key("DOWN", settle=300)                   # one ball row only: off the cursor row so its name is not scrolling
    lab = "Oak's Lab" if game in ("red", "yellow") else "Elm's lab"
    r.shot("10_object", f"{game.capitalize()} {lab}: Other tab, the ball People rows wear '!' (OBJECT)")
    f = r.frame()
    want = 1 if game == "yellow" else 2
    a.mark(f, "Item", want, 1 if game == "gold" else 0, f"{game} {lab} other tab")
    if game != "gold":                              # control: the plain rows of the same tab carry no mark
        a.mark(f, "Pokedex", 0, 1, f"{game} {lab} other tab (plain rows)")
    a.has(f, "OTHER", f"{game}")
    r.save_state(f"{game}-story-object", f"{game.capitalize()} {lab} map panel, Other tab: the ball rows show '!' (OBJECT class)",
                 recipe(game, moves, "RIGHT" + (", DOWN" if game == "yellow" else "")).format(warp=w))
    frames.extend(r.frames)


def cmd_shots(only: list[str], strict: bool) -> int:
    a = Assert()
    frames: list = []
    for game in only:
        print(f"== B533-C {game} ==")
        if game == "crystal":
            crystal_panel_flow(a, frames)
            continue
        trainers_flow(game, a, frames, strict)
        object_flow(game, a, frames, strict)
    import gb_contact_sheet
    OUT.mkdir(parents=True, exist_ok=True)
    gb_contact_sheet.render_sheet(frames, OUT / "sheet.png", scale=3, cols=3)
    print(f"sheet: {OUT / 'sheet.png'}  ({len(frames)} frames)")
    print(f"pixel/text asserts: {a.n - len(a.fails)}/{a.n} ok" + ("" if not a.fails else "  FAILED: " + "; ".join(a.fails)))
    return 1 if a.fails else 0


def cmd_explore(game: str, warp: list[str], keys: list[str], moves: list[str], tag: str) -> int:
    img = placed_image(game, warp, tag)
    r = Rig(game, img, tag)
    r.open_panel(tuple(moves))
    r.shot("00_panel", f"{game} {warp}: panel")
    for i, k in enumerate(keys):
        r.key(k, settle=300)
        r.shot(f"{i + 1:02d}_{k}", f"after {k}")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    ex = sub.add_parser("explore")
    ex.add_argument("game", choices=GAMES)
    ex.add_argument("warp", nargs="+")
    ex.add_argument("--keys", nargs="*", default=[])
    ex.add_argument("--moves", nargs="*", default=[])
    ex.add_argument("--tag", default="x")
    sh = sub.add_parser("shots")
    sh.add_argument("--only", nargs="*", choices=GAMES, default=["red", "gold"])
    sh.add_argument("--crystal-strict", action="store_true", help="fail when Crystal's panel cannot open (finding C1)")
    a = ap.parse_args(argv)
    if a.cmd == "shots":
        return cmd_shots(a.only, a.crystal_strict)
    if a.cmd == "explore":
        return cmd_explore(a.game, a.warp, a.keys, a.moves, a.tag)
    return 2


if __name__ == "__main__":
    sys.exit(main())

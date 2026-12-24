#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b567_v2_shots.py -- lane B567-V2: visual fault sweep of v3.2.0, Game Boy saves (emulator, measure only).

    python3 tools/b567_v2_shots.py --images DIR --out DIR [--only GROUP] ...
    python3 tools/b567_v2_shots.py --images DIR --out DIR --drive IMAGE "START,shot:x"

--images holds Red/Gold/Yellow/Crystal.gba and Red-noart/Gold-noart.gba, each made by
`tools/fuse_gb.py <delta-artless NOPLANT=1 vehicle> [ROM] SAV`. Every group loads the image's booted state
(made once, kept in OUT/state/), plays its key script and writes OUT/<group>/*.png plus one contact sheet in
OUT/sheets/. Frames are game art: OUT must be under tmp/.

Key tokens are b566_shots.Drive's, plus `eq:a:b` (two shots must be pixel equal, result printed).
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b566_shots as b6  # noqa: E402
from PIL import Image, ImageChops  # noqa: E402

COLD = 22500  # frames a cold GB ROM scan may need (dgb_shots.GB_ART_COLD_SETTLE)


def _rgb(path: Path) -> Image.Image:
    """The PNG at path as RGB."""
    return Image.open(path).convert("RGB")


def booted(images: Path, image: str, out: Path, prefix: str, group_dir: Path) -> b6.Drive:
    """A Drive on images/<image>.gba standing on the GB box grid (state cached per image)."""
    state = out / "state" / f"{image}.state"
    d = b6.Drive(images / f"{image}.gba", group_dir, prefix)
    if state.exists():
        if not d.s.core.load_raw_state(state.read_bytes()):
            raise SystemExit(f"state {state} did not load")
        d.s.run(2)
        return d
    d.s.run(700)
    d.s.run(200 if "noart" in image else COLD)
    state.parent.mkdir(parents=True, exist_ok=True)
    state.write_bytes(bytes(d.s.core.save_raw_state()))
    d.save("boot")
    return d


def play(d: b6.Drive, spec: str) -> list[str]:
    """Run a key script; returns the shot names taken, in order. `eq:a:b` prints CHECK ok / FAIL."""
    shots: list[str] = []
    for tok in (t.strip() for t in spec.split(",")):
        if tok.startswith("eq:"):
            _, a, b = tok.split(":")
            box = ImageChops.difference(*[_rgb(d.out / f"{d.prefix}{n}.png") for n in (a, b)]).getbbox()
            print(f"CHECK {'ok' if box is None else 'FAIL'} {d.out.name}: {a} == {b} {box or ''}")
            continue
        d.keys(tok, settle=40)
        if tok.startswith("shot:"):
            shots.append(tok[5:])
    return shots


NAV = ("party", "bank", "daycare", "trainer", "clock", "mirage", "dex", "bag", "flags", "bases", "blocks",
       "tickets", "records", "frontier", "fly", "contests", "map", "gbimport", "transfers", "history", "settings",
       "back")  # source/pdna_layout.h PDNA_NAV_ITEMS; the menu is two columns of 11


def nav(item: str, wait: int = COLD) -> str:
    """Key tokens that open `item` from the box grid and wait for its screen."""
    col, row = divmod(NAV.index(item), 11)
    keys = ["START", "RIGHT"] if col else ["START"]
    keys += [f"DOWN*{row}"] if row else []
    return ",".join([*keys, "A", f"w{wait}"])


def walk(prefix: str, *steps: str) -> str:
    """prefix, then each step followed by a numbered shot (s00, s01, ...) after it."""
    return ",".join([prefix] + [f"{k},shot:s{i:02d}" for i, k in enumerate(steps)])


def both(name: str, prefix_keys: str, *steps: str, gold_steps: tuple[str, ...] | None = None) -> None:
    """Register the same walk on Red and on Gold."""
    GROUPS[f"red-{name}"] = ("Red", walk(prefix_keys, *steps))
    GROUPS[f"gold-{name}"] = ("Gold", walk(prefix_keys, *(gold_steps or steps)))


GROUPS: dict[str, tuple[str, str]] = {}
both("box", "w4", "w4", "RIGHT*5", "RIGHT", "LEFT", "DOWN*3", "DOWN", "DOWN", "UP*5", "UP", "R", "L", "L", "A", "B")
both("cell", "w4", "A", "B", "A,A,w400", "RIGHT", "RIGHT", "RIGHT", "DOWN", "B,w200", "A,DOWN,A,w400", "DOWN*20", "B,w200",
     gold_steps=("A", "B", "A,A,w400", "RIGHT", "RIGHT", "RIGHT", "DOWN", "B,w200", "A,DOWN*2,A,w400", "DOWN*20",
                 "B,w200"))
both("party", nav("party", 600), "w4", "RIGHT*5", "A", "B", "A,A,w600", "RIGHT", "B,w200", "B,w600")
both("hof", nav("records"), "w4", "DOWN*20", "A,w600", "RIGHT", "B,w600", "START,w200", "B,w600", "SEL,w600")
both("bag", nav("bag"), "w4", "DOWN*40", "UP*40", "A,w400", "B,w400", "START,w400", "B,w400", "SEL,w600", "SEL,w600",
     "RIGHT,w600", "RIGHT,w600", "RIGHT,w600", "R,w600")
both("trainer", nav("trainer"), "A,w400", "B,w400", "DOWN", "A,w400", "B,w400", "START,w400", "B,w400", "RIGHT,w900",
     "DOWN*3", "SEL,w900")

both("dex", nav("dex"), "w4", "A,w900", "RIGHT,w600", "B,w600", "R,w900", "R,w900", "L,w600", "L,w600", "DOWN*260,w600",
     "START,w600", "B,w600", "SEL,w600", "B,w600",
     gold_steps=("A,w900", "A,w900", "RIGHT,w600", "B,w600", "R,w900", "DOWN*260,w600", "START,w600", "B,w600",
                 "SEL,w600", "B,w600", "B,w600", "DOWN,A,w900", "DOWN*30,w600"))
both("flags", nav("flags", 600), "A,w300", "B,w300", "R,w300", "A,w300", "DOWN*3", "A,w300", "DOWN*200,w300",
     "DOWN", "SEL,w300", "B,w300", "UP*200,w300")
both("fly", nav("fly", 900), "DOWN*40,w100", "DOWN", "A,w100", "START,w100", "B,w600", "A,w900")
both("map", nav("map"), "w4", "A,w9000", "R,w900", "L*3,w900", "B,w900", "START,w9000", "A,w900", "DOWN*300,w900",
     "RIGHT,w900", "B,w900", "B,w900", "SEL,w900")
both("daycare", nav("daycare", 900), "A,w400", "B,w400", "RIGHT,w400", "A,w400", "B,w400", "B,w400")
both("clock", nav("clock", 600), "A,w300", "B,w300", "DOWN,A,w300", "DOWN*3", "B,w300", "DOWN,A,w300", "B,w300")
both("settings", nav("settings", 600), "DOWN,A,w300", "DOWN*20", "B,w300", "DOWN*3,A,w300", "B,w300", "DOWN*2,A,w300",
     "B,w300", "DOWN*30")
both("edit", "A,A,w900", "A,w300", "A,w600", "B,w600", "DOWN*30", "DOWN", "R,w300", "A,w600", "B,w600", "R,w300", "A,w600",
     "DOWN*300,w300", "B,w600", "B,w600")
# Rows as of B567: no COPY on a Game Boy save, so the third popup opened here is DUPLICATE.
both("moveto", "A", "DOWN*2,A,w600", "B,w600", "A,DOWN*3,A,w600", "RIGHT*5,DOWN*3,A,w400", "A,w400", "B,w400",
     "A,DOWN*6,A,w600", "B,w600",
     gold_steps=("DOWN*3,A,w600", "B,w600", "A,DOWN*4,A,w600", "RIGHT*5,DOWN*3,A,w400", "A,w400", "B,w400",
                 "A,DOWN*7,A,w600", "B,w600"))
GROUPS["yellow-empty"] = ("Yellow", walk("w4", "A", "DOWN*20", "B", "A,A,w600", "B,w600", "B,w600"))


def run_group(name: str, image: str, spec: str, images: Path, out: Path) -> None:
    d = booted(images, image, out, "", out / name)
    shots = play(d, spec)
    if shots:
        b6.sheet([(d.out / f"{n}.png", f"{name} {n}") for n in shots], out / "sheets" / f"{name}.png", cols=4, scale=2)
    print(f"{name}: {len(shots)} shots")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--images", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[])
    ap.add_argument("--drive", nargs=2, metavar=("IMAGE", "SPEC"))
    ap.add_argument("--name", default="drive")
    a = ap.parse_args(argv)
    if a.drive:
        run_group(a.name, a.drive[0], a.drive[1], a.images, a.out)
        return 0
    for name, (image, spec) in GROUPS.items():
        if not a.only or name in a.only:
            run_group(name, image, spec, a.images, a.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())

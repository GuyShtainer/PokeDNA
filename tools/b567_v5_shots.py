#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b567_v5_shots.py -- lane B567-V5: the screens no earlier sweep reached (measure only).

    python3 tools/b567_v5_shots.py fuse   --delta D.gba --images DIR
    python3 tools/b567_v5_shots.py drive  --images DIR --out DIR IMAGE NAME=KEYS ...
    python3 tools/b567_v5_shots.py run    --images DIR --out DIR [--only TOUR] ...
    python3 tools/b567_v5_shots.py retail --images DIR --out DIR
    python3 tools/b567_v5_shots.py card   --vehicle V.gba --out DIR [--only TOUR] ...

--delta is `make delta-artless NOPLANT=1`; V is that tree with tools/b548c_vsd_vehicle.patch (artless). KEYS is
b566_shots' language (A, DOWN*3, w90, shot:name) plus eq:a:b (two shots compared pixel by pixel).
Corpus saves and ROMs are only read. Frames are game art: --out must be under tmp/.
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b567_v3_shots as v3  # noqa: E402
import b567_v4_shots as v4  # noqa: E402

v2 = v4.v2
base = v3.base
rp = base.rp

GB_IMAGES = ("RedX", "GoldX", "CrystalX", "Red", "Gold")
SB_EM, SB_SIZE, IDS, POS = 0x1A9C, 160, 0x12, 0x22


def base_record(sav: bytes, slot: int) -> bytes:
    lg = rp.logical(sav)
    sb1 = b"".join(lg[i] for i in (1, 2, 3, 4))
    return sb1[SB_EM + slot * SB_SIZE:SB_EM + (slot + 1) * SB_SIZE]


def gen3_saves() -> dict:
    """image name -> (game, save bytes)."""
    out = {g: (g, v3.save_bytes(g, False)) for g in ("Emerald", "Ruby", "FireRed")}
    out["EmeraldX"] = ("Emerald", v3.save_bytes("Emerald", True))
    return out


def fuse(delta: Path, images: Path, only: list) -> None:
    images.mkdir(parents=True, exist_ok=True)
    for name, (game, sav) in gen3_saves().items():
        if not only or name in only:
            base.fuse(delta, game, sav, images, name)
            print("fused", name, flush=True)
    todo = [n for n in GB_IMAGES if not only or n in only]
    if todo:
        planted = v4.planted
        v4.planted = lambda: {k: v for k, v in planted().items() if k in todo}
        v4.plant(delta, images)
        v4.planted = planted


def open_image(images: Path, image: str, out: Path, group: str):
    """A Drive standing on the box grid of images/<image>.gba."""
    if image in GB_IMAGES:
        return v2.booted(images, image, out, "", out / group)
    (images / f"{image}.sav").unlink(missing_ok=True)
    d = base.Drive(images / f"{image}.gba", out / group)
    d.keys(base.BOOT)
    return d


def play(images: Path, out: Path, image: str, name: str, spec: str) -> None:
    d = open_image(images, image, out, name)
    shots = v2.play(d, spec)
    if shots:
        base.sheet([(d.out / f"{n}.png", f"{name} {n}") for n in shots], out / "sheets" / f"{name}.png", cols=4, scale=3)
    print(f"{name}: {len(shots)} shots", flush=True)


TOURS: dict = {}


def main(argv: list | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=("fuse", "drive", "run", "retail", "card"))
    ap.add_argument("args", nargs="*")
    ap.add_argument("--delta", type=Path)
    ap.add_argument("--vehicle", type=Path)
    ap.add_argument("--images", type=Path)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--only", action="append", default=[])
    a = ap.parse_args(argv)
    if a.mode == "fuse":
        fuse(a.delta.resolve(), a.images.resolve(), a.only)
    elif a.mode == "drive":
        image, *tours = a.args
        for t in tours:
            name, keys = t.split("=", 1)
            play(a.images.resolve(), a.out.resolve(), image, name, keys)
    elif a.mode == "run":
        for name, (image, spec) in TOURS.items():
            if not a.only or name in a.only:
                play(a.images.resolve(), a.out.resolve(), image, name, spec)
    return 0


if __name__ == "__main__":
    sys.exit(main())

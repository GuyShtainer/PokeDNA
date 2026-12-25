#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b570_shots.py -- lane B570-B: films of the Gen 3 screens that showed half-drawn frames.

    python3 tools/b570_shots.py fuse  --delta D.gba --images DIR
    python3 tools/b570_shots.py film  --images DIR --out DIR [--only NAME] ...
    python3 tools/b570_shots.py card  --vehicle V.gba --out DIR [--only NAME] ...
    python3 tools/b570_shots.py drive --images DIR --out DIR IMAGE NAME=KEYS ...
    python3 tools/b570_shots.py read  DIR ...                       (frame classes of every film under DIR)
    python3 tools/b570_shots.py strip OUT.png LABEL=DIR[:A-B] ...   (one row of frames per film)

--delta is `make delta-artless NOPLANT=1`; V is that tree with tools/b548c_vsd_vehicle.patch (artless).
Every frame after the key press is kept, the press frames included.  Corpus saves and ROMs are only read;
frames are game art, so --out must be under tmp/.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b566_shots as b6  # noqa: E402
import b567_v5_shots as v5  # noqa: E402

v3 = v5.v3
base = v5.base

# pocket of the Emerald TM list (b567_v3_shots planted save, 99 of each)
_TM = "START,w60,DOWN*7,w20,A,w90,A,w90,RIGHT*3,w90"
_PCI = "START,w60,DOWN*7,w20,A,w90,A,w90,LEFT,w90"
_FRBAG = "START,w40,DOWN*7,w20,A,w200"

# name -> (image, keys from the box grid, [(film name, key, frames, frames the key is held)], keys between films)
FILMS: dict = {
    "popup-close": ("Emerald", "w40,A,w90", [("f", "B", 20, 3)]),
    "view-back": ("Emerald", "w40,A,w90,A,w240", [("f", "B", 40, 3)]),
    "walda-view-back": ("Walda", "w40,A,w90,A,w240", [("f", "B", 50, 3)]),
    "gb-legality-back": ("Red", "w40,A,w90,DOWN,A,w240", [("f", "B", 90, 3)]),
    "next-mon-down": ("Emerald", "w40,A,w90,A,w240", [("f", "DOWN", 20, 3)]),
    "next-card-right": ("Emerald", "w40,A,w90,A,w240", [("f", "RIGHT", 20, 3)]),
    "tm-down": ("EmeraldX", _TM + ",DOWN*11,w60", [("f", "DOWN", 14, 3)]),
    "tm-up": ("EmeraldX", _TM + ",DOWN*20,w30,UP*11,w60", [("f", "UP", 14, 3)]),
    "pc-down": ("EmeraldX", _PCI + ",DOWN*11,w60", [("f", "DOWN", 14, 3)]),
    "pc-up": ("EmeraldX", _PCI + ",DOWN*20,w30,UP*11,w60", [("f", "UP", 14, 3)]),
    "fr-down": ("FireRed", _FRBAG + ",DOWN*8,w60", [("f", "DOWN", 14, 3)]),
    "fr-up": ("FireRed", _FRBAG + ",DOWN*14,w30,UP*8,w60", [("f", "UP", 14, 3)]),
    # no wrap: a key held into each end of the list
    "tm-held-bottom": ("EmeraldX", _TM + ",DOWN*55,w60", [("f", "DOWN", 90, 80)]),
    "tm-held-top": ("EmeraldX", _TM + ",DOWN*14,w30,UP*8,w60", [("f", "UP", 90, 80)]),
}
# the Pokemon's card in edit mode, the cursor on the first field
_EDIT = "w40,A,w90,A,w240,A,w60"
_PLACE = _EDIT + ",R,w30,R,w30,R,w30,R,w30,R,w30,R,w60,DOWN*3,w20,A,w90"   # ORIGIN / MET, the Loc field

# still shots for the pixel comparison of a settled bag (same top and selection on both builds)
STILLS: dict = {
    "bag-tm": ("EmeraldX", _TM + ",DOWN*14,w90,shot:d14,UP*14,w90,shot:u0,DOWN*30,w90,shot:d30,UP*5,w90,shot:d25,"
                           "DOWN*60,w90,shot:end,UP*20,w90,shot:up20"),
    "bag-pc": ("EmeraldX", _PCI + ",DOWN*14,w90,shot:d14,UP*14,w90,shot:u0,DOWN*30,w90,shot:d30"),
    "bag-fr": ("FireRed", _FRBAG + ",DOWN*14,w90,shot:d14,UP*14,w90,shot:u0,DOWN*30,w90,shot:d30,UP*5,w90,shot:d25"),
    # the two picker footers, and the empty place list's line (Emerald records have no Kanto place)
    "pick-species": ("Emerald", _EDIT + ",A,w90,shot:species"),
    "pick-place": ("Emerald", _PLACE + ",shot:place,START,w90,DOWN*4,w20,A,w90,shot:empty"),
}


def saves() -> dict:
    """image -> (game, save bytes): the v5 corpus saves and a Walda box that still holds its Pokemon."""
    out = {k: v for k, v in v5.gen3_saves().items() if k in ("Emerald", "EmeraldX", "FireRed")}
    sav = (base.CORPUS if hasattr(base, "CORPUS") else b6.CORPUS) / "Emerald.sav"
    w = b6.pc_patch(sav.read_bytes(), {b6.PC_WALLPAPERS: bytes([16])})
    w = b6.rp.sb1_patch(w, {b6.WALDA_PATTERN: bytes([26 - 16]), b6.WALDA_PATTERN + 1: b"\x01"})
    out["Walda"] = ("Emerald", w)
    return out


def fuse(delta: Path, images: Path) -> None:
    images.mkdir(parents=True, exist_ok=True)
    for name, (game, sav) in saves().items():
        b6.fuse(delta, game, sav, images, name)
        print("fused", name, flush=True)
    v5.fuse(delta, images, ["Red"])


def film(d, name: str, key: str, frames: int, hold: int) -> None:
    """One frame before the press (pre.png), then every frame from the press on."""
    out = d.out / name
    out.mkdir(exist_ok=True)
    d.frame().save(out / "pre.png")
    for i in range(frames):
        if i == 0:
            d.s.core.set_keys(raw=base.gb_shots.KEY[key])
        if i == hold:
            d.s.core.set_keys(raw=0)
        d.s.run(1)
        d.frame().save(out / f"f{i:03d}.png")
    d.s.core.set_keys(raw=0)


def films(images: Path, out: Path, only: list) -> None:
    for tag, (image, spec, shots) in FILMS.items():
        if only and tag not in only:
            continue
        d = v5.open_image(images, image, out, tag)
        v5.v2.play(d, spec)
        for name, key, n, hold in shots:
            film(d, name, key, n, hold)
        d.s.run(120)
        d.save("settled")
        print(tag, "filmed", flush=True)


def stills(images: Path, out: Path, only: list) -> None:
    for tag, (image, spec) in STILLS.items():
        if only and tag not in only:
            continue
        d = v5.open_image(images, image, out, tag)
        v5.v2.play(d, spec)
        print(tag, "shot", flush=True)


# the card build (virtual SD): the release's SAVED panel, and VIEW then B with the art read from the card
_REL = "A,w90,DOWN*8,A,w60,A,w90"   # this card menu has no PASTE row: RELEASE is the ninth
CARD: dict = {
    "saved": (f"DOWN,A,w300,{_REL}", "A", 90),
    "card-view-back": ("DOWN,A,w300,A,w90,A,w300", "B", 60),
}


def card(vehicle: Path, out: Path, only: list) -> None:
    import b559_vsd
    import perf_vsd
    run = b559_vsd.Run(argparse.Namespace(vehicle=str(vehicle), out=str(out)), "card")
    files = {"/Emerald.sav": v3.save_bytes("Emerald", False), "/Emerald.gba": (run.roms / "Emerald.gba").read_bytes(),
             "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nromask=1\nanim=0\nicdecl=1\n"}
    for tag, (spec, key, n) in CARD.items():
        if only and tag not in only:
            continue
        img = run.out / "card.img"
        perf_vsd.build_img(run.gs._vsd_img_bin(), img, files)
        run.boot(img)
        d = run.out / tag
        d.mkdir(exist_ok=True)
        for j, tok in enumerate(t.strip() for t in spec.split(",")):
            if tok.startswith("w"):
                run.rig.s.run(int(tok[1:]))
            else:
                run.keys(tok)
            run.rig.s.screen.to_pil().convert("RGB").save(d / f"k{j:02d}-{tok}.png")   # the walk, to check the recipe

        def snap(name: str) -> None:
            run.rig.s.screen.to_pil().convert("RGB").save(d / f"{name}.png")

        snap("pre")
        for i in range(n):
            if i == 0:
                run.rig.s.core.set_keys(raw=run.gs.KEY[key])
            if i == 3:
                run.rig.s.core.set_keys(raw=0)
            run.rig.s.run(1)
            snap(f"f{i:03d}")
        run.rig.quiet(idle=90, cap=400000)
        run.rig.s.run(120)
        snap("settled")
        run.off()
        img.unlink()
        print(tag, "filmed", flush=True)


def read(dirs: list) -> None:
    """Per film: each frame as pre / dark / last (equals the final frame) / other, run-length."""
    from PIL import Image, ImageChops
    for root in dirs:
        for pre in sorted(Path(root).rglob("pre.png")):
            d = pre.parent
            frames = sorted(d.glob("f???.png"))
            first = Image.open(pre).convert("RGB")
            last = Image.open(frames[-1]).convert("RGB")
            runs: list = []
            for i, p in enumerate(frames):
                im = Image.open(p).convert("RGB")
                if len(im.getcolors(256 * 256) or []) == 1:
                    kind = "dark"
                elif ImageChops.difference(im, first).getbbox() is None:
                    kind = "pre"
                elif ImageChops.difference(im, last).getbbox() is None:
                    kind = "last"
                else:
                    kind = "other" + str(ImageChops.difference(im, last).getbbox())
                if runs and runs[-1][0] == kind:
                    runs[-1][2] = i
                else:
                    runs.append([kind, i, i])
            print(d, "  ".join(f"{a}-{b}:{k}" for k, a, b in runs))


def strip(out: Path, rows: list) -> None:
    """LABEL=DIR[:A-B]: the frames of each film in rows of 8, 2x."""
    cells = []
    for spec in rows:
        label, _, path = spec.partition("=")
        path, _, rng = path.partition(":")
        frames = sorted(Path(path).glob("f???.png"))
        a, b = (int(x) for x in rng.split("-")) if rng else (0, len(frames) - 1)
        picked = [Path(path) / "pre.png"] + frames[a:b + 1]
        cells += [(p, f"{label} {p.stem}") for p in picked]
        cells += [(picked[-1], f"{label} {picked[-1].stem}")] * (-len(picked) % 8)
    base_sheet(cells, out)


def base_sheet(cells: list, out: Path) -> None:
    b6.sheet(cells, out, cols=8, scale=1)


def main(argv: list | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=("fuse", "film", "stills", "card", "drive", "read", "strip"))
    ap.add_argument("args", nargs="*")
    ap.add_argument("--delta", type=Path)
    ap.add_argument("--vehicle", type=Path)
    ap.add_argument("--images", type=Path)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--only", action="append", default=[])
    a = ap.parse_args(argv)
    if a.mode == "fuse":
        fuse(a.delta.resolve(), a.images.resolve())
    elif a.mode == "film":
        films(a.images.resolve(), a.out.resolve(), a.only)
    elif a.mode == "stills":
        stills(a.images.resolve(), a.out.resolve(), a.only)
    elif a.mode == "card":
        card(a.vehicle.resolve(), a.out.resolve(), a.only)
    elif a.mode == "drive":
        image, *tours = a.args
        for t in tours:
            name, keys = t.split("=", 1)
            v5.play(a.images.resolve(), a.out.resolve(), image, f"{image}-{name}", keys)
    elif a.mode == "read":
        read(a.args)
    else:
        out, *rows = a.args
        strip(Path(out), rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())

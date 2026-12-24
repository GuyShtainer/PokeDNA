#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b567_v5_shots.py -- lane B567-V5: the screens no earlier sweep reached (measure only).

    python3 tools/b567_v5_shots.py fuse   --delta D.gba --images DIR
    python3 tools/b567_v5_shots.py drive  --images DIR --out DIR IMAGE NAME=KEYS ...
    python3 tools/b567_v5_shots.py run    --images DIR --out DIR [--only TOUR] ...
    python3 tools/b567_v5_shots.py retail --images DIR --out DIR
    python3 tools/b567_v5_shots.py card   --vehicle V.gba --out DIR [--save S] [--plant] [NAME=KEYS ...]
    python3 tools/b567_v5_shots.py states --images DIR --out DIR      (PDNA_STATES_DIR = the shared states/)

--delta is `make delta-artless NOPLANT=1`; V is that tree with tools/b548c_vsd_vehicle.patch (artless). KEYS is
b566_shots' language (A, DOWN*3, w90, shot:name) plus eq:a:b (two shots compared pixel by pixel).
Corpus saves and ROMs are only read. Frames are game art: --out must be under tmp/.
"""
from __future__ import annotations

import argparse
import os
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
    # Battle Frontier streaks (current and best, every facility, both levels) at the cap, on the widest-names save.
    lanes = ((0xCE0, 0xCF0, 4), (0xD0C, 0xD14, 2), (0xDC8, 0xDD0, 2), (0xDDA, 0xDDE, 1), (0xDE2, 0xDEA, 2),
             (0xE04, 0xE08, 1), (0xE1A, 0xE1E, 1))  # source/gen3_frontier.c k_fac
    sb2 = {base_off + 2 * i: struct.pack("<H", 9999)
           for cur, best, modes in lanes for base_off in (cur, best) for i in range(2 * modes)}
    out["EmeraldF"] = ("Emerald", v3.patch(out["EmeraldX"][1], 0, sb2))
    spots = [(x, y) for y in (7, 9) for x in range(1, 8)]
    # record 0 is already full (16) in the corpus: keep only the desk and its two dolls, then add twelve more dolls
    em = out["Emerald"][1]
    keep = {(3, 8, 3), (96, 8, 2), (89, 9, 2)}
    out["Em14d"] = ("Emerald", decor(em, keep, [(89, x, y) for y in (7, 9) for x in range(1, 7)]))
    return out


def decor(em: bytes, keep: set, extra: list) -> bytes:
    """Emerald's own base (record 0) holding only `keep` and `extra`: (id, x, y) each."""
    items = sorted(keep) + extra
    ids = bytes(i for i, _x, _y in items).ljust(16, b"\0")
    pos = bytes((x << 4) | y for _i, x, y in items).ljust(16, b"\0")
    return v3.patch(em, 1, {SB_EM + IDS: ids, SB_EM + POS: pos})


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
    shots = v2.play(d, expand(spec))
    if shots:
        base.sheet([(d.out / f"{n}.png", f"{name} {n}") for n in shots], out / "sheets" / f"{name}.png", cols=4, scale=3)
    print(f"{name}: {len(shots)} shots", flush=True)


# Screens kept in the state library (set b567-v5): name -> (image, keys from the box grid, what it shows).
_CARDBACK = "START,w40,DOWN*3,A,w120,R,w120"
STATES = {
    "ruby-card-back": ("Ruby", _CARDBACK, "Ruby trainer card back"),
    "ruby-card-stars": ("Ruby", "START,w40,DOWN*3,A,w120,DOWN,A,w120", "Ruby CARD STARS"),
    "firered-card-stars": ("FireRed", "w300,START,DOWN*3,A,w120,DOWN*7,A,w120", "FireRed CARD STARS"),
    "ruby-bag-tms": ("Ruby", "START,w40,DOWN*7,w20,A,w90,A,w240,RIGHT,w90,RIGHT,w90,RIGHT,w90", "Ruby bag, TM/HM pocket"),
    "ruby-bag-balls": ("Ruby", "START,w40,DOWN*7,w20,A,w90,A,w240,RIGHT,w90,RIGHT,w90", "Ruby bag, ball pocket"),
    "firered-bag": ("FireRed", "START,w40,DOWN*7,w20,A,w200", "FireRed bag, items"),
    "ruby-legality": ("Ruby", "w40,RIGHT,w20,A,w90,DOWN*2,A,w200", "Ruby box mon, LEGALITY"),
    "goldx-popup": ("GoldX", "w40,L,w90,A,w90", "Gold box mon popup, holding mail"),
    "goldx-mail-ask": ("GoldX", "w40,R,w90,A,w90,DOWN,A,w200,DOWN*158,A,w90", "Gold: give a mail item, confirm box"),
    "red-copied": ("Red", "w40,A,w90,DOWN*3,w20,A,w90", "Red: COPY message"),
    "emerald-records": ("EmeraldX", "START,RIGHT,DOWN,A,w240", "Records, widest-names save"),
    "emerald-frontier": ("EmeraldF", "START,RIGHT,DOWN*2,A,w240", "Frontier with every streak 9999"),
    "em16-full": ("Em16", "DESK,LEFT*6,w60,A,w150", "placing a decoration on a full base"),
    "em14d-dolls": ("Em14d", "DESK,LEFT*6,w60,A,w200", "decoration categories on a base with 14 dolls"),
}


def expand(spec: str) -> str:
    """DESK -> b566_s2b_shots' walk to the Emerald base desk."""
    if "DESK" not in spec:
        return spec
    import b566_s2b_shots as s2b
    return spec.replace("DESK", s2b.TO_OWN + "," + s2b.DESK)


def states(images: Path, out: Path, only: list) -> None:
    """Make (or load) each STATES screen; set PDNA_STATES_DIR to the shared library."""
    import pdna_states
    cells = []
    for name, (image, spec, what) in STATES.items():
        if only and name not in only:
            continue
        keys = expand(spec)
        d = open_image(images, image, out, name)
        recipe = pdna_states.Recipe(save=f"{image}.gba (b567_v5_shots.py fuse)", fn=lambda _s, d=d, k=keys: v2.play(d, k),
                                    text=f"boot to the box grid, then {spec}")
        d.s.rom_path = str(images / f"{image}.gba")
        r = pdna_states.get_or_make(d.s, "b567-v5", name, recipe, what=what)
        d.s.screen.to_pil().convert("RGB").save(out / f"{name}.png")
        cells.append((out / f"{name}.png", f"{name}: {what}"))
        print(name, r, flush=True)
    base.sheet(cells, out / "states.png", cols=3, scale=3)


# Card tours per save (card mode with no NAME=KEYS runs these).
_REL = "A,w90,DOWN*9,A,w60,A,w90"
_HREL = "A,w300,UP*2,A,w300,A,w900,A,w600,RIGHT,w300"   # release the mon under the cursor, step right
_GREL = "A,w300,DOWN*8,A,w300,A,w900"
CARD = {
    "Emerald": [
        ("export", "DOWN,A,w300,A,w90,DOWN*7,A,w120,shot:msg,A,w90,shot:after"),
        ("bank", "DOWN,A,w300,A,w90,DOWN*4,A,w60,shot:copied,A,w60,START,DOWN,A,w300,shot:bank,A,w90,shot:pop,A,w120,"
                 "shot:p1,A,w200,shot:p2,A,w200,shot:p3,A,w90,shot:pop2,A,w300,shot:sum"),
        ("name", "DOWN,A,w300,START,DOWN,A,w300,UP,w40,A,w120,B*8,DOWN*4,RIGHT,A*8,w60,shot:long,START,w300,shot:titled"),
        ("fine", f"DOWN,A,w300,{_REL},film:A:30:f,w600,shot:late"),
        ("one", f"DOWN,A,w300,{_REL},film:A:12:f:1"),
        ("hist", f"DOWN,A,w600,{_HREL},{_HREL},{_HREL},shot:pre,START,w120,RIGHT,w60,DOWN*8,A,w600,shot:list,DOWN*3,w60,"
                 "shot:sel,A,w600,shot:jump,B,w600,shot:back"),
    ],
    "FireRed": [("items", "DOWN,A,w120,shot:a,w200,shot:b,w400,shot:c")],
    "Gold": [
        ("exp", "DOWN,A,w600,A,w300,shot:pop,DOWN*7,A,w600,shot:exported"),
        ("hist", f"DOWN,A,w600,{_GREL},{_GREL},START,w300,RIGHT,DOWN*8,A,w600,shot:list,DOWN*2,A,w600,shot:jump,B,w600,"
                 "shot:back"),
    ],
}


TOURS: dict = {name: (image, spec + ",shot:end") for name, (image, spec, _w) in STATES.items()}
TOURS.update({
    "ruby-popup-back": ("Ruby", "w40,RIGHT,w20,A,w90,shot:top,DOWN*6,w30,DOWN*8,w30,UP*14,w30,shot:back,eq:top:back"),
    "ruby-party": ("Ruby", "START,w40,A,w200,shot:party,A,w90,shot:popup,A,w240,shot:sum-1,RIGHT,w120,shot:sum-2,RIGHT,"
                           "w120,shot:sum-3,RIGHT,w120,shot:sum-4"),
    "firered-party": ("FireRed", "START,w40,A,w200,shot:party,A,w90,shot:popup,A,w240,shot:sum-1,RIGHT,w120,shot:sum-2"),
    "firered-bag-eq": ("FireRed", "START,w40,DOWN*7,w20,A,w200,shot:p1,DOWN*14,w40,UP*14,w40,shot:p1-back,eq:p1:p1-back,"
                                  "RIGHT,w90,shot:p2,RIGHT,w90,shot:p3"),
    "firered-id-warn": ("FireRed", "START,w40,DOWN*3,A,w200,DOWN*2,A,w90,shot:id-warn,B,w90,shot:after-no"),
    "emerald-eqs": ("Emerald", "w300,START,DOWN*3,A,w120,shot:front,R,w120,shot:back,L,w120,shot:front2,eq:front:front2,"
                               "B,w120,START,DOWN*6,A,w300,shot:dex,DOWN*12,w90,UP*12,w120,shot:dex2,eq:dex:dex2,B,w120,"
                               "START,A,w200,shot:party,DOWN*3,UP*3,w120,shot:party2,eq:party:party2"),
})
ROMS = Path(os.environ.get("PDNA_ROMS", HERE.parents[2] / "roms"))  # read-only corpus

# The retail game's own frames, for the screens PokeDNA redraws from the game's art.
_BOOT = "w600,A,w200,A,w150,A,w200,A,w400,START,w60"
_DN = ",DOWN,w10"
_FRBOOT = "w600,A,w200,A,w150,A,w200,A,w200,B,w60,B,w60,B,w300,B,w200,START,w60"   # B skips the quest log
RETAIL = {
    ("Ruby", "card"): _BOOT + _DN * 4 + ",A,w200,scard-front,w40,scard-front-later,A,w200,scard-back",
    ("Ruby", "bag"): _BOOT + _DN * 2 + ",A,w200,sbag-items,RIGHT,w60,sbag-balls,RIGHT,w60,sbag-tms,"
                     "RIGHT,w60,sbag-berries,RIGHT,w60,sbag-key,A,w60,sbag-key-menu,A,w200,sblock-case",
    ("FireRed", "card"): _FRBOOT + _DN * 3 + ",A,w200,scard-front,A,w200,scard-back",
    ("FireRed", "bag"): _FRBOOT + _DN * 2 + ",A,w200,sbag-1,RIGHT,w60,sbag-2,RIGHT,w60,sbag-3",
}


def retail(out: Path, only: list) -> None:
    import b509_retail_proofs as rp
    for (game, name), steps in RETAIL.items():
        if only and f"{game}-{name}" not in only:
            continue
        sav = (ROMS / f"{game}.sav").read_bytes()
        r = rp.Retail(ROMS / f"{game}.gba", sav, out / "retail" / game, "2026-01-01 12:00:00", tag="")
        r.script(steps)


def card(vehicle: Path, out: Path, save: str, tours: list, plant: bool, keep: bool) -> None:
    """Tours on the virtual SD. The card holds <save>.sav (Emerald may carry the widest names), Emerald.gba and a
    config; one image is shared by the tours of a run, in order. Tokens: keys (each waits for the card to go
    quiet), wN, shot:name, film:KEY:N:name[:STEP] (press KEY, then a frame every STEP=6 frames, N of them)."""
    import b559_vsd
    import perf_vsd
    run = b559_vsd.Run(argparse.Namespace(vehicle=str(vehicle), out=str(out)), save)
    gb = run.roms / "gb" / f"{save}.sav"                      # a Game Boy save goes on the card with its own ROM
    sav = gb.read_bytes() if gb.exists() else v3.save_bytes(save, plant)
    files = {f"/{save}.sav": sav, "/Emerald.gba": (run.roms / "Emerald.gba").read_bytes(),
             "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nromask=1\nanim=0\nicdecl=1\n"}
    if save == "FireRed":
        files["/FireRed.gba"] = (run.roms / "FireRed.gba").read_bytes()
        files["/PokeDNA/config.cfg"] = b"romfr=/FireRed.gba\nromask=1\nanim=0\nicdecl=1\n"
    if gb.exists():
        rom = next(p for p in (gb.with_suffix(".gbc"), gb.with_suffix(".gb")) if p.exists())
        files[f"/{rom.name}"] = rom.read_bytes()
    img = run.out / "card.img"
    perf_vsd.build_img(run.gs._vsd_img_bin(), img, files)

    def snap(name: str) -> None:
        run.rig.s.screen.to_pil().convert("RGB").save(run.out / f"{name}.png")

    for tag, spec in tours:
        run.boot(img)
        for tok in (t.strip() for t in spec.split(",")):
            if tok.startswith("shot:"):
                snap(f"{tag}-{tok[5:]}")
            elif tok.startswith("w") and tok[1:].isdigit():
                run.rig.s.run(int(tok[1:]))
            elif tok.startswith("film:"):
                _, key, n, name, *step = tok.split(":")   # optional 5th field: frames per shot (default 6)
                run.rig.s.core.set_keys(raw=run.gs.KEY[key]); run.rig.s.run(3); run.rig.s.core.set_keys(raw=0)
                for k in range(int(n)):
                    run.rig.s.run(int(step[0]) if step else 6)
                    snap(f"{tag}-{name}{k:02d}")
                run.rig.quiet(idle=90, cap=400000)
            else:
                run.keys(tok)
        files_now = sorted(run.card().files)
        run.off()
        print("card", tag, "done", flush=True)
    for f in files_now:
        print("  ", f)
    if not keep:
        img.unlink()


def main(argv: list | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=("fuse", "drive", "run", "retail", "card", "states"))
    ap.add_argument("args", nargs="*")
    ap.add_argument("--delta", type=Path)
    ap.add_argument("--vehicle", type=Path)
    ap.add_argument("--images", type=Path)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--only", action="append", default=[])
    ap.add_argument("--save", default="Emerald")
    ap.add_argument("--plant", action="store_true")
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args(argv)
    if a.mode == "fuse":
        fuse(a.delta.resolve(), a.images.resolve(), a.only)
    elif a.mode == "drive":
        image, *tours = a.args
        for t in tours:
            name, keys = t.split("=", 1)
            play(a.images.resolve(), a.out.resolve(), image, f"{image}-{name}", keys)
    elif a.mode == "run":
        for name, (image, spec) in TOURS.items():
            if not a.only or name in a.only:
                play(a.images.resolve(), a.out.resolve(), image, name, spec)
    elif a.mode == "retail":
        retail(a.out.resolve(), a.only)
    elif a.mode == "card":
        tours = [tuple(t.split("=", 1)) for t in a.args] or [t for t in CARD[a.save] if not a.only or t[0] in a.only]
        card(a.vehicle.resolve(), a.out.resolve(), a.save, tours, a.plant, a.keep)
    elif a.mode == "states":
        states(a.images.resolve(), a.out.resolve(), a.only)
    return 0


if __name__ == "__main__":
    sys.exit(main())

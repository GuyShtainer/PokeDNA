#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b567_v1_shots.py -- lane B567-V1: visual fault sweep of the Gen 3 screens (measure only).

    python3 tools/b567_v1_shots.py --delta DELTA.gba --out DIR --only GROUP [--game Emerald] [--noart]

Every tour boots fresh and saves one frame per `shot:` token; each group writes one contact sheet to DIR/sheets/.
--noart fuses the save only (no Pokemon ROM), so every screen draws its art-less form.
    python3 tools/b567_v1_shots.py --card-vehicle VSD.gba --out DIR

The second form runs the file list, file menu and Bank on the virtual SD (PDNA_ROMS names the ROM folder; the vehicle
is described in tools/b559_vsd.py).
"""
from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b566_shots as base  # noqa: E402

M = "START,w40,"                 # the START menu, from the box grid
W = ",w90,"                      # let a screen settle


def nav(row: int, column: int = 0) -> str:
    """Keys from the box grid into START-menu row `row` of column 0 (left) or 1 (right)."""
    steps = (["RIGHT"] if column else []) + ([f"DOWN*{row}"] if row else [])
    return M + "".join(s + "," for s in steps) + "A,w90"


# group -> [(tour name, keys after the boot notice)]
GROUPS: dict = {
    "box": [
        ("box", "shot:first,A,w40,shot:popup,B,w60,shot:popup-closed,DOWN*4,RIGHT*5,w40,shot:last,A,w40,shot:last-popup"),
        ("boxtitle", "UP,w40,shot:title,A,w60,shot:title-menu,B,w60,shot:title-closed"),
        ("boxnav", "R,w90,shot:next,L,w90,shot:back-L,L,w90,shot:wrap-last,SEL,w60,shot:hand"),
        ("boxempty", "R*5,w90,shot:box6,R*8,w120,shot:box14,A,w60,shot:box14-popup"),
    ],
    "start": [
        ("start", "START,w60,shot:menu,DOWN*10,w40,shot:col1-last,RIGHT,w40,shot:col2-last,UP*10,w40,shot:col2-first,"
                  "B,w60,shot:closed"),
    ],
    "party": [
        ("party", nav(0) + ",shot:first,LEFT,w40,shot:lead,RIGHT,w40,UP,w40,shot:up,DOWN,w40,A,w60,shot:popup,B,w60,shot:popup-closed,DOWN*5,w40,shot:down5,"
                  "DOWN,w40,shot:down6,B,w60,shot:left"),
        ("bank", nav(1) + ",shot:bank,A,w90,shot:bank-ok,A,w60,shot:bank-popup,B,w60,shot:bank-popup-closed,UP,w40,shot:bank-title,R,w90,shot:bank-next,L*2,w90,shot:bank-wrap"),
        ("daycare", nav(2) + ",shot:daycare,A,w60,shot:daycare-a,B,w40,DOWN,w40,shot:daycare-down,A,w60,shot:daycare-a2"),
    ],
    "summary": [
        ("cards", "A,A,w150,shot:c0,RIGHT,w90,shot:c1,RIGHT,w90,shot:c2,RIGHT,w90,shot:c3,RIGHT,w90,shot:c4,"
                  "RIGHT,w90,shot:c5,RIGHT,w90,shot:c6,RIGHT,w90,shot:c7,RIGHT,w90,shot:c8,RIGHT,w90,shot:wrap"),
        ("edit", "A,A,w150,A,w60,shot:info-edit,A,w60,shot:info-edit-a,B,w40,DOWN,A,w60,shot:info-row2,B,w40,B,w60,"
                 "shot:edit-out"),
        ("moves", "A,A,w150,RIGHT*4,w90,A,w60,shot:move-edit,A,w90,shot:move-pick,DOWN*7,w40,shot:move-pick-down,"
                  "B,w60,shot:move-pick-closed,SEL,w60,shot:move-sel"),
    ],
    "trainer": [
        ("card", nav(3) + ",w60,shot:front,A,w60,shot:a-name,B,w40,DOWN*3,w40,shot:row-down,R,w90,shot:back,"
                 "L,w90,shot:front-again"),
        ("card-sel", nav(3) + ",SEL,w90,shot:records,DOWN*15,w60,shot:records-down,R,w90,shot:records-R"),
    ],
    "clock": [
        ("clock", nav(4) + ",shot:clock,A,w90,shot:clock-a"),
        ("mirage", nav(5) + ",shot:mirage,A,w90,shot:mirage-a,B,w60,SEL,w90,shot:mirage-sel"),
    ],
    "dex": [
        ("dex", nav(6) + ",w60,shot:first,RIGHT,w40,shot:right,LEFT,w40,shot:left-back,A,w90,shot:detail,B,w90,"
                "shot:detail-closed,START,w60,shot:start,B,w40,SEL,w60,shot:sel"),
        ("dex-end", nav(6) + ",w60,UP,w90,shot:wrap-up,R*20,w90,shot:page-end,DOWN*4,w60,shot:bottom,A,w90,shot:bottom-detail"),
    ],
    "bag": [
        ("bag", nav(7) + ",shot:pockets,A,w90,shot:items,A,w60,shot:item-a,B,w60,shot:item-closed,DOWN*40,w90,shot:items-end,"
                "RIGHT,w90,shot:pocket2,RIGHT,w90,shot:pocket3,RIGHT,w90,shot:pocket4,A,w60,shot:pocket4-a"),
        ("bag-tm", nav(7) + ",A,w90,RIGHT*3,w90,shot:tm,DOWN*60,w90,shot:tm-end,RIGHT,w90,shot:next,SEL,w60,shot:sel,"
                   "B,w40,START,w60,shot:start"),
        ("decor", nav(7) + ",DOWN,A,w90,shot:decor,A,w60,shot:decor-cat,A,w60,shot:decor-a,DOWN*2,A,w60,shot:decor-b"),
    ],
    "flags": [
        ("counters", nav(8) + ",shot:counters,A,w90,shot:money-edit,B,w60,shot:closed,DOWN*12,w60,shot:counters-end,"
                     "shot:end-a"),
        ("flags", nav(8) + ",R,w60,shot:flags,A,w60,shot:section,DOWN,A,w90,shot:caution,A,w60,shot:flag-a,UP*3,w90,shot:flags-end,"
                  "SEL,w60,shot:jump,DOWN*14,w40,shot:down14"),
    ],
    "bases": [
        ("bases", nav(9) + ",shot:list,DOWN*2,w40,shot:last,A,w90,shot:detail,SEL,w60,shot:look,B,w40,DOWN*5,w40,"
                  "shot:detail-last"),
        ("blocks", nav(10) + ",shot:case,A,w90,shot:block-a,B,w60,shot:closed,UP,w60,shot:wrap,SEL,w60,shot:sel"),
    ],
    "events": [
        ("tickets", nav(0, 1) + ",shot:tickets,DOWN*8,w40,shot:last,A,w90,shot:ask"),
        ("records", nav(1, 1) + ",shot:records,A,w90,shot:a,B,w60,R,w90,shot:R,SEL,w60,shot:sel"),
        ("frontier", nav(2, 1) + ",shot:frontier,A,w90,shot:a,B,w60,DOWN*20,w60,shot:end,R,w90,shot:R"),
        ("fly", nav(3, 1) + ",shot:fly,DOWN*30,w60,shot:end,A,w90,shot:a,SEL,w60,shot:sel"),
        ("contests", nav(4, 1) + ",shot:contests,A,w90,shot:a,DOWN*10,w40,shot:down,R,w60,shot:R"),
    ],
    "map": [
        ("map", nav(5, 1) + ",w200,shot:map,A,w120,shot:info,START,w1500,shot:lists,DOWN*30,w300,shot:lists-end,"
                "RIGHT,w900,shot:group2,RIGHT,w900,shot:group3,B,w300,shot:back"),
        ("map-sel", nav(5, 1) + ",w200,SEL,w90,shot:sel,B,w60,R,w90,shot:R,L*2,w90,shot:L,B,w90,shot:left"),
    ],
    "tail": [
        ("gbimport", nav(6, 1) + ",shot:gbimport"),
        ("transfers", nav(7, 1) + ",shot:transfers,A,w90,shot:a"),
        ("history", nav(8, 1) + ",shot:history,A,w90,shot:a"),
        ("settings", nav(9, 1) + ",shot:settings,A,w90,shot:a1,DOWN*5,w40,shot:mid,DOWN*20,w40,shot:end,A,w90,shot:end-a"),
        ("legality", "A,w40,DOWN*2,A,w90,shot:first,DOWN*20,w60,shot:end,B,w90,shot:closed,DOWN*5,RIGHT*5,w40,A,DOWN*2,A,w90,shot:other"),
        ("item", "A,w40,DOWN,A,w90,shot:item"),
    ],
}


def run_group(a: argparse.Namespace, group: str) -> None:
    """Boot every tour of `group` fresh and write its contact sheet."""
    tag = f"{a.game}-{'noart' if a.noart else 'art'}"
    out = a.out / tag / group
    sav = (base.CORPUS / f"{a.game}.sav").read_bytes()
    work = out / "img"
    if a.noart:
        work.mkdir(parents=True, exist_ok=True)
        (work / "in.sav").write_bytes(sav)
        img = work / f"{group}.gba"
        subprocess.run([sys.executable, str(HERE / "fuse_sav.py"), str(a.delta), str(work / "in.sav"), "-o", str(img)],
                       check=True, capture_output=True)
    else:
        img = base.fuse(a.delta, a.game, sav, work, group)
    cells = []
    for name, keys in base_tours(a, group):
        img.with_suffix(".sav").unlink(missing_ok=True)
        drive = base.Drive(img, out, f"{name}-")
        drive.keys(f"{base.BOOT},{keys}")
        cells += [(out / f"{name}-{tok.strip()[5:]}.png", f"{name}-{tok.strip()[5:]}")
                  for tok in keys.split(",") if tok.strip().startswith("shot:")]
        print(tag, group, name, "done", flush=True)
    for index in range(0, len(cells), 12):
        base.sheet(cells[index:index + 12], a.out / "sheets" / f"{tag}-{group}-{index // 12}.png", cols=3, scale=2)
    for leftover in work.iterdir():
        leftover.unlink()
    work.rmdir()


def base_tours(a: argparse.Namespace, group: str) -> list:
    """The group's tours, or the ad-hoc --tour NAME=KEYS ones."""
    if a.tour:
        return [tuple(spec.split("=", 1)) for spec in a.tour]
    return GROUPS[group]


def card_tour(vehicle: Path, out: Path) -> None:
    """The screens that need a card (file list, file menu, Bank), on the virtual SD.

    `vehicle` is PDNA_ARTLESS with tools/b548c_vsd_vehicle.patch applied (see tools/b559_vsd.py)."""
    import b559_vsd
    import perf_vsd
    run = b559_vsd.Run(argparse.Namespace(vehicle=str(vehicle), out=str(out)), "card")
    sav = (b559_vsd.ROOT / "tests/fixtures/POKEMON_EMER_BPEE00.sav").read_bytes()
    files = {"/Emerald.sav": sav,
             "/A very long save file name that cannot fit on one line of the file list.sav": sav,
             "/Emerald.gba": (run.roms / "Emerald.gba").read_bytes(),
             "/notes.txt": b"x",
             "/A very long folder name that cannot fit on one line either/readme.txt": b"x",
             "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nromask=1\nanim=0\nicdecl=1\n"}
    files.update({f"/filler {n:02d}.sav": b"x" * 16 for n in range(30)})
    img = run.out / "card.img"
    perf_vsd.build_img(run.gs._vsd_img_bin(), img, files)
    run.boot(img)

    def step(name: str, keys: str = "") -> None:
        if keys:
            run.keys(keys)
        run.shot(name, keys or "boot")

    step("list-first")
    step("list-down", "DOWN*3")
    step("list-start", "START")
    step("list-start-closed", "B")
    step("list-sel", "SEL")
    step("list-sel-closed", "B")
    step("list-R", "R")
    step("list-end", "DOWN*60")
    step("list-L", "L")
    run.boot(img)
    shown = sorted((p[1:] for p in run.card().files if p.count("/") == 1 and ".sav" in p.lower()), key=str.lower)
    folders = len({p.split("/")[1] for p in run.card().files if p.count("/") > 1})
    step("open-cursor", f"DOWN*{folders + shown.index('Emerald.sav')}")
    step("open", "A")
    step("bank", "START,DOWN,A")
    step("bank-title", "UP")
    step("bank-next", "R")
    step("bank-next-next", "R")
    step("bank-prev", "L,L")
    step("bank-menu", "SEL")
    step("bank-menu-closed", "B")
    step("bank-cell-popup", "DOWN,A")
    step("bank-popup-closed", "B")
    step("bank-left", "B")
    run.off()
    img.unlink()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--delta", type=Path, help="pokedna-delta-artless.gba")
    ap.add_argument("--card-vehicle", type=Path, help="run only the card tour on this vsd vehicle")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[], help="group name (repeatable)")
    ap.add_argument("--game", default="Emerald")
    ap.add_argument("--noart", action="store_true")
    ap.add_argument("--tour", action="append", help="NAME=KEYS, replaces the group's tours")
    a = ap.parse_args()
    a.out = a.out.resolve()
    if a.card_vehicle:
        card_tour(a.card_vehicle.resolve(), a.out)
        return 0
    if not a.delta:
        ap.error("--delta or --card-vehicle is required")
    a.delta = a.delta.resolve()
    for group in a.only or list(GROUPS):
        run_group(a, group)
    return 0


if __name__ == "__main__":
    sys.exit(main())

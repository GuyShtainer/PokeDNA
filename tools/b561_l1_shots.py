#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l1_shots.py -- B561-L1: the battle record pages (summary line, teams page, teams over a .rec file) shot in mGBA.

Vehicle: pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`), fused with the corpus Emerald.gba (fuse_rom.py, the
trainer names) and then the fixture save tests/fixtures/POKEMON_EMER_BPEE00.sav (fuse_sav.py: Battle Factory, Level 50,
opponent trainer 70), run on a virtual SD card so A on the summary really exports a .rec the files page can open.

    python3 tools/b561_l1_shots.py --vehicle X.gba --out DIR [--sheet SHEET.png] [--sd-vehicle Y.gba]

Frame 09 needs Y: delta-artless NOPLANT=1 built with tools/perf_vsd/regsd_vehicle.patch applied (the plain delta build never
reads config.cfg, so no ROM path is registered there). Without --sd-vehicle, 09 is skipped.

Shots: 01 summary ("Single vs LIZBETH" + the who-won line), 02 teams page (your first mon), 03 teams page, opponent column,
third mon (battle-record/teams), 04 the export done, 05 files page, 06 the .rec preview, 07 its teams page
(battle-record/file-preview), 08 a hand-made Tower link multi .rec with an egg in your second lane
(battle-record/tower-egg), 09 the summary of an UNFUSED image: the trainer name is read from /Emerald.gba on the card
(battle-record/summary-sd-rom); the same run without that file must say "Trainer #70" (claim only, not on the sheet).  States go to PDNA_STATES_DIR (default: the shared library) as set "battle-record".
Retail art is never involved (artless image + the user's own ROM); nothing here is committed.
"""
from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import g3_shots  # noqa: E402
import pdna_paths  # noqa: E402
import pdna_states as ps  # noqa: E402
import perf_vsd as pv  # noqa: E402
import gb_contact_sheet  # noqa: E402
import gb_claims  # noqa: E402

BIG, SET = gb_shots.BIG_SETTLE, gb_shots.SETTLE
SET_NAME = "battle-record"
SAVE = ROOT / "tests" / "fixtures" / "POKEMON_EMER_BPEE00.sav"


def fuse_save(image: Path, out: Path) -> Path:
    r = subprocess.run([sys.executable, str(HERE / "fuse_sav.py"), str(image), str(SAVE), "-o", str(out)], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"fuse_sav.py failed: {r.stderr[-300:]}")
    return out


def tower_rec() -> bytes:
    """A hand-made Tower link multi record: the fixture's record sector with its flags, opponents, facility and egg bit changed."""
    d = bytearray(SAVE.read_bytes()[0x1F000:0x20000])
    struct.pack_into("<I", d, 1264, 0x02800149)
    struct.pack_into("<HH", d, 1272, 70, 71)
    d[1281] = 0                                                         # facility: Tower
    d[4 + 100 + 0x13] |= 0x04                                           # your second Pokemon: egg
    struct.pack_into("<I", d, 3968, sum(d[4:3968]) & 0xFFFFFFFF)
    return bytes(d)


def fuse(vehicle: Path, work: Path) -> Path:
    a, b = work / "rom.gba", work / "fused.gba"
    r = subprocess.run([sys.executable, str(HERE / "fuse_rom.py"), str(vehicle), str(pdna_paths.roms_dir() / "Emerald.gba"),
                        "-o", str(a), "--yes"], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"fuse_rom.py failed: {r.stderr[-300:]}")
    return fuse_save(a, b)


class Rig:
    def __init__(self, image: Path, work: Path, out: Path, files: "dict | None" = None, tag: str = "card",
                 recipe: str = "POKEMON_EMER_BPEE00.sav + Emerald.gba fused into delta-artless NOPLANT, empty VSD card") -> None:
        core_mod, image_mod = gb_shots.load_mgba()
        self.image, self.out = image, out
        card = work / f"{tag}.img"
        pv.build_img(gb_shots._vsd_img_bin(), card, {"/README.TXT": b"b561\n", **(files or {})})
        self.recipe = recipe
        self.card = card
        self.s = gb_shots.Session(core_mod, image_mod, image, out, "b561_", vsd_img=card)
        self.frames: list[tuple[Path, str]] = []

    def shot(self, name: str, caption: str, claim=None, absent=None) -> Path:
        p = self.s.shot(name, caption, allow_same=True, claim=claim, claim_absent=absent)
        self.frames.append((p, caption))
        return p

    def settle_io(self, idle: int = 200) -> None:
        self.s.run(idle)

    def boot_to_record(self) -> None:
        s = self.s
        s.run(500)
        s.tap("START", settle=BIG)
        s.press_n("DOWN", g3_shots.nav_index("Records"), settle=SET)
        s.tap("A", settle=BIG); s.run(300)


def save_state(rig: Rig, name: str, what: str, keys: str) -> None:
    """State + first-frame PNG + MAP row; the card image goes beside it (the state needs it: VSD mailbox)."""
    s = rig.s
    s.run(2)
    path = ps.state_path(SET_NAME, name)
    ps.atomic_write(path, bytes(s.core.save_raw_state()))
    shutil.copyfile(rig.card, path.with_suffix(".img"))
    ps.write_map_row(SET_NAME, {
        "name": name, "what it shows": what, "kind": "own-rom", "fits": ps.fingerprint("own-rom", rig.image),
        "recipe": f"{rig.recipe} (.img beside the state): "
                  f"tools/b561_l1_shots.py: run 500, START, DOWN x Records, A, run 300, {keys}".replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    s.screen.to_pil().convert("RGB").save(path.with_suffix(".png"))


def tower_egg(img: Path, work: Path, out: Path) -> list:
    rig = Rig(img, work, out, {"/PokeDNA/battles/TOWER.rec": tower_rec()}, "tower",
              "POKEMON_EMER_BPEE00.sav + Emerald.gba fused into delta-artless NOPLANT, VSD card with a hand-made /PokeDNA/battles/TOWER.rec (tower_rec())")
    s = rig.s
    rig.boot_to_record()
    for _ in range(3):
        s.tap("R", settle=BIG)
    s.run(600)
    s.tap("A", settle=BIG); s.run(600)
    rig.shot("08_tower_egg", "hand-made Tower link multi .rec: both opponents named; your second lane says EGG",
             claim=["Battle Tower", "Multi vs LIZBETH and", "EGG"])
    save_state(rig, "tower-egg", "Preview of a hand-made Tower link multi .rec with an egg in your second lane",
               "R x3 (files), A (preview)")
    return rig.frames


def sd_rom(vehicle: Path, work: Path, out: Path) -> list:
    """No fused ROM: the only source of the trainer name is the registered Emerald file on the card."""
    img = fuse_save(vehicle, work / "nofuse.gba")
    cfg = {"/PokeDNA/config.cfg": b"romem=/Emerald.gba\nanim=0\nicdecl=1\n"}
    for tag, extra, name, caption, claim, absent in (
            ("norom", {}, "ctl_no_rom", "control: romem= names a file the card does not hold", ["Trainer #70"], ["LIZBETH"]),
            ("sdrom", {"/Emerald.gba": (pdna_paths.roms_dir() / "Emerald.gba").read_bytes()}, "09_sd_rom",
             "no fused ROM: 'Single vs LIZBETH' read from /Emerald.gba on the card (without the file: 'Trainer #70')",
             ["Single vs LIZBETH"], None)):
        rig = Rig(img, work, out, {**cfg, **extra}, tag,
                  "POKEMON_EMER_BPEE00.sav fused into delta-artless NOPLANT + regsd_vehicle.patch (no ROM fused), VSD card with /Emerald.gba + config.cfg romem=")
        rig.boot_to_record()
        rig.s.run(600)
        rig.shot(name, caption, claim=claim, absent=absent)
    save_state(rig, "summary-sd-rom", "Battle record summary with the trainer name read from the Emerald ROM file on the SD card",
               "nothing else")
    return rig.frames


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--vehicle", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--sheet", type=Path)
    ap.add_argument("--sd-vehicle", type=Path, help="vehicle with regsd_vehicle.patch applied (frame 09)")
    a = ap.parse_args(argv)
    a.out.mkdir(parents=True, exist_ok=True)
    work = a.out / "work"
    work.mkdir(exist_ok=True)
    img = fuse(a.vehicle, work)
    rig = Rig(img, work, a.out)
    s = rig.s
    rig.boot_to_record()
    rig.shot("01_summary", "summary page: facility + level, opponent line 'Single vs LIZBETH', the who-won note")
    s.tap("R", settle=BIG); s.run(60)
    rig.shot("02_teams", "teams page: your team picked, first mon's details below")
    s.tap("RIGHT", settle=SET); s.press_n("DOWN", 2, settle=SET); s.run(30)
    rig.shot("03_teams_opp3", "teams page: OPPONENT column, third mon picked (battle-record/teams)")
    save_state(rig, "teams", "Emerald Battle Factory record, teams page, opponent column, third mon (CHINCHOU/ROSELIA picked), 'Single vs LIZBETH' on the summary",
               "R (teams), RIGHT, DOWN x2")
    for k in ("L",):
        s.tap(k, settle=BIG)
    s.run(60)
    s.tap("A", settle=BIG); s.run(900)                                    # export the .rec + .txt to the card
    rig.shot("04_exported", "summary page again, A pressed: the export notice")
    s.tap("A", settle=BIG); s.run(300)
    s.tap("R", settle=BIG); s.tap("R", settle=BIG); s.tap("R", settle=BIG); s.run(600)
    rig.shot("05_files", "files page after R x3: the exported .rec")
    s.tap("A", settle=BIG); s.run(600)
    rig.shot("06_preview", "file preview: summary over the loaded file, footer 'A teams  B back'")
    s.tap("A", settle=BIG); s.run(60)
    s.press_n("DOWN", 1, settle=SET); s.tap("RIGHT", settle=SET)
    rig.shot("07_file_teams", "teams over the loaded file (battle-record/file-preview)")
    save_state(rig, "file-preview", "Teams page over an exported .rec opened from the files page",
               "L, A (export), A, R x3 (files), A (preview), A (teams), DOWN, RIGHT")
    frames = rig.frames + tower_egg(img, work, a.out)
    if a.sd_vehicle:
        frames += sd_rom(a.sd_vehicle, work, a.out)
    else:
        print("09_sd_rom skipped: no --sd-vehicle")
    sheet = a.sheet or a.out / "sheet.png"
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())

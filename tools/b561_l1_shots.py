#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l1_shots.py -- B561-L1: the battle record pages (summary line, teams page, teams over a .rec file) shot in mGBA.

Vehicle: pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`), fused with the corpus Emerald.gba (fuse_rom.py, the
trainer names) and then the fixture save tests/fixtures/POKEMON_EMER_BPEE00.sav (fuse_sav.py: Battle Factory, Level 50,
opponent trainer 70), run on a virtual SD card so A on the summary really exports a .rec the files page can open.

    python3 tools/b561_l1_shots.py --vehicle X.gba --out DIR [--sheet SHEET.png]

Shots: 01 summary ("Single vs LIZBETH" + the who-won line), 02 teams page (your first mon), 03 teams page, opponent column,
third mon (battle-record/teams), 04 the export done, 05 files page, 06 the .rec preview, 07 its teams page
(battle-record/file-preview).  States go to PDNA_STATES_DIR (default: the shared library) as set "battle-record".
Retail art is never involved (artless image + the user's own ROM); nothing here is committed.
"""
from __future__ import annotations

import argparse
import shutil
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


def fuse(vehicle: Path, work: Path) -> Path:
    a, b = work / "rom.gba", work / "fused.gba"
    for cmd in ([sys.executable, str(HERE / "fuse_rom.py"), str(vehicle), str(pdna_paths.roms_dir() / "Emerald.gba"), "-o", str(a), "--yes"],
                [sys.executable, str(HERE / "fuse_sav.py"), str(a), str(SAVE), "-o", str(b)]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            sys.exit(f"{cmd[1]} failed: {r.stderr[-300:]}")
    return b


class Rig:
    def __init__(self, image: Path, work: Path, out: Path) -> None:
        core_mod, image_mod = gb_shots.load_mgba()
        self.image, self.out = image, out
        card = work / "card.img"
        pv.build_img(gb_shots._vsd_img_bin(), card, {"/README.TXT": b"b561\n"})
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
        "recipe": f"POKEMON_EMER_BPEE00.sav + Emerald.gba fused into delta-artless NOPLANT, empty VSD card (.img beside the state): "
                  f"tools/b561_l1_shots.py: run 500, START, DOWN x Records, A, run 300, {keys}".replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    s.screen.to_pil().convert("RGB").save(path.with_suffix(".png"))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--vehicle", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--sheet", type=Path)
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
    sheet = a.sheet or a.out / "sheet.png"
    gb_contact_sheet.render_sheet(rig.frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())

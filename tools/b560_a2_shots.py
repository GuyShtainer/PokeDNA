#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b560_a2_shots.py -- B560 slice A2 frames (test T11) and the T12 open-time measurement.

Vehicle: pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`) fused with a corpus save (and ROM for Gen 3):
  Emerald.gba, EmeraldFlag.gba (fuse_sav.py of tools/b560_a2_flag_save.py's output, then fuse_rom.py), LeafGreen.gba (tools/fuse_sav.py then tools/fuse_rom.py --yes), Red.gba (tools/fuse_gb.py).
States come from tools/pdna_states_seed.py's own recipes (g3-twins/emerald-box-legality, gb-box/red-box-legality); a state
that does not fit the image is remade, so this runs on a lane image with a private PDNA_STATES_DIR and on the merged image
with the shared one (PDNA_STATES_DIR=<main>/states).

    PDNA_STATES_DIR=<dir> python3 tools/b560_a2_shots.py IMGDIR OUTDIR [SHEET.png]

Frames: 01 LEGAL with its origin line (RNG ran on open) | 02 CANNOT TELL with the A origin footer | 03 the pick list |
04 after a pick (two rows added at the top, grade unchanged) | 05 sweep with the grey count | 06 a pick from the sweep, an RNG row.
T12: frames the RNG panel is on screen after the Legality row's A on the Emerald state (an upper bound on the extra open time).
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_claims  # noqa: E402
import gb_shots  # noqa: E402
import pdna_states as ps  # noqa: E402
import pdna_states_seed as seed  # noqa: E402

BIG = seed.BIG
SET = seed.SET


def states(img_dir: Path) -> dict:
    return {(s, n): (what, image, rec) for s, n, what, image, rec in seed.own_rom_states(img_dir)}


def open_state(core_mod, image_mod, img_dir: Path, out: Path, set_name: str, name: str, st: dict):
    what, image, rec = st[(set_name, name)]
    s = gb_shots.Session(core_mod, image_mod, img_dir / image, out, name + "_")
    ps.start_from(s, set_name, name, rec, what=what, kind="own-rom", mgba_ver=ps.mgba_version())
    return s


def text_on(frame, text) -> bool:
    return bool(gb_claims.find(frame, text))


def t12(core_mod, image_mod, img_dir: Path, out: Path) -> int:
    """Frames from the A on the Legality row until the RNG panel is gone, Emerald slot 0."""
    s = gb_shots.Session(core_mod, image_mod, img_dir / "Emerald.gba", out, "t12_")
    s.run(300); s.tap("A", settle=300); s.run(200)
    s.tap("A", settle=BIG); s.run(100); s.press_n("DOWN", 2, SET)
    s.tap("A", settle=0)
    seen, gone, n = False, None, 0
    for n in range(1, 900):
        s.run(1)
        f = s.screen.to_pil().convert("RGB")
        if text_on(f, "RNG CHECK"):
            seen = True
        elif seen:
            gone = n
            break
    last_on = n
    print(f"T12: RNG panel seen={seen}; gone after {gone} frames = {gone / 59.7275 * 1000:.0f} ms" if gone else f"T12: panel seen={seen} not gone in {last_on} frames")
    return gone or -1


def main() -> int:
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    img_dir, out = Path(sys.argv[1]), Path(sys.argv[2])
    sheet = Path(sys.argv[3]) if len(sys.argv) > 3 else out / "sheet.png"
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    st = states(img_dir)
    frames = []

    s = open_state(core_mod, image_mod, img_dir, out, "g3-twins", "emerald-box-legality", st)
    frames.append((s.shot("01-legal", "Emerald slot 0: LEGAL, origin line 'Wild, NEW MAUVILLE', PID/RNG row from the RNG that ran on open", allow_same=True), "LEGAL + origin line"))
    em = s
    s = open_state(core_mod, image_mod, img_dir, out, "gb-box", "red-box-legality", st)
    frames.append((s.shot("02-cannot-tell", "Bank slot 0: CANNOT TELL (grey) with the origin sentence; footer offers A origin", allow_same=True), "CANNOT TELL"))
    s.tap("A", settle=BIG)
    frames.append((s.shot("03-pick-list", "A opens WHERE IS IT FROM? with the two real options and I don't know"), "pick list"))
    s.tap("A", settle=BIG)
    frames.append((s.shot("04-after-pick", "after the first pick: You say row and check line on top, banner still CANNOT TELL"), "after a pick"))
    s.tap("R", settle=BIG * 2)
    frames.append((s.shot("05-sweep", "R sweep of the Bank box: nothing questionable, N cannot tell counted"), "sweep, grey count"))
    what = "Emerald box with one edited record (tools/b560_a2_flag_save.py), box slot 0 LEGALITY screen"
    rec = seed.g3_recipe(img_dir / "EmeraldFlag.gba", ps.tap("A", BIG), ps.run(100), ps.press("DOWN", 2, SET), ps.tap("A", BIG), ps.run(200))
    s2 = gb_shots.Session(core_mod, image_mod, img_dir / "EmeraldFlag.gba", out, "flag_")
    ps.start_from(s2, "g3-twins", "emerald-flag-box-legality", rec, what=what, kind="own-rom", mgba_ver=ps.mgba_version())
    s2.tap("R", settle=BIG * 2)
    frames.append((s2.shot("06-sweep-flag", "Emerald box sweep (one edited record): flagged cells worst first plus the grey count line"), "Emerald sweep"))
    s2.tap("A", settle=BIG * 4)
    frames.append((s2.shot("07-sweep-pick", "A on the first sweep row opens that cell; the RNG ran on open, so the PID/RNG row is there"), "pick from sweep"))
    t12(core_mod, image_mod, img_dir, out)
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())

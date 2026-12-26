#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b577_shots.py -- B577 test T9: the legality screen of listed event and Colosseum/XD Pokemon, and its open time.

Vehicle: pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`) fused with the B577 test save (tools/b577_save.py)
and Emerald.gba, as EmeraldB577.gba. States come from tools/pdna_states_seed.py (b577_states).

    PDNA_STATES_DIR=<main>/states python3 tools/b577_shots.py IMGDIR OUTDIR SHEET.png

Every frame's text is checked with tools/gb_claims.py. The open time is the number of frames from the A on the
Legality row until the "RNG CHECK" panel is gone, per Pokemon (limit 30).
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

IMAGE = "EmeraldB577.gba"
OPEN_LIMIT = 30

# state name -> (caption, texts that must be on the frame)
FRAMES = (
    ("b577-jirachi-legal", "Listed event, all fits: LEGAL",
     ("LEGAL", "Fits event: WISHMKR, id 20043", "Event RNG fits, seed")),
    ("b577-tanabata-norng", "One IV off: CANNOT TELL",
     ("CANNOT TELL", "Fits event: Japan, id 40707", "Event RNG does not fit")),
    ("b577-xd-legal", "XD shadow: LEGAL, trainer not checked",
     ("LEGAL", "Fits an XD Pokemon", "GameCube RNG fits, seed", "Not checked: trainer's other Pokemon")),
    ("b577-umbreon-unchecked", "Method not checked: CANNOT TELL",
     ("CANNOT TELL", "Fits a Colosseum Pokemon", "This Pokemon's RNG is not checked")),
    ("b577-tanabata-pick", "Pick: Official event", ("You say: Official event", "Fits an event on the list.")),
)


def seen(frame, text: str) -> bool:
    return bool(gb_claims.find(frame, text))


def open_time(core_mod, image_mod, img: Path, out: Path, slot: int) -> "tuple[int, int]":
    """(frames from A until the RNG panel is gone, frames the panel was on screen); (-1, 0) if it never left."""
    s = gb_shots.Session(core_mod, image_mod, img, out, f"t{slot}_")
    s.run(300)
    s.tap("A", settle=300)
    s.run(200)
    if slot:
        s.press_n("RIGHT", slot, seed.SET)
    s.tap("A", settle=seed.BIG)
    s.run(100)
    s.press_n("DOWN", 2, seed.SET)
    s.tap("A", settle=0)
    up = 0
    for n in range(1, 900):
        s.run(1)
        f = s.screen.to_pil().convert("RGB")
        if seen(f, "RNG CHECK"):
            up += 1
        elif up:
            return n, up
    return -1, up


def main() -> int:
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    img_dir, out, sheet = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    recipes = {n: (w, r) for _s, n, w, _i, r in seed.b577_states(img_dir)}
    bad, frames = [], []
    for name, caption, texts in FRAMES:
        what, recipe = recipes[name]
        s = gb_shots.Session(core_mod, image_mod, img_dir / IMAGE, out, name + "_")
        ps.start_from(s, "g3-twins", name, recipe, what=what, kind="own-rom", mgba_ver=ps.mgba_version())
        s.run(2)
        shot = s.shot(name, caption, allow_same=True)
        seed.save_preview(ps.state_dir("g3-twins") / f"{name}.png", s.screen.to_pil())
        frames.append((shot, caption))
        frame = s.screen.to_pil().convert("RGB")
        missing = [t for t in texts if not seen(frame, t)]
        print(f"{name}: {'ok' if not missing else 'MISSING ' + repr(missing)}")
        bad += missing
    for slot, (name, _c, _t) in enumerate(FRAMES[:4]):
        gone, up = open_time(core_mod, image_mod, img_dir / IMAGE, out, slot)
        print(f"open slot {slot} ({name}): panel gone {gone} frames after A, on screen {up} frames")
        if not 0 <= gone <= OPEN_LIMIT:
            print(f"  over the {OPEN_LIMIT}-frame limit (reported, not tuned)")
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

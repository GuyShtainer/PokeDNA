#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b577_shots.py -- B577 test T9: the legality screen of listed event and Colosseum/XD Pokemon, and its open time.

Vehicle: pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`) fused with the B577 test save (tools/b577_save.py)
and Emerald.gba, as EmeraldB577.gba. States come from tools/pdna_states_seed.py (b577_states).

    PDNA_STATES_DIR=<main>/states python3 tools/b577_shots.py IMGDIR OUTDIR SHEET.png

Every frame's text is checked with tools/gb_claims.py. The open time is the number of frames from the A press on the
Legality row until the screen reaches its final picture (goal: at most 30 frames more than an ordinary wild Pokemon).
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
    ("b577-tanabata-pick", "Pick: Official event",
     ("You say: Official event", "Fits a listed event, but not its RNG.")),
    ("b577-pcny-legal", "New York gift, all fits: LEGAL", ("LEGAL", "Fits event: PCNY", "Event RNG fits, seed")),
    ("b577-egg-move", "Hatched with an event egg's move", ("CANNOT TELL", "WISH: known from event eggs")),
    ("b577-renamed-nick", "Event gift renamed: CANNOT TELL, why",
     ("CANNOT TELL", "Fits event: WISHMKR, id 20043", "Nickname not explained")),
    ("b577-disc-gift", "GameCube gift: trainer name not checked",
     ("LEGAL", "Fits a GameCube gift, id 31121", "Not checked: trainer name")),
    ("b577-disc-event-pick", "Official event picked on a GameCube gift",
     ("CANNOT TELL", "Fits a GameCube gift, id 31121", "Fits a GameCube gift, not an event.")),
)


def seen(frame, text: str) -> bool:
    return bool(gb_claims.find(frame, text))


# (box 1 slot, what): the LEGAL event, the slowest refusal (a Negai Jirachi no row's RNG fits, both rows searched) and a
# wild Pokemon of the save the test records were written into (the comparison).
TIMED = ((0, "listed event, LEGAL"), (4, "Negai Jirachi, fits neither row"), (10, "ordinary wild Pokemon"))
STILL = 60  # frames without a change (and no search panel) that end a measurement


def open_time(core_mod, image_mod, img: Path, out: Path, slot: int) -> "tuple[int, int]":
    """(frames from the A press until the screen is its final one, frames the RNG panel was on screen); (-1, up) if it
    never settled. The text search runs on the panel's region only, once per different picture: on every whole frame
    it takes about 0.1 s, which made a long RNG search look like a hang."""
    s = gb_shots.Session(core_mod, image_mod, img, out, f"t{slot}_")
    s.run(300)
    s.tap("A", settle=300)
    s.run(200)
    s.press_n("DOWN", slot // 6, seed.SET)
    s.press_n("RIGHT", slot % 6, seed.SET)
    s.tap("A", settle=seed.BIG)
    s.run(100)
    s.press_n("DOWN", 2, seed.SET)
    s.core.set_keys(raw=gb_shots.KEY["A"])
    panel: "dict[bytes, bool]" = {}
    up, last, same_since = 0, None, 0
    for n in range(1, 3600):
        if n == gb_shots.HOLD + 1:
            s.core.set_keys(raw=0)
        s.run(1)
        f = s.screen.to_pil().convert("RGB")
        crop = f.crop((40, 62, 200, 100))
        key = crop.tobytes()
        if key not in panel:
            panel[key] = seen(crop, "RNG CHECK")
        whole = f.tobytes()
        if whole != last:
            last, same_since = whole, n
        if panel[key]:
            up += 1
        elif n - same_since >= STILL:
            f.save(out / f"open_slot{slot}.png")
            return same_since, up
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
    base = None
    for slot, what in reversed(TIMED):  # the wild one first: the others are read against it
        done, up = open_time(core_mod, image_mod, img_dir / IMAGE, out, slot)
        if base is None:
            base = done
        extra = done - base
        print(f"open slot {slot} ({what}): {done} frames ({done * 1000 / 59.7:.0f} ms) after A, "
              f"{extra:+d} frames on the wild one, search panel on screen {up} frames")
        if done < 0 or extra > OPEN_LIMIT:
            print(f"  over the {OPEN_LIMIT}-frame goal (reported, not tuned)")
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

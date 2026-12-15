#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b535_shots.py -- B535 map-panel leftovers, shot and byte-checked on the Gen-3 images (mGBA, test tooling only).

    python3 tools/b535_shots.py --img-dir DIR --out DIR [--only GROUP ...]
    DIR holds Emerald.gba and Ruby.gba (fuse_sav.py + fuse_rom.py of the delta-artless build); set G3_ELF to its ELF.
    New states go to $PDNA_STATES_DIR (default <out>/states), never into the library directly.

Groups
  slide-reset   Emerald Berry Master's house (31.0): two long names ("Berry Master", "Berry wife"). The cursor row slides; DOWN
                must show the NEXT row's name from its first glyph (offset back to 0), and UP must do the same.  Asserted by
                exact-pixel text search (gb_claims.find), not by eye.
  ruby-exc      Ruby Route 114 (0.29): the always-shown Poochyena (sprite 98, an RS exception found by tools/ruby_exc_scan.c).
  items-twin    Emerald Route 119 (0.34) ITEMS tab: twin names (Elixir x2, Hyper Potion x2) get the " 1" / " 2" suffix.
  people-thismap  Emerald Littleroot (0.9) People panel on THIS MAP (the state g3-twins/emerald-people-thismap, remade).
"""
from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import gb_claims  # noqa: E402
import b509_shots as b9  # noqa: E402

BIG, SET = b9.BIG, b9.SET


def _frame(rig: "b9.Rig"):
    return rig.s.screen.to_pil().convert("RGB")


def poll_until(rig: "b9.Rig", text: str, limit: int = 600, step: int = 3) -> int:
    """Run `step` frames at a time until `text` is on screen; return the frames run, or raise (bounded)."""
    for n in range(0, limit, step):
        if rig.has(text):
            return n
        rig.s.run(step)
    raise RuntimeError(f"poll_until: {text!r} never appeared in {limit} frames")


def check(rig: "b9.Rig", ok: bool, what: str) -> None:
    print(f"  [{'CLAIM ok' if ok else 'CLAIM FAILED'}] {what}")
    if not ok:
        rig.s.any_claim_failed = True


def frames_until_gone(rig: "b9.Rig", text: str, limit: int = 200) -> int:
    """Run one frame at a time until `text` is no longer on screen; return the frames run (bounded by `limit`, then -1)."""
    for n in range(limit):
        if not rig.has(text):
            return n
        rig.s.run(1)
    return -1


# One slide period starts with PDNA_A2_SLIDE_PAUSE (60) still frames, then one glyph per PDNA_A2_SLIDE_STEP (12): the first change
# after the slide state is reset (t = 0) comes at frame 72 counted from the key hit.  tap() itself spends HOLD + settle = 5 frames
# after the hit, so the first change is expected about 67 frames after tap() returns.  A carried (not reset) timer changes
# at once or at an arbitrary point.
FIRST_CHANGE = (55, 80)


def run_slide_reset(cm, im, img_dir: Path, out: Path) -> "b9.Rig":
    rig = b9.Rig(cm, im, img_dir / "Emerald.gba", out / "slide-reset", "slide_")
    s = rig.s
    rig.boot_gen3_map()
    rig.open_panel()
    b9.enter_this_map(rig, (31, 0))
    s.run(10)
    n = poll_until(rig, "ry Master")
    rig.shot("01_row1_slid", f"Berry Master's house, cursor row 1 'Berry Master' (12 glyphs, field 9) slid to its end ('ry Master', offset 3) after {n} more frames",
             allow_same=True)
    s.tap("DOWN", settle=2)
    rig.shot("02_row2_after_down", "DOWN from the slid row 1: the new cursor row 2 shows its name from the FIRST glyph ('Berry wi.', static form); row 1 is back to 'Berry Ma.'",
             allow_same=True)
    check(rig, rig.has("Berry wi."), "after DOWN the cursor row 2 shows 'Berry wi.' (start of its name)")
    check(rig, rig.has("Berry Ma."), "after DOWN row 1 is the static 'Berry Ma.'")
    check(rig, not rig.has("ry Master") and not rig.has("y wife"), "after DOWN neither the slid row 1 text nor an offset-3 row 2 text is shown")
    f_down = frames_until_gone(rig, "Berry wi.")
    rig.shot("03_row2_slid", f"{f_down} frames after DOWN the new row's slide takes its first step ('erry wife', offset 1)", allow_same=True)
    check(rig, FIRST_CHANGE[0] <= f_down <= FIRST_CHANGE[1],
          f"row 2's first slide step comes {f_down} frames after DOWN (reset timer: expected {FIRST_CHANGE[0]}..{FIRST_CHANGE[1]}; a carried timer would be ~0)")
    poll_until(rig, "erry wife")
    s.run(20)
    s.tap("UP", settle=2)
    rig.shot("04_row1_after_up", "UP from the slid row 2: row 1 is the cursor again and starts at its first glyph ('Berry Ma.' static form), not at a carried offset",
             allow_same=True)
    check(rig, rig.has("Berry Ma.") and rig.has("Berry wi."), "after UP: row 1 'Berry Ma.' (cursor) and row 2 'Berry wi.' (static)")
    f_up = frames_until_gone(rig, "Berry Ma.")
    rig.shot("05_row1_slid", f"{f_up} frames after UP row 1's slide takes its first step ('erry Mast', offset 1)", allow_same=True)
    check(rig, FIRST_CHANGE[0] <= f_up <= FIRST_CHANGE[1],
          f"row 1's first slide step comes {f_up} frames after UP (expected {FIRST_CHANGE[0]}..{FIRST_CHANGE[1]})")
    print(f"  [measured] first slide step: {f_down} frames after DOWN, {f_up} frames after UP")
    rig.sheet("slide-reset")
    b9.save_state(rig, "map-names", "emerald-berry-slide", "Emerald Berry Master's house panel, THIS MAP, cursor on row 1 (two long names, slide running)",
                  "tools/b535_shots.py slide-reset: boot_gen3_map, START (panel), chooser Where=whole game, R pages to 31.0, START, step off, START, Where=this map, then poll to offset 3")
    return rig


def run_ruby_exc(cm, im, img_dir: Path, out: Path) -> "b9.Rig":
    rig = b9.Rig(cm, im, img_dir / "Ruby.gba", out / "ruby-exc", "rubyexc_")
    rig.boot_gen3_map()
    rig.open_panel()
    b9.enter_this_map(rig, (0, 29))
    rig.s.run(30)
    rig.s.tap("RIGHT", settle=SET)  # PEOPLE -> POKEMON tab: a sprite-98 overworld mon is a POKEMON row
    rig.s.run(30)
    rig.shot("01_panel", "Ruby Route 114 (0.29), POKEMON tab, THIS MAP: the always-shown Poochyena row (sprite 98)", allow_same=True)
    check(rig, rig.has("Poochyena"), "'Poochyena' is on the panel (Ruby sprite 98; Emerald calls the same sprite Zigzagoon)")
    check(rig, not rig.has("Zigzagoon"), "'Zigzagoon' is NOT on the panel")
    rig.sheet("ruby-exc")
    b9.save_state(rig, "map-names", "ruby-exception-panel", "Ruby Route 114 (0.29) panel: the RS-exception sprite 98 reads 'Poochyena' (always shown)",
                  "tools/b535_shots.py ruby-exc: boot_gen3_map, START (panel), chooser Where=whole game, R pages to 0.29, START, step off, START, Where=this map")
    return rig


def run_items_twin(cm, im, img_dir: Path, out: Path) -> "b9.Rig":
    rig = b9.Rig(cm, im, img_dir / "Emerald.gba", out / "items-twin", "twin_")
    s = rig.s
    rig.boot_gen3_map()
    rig.open_panel()
    b9.enter_this_map(rig, (0, 34))
    s.run(30)
    for _ in range(4):                                  # LEFT to the ITEMS tab (empty tabs are skipped)
        if rig.has("ITEMS"):
            break
        s.tap("LEFT", settle=BIG); s.run(60)
    rig.shot("01_items", "Emerald Route 119 (0.34), ITEMS tab, THIS MAP: twin names carry a ' 1' / ' 2' suffix", allow_same=True)
    check(rig, rig.has("ITEMS"), "the ITEMS tab is open")
    e1 = rig.has("ELIXIR 1")                            # the Elixir pair is 6 rows apart: 1 shows on the first screen, 2 after scrolling
    for _ in range(9):                                  # the panel shows 5 rows; walk down until the 2nd Elixir is up (bounded)
        if rig.has("ELIXIR 2"):
            break
        s.tap("DOWN", settle=SET); s.run(30)
    rig.shot("02_twins", "ITEMS tab scrolled: HYPER. 1, HYPER. 2 and ELIXIR 2 (the fitted twin names)", allow_same=True)
    check(rig, e1, "first screen shows 'ELIXIR 1'")
    check(rig, rig.has("ELIXIR 2"), "scrolled screen shows 'ELIXIR 2'")
    check(rig, rig.has("HYPER. 1") and rig.has("HYPER. 2"), "the Hyper Potion pair 'HYPER. 1' + 'HYPER. 2' is on one screen")
    rig.sheet("items-twin")
    b9.save_state(rig, "map-names", "emerald-items-twin-panel", "Emerald Route 119 (0.34) panel, ITEMS tab: Elixir / Hyper Potion twin rows with the ' 1' ' 2' suffix",
                  "tools/b535_shots.py items-twin: boot_gen3_map, START (panel), chooser Where=whole game, R pages to 0.34, START, step off, START, Where=this map, LEFT to ITEMS")
    return rig


def run_people_thismap(cm, im, img_dir: Path, out: Path) -> "b9.Rig":
    rig = b9.Rig(cm, im, img_dir / "Emerald.gba", out / "people-thismap", "people_")
    s = rig.s
    rig.boot_gen3_map()
    rig.open_panel()
    b9.enter_this_map(rig, (0, 9))
    s.run(30)
    rig.shot("01_littleroot", "Emerald Littleroot (0.9) People panel, THIS MAP: role names incl. the 'Rival' override", allow_same=True)
    check(rig, rig.has("PEOPLE"), "the PEOPLE tab is open")
    check(rig, rig.has("Rival"), "the Littleroot 'Rival' row (override word 107) is listed")
    rig.sheet("people-thismap")
    b9.save_state(rig, "g3-twins", "emerald-people-thismap", "Emerald Littleroot Town (0.9) map panel on People, THIS MAP: role names incl. the Rival override",
                  "tools/b535_shots.py people-thismap: boot_gen3_map, START (panel), chooser Where=whole game, R pages to 0.9, START, step off, START, Where=this map")
    return rig


GROUPS = {"slide-reset": run_slide_reset, "ruby-exc": run_ruby_exc, "items-twin": run_items_twin,
          "people-thismap": run_people_thismap}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[], choices=sorted(GROUPS))
    a = ap.parse_args(argv)
    os.environ.setdefault("PDNA_STATES_DIR", str(a.out / "states"))
    core_mod, image_mod = gb_shots.load_mgba()
    a.out.mkdir(parents=True, exist_ok=True)
    bad = False
    for name in (a.only or list(GROUPS)):
        print(f"== {name} ==")
        rig = GROUPS[name](core_mod, image_mod, a.img_dir, a.out)
        bad = bad or rig.s.any_claim_failed
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

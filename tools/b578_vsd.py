#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b578_vsd.py -- B578 in the SHIPPED app on the virtual SD: History jumps onto an undone branch and back.

    python3 tools/b578_vsd.py --vehicle X.gba --out DIR [--states]     (vehicle, PDNA_ROMS and DIR: see tools/b559_vsd.py)

box 1: swap A (cells 1, 2), SELECT+L, swap B (cells 1, 3). History lists the other branch. A opens it, A on its older half is
refused, A on its newest step jumps: the save holds swap A. Power off, open again, jump back the same way: the save holds swap B.
--states keeps fork-made / branch-open / landed in states/branch-jump/ (each .state with its card .img and the vehicle);
from a worktree under tmp/wt/ set PDNA_STATES_DIR=<MAIN>/states."""
from __future__ import annotations

import argparse
import datetime
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import b559_vsd as bv  # noqa: E402

SWAP_A = "A,RIGHT,A,LEFT,A"       # in MOVE mode: lift cell 1, drop on cell 2, put the displaced one down in cell 1
SWAP_B = "A,RIGHT*2,A,LEFT*2,A"   # the same with cell 3
OPEN_HISTORY = "START,RIGHT,DOWN*8,A"
CELLS = 14 * 30


def pc(sav: bytes) -> list[bytes]:
    return [bv.g3_pc_mon(sav, i // 30, i % 30) for i in range(CELLS)]


def swapped(cells: list[bytes], a: int, b: int) -> list[bytes]:
    out = list(cells)
    out[a], out[b] = out[b], out[a]
    return out


def undo(r: bv.Run) -> None:
    r.rig.s.tap("SEL", "L", settle=40)
    r.rig.quiet(idle=90, cap=400000)
    r.rig.s.run(60)


def jumps(r: bv.Run, since: int) -> list[str]:
    return [x for x in r.log()[since:] if x.startswith("journal: jump")]


def two_legs(said: list[str]) -> bool:
    """The item/loan question first (a jump to the cursor, 0 steps), then the two legs; all three answer rc 0."""
    return len(said) == 3 and all("rc 0" in x for x in said) and ["0 step" in x for x in said] == [True, False, False]


def save_and_read(r: bv.Run, stem: str) -> list[bytes]:
    r.keys("B,B")               # out of History, then out of the box
    r.shot(stem + "_ask", "leaving")
    r.keys("A")
    r.check(r.shows("SAVED"), f"{stem}: the save goes through")
    r.keys("A")
    return pc(r.card().read("/Emerald.sav"))


def keep(r: bv.Run, name: str, what: str, recipe: str) -> None:
    import pdna_states as ps
    d = ps.state_dir("branch-jump")
    d.mkdir(parents=True, exist_ok=True)
    veh = d / "vehicle.gba"
    shutil.copyfile(r.veh, veh)
    r.rig.s.vsd_flush()
    shutil.copyfile(r.img, d / f"{name}.img")
    ps.atomic_write(d / f"{name}.state", bytes(r.rig.s.core.save_raw_state()))
    r.rig.s.run(1)
    r.rig.s.screen.to_pil().convert("RGB").save(d / f"{name}.png")
    ps.write_map_row("branch-jump", {"name": name, "what it shows": what, "kind": "own-rom",
                                     "fits": ps.fingerprint("own-rom", veh, bv.ROOT), "recipe": recipe,
                                     "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()})


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--vehicle", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--states", action="store_true")
    a = p.parse_args()
    r = bv.Run(a, "b578")
    r.boot(r.new_card("branch"))
    r.open("Emerald.sav")
    start = pc(r.card().read("/Emerald.sav"))
    want_a, want_b = swapped(start, 0, 1), swapped(start, 0, 2)
    r.check(all(any(m) for m in start[:3]) and want_a != want_b, "the fixture has three different Pokemon in cells 1-3")

    r.keys("SEL," + SWAP_A)
    undo(r)
    r.check(any("undo 'Swap'" in x for x in r.log()), "SELECT+L takes swap A back")
    r.keys(OPEN_HISTORY)
    r.shot("1_undone", "History after the first undo: swap A is the redo line, no fork yet")
    r.keys("B")
    r.keys("SEL," + SWAP_B)          # History left the box in its normal mode
    r.shot("2_swapB", "swap B done: cells 1 and 3 exchanged")
    r.keys(OPEN_HISTORY)
    r.shot("3_fork", "History: swap B, and the fork row for swap A")
    r.check(r.shows("1 other branch"), "History lists swap A as another branch")
    recipe = f"card branch.img from tools/b578_vsd.py, boot, open Emerald.sav, SEL,{SWAP_A}, SEL+L, History, B, SEL,{SWAP_B}, {OPEN_HISTORY}"
    if a.states:
        keep(r, "fork-made", "History main list with the fork row under swap B's two steps", recipe)
    r.keys("DOWN*2")
    r.shot("4_fork_row", "the hand on the fork row: footer A look")
    r.check(r.shows("A look"), "the fork row's footer says A look")
    r.keys("A")
    r.shot("5_branch", "OTHER BRANCH: swap A, newest whole step selected")
    r.check(r.shows("OTHER BRANCH", "A jump here"), "the other branch opens, A jump here")
    if a.states:
        keep(r, "branch-open", "OTHER BRANCH screen of swap A", recipe + ", DOWN*2, A")

    r.keys("DOWN")
    r.shot("6_denied_row", "the older half: A is refused")
    r.check(r.shows("A -"), "the older half's footer says A -")
    n, card = len(r.log()), bytes(r.rig.image.data)
    before = r.rig.s.screen.to_pil().convert("RGB").tobytes()
    r.keys("A")
    r.shot("7_denied_after", "after A on the older half: nothing changed")
    r.check(not jumps(r, n) and bytes(r.rig.image.data) == card
            and r.rig.s.screen.to_pil().convert("RGB").tobytes() == before, "A on the older half moves nothing: no jump, card and screen the same")

    r.keys("UP")
    n = len(r.log())
    r.keys("A")
    said = jumps(r, n)
    r.shot("8_landed", "landed on swap A: the main list")
    r.check(two_legs(said), f"two legs arrive: {said}")
    r.check(r.shows("Moved. Old branch is kept."), "the note says the old branch is kept")
    if a.states:
        keep(r, "landed", "main list after the jump onto swap A, with the note", recipe + ", DOWN*2, A, A")
    got = save_and_read(r, "9_first")
    r.check(got == want_a, "the PC in the save is swap A's (all 420 cells)")

    r.off()
    r.boot(r.img)
    r.open("Emerald.sav")
    r.keys(OPEN_HISTORY)
    r.shot("10_reopened", "opened again: swap B is now the other branch")
    r.check(r.shows("1 other branch"), "after reopening, History lists the other branch")
    r.keys("DOWN*2,A")
    r.shot("11_branch_back", "OTHER BRANCH: swap B")
    r.check(r.shows("OTHER BRANCH", "A jump here"), "swap B's branch opens")
    n = len(r.log())
    r.keys("A")
    said = jumps(r, n)
    r.shot("12_landed_back", "landed on swap B")
    r.check(two_legs(said), f"two legs arrive again: {said}")
    got = save_and_read(r, "13_second")
    r.check(got == want_b, "the PC in the save is swap B's (all 420 cells)")
    print(f"b578_vsd: {r.fails} failed")
    return 1 if r.fails else 0


if __name__ == "__main__":
    sys.exit(main())

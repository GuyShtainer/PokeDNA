#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b575_vsd.py -- B575 in the SHIPPED app on the virtual SD: one undo takes back a whole swap of 4 drops, and a half one can't be saved.

    python3 tools/b575_vsd.py --vehicle X.gba --out DIR        (vehicle, PDNA_ROMS and DIR: see tools/b559_vsd.py)

healthy  box 1, MOVE, four drops in a row, one SELECT+L, leave and save: the PC in the save is the one before the drops
dead     the same, with the card's reads dying inside that undo, then healed: HALF A MOVE, SAVE is refused, the .sav keeps every byte"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import b559_vsd as bv  # noqa: E402

CHAIN = "SEL,A,RIGHT,A,RIGHT,A,RIGHT,A,LEFT*3,A"   # lift slot 1, drop on 2, 3 and 4, the last one goes to slot 1


def row(sav: bytes) -> list[bytes]:
    return [bv.g3_pc_mon(sav, 0, s) for s in range(30)]


def start(r: bv.Run, stem: str) -> bytes:
    r.boot(r.new_card(stem))
    r.open("Emerald.sav")
    r.keys(CHAIN)
    r.shot(stem + "_1_chain", "after four drops")
    return r.card().read("/Emerald.sav")


def undo(r: bv.Run) -> list[str]:
    n = len(r.log())
    r.rig.s.tap("SEL", "L", settle=40)
    r.rig.quiet(idle=90, cap=400000)
    r.rig.s.run(30)
    return [x for x in r.log()[n:] if "journal" in x]


def main() -> int:
    p = argparse.ArgumentParser()
    p.add_argument("--vehicle", required=True)
    p.add_argument("--out", required=True)
    a = p.parse_args()
    r = bv.Run(a, "b575")
    sav0 = start(r, "healthy")
    r.check(all(any(m) for m in row(sav0)[:4]), "the fixture has Pokemon in the first four cells")
    img = r.rig.image
    calls, inner = [0], img.read

    def read(sector, count):
        calls[0] += 1
        return inner(sector, count)
    img.read = read
    said = undo(r)
    total = calls[0]
    r.shot("healthy_2_undo", "one SELECT+L")
    r.check(any("undo 'Swap' " in x for x in said), f"one press undoes the whole swap ({total} card reads): {said}")
    r.keys("B,B")
    r.shot("healthy_3_ask", "leaving")
    r.keys("A")
    r.shot("healthy_4_saved", "saved")
    r.check(r.shows("SAVED"), "the save goes through")
    r.check(row(r.card().read("/Emerald.sav")) == row(sav0), "box 1 in the save is the one before the drops")
    half = False
    for k in range(total - 1, 0, -max(1, total // 8)):
        sav0 = start(r, "dead")
        r.rig.image.fail_reads_after = k
        said = undo(r)
        r.rig.image.fail_reads_after = -1
        half = any("HALF" in x for x in said)
        print(f"  reads die after {k} of {total}: {said}", flush=True)
        if half:
            break
    if r.check(half, "a card that dies inside the undo leaves a half"):
        r.shot("dead_2_notice", "the notice")
        r.check(r.shows("HALF A MOVE"), "HALF A MOVE is on screen")
        r.keys("A,B,B")
        r.shot("dead_3_ask", "leaving")
        r.keys("A")
        r.shot("dead_4_refused", "SAVE is refused")
        r.check(r.shows("PARTIAL IMAGE") and any("commit refused" in x for x in r.log()), "the save is refused")
        r.keys("A")
        r.check(r.card().read("/Emerald.sav") == sav0, "the save file on the card keeps every byte")
    return 1 if r.fails else 0


if __name__ == "__main__":
    sys.exit(main())

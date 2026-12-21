#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b548c1_shots.py -- B548-C1: Oak's Lab Trainers tab on Red, shot headlessly in mGBA.

Two frames: map panel -> Trainers tab on Oak's Lab (map 40), Red.sav with event 35 (BATTLED_RIVAL_IN_OAKS_LAB) as the
corpus holds it (set: the rival reads BEATEN "!", caption "battled"), and again with event 35 cleared (READY).
The lab fight goes on win or lose, so the row means "battled", never "won".  Vehicle: pokedna-delta-artless.gba
(`make delta-artless NOPLANT=1`) fused with Red.gb and the save `hgbsurg --op warp1x 40 2 3` placed.  Retail art, never committed.

    PDNA_B533_OUT=<dir> /usr/local/bin/python3 tools/b548c1_shots.py
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_story_shots as gss  # noqa: E402
import gb1_mlflip_case as mc  # noqa: E402
import b548a_shots as a  # noqa: E402

EVENT = 35                                    # EVENT_BATTLED_RIVAL_IN_OAKS_LAB
BASE = 0x29F3


def patched_sav(dst: Path, clear: bool) -> None:
    raw = bytearray((gss.CORPUS / "Red.sav").read_bytes())
    if clear:
        raw[BASE + EVENT // 8] &= ~(1 << (EVENT % 8)) & 0xFF
    raw[mc.G1_CKSUM_OFF] = mc._g1_checksum(bytes(raw))
    dst.write_bytes(bytes(raw))


def main() -> int:
    gss.OUT.mkdir(parents=True, exist_ok=True)
    a.WARP[:] = ["warp1x", "40", "2", "3"]
    base = gss.OUT / "img"
    base.mkdir(parents=True, exist_ok=True)
    frames = []
    for tag, clear, cap in (("s_red_oaklab", False, "Oak's Lab Trainers tab, event 35 set: rival BEATEN (battled)"),
                            ("s_red_oaklab_clear", True, "Oak's Lab Trainers tab, event 35 cleared: rival READY")):
        src = base / f"{tag}-in.sav"
        patched_sav(src, clear)
        img = a.placed(tag, src)
        r = gss.Rig("red", img, tag)
        r.open_panel(())
        r.key("RIGHT", settle=300)
        r.key("LEFT", n=2, settle=300)                # Other -> People -> Trainers (the lab has no tab to its right)
        r.shot("01_" + tag, cap)
        if not clear:
            r.save_state("red-oak-lab-trainers", "Red Oak's Lab map panel, Trainers tab: the rival row shows '!' STORY and BEATEN = battled (event 35 BATTLED_RIVAL_IN_OAKS_LAB; the lab fight goes on win or lose) (B548-C1)",
                         "Red.sav + warp1x 40 2 3; boot, START, DOWN x16, A, A (view), START (panel), RIGHT, LEFT x2")
        frames += r.frames
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(frames, gss.OUT / "sheet.png", scale=3, cols=2)
    print("sheet:", gss.OUT / "sheet.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())

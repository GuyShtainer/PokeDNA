#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b548a_shots.py -- B548-A: the Cinnabar Gym Trainers list on Red, shot headlessly in mGBA.

One frame: map panel -> Trainers tab on Cinnabar Gym (map 166), Red.sav with the events of Blaine (665), quiz 1 (667) and
quiz 3 (669) cleared (byte 0x2A46 bits 1, 3, 5; checksum recomputed), the rest of 664-672 set (the corpus save has them all
set).  Expected rows (each wears "!", STORY): Blaine READY, quiz0 BEATEN, quiz1 READY, quiz2 BEATEN, quiz3 READY,
quiz4-6 BEATEN.

Vehicle: this tree's pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`), fused with Red.gb and the patched save that
`hgbsurg --op warp1x 166 8 8` (the gym's door block, from the map's own warp list) placed in front of the screen.
The delta vehicle has no SD: the shot is a read, nothing is written.

    PDNA_B533_OUT=<dir> /usr/local/bin/python3 tools/b548a_shots.py

Output: <dir>/ (frames, sheet.png, states/ + MAP row), the patched save in <dir>/img/.  Retail art, never committed."""
from __future__ import annotations

import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_story_shots as gss  # noqa: E402  (reads PDNA_B533_OUT at import)
import gb1_mlflip_case as mc  # noqa: E402

EVENT_BYTE = 0x2A46                  # events 664-671 (base 0x29F3 + 83)
CLEAR_BITS = (1, 3, 5)               # 665 Blaine, 667 quiz 1, 669 quiz 3
WARP = ["warp1x", "166", "8", "8"]
MOVES = ("LEFT",)


def patched_sav(dst: Path) -> None:
    raw = bytearray((gss.CORPUS / "Red.sav").read_bytes())
    for b in CLEAR_BITS:
        raw[EVENT_BYTE] &= ~(1 << b) & 0xFF
    raw[mc.G1_CKSUM_OFF] = mc._g1_checksum(bytes(raw))
    dst.write_bytes(bytes(raw))


def placed(tag: str, sav_in: Path) -> Path:
    import subprocess
    import gb_retail_gate as grg
    img_dir = gss.OUT / "img"
    img_dir.mkdir(parents=True, exist_ok=True)
    sav = img_dir / f"{tag}.sav"
    rc, _so, se = grg.run_surgery(grg.build_tool(img_dir), sav_in, sav, [WARP], rom=gss.CORPUS / gss.ROM["red"])
    if rc:
        raise SystemExit(f"surgery failed: {se.strip()}")
    img = img_dir / f"{tag}.gba"
    r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(gss.VEHICLE), str(gss.CORPUS / gss.ROM["red"]), str(sav),
                        "-o", str(img), "--force"], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("fuse failed: " + r.stderr[-400:])
    return img


def main() -> int:
    gss.OUT.mkdir(parents=True, exist_ok=True)
    base = gss.OUT / "img"
    base.mkdir(parents=True, exist_ok=True)
    src = base / "Red-b548a.sav"
    patched_sav(src)
    img = placed("s_red_cinnabar", src)
    r = gss.Rig("red", img, "s_red_cinnabar")
    r.open_panel(MOVES)
    r.key("RIGHT", settle=300)                      # People -> Trainers
    r.shot("01_top", "Red Cinnabar Gym: Trainers tab, top of the list (cursor row 1)")
    for i in range(1, 8):
        r.key("DOWN", settle=300)
        if i in (3, 5, 7):
            r.shot(f"{i + 1:02d}_down{i}", f"Red Cinnabar Gym: Trainers tab, cursor on row {i + 1}")
    r.key("UP", n=7, settle=300)
    r.shot("10_back", "Red Cinnabar Gym: Trainers tab, cursor back on row 1")
    r.save_state("red-cinnabar-trainers", "Red Cinnabar Gym map panel, Trainers tab: Blaine + 7 quiz rows, each '!' STORY, with events 665/667/669 cleared (B548-A)",
                 f"Red.sav with 0x2A46 bits 1/3/5 cleared + checksum + {' '.join(WARP)}; boot, START, DOWN x16, A, A (view), LEFT, START (panel), RIGHT")
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(r.frames, gss.OUT / "sheet.png", scale=3, cols=2)
    print("sheet:", gss.OUT / "sheet.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())

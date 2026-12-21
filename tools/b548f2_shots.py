#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b548f2_shots.py -- B548f2: the F4 dialog wording/order and the F2 honest count, shot headlessly in mGBA.

Vehicle: this tree's pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`) fused with the corpus ROM and a surgery-placed save.
  Yellow Silph Co. 11F (warp1x 235 4 4), Trainers tab, Giovanni: A -> the STORY TRAINER warning (no badge / gym words),
    A -> the soft-lock CAUTION (before the ask), A -> "Change 47 related flags:" (mixed set + clear).
  Red Cinnabar Gym (warp1x 166 8 8), Trainers tab, Blaine: the warning still names (badge, gym state); the ask counts 10;
    again with the Volcano badge bit (0x2602 bit 6) already clear: the ask counts 9 (the flags that really change).
Retail art, never committed.   PDNA_B533_OUT=<dir> /usr/local/bin/python3 tools/b548f2_shots.py
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_story_shots as gss  # noqa: E402
import gb1_mlflip_case as mc  # noqa: E402
import b548a_shots as a  # noqa: E402


def blaine_sav(dst: Path, clear_badge: bool) -> None:
    raw = bytearray((gss.CORPUS / "Red.sav").read_bytes())
    if clear_badge:
        raw[0x2602] &= ~(1 << 6) & 0xFF
    raw[mc.G1_CKSUM_OFF] = mc._g1_checksum(bytes(raw))
    dst.write_bytes(bytes(raw))


def main() -> int:
    gss.OUT.mkdir(parents=True, exist_ok=True)
    frames = []
    # Silph / Giovanni (Yellow)
    img = gss.placed_image("yellow", ["warp1x", "235", "4", "4"], "s_yellow_silph")
    r = gss.Rig("yellow", img, "s_yellow_silph")
    r.open_panel()
    r.key("RIGHT", settle=300)
    r.shot("01_silph_warn", "F4i: Silph Giovanni STORY warning, no badge / gym parenthesis")
    r.key("A", settle=300)
    r.shot("02_silph_warn", "F4i: Silph Giovanni STORY TRAINER warning (neither badge nor gym)")
    r.key("A", settle=300)
    r.shot("03_silph_caution", "F4iii: the soft-lock CAUTION now comes BEFORE the A all / B only ask")
    r.key("A", settle=300)
    r.shot("04_silph_ask", "F4ii: the mixed list header reads 'Change 47 related flags:'")
    frames += r.frames[1:]
    # Blaine (Red): unmodified, then the badge already clear
    for tag, clear, cap in (("s_red_blaine_all", False, "F2a control: Blaine un-beat, every flag set"),
                            ("s_red_blaine_nobadge", True, "F2a: Blaine un-beat with the badge bit already clear")):
        src = gss.OUT / "img" / f"{tag}-in.sav"
        src.parent.mkdir(parents=True, exist_ok=True)
        blaine_sav(src, clear)
        img = a.placed(tag, src)
        r = gss.Rig("red", img, tag)
        r.open_panel(("LEFT",))
        r.key("RIGHT", settle=300)
        r.key("A", settle=300)
        r.shot("05_" + tag + "_warn", "Blaine STORY warning: " + ("still names (badge, gym state)" if not clear else "badge already clear"))
        r.key("A", settle=300)
        r.key("A", settle=300)           # the CAUTION (first flip of this boot), then the ask
        r.shot("06_" + tag + "_ask", cap)
        frames += r.frames[:]
    import gb_contact_sheet
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else gss.OUT / "sheet.png"
    gb_contact_sheet.render_sheet(frames, out, scale=3, cols=3)
    print("sheet:", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())

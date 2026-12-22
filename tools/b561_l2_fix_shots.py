#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l2_fix_shots.py -- B561-L2 fix round: three FireRed shots on the region map.

  route10   cursor on the Route 10 Pokemon Center cell (grid 18,3): name lines (no raw "FLYDUP")
  route10_R R on that cell: the town section has no map, so R opens the dungeon's map (1.81, Rock Tunnel side)
  outcast   Sevii 6-7 view, cursor on Outcast Island (15,0): the dungeon line reads ALTERING CAVE, not "... FRLG"

    python3 tools/b561_l2_fix_shots.py --img-dir DIR --out DIR     (DIR/FireRed.gba from b561_l2_shots.py --make-images)
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b561_l2_shots as b  # noqa: E402
import gb_shots  # noqa: E402
import gb_contact_sheet  # noqa: E402
import pdna_states as ps  # noqa: E402


def walk(rig: b.Rig, sess, want: tuple[int, int]) -> None:
    for _ in range(80):
        x, y = rig.mem32("s_cgx"), rig.mem32("s_cgy")
        if (x, y) == want:
            break
        key = "RIGHT" if x < want[0] else "LEFT" if x > want[0] else "DOWN" if y < want[1] else "UP"
        sess.tap(key, settle=2); sess.run(20)
    sess.run(60)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args()
    core, image = gb_shots.load_mgba()
    img = a.img_dir / "FireRed.gba"
    frames = []

    rig = b.Rig(core, image, img, a.out / "firered", "frfix_")
    s = rig.s

    def fn_route10(sess) -> None:
        b.boot_map(sess); b.to_widest(sess, b.FR_ZOOM); sess.run(200)
        walk(rig, sess, (18, 3))
    rec = ps.Recipe(save=f"FireRed.sav+FireRed.gba (fused {img.name})", fn=fn_route10,
                    text=f"run 300, A, run 200, START, DOWN x16 (Map), A, A, L x{b.FR_ZOOM}, D-pad until the cursor cell reads (18,3)")
    ps.start_from(s, b.SET_NAME, "firered-route10-center", rec,
                  what="FireRed region map, widest view, cursor on the Route 10 Pokemon Center cell (18,3)")
    frames.append((rig.shot("05_route10", "FireRed region map, cursor (18,3): Route 10 Pokemon Center cell, town line and dungeon line", allow_same=True), "route10"))
    for _ in range(6):                        # R zooms in; the last step leaves the region view for the tile view
        s.tap("R", settle=b.BIG * 2); s.run(400)
        if not rig.has("L switch map"):
            break
    s.run(600)
    frames.append((rig.shot("06_route10_R", "R on that cell: no map of the town section, so the dungeon's map opens (Rock Tunnel entrance, 1.81)", allow_same=True), "route10_R"))

    rig2 = b.Rig(core, image, img, a.out / "firered", "frfix2_")
    s2 = rig2.s

    def fn_outcast(sess) -> None:
        b.boot_map(sess); b.to_widest(sess, b.FR_ZOOM); sess.run(200)
        for _ in range(3):                    # L = PLACES; its last row (index 2) is the folded "switch view"
            sess.tap("L", settle=b.BIG); sess.run(100)
            sess.press_n("DOWN", 2, settle=b.SET); sess.tap("A", settle=b.BIG * 2); sess.run(300)
        walk(rig2, sess, (15, 0))
    rec2 = ps.Recipe(save=f"FireRed.sav+FireRed.gba (fused {img.name})", fn=fn_outcast,
                     text=f"run 300, A, run 200, START, DOWN x16 (Map), A, A, L x{b.FR_ZOOM}, [L (PLACES), DOWN x2, A (next view)] x3 = Sevii 6-7, D-pad until the cursor cell reads (15,0)")
    ps.start_from(s2, b.SET_NAME, "firered-outcast-island", rec2,
                  what="FireRed region map, Sevii 6-7 view, cursor on Outcast Island (15,0): dungeon line ALTERING CAVE")
    frames.append((rig2.shot("07_outcast", "FireRed Sevii 6-7, cursor (15,0) Outcast Island: the middle line must read ALTERING CAVE (no FRLG suffix)", allow_same=True), "outcast"))

    sheet = a.out / "sheet-b561-l2-fix.png"
    gb_contact_sheet.render_sheet([(p, c) for (p, c) in [(f[0], f[1]) for f in frames]], sheet, scale=3, cols=2)
    print("sheet:", sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())

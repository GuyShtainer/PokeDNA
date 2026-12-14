#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b403_portrait_probe.py -- B403 part (c): which rung of the box pane's portrait ladder served a slot, and what
did it draw on the checker backdrop?

For each hovered box slot (and ROM art ON / OFF) it
  * single-steps the core for a settle window after the cursor lands and records which watched functions were
    entered (the rungs of draw_left_portrait -> pdna_origin_art_portrait -> gen3_ladder, from the ELF's nm), and
  * dumps the portrait rectangle (the pane's 66x66 checker at (5,15)) and counts the pixels that are NOT the
    checker backdrop, with their bounding box.

    python3 tools/b403_portrait_probe.py --image Emerald.gba --elf pokedna-delta-artless.elf --out DIR \
        [--slots 0,1,2] [--state NAME]

Use plain python3 (needs PIL and the vendored mgba, see gb_shots.load_mgba). Emulator only; reads no card."""
from __future__ import annotations

import argparse
import json
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402

RECT = (5, 15, 65, 65)   # draw_checker(5, 15, 66, 66) minus its last column/row, which m3_frame(4, 14, 71, 81) overdraws
BACKDROP = ((23, 23, 25), (28, 28, 30))    # RGB15 args of the two checker cells (a at ((i>>3)^(j>>3))&1)
PKMON_SIZE = 112                           # sizeof(PkMon) on the GBA (gen3_mon.h comment)
WATCH = ("mon_front_for_form", "mon_front_egg", "rom_sprite_pic", "rom_sprite_open", "mon_icon_for_form",
         "mon_icon_egg", "pdna_summary_noart_pointer_in", "pdna_origin_art_portrait")
COLS = 6


def nm_table(elf: Path) -> dict[str, int]:
    """name -> address for every symbol in the ELF (arm-none-eabi-nm). Raises on a failed nm."""
    out = subprocess.run(["arm-none-eabi-nm", str(elf)], capture_output=True, text=True, check=True).stdout
    table: dict[str, int] = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3:
            table.setdefault(parts[2], int(parts[0], 16))
    return table


def c8(v5: int) -> int:
    """5-bit channel -> the 8-bit value mGBA's renderer shows."""
    return (v5 << 3) | (v5 >> 2)


def backdrop_rgb() -> tuple[tuple[int, int, int], tuple[int, int, int]]:
    return tuple(tuple(c8(c) for c in col) for col in BACKDROP)  # type: ignore[return-value]


def portrait_stats(img) -> dict:
    """Pixels in RECT that differ from the exact checker pattern: count and bounding box (x0,y0,x1,y1 inclusive)."""
    x0, y0, w, h = RECT
    a_rgb, b_rgb = backdrop_rgb()
    px = img.load()
    n = 0
    bx0 = by0 = 10 ** 6
    bx1 = by1 = -1
    for j in range(h):
        for i in range(w):
            want = a_rgb if (((i >> 3) ^ (j >> 3)) & 1) else b_rgb
            if px[x0 + i, y0 + j][:3] != want:
                n += 1
                bx0, by0, bx1, by1 = min(bx0, i), min(by0, j), max(bx1, i), max(by1, j)
    return {"nonbackdrop": n, "of": w * h, "bbox": [bx0, by0, bx1, by1] if n else None,
            "bbox_wh": [bx1 - bx0 + 1, by1 - by0 + 1] if n else None}


def step_window(s, frames: int, watch: dict[int, str], keys: int = 0) -> list[str]:
    """Single-step the core for `frames` video frames with `keys` held; return the watched names in order of first
    entry. The executing address is pc minus the prefetch (4 in Thumb, 8 in ARM state)."""
    hits: list[str] = []
    core, cpu = s.core, s.core.cpu
    core.set_keys(raw=keys)
    end = core.frame_counter + frames
    while core.frame_counter < end:
        core.step()
        name = watch.get(cpu.pc - (4 if cpu.cpsr.t else 8))
        if name and name not in hits:
            hits.append(name)
    return hits


def read_species(s, g_box: int, slot: int) -> int:
    m = s.core.memory.u8
    a = g_box + PKMON_SIZE * slot
    return (m[a] & 0xFF) | ((m[a + 1] & 0xFF) << 8)


def land_on(s, slot: int, cur: int, g_box: int, watch: dict[int, str], tag: str, out: Path) -> tuple[int, dict]:
    """Walk the cursor from `cur` to `slot` (RIGHT along the row / DOWN), then run a stepped window, shoot, measure."""
    while cur != slot:
        if cur % COLS < slot % COLS:
            key, cur = "RIGHT", cur + 1
        elif cur % COLS > slot % COLS:
            key, cur = "LEFT", cur - 1
        elif cur // COLS < slot // COLS:
            key, cur = "DOWN", cur + COLS
        else:
            key, cur = "UP", cur - COLS
        s.tap(key, settle=12)
    s.run(60)                                  # hover deferral settles: no key for >= 30 frames
    # Force one repaint of this slot that we can watch: step to a neighbour and back. The watched window is only the
    # return leg (3 held frames, then 60 free frames: the portrait is painted once the d-pad is released).
    away, back = ("UP", "DOWN") if cur >= COLS else ("DOWN", "UP")
    s.tap(away, settle=40)
    key = gb_shots.KEY[back]
    hits = step_window(s, 3, watch, keys=key)
    hits += [h for h in step_window(s, 60, watch) if h not in hits]
    s.run(30)
    img = s.screen.to_pil().convert("RGB")
    img.save(out / f"{tag}_slot{slot:02d}.png")
    st = portrait_stats(img)
    st.update(slot=slot, species=read_species(s, g_box, slot), rungs=hits)
    return cur, st


def toggle_rom_art(s) -> None:
    """START > Settings > Game ROM > Turn ROM art ON/OFF (row 1 of the popup), back to the box grid."""
    s.tap("START", settle=40)
    s.tap("RIGHT")
    s.press_n("DOWN", 9)
    s.tap("A", settle=40)                      # Settings
    s.press_n("DOWN", 3, settle=12)            # Backups -> Animations -> Yard -> Game ROM
    s.tap("A", settle=40)                      # GAME ROM popup
    s.tap("DOWN", settle=12)                   # row 1 = Turn ROM art OFF/ON
    s.tap("A", settle=60)                      # toggles; a "ROM ART ... Press A" notice follows
    s.tap("A", settle=60)                      # dismiss it; the popup closes itself
    s.tap("B", settle=60)                      # Settings -> box grid


def make_states(image: Path) -> None:
    """Save the box-pane states (set box-pane): ON/OFF x Magnemite (slot 0) / Tyranitar (slot 26), cursor settled."""
    import pdna_states as ps
    boot = lambda sess: (sess.run(300), sess.tap("A", settle=300), sess.run(200))  # noqa: E731
    toggle = (ps.tap("START", 40), ps.tap("RIGHT", 12), ps.press("DOWN", 9, 12), ps.tap("A", 40),
              ps.press("DOWN", 3, 12), ps.tap("A", 40), ps.tap("DOWN", 12), ps.tap("A", 60), ps.tap("A", 60),
              ps.tap("B", 60))
    walk = (ps.press("DOWN", 4, 12), ps.press("RIGHT", 2, 12))          # slot 0 -> slot 26 (row 4, col 2)
    settle = (ps.run(100),)
    core_mod, image_mod = gb_shots.load_mgba()
    ver = ps.mgba_version()
    for name, what, steps in (
            ("box-on-magnemite", "Emerald box 1 slot 0 (Magnemite) hovered, ROM art ON: left pane portrait", settle),
            ("box-on-tyranitar", "Emerald box 1 slot 26 (Tyranitar) hovered, ROM art ON", (*walk, *settle)),
            ("box-off-magnemite", "Emerald box 1 slot 0 (Magnemite) hovered, ROM art OFF: pane shows the no-art pointer", (*toggle, *settle)),
            ("box-off-tyranitar", "Emerald box 1 slot 26 hovered, ROM art OFF", (*toggle, *walk, *settle))):
        sess = gb_shots.Session(core_mod, image_mod, image, image.parent / "_st", "st_")
        rec = ps.Recipe(save=f"Emerald.sav+Emerald.gba (fused {image.name}, B403 scratch image)", steps=steps, fn=boot,
                        text="run 300, A (boot notice), run 200, then " + ps.Recipe("", steps).describe().split(": ", 1)[1])
        res = ps.get_or_make(sess, "box-pane", name, rec, what=what, kind="own-rom", mgba_ver=ver)
        print("state", name, "fits" if res.loaded else "made", res.path)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--image", type=Path, required=True)
    ap.add_argument("--elf", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--slots", default="0", help="comma list of box slot indexes (6 per row)")
    ap.add_argument("--list", action="store_true", help="print the internal species index of the 30 slots and exit")
    ap.add_argument("--make-states", action="store_true", help="save the box-pane states and MAP rows, then exit")
    ap.add_argument("--off-first", action="store_true", help="run the OFF pass before the ON pass")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    if args.make_states:
        make_states(args.image)
        return 0
    syms = nm_table(args.elf)
    watch = {syms[n]: n for n in WATCH if n in syms}
    missing = [n for n in WATCH if n not in syms]
    g_box = syms["g_box"]
    core_mod, image_mod = gb_shots.load_mgba()
    s = gb_shots.Session(core_mod, image_mod, args.image, args.out, "b403_")
    s.run(300)
    s.tap("A", settle=300)
    s.run(200)
    if args.list:
        print([read_species(s, g_box, k) for k in range(30)])
        return 0
    slots = [int(x) for x in args.slots.split(",")]
    results = {"missing_watch": missing, "pass": {}}
    cur = 0                                    # the cursor survives the Settings round trip
    order = ["OFF", "ON"] if args.off_first else ["ON", "OFF"]
    for label in order:
        if label == "OFF":
            toggle_rom_art(s)
            s.run(100)
        rows = []
        for slot in slots:
            cur, st = land_on(s, slot, cur, g_box, watch, label, args.out)
            rows.append(st)
            print(label, json.dumps(st))
        results["pass"][label] = rows
    (args.out / "probe.json").write_text(json.dumps(results, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())

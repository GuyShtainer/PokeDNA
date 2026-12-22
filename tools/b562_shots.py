#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b562_shots.py -- B562 S3/S4 frames (test T10): the legality screen, pick list and sweep for Game Boy Pokemon.

Vehicle: pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`) fused with corpus saves in IMGDIR:
  Red.gba, Crystal.gba (tools/fuse_gb.py with the ROM and the save), Emerald.gba (tools/fuse_sav.py with Emerald.sav).

    PDNA_STATES_DIR=<dir> python3 tools/b562_shots.py IMGDIR OUTDIR [SHEET.png]

Frames: 01 a Red Pokemon (LEGAL, footer without RNG or "A origin") | 02-03 its START help (the "careful fake" sentence)
| 04 a Red Psyduck (box 5, slot 2) on CANNOT TELL | 05 the pick list A opens | 06 the screen after picking Pokemon Stadium |
07-09 Crystal box, legality screen and sweep (grey count, no RNG sentence) | 10-13 Bank box 3 sweep opened from its Gen-3
Pokemon, with one edited and two clean native cells written into the box buffer in RAM (PLANTED for this shot: the delta
vehicle has no SD card).
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import pdna_states as ps  # noqa: E402
import pdna_states_seed as seed  # noqa: E402

BIG = seed.BIG

# Two "GBC1" cells of the planted Gen-2 CHIKORITA (source/bank_plant.c, invented OT): as planted, and with the PP byte of
# move slot 0 set to 63 (gb_legality_check: QUESTIONABLE).
CLEAN = bytes.fromhex(
    "474243310928e42c022098009800210000003001390003cd00000000000000000000167423000000460000000c008f8b808d9350505050"
    "50508287888a8e918893805050040000000001000000000000")
EDITED = bytes.fromhex(
    "4742433127925ff1022098009800210000003001390003cd0000000000000000000016743f000000460000000c008f8b808d9350505050"
    "50508287888a8e91889380505004000000005b000000000000")


def symbol(name: str) -> int:
    elf = HERE.parent / "pokedna-delta-artless.elf"
    out = subprocess.run(["/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm", str(elf)], capture_output=True, text=True).stdout
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[2] == name:
            return int(p[0], 16)
    raise SystemExit(f"symbol {name} not found in {elf}")


def main() -> int:
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    img_dir, out = Path(sys.argv[1]), Path(sys.argv[2])
    sheet = Path(sys.argv[3]) if len(sys.argv) > 3 else out / "sheet.png"
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    st = {(s, n): (what, image, rec) for s, n, what, image, rec in seed.own_rom_states(img_dir)}
    frames = []

    what, image, rec = st[("gb-box", "red-box-legality")]
    s = gb_shots.Session(core_mod, image_mod, img_dir / image, out, "red_")
    ps.start_from(s, "gb-box", "red-box-legality", rec, what=what, kind="own-rom", mgba_ver=ps.mgba_version())
    frames.append((s.shot("01-red-legal", "Red box slot 0, Game Boy rules", allow_same=True), "Red: LEGAL"))
    s.tap("START", settle=BIG)
    frames.append((s.shot("02-red-help", "START help for a Game Boy Pokemon"), "Red: help page 1"))
    s.tap("RIGHT", settle=BIG)
    frames.append((s.shot("03-red-help2", "help page 2"), "Red: help page 2"))

    p = gb_shots.Session(core_mod, image_mod, img_dir / image, out, "pick_")
    ps.start_from(p, "gb-box", "red-box-legality", rec, what=what, kind="own-rom", mgba_ver=ps.mgba_version())
    p.tap("B", settle=BIG)
    p.press_n("R", 4, settle=300)
    p.tap("RIGHT", settle=60)
    p.tap("A", settle=BIG)
    p.tap("DOWN", settle=60)
    p.tap("A", settle=BIG * 2)
    frames.append((p.shot("04-red-grey", "Red box 5 slot 2 Psyduck: CANNOT TELL, footer offers the origin list", allow_same=True),
                   "Red Psyduck: grey, A origin"))
    p.tap("A", settle=BIG)
    frames.append((p.shot("05-red-pick-list", "A opens the Game Boy pick list"), "Pick list open"))
    p.tap("A", settle=BIG)
    frames.append((p.shot("06-red-picked", "after picking Pokemon Stadium: still grey, You say row and check line"),
                   "Stadium picked: still grey"))

    c = gb_shots.Session(core_mod, image_mod, img_dir / "Crystal.gba", out, "cry_")
    import dgb_shots
    dgb_shots.boot_to_gb_session(c, img_dir / "Crystal.gba", which="crystal")
    c.press_n("R", 7, settle=300)
    frames.append((c.shot("07-crystal-box", "Crystal box 8 (holds a Mew)", allow_same=True), "Crystal box"))
    c.tap("A", settle=BIG)
    c.press_n("DOWN", 2, settle=60)
    c.tap("A", settle=BIG * 2)
    frames.append((c.shot("08-crystal-screen", "Crystal legality screen", allow_same=True), "Crystal screen"))
    c.tap("R", settle=BIG * 2)
    frames.append((c.shot("09-crystal-sweep", "Crystal box sweep: grey count, no RNG sentence"), "Crystal sweep"))

    e = gb_shots.Session(core_mod, image_mod, img_dir / "Emerald.gba", out, "bank_")
    e.run(700)
    e.tap("A", settle=200)            # "Waiting items unreadable." (no SD card)
    e.tap("START", settle=80)
    e.tap("DOWN", settle=60)
    e.tap("A", settle=200)
    e.tap("A", settle=200)            # "Box could not be read." (no SD card in this vehicle)
    for _ in range(2):
        e.tap("R", settle=300)
        e.tap("A", settle=200)
    frames.append((e.shot("10-bank3", "Bank box 3: a Gen-3 Pokemon in slot 1", allow_same=True), "Bank box 3"))
    buf = symbol("g_bankbuf")
    base = buf                        # an array (static g_bankbuf), records start 4 bytes in
    for slot, cell in ((2, CLEAN), (3, EDITED), (4, CLEAN)):
        for i, b in enumerate(cell):
            e.core.memory.u8.raw_write(base + 4 + slot * 80 + i, b)
    e.tap("A", settle=BIG)
    frames.append((e.shot("11-bank-menu", "A on the Gen-3 Pokemon", allow_same=True), "Bank menu"))
    e.press_n("DOWN", 2, settle=60)
    e.tap("A", settle=BIG * 3)
    frames.append((e.shot("12-bank-legal", "Gen-3 legality screen in the Bank", allow_same=True), "Gen-3 screen"))
    e.tap("R", settle=BIG * 3)
    frames.append((e.shot("13-bank-sweep", "Bank sweep: the edited native cell listed by name, clean native cells not"), "Bank sweep"))

    import gb_contact_sheet
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())

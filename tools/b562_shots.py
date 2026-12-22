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

`--owed` shoots only frames 20-25, for the screens the run above never reaches:

    PDNA_STATES_DIR=<dir> python3 tools/b562_shots.py --owed IMGDIR OUTDIR [SHEET.png]

IMGDIR needs Red.gba, Yellow.gba and Emerald.gba
(tools/fuse_gb.py, tools/fuse_sav.py). Frames: 20 Yellow box Pikachu | 21 Red party Pokemon, 21b the party
sweep | 22 A on a box cell with editing refused (the Game Boy summary opens, no cell menu), 22b START there (STAGED: a delta image has no card, so app_can_edit() is made false by
setting g_vinfo.game_loads_other in RAM; a cart without write support returns the same false) | 23 one native Bank
cell's own screen (planted) | 24 Red box 1 sweep with a glitch species in slot 2 and, in a later slot 5, a level byte
that does not fit its EXP (both PLANTED in the RAM save image) | 25 the glitch Pokemon's own screen, opened from that sweep.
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


def bank3_open(core_mod, image_mod, img_dir: Path, out: Path, prefix: str) -> gb_shots.Session:
    """Emerald image -> Bank box 3 (holds one Gen-3 Pokemon in slot 1; the delta vehicle has no SD card)."""
    e = gb_shots.Session(core_mod, image_mod, img_dir / "Emerald.gba", out, prefix)
    e.run(700)
    e.tap("A", settle=200)            # "Waiting items unreadable." (no SD card)
    e.tap("START", settle=80)
    e.tap("DOWN", settle=60)
    e.tap("A", settle=200)
    e.tap("A", settle=200)            # "Box could not be read." (no SD card in this vehicle)
    for _ in range(2):
        e.tap("R", settle=300)
        e.tap("A", settle=200)
    return e


def poke(s: gb_shots.Session, addr: int, data: bytes) -> None:
    for i, b in enumerate(data):
        s.core.memory.u8.raw_write(addr + i, b)


def plant_native_cells(e: gb_shots.Session) -> None:
    """CLEAN, EDITED, CLEAN into slots 3-5 of the loaded Bank box buffer."""
    buf = symbol("g_bankbuf")         # an array (static g_bankbuf), records start 4 bytes in
    for slot, cell in ((2, CLEAN), (3, EDITED), (4, CLEAN)):
        poke(e, buf + 4 + slot * 80, cell)


def open_legality(s: gb_shots.Session) -> None:
    """A on the cursor's Pokemon -> cell menu -> LEGALITY (row 2 in a Red or Yellow box)."""
    s.tap("A", settle=BIG)
    s.tap("DOWN", settle=60)
    s.tap("A", settle=BIG * 2)


def owed(core_mod, image_mod, img_dir: Path, out: Path) -> list:
    """Frames 20-25 (see the module header)."""
    import dgb_shots
    frames = []

    def boot(image: str, which: str, prefix: str) -> gb_shots.Session:
        s = gb_shots.Session(core_mod, image_mod, img_dir / image, out, prefix)
        dgb_shots.boot_to_gb_session(s, img_dir / image, which=which)
        return s

    y = boot("Yellow.gba", "yellow", "yel_")           # lands on the current box, BOX12 (empty)
    y.press_n("R", 3, settle=600)                      # party row, BOX1, BOX2
    y.press_n("RIGHT", 4, settle=60)
    open_legality(y)
    frames.append((y.shot("20-yellow-box-legality", "Yellow box 2 slot 5 Pikachu"), "20 Yellow box Pikachu"))

    pa = boot("Red.gba", "red", "party_")
    pa.tap("L", settle=600)                            # BOX1 -> the party pseudo-box
    pa.press_n("RIGHT", 2, settle=60)
    open_legality(pa)
    frames.append((pa.shot("21-party-legality", "Red party slot 3"), "21 Red party Pokemon"))
    pa.tap("R", settle=BIG * 2)
    frames.append((pa.shot("21b-party-sweep", "Red party sweep, all six judged"), "21b Red party sweep"))

    ro = boot("Red.gba", "red", "ro_")
    poke(ro, symbol("g_vinfo") + 0x15, b"\x01")        # game_loads_other: app_can_edit() reads it
    ro.tap("A", settle=BIG * 2)                        # no cell menu here: A opens the Game Boy summary
    view = ro.shot("22-readonly-view", "A on a box cell with editing refused")
    frames.append((view, "22 read-only: A on a cell"))
    ro.tap("A", settle=BIG * 2)                        # the summary's edit key: must change nothing
    again = ro.shot("22z-readonly-view-a", "the same screen after A", allow_same=True)
    if Path(again).read_bytes() != Path(view).read_bytes():
        raise SystemExit("22: A inside the read-only summary changed the screen")
    Path(again).unlink()
    ro.tap("B", settle=BIG)
    ro.tap("START", settle=BIG)
    frames.append((ro.shot("22b-readonly-start", "START on the box with editing refused"), "22b read-only: START"))

    b = bank3_open(core_mod, image_mod, img_dir, out, "bankcell_")
    plant_native_cells(b)
    b.press_n("RIGHT", 3, settle=60)                   # slot 4: the EDITED native cell
    b.tap("A", settle=BIG)
    frames.append((b.shot("23a-bank-cell-menu", "menu of the planted edited native cell"), "23a native cell menu"))
    b.tap("DOWN", settle=60)
    b.tap("A", settle=BIG * 3)
    frames.append((b.shot("23-bank-cell-legality", "that native cell's own screen"), "23 native cell screen"))

    g = boot("Red.gba", "red", "glitch_")
    box = symbol("g_save") + 0x30C0                    # current box: count, 21 species, 20 x 33-byte records
    rec = lambda slot: box + 22 + 33 * slot
    poke(g, box + 1 + 1, b"\x1f")                     # slot 2: species list byte ...
    poke(g, rec(1), b"\x1f")                          # ... and record byte = 0x1F, no Pokedex entry
    poke(g, rec(4) + 3, b"\x32")                      # slot 5: level byte 50, its EXP says 100
    g.tap("R", settle=600)
    g.tap("L", settle=600)                             # reload BOX1 from the planted bytes
    open_legality(g)                                   # slot 1's screen, then sweep
    g.tap("R", settle=BIG * 2)
    frames.append((g.shot("24-glitch-sweep", "sweep with a glitch species and a later level edit"), "24 sweep with glitch"))
    g.tap("DOWN", settle=60)                           # worst first: the ILLEGAL slot 5 sorts above the glitch
    g.tap("A", settle=BIG * 2)
    frames.append((g.shot("25-glitch-legality", "the glitch Pokemon's own screen"), "25 glitch screen"))
    return frames


def main() -> int:
    args = [a for a in sys.argv[1:] if a != "--owed"]
    if len(args) < 2:
        raise SystemExit(__doc__)
    img_dir, out = Path(args[0]), Path(args[1])
    sheet = Path(args[2]) if len(args) > 2 else out / "sheet.png"
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    if "--owed" in sys.argv:
        render(owed(core_mod, image_mod, img_dir, out), sheet)
        return 0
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

    e = bank3_open(core_mod, image_mod, img_dir, out, "bank_")
    frames.append((e.shot("10-bank3", "Bank box 3: a Gen-3 Pokemon in slot 1", allow_same=True), "Bank box 3"))
    plant_native_cells(e)
    e.tap("A", settle=BIG)
    frames.append((e.shot("11-bank-menu", "A on the Gen-3 Pokemon", allow_same=True), "Bank menu"))
    e.press_n("DOWN", 2, settle=60)
    e.tap("A", settle=BIG * 3)
    frames.append((e.shot("12-bank-legal", "Gen-3 legality screen in the Bank", allow_same=True), "Gen-3 screen"))
    e.tap("R", settle=BIG * 3)
    frames.append((e.shot("13-bank-sweep", "Bank sweep: the edited native cell listed by name, clean native cells not"), "Bank sweep"))

    render(frames, sheet)
    return 0


def render(frames: list, sheet: Path) -> None:
    """Write the 3x contact sheet of (frame path, label) pairs."""
    import gb_contact_sheet
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=3)
    print("sheet:", sheet)


if __name__ == "__main__":
    sys.exit(main())

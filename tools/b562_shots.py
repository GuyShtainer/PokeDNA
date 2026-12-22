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

`--owed` shoots only the screens the run above never reaches:

    PDNA_STATES_DIR=<dir> python3 tools/b562_shots.py --owed IMGDIR OUTDIR [SHEET.png]

IMGDIR needs Red.gba, Yellow.gba and Emerald.gba
(tools/fuse_gb.py, tools/fuse_sav.py). Frames: 20 Yellow box Pikachu | 21 Red party Pokemon, 21b the party
sweep | 22-22c editing refused (STAGED: a delta image has no card, so app_can_edit() is made false by setting
g_vinfo.game_loads_other in RAM; a cart without write support returns the same false): the menu, VIEW, LEGALITY, R sweep;
an empty cell does nothing | 23 one native Bank cell's own screen (planted) | 30-36 a glitch species in slot 2 of a box
filled to 20 (PLANTED in the RAM save image; slot 5 also gets a level byte that does not fit its EXP): grid, menu,
refused drop, LEGALITY, sweep. The RAM save is compared byte for byte around them.

`--ro-gen3` (B563) shoots a Gen-3 box with editing refused, STAGED the same way:

    python3 tools/b562_shots.py --ro-gen3 IMGDIR OUTDIR [SHEET.png]

IMGDIR needs Emerald.gba only (tools/fuse_sav.py with Emerald.sav). Frames: 40 A on box 1 slot 1 | 41 LEGALITY |
42 A on an empty cell (box 7) changes nothing. R then sweeps the box (not in the sheet). The RAM save image and PC
buffer are compared byte for byte around all of it.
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


def save_bytes(s: gb_shots.Session) -> bytes:
    """The whole Gen-1/2 save image in RAM (32 KiB)."""
    a = symbol("g_save")
    return bytes(s.core.memory.u8[a + i] for i in range(0x8000))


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
    before = save_bytes(ro)
    ro.tap("A", settle=BIG * 2)
    frames.append((ro.shot("22-readonly-menu", "A on a box cell with editing refused"), "22 read-only: A on a cell"))
    ro.tap("A", settle=BIG * 2)                        # row 1: VIEW
    frames.append((ro.shot("22a-readonly-view", "VIEW: the Game Boy summary"), "22a read-only: VIEW"))
    ro.tap("B", settle=BIG)
    ro.tap("A", settle=BIG * 2)
    ro.tap("DOWN", settle=60)
    ro.tap("A", settle=BIG * 3)                        # row 2: LEGALITY
    frames.append((ro.shot("22b-readonly-legality", "LEGALITY with editing refused"), "22b read-only: LEGALITY"))
    ro.tap("R", settle=BIG * 3)
    frames.append((ro.shot("22c-readonly-sweep", "R: the box sweep"), "22c read-only: R sweep"))
    ro.tap("B", settle=BIG)
    ro.tap("B", settle=BIG)
    if save_bytes(ro) != before:
        raise SystemExit("22: the RAM save changed on the read-only path")
    ye = boot("Yellow.gba", "yellow", "roe_")          # the current box, BOX12, is empty
    poke(ye, symbol("g_vinfo") + 0x15, b"\x01")
    empty = ye.shot("22y-empty", "an empty cell", allow_same=True)
    ye.tap("A", settle=BIG * 2)
    again = ye.shot("22z-empty-a", "the same after A", allow_same=True)
    if Path(again).read_bytes() != Path(empty).read_bytes():
        raise SystemExit("22: A on an empty read-only cell changed the screen")
    Path(again).unlink()
    Path(empty).unlink()

    b = bank3_open(core_mod, image_mod, img_dir, out, "bankcell_")
    plant_native_cells(b)
    b.press_n("RIGHT", 3, settle=60)                   # slot 4: the EDITED native cell
    b.tap("A", settle=BIG)
    frames.append((b.shot("23a-bank-cell-menu", "menu of the planted edited native cell"), "23a native cell menu"))
    b.tap("DOWN", settle=60)
    b.tap("A", settle=BIG * 3)
    frames.append((b.shot("23-bank-cell-legality", "that native cell's own screen"), "23 native cell screen"))

    g = boot("Red.gba", "red", "glitch_")
    box = symbol("g_save") + 0x30C0                    # current box: count, 21 species, 20 x 33-byte records, OT, nicks
    rec = lambda slot: box + 22 + 33 * slot
    peek = lambda addr, n: bytes(g.core.memory.u8[addr + i] for i in range(n))
    for slot in range(peek(box, 1)[0], 20):            # fill the box to 20/20 with copies of slot 1
        poke(g, box + 1 + slot, peek(box + 1, 1))
        poke(g, rec(slot), peek(rec(0), 33))
        for names in (682, 902):
            poke(g, box + names + 11 * slot, peek(box + names, 11))
    poke(g, box, bytes([20]))
    poke(g, box + 21, b"\xff")
    poke(g, box + 1 + 1, b"\x1f")                     # slot 2: species list byte ...
    poke(g, rec(1), b"\x1f")                          # ... and record byte = 0x1F, no Pokedex entry
    poke(g, rec(4) + 3, b"\x32")                      # slot 5: level byte 50, its EXP says 100
    g.tap("R", settle=600)
    g.tap("L", settle=600)                             # reload BOX1 from the planted bytes
    g.tap("RIGHT", settle=BIG)
    frames.append((g.shot("30-glitch-grid", "cursor on the glitch cell of a 20/20 box"), "30 glitch cell, 20/20"))
    before = save_bytes(g)
    g.tap("A", settle=BIG * 2)
    frames.append((g.shot("31-glitch-menu", "A on the glitch cell"), "31 its menu"))
    g.tap("DOWN", settle=60)                           # CANCEL
    g.tap("A", settle=BIG * 2)
    g.tap("SEL", settle=60)                         # MOVE mode
    g.tap("LEFT", settle=60)
    g.tap("A", settle=BIG)                             # pick up slot 1
    g.tap("RIGHT", settle=BIG)
    g.tap("A", settle=BIG * 2)                         # drop it on the glitch
    frames.append((g.shot("33-glitch-drop", "a drop onto the glitch cell"), "33 drop refused"))
    g.tap("A", settle=BIG)
    g.tap("B", settle=BIG)                             # put it back
    g.tap("B", settle=BIG * 4)                         # leave MOVE mode; the box repaints
    frames.append((g.shot("34-after-drop", "after the refused drop"), "34 after: box unchanged"))
    if save_bytes(g) != before:
        raise SystemExit("glitch: the RAM save changed after the menu and the refused drop")
    print("glitch: RAM save byte-identical after the menu and the refused drop (%d bytes)" % len(before))
    g.tap("A", settle=BIG * 2)                         # the cursor is still on the glitch cell: its menu
    g.tap("A", settle=BIG * 3)                         # row 1: LEGALITY
    frames.append((g.shot("35-glitch-legality", "LEGALITY opened from the glitch cell's menu"), "35 glitch screen"))
    g.tap("R", settle=BIG * 3)
    frames.append((g.shot("36-glitch-sweep", "sweep from the glitch cell"), "36 sweep with the glitch name"))
    if save_bytes(g) != before:
        raise SystemExit("glitch: the RAM save changed after LEGALITY and the sweep")
    return frames


def ro_gen3(core_mod, image_mod, img_dir: Path, out: Path) -> list:
    """Frames 40-42 (see the module header)."""
    s = gb_shots.Session(core_mod, image_mod, img_dir / "Emerald.gba", out, "ro3_")
    s.run(700)
    s.tap("A", settle=200)                             # "Waiting items unreadable." (no SD card): box 1
    poke(s, symbol("g_vinfo") + 0x15, b"\x01")         # game_loads_other: app_can_edit() reads it

    def bytes_now() -> bytes:
        return b"".join(bytes(s.core.memory.u8[a + i] for i in range(n))
                        for a, n in ((symbol("g_save"), 0x20000), (symbol("g_pc"), 0x8B80)))

    before = bytes_now()
    frames = []
    s.tap("A", settle=BIG * 2)
    frames.append((s.shot("40-readonly-menu", "A on a Gen-3 box cell with editing refused"), "40 read-only Gen 3: A on a cell"))
    s.tap("DOWN", settle=60)
    s.tap("A", settle=BIG * 3)                         # row 2: LEGALITY
    frames.append((s.shot("41-readonly-legality", "LEGALITY with editing refused"), "41 read-only Gen 3: LEGALITY"))
    s.tap("R", settle=BIG * 3)
    s.shot("41r-sweep", "R: the box sweep (checked, not in the sheet)")
    s.tap("B", settle=BIG)
    s.tap("B", settle=BIG * 3)                         # back on the box
    s.press_n("R", 6, settle=300)                      # box 7: 0/30
    empty = s.shot("42y-empty", "an empty cell")
    s.tap("A", settle=BIG * 2)
    again = s.shot("42-empty-a", "the same after A", allow_same=True)
    if Path(again).read_bytes() != Path(empty).read_bytes():
        raise SystemExit("42: A on an empty read-only cell changed the screen")
    frames.append((again, "42 read-only Gen 3: A on an empty cell (unchanged)"))
    if bytes_now() != before:
        raise SystemExit("ro-gen3: the RAM save or PC buffer changed on the read-only path")
    print("ro-gen3: RAM save and PC buffer byte-identical; empty-cell frame equal to the frame before A")
    return frames


def main() -> int:
    args = [a for a in sys.argv[1:] if a not in ("--owed", "--ro-gen3")]
    if len(args) < 2:
        raise SystemExit(__doc__)
    img_dir, out = Path(args[0]), Path(args[1])
    sheet = Path(args[2]) if len(args) > 2 else out / "sheet.png"
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    if "--ro-gen3" in sys.argv:
        render(ro_gen3(core_mod, image_mod, img_dir, out), sheet)
        return 0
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

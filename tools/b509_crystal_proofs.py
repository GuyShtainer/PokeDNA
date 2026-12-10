#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b509_crystal_proofs.py -- B509-R2C: retail-Crystal proofs for the People daily lock and one-time re-give rows.

Test tooling only.  A headless retail Crystal driver (tools/gb_roundtrip.GbDriver, RTC pinned), a Gen-2 save reader
for the daily bytes, the diff the proofs quote, and the PokeDNA panel driver (gb_shots.Session on the delta-artless
vehicle fused with Crystal).  The real ROM and save come from the read-only corpus and are only copied.

    /usr/local/bin/python3 tools/b509_crystal_proofs.py CMD ...        (no -I: the mGBA bindings need the user site)

Every emulator frame of the PokeDNA side goes through gb_shots.Session.run (never a bare run_frame).

Commands: dailyq (does the Crystal daily lock survive Continue on the same pinned day?), merchant (talk to the
Goldenrod Underground bargain merchant, lock clear vs set; the person is NOT reached yet, see the lane report).
Measured 2026-12-10 (R2C): the PokeDNA delta vehicle's gb_persist refuses ("in-session only", PDNA_DELTA has no SD), so a
Gen-2 panel flip writes no .sav in the emulator; the panel-side proofs (steps 3 and 4) are not driven here.
"""
from __future__ import annotations

import datetime
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
CORPUS = Path("/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms/gb")
VENDOR = "/Users/guyshtainer/VSCodeProjects/gba-toolkit/projects/rec2mp4/vendor"
MAIN = Path("/Users/guyshtainer/VSCodeProjects/gba-toolkit/projects/PokeDNA")
PROOFS = MAIN / "tmp" / "b509-r2c-proofs"

SAV_DAILY = 0x27AC          # wDailyFlags1 / wDailyFlags2 in the Crystal save (2 bytes), mirror copy follows the checksum span
WRAM_DAILY = 0xDC1E         # wDailyFlags1 (WRAM, located in the ROM by rom_gbmap2: daily_addr)
WRAM_MAPGRP = 0xDCB5        # wMapGroup, wMapNumber, wYCoord, wXCoord follow (read as 4 bytes; save 0x2843.. = the same bytes)
RTC_TUESDAY = datetime.datetime(2026, 1, 6, 10, 0, 0)


def need_gb_roundtrip():
    import gb_roundtrip
    return gb_roundtrip


# ---------------------------------------------------------------- retail Crystal driver --------------------------
class Crystal:
    """Retail Crystal on a given .sav in mGBA, RTC pinned.  Thin layer over GbDriver."""

    def __init__(self, sav: bytes, outdir: Path, tag: str, rtc: datetime.datetime = RTC_TUESDAY) -> None:
        gr = need_gb_roundtrip()
        self.gr = gr
        self.out = Path(outdir)
        self.out.mkdir(parents=True, exist_ok=True)
        sp = self.out / f"{tag}_in.sav"
        sp.write_bytes(sav)
        self.g = gr.GbDriver(CORPUS / "Crystal.gbc", sp, vendor=VENDOR, log=lambda *a, **k: None, rtc=rtc)
        self.tag = tag
        self.n = 0

    def run(self, frames: int) -> None:
        self.g.step(frames)

    def tap(self, key: str, settle: int = 20) -> None:
        self.g.tap(key)
        self.g.step(settle)

    def shot(self, name: str) -> Path:
        self.n += 1
        p = self.out / f"{self.tag}_{self.n:02d}_{name}.png"
        self.g.screenshot(p, 3)
        return p

    def text(self) -> str:
        return " | ".join(r.strip() for r in self.g.screen_rows() if r.strip(".: ").strip())

    def u8(self, addr: int) -> int:
        return self.g.read_mem(addr, 1)[0]

    def daily(self) -> bytes:
        return self.g.read_mem(WRAM_DAILY, 2)

    def sram(self) -> bytes:
        return self.g.save_bytes()[:0x8000]

    def poke(self, addr: int, val: int) -> None:
        self.g._core.memory.u8.raw_write(addr, val)

    def continue_game(self) -> None:
        """Title -> CONTINUE -> the overworld; returns with the player free to walk."""
        g = self.g
        g.step(300)
        for _ in range(40):
            if "CONTINUE" in self.text():
                break
            g.tap("START"); g.step(60)
        g.tap("A"); g.step(150)
        g.tap("A"); g.step(240)
        self.shot("loaded")

    def mem_pos(self) -> tuple:
        return tuple(self.g.read_mem(WRAM_MAPGRP, 4))

    def save_in_game(self) -> str:
        """START -> SAVE (menu row 5 with the Pokedex) -> YES -> overwrite YES; returns the closing text."""
        g = self.g
        g.tap("START"); g.step(30)
        for _ in range(5):
            g.tap("DOWN"); g.step(6)
        g.tap("A"); g.step(60)
        self.shot("save_ask")
        g.tap("A"); g.step(60)          # YES
        self.shot("save_over")
        txt = ""
        for _ in range(8):              # text, then the overwrite YES/NO, then the save itself
            g.tap("A"); g.step(120)
            txt = self.text()
            if "saved the game" in txt:
                break
        self.shot("saved")
        g.tap("B"); g.step(30)
        return txt

    def talk(self, keys: str = "UP", presses: int = 8) -> list:
        """Face `keys` (a bump turns the player), A, then A through the text; returns the text seen after each press."""
        g = self.g
        for k in keys.split(","):
            if ":" in k:                # KEY:n = walk n steps (a held key; a short tap only turns the player)
                key, n = k.split(":")
                g.step(16 * int(n) + 2, key); g.step(20)
            else:
                g.tap(k); g.step(20)
        g.tap("A"); g.step(90)
        seen = [self.text()]
        self.shot("talk")
        for i in range(presses):
            g.tap("A"); g.step(70)
            seen.append(self.text())
            if i in (1, 3):
                self.shot(f"talk{i + 2}")
        return seen


def surgery(sav: Path, out: Path, ops: list) -> None:
    import gb_retail_gate as grg
    binary = grg.build_tool(out.parent)
    rc, so, se = grg.run_surgery(binary, sav, out, ops, rom=CORPUS / "Crystal.gbc")
    if rc:
        raise SystemExit(f"surgery {ops} failed: {se.strip()}")


def cmd_dailyq(args: list) -> int:
    """Step 2: does the daily lock survive Continue on the same pinned day?  Poke the lock, save in game, Continue."""
    out = PROOFS / "dailyq"
    out.mkdir(parents=True, exist_ok=True)
    warped = out / "underground.sav"
    surgery(CORPUS / "Crystal.sav", warped, [["warp2x", "3", "53", "3", "5"]])
    a = Crystal(warped.read_bytes(), out, "a")
    a.continue_game()
    print("A loaded: pos", a.mem_pos(), "daily", a.daily().hex())
    a.poke(WRAM_DAILY, a.daily()[0] | 0x40)
    print("A poked: daily", a.daily().hex())
    print("A save:", a.save_in_game())
    sram = a.sram()
    print("A .sav daily bytes:", sram[SAV_DAILY:SAV_DAILY + 2].hex(), "pos", a.mem_pos())
    sav2 = a.g.save_bytes()
    (out / "after_save.sav").write_bytes(sav2)
    b = Crystal(sav2, out, "b")
    b.continue_game()
    print("B Continue, same pinned day: daily", b.daily().hex(), "pos", b.mem_pos())
    return 0


def cmd_merchant(args: list) -> int:
    """Talk to the Goldenrod Underground bargain merchant: lock clear (fresh) vs lock set (after_save.sav of dailyq)."""
    out = PROOFS / "merchant"
    out.mkdir(parents=True, exist_ok=True)
    for tag, sav in (("clear", (PROOFS / "dailyq" / "underground.sav")), ("locked", PROOFS / "dailyq" / "after_save.sav")):
        c = Crystal(sav.read_bytes(), out, tag)
        c.continue_game()
        print(tag, "daily", c.daily().hex(), "pos", c.mem_pos())
        for line in c.talk("UP", presses=6):
            print("   ", line)
    return 0


def cmd_days(args: list) -> int:
    """One frame per weekday (lock clear, player one step below-left of the merchant's tile): is the merchant there?"""
    out = PROOFS / "days"
    out.mkdir(parents=True, exist_ok=True)
    base = PROOFS / "dailyq" / "underground.sav"
    for d in range(7):                    # 2026-01-04 is a Sunday
        c = Crystal(base.read_bytes(), out, f"d{d}", datetime.datetime(2026, 1, 4 + d, 10, 0, 0))
        c.continue_game()
        c.g.step(16 * 1 + 2, "DOWN"); c.g.step(30)
        c.shot("here")
        print("weekday", d, "(0=Sun) daily", c.daily().hex(), "pos", c.mem_pos())
    return 0


COMMANDS = {"dailyq": cmd_dailyq, "merchant": cmd_merchant, "days": cmd_days}


def main(argv=None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if not argv or argv[0] not in COMMANDS:
        print(__doc__)
        return 2
    return COMMANDS[argv[0]](argv[1:])


if __name__ == "__main__":
    sys.exit(main())

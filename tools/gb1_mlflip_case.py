#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-M2-B: retail-gate case for the Gen-1 map lists' flag flip (Red and Yellow).

The lists screen flips a row's flag with gbfl_set_in (source/gb_flags_rw.h) in the row's own region and one gbs_finish;
the surgery tool's `flagin REGION INDEX 0|1` op runs the SAME gbfl_set_in + gbs_finish. So this case proves, on the
real Red and Yellow saves, what the screen's write does to the cartridge. The flag is the Viridian Forest Potion ball
(map 0x33, object at step (12,29)): toggle id 0x65 = 101 on BOTH games (constants/toggle_constants.asm
TOGGLE_VIRIDIAN_FOREST_ITEM_2; the object sits at (12,29) in each game's objects/ViridianForest.asm). Red's object
index is 5, Yellow's 7 (its map has two more trainers before the balls), so its sprite slot is index + 1.

  CLEAR pass: flagin tog 101 0, place beside the ball with warp1x (block 6,14 = step 12,28), Continue boot.
  SET pass:   flagin tog 101 1, same place, same boot.
Per pass the case checks:
  1. the SRAM diff of the flagin alone: exactly the toggle byte (file 0x2852 + 12, bit 5) and the checksum byte;
  2. after the Continue boot, wToggleableObjectFlags (0xD5A6 Red, 0xD5A5 Yellow) holds the bit as written;
  3. the ball's sprite slot (wSpriteStateData1 0xC100 + 16 * slot): image index 0xFF when the ball is hidden, anything else
     when it is shown (the picture id must be non-zero in both: the slot is the ball's) -- and the two frames differ (the boot's own shot is kept for the sheet).
Mutant: if the op wrote the event region instead of the toggle region, the SRAM diff names the wrong byte and the pass fails.
Entry point: run_mlflip1_case(name, info, rom, sav, work, binary, python, vendor, tally).
"""
from __future__ import annotations

import hashlib
from pathlib import Path

import gb_retail_gate as g

CASE = "mlflip1 (P472-M2-B, Viridian Forest Potion toggle)"
FOREST_MAP = 0x33
BALL_TOGGLE = 101                      # 0x65: TOGGLE_VIRIDIAN_FOREST_ITEM_2 in both games
BALL_BLOCK = (6, 14)                   # the ball stands at step (12,29): the player lands at step (12,28), above it
TOGGLE_FILE_BASE = 0x2852              # GBF_TOGGLE_OBJ_FLAGS, 32 bytes (gb_fields.c)
TOGGLE_WRAM = {"red": 0xD5A6, "yellow": 0xD5A5}   # wToggleableObjectFlags (pokered / pokeyellow symbols)
CHECKSUM_OFF = 0x3523
SPRITE_BASE = 0xC100                   # wSpriteStateData1, 16 bytes a slot; byte 0 = picture id, byte 2 = image index (0xFF = hidden)
BALL_SLOT = {"red": 6, "yellow": 8}    # object index + 1 (the player is slot 0)


def _pass(name: str, label: str, value: int, sav: Path, rom: Path, work: Path, binary: Path, python: str,
          vendor: Path) -> tuple[bool, str, bytes | None]:
    """One pass: write the toggle bit to `value`, check the SRAM diff, place beside the ball, boot, read memory.
    Returns (ok, detail, the boot's frame bytes or None)."""
    raw = sav.read_bytes()
    flag_only = work / f"mlflip1_{label}_flag.sav"
    rc, _, err = g.run_surgery(binary, sav, flag_only, [["flagin", "tog", str(BALL_TOGGLE), str(value)]])
    if rc != 0:
        return False, f"{label}: flagin refused: {err.strip()}", None
    new = flag_only.read_bytes()
    byte_off = TOGGLE_FILE_BASE + BALL_TOGGLE // 8
    bit = 1 << (BALL_TOGGLE % 8)
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    want_diff = [] if ((raw[byte_off] & bit) != 0) == bool(value) else sorted([byte_off, CHECKSUM_OFF])
    if len(raw) != len(new) or diff != want_diff:
        return False, f"{label}: SRAM diff {[hex(i) for i in diff]} want {[hex(i) for i in want_diff]}", None
    placed = work / f"mlflip1_{label}.sav"
    rc, _, err = g.run_surgery(binary, sav, placed,
                               [["flagin", "tog", str(BALL_TOGGLE), str(value)],
                                ["warp1x", str(FOREST_MAP), str(BALL_BLOCK[0]), str(BALL_BLOCK[1])]], rom=rom)
    if rc != 0:
        return False, f"{label}: place refused: {err.strip()}", None
    slot_addr = SPRITE_BASE + 16 * BALL_SLOT[name]
    rc, rep, _, e = g.boot(python, rom, placed, work / f"mlflip1_{label}", vendor, work / f"mlflip1_{label}.json",
                           extra_args=["--expect", "accept", "--no-party",
                                       "--read-mem", f"{TOGGLE_WRAM[name] + BALL_TOGGLE // 8:#06x}:1",
                                       "--read-mem", f"{slot_addr:#06x}:3"])
    mem = rep.get("mem") or {}
    tog = mem.get(f"{TOGGLE_WRAM[name] + BALL_TOGGLE // 8:#06x}")
    pic = mem.get(f"{slot_addr:#06x}")
    tog_bit = None if not isinstance(tog, str) else (int(tog, 16) >> (BALL_TOGGLE % 8)) & 1
    sp = bytes.fromhex(pic) if isinstance(pic, str) and len(pic) == 6 else None
    shots = sorted((work / f"mlflip1_{label}").glob("*.png"))
    frame = shots[-1].read_bytes() if shots else None
    present = sp is not None and sp[2] != 0xFF
    ok = rc == 0 and tog_bit == value and sp is not None and sp[0] != 0 and present == (value == 0)
    return ok, (f"{label}: bit={tog_bit} (want {value}) ball sprite pic/state/image={pic!r} "
                f"({'present' if present else 'absent'}, want {'absent' if value else 'present'})"
                + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e))), frame


def run_mlflip1_case(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """Gen-1 CLEAR and SET passes of the lists' toggle-region flip; Gen 2 skips (its own case runs)."""
    if info["gen"] != 1:
        tally.skip_case(CASE, "Gen 2 has its own mlflip case")
        return
    res = [_pass(name, label, value, sav, rom, work, binary, python, vendor)
           for label, value in (("clear", 0), ("set", 1))]
    frames = [r[2] for r in res]
    differ = all(frames) and hashlib.sha256(frames[0]).digest() != hashlib.sha256(frames[1]).digest()
    ok = all(r[0] for r in res) and differ
    tally.record(CASE, ok, " | ".join(r[1] for r in res) + f" | frames differ={differ}")

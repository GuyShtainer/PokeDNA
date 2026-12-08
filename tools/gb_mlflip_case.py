#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-M1 part B: retail-gate case for the Gen-2 map lists' flag flip.

The lists screen flips a row's flag with gbfl_set (source/gb_flags_rw.h) and one gbs_finish;
the surgery tool's `flagset INDEX VAL` op runs the SAME gbfl_set + gbs_finish. So this case
proves, on the real Gold and Crystal saves, what the screen's write does to the cartridge:

  1. the picked flag is EVENT_ROUTE_29_POTION = bit 1709 on BOTH games (counted from
     constants/event_flags.asm with const_skip/const_next; tests/host_gbmaplist2_test.c pins
     that Route 29 (24,3) holds an item ball on exactly that flag in each ROM);
  2. flagset writes exactly one event-flag bit (byte 213, bit 5) -- every other changed byte
     lies OUTSIDE the 256-byte flag region (checksum / mirror copy), never in it;
  3. the game's own wEventFlags holds the new bit after a real Continue boot, and the control
     (the untouched save) reads the old value.

NOT proven here (owed to the X4 wave-3 walk case): that the ball's object disappears when the
player walks into Route 29. The flag-to-object link is the game's own wObjectMasks logic and is
read by the lists screen's reader (rgm2_itemball), which the host test pins against the ROM.

Entry point: run_mlflip_case(name, info, rom, sav, work, binary, python, vendor, tally), same
signature as run_flags_case. The main loop adds the call line next to run_flags_case.
"""
from __future__ import annotations

from pathlib import Path

import gb_retail_gate as g

ROUTE29_POTION_INDEX = 1709          # constants/event_flags.asm, identical in Gold and Crystal
CASE = "mlflip (P472-M1, EVENT_ROUTE_29_POTION)"


def run_mlflip_case(name, info, rom, sav, work, binary, python, vendor, tally):
    if info["gen"] != 2:
        tally.skip_case(CASE, "Gen 1 map lists are a different lane")
        return
    idx = ROUTE29_POTION_INDEX
    byte_off = g.SAV_FLAGS_FILE_BASE[name] + (idx // 8)
    region = range(g.SAV_FLAGS_FILE_BASE[name], g.SAV_FLAGS_FILE_BASE[name] + 256)
    bit = idx % 8
    raw = sav.read_bytes()
    cur = (raw[byte_off] >> bit) & 1
    want = 0 if cur else 1               # flip the other way: never a vacuous no-op

    edited = work / "mlflip.sav"
    rc, out, err = g.run_surgery(binary, sav, edited, [["flagset", str(idx), str(want)]])
    if rc != 0:
        tally.record(CASE, False, f"surgery refused: {err.strip()}")
        return
    new = edited.read_bytes()
    if len(new) != len(raw):
        tally.record(CASE, False, f"size changed {len(raw)} -> {len(new)}")
        return
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    in_region = [i for i in diff if i in region]
    one_bit = in_region == [byte_off] and (raw[byte_off] ^ new[byte_off]) == (1 << bit)
    if not diff or not one_bit or len(diff) > 8:
        tally.record(CASE, False,
                     f"diff check: {len(diff)} bytes changed, in flag region {in_region} "
                     f"(want exactly [{byte_off:#x}] xor {1 << bit:#x}, <= 8 total incl. checksums)")
        return

    addr = g.EVENT_FLAGS_WRAM[name] + (idx // 8)
    results = {}
    for label, path, expect in (("edited", edited, want), ("control", sav, cur)):
        rc, rep, o, e = g.boot(python, rom, path, work / f"mlflip_{label}", vendor,
                               work / f"mlflip_{label}.json",
                               extra_args=["--expect", "accept", "--read-mem", f"{addr:#06x}:1"])
        mem = rep.get("mem") or {}
        h = mem.get(f"{addr:#06x}")
        v = int(h, 16) if isinstance(h, str) else None
        got = None if v is None else (v >> bit) & 1
        results[label] = (rc == 0 and bool(mem.get("svbk_ok", True)) and got == expect,
                          f"{label}: verdict={rep.get('verdict')} {addr:#06x}={h!r} bit={got} want={expect}"
                          + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))
    ok = all(r[0] for r in results.values())
    tally.record(CASE, ok,
                 f"index={idx} file byte {byte_off:#x} bit {bit} changed bytes={len(diff)} "
                 f"(flag region: only that one) | " + " | ".join(r[1] for r in results.values())
                 + " | walk into Route 29 owed to X4 wave 3")

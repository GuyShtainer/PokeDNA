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

Both directions run: the corpus save flips the way its own bit allows (the CLEAR pass when the
flag is set), and a SET pass runs on a copy whose bit was pre-cleared by `flagset IDX 0`.

NOT proven here (owed to the X4 wave-3 walk case): that the ball's object disappears when the
player walks into Route 29. The flag-to-object link is the game's own wObjectMasks logic and is
read by the lists screen's reader (rgm2_itemball), which the host test pins against the ROM.

Entry point: run_mlflip_case(name, info, rom, sav, work, binary, python, vendor, tally), same
signature as run_flags_case. The main loop adds the call line next to run_flags_case.
"""
from __future__ import annotations

from pathlib import Path
from typing import Any

import gb_retail_gate as g

ROUTE29_POTION_INDEX = 1709          # constants/event_flags.asm, identical in Gold and Crystal
CASE = "mlflip (P472-M1, EVENT_ROUTE_29_POTION)"
FALKNER_INDEX = 1213                 # EVENT_BEAT_FALKNER (B533 story class: the Trainers row's flag; pinned in host_gbmaplist2_test.c)
CASE_F = "mlflip (B533, EVENT_BEAT_FALKNER)"


def _flip_pass(label: str, name: str, rom: Path, src: Path, work: Path, binary: Path, python: str,
               vendor: Path, tally: Any, idx: int, want: int, case_name: str = CASE) -> None:
    """Flip flag `idx` of `src` to `want`, check the diff is that one bit, and boot edited and control.

    Records one tally row named CASE + label. Returns nothing; every failure is a recorded FAIL.
    The control (src) must read the old value and the edited save the new one in WRAM.
    """
    case = f"{case_name} {label}"
    base = g.SAV_FLAGS_FILE_BASE[name]
    byte_off = base + (idx // 8)
    region = range(base, base + 256)
    bit = idx % 8
    raw = src.read_bytes()
    cur = (raw[byte_off] >> bit) & 1
    if cur == want:
        tally.record(case, False, f"vacuous pass: the bit is already {want}")
        return
    edited = work / f"mlflip_{label}.sav"
    rc, _out, err = g.run_surgery(binary, src, edited, [["flagset", str(idx), str(want)]])
    if rc != 0:
        tally.record(case, False, f"surgery refused: {err.strip()}")
        return
    new = edited.read_bytes()
    if len(new) != len(raw):
        tally.record(case, False, f"size changed {len(raw)} -> {len(new)}")
        return
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    in_region = [i for i in diff if i in region]
    one_bit = in_region == [byte_off] and (raw[byte_off] ^ new[byte_off]) == (1 << bit)
    if not diff or not one_bit or len(diff) > 8:
        tally.record(case, False,
                     f"diff check: {len(diff)} bytes changed, in flag region {in_region} "
                     f"(want exactly [{byte_off:#x}] xor {1 << bit:#x}, <= 8 total incl. checksums)")
        return

    addr = g.EVENT_FLAGS_WRAM[name] + (idx // 8)
    results = {}
    for tag, path, expect in (("edited", edited, want), ("control", src, cur)):
        rc, rep, _o, e = g.boot(python, rom, path, work / f"mlflip_{label}_{tag}", vendor,
                                work / f"mlflip_{label}_{tag}.json",
                                extra_args=["--expect", "accept", "--read-mem", f"{addr:#06x}:1"])
        mem = rep.get("mem") or {}
        h = mem.get(f"{addr:#06x}")
        v = int(h, 16) if isinstance(h, str) else None
        got = None if v is None else (v >> bit) & 1
        results[tag] = (rc == 0 and bool(mem.get("svbk_ok", True)) and got == expect,
                        f"{tag}: verdict={rep.get('verdict')} {addr:#06x}={h!r} bit={got} want={expect}"
                        + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))
    ok = all(r[0] for r in results.values())
    tally.record(case, ok,
                 f"index={idx} file byte {byte_off:#x} bit {bit} changed bytes={len(diff)} "
                 f"(flag region: only that one) | " + " | ".join(r[1] for r in results.values())
                 + " | walk into Route 29 owed to X4 wave 3")


def run_mlflip_case(name: str, info: dict, rom: Path, sav: Path, work: Path, binary: Path, python: str,
                    vendor: Path, tally: Any) -> None:
    """Run the Gen-2 map-lists flag-flip case on one game: a pass on the corpus save, then a SET pass.

    Gen 1 is skipped (a different lane). The first pass flips the corpus bit the other way (never a
    no-op); the SET pass pre-clears the bit on a copy (`flagset IDX 0`), then flips it to 1 and boots
    both. Results go to `tally` (one record per pass); nothing is returned.
    """
    if info["gen"] != 2:
        tally.skip_case(CASE, "Gen 1 map lists are a different lane")
        return
    for idx, case_name, tag in ((ROUTE29_POTION_INDEX, CASE, ""), (FALKNER_INDEX, CASE_F, "f_")):
        bit = idx % 8
        raw = sav.read_bytes()
        cur = (raw[g.SAV_FLAGS_FILE_BASE[name] + idx // 8] >> bit) & 1
        _flip_pass(tag + "corpus", name, rom, sav, work, binary, python, vendor, tally, idx, 0 if cur else 1, case_name)
        pre = work / f"mlflip_{tag}pre.sav"
        rc, _out, err = g.run_surgery(binary, sav, pre, [["flagset", str(idx), "0"]])
        if rc != 0:
            tally.record(f"{case_name} set", False, f"could not pre-clear the bit: {err.strip()}")
            continue
        _flip_pass(tag + "set", name, rom, pre, work, binary, python, vendor, tally, idx, 1, case_name)

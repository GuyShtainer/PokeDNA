#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_b515_frames_test.py -- B515-T (S6a): pin the stack frames of the map-list walkers.

Reads the gate's artless build (build-artless/*.su, -fstack-usage) and checks each pinned function's frame against its cap, and each
pinned pair's summed frames against a strict ceiling.  A missing .su file or symbol is a FAIL, never a SKIP: the gate builds artless
before the host suite, so a missing frame means the pin silently stopped pinning (and a `SKIP (` line would skip the whole test).
Override for a mutant run: PDNA_FRAMES_BUILDDIR.

Measured (lane b515-t): rom_script_trainer_refs was 240 B on main 9ba508ce (trainer_entry inlined, seen[] 68 B on top of alts[] 64 B).
To pin another function (lane G1: gbml1_map_extras <= 160) add one row to FRAMES; for a pair add one to SUMS.
"""
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# function name -> (source file stem, max frame bytes)
FRAMES = {
    "rom_script_trainer_refs": ("rom_script", 160),
    "gbml1_row_kind":          ("gb_maplist1", 160),  # B514-G2: re-reads header + object text + the walk; no GbMap1Objects
    "gbml1_map_extras":        ("gb_maplist1", 160),  # B514-G1 F10: was ~504 B with GbMap1Objects + the toggle array as locals
    "rgm1x_gift":              ("rom_gbmap", 224),    # B514-G1: the one-time-gift script walker (strict rules, Revision 2)
    "gw_tramp":                ("rom_gbmap", 80),     # B519-B: the bank-switch hop follower (21 B window), noinline; measured 72 (the brief said 64)
    "rgm1x_give_locate":       ("rom_gbmap", 120),    # B514-G1: GiveItem / GivePokemon / Predef locators + the toggles mask; B548-B: 112 -> 120 (gv_toggles now also reports the hide predef id + togi)
    "gv_toggles":              ("rom_gbmap", 64),     # B514-G1: the predef-table walk behind the toggles mask
    "ml_twins":                ("pdna_maplist", 416), # B520-A: the 64-hash twin pass, measured 384 B, kept noinline (+32)
    "pnl_slfill":              ("pdna_maplist", 88),  # B520-A: the cursor row's name refill, measured 56 B (+32)
    "pnl_slide":               ("pdna_maplist", 56),  # B520-FIX: the Gen-3 one-row slide step, measured 48 B (+8) (the as-built review measured 56 before the Mode-3 arm went)
    "gml_place":               ("pdna_gbmaplist", 48),   # B520-FIX: the bounded place copy (local t[24] + memcpy), measured 40 B (+8)
    "g1l_place":               ("pdna_gbmaplist1", 48),  # B520-FIX: as gml_place, measured 40 B (+8)
    "rgm1x_script_trainer":    ("rom_gbmap", 184),    # B548-A: rules a-f (StW 18 B + jp[3] + p[6] + the 64 B window); measured 184 (152 before; the brief guessed 168)
    "rgm1x_related":          ("rom_gbmap", 112),    # B548-C: the related-flags walker (RelW + h[4] + the rel_step/rel_put helpers inlined); measured 104; B548-F1 (toggle shape + loc) measured 112
    "rgm1x_mapscript_trainer": ("rom_gbmap", 360),    # B548-B: rules G/S/T (MsCtx + the linked-chain hop list + one GbMsLoc); measured 376; B548-D: 360 (the new MsCtx pointer, measured 360 with ms_entry now a frame of its own)
    "rgm1x_ms_related":        ("rom_gbmap", 104),    # B548-D: the map-script trainer's toggle offer (GbMs1 + MsCtx + MsCol + MsEnt + p[4]); measured 104; calls mapscript_trainer (360) first, then ms_entry (72) -> ms_walk (232)
    "ms_entry":                ("rom_gbmap", 72),     # B548-D: one state entry + its one call level (MsCall[4]); a frame of its own since collect mode calls it too, measured 72
    "ms_walk":                 ("rom_gbmap", 232),    # B548-B: the 128 B-window entry walker (.constprop clone), measured 232; B548-D unchanged (collect helpers inline)
    "trainer_entry":           ("rom_script", 160),   # the noinline callee: its frame must be a real one, not 0 (inlined) and bounded
}
# (a, b, strict ceiling): frame(a) + frame(b) must be < ceiling
SUMS = [("rom_script_trainer_refs", "trainer_entry", 240)]

SU_RE = re.compile(r"^(?P<path>.+?):\d+:\d+:(?P<name>[^\t]+)\t(?P<bytes>\d+)\t(?P<kind>\w+)\s*$")


def read_frames(builddir: Path, stem: str):
    """Return {function: bytes} for builddir/<stem>.su, or None when the file is missing."""
    su = builddir / f"{stem}.su"
    if not su.is_file():
        return None
    out = {}
    for line in su.read_text().splitlines():
        m = SU_RE.match(line)
        if m:
            name = re.sub(r"\.(constprop|isra|part|cold)(\.\d+)?$", "", m.group("name"))
            out[name] = int(m.group("bytes"))
    return out


def judge(builddir: Path):
    """Return a list of failure strings (empty = green) and the measured frames."""
    fails, got, cache = [], {}, {}
    for fn, (stem, cap) in FRAMES.items():
        if stem not in cache:
            cache[stem] = read_frames(builddir, stem)
        fr = cache[stem]
        if fr is None:
            fails.append(f"{builddir}/{stem}.su is missing (build artless first)")
        elif fn not in fr:
            fails.append(f"{fn} is not in {stem}.su (inlined away or renamed)")
        else:
            got[fn] = fr[fn]
            if fr[fn] > cap:
                fails.append(f"{fn} frame {fr[fn]} B > cap {cap} B")
    for a, b, ceil in SUMS:
        if a in got and b in got and got[a] + got[b] >= ceil:
            fails.append(f"{a} + {b} = {got[a] + got[b]} B, want < {ceil} B")
    return fails, got


def main():
    builddir = Path(os.environ.get("PDNA_FRAMES_BUILDDIR", ROOT / "build-artless"))
    fails, got = judge(builddir)
    if fails:
        print("host_b515_frames_test: FAIL -- " + "; ".join(fails))
        return 1
    print("host_b515_frames_test: OK -- " + ", ".join(f"{k} {v} B" for k, v in sorted(got.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())

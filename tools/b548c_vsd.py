#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b548c_vsd.py -- B548-C vsd lane: the Gen-1 lists-screen flip + RELATED FLAGS write, driven on the virtual SD.

Vehicle: PokeDNA-artless built with tools/b548c_vsd_vehicle.patch applied (non-delta; vsd attached instead of flashcartio_activate).
    python3 tools/b548c_vsd.py VEHICLE.gba OUTDIR [step]
Test-only; never shipped."""
from __future__ import annotations
import atexit
import shutil
import sys, tempfile
from pathlib import Path
HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import gb_shots as gs, perf_parity as pp, perf_vsd as pv, pdna_paths   # noqa: E402
import gb_retail_gate as grg   # noqa: E402

def main():
    veh = Path(sys.argv[1]); out = Path(sys.argv[2]); out.mkdir(parents=True, exist_ok=True)
    roms = pdna_paths.roms_dir() / "gb"
    work = Path(tempfile.mkdtemp(prefix="b548cv_"))
    atexit.register(shutil.rmtree, work, ignore_errors=True)   # ~130 MB of card images per run
    staged = out / "Red-staged.sav"
    rc, _o, se = grg.run_surgery(grg.build_tool(work), roms / "Red.sav", staged, [["warp1x", "166", "8", "8"]], rom=roms / "Red.gb")
    if rc: sys.exit("surgery " + se)
    files = {"/Red.gb": (roms / "Red.gb").read_bytes(), "/Red.sav": staged.read_bytes(),
             "/PokeDNA/config.cfg": b"romgb1=/Red.gb\nanim=0\nicdecl=1\n"}
    img = out / "card.img"
    core, imod, lines = pp.load_mgba_capturing(str(pdna_paths.rec2mp4_vendor()))
    pv.build_img(gs._vsd_img_bin(), img, files)
    syms = pv.nm_syms(veh.with_suffix(".elf"), ("g_pc",))
    rig = pv.Rig(core, imod, lines, veh, img, syms, "b548cv_")
    rig.quiet(idle=300)
    rig.s.out_dir = out
    rig.s.shot("00_boot", "boot: the save picker lists /Red.sav on the virtual card", allow_same=True)
    for i, k in enumerate(sys.argv[3].split(",") if len(sys.argv) > 3 else []):
        n = 1
        if "*" in k: k, n = k.split("*"); n = int(n)
        for _ in range(n):
            rig.key(k, 60); rig.quiet(idle=120, cap=400000)
        rig.s.run(300)
        rig.s.shot(f"{i+1:02d}_{k}", f"after {k}x{n}", allow_same=True)
    rig.s.vsd_flush()
    print("\n".join(l for l in lines[-60:] if not l.startswith("SWI"))[-1500:])
main()

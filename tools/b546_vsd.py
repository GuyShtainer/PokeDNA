#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b546_vsd.py -- B546 step 0: the SD-read cost of opening the Gen-1 map view (marker build) with Red.gb on the virtual SD.

Vehicle: PokeDNA-artless built with tools/b548c_vsd_vehicle.patch applied in a scratch state (never committed).
    python3 tools/b546_vsd.py VEHICLE.gba OUTDIR MAP BX BY [keys ...]
Prints `COST map=<n> r=<disk_read calls> s=<sectors> (perf_sd; v* = the image wrapper)` for the A that opens the map view,
after the picker and the info page.  Keys after the coordinates are tapped after that and shot (explore).  Test-only."""
from __future__ import annotations
import atexit
import shutil
import sys, tempfile
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots as gs, perf_parity as pp, perf_vsd as pv, pdna_paths   # noqa: E402
import gb_retail_gate as grg   # noqa: E402


def main() -> int:
    veh, out = Path(sys.argv[1]), Path(sys.argv[2])
    mp, bx, by = sys.argv[3:6]
    out.mkdir(parents=True, exist_ok=True)
    roms = pdna_paths.roms_dir() / "gb"
    work = Path(tempfile.mkdtemp(prefix="b546v_"))
    atexit.register(shutil.rmtree, work, ignore_errors=True)   # ~130 MB of card images per run
    staged = work / "Red.sav"
    rc, _o, se = grg.run_surgery(grg.build_tool(work), roms / "Red.sav", staged, [["warp1x", mp, bx, by]], rom=roms / "Red.gb")
    if rc:
        sys.exit("surgery " + se)
    files = {"/Red.gb": (roms / "Red.gb").read_bytes(), "/Red.sav": staged.read_bytes(),
             "/PokeDNA/config.cfg": b"romgb1=/Red.gb\nanim=0\nicdecl=1\n"}
    img = work / "card.img"
    core, imod, lines = pp.load_mgba_capturing(str(pdna_paths.rec2mp4_vendor()))
    pv.build_img(gs._vsd_img_bin(), img, files)
    syms = pv.nm_syms(veh.with_suffix(".elf"), ("perf_sd",))
    for k in ("emu_fr", "emu_fb", "emu_fs"):
        syms[k] = syms["perf_sd"]          # this vehicle has no ROM-reader counters: those columns are meaningless
    rig = pv.Rig(core, imod, lines, veh, img, syms, "b546v_")
    rig.s.out_dir = out
    rig.quiet(idle=300)
    rig.s.shot("00_boot", "boot", allow_same=True)
    rig.key("B", 60); rig.quiet(idle=200, cap=400000)           # the picker opens in /PokeDNA: up to the root
    rig.s.shot("00b_root", "picker at the card root", allow_same=True)
    rig.key("DOWN", 40); rig.key("A", 60); rig.quiet(idle=300, cap=400000)   # Red.sav
    rig.s.shot("01_menu", "after the picker A", allow_same=True)
    rig.key("START", 60); rig.quiet(idle=120, cap=400000)
    for _ in range(16):
        rig.key("DOWN", 30)
    rig.key("A", 60); rig.quiet(idle=200, cap=400000)           # Map -> info
    rig.s.shot("02_ask", "the which-game ask (SD ROM, B542b)", allow_same=True)
    rig.key("A", 60); rig.quiet(idle=300, cap=400000)           # RED -> the info page
    rig.s.shot("02b_info", "info page", allow_same=True)
    d = rig.act(lambda: rig.key("A", 60))                       # the view: the marker build
    rig.s.run(300)
    rig.s.shot("03_view", "the map view", allow_same=True)
    print(f"COST map={mp} r={d['r']} s={d['s']} m={d['m']} vr={d['vr']} vs={d['vs']}")
    import os
    jk = os.environ.get("B546_JUMP")                            # a warm map change: this key under act() once the view is up
    if jk:
        d2 = rig.act(lambda: rig.key(jk, 60))
        rig.s.run(300)
        rig.s.shot("03b_jump", f"after {jk}", allow_same=True)
        print(f"JUMP key={jk} map={mp} r={d2['r']} s={d2['s']} m={d2['m']}")
    for i, k in enumerate(sys.argv[6:]):
        rig.key(k, 60); rig.quiet(idle=120, cap=400000)
        rig.s.shot(f"{i+4:02d}_{k}", f"after {k}", allow_same=True)
    return 0


sys.exit(main())

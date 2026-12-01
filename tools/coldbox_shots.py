#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""coldbox_shots.py -- B449 pin: a COLD box entry shows the same icons as a full reload (private VSD vehicle).

Usage: coldbox_shots.py OUTDIR GAME (env COLDBOX_WRONG_KEY=1 reproduces the old wrong-slot key)   (GAME = Emerald|Ruby|Sapphire|FireRed|LeafGreen; needs PDNA_ROMS, PDNA_MGBA_VENDOR and the
vehicle `make delta-artless` in the tree root or P452A_VEH). Boots on the ROM-rung card (icdecl=1: no extraction offer), pose
animation ON. The cold box is a window of frames; the full reload is the SAME box after R then L (a mid-visit reload is always
the full upload path); both windows are grouped by pixel hash of the whole screen below the title strip and the SETS must be equal
(the animation phase at an instant legitimately differs). Exit 1 if the pin fails."""
import hashlib, os, shutil, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_shots as gs, perf_parity as pp, perf_vsd as pv   # noqa: E402
BIG = gs.BIG_SETTLE
out = Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
work = Path(tempfile.gettempdir()) / f"coldbox_shots_work_{os.getpid()}"; work.mkdir(exist_ok=True)
GAME = sys.argv[2]; roms = Path(os.environ["PDNA_ROMS"]); rom = (roms / f"{GAME}.gba").read_bytes(); sav = roms / f"{GAME}.sav"
core_mod, image_mod, lines = pp.load_mgba_capturing(str(ROOT.parent / "rec2mp4" / "vendor") if not os.environ.get("PDNA_MGBA_VENDOR") else os.environ["PDNA_MGBA_VENDOR"])
vbin = gs._vsd_img_bin()
VEH = os.environ.get("P452A_VEH", str(ROOT / "pokedna-delta-artless"))   # path prefix of the vehicle .gba/.elf
syms = pv.nm_syms(Path(VEH + ".elf"), ("perf_sd", "emu_fr", "emu_fb", "emu_fs"))
fused = work / "fused.gba"
import subprocess
subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_sav.py"), VEH + ".gba", str(sav), "-o", str(fused)], check=True, capture_output=True)
tmpl = work / "tmpl.img"
ROMKEY = {"Ruby": "romrs", "Sapphire": "romrs", "Emerald": "romem", "FireRed": "romfr", "LeafGreen": "romfr"}[GAME]
if os.environ.get("COLDBOX_WRONG_KEY"):
    ROMKEY = "romem"   # the old chain's bug: every game in the Emerald slot (proof run only)
pv.build_img(vbin, tmpl, {f"/{GAME}.gba": rom, "/PokeDNA/config.cfg": f"{ROMKEY}=/{GAME}.gba\nanim=1\nicdecl=1\n".encode()})
warm = pv.run_config("warm", core_mod, image_mod, lines, fused, tmpl, syms, vbin, work, nav=False)["_img"]   # first launch warms the card

fails = []
trace = []
def session(tag):
    img = work / f"{tag}.img"; shutil.copyfile(warm, img)
    rig = pv.Rig(core_mod, image_mod, lines, fused, img, syms, tag + "_"); rig.quiet(idle=300)
    return rig
def window(rig, name, n=int(os.environ.get("COLDBOX_N", "24")), step=5):
    d = {}; order = []
    for i in range(n):
        im = rig.s.screen.to_pil().convert("RGB"); h = hashlib.sha1(im.crop((0, 30, 240, 160)).tobytes()).hexdigest()[:10]
        if h not in d: d[h] = im; order.append(h)
        rig.s.run(step)
    for i, h in enumerate(order[:2]): d[h].save(out / f"{GAME}_{name}_f{i}.png")
    trace.append(f"{GAME} {name}: {len(order)} distinct frames of {n}: {order}")
    return d
rig = session("cold"); cold = window(rig, "cold")
fails = []
def check(name, other):
    ok = set(cold) == set(other) and len(cold) >= 2
    print(("PASS " if ok else "FAIL ") + f"{name} {GAME}: cold {len(cold)} frames, other {len(other)} frames, sets {'equal' if set(cold)==set(other) else 'DIFFER'}")
    if not ok: fails.append(name)
rig.key("R", BIG); rig.quiet(); trace.append("tap R (box 2, full load)")
rig.key("L", BIG); rig.quiet(); trace.append("tap L (box 1 again, full reload)")
check("C2a flip-reload", window(rig, "reload"))
rig.key("START", BIG); [rig.key("DOWN") for _ in range(6)]; rig.key("A", BIG); rig.quiet(); trace.append("START, DOWN x6, A (dex)")
rig.s.screen.to_pil().convert("RGB").save(out / f"{GAME}_dex.png")
rig.key("B", BIG); rig.key("B", BIG); rig.quiet(); trace.append("B, B (back to the box)")
check("C2 dex-return", window(rig, "return_from_dex"))
print("\n".join(trace))
(out / f"{GAME}_trace.txt").write_text("\n".join(trace) + "\n")
sys.exit(1 if fails else 0)

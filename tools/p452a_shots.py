#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""p452a_shots.py -- P452-A shot chains on the private VSD vehicle (patch + make delta-artless).

Boots the vehicle on the ROM-rung card with the pose animation ON and proves the box hub keeps its state
WITHOUT showing stale pixels:
  C1 cold box -> trainer card -> box   : the returned box shows the same frames as the cold entry
  C2 ... -> dex -> box                 : same again
  P1 VRAM poked while away (trainer)   : the returned box still equals the cold box (the hash guard re-uploads)
  P2 flip R after a return             : box 2's wallpaper + icons equal a cold session's flip R (wallpaper cache key)
  P3 held RIGHT sweep then release     : mid-hold the portrait box is empty; after release it paints; equals a tap path
Frames are grouped by pixel hash over a window that spans the pose animation; "equal" means the SET of frames
matches (the animation phase at a given instant legitimately differs between a cold entry and a return).
Exit 1 if any pin fails.  Usage: p452a_shots.py OUTDIR  (needs PDNA_ROMS, the vehicle in the tree root). C2 needs a vehicle built WITHOUT the Chikorita
plant (`make delta-artless NOPLANT=1`, see the Makefile): the plant fills box 0 slots 26-29 with extra icons. Point
P452A_VEH at that vehicle (path prefix, no .gba)."""
import hashlib, os, shutil, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_shots as gs, perf_parity as pp, perf_vsd as pv   # noqa: E402
BIG = gs.BIG_SETTLE
out = Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
work = Path(tempfile.gettempdir()) / "p452a_shots_work"; work.mkdir(exist_ok=True)
roms = Path(os.environ["PDNA_ROMS"]); rom = (roms / "Emerald.gba").read_bytes(); sav = roms / "Emerald.sav"
core_mod, image_mod, lines = pp.load_mgba_capturing(str(ROOT.parent / "rec2mp4" / "vendor") if not os.environ.get("PDNA_MGBA_VENDOR") else os.environ["PDNA_MGBA_VENDOR"])
vbin = gs._vsd_img_bin()
VEH = os.environ.get("P452A_VEH", str(ROOT / "pokedna-delta-artless"))   # path prefix of the vehicle .gba/.elf
syms = pv.nm_syms(Path(VEH + ".elf"), ("perf_sd", "emu_fr", "emu_fb", "emu_fs"))
fused = work / "fused.gba"
import subprocess
subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_sav.py"), VEH + ".gba", str(sav), "-o", str(fused)], check=True, capture_output=True)
tmpl = work / "tmpl.img"
# icdecl=1 below: the P452-D1 save-open offer would otherwise block the boot
pv.build_img(vbin, tmpl, {"/Emerald.gba": rom, "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nanim=1\nicdecl=1\n"})
warm = pv.run_config("warm", core_mod, image_mod, lines, fused, tmpl, syms, vbin, work, nav=False)["_img"]   # first launch warms the card

fails = []
trace = []
HASHES = {}
import json
def session(tag):
    img = work / f"{tag}.img"; shutil.copyfile(warm, img)
    rig = pv.Rig(core_mod, image_mod, lines, fused, img, syms, tag + "_"); rig.quiet(idle=300)
    return rig
def frame(rig):
    return rig.s.screen.to_pil().convert("RGB")
def window(rig, name, n=24, step=5):
    """n frames, `step` apart; saves the first and the distinct set; returns {hash: image}."""
    d = {}; order = []
    for i in range(n):
        im = frame(rig); h = hashlib.sha1(im.crop((0, 30, 240, 160)).tobytes()).hexdigest()[:10]   # below the title strip (its hand/arrow bobs on its own clock)
        if h not in d: d[h] = im; order.append(h)
        rig.s.run(step)
    for i, h in enumerate(order[:3]): d[h].save(out / f"{name}_f{i}.png")
    HASHES[name] = sorted(order)
    trace.append(f"{name}: {len(order)} distinct frames of {n}: {order}")
    return d
def tap(rig, trace_name, *k, settle=BIG):
    rig.key(k[0], settle) if len(k) == 1 else None
    rig.quiet(); trace.append(f"tap {k[0]} ({trace_name})")
def to_trainer(rig):
    rig.key("START", BIG); [rig.key("DOWN") for _ in range(3)]; rig.key("A", BIG); rig.quiet()
def to_dex(rig):
    rig.key("START", BIG); [rig.key("DOWN") for _ in range(6)]; rig.key("A", BIG); rig.quiet()
def check(name, a, b, need_alt=True):
    ok = set(a) == set(b) and (len(a) >= 2 or not need_alt)
    print(("PASS " if ok else "FAIL ") + f"{name}: cold {len(a)} frames, other {len(b)} frames, sets {'equal' if set(a)==set(b) else 'DIFFER'}")
    if not ok: fails.append(name)

# cold reference (box 0), then chains in ONE session so each return follows a real visit
rig = session("c1"); cold = window(rig, "cold_box0")
to_trainer(rig); rig.s.screen.to_pil().convert("RGB").save(out / "trainer.png")
rig.key("B", BIG); rig.quiet(); ret1 = window(rig, "return_from_trainer"); check("C1 box -> trainer -> box", cold, ret1)
to_dex(rig); rig.s.screen.to_pil().convert("RGB").save(out / "dex.png")
rig.key("B", BIG); rig.key("B", BIG); rig.quiet(); ret2 = window(rig, "return_from_dex")
if not os.environ.get("P452A_REF"): check("C2 box -> dex -> box", cold, ret2)   # with a base reference C2b is the parity pin (the cold entry itself differs from any later load on the pre-P452 build: its last-row icons)
ref = os.environ.get("P452A_REF")      # hashes.json of the BASE (pre-P452-A) vehicle: its dex-return is the parity target
if ref:
    rh = json.load(open(ref))["return_from_dex"]
    ok = rh == HASHES["return_from_dex"]
    print(("PASS " if ok else "FAIL ") + f"C2b dex return pixel-identical to the pre-P452 build: base {rh} new {HASHES['return_from_dex']}")
    if not ok: fails.append("C2b")

# P1: poke the icon VRAM while away
rig = session("p1"); cold1 = window(rig, "p1_cold")
rig.key("START", BIG); [rig.key("DOWN") for _ in range(3)]; rig.key("A", BIG); rig.quiet()
cc = rig.s.core._core
for i in range(0, 30 * 512, 2): cc.busWrite16(cc, 0x06014000 + i, 0x5A5A)   # all 30 icon slots; 16-bit: byte writes to OBJ VRAM are ignored by the hardware
trace.append("poked all 15360 B of the icon region at 0x06014000 while in the trainer card")
rig.key("B", BIG); rig.quiet(); ret = window(rig, "p1_return_after_poke"); check("P1 VRAM poked while away", cold1, ret)

# P2: flip R on a cold session vs after a return
rig = session("p2a"); rig.key("R", BIG); rig.quiet(); flip_cold = window(rig, "p2_flip_cold")
rig = session("p2b"); to_trainer(rig); rig.key("B", BIG); rig.quiet(); rig.key("R", BIG); rig.quiet(); flip_ret = window(rig, "p2_flip_after_return")
check("P2 wallpaper+icons after return then flip R", flip_cold, flip_ret)

# P3: held sweep then release
rig = session("p3"); rig.s.core.set_keys(raw=gs.KEY["RIGHT"]); rig.s.run(20)
mid = frame(rig); mid.save(out / "p3_mid_hold.png")
rig.s.core.set_keys(raw=0); rig.s.run(gs.SETTLE); rig.quiet(); rel = window(rig, "p3_after_release")
rig.key("LEFT", BIG); rig.key("RIGHT", BIG); rig.quiet(); tapw = window(rig, "p3_tap_path")
check("P3 sweep-then-release portrait equals the tap path", rel, tapw, need_alt=False)
box_portrait = lambda im: im.crop((6, 16, 70, 80))
def blank(im):
    px = box_portrait(im).getcolors(4096); return len(px) <= 4
trace.append(f"p3 mid-hold portrait box looks empty: {blank(mid)}")
if not blank(mid): fails.append("P3 mid-hold portrait should be deferred (empty)"); print("FAIL P3 mid-hold portrait not deferred")
else: print("PASS P3 mid-hold portrait is deferred (empty checker)")
print("\n".join(trace))
(out / "hashes.json").write_text(json.dumps(HASHES))
(out / "trace.txt").write_text("\n".join(trace) + "\n")
sys.exit(1 if fails else 0)

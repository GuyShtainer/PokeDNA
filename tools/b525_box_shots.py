#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b525_box_shots.py -- B525 lane C frames (test 15): the status tag on the box PKMN DATA panel.

Fuses the private delta-artless vehicle with a save and boots it in mGBA (rig = tools/gb_shots.Session, the same
one tools/b509_shots.py and tools/b525_g3_shots.py use):

  b525-box-g1-frz    Red.sav (single fused GB save, no picker): box 2 (index 1), hover idx1 (stored FRZ, byte 0x20):
                     "FRZ" on the Lv line (B541: proportional, UI_WARN, after "Lv.."), nothing at y138; Item label, icon, name intact.
  b525-strip-g3-par  Sapphire.sav (fused with tools/fuse_sav.py): PARTY tab strip on party idx1 (Sceptile, PAR): "PAR" on the Lv line.

Claims are mechanical (tools/gb_claims.py: the tag text found in UI_WARN colour, the "Item" label still drawn).

    PDNA_STATES_DIR=<states dir> python3 tools/b525_box_shots.py VEHICLE.gba OUTDIR
VEHICLE is the delta-artless build (never delivered). Saves come from the roms corpus (pdna_paths).
"""
from __future__ import annotations

import pdna_paths  # noqa: F401, E402
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import dgb_shots  # noqa: E402
import gb_claims  # noqa: E402
import gb_shots  # noqa: E402
import pdna_states as ps  # noqa: E402

WARN_RGB = (255, 148, 24)        # UI_WARN = RGB15(31, 18, 3)
LV_Y = 106                       # PDNA_BOX_LV_Y: the tag shares the Lv line (B541)
TAG_X = (30, 74)                 # starts after the proportional level text (>= x43+gap), ends <= PDNA_BOX_ST_EDGE
OLD_Y = 138                      # the retired own row: must stay empty
SET = "status"
ROMS = pdna_paths.roms_dir()


def fuse(args: list[str]) -> None:
    subprocess.run([sys.executable, str(ROOT / "tools" / args[0])] + args[1:], check=True)


def keep(s, name: str, what: str, image: Path, recipe: str) -> None:
    s.run(2)
    path = ps.state_path(SET, name)
    ps.atomic_write(path, bytes(s.core.save_raw_state()))
    ps.write_map_row(SET, {
        "name": name, "what it shows": what, "kind": "own-rom",
        "fits": ps.fingerprint("own-rom", s.rom_path),
        "recipe": f"{recipe} (fused {image.name}, delta-artless b541)",
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    s.screen.to_pil().convert("RGB").save(path.with_suffix(".png"))


def check_tag(frame, text: str, label: str) -> bool:
    h = gb_claims.find(frame, text, proportional=True)
    lab = gb_claims.find(frame, "Item")
    print(f"  {label}: {text} hits {h[:2]}  Item-label hits {lab[:1]}")
    on_lv = [x for x in h if x[2] == WARN_RGB and abs(x[1] - LV_Y) <= 2 and TAG_X[0] <= x[0] <= TAG_X[1]]
    old = [x for x in h if abs(x[1] - OLD_Y) <= 3]
    ok = bool(on_lv) and not old and bool(lab)
    if not ok:
        print(f"FAIL {label}: tag not found in UI_WARN on the Lv line (y~{LV_Y}), or still at y{OLD_Y}")
    return ok


def red_frame(vehicle: Path, out: Path, core_mod, image_mod) -> bool:
    img = out / "Red.gba"
    fuse(["fuse_gb.py", str(vehicle), str(ROMS / "gb" / "Red.gb"), str(ROMS / "gb" / "Red.sav"), "-o", str(img)])
    s = gb_shots.Session(core_mod, image_mod, img, out, "b525-box-")
    dgb_shots.boot_to_gb_session(s, img, "red")
    s.tap("UP", settle=gb_shots.BIG_SETTLE)               # grid -> banner
    s.tap("RIGHT", settle=gb_shots.BIG_SETTLE)            # box 1 -> box 2 (index 1)
    s.tap("DOWN", settle=gb_shots.BIG_SETTLE)             # banner -> grid, cell 0
    s.tap("RIGHT", settle=gb_shots.BIG_SETTLE)            # cell idx1 (stored FRZ)
    f = s.shot("g1-frz", "Red box 2, hover idx1: FRZ tag on the Lv line in UI_WARN", allow_same=True)
    ok = check_tag(f, "FRZ", "g1-frz")
    keep(s, "b525-box-g1-frz", "Red box 2 (index 1) hover idx1: FRZ in UI_WARN on the Lv line of the left panel",
         img, "Red.sav: boot_to_gb_session, UP, RIGHT, DOWN, RIGHT")
    return ok


def sapphire_frame(vehicle: Path, out: Path, core_mod, image_mod) -> bool:
    img = out / "sapphire.gba"
    fuse(["fuse_sav.py", str(vehicle), str(ROMS / "Sapphire.sav"), "-o", str(img)])
    s = gb_shots.Session(core_mod, image_mod, img, out, "b525-strip-")
    s.run(700)
    s.tap("A", settle=gb_shots.BIG_SETTLE)                # dismiss ITEMS WAITING -> box grid
    s.tap("UP", settle=gb_shots.BIG_SETTLE); s.tap("UP", settle=gb_shots.BIG_SETTLE)   # PARTY tab
    s.tap("A", settle=gb_shots.BIG_SETTLE)                # party strip, cursor on idx1 (Sceptile, PAR)
    f = s.shot("g3-par", "Sapphire PARTY strip on idx1: PAR tag on the Lv line in UI_WARN", allow_same=True)
    ok = check_tag(f, "PAR", "g3-par")
    keep(s, "b525-strip-g3-par", "Sapphire PC party strip on party idx1: PAR in UI_WARN on the Lv line of the left panel",
         img, "Sapphire.sav: boot run 700, A, UP x2, A")
    return ok


def main() -> int:
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    vehicle, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    ok = red_frame(vehicle, out, core_mod, image_mod)
    ok = sapphire_frame(vehicle, out, core_mod, image_mod) and ok
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

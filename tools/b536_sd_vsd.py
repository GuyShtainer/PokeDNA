#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b536_sd_vsd.py -- B536 lane b536-sd: cart rows GBROM-1/2 and ZD-1 (b)-(d) proven on the virtual SD.

Vehicle: delta-artless + tools/perf_vsd/regsd_vehicle.patch (EMU_REGSD, refreshed for this tree: see
tools/b536_sd_vehicle.sh) under the VSD harness (a real FAT16 image served to the unchanged app code).

  yellow   GBROM-1: Settings > Game ROM > Gen 1 ROM > Yellow.gb registers to the end (no abort, per-pass log lines)
  crystal  GBROM-2: Settings > Game ROM > Gen 2 ROM > Crystal.gbc registers to the end (same checks)

usage: b536_sd_vsd.py {yellow|crystal} --vehicle X.gba --elf X.elf [--out DIR]
Every check is a line `CHECK ok|FAIL <what>`; PNGs land in --out. Exit 0 only when every check holds.
Only the wall-clock stopwatch (real SD KB/s) stays with the cart: the VSD counts reads, not milliseconds."""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_claims                 # noqa: E402
import gb_shots as gs            # noqa: E402
import perf_parity as pp         # noqa: E402
import perf_vsd as pv            # noqa: E402
import pdna_paths                # noqa: E402

BIG = gs.BIG_SETTLE
FAILS: list[str] = []


def check(ok: bool, what: str) -> None:
    print(("CHECK ok   " if ok else "CHECK FAIL ") + what)
    if not ok:
        FAILS.append(what)


class Env:
    """The booted core, the log capture and the card builder shared by every scenario."""

    def __init__(self, args):
        self.out = Path(args.out)
        self.out.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(prefix="b536_"))
        self.roms = pdna_paths.roms_dir()
        self.core, self.imod, self.lines = pp.load_mgba_capturing(str(pdna_paths.rec2mp4_vendor()))
        self.vbin = gs._vsd_img_bin()
        self.syms = pv.nm_syms(Path(args.elf), ("perf_sd", "emu_fr", "emu_fb", "emu_fs"))
        self.fused = self.work / "f.gba"
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_sav.py"), args.vehicle,
                            str(self.roms / "Emerald.sav"), "-o", str(self.fused)], capture_output=True, text=True)
        if r.returncode:
            sys.exit("fuse_sav failed " + r.stderr[-300:])

    def image(self, name: str, files: dict) -> Path:
        img = self.work / (name + ".img")
        pv.build_img(self.vbin, img, files)
        return img

    def boot(self, img: Path, tag: str):
        n0 = len(self.lines)
        rig = pv.Rig(self.core, self.imod, self.lines, self.fused, img, self.syms, tag)
        rig.quiet(idle=300)
        rig.n0 = n0
        rig.img = img
        return rig

    def shot(self, rig, name: str, caption: str, claim=None, absent=None) -> None:
        rig.s.out_dir = self.out
        rig.s.shot(name, caption, allow_same=True, claim=claim, claim_absent=absent)
        if rig.s.any_claim_failed:
            check(False, f"{name}: claim failed")

    def tap(self, rig, key: str, settle: int = BIG) -> None:
        rig.key(key, settle)
        rig.quiet()


def gb_slot_to_picker(env: Env, rig, row_downs: int) -> None:
    """Boot screen -> Menu > Settings > Game ROM > (row_downs DOWN) the Gen 1 / Gen 2 row -> A: the .gb/.gbc picker."""
    env.tap(rig, "START", 200)
    for _ in range(20):
        rig.key("DOWN")
    rig.quiet()
    env.tap(rig, "A", 200)                       # Settings
    for _ in range(3):
        rig.key("DOWN")
    env.tap(rig, "A", 200)                       # Game ROM row -> menu
    for _ in range(row_downs):
        rig.key("DOWN")
    env.tap(rig, "A", 200)                       # Gen N ROM row -> picker


def scn_register(env: Env, gen: int, rom_name: str, rom_rel: str, picker_downs: int, tag: str) -> None:
    files = {"/Emerald.gba": (env.roms / "Emerald.gba").read_bytes(),
             f"/{rom_name}": (env.roms / rom_rel).read_bytes(),
             "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nanim=0\nicdecl=1\n"}
    img = env.image(tag, files)
    rig = env.boot(img, f"{tag}_")
    gb_slot_to_picker(env, rig, 1 + gen)         # row 0 Change ROM, 1 art toggle, 2 Gen 1, 3 Gen 2
    env.shot(rig, f"{tag}_01_picker", f"Gen {gen} ROM picker lists {rom_name} on the virtual card")
    for _ in range(picker_downs):
        rig.key("DOWN")
    env.shot(rig, f"{tag}_02_cursor", f"cursor on {rom_name}")
    n1 = len(env.lines)
    rig.key("A", 0)
    # progress frame: the first frame (past 10 scan repaints) on which the scan screen is up
    seen = 0
    for _ in range(4000):
        rig.s.run(1)
        if gb_claims.find(rig.s.screen.to_pil().convert("RGB"), "CHECKING GAME BOY ROM", proportional=False):
            seen += 1
            if seen >= 10:
                break
    env.shot(rig, f"{tag}_03_progress", "CHECKING GAME BOY ROM progress screen mid-scan "
             "(bar, KB, elapsed, B cancel)", claim=["CHECKING GAME BOY ROM"])
    rig.quiet(idle=300, cap=1_500_000)
    env.shot(rig, f"{tag}_04_registered", f"Gen {gen} ROM registered message: the scan reached its end",
             claim=["GAME ROM"])
    reg = [ln for ln in env.lines[n1:] if "gb art:" in ln]
    for ln in reg:
        print("  LOG", ln)
    check(any(f"gb art: gen{gen} registered /{rom_name}" in ln for ln in reg), f"log: gen{gen} registered /{rom_name}")
    check(any("(sprites) located" in ln for ln in reg), "log: per-pass line for the sprite locator (loc1 located)")
    if gen == 2:
        check(any("(icons) located" in ln for ln in reg), "log: per-pass line for the icon locator (loc2 located)")
    check(not any("stopped" in ln or "registration failed" in ln or "timeout" in ln.lower() for ln in reg),
          "log: no stop / failure / timeout line")
    env.tap(rig, "A", 200)                       # dismiss
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check(f"/{rom_name}" in cfg, f"config.cfg on the card names /{rom_name} after registration")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("scenario", choices=("yellow", "crystal"))
    ap.add_argument("--vehicle", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--out", default=str(ROOT / "tmp" / "b536-sd-out" / "frames"))
    a = ap.parse_args()
    env = Env(a)
    if a.scenario == "yellow":
        scn_register(env, 1, "Yellow.gb", "gb/Yellow.gb", 2, "yellow")
    else:
        scn_register(env, 2, "Crystal.gbc", "gb/Crystal.gbc", 1, "crystal")
    print("RESULT", "FAIL" if FAILS else "OK", f"({len(FAILS)} failed)")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())

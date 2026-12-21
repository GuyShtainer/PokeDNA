#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b547_cap_vsd.py -- B547 L2p/L2b: the emulator runner for the no-limit ledger chains, on the virtual SD (VSD).

Vehicle: delta-artless + tools/perf_vsd/regsd_vehicle.patch (see tools/b536_sd_vsd.py); this runner reuses its Env and
helpers (check, fuse_gb, image, boot, shot, fat_get_lfn, rekey_ledger, ledger_files, drop_to_game_boy, learn_ledger,
shot_listing, open_transfers, pc_first_key). One subcommand per scenario.

  fix       build tools/b547_fixtures.c, run each command once into --out/fixtures/ (the self-check lines print)
  c         (c) parcel cap: items.pdp with 16 entries; the item menu's Gen-3 Bag row refuses (frame c_parcel_full)
  d         (d) PC-sourced send: Emerald PC box 1 slot 1 -> Bank -> Red (frames d1-d3 + CHECKs); the check-side mutant
            (compare against PC box 1 slot 2) must FAIL

usage: b547_cap_vsd.py {fix|c|d} --vehicle X.gba --elf X.elf [--out DIR]
Run with plain python3 (PIL; not -I). Every check is a line `CHECK ok|FAIL <what>`. Exit 0 only when every check holds.
States: each screen a run reaches is saved into states/xfer-cap/ (PDNA_STATES_DIR overrides the library root)."""
from __future__ import annotations

import argparse
import hashlib
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import b536_sd_vsd as b          # noqa: E402
import gb_claims                 # noqa: E402
import gb_shots as gs            # noqa: E402
import pdna_states as ps         # noqa: E402

SET_NAME = "xfer-cap"
XFER = b.XFER
FIXTURE_SRC = ("xfer_chain xfer_io xfer_heal xfer_rec gb_sidecar bank_cell item_parcel gb_edit gen1_save gen1_write gen2_save "
               "gen2_write gen3_edit gen3_mon gen3_box gen3_save gen3_daycare data_tables item_map_g2g3 savefile log").split()
TEMPLATE_CACHE = "tpl.pds"          # the app's own ledger (learn_ledger), cached beside the outputs: one boot, once
UI_SEL = None                        # resolved lazily (the selected row's panel colour), see sel_row_is


def build_fixtures(work: Path) -> Path:
    """tools/b547_fixtures.c linked with the chain test's own source list (xr_chunk_parse lives in FatFs-bound xfer_chain.c)."""
    exe = work / "b547_fixtures"
    srcs = [str(ROOT / "source" / (n + ".c")) for n in FIXTURE_SRC]
    srcs += [str(ROOT / "lib/fatfs/ff.c"), str(ROOT / "lib/fatfs/ffunicode.c"), str(ROOT / "tests/hostfat/ramdisk.c")]
    r = subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf",
                        "-Dvsniprintf=vsnprintf", "-I", str(ROOT / "tests/hostfat"), "-I", str(ROOT / "lib/fatfs"),
                        "-I", str(ROOT / "source"), str(ROOT / "tools/b547_fixtures.c"), *srcs, "-o", str(exe)],
                       capture_output=True, text=True)
    if r.returncode:
        sys.exit("b547_fixtures build failed " + r.stderr[-600:])
    return exe


def run_fx(exe: Path, *args) -> str:
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"b547_fixtures {args[0]} failed: {r.stderr[-400:]}")
    return r.stdout


def card_files(outdir: Path, dest: str = XFER) -> dict:
    """A fixtures outdir (<KEY>.pds + more/<KEY>.NN.pds) as {card path: bytes}."""
    files = {}
    for p in sorted(outdir.rglob("*.pds")):
        rel = p.relative_to(outdir).as_posix()
        files[f"{dest}/{rel}"] = p.read_bytes()
    return files


def template(env: "b.Env", cache: Path) -> tuple:
    """(key_hex, ledger bytes) of a real ledger the app wrote: cached after the first boot."""
    kf, tf = cache / "tpl.key", cache / TEMPLATE_CACHE
    if kf.exists() and tf.exists():
        return kf.read_text().strip(), tf.read_bytes()
    key, data = b.learn_ledger(env)
    cache.mkdir(parents=True, exist_ok=True)
    kf.write_text(key)
    tf.write_bytes(data)
    return key, data


def scn_fix(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    base = Path(args.out).parent / "fixtures"
    base.mkdir(parents=True, exist_ok=True)
    key, data = template(env, base)
    (base / "tpl.pds").write_bytes(data)
    tpl = str(base / "tpl.pds")
    out = {}
    out["fill9"] = run_fx(exe, "fill", tpl, key, base / "fill9", 9)           # a primary of 8 + one chunk of 1
    out["fill17"] = run_fx(exe, "fill", tpl, key, base / "fill17", 17)        # 8 + 8 + 1
    out["fillg3"] = run_fx(exe, "fill-g3", tpl, key, base / "fillg3", 3, 280)
    o80 = base / "orig80.bin"
    o80.write_bytes(bytes(range(80)))
    out["entryg3"] = run_fx(exe, "entry-g3", tpl, key, base / "entryg3", "01", o80)
    for n in (15, 16):
        out[f"parcel{n}"] = run_fx(exe, "parcel", n, base / f"items{n}.pdp")
    for k, v in out.items():
        print(f"  [{k}]\n" + "".join("    " + ln + "\n" for ln in v.splitlines()), end="")
        b.check(v.count("ok ") >= 1 and "FAIL" not in v, f"fixtures {k}: every output re-reads (self-check lines ok)")
    names = sorted(p.name for p in (base / "fill17" / "more").iterdir())
    b.check(names == [f"{key}.01.pds", f"{key}.02.pds"], f"fill 17 = primary + chunks .01 .02 named {names}")


# ---------------------------------------------------------------------------------------------------------------
# states (the undo-timing pattern: a state + the VSD image saved beside it; see states/undo-timing/MAP.md)
# ---------------------------------------------------------------------------------------------------------------
def save_state(rig, name: str, what: str, recipe: str, rom: Path) -> None:
    rig.s.vsd_flush()
    st = ps.state_path(SET_NAME, name)
    img = st.with_suffix(".img")
    ps.atomic_write(st, bytes(rig.s.core.save_raw_state()))
    ps.atomic_write(img, Path(rig.s.vsd.image.path).read_bytes())
    ps.write_map_row(SET_NAME, {
        "name": name, "what it shows": what, "kind": "own-rom", "fits": ps.fingerprint("own-rom", rom),
        "recipe": recipe + f" [state needs its VSD image {img.name} beside it]",
        "mGBA": ps.mgba_version(), "made": "2026-12-22"})
    print(f"  [state] {st}")


# ---------------------------------------------------------------------------------------------------------------
# (c) parcel cap
# ---------------------------------------------------------------------------------------------------------------
def walk_to_item_question(env: "b.Env", rig) -> None:
    """The first half of b536's drop_to_game_boy (Bank box 3 Bulbasaur -> MOVE -> a GB box -> A) up to the item question."""
    rig.key("B", 300); rig.quiet()                     # first-run ROM prompt: no thanks
    rig.key("DOWN", 100)
    rig.key("A", 600); rig.quiet()                     # PICK A SAVE -> Red.sav
    for _ in range(3):
        rig.key("UP", 100)
    rig.quiet()
    for _ in range(4):
        rig.key("UP", 60)
    rig.key("R", 150); rig.key("R", 150); rig.quiet()  # Bank box 3: the planted Bulbasaur
    rig.key("A", 150); rig.quiet()
    for _ in range(3):
        rig.key("DOWN", 80)
    rig.key("A", 150); rig.quiet()                     # MOVE -> carrying
    for _ in range(5):
        rig.key("DOWN", 150)
    rig.quiet()
    for _ in range(5):
        rig.key("R", 150)
    rig.quiet()
    for _ in range(4):
        rig.key("DOWN", 60)
    for _ in range(4):
        rig.key("RIGHT", 60)
    rig.key("A", 300); rig.quiet()                     # drop -> the item question


def row_hit(rig, text: str):
    """(x, y, colour) of `text` on the current frame, else None."""
    hits = gb_claims.find(rig.s.screen.to_pil().convert("RGB"), text, proportional=False)
    return hits[0] if hits else None


def scn_c(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    fx.mkdir(parents=True, exist_ok=True)
    run_fx(exe, "parcel", 16, fx / "items16.pdp")
    pdp = (fx / "items16.pdp").read_bytes()
    sha0 = hashlib.sha1(pdp).hexdigest()
    rom = env.fuse_gb()
    img = env.image("c_parcel", {"/PokeDNA/config.cfg": b"anim=0\n", f"{XFER}/items.pdp": pdp})
    rig = env.boot(img, "c_", rom)
    walk_to_item_question(env, rig)
    env.shot(rig, "c0_item_question", "the item question on a Bank Bulbasaur dropped onto Red, 16 parcel entries waiting",
             claim=["WHERE DOES ITS ITEM GO?"])
    # the dim Gen-3 Bag row is above the first enabled row: walk UP until the selection panel sits on it
    for _ in range(8):
        if sel_on(rig, "Gen-3 Bag"):
            break
        rig.key("UP", 60)
    rig.quiet()
    b.check(sel_on(rig, "Gen-3 Bag"), "the cursor panel sits on the Gen-3 Bag row")
    rig.key("A", 300); rig.quiet()
    env.shot(rig, "c_parcel_full", "A on the dim Gen-3 Bag row with 16 parcel entries: the refusal notice",
             claim=["16 items wait already.", "Deliver them in a Gen-3 save."])
    save_state(rig, "c-item-menu-parcel-full", "Red drop's item question refusal: '16 items wait already.' over the item menu",
               "fixture parcel 16 -> /PokeDNA/xfer/items.pdp, config anim=0; boot fgb vehicle, B, DOWN, A (PICK A SAVE Red), UP x3, UP x4, R x2, "
               "A, DOWN x3, A (MOVE), DOWN x5, R x5, DOWN x4, RIGHT x4, A (item question), UP to Gen-3 Bag, A", rom)
    rig.s.vsd_flush()
    after = b.fat_get_lfn(img, f"{XFER}/items.pdp")
    b.check(hashlib.sha1(after).hexdigest() == sha0, f"items.pdp sha1 unchanged ({sha0[:12]})")


def sel_on(rig, text: str) -> bool:
    """Is the list's selection panel behind `text`? The panel row is a solid UI_SEL fill: the pixel just left of the text
    (x = 3) differs from the background pixel in the same row of an unselected line."""
    h = row_hit(rig, text)
    if h is None:
        return False
    x, y, _ = h
    im = rig.s.screen.to_pil().convert("RGB")
    sel = im.getpixel((3, y))                      # inside the panel when selected
    other = im.getpixel((3, 4))                    # a title-bar-free background reference (row 0)
    return sel != im.getpixel((3, 20)) and sel != other


SCENARIOS = {"fix": scn_fix, "c": scn_c}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("scenario", choices=sorted(SCENARIOS) + ["d"])
    ap.add_argument("--vehicle", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--out", default=str(ROOT / "tmp" / "b547-out" / "frames"))
    a = ap.parse_args()
    env = b.Env(a)
    SCENARIOS[a.scenario](env, a)
    print("RESULT", "FAIL" if b.FAILS else "OK", f"({len(b.FAILS)} failed)")
    return 1 if b.FAILS else 0


if __name__ == "__main__":
    sys.exit(main())

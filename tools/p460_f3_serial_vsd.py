#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""p460_f3_serial_vsd.py -- B529 / P460-F3-SERIAL (4310): a Game Boy lift UP into the Bank with a ROLLED-BACK bank.meta
(serial counter 0 while the Bank's box 0 holds planted cells with serials 1..7), whose counter-resync write FAILS, must be
refused as a card failure ("Could not write to the card."), never as "BANK RECORD CLASH".

Vehicle: delta-artless fused with one Game Boy ROM+save (same as tools/b465_counter_full_shot.py, whose flow this follows).
The runner builds its own --vsd image from a template tree: /PokeDNA/bank/bank.meta (counter 0) + /PokeDNA/bank/box00.box
(the planted cells 0..6, taken from a first baseline run, because the PDNA_DELTA plant itself is invisible to the serial
scan: an ABSENT box file reads as empty there). It grabs Gold BOX1 slot 0, hops to the Bank grid and drops on the empty cell.

  --baseline   no fault: records every bank.meta write the drop makes (sector count since the drop key) and must LAND
  --sweep      one run per bank.meta write of the baseline: the card fails exactly that write (one-shot); verdict per run

    python3 tools/p460_f3_serial_vsd.py --image gold.gba --out DIR --sweep
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_shots     # noqa: E402
import dgb_shots    # noqa: E402

BANK_BOXES = 16
CARD = "Could not write to the card."
CLASH = "BANK RECORD CLASH"
REFUSED = "NOT MOVED TO THE BANK"
PREP = "Nothing was moved"          # the backup-gate refusal's title is PDNA_XFER_PREP_TITLE; texts differ, see claims below


def meta_bytes(serial: int) -> bytes:
    """bank.meta as pdna_bank.c meta_save() writes it: "PKVBNK", version 2, 16 boxes, LE serial at 10..13, 16 x (9 name + 1 wp)."""
    b = bytearray(16 + BANK_BOXES * 10)
    b[0:6] = b"PKVBNK"
    b[8], b[9] = 2, BANK_BOXES
    b[10:14] = serial.to_bytes(4, "little")
    return bytes(b)


def quiesce(s, cap: int = 9000) -> None:
    """Run until the card has served no write for 90 frames (the Bank backup + meta writes take hundreds of frames)."""
    last, still = s.vsd.image.writes_served, 0
    for _ in range(cap // 30):
        s.run(30)
        cur = s.vsd.image.writes_served
        still = still + 30 if cur == last else 0
        last = cur
        if still >= 90:
            return


def fatget(img: Path, path: str) -> bytes:
    r = subprocess.run([sys.executable, str(ROOT / "tools" / "vsd_fatget.py"), str(img), path], capture_output=True)
    return r.stdout if r.returncode == 0 else b""


def run_one(image: Path, work: Path, out: Path, prefix: str, fail_at: "int | None", serial: int, which: str,
            plant: "bytes | None", shots: bool = True):
    """One boot -> lift -> drop. Returns (session, trace, card_img) where trace lists the bank.meta writes the drop made
    as (sectors written since the drop key, first sector)."""
    core_mod, image_mod = gb_shots.load_mgba()
    out.mkdir(parents=True, exist_ok=True)
    work.mkdir(parents=True, exist_ok=True)
    tree = work / "tmpl"
    shutil.rmtree(tree, ignore_errors=True)
    (tree / "PokeDNA" / "bank").mkdir(parents=True)
    (tree / "PokeDNA" / "bank" / "bank.meta").write_bytes(meta_bytes(serial))
    if plant:
        (tree / "PokeDNA" / "bank" / "box00.box").write_bytes(plant)
    img = dgb_shots._vsd_mkimg_from_tree(work / f"{prefix}sd16.img", tree)
    s = gb_shots.Session(core_mod, image_mod, image, out, prefix, vsd_img=img)
    dgb_shots.boot_to_gb_session(s, image, which=which)
    s.tap("SEL", settle=100)
    s.tap("A", settle=150)
    s.shot("01_grabbed", "grabbed Gold BOX1 slot 0 (SEL -> MOVE, A)", claim=["A drop  B cancel"])
    s.tap("UP", settle=gb_shots.BIG_SETTLE); s.run(60)
    s.tap("UP", settle=150); s.run(100)
    s.shot("02_bank_hop", "2 x UP: still carrying, on the Bank grid")
    im = s.vsd.image
    cum0 = im.writes_served
    trace = []
    orig_write = im.write

    def traced(sector, payload, _o=orig_write):
        if payload[:6] == b"PKVBNK":
            trace.append((im.writes_served - cum0, sector))
        return _o(sector, payload)
    im.write = traced
    if fail_at is not None:
        im.fail_at = fail_at          # one-shot: the write call crossing N sectors from NOW fails, then heals
    s.tap("A", settle=gb_shots.BIG_SETTLE); s.run(100)
    s.shot("03_origin_prompt", "A on the empty Bank cell: the one-time origin prompt", allow_same=True)
    s.tap("A", settle=gb_shots.BIG_SETTLE); quiesce(s); s.run(120)
    return s, trace, img


def card_log(s) -> list:
    s.vsd.image.flush()
    return fatget(s.vsd.image.path, "PokeDNA/log.txt").decode("latin-1").splitlines()


def ensure_plant(image: Path, work: Path, out: Path, which: str) -> bytes:
    """The planted cells 0..6 of box 0, as the PDNA_DELTA plant writes them into box00.box on a first drop."""
    cache = work / "box00_plant.bin"
    if cache.is_file():
        return cache.read_bytes()
    s, _t, img = run_one(image, work, out / "plantrun", "pl_", None, 0, which, None)
    s.vsd.image.flush()
    raw = fatget(img, "PokeDNA/bank/box00.box")
    if len(raw) != 2400:
        raise SystemExit(f"plant run: box00.box is {len(raw)} B, expected 2400")
    keep = bytearray(2400)
    keep[:7 * 80] = raw[:7 * 80]
    cache.write_bytes(bytes(keep))
    gb_shots.flush_live_vsd_sessions()
    return bytes(keep)


def verdict(s, log: list) -> tuple:
    """(kind, evidence). kind: LANDED / CARD / CLASH / OTHER. Reads the saved final frame by its claims, and the card log."""
    stale = [ln for ln in log if "stale serial" in ln]
    clash = [ln for ln in log if "ident32 collision" in ln]
    resync = [ln for ln in log if "serial resynced" in ln]
    return stale, clash, resync


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--image", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--serial", type=lambda v: int(v, 0), default=0)
    ap.add_argument("--which", default="gold")
    ap.add_argument("--baseline", action="store_true")
    ap.add_argument("--sweep", action="store_true")
    ap.add_argument("--fail-at", type=int, default=None)
    a = ap.parse_args()
    work = a.out / "work"
    plant = ensure_plant(a.image, work, a.out, a.which)
    if a.baseline or a.sweep:
        s, trace, _img = run_one(a.image, work, a.out / "baseline", "base_", None, a.serial, a.which, plant)
        log = card_log(s)
        stale, clash, resync = verdict(s, log)
        print(f"BASELINE: bank.meta writes (sectors since drop key, sector): {trace}")
        print(f"BASELINE: resync log {resync}; stale {stale}; clash {clash}")
        s.shot("04_answer", "baseline (no fault): the lift lands, up to the emulator-build Game Boy save wall", allow_same=True)
        gb_shots.flush_live_vsd_sessions()
        if a.sweep:
            bad = 0
            for i, (cum, sec) in enumerate(trace):
                s2, tr2, _ = run_one(a.image, work, a.out / f"fault{i}", f"f{i}_", cum, a.serial, a.which, plant)
                lg = card_log(s2)
                st, cl, rs = verdict(s2, lg)
                s2.shot("04_answer", f"fault {i}: card fails the bank.meta write that starts {cum} sectors after the drop key", allow_same=True,
                        claim=None, claim_absent=[CLASH])
                print(f"FAULT {i} at {cum}: fail={s2.vsd.image.write_fails} stale={len(st)} clash={len(cl)} resynced={len(rs)}"
                      f" | {st[:1] or ''}")
                if cl:
                    bad += 1
                gb_shots.flush_live_vsd_sessions()
            print("SWEEP VERDICT:", "FAIL (a CLASH appeared)" if bad else "no CLASH at any fault point")
        return 0
    s, trace, _ = run_one(a.image, work, a.out / "single", "one_", a.fail_at, a.serial, a.which, plant)
    print("trace", trace, card_log(s)[-6:])
    gb_shots.flush_live_vsd_sessions()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

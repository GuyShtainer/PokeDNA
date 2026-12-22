#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b305_undo_probe.py -- B305: split the undo/redo press-to-toast time into CPU and SD on mGBA.

The emulator's SD path is speed-blind (tools/vsd.py serves ONE transaction per emulated frame), so the
old harness frame counts (tools/dgb_shots.py --y19-s3) mix exact CPU time with an artefact of the SD
wait. This tool single-steps the ARM core through the measured window and, for every executed
instruction, books the cycles it took against the function the PC sits in (arm-none-eabi-nm -S on the
ELF). It separates:
  spin  : cycles inside vsd_xfer (the GBA waiting on the virtual SD; replaced by real SD time on the cart)
  idle  : cycles in the BIOS (VBlankIntrWait halt: frame pacing, independent of the SD)
  work  : every other cycle (the real CPU time, exact on mGBA)
and logs each VSD transaction (op, sector, count) with the frame it was served in.
The cart band then prices the transactions with the cost model of docs/analysis-2026-08-23-io/
measure-costmodel.md: t(n) = 7.2 us + ceil(n/4) * (6 us + L) + n * 46 us, L = 100 us .. 1 ms.

Subcommands (all take --img-dir with Emerald-fused.gba and sd16.tmpl.img; one mGBA instance per run):
  states   build the undo-timing save-state library (a state + the VSD image beside it, per state)
  measure  run every case from its state, print + write JSON/shots to --out
"""
from __future__ import annotations

import argparse
import bisect
import datetime
import json
import math
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_claims   # noqa: E402
import gb_shots    # noqa: E402
import pdna_states as ps   # noqa: E402
import vsd as vsd_mod   # noqa: E402

SET_NAME = "undo-timing"
CYCLES_PER_MS = 16777.216
NM = "/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm"
SPIN_FN = "vsd_xfer"
STRIP = (150, 160, 78, 240)       # the footer strip the toast overwrites: y0, y1, x0, x1
TOAST_CAP = 400                   # frames to wait for a toast before calling it "never"
TAIL_FRAMES = 40                  # frames kept after the toast to catch trailing SD writes
L_LOW_US, L_HIGH_US = 100.0, 1000.0
CASES = ("swap_undo", "swap_redo", "chain_undo", "chain_redo", "carry_refuse")


# ---- symbols ---------------------------------------------------------------------------------

class SymTable:
    """Function symbols from `nm -S -n`, looked up by PC (binary search)."""

    def __init__(self, elf: Path) -> None:
        out = subprocess.run([NM, "-S", "-n", str(elf)], capture_output=True, text=True, check=True).stdout
        rows = []
        for line in out.splitlines():
            parts = line.split()
            if len(parts) == 4 and parts[2] in "TtWw":
                rows.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
        if not rows:
            raise RuntimeError(f"no function symbols in {elf}")
        self.starts = [r[0] for r in rows]
        self.rows = rows

    def name(self, pc: int) -> str:
        if pc < 0x4000:
            return "<bios>"
        i = bisect.bisect_right(self.starts, pc) - 1
        if i < 0:
            return "<unknown>"
        start, size, name = self.rows[i]
        return name if pc < start + max(size, 2) else f"<gap after {name}>"


# ---- the single-stepping meter ---------------------------------------------------------------

class Meter:
    """Steps a Session's core instruction by instruction, books cycles per function, serves the VSD at
    every frame boundary exactly as Session.run() does, and logs every VSD transaction."""

    def __init__(self, sess, syms: SymTable) -> None:
        self.s = sess
        self.syms = syms
        self.tx: list = []                 # (frame_index, 'r'|'w', sector, sectors)
        self.frame = 0
        self.cyc: dict = {}                # function -> cycles, for the open window
        self._wrap_image(sess.vsd.image)

    def _wrap_image(self, image) -> None:
        rd, wr = image.read, image.write

        def read2(sector, count, _o=rd):
            self.tx.append((self.frame, "r", sector, count))
            return _o(sector, count)

        def write2(sector, payload, _o=wr):
            self.tx.append((self.frame, "w", sector, len(payload) // 512))
            return _o(sector, payload)
        image.read, image.write = read2, write2

    def advance(self, nframes: int, on_frame=None, keep=None) -> None:
        """Advance exactly `nframes` frame boundaries by single-stepping. `on_frame(i)` runs after each
        frame's VSD service; if it returns True the loop stops early. `keep` (a dict) collects cycles."""
        from mgba import ffi, lib   # the vendor path is put on sys.path by gb_shots.load_mgba()
        core = self.s.core
        book = self.cyc if keep is None else keep
        timing = ffi.addressof(core._native.timing)
        pc_prev = core.cpu.pc
        now_prev = lib.mTimingCurrentTime(timing) & 0xFFFFFFFF
        done = 0
        while done < nframes:
            f_before = core.frame_counter
            core.step()
            now = lib.mTimingCurrentTime(timing) & 0xFFFFFFFF
            cost = (now - now_prev) & 0xFFFFFFFF
            fn = self.syms.name(pc_prev)
            book[fn] = book.get(fn, 0) + cost
            pc_prev, now_prev = core.cpu.pc, now
            f_now = core.frame_counter
            if f_now != f_before:
                self.s.vsd.service()
                self.frame += 1
                done += 1
                if on_frame is not None and on_frame(done):
                    return


# ---- driving the app -------------------------------------------------------------------------

def screen_rgb(sess):
    return sess.screen.to_pil().convert("RGB")


def strip_pixels(sess):
    import numpy as np
    arr = np.asarray(screen_rgb(sess), dtype="int16")
    y0, y1, x0, x1 = STRIP
    return arr[y0:y1, x0:x1]


def has_text(sess, text: str) -> bool:
    return bool(gb_claims.find(screen_rgb(sess), text))


def place_back(sess) -> None:
    """B until the plain grid footer ('A menu') is back: the number of B presses depends on where the
    hand started (boot vs reopened save), so it is read off the screen, never counted."""
    for _ in range(4):
        sess.tap("B", settle=150)
        if has_text(sess, "A menu"):
            return
    raise RuntimeError("the grid footer 'A menu' never came back after B")


def pick_and_drop(sess, rights: int) -> None:
    """Cell menu -> MOVE -> pick up -> `rights` RIGHT steps, dropping after each (a swap per drop)."""
    sess.tap("A", settle=150)
    for _ in range(3):
        sess.tap("DOWN", settle=150)
    sess.tap("A", settle=150)
    for _ in range(rights):
        sess.tap("RIGHT", settle=150)
        sess.tap("A", settle=150)
    place_back(sess)
    sess.run(120)


def swap_edit(sess) -> None:
    """A swap in the box grid (two recorded drops), ending on the plain grid."""
    pick_and_drop(sess, 1)


def chain_edit(sess) -> None:
    """swap, drop the displaced mon on ANOTHER occupied cell (RIGHT again), place: a 3-record chain."""
    pick_and_drop(sess, 2)


def setup_base(sess) -> None:
    """Boot, swap, exit + save (bakes the vehicle's planted cells), the app reopens: box 1 grid, empty journal."""
    sess.run(700)
    swap_edit(sess)
    sess.tap("B", settle=150)
    if not has_text(sess, "Save changes"):
        raise RuntimeError("exit confirm 'Save changes' is not up: the setup drifted")
    sess.tap("A", settle=400)
    sess.tap("A", settle=300)
    sess.tap("A", settle=60)
    sess.run(900)
    if has_text(sess, "RELEASE"):       # the last A opens the cell menu on newer builds: close it
        sess.tap("B", settle=150)
    if has_text(sess, "RELEASE") or not has_text(sess, "A menu"):
        raise RuntimeError("not on the plain box grid after the reopen: the setup drifted")


def press_chord(sess, meter: Meter, second: str, tag: str, shot_dir: Path) -> dict:
    """SELECT down (8 frames), THEN `second` down for HOLD frames, up, 6 frames, SELECT up -- the thumb
    gesture of dgb_shots.CHORD() -- all single-stepped; the toast is the first frame the footer strip changes.
    Frame 0 is the first frame with `second` down."""
    key = gb_shots.KEY
    sess.run(170)
    pre = strip_pixels(sess)
    sess.shot(f"{tag}_0_before", f"{tag}: the box before the chord", allow_same=True)
    meter.tx.clear()
    meter.cyc = {}
    sess.core.set_keys(raw=key["SEL"])
    meter.advance(8)
    meter.tx.clear()
    meter.cyc = {}
    base_frame = meter.frame
    sess.core.set_keys(raw=key["SEL"] | key[second])
    release_at = gb_shots.HOLD
    state = {"toast": None, "sel_up": None, "snap": None}

    def on_frame(i: int) -> bool:
        if i == release_at:
            sess.core.set_keys(raw=key["SEL"])
        if i == release_at + 6:
            sess.core.set_keys(raw=0)
            state["sel_up"] = i
        if state["toast"] is None and int((abs(strip_pixels(sess) - pre).max(axis=2) > 0).sum()) > 0:
            state["toast"] = i
            state["snap"] = (dict(meter.cyc), len(meter.tx))
            sess.shot(f"{tag}_1_toast", f"{tag}: first frame the footer strip changed", allow_same=True)
        return state["toast"] is not None and i >= state["toast"] + TAIL_FRAMES

    meter.advance(TOAST_CAP + TAIL_FRAMES, on_frame)
    sess.core.set_keys(raw=0)
    sess.shot(f"{tag}_2_after", f"{tag}: {TAIL_FRAMES} frames after the toast frame", allow_same=True)
    return summarize(meter, state, base_frame, sess, tag)


def summarize(meter: Meter, state: dict, base_frame: int, sess, tag: str) -> dict:
    toast = state["toast"]
    cyc_at, n_tx_at = state["snap"] if toast is not None else (dict(meter.cyc), len(meter.tx))
    return {
        "case": tag,
        "toast_frames_from_press": toast,
        "toast_frames_from_sel_release": None if toast is None else toast - state["sel_up"],
        "cycles_to_toast": split_cycles(cyc_at),
        "accounted_frames_to_toast": sum(cyc_at.values()) / 280896.0,   # sanity: ~ toast frame (+-1)
        "tx_to_toast": tx_stats(meter.tx[:n_tx_at], base_frame),
        "tx_total": tx_stats(meter.tx, base_frame),
        "top_functions_to_toast": top_functions(cyc_at),
        "tx_list_to_toast": [(f - base_frame, op, sec, n) for f, op, sec, n in meter.tx[:n_tx_at]],
        "toast_text": [t for t in ("Undid", "Redid", "carrying", "Can't") if has_text(sess, t)],
    }


def split_cycles(cyc: dict) -> dict:
    spin = cyc.get(SPIN_FN, 0)
    idle = cyc.get("<bios>", 0)
    work = sum(cyc.values()) - spin - idle
    return {"spin_cycles": spin, "idle_cycles": idle, "work_cycles": work,
            "work_ms": work / CYCLES_PER_MS, "idle_ms": idle / CYCLES_PER_MS, "spin_ms": spin / CYCLES_PER_MS}


def top_functions(cyc: dict, n: int = 12) -> list:
    rows = sorted(((c, fn) for fn, c in cyc.items() if fn not in (SPIN_FN, "<bios>")), reverse=True)
    return [(fn, round(c / CYCLES_PER_MS, 2)) for c, fn in rows[:n]]


def tx_stats(tx: list, base_frame: int) -> dict:
    reads = [t for t in tx if t[1] == "r"]
    writes = [t for t in tx if t[1] == "w"]
    return {"transactions": len(tx), "reads": len(reads), "write_calls": len(writes),
            "sectors_read": sum(t[3] for t in reads), "sectors_written": sum(t[3] for t in writes),
            "sizes": sorted({t[3] for t in tx})}


# ---- the cost model --------------------------------------------------------------------------

def t_us(n: int, latency_us: float) -> float:
    """measure-costmodel.md:31-33. An ESTIMATE, never measured on the cart."""
    return 7.2 + math.ceil(n / 4) * (6.0 + latency_us) + n * 46.0


def cart_band_ms(row: dict) -> dict:
    cpu_ms = row["cycles_to_toast"]["work_ms"] + row["cycles_to_toast"]["idle_ms"]
    tx = row["tx_list_to_toast"]
    sd = {lat: sum(t_us(n, lat) for _f, _op, _sec, n in tx) / 1000.0 for lat in (L_LOW_US, L_HIGH_US)}
    return {"cpu_ms": cpu_ms, "sd_ms_L100us": sd[L_LOW_US], "sd_ms_L1ms": sd[L_HIGH_US],
            "total_low_ms": cpu_ms + sd[L_LOW_US], "total_high_ms": cpu_ms + sd[L_HIGH_US]}


# ---- sessions, states -----------------------------------------------------------------------

def open_session(core_mod, image_mod, rom: Path, out: Path, tag: str, img: Path):
    return gb_shots.Session(core_mod, image_mod, rom, out, tag, vsd_img=img)


def state_files(name: str) -> tuple:
    return ps.state_path(SET_NAME, name), ps.state_path(SET_NAME, name).with_suffix(".img")


def save_state(sess, name: str, what: str, recipe: str, rom: Path) -> None:
    sess.vsd_flush()
    st, img = state_files(name)
    ps.atomic_write(st, bytes(sess.core.save_raw_state()))
    ps.atomic_write(img, Path(sess.vsd.image.path).read_bytes())
    ps.write_map_row(SET_NAME, {
        "name": name, "what it shows": what, "kind": "own-rom", "fits": ps.fingerprint("own-rom", rom),
        "recipe": recipe + f" [state needs its VSD image {img.name} beside it]",
        "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()})


def load_state(core_mod, image_mod, rom: Path, out: Path, tag: str, name: str, work_img: Path):
    st, img = state_files(name)
    shutil.copyfile(img, work_img)
    sess = open_session(core_mod, image_mod, rom, out, tag, work_img)
    if not sess.core.load_raw_state(st.read_bytes()):
        raise RuntimeError(f"state {st} did not load")
    mailbox_seq = sess.core.memory.u32.raw_read(sess.vsd.mailbox + vsd_mod.OFF_SEQ) & 0xFFFFFFFF
    sess.vsd.last_seq_acked = mailbox_seq
    sess.vsd.attached = True
    return sess


def cmd_states(args) -> int:
    core_mod, image_mod = gb_shots.load_mgba()
    rom = args.img_dir / "Emerald-fused.gba"
    work = args.out / "work"
    work.mkdir(parents=True, exist_ok=True)
    img = work / "make.img"
    shutil.copyfile(args.img_dir / "sd16.tmpl.img", img)
    sess = open_session(core_mod, image_mod, rom, args.out / "mkshots", "mk_", img)
    setup_base(sess)
    r = "boot, run 700, swap (A, DOWN x3, A, RIGHT, A, B until 'A menu'), B, A (save), A, A, run 900, B if the cell menu opened"
    save_state(sess, "base-saved", "Emerald box 1 grid after swap+exit+save and reopen; journal empty", r, rom)
    swap_edit(sess)
    save_state(sess, "swap-done", "box grid after a 2-record swap (MAG/VOL), nothing undone", r + "; swap_edit", rom)
    sess = swap_undo_state(core_mod, image_mod, rom, args, "swap-done", "swap-undone")
    sess = load_state(core_mod, image_mod, rom, args.out / "mkshots", "mk_", "base-saved", work / "chain.img")
    chain_edit(sess)
    save_state(sess, "chain-done", "box grid after a 3-record chained swap", "base-saved, chain_edit "
               "(A, DOWN x3, A, RIGHT, A, RIGHT, A, B until 'A menu', run 120)", rom)
    sess = swap_undo_state(core_mod, image_mod, rom, args, "chain-done", "chain-undone")
    sess = load_state(core_mod, image_mod, rom, args.out / "mkshots", "mk_", "base-saved", work / "carry.img")
    for key in ("A", "DOWN", "DOWN", "DOWN", "A"):
        sess.tap(key, settle=150)
    save_state(sess, "carry-hold", "box grid carrying a picked-up mon (MOVE picked): the T4 refusal case",
               "base-saved, A, DOWN x3, A", rom)
    print("states written under", ps.state_dir(SET_NAME))
    return 0


def swap_undo_state(core_mod, image_mod, rom, args, src: str, dst: str):
    """From state `src`, one SEL+L (unmeasured), wait it out, save as `dst`."""
    work = args.out / "work"
    sess = load_state(core_mod, image_mod, rom, args.out / "mkshots", "mk_", src, work / f"{dst}.img")
    key = gb_shots.KEY
    sess.run(170)
    sess.core.set_keys(raw=key["SEL"]); sess.run(8)
    sess.core.set_keys(raw=key["SEL"] | key["L"]); sess.run(gb_shots.HOLD)
    sess.core.set_keys(raw=key["SEL"]); sess.run(6)
    sess.core.set_keys(raw=0)
    for _ in range(600):
        sess.run(1)
        if has_text(sess, "Undid"):
            break
    else:
        raise RuntimeError(f"no 'Undid' toast making {dst}")
    if not has_text(sess, "Undid: Swap"):   # read it while the toast is up: it clears by itself
        raise RuntimeError(f"{dst}: the undo did not take back a swap")
    sess.run(400)
    save_state(sess, dst, f"box grid after SEL+L on {src} (undone; redo is next)", f"{src} state, SEL+L, wait toast, run 400", rom)
    return sess


# ---- the measurement ------------------------------------------------------------------------

CASE_PLAN = {                   # case -> (state, key, expected toast fragment)
    "swap_undo": ("swap-done", "L", "Undid: Swap"),
    "swap_redo": ("swap-undone", "R", "Redid: Swap"),
    "chain_undo": ("chain-done", "L", "Undid: Swap"),
    "chain_redo": ("chain-undone", "R", "Redid: Swap"),
    "carry_refuse": ("carry-hold", "L", "carrying"),
}


def cmd_measure(args) -> int:
    core_mod, image_mod = gb_shots.load_mgba()
    rom = args.img_dir / "Emerald-fused.gba"
    syms = SymTable(args.elf)
    results = []
    for case in args.cases or CASES:
        state, key, want = CASE_PLAN[case]
        out = args.out / "shots"
        out.mkdir(parents=True, exist_ok=True)
        sess = load_state(core_mod, image_mod, rom, out, "", state, args.out / "work" / f"{case}.img")
        meter = Meter(sess, syms)
        row = press_chord(sess, meter, key, case, out)
        if not has_text(sess, want):
            raise RuntimeError(f"{case}: '{want}' is not on screen after the press: the state is not the case it names")
        row["band"] = cart_band_ms(row)
        results.append(row)
        print(json.dumps(row, indent=1))
    (args.out / "results.json").write_text(json.dumps(results, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("states", "measure"))
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--elf", type=Path)
    ap.add_argument("--cases", nargs="*", choices=CASES)
    args = ap.parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "work").mkdir(exist_ok=True)
    return cmd_states(args) if args.cmd == "states" else cmd_measure(args)


if __name__ == "__main__":
    sys.exit(main())

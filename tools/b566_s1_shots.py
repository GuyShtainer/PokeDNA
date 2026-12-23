#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b566_s1_shots.py -- lane B566-S1: the Secret Base screens on the delta-artless vehicle, with the written flash
read back and compared byte by byte.

    python3 tools/b566_s1_shots.py --delta pokedna-delta-artless.gba --out DIR [--only NAME]...

--delta  `make delta-artless NOPLANT=1` (the undo group adds a virtual SD for the history).  Corpus Emerald.sav is only read.  DIR must be under tmp/ (game art).
Saves the retail walk needs are written to DIR/saves/.  Exit status 1 when a CHECK fails."""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from b566_shots import BASES, BOOT, CORPUS, Drive, fuse, sb_records, sheet  # noqa: E402
import b509_retail_proofs as rp  # noqa: E402
import gb_shots  # noqa: E402
import perf_vsd  # noqa: E402

SB_BASE, SB_SIZE = 0x1A9C, 160
PERS, SPECIES, LEVELS = 0x34, 0x7C, 0x94
EXIT = "B,w90,B,w90,B,w90,shot:ask,A,w400,shot:saved"      # detail -> list -> boxes -> "Save changes?" -> yes
COPY = "A,w40,DOWN*4,A,w90,shot:copied,A,w60"                                # box grid: the hovered mon's menu -> COPY
bad = 0


def check(ok: bool, what: str) -> None:
    global bad
    bad += not ok
    print(f"CHECK {'ok  ' if ok else 'FAIL'} {what}")


class Cart(Drive):
    """Drive whose flash chip is our own buffer, so what the exit save wrote can be read back."""

    def __init__(self, image: Path, out: Path, prefix: str) -> None:
        super().__init__(image, out, prefix)
        import mgba.vfs
        self.vf = mgba.vfs.VFile.fromEmpty()
        self.s.core.load_save(self.vf)
        self.s.core.reset()
        self.s.run(180)

    def flash(self) -> bytes:
        self.s.run(2)
        self.vf.seek(0, 0)
        return bytes(self.vf.read_all(131072))


def session(a, name: str, sav: bytes) -> Cart:
    img = fuse(a.delta.resolve(), "Emerald", sav, a.out / "img", name)
    return Cart(img, a.out / name, "")


def sb1(sav: bytes) -> bytes:
    lg = rp.logical(sav)
    return b"".join(lg[i] for i in (1, 2, 3, 4))


def rec(sav: bytes, slot: int) -> bytes:
    return sb_records(sav)[slot][1]


def species(r: bytes) -> list:
    return list(struct.unpack_from("<6H", r, SPECIES))


def diffs(a: bytes, b: bytes) -> list:
    """[(block, offset, old, new)] between the active slots' data; block is 'SB2', 'SB1' or 'PC'."""
    la, lb = rp.logical(a), rp.logical(b)
    out = []
    for name, sids in (("SB2", (0,)), ("SB1", (1, 2, 3, 4)), ("PC", tuple(range(5, 14)))):
        x, y = b"".join(la[i] for i in sids), b"".join(lb[i] for i in sids)
        out += [(name, i, p, q) for i, (p, q) in enumerate(zip(x, y)) if p != q]
    return out


def only_base(d: list, slot: int) -> bool:
    """Every changed byte is in the base's record, the continue warp (SB1+0x0C..0x13) or its SB2+9 bit, or the
    Secret Base map's redraw variable 0x4089 (SB1+0x14AE/0x14AF, zeroed for a save standing inside the edited base)."""
    lo = SB_BASE + slot * SB_SIZE
    return all((b == "SB1" and (lo <= o < lo + SB_SIZE or 0x0C <= o < 0x14 or o in (0x14AE, 0x14AF)))
               or (b == "SB2" and o == 9)
               for b, o, _p, _q in d)


def keep(a, d: Cart, name: str) -> bytes:
    out = d.flash()
    (a.out / "saves").mkdir(parents=True, exist_ok=True)
    (a.out / "saves" / f"{name}.sav").write_bytes(out)
    return out


def g_screens(a, sav0: bytes) -> None:
    d = session(a, "screens", sav0)
    d.keys(f"{BOOT},{BASES},shot:list,A,w90,shot:own,SEL,w60,shot:sel-own,B,w40,B,w60,DOWN,A,w90,shot:friend,"
           "SEL,w60,shot:sel-friend,DOWN,A,w90,shot:removed,LEFT,w40,shot:empty,SEL,w60,shot:sel-empty,B,w60,"
           "shot:sel-empty-back,A,w60,shot:add,B,w60,shot:add-back,"
           "SEL,w60,DOWN,A,w90,shot:unkept,SEL,w60,shot:sel-unkept,DOWN,A,w90,shot:kept-msg,A,w90,shot:kept-line,"
           "SEL,w60,A,w90,shot:look-ask,B,w90,shot:look-back")
    d = session(a, "own", sav0)
    d.keys(f"{BOOT},{BASES},A,w90,SEL,w60,A,w90,shot:own-warn,A,w90,shot:own-removed,LEFT,w40,SEL,w60,shot:sel-own-empty,"
           "A,w90,A,w60,DOWN,A,w90,shot:party-pick,A,w90,shot:own-added")
    d.keys(EXIT)
    s = keep(a, d, "own-edited")
    df = diffs(sav0, s)
    check(only_base(df, 0), f"own base: {len(df)} changed bytes, all in record 0 / warp / SB2+9")
    check(all(species(rec(s, 0))), "own base: six species after remove + add from party")


def g_adds(a, sav0: bytes) -> None:
    """One session per source: remove team member 0 of slot 1, add to the freed index, exit save, read back."""
    want = {"paste": rp.logical(sav0)[5][4:8], "party": sb1(sav0)[0x238:0x23C]}
    paths = {"paste": "A,w60,shot:add,A,w90",
             "party": "A,w60,DOWN,A,w90,shot:pick,A,w90",
             "new": "A,w60,DOWN*2,A,w150,RIGHT*3,w40,shot:pick,A,w150"}
    for name, path in paths.items():
        d = session(a, f"add-{name}", sav0)
        copy = f"{COPY}," if name == "paste" else ""
        d.keys(f"{BOOT},{copy}{BASES},DOWN,A,w90,SEL,w60,DOWN,A,w90,LEFT,w40,{path},shot:added")
        d.keys(EXIT)
        s = keep(a, d, f"add-{name}")
        r = rec(s, 1)
        df = diffs(sav0, s)
        check(only_base(df, 1), f"add {name}: {len(df)} changed bytes, all in record 1 / warp / SB2+9")
        check(species(r)[:5] == species(rec(sav0, 1))[1:] and species(r)[5] != 0, f"add {name}: species {species(r)}")
        if name == "new":
            check(species(r)[5] == 4 and r[LEVELS + 5] == 5, f"add new: species 4 level 5 (got {species(r)[5]}, {r[LEVELS + 5]})")
        else:
            got = r[PERS + 20:PERS + 24]
            check(got == want[name], f"add {name}: personality {got.hex()} is the source's {want[name].hex()}")


def g_added_only(a, sav0: bytes) -> None:
    """For the retail battle: slot 1 ends with ONE Pokemon that was not there before (Charmander)."""
    d = session(a, "only", sav0)
    d.keys(f"{BOOT},{BASES},DOWN,A,w90" + ",SEL,w60,DOWN,A,w90" * 5 + ",shot:one-left,SEL,w60,DOWN,A,w90,shot:refused,A,w90,"
           "RIGHT,w40,A,w60,DOWN*2,A,w150,RIGHT*3,A,w150,shot:two,LEFT,w40,SEL,w60,DOWN,A,w90,shot:only")
    d.keys(EXIT)
    s = keep(a, d, "added-only")
    check(species(rec(s, 1)) == [4, 0, 0, 0, 0, 0], f"added-only: species {species(rec(s, 1))}")
    check(only_base(diffs(sav0, s), 1), "added-only: nothing outside record 1 / warp / SB2+9")


def g_clear_inside(a, sav0: bytes) -> None:
    d = session(a, "clear", sav0)
    d.keys(f"{BOOT},{BASES},DOWN,SEL,w90,shot:inside-ask,B,w90,shot:inside-back,SEL,w90,A,w90,shot:clear-ask,A,w150,"
           "shot:cleared,A,w90,shot:list-after,B,w90,B,w90,shot:ask,A,w400,shot:saved")
    s = keep(a, d, "clear1")
    r = rec(s, 1)
    check(r[0] == 0 and r[2:9] == b"\xff" * 7, "clear 1: id 0, name 7 x FF")
    check(s is not None and sb1(s)[0x0C:0x14] == struct.pack("<bbbxhh", 0, 36, -1, 40, 12), "clear 1: continue warp = the way out 0.36 (40,12)")
    check(rp.logical(s)[0][9] & 1 == 1 and only_base(diffs(sav0, s), 1), "clear 1: warp armed; nothing else changed")


def g_dim(a, sav0: bytes) -> None:
    sav = rp.sb1_patch(sav0, {SB_BASE + 2 * SB_SIZE: bytes([12])})
    d = session(a, "dim", sav)
    d.keys(f"{BOOT},{BASES},shot:list-dim,DOWN*2,w30,shot:list-dim-sel,A,w90,shot:door")


def chord(d: Cart, second: str) -> None:
    """The undo chord as a thumb does it (dgb_shots y19-s3): SELECT down, then L/R with it, then both up."""
    k = gb_shots.KEY
    d.s.run(170)
    for mask, frames in ((k["SEL"], 8), (k["SEL"] | k[second], gb_shots.HOLD), (k["SEL"], 6), (0, 150)):
        d.s.core.set_keys(raw=mask)
        d.s.run(frames)


def g_undo(a, sav0: bytes) -> None:
    """Slot 1 starts with a free index 5 (patched in), ONE add in one visit, then SELECT+L in the box grid.  The
    history lives on the card, so these two sessions also carry a fresh virtual SD (the save itself stays flash)."""
    free = {SB_BASE + SB_SIZE + SPECIES + 10: b"\0\0", SB_BASE + SB_SIZE + LEVELS + 5: b"\0"}
    sav = rp.sb1_patch(sav0, free)
    add = f"w2000,shot:opened,{BASES},DOWN,A,w90,LEFT,w40,A,w60,DOWN,A,w90,A,w90,B,w90,B,w90,shot:boxes"
    for name in ("undo-control", "undo"):
        card = a.out / f"{name}.img"
        perf_vsd.build_img(gb_shots._vsd_img_bin(), card, {"/PokeDNA/config.cfg": b""})
        gb_shots._DEFAULT_VSD_IMG = card
        d = session(a, name, sav)
        gb_shots._DEFAULT_VSD_IMG = None
        d.keys(add)
        if name == "undo":
            chord(d, "L")
            d.keys("shot:undone")
        d.keys("B,w90,shot:ask,A,w600,shot:saved")
        s = keep(a, d, name)
        d.s.vsd_flush()
        card.unlink()
        df = diffs(sav, s)
        if name == "undo":
            check(not df, f"undo: every logical byte equals the original ({len(df)} differ: {df[:4]})")
        else:
            check(species(rec(s, 1))[5] != 0 and len(df) > 0, f"undo control (no undo): the add is on the flash, {len(df)} bytes")


GROUPS = {"screens": g_screens, "adds": g_adds, "only": g_added_only, "clear": g_clear_inside, "dim": g_dim,
          "undo": g_undo}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--delta", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", choices=sorted(GROUPS))
    a = ap.parse_args()
    gb_shots.load_mgba()
    sav0 = (CORPUS / "Emerald.sav").read_bytes()
    for name in a.only or GROUPS:
        print("==", name)
        GROUPS[name](a, sav0)
    print(f"b566_s1_shots: {bad} CHECK failed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

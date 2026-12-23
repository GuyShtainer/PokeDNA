#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b566_s2b_shots.py -- lane B566-S2b: pick up, move, put away and add secret-base decorations on the map, on the
delta-artless vehicle, with the written flash read back and compared byte by byte.

    python3 tools/b566_s2b_shots.py --delta pokedna-delta-artless.gba --out DIR [--only NAME]...

--delta  `make delta-artless NOPLANT=1`.  Corpus Emerald.sav / Ruby.sav are only read.  DIR must be under tmp/ (game
art).  The groups with an undo history carry a fresh virtual SD.  Exit status 1 when a CHECK fails."""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b509_retail_proofs as rp  # noqa: E402
import gb_shots  # noqa: E402
import perf_vsd  # noqa: E402
from b566_s1_shots import Cart, chord, diffs, only_base, sb1  # noqa: E402
import b566_s1_shots as s1  # noqa: E402
from b566_shots import BOOT, CORPUS, fuse, sheet  # noqa: E402

SB_EM, SB_RS, SB_SIZE, IDS, POS = 0x1A9C, 0x1A08, 160, 0x12, 0x22
VAR_EM, VAR_RS = 0x139C + 0x54 * 2, 0x1340 + 0x54 * 2          # VAR_CURRENT_SECRET_BASE (0x4054)

# From the box grid: START -> MAP -> "view map" (opens where the save stands: a base, slot 1, at 25.6 (2,1)).
TO_MAP = "START,w40,DOWN*16,w40,A,w200,A,w300"
# From there through the region map to Route 119 and in by the player's own door (25.17, cursor 6,9).
TO_OWN = (TO_MAP + ",L,w100,L,w100,L,w100,L,w100,RIGHT*11,DOWN*2,w60,R,w100,R,w100,R,w100,R,w100,RIGHT*14,UP*46,w100,"
          "START,w200")
DESK = "w100,RIGHT*2,UP*6,w40"                                  # 6,9 -> the HEAVY DESK at 8,3 (two dolls on it)
EXIT = "B,w150,B,w150,B,w150,shot:ask,A,w600,shot:saved"        # map (not walked in) -> info -> boxes -> save: yes
EXIT_IN = "B,w150," + EXIT                                      # walked in by a door: one more B, out of the base
# Bag > Decor > Desk > (first) > actions > Put away > entry 16 (the HEAVY DESK) -> the message
BAG_AWAY = ("START,w40,DOWN*7,A,w40,DOWN,A,w90,A,w60,A,w60,DOWN*2,A,w60,DOWN*15,w40,shot:bag-pick,A,w90,"
            "shot:bag-msg,A,w90,B,w60,B,w60,B,w90,shot:bag-back")
DESK_DOLLS = {(3, 8, 3), (96, 8, 2), (89, 9, 2)}
MOVED = {(3, 2, 3), (96, 2, 2), (89, 3, 2)}


def check(ok: bool, what: str) -> None:
    s1.check(ok, what)


def items(sav: bytes, slot: int, base: int = SB_EM) -> set:
    r = sb1(sav)[base + slot * SB_SIZE:base + (slot + 1) * SB_SIZE]
    return {(r[IDS + i], r[POS + i] >> 4, r[POS + i] & 15) for i in range(16) if r[IDS + i]}


def confined(d: list, slot: int, base: int = SB_EM) -> bool:
    """Every changed byte is in that record's decoration ids / positions."""
    lo = base + slot * SB_SIZE
    return all(b == "SB1" and lo + IDS <= o < lo + POS + 16 for b, o, _p, _q in d)


def session(a, name: str, sav: bytes, game: str = "Emerald") -> Cart:
    img = fuse(a.delta.resolve(), game, sav, a.out / "img", name)
    d = Cart(img, a.out / name, "")
    d.blank = d.flash()
    return d


def unwritten(d: Cart) -> bool:
    """The exit save never ran: the flash chip is what it was when the session began (PokeDNA reads the fused save
    until something writes)."""
    return d.flash() == d.blank


def card_session(a, name: str, sav: bytes) -> Cart:
    """The same with a fresh virtual SD beside the flash save, so the undo history exists."""
    card = a.out / f"{name}.img"
    perf_vsd.build_img(gb_shots._vsd_img_bin(), card, {"/PokeDNA/config.cfg": b""})
    gb_shots._DEFAULT_VSD_IMG = card
    d = session(a, name, sav)
    gb_shots._DEFAULT_VSD_IMG = None
    d.card = card
    return d


def shots_of(d: Cart) -> list:
    return [(p, f"{d.out.name}: {p.stem}") for p in sorted(d.out.glob("*.png"), key=lambda p: p.stat().st_mtime)]


def settle_frame(frames: list) -> int:
    """First frame from which the picture is, to the pixel, the one the film ends on (1 = the first frame)."""
    last = frames[-1].tobytes()
    i = len(frames) - 1
    while i > 0 and frames[i - 1].tobytes() == last:
        i -= 1
    return i + 1


def g_time(a, sav: bytes) -> None:
    d = session(a, "time", sav)
    d.keys(f"{BOOT},{TO_OWN},{DESK}")
    for name, key, then in (("pick", "A", "LEFT*6,w60"), ("drop", "A", "w10")):
        n = settle_frame(d.film(key, 90, name))
        d.keys(f"shot:{name}ed,{then}")
        check(n <= 60, f"time: {name} settles {n} frames after the key press (limit 60)")


def g_own(a, sav: bytes) -> None:
    d = session(a, "own", sav)
    d.keys(f"{BOOT},{TO_OWN},w60,shot:in,{DESK},shot:hover,A,w100,shot:held-fits,LEFT,w40,shot:held-taken,"
           "LEFT*2,DOWN*4,w60,shot:held-57,RIGHT*2,DOWN,w60,shot:held-78,LEFT*5,UP*5,w60,shot:held-23,A,w120,shot:dropped")
    d.keys(EXIT_IN)
    out = d.flash()
    df = diffs(sav, out)
    check(df and confined(df, 0), f"own move: {len(df)} changed bytes, all in record 0 ids/positions")
    check(items(sav, 0) - items(out, 0) == DESK_DOLLS and items(out, 0) - items(sav, 0) == MOVED,
          f"own move: desk and both dolls shifted: {sorted(items(out, 0) - items(sav, 0))}")


def g_cancel(a, sav: bytes) -> None:
    d = session(a, "cancel", sav)
    d.keys(f"{BOOT},{TO_OWN},{DESK},A,w100,LEFT*6,w60,shot:held,B,w120,shot:put-back")
    d.keys("B,w150,B,w150,B,w150,shot:boxes,B,w150,shot:after-exit")
    check(unwritten(d), "cancel: B puts it back and nothing is saved (flash never written)")


def g_add(a, sav: bytes) -> None:
    d = session(a, "add", sav)
    d.keys(f"{BOOT},{TO_OWN},{DESK},A,w100,SEL,w120,shot:put-away,LEFT*6,w60,shot:free,A,w200,shot:cats,A,w120,"
           "shot:desks,A,w300,shot:new-held,A,w120,shot:added")
    d.keys(EXIT_IN)
    out = d.flash()
    df = diffs(sav, out)
    check(df and confined(df, 0), f"own add: {len(df)} changed bytes, all in record 0 (inventory untouched)")
    check(items(sav, 0) - items(out, 0) == DESK_DOLLS and items(out, 0) - items(sav, 0) == {(1, 2, 3)},
          f"own add: desk + dolls gone, SMALL DESK at 2,3: {sorted(items(out, 0) - items(sav, 0))}")


def armed(out: bytes, num: int, x: int, y: int, var_redraw: int) -> bool:
    b = sb1(out)
    return (b[0x0C:0x14] == struct.pack("<bbbxhh", 25, num, -1, x, y) and rp.logical(out)[0][9] & 1 == 1
            and b[var_redraw:var_redraw + 2] == b"\0\0")


def g_home(a, sav: bytes) -> None:
    """The save stands in slot 1's base (25.6 at 2,1): a friend's, so the picker has no counts."""
    d = session(a, "home", sav)
    d.keys(f"{BOOT},{TO_MAP},shot:home,DOWN*3,w40,shot:hover,A,w100,UP,w60,shot:on-me-tent,B,w120,shot:back,A,w100,"
           "SEL,w120,shot:put-away,A,w200,shot:cats-friend,DOWN,A,w120,shot:chairs-friend,A,w300,shot:chair-held,"
           "UP*2,w60,shot:on-me,RIGHT,w60,shot:on-trainer,B,w120,shot:cancelled")
    d.keys(EXIT)
    out = d.flash()
    df = diffs(sav, out)
    check(df and only_base(df, 1), f"home: {len(df)} changed bytes, all in record 1 / warp / SB2+9 / redraw var")
    check(items(sav, 1) - items(out, 1) == {(31, 2, 4)} and not items(out, 1) - items(sav, 1),
          f"home: exactly the RED TENT went ({sorted(items(sav, 1) - items(out, 1))})")
    check(armed(out, 6, 2, 1, 0x14AE), "home: Continue armed to 25.6 (2,1) and the redraw var is 0")


def g_window(a, sav: bytes) -> None:
    """For the retail walk (row 20): in the player's own window of the base the save stands in, the RED TENT goes and
    the one-tile mat at 1,8 moves up to 2,3; the SURF MAT is offered over the player's tile and refused.  The written save
    is DIR/saves/window.sav; the frame `final` is the room as PokeDNA draws it."""
    d = session(a, "window", sav)
    d.keys(f"{BOOT},{TO_MAP},shot:before,DOWN*3,w40,A,w100,SEL,w120,DOWN*3,w60,shot:hover-surf,A,w100,UP*4,w60,"
           "shot:surf-over-me,B,w120,LEFT,DOWN*5,w60,shot:hover-18,A,w100,RIGHT,UP*5,w60,shot:held-23,A,w120,shot:moved,"
           "UP*3,w60,shot:final")
    d.keys(EXIT)
    out = s1.keep(a, d, "window")
    gone, new = items(sav, 1) - items(out, 1), items(out, 1) - items(sav, 1)
    moved = [g for g in gone if g[1:] == (1, 8)]
    check(len(gone) == 2 and (31, 2, 4) in gone and len(moved) == 1 and new == {(moved[0][0], 2, 3)},
          f"window: tent away, the 1,8 item now at 2,3: gone {sorted(gone)} new {sorted(new)}")
    check(only_base(diffs(sav, out), 1) and armed(out, 6, 2, 1, 0x14AE),
          "window: only record 1 / warp / SB2+9 / redraw var, and Continue armed where the save stands")


def g_friend(a, sav0: bytes) -> None:
    """Slot 2 (id 183), room 25.16 17x8, the save patched to stand in it: panel and back keeps the base."""
    sav = rp.show_at(rp.sb1_patch(sav0, {VAR_EM: b"\x02\0"}), 25, 16, 2, 6)
    d = session(a, "friend", sav)
    d.keys(f"{BOOT},{TO_MAP},w60,shot:at-me,START,w900,shot:panel,B,w400,shot:panel-back,UP*2,LEFT,w60,shot:hover,A,w100,SEL,w120,shot:put-away,A,w200,shot:cats,B,w200,shot:cats-back")
    d.keys(EXIT)
    out = d.flash()
    df = diffs(sav, out)
    check(df and only_base(df, 2), f"friend: {len(df)} changed bytes, all in record 2 / warp / SB2+9 / redraw var")
    gone, new = items(sav, 2) - items(out, 2), items(out, 2) - items(sav, 2)
    check(len(gone) == 1 and not new and (22, 1, 4) in gone, f"friend: one item (22 at 1,4) put away: {gone} {new}")


def g_ro(a, sav0: bytes) -> None:
    """Every sector counter of the shown slot one higher: PokeDNA opens the save read-only (counter parity)."""
    buf = bytearray(sav0)
    for sec in rp.active_slot(sav0).values():
        at = sec * rp.SECT + 0xFFC
        buf[at:at + 4] = struct.pack("<I", struct.unpack_from("<I", buf, at)[0] + 1)
    sav = bytes(buf)
    d = session(a, "ro", sav)
    d.keys(f"{BOOT},shot:boot,{TO_MAP},shot:home,DOWN*3,w40,shot:hover,A,w150,shot:a-item,A,w100,UP*2,w40,A,w150,"
           "shot:a-free,A,w100")
    check(unwritten(d), "read-only: nothing written")


def g_ruby(a, _sav: bytes) -> None:
    sav0 = (CORPUS / "Ruby.sav").read_bytes()
    sav = rp.show_at(rp.sb1_patch(sav0, {VAR_RS: b"\x13\0"}), 25, 17, 5, 8)
    d = session(a, "ruby", sav, "Ruby")
    d.keys(f"{BOOT},{TO_MAP},shot:room,LEFT*2,w60,shot:at-desk,A,w200,shot:cats,A,w120,shot:desks,A,w300,shot:held,A,w120,shot:placed")
    d.keys(EXIT)
    out = d.flash()
    df = diffs(sav, out)
    lo = SB_RS + 19 * SB_SIZE
    check(df and all((b == "SB1" and (lo <= o < lo + SB_SIZE or 0x0C <= o < 0x14 or o in (0x1452, 0x1453)))
                     or (b == "SB2" and o == 9) for b, o, _p, _q in df),
          f"ruby: {len(df)} changed bytes, all in record 19 / warp / SB2+9 / redraw var")
    r = sb1(out)[lo:lo + SB_SIZE]
    check(r[IDS] == 1 and r[POS] == 0x38, f"ruby: SB1+0x{lo + IDS:X} = {r[IDS]}, SB1+0x{lo + POS:X} = 0x{r[POS]:02X}")


def g_dolls(a, sav: bytes) -> None:
    d = session(a, "dolls", sav)
    d.keys(f"{BOOT},{BAG_AWAY}")
    d.keys("B,w150,shot:ask,A,w600,shot:saved")
    out = d.flash()
    df = diffs(sav, out)
    check(df and confined(df, 0), f"bag put away: {len(df)} changed bytes, all in record 0 (inventory untouched)")
    check(items(sav, 0) - items(out, 0) == DESK_DOLLS and not items(out, 0) - items(sav, 0),
          "bag put away: the desk and both dolls went")


def _undo_run(a, name: str, sav: bytes, save: bool, undo: int) -> tuple:
    """Bag > Decor puts the desk away, the map places it elsewhere; then `undo` undos; then save yes / no."""
    d = card_session(a, name, sav)
    d.keys(f"w2000,{BAG_AWAY},{TO_OWN},w60,RIGHT*2,UP*6,LEFT*6,w60,A,w200,A,w120,DOWN,w30,shot:desks,A,w300,"
           "shot:held,A,w120,shot:placed,B,w150,B,w150,B,w150,shot:boxes")
    if save:
        d.keys("shot:before-undo")
        for i in range(undo):
            chord(d, "L")
            d.keys(f"shot:undo{i + 1}")
        d.keys("B,w150,shot:ask,A,w600,shot:saved")
    else:
        d.keys("B,w150,shot:ask,B,w600,shot:discarded")
    out, clean = d.flash(), unwritten(d)
    d.s.vsd_flush()
    d.card.unlink()
    return out, clean


def g_undo(a, sav: bytes) -> None:
    out, _ = _undo_run(a, "undo-control", sav, True, 0)
    check(items(out, 0) - items(sav, 0) == {(3, 2, 3)} and items(sav, 0) - items(out, 0) == DESK_DOLLS,
          f"undo control (no undo): the desk is at 2,3 on the flash: {sorted(items(out, 0) - items(sav, 0))}")
    df = diffs(sav, _undo_run(a, "undo", sav, True, 2)[0])
    check(not df, f"undo twice: every logical byte equals the original ({len(df)} differ: {df[:4]})")


def g_discard(a, sav: bytes) -> None:
    _out, clean = _undo_run(a, "discard", sav, False, 0)
    check(clean, "discard: leaving without saving writes nothing to the flash")


def g_mapchanges(a, sav: bytes) -> None:
    """A moved desk (with its dolls) and one hidden item switched in the same map visit: ONE step, one undo."""
    for name, undo in (("changes-control", False), ("changes", True)):
        d = card_session(a, name, sav)
        d.keys(f"w2000,{TO_OWN},{DESK},A,w100,LEFT*6,w60,A,w120,shot:dropped,B,w200,LEFT*3,w60,START,w300,"
               f"{HIDDEN},w100,shot:hidden-list,A,w150,shot:hidden-flipped,B,w300,B,w150,B,w150,shot:boxes")
        if undo:
            chord(d, "L")
            d.keys("shot:undone")
        d.keys("B,w150,shot:ask,A,w600,shot:saved")
        out = d.flash()
        d.s.vsd_flush()
        d.card.unlink()
        df = diffs(sav, out)
        if undo:
            check(not df, f"one undo: the desk AND the hidden item are back ({len(df)} bytes differ: {df[:4]})")
        else:
            flags = [x for x in df if x[0] == "SB1" and 0x1270 <= x[1] < 0x139C]
            check(items(out, 0) - items(sav, 0) == MOVED and len(flags) == 1,
                  f"changes control: desk moved and one flag byte changed ({len(flags)} flag bytes)")


HIDDEN = "RIGHT,w100,RIGHT,w100,RIGHT,w100,RIGHT,w100,RIGHT"           # panel: from PEOPLE (4/8) on to the hidden items

GROUPS = {"time": g_time, "own": g_own, "cancel": g_cancel, "add": g_add, "home": g_home, "friend": g_friend,
          "window": g_window, "ro": g_ro, "ruby": g_ruby, "dolls": g_dolls, "undo": g_undo, "discard": g_discard,
          "mapchanges": g_mapchanges}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--delta", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", choices=sorted(GROUPS))
    a = ap.parse_args()
    gb_shots.load_mgba()
    sav0 = (CORPUS / "Emerald.sav").read_bytes()
    for name in a.only or GROUPS:
        print("==", name, flush=True)
        GROUPS[name](a, sav0)
    for name in a.only or GROUPS:
        cells = [(p, p.stem) for p in sorted(a.out.glob(f"{name}*/*.png"), key=lambda p: p.stat().st_mtime)
                 if p.parent.name != "img"]
        if cells:
            sheet(cells, a.out / "sheets" / f"{name}.png", cols=4, scale=2)
    print(f"b566_s2b_shots: {s1.bad} CHECK failed")
    return 1 if s1.bad else 0


if __name__ == "__main__":
    sys.exit(main())

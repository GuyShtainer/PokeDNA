#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b566_s3_shots.py -- lane B566-S3: move the own secret base from the map, on the delta-artless vehicle, with the
written flash read back and compared byte by byte.

    python3 tools/b566_s3_shots.py --delta pokedna-delta-artless.gba --out DIR [--only NAME]... [--states]

--delta   `make delta-artless NOPLANT=1`.  Corpus saves are only read.  DIR must be under tmp/ (game art).
--states  also write the screens reached into states/secretbase/ (with a MAP.md row each).
The groups `new` and `old` start from saves the retail Emerald ROM itself wrote at the tile (DIR/game/, made on the
first run); the moved saves the retail walk needs are written to DIR/saves/.  Exit status 1 when a CHECK fails."""
from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b509_retail_proofs as rp  # noqa: E402
import gb_shots  # noqa: E402
import pdna_states  # noqa: E402
from b566_s1_shots import diffs, sb1  # noqa: E402
import b566_s1_shots as s1  # noqa: E402
from b566_s2b_shots import (DESK, DESK_DOLLS, MOVED, SB_EM, SB_RS, SB_SIZE, IDS, POS, TO_MAP, TO_OWN, EXIT_IN,  # noqa: E402
                            card_session, check, confined, items, session, unwritten)
from b566_shots import BOOT, CORPUS, sheet  # noqa: E402

VAR_OWN_EM, VAR_BASE_EM, DYN = 0x13E8, 0x139C + 0x54 * 2, 0x14     # VarSet 0x4026, 0x4054, dynamicWarp
TO_REGION = "L,w100,L,w100,L,w100,L,w200"
# Region map: Route 119 is three right and one down of Route 111; R*4 goes in.
R111_TO_119, R119_TO_111 = "RIGHT*3,DOWN,w60", "UP,LEFT*3,w60"
ROOM_TO_111 = "RIGHT*8,DOWN,w60"                 # from a room the region cursor starts off the map
IN = "R,w100,R,w100,R,w100,R,w200"
OLD_TO_164 = "LEFT*6,UP*51"          # Route 111 is entered at (20,70); the vacant entrance is (14,19)
EXIT = "B,w150,B,w150,B,w150,shot:save-ask,A,w600,shot:saved"
# From a game-written save (the character stands on the tile): retail Emerald, Continue, SAVE.
GAME_SAVE = ("w1200,START,w200,START,w200,A,w300,A,w500,B,w60,B,w200,START,w40,DOWN*5,A,w200,A,w200,A,w200,A,w700,"
             "B,w60,B,w60")
TILES = {"old": (0, 34, 34, 25), "new": (0, 26, 14, 20)}


def game_save(a, name: str) -> bytes:
    """DIR/game/<name>.sav: the save the retail game writes standing on TILES[name] (Continue restores the window the
    GAME saved, so a patched continue warp alone would draw the old doors)."""
    out = a.out / "game"
    sav = out / f"{name}.sav"
    if not sav.exists():
        out.mkdir(parents=True, exist_ok=True)
        src = out / f"{name}_in.sav"
        src.write_bytes(rp.warp_to((CORPUS / "Emerald.sav").read_bytes(), *TILES[name]))
        subprocess.run([sys.executable, str(HERE / "b566_retail.py"), str(CORPUS / "Emerald.gba"), str(src), str(out),
                        f"{GAME_SAVE},s{name},x{name}"], check=True, stdout=subprocess.DEVNULL)
        src.unlink()
    return sav.read_bytes()


def keep_state(a, d, name: str, what: str, recipe: str) -> None:
    """The screen `d` is on -> states/secretbase/<name>.state with its MAP.md row."""
    if not a.states:
        return
    image = d.image
    pdna_states.atomic_write(pdna_states.state_path("secretbase", name), bytes(d.s.core.save_raw_state()))
    kept = pdna_states.states_root() / "images" / f"delta-artless-b566s3-{pdna_states.git_sha()}.gba"
    if not kept.exists():
        kept.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(a.delta, kept)
    d.frame().save(pdna_states.state_dir("secretbase") / f"{name}.png")
    pdna_states.write_map_row("secretbase", {
        "name": name, "what it shows": what, "kind": "own-rom", "fits": pdna_states.fingerprint("own-rom", image),
        "recipe": f"states/images/{kept.name} fused (b566_shots.fuse) with {recipe}", "mGBA": pdna_states.mgba_version(),
        "made": "2026-12-24"})


def start(a, name: str, sav: bytes, game: str = "Emerald", card: bool = False):
    d = card_session(a, name, sav) if card else session(a, name, sav, game)
    d.image = a.out / "img" / f"{name}.gba"
    return d


def mapsec_of_record(sav: bytes, off: int = VAR_OWN_EM) -> int:
    return struct.unpack_from("<H", sb1(sav), off)[0]


def moved_bytes(sav: bytes, out: bytes, new_id: int, mapsec: int, same_room: bool, warp: tuple | None,
                label: str) -> None:
    """The flash against step 1's list (id, var 0x4026, the decorations unless same room) plus the continue warp."""
    want1 = bytearray(sb1(sav))
    want1[SB_EM] = new_id
    if not same_room:
        want1[SB_EM + IDS:SB_EM + POS + 16] = bytes(32)
    struct.pack_into("<H", want1, VAR_OWN_EM, mapsec)
    want2 = bytearray(rp.logical(sav)[0])
    if warp:
        want1[0x0C:0x14] = struct.pack("<bbbxhh", warp[0], warp[1], -1, warp[2], warp[3])
        want2[9] |= 1
    got1, got2 = sb1(out), rp.logical(out)[0]
    bad1 = [f"0x{i:X}: {got1[i]:02X} want {want1[i]:02X}" for i in range(len(want1)) if got1[i] != want1[i]]
    bad2 = [f"0x{i:X}: {got2[i]:02X} want {want2[i]:02X}" for i in range(len(want2)) if got2[i] != want2[i]]
    pc = [x for x in diffs(sav, out) if x[0] == "PC"]
    df = diffs(sav, out)
    check(not bad1 and not bad2 and not pc,
          f"{label}: {len(df)} changed bytes = id {new_id}, var 0x4026 = {mapsec}, "
          f"{'decorations kept' if same_room else '32 decoration bytes zero'}, "
          f"{'continue warp ' + str(warp) if warp else 'no warp'} (SB1 off {bad1[:4]}, SB2 off {bad2[:4]}, PC {len(pc)})")


def keep_save(a, out: bytes, name: str) -> None:
    (a.out / "saves").mkdir(parents=True, exist_ok=True)
    (a.out / "saves" / f"{name}.sav").write_bytes(out)


def g_new(a) -> None:
    """Row 22 A / row 23: the game-written save below the new door, 221 -> 164."""
    sav = game_save(a, "new")
    d = start(a, "new", sav)
    rc = "game/new.sav (tools/b566_s3_shots.py game_save): w120,A,w200,START,w40,DOWN*16,w40,A,w200,A,w300"
    d.keys(f"{BOOT},{TO_MAP},shot:open,UP,w60,shot:hud-vacant")
    keep_state(a, d, "move-hud", "vacant entrance 0.26 (14,19), HUD offers START move base here", f"{rc},UP,w60")
    d.keys("START,w120,shot:ask-bag")
    keep_state(a, d, "move-ask", "Move your base here? with the two bag lines", f"{rc},UP,w60,START,w120")
    d.keys("B,w120,shot:ask-back,START,w120,A,w300,shot:moved")
    keep_state(a, d, "move-done", "MOVED / Kept until you save", f"{rc},UP,w60,START,w120,B,w120,START,w120,A,w300")
    d.keys("A,w200,shot:new-door-hover,LEFT*3,w60,shot:new-door,RIGHT*3,w60,START,w300,shot:new-room,B,w200,shot:out")
    d.keys(f"{TO_REGION},{R111_TO_119},{IN},RIGHT*14,UP*46,w100,shot:old-door-hover,LEFT*3,w60,shot:old-door")
    d.keys(EXIT)
    out = d.flash()
    keep_save(a, out, "row23-new")
    moved_bytes(sav, out, 164, 26, False, (0, 26, 14, 20), "A/new")


def g_old(a) -> None:
    """Row 23: the game-written save below the OLD door, the same move."""
    sav = game_save(a, "old")
    d = start(a, "old", sav)
    d.keys(f"{BOOT},{TO_MAP},shot:open,{TO_REGION},{R119_TO_111},{IN},shot:r111")
    d.keys(OLD_TO_164 + ",w60,shot:hud-vacant,START,w120,shot:ask,A,w300,shot:moved,A,w200,B,w150,shot:info")
    d.keys("B,w150,B,w150,shot:save-ask,A,w600,shot:saved")
    out = d.flash()
    keep_save(a, out, "row23-old")
    moved_bytes(sav, out, 164, 26, False, (0, 34, 34, 25), "old")


def g_undo(a) -> None:
    """A with a card: move, save, then undo and save again."""
    sav = game_save(a, "new")
    d = start(a, "undo", sav, card=True)
    d.keys(f"w2000,{TO_MAP},UP,w60,START,w200,A,w400,A,w300,B,w300,B,w300,B,w300,shot:save-ask,A,w900,shot:saved,A,w400,shot:boxes")
    first = d.flash()
    moved_bytes(sav, first, 164, 26, False, (0, 26, 14, 20), "undo: the first save")
    s1.chord(d, "L")
    d.keys("w300,shot:undone,B,w300,shot:save-ask2,A,w900,shot:saved2")
    out = d.flash()
    d.s.vsd_flush()
    d.card.unlink()
    df = diffs(sav, out)
    check(not df, f"undo after the save: every logical byte equals the original ({len(df)} differ: {df[:4]})")


def g_same(a) -> None:
    """Row 22 B: id 222 shares the room; the furniture stays and is shown inside the new door."""
    sav = rp.show_at((CORPUS / "Emerald.sav").read_bytes(), 0, 35, 26, 11)
    d = start(a, "same", sav)
    d.keys(f"{BOOT},{TO_MAP},shot:open,UP,w60,shot:hud-vacant,START,w120,shot:ask-same")
    keep_state(a, d, "move-ask-same", "Move your base here? with Same room: they stay",
               "corpus Emerald.sav show_at 0.35 (26,11): w120,A,w200,START,w40,DOWN*16,w40,A,w200,A,w300,UP,w60,START,w120")
    d.keys("A,w300,shot:moved,A,w200,shot:hover-named,START,w300,shot:room,B,w200")
    d.keys(EXIT)
    out = d.flash()
    moved_bytes(sav, out, 222, 35, True, (0, 35, 26, 11), "B/same")


def inside_save(dyn: tuple) -> bytes:
    sav = (CORPUS / "Emerald.sav").read_bytes()
    sav = rp.sb1_patch(sav, {VAR_BASE_EM: b"\0\0", DYN: struct.pack("<bbbxhh", dyn[0], dyn[1], -1, dyn[2], dyn[3])})
    return rp.show_at(sav, 25, 17, 6, 9)


def g_inside(a) -> None:
    """Row 22 C: standing inside the own base."""
    sav = inside_save((0, 34, 34, 25))
    d = start(a, "inside", sav)
    d.keys(f"{BOOT},{TO_MAP},shot:open,{TO_REGION},{ROOM_TO_111},{IN},{OLD_TO_164},w60,shot:hud,START,w120,shot:ask-in")
    keep_state(a, d, "move-ask-inside", "the inside words (standing in the own base): A go on, B back",
               "corpus Emerald.sav var 0x4054=0, show_at 25.17 (6,9), SB1+0x14=0.34 (34,25): see tools/b566_s3_shots.py g_inside")
    d.keys("B,w120,shot:back,START,w120,A,w120,shot:ask-bag,A,w300,shot:moved,A,w200,SEL,w200,shot:select-home")
    d.keys(EXIT)
    out = d.flash()
    moved_bytes(sav, out, 164, 26, False, (0, 34, 34, 25), "C/inside")


def g_stuck(a) -> None:
    """Row 22 D: the way out stored on the way in is not an entrance map."""
    sav = inside_save((1, 0, 3, 3))
    d = start(a, "stuck", sav)
    d.keys(f"{BOOT},{TO_MAP},{TO_REGION},{ROOM_TO_111},{IN},{OLD_TO_164},w60,START,w120,shot:leave-first")
    keep_state(a, d, "move-leave-first", "Leave it in the game first. (inside, no way out on an entrance map)",
               "corpus Emerald.sav var 0x4054=0, show_at 25.17, SB1+0x14=1.0: see tools/b566_s3_shots.py g_stuck")
    d.keys("A,w120,shot:back,B,w150,B,w150,B,w150,shot:boxes-exit")
    check(unwritten(d), "D: nothing written")


def g_none(a) -> None:
    """Row 22 E: Sapphire has no base."""
    sav = rp.show_at((CORPUS / "Sapphire.sav").read_bytes(), 0, 26, 14, 20)
    d = start(a, "none", sav, "Sapphire")
    d.keys(f"{BOOT},{TO_MAP},shot:open,UP,w60,shot:hud,START,w120,shot:no-base")
    keep_state(a, d, "move-no-base", "Sapphire: no base yet",
               "corpus Sapphire.sav show_at 0.26 (14,20) (fuse as Sapphire): w120,A,w200,START,w40,DOWN*16,w40,A,w200,A,w300,UP,w60,START,w120")
    d.keys("A,w120,shot:back")
    check(unwritten(d), "E: nothing written")


# Bag > Decor: add the RED PLANT (19, the first plant) and the SOLID BOARD (33, ninth ornament), then back to the boxes.
BAG_ADD = ("START,w40,DOWN*7,A,w40,DOWN,A,w90,DOWN*2,A,w60,A,w60,A,w90,A,w90,shot:added-plant,B,w90,DOWN,A,w60,A,w60,"
           "A,w90,DOWN*8,A,w90,shot:added-board,B,w90,B,w90")
# (name, cursor keys from the previous spot, picker keys): desk 3 at (4,11), WAILMER DOLL 117 at (5,10), plant 19 at
# (2,8), board 33 at (6,6).  Room 25.18 opens with the cursor on (2,12).
# (name, cursor to an empty tile, A > category > item, carry to its tile). A doll goes on the desk the way it
# was picked up: held from an empty tile, since A on the desk would lift the desk instead.
PLACE = (("desk", "RIGHT*2,UP", "A,w200,A,w120,DOWN*2,A,w200", "w10"),
         ("doll", "LEFT*2,UP", "A,w200,DOWN*6,A,w120,DOWN*40,A,w200", "RIGHT*3"),
         ("plant", "LEFT*3,UP*2", "A,w200,DOWN*2,A,w120,A,w200", "w10"),
         ("board", "RIGHT*4,UP*2", "A,w200,DOWN*3,A,w120,DOWN*6,A,w200", "w10"))
PLACED = {(3, 4, 11), (117, 5, 10), (19, 2, 8), (33, 6, 6)}


def g_row24(a) -> None:
    """Row 24: move to id 33 (room 25.18), place the four classes no corpus save has, put the character below the door."""
    sav = game_save(a, "new")
    d = start(a, "row24", sav)
    d.keys(f"{BOOT},{BAG_ADD},{TO_MAP},RIGHT*13,DOWN*7,w60,shot:hud-33,START,w100,shot:ask,A,w300,A,w200,START,w300,"
           "shot:room-empty")
    for name, move, pick, carry in PLACE:
        d.keys(f"{move},w60,{pick},{carry},w60,shot:{name}-held,A,w120,shot:{name}-placed")
    d.keys("B,w200,shot:route,SEL,w120,shot:home,A,w120,shot:grabbed,RIGHT*13,DOWN*8,w60,shot:carried,A,w200,"
           "shot:drop-ask,A,w200,shot:dropped,A,w200,shot:after-ok")
    d.keys(EXIT)
    out = d.flash()
    keep_save(a, out, "row24")
    got = items(out, 0)
    check(got == PLACED, f"row24: record 0 holds exactly desk 3, doll 117, plant 19, board 33 at their tiles: {sorted(got)}")
    b = sb1(out)
    check(b[SB_EM] == 33 and b[0x0C:0x14] == struct.pack("<bbbxhh", 0, 26, -1, 27, 28) and rp.logical(out)[0][9] & 1 == 1,
          f"row24: id {b[SB_EM]}, continue warp {struct.unpack_from('<bbbxhh', b, 0x0C)} armed")


def g_desk(a) -> None:
    """Step 0's frames: the lifted HEAVY DESK drawn where it fits, not where it does not."""
    sav = (CORPUS / "Emerald.sav").read_bytes()
    d = start(a, "desk", sav)
    d.keys(f"{BOOT},{TO_OWN},{DESK},L,w100,A,w100,shot:held-half,LEFT,w60,shot:held-half-no-fit,"
           "B,w100,shot:half-put-back,LEFT*20,UP*20,R,w100,RIGHT*8,DOWN*3,w60,A,w100,shot:held-own-tile,LEFT,w60,shot:held-no-fit,LEFT*2,DOWN*4,w60,"
           "shot:held-not-floor,RIGHT*2,DOWN,w60,shot:held-pc,LEFT*5,UP*5,w60,shot:held-23,A,w120,shot:dropped")
    d.keys(EXIT_IN)
    out = d.flash()
    df = diffs(sav, out)
    check(df and confined(df, 0), f"desk: {len(df)} changed bytes, all in record 0 ids/positions")
    check(items(sav, 0) - items(out, 0) == DESK_DOLLS and items(out, 0) - items(sav, 0) == MOVED,
          f"desk: desk and both dolls at 2,3: {sorted(items(out, 0) - items(sav, 0))}")


GROUPS = {"new": g_new, "old": g_old, "undo": g_undo, "same": g_same, "inside": g_inside, "stuck": g_stuck,
          "none": g_none, "desk": g_desk, "row24": g_row24}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--delta", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", choices=sorted(GROUPS))
    ap.add_argument("--states", action="store_true")
    a = ap.parse_args()
    gb_shots.load_mgba()
    for name in a.only or GROUPS:
        print("==", name, flush=True)
        shutil.rmtree(a.out / name, ignore_errors=True)
        GROUPS[name](a)
    for name in a.only or GROUPS:
        cells = [(p, p.stem) for p in sorted((a.out / name).glob("*.png"), key=lambda p: p.stat().st_mtime)]
        if cells:
            sheet(cells, a.out / "sheets" / f"{name}.png", cols=4, scale=2)
    print(f"b566_s3_shots: {s1.bad} CHECK failed")
    return 1 if s1.bad else 0


if __name__ == "__main__":
    sys.exit(main())

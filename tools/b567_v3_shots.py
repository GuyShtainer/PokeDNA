#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b567_v3_shots.py -- lane B567-V3: the Gen 3 screens the first visual sweep did not reach (measure only).

    python3 tools/b567_v3_shots.py tour --delta D.gba --game Emerald [--plant] --out DIR --tour NAME=KEYS ...
    python3 tools/b567_v3_shots.py card --vehicle V.gba --out DIR [--plant] [--from IMG] [--keep] --tour NAME=KEYS ...
    python3 tools/b567_v3_shots.py find --game FireRed                 # box / slot / species of a save
    python3 tools/b567_v3_shots.py sheet --out S.png [--cols N] PNG...

KEYS is b566_shots' language (A, DOWN*3, w90, shot:name, film:KEY:N:name). `tour` boots each NAME fresh on the fused
delta image; `card` does the same on the virtual SD (V = tools/b548c_vsd_vehicle.patch build). --plant patches the
Emerald save in a scratch copy with the longest names and largest numbers; the corpus save is never written.
"""
from __future__ import annotations

import argparse
import shutil
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b566_shots as base  # noqa: E402

rp = base.rp
CHUNK = 3968
W7 = bytes([0xD1] * 7)                    # "WWWWWWW"
BIG_EXP = 1_640_000                       # past level 100 on every growth curve


def patch(sav: bytes, sid0: int, edits: dict) -> bytes:
    """{offset in the block that starts at section sid0: bytes} into the active slot, checksums fixed."""
    buf, where, touched = bytearray(sav), rp.active_slot(sav), set()
    for off, data in edits.items():
        for i, value in enumerate(data):
            sid = sid0 + (off + i) // CHUNK
            buf[where[sid] * rp.SECT + (off + i) % CHUNK] = value
            touched.add(sid)
    for sid in touched:
        rp.fix_sector(buf, where[sid], sid)
    return bytes(buf)


def block(sav: bytes, sid0: int, count: int) -> bytes:
    """The data bytes of `count` sections from sid0."""
    lg = rp.logical(sav)
    return b"".join(lg[i][:CHUNK] for i in range(sid0, sid0 + count))


def order(pid: int) -> list:
    """Byte offsets of the G, A, E, M substructures for this personality."""
    return [base.PERMS[pid % 24].index(c) * 12 for c in "GAEM"]


def decrypt(rec: bytes) -> bytearray:
    pid, ot = struct.unpack_from("<II", rec, 0)
    return bytearray(b"".join(struct.pack("<I", x ^ pid ^ ot) for x in struct.unpack_from("<12I", rec, 32)))


def widest(rec: bytes) -> bytes:
    """The 80-byte record with the widest names and the largest box values."""
    r = bytearray(rec[:80])
    pid, ot = struct.unpack_from("<II", r, 0)
    d = decrypt(r)
    g, at, ev, mi = order(pid)
    struct.pack_into("<H", d, g + 2, 188)                                # SILVERPOWDER
    struct.pack_into("<I", d, g + 4, BIG_EXP)
    struct.pack_into("<4H4B", d, at, 9, 120, 225, 245, 24, 8, 32, 8)     # the four 12-letter moves
    d[ev:ev + 12] = bytes([85] * 6 + [255] * 6)
    d[mi + 1] = 69                                                       # UNDERWATER SEAFLOOR CAVERN
    r[8:18] = bytes([0xD1] * 10)
    r[20:27] = W7
    struct.pack_into("<H", r, 28, sum(struct.unpack("<24H", d)) & 0xFFFF)
    r[32:] = b"".join(struct.pack("<I", x ^ pid ^ ot) for x in struct.unpack("<12I", bytes(d)))
    return bytes(r)


def planted(sav: bytes) -> bytes:
    """Emerald only: longest names (mon, trainer, box, item, move, place) and largest numbers."""
    sb2, sb1, pc = block(sav, 0, 1), block(sav, 1, 4), block(sav, 5, 9)
    key = struct.unpack_from("<I", sb2, 0xAC)[0]
    low = key & 0xFFFF
    name = W7 + b"\xff"
    two = {0x00: name, 0x0A: struct.pack("<HH", 65535, 65535), 0x0E: struct.pack("<HBB", 999, 59, 59),
           0x1F4: struct.pack("<I", 99999 ^ key), 0xEBA: struct.pack("<H", 9999)}
    one = {0x490: struct.pack("<I", 999999 ^ key), 0x494: struct.pack("<H", 9999 ^ low)}
    for i in range(64):                                                  # the game caps a stat at 0xFFFFFF
        one[0x159C + 4 * i] = struct.pack("<I", 0xFFFFFF ^ key)
    one[0x159C + 4] = struct.pack("<I", (999 << 16 | 59 << 8 | 59) ^ key)  # first Hall of Fame: 999:59:59
    for i in range(50):                                                  # PC items: plain quantities
        one[0x498 + 4 * i] = struct.pack("<HH", 188 if i == 0 else 13 + i % 30, 999)
    for off, ids in ((0x560, [188] + list(range(13, 42))), (0x650, list(range(1, 13))),
                     (0x690, list(range(289, 339))), (0x790, list(range(133, 176)))):
        for i, item in enumerate(ids):
            qty = 999 if off == 0x790 else 99                              # the pockets' own caps
            one[off + 4 * i] = struct.pack("<HH", item, qty ^ low)
    for n in range(sb1[0x234]):                                          # party: 100-byte records
        at = 0x238 + 100 * n
        one[at] = widest(sb1[at:at + 80])
        one[at + 0x54] = bytes([100])
        one[at + 0x56] = struct.pack("<7H", 999, 999, 999, 999, 999, 999, 999)
    boxes = {4 + 14 * 30 * 80 + 9 * b: bytes([0xD1] * 8) + b"\xff" for b in range(14)}
    boxes[4] = widest(pc[4:84])
    return patch(patch(patch(sav, 0, two), 1, one), 5, boxes)


def save_bytes(game: str, plant: bool) -> bytes:
    sav = (base.CORPUS / f"{game}.sav").read_bytes()
    return planted(sav) if plant else sav


def find(game: str) -> None:
    """Every occupied party and box slot: box, row, column, internal species id, level-relevant exp."""
    sav = save_bytes(game, False)
    pc = block(sav, 5, 9)
    for n in range(14 * 30):
        r = pc[4 + 80 * n:84 + 80 * n]
        if len(r) < 80 or not any(r[:8]):
            continue
        pid = struct.unpack_from("<I", r, 0)[0]
        species = struct.unpack_from("<H", decrypt(r), order(pid)[0])[0]
        print(f"box {n // 30 + 1} row {n % 30 // 6} col {n % 6} species {species}")


def tours(a: argparse.Namespace) -> list:
    return [tuple(spec.split("=", 1)) for spec in a.tour]


def run_tour(a: argparse.Namespace) -> None:
    tag = f"{a.game}-{'plant' if a.plant else 'real'}"
    out = a.out.resolve() / tag
    work = out / "img"
    img = base.fuse(a.delta.resolve(), a.game, save_bytes(a.game, a.plant), work, tag)
    for name, keys in tours(a):
        img.with_suffix(".sav").unlink(missing_ok=True)
        base.Drive(img, out, f"{name}-").keys(f"{base.BOOT},{keys}")
        print(tag, name, "done", flush=True)
    shutil.rmtree(work)


def card_files(a: argparse.Namespace, roms: Path) -> dict:
    sav = save_bytes("Emerald", False)
    if a.plant:
        sav = planted(sav)
    files = {"/Emerald.sav": sav,
             "/Emerald.gba": (roms / "Emerald.gba").read_bytes(),
             "/A very long folder name that cannot fit on one line either/readme.txt": b"x",
             "/saves/inner/Deep.sav": sav,
             "/saves/Other.sav": sav,
             "/notes.txt": b"x",
             "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nromask=1\nanim=0\nicdecl=1\n"}
    return files


def run_card(a: argparse.Namespace) -> None:
    """The same tours on the virtual SD; one card image is shared by the tours of a run, in order."""
    import b559_vsd
    import perf_vsd
    run = b559_vsd.Run(argparse.Namespace(vehicle=str(a.vehicle), out=str(a.out)), "card")
    img = run.out / f"{a.card_name}.img"
    if a.source:
        shutil.copyfile(a.source, img)
    elif not (a.reuse and img.exists()):
        files = card_files(a, run.roms)
        if a.xfer_from:                                   # another card's transfer ledgers, so TRANSFERS has rows
            card = b559_vsd.Card(a.xfer_from.read_bytes())
            files.update({f: card.read(f) for f in card.files if f.startswith("/PokeDNA/xfer/")})
        perf_vsd.build_img(run.gs._vsd_img_bin(), img, files)
    for name, keys in tours(a):
        run.boot(img)
        step = 0
        for tok in keys.split(","):
            if tok.startswith("shot:"):
                run.rig.s.screen.to_pil().convert("RGB").save(run.out / f"{name}-{tok[5:]}.png")
            elif tok.startswith("w") and tok[1:].isdigit():
                run.rig.s.run(int(tok[1:]))
            else:
                run.keys(tok)
                step += 1
        files = sorted(run.card().files)
        run.off()
        print("card", name, "done", step, flush=True)
    if a.list:
        for f in files:
            print("  ", f)
    if not a.keep:
        img.unlink()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=("tour", "card", "find", "sheet"))
    ap.add_argument("files", nargs="*", type=Path)
    ap.add_argument("--delta", type=Path)
    ap.add_argument("--vehicle", type=Path)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--game", default="Emerald")
    ap.add_argument("--plant", action="store_true")
    ap.add_argument("--tour", action="append", default=[])
    ap.add_argument("--from", dest="source", type=Path, help="start from a copy of this card image")
    ap.add_argument("--card-name", default="card")
    ap.add_argument("--xfer-from", type=Path, help="copy /PokeDNA/xfer from this card image onto the new card")
    ap.add_argument("--reuse", action="store_true", help="keep using an existing card image")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--list", action="store_true", help="print the card's files afterwards")
    ap.add_argument("--cols", type=int, default=4)
    ap.add_argument("--scale", type=int, default=2)
    a = ap.parse_args()
    if a.mode == "find":
        find(a.game)
    elif a.mode == "sheet":
        base.sheet([(f, f.stem) for f in a.files], a.out, cols=a.cols, scale=a.scale)
    elif a.mode == "tour":
        run_tour(a)
    else:
        run_card(a)
    return 0


if __name__ == "__main__":
    sys.exit(main())

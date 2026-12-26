#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b577_save.py -- a PRIVATE test copy of a Gen-3 save with test records in PC box 1, for tools/b577_shots.py.

    python3 tools/b577_save.py IN.sav RECS.bin OUT.sav

RECS.bin holds 80-byte box records (host_gift_check_test --emit). Record n goes to box 1 slot n in both save
slots, and the section checksum is redone. IN.sav is only read; OUT.sav is never committed or put on a card."""
import struct
import sys

SECTION = 4096
PC_FIRST = 5          # section id that holds the start of the PC buffer
PC_DATA = 3968        # checksummed bytes of a PC section


def put_records(save: bytearray, recs: bytes) -> int:
    """Writes recs at box 1 slot 0 of every PC-start section; returns how many sections got them."""
    done = 0
    for base in range(0, len(save) - SECTION + 1, SECTION):
        if struct.unpack_from("<H", save, base + 0xFF4)[0] != PC_FIRST:
            continue
        save[base + 4:base + 4 + len(recs)] = recs
        total = sum(struct.unpack_from(f"<{PC_DATA // 4}I", save, base)) & 0xFFFFFFFF
        struct.pack_into("<H", save, base + 0xFF6, ((total >> 16) + (total & 0xFFFF)) & 0xFFFF)
        done += 1
    return done


def main() -> int:
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    src, recs_path, dst = sys.argv[1:]
    with open(src, "rb") as f:
        save = bytearray(f.read())
    with open(recs_path, "rb") as f:
        recs = f.read()
    if not recs or len(recs) % 80 or len(recs) > PC_DATA - 4:
        raise SystemExit(f"{recs_path}: {len(recs)} bytes is not a run of 80-byte records that fits one section")
    n = put_records(save, recs)
    if not n:
        raise SystemExit(f"{src}: no section {PC_FIRST}")
    with open(dst, "wb") as f:
        f.write(save)
    print(f"{len(recs) // 80} records in box 1 of {n} save slot(s) -> {dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

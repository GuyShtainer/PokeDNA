#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""release_guard.py - refuse a release asset that carries a user's game.

A fused PokeDNA image contains a whole commercial game ROM and must never be attached to a
release (docs/FUSE-DESIGN.md section 6). This guard is called by the release steps for every
asset. It refuses (exit 1) any file where

  * a "PDNAFUSE" locator record (at any alignment) has a non-zero offset or size, or
  * the fused-file trailer magic "PDNAFTR1" appears anywhere, or
  * a Game Boy directory is fused in (B524-D): a structurally valid "PDNAGBD2" directory (magic, count, and at
    12+52*count a size field and the magic again). The magic text alone is NOT refused: the
    cart reader's own code may carry it.

A .zip asset is opened and each member is scanned the same way. Exit 0 means every asset is
clean, 1 means at least one was refused, 2 means a usage or read error (also a failure).

    python3 tools/release_guard.py PokeDNA-artless.gba [more files ...]
"""
from __future__ import annotations

import sys
import zipfile

RECORD_MAGIC = b"PDNAFUSE"
TRAILER_MAGIC = b"PDNAFTR1"
RECORD_BYTES = 16
GBD_DIR_MAGIC = b"PDNAGBD2"         # directory block + trailer magic (fuse_gb.py DIR_MAGIC)
GBD_ENTRY_BYTES = 52
GBD_TRAILER_BYTES = 16
GBD_MAX_COUNT = 64                  # fuse_gb.py caps at 24; scan a little wider


def scan_blob(blob: bytes) -> list[str]:
    """Reasons to refuse this byte string (empty = clean)."""
    reasons: list[str] = []
    i = blob.find(TRAILER_MAGIC)
    if i >= 0:
        reasons.append(f"fused-file trailer magic {TRAILER_MAGIC.decode()} at 0x{i:X}")
    i = blob.find(RECORD_MAGIC)
    while i >= 0:
        rec = blob[i + 8:i + RECORD_BYTES]
        if len(rec) < 8 or any(rec):
            reasons.append(f"non-zero {RECORD_MAGIC.decode()} locator record at 0x{i:X}")
        i = blob.find(RECORD_MAGIC, i + 1)
    reasons += scan_gb_directory(blob)
    return reasons


def scan_gb_directory(blob: bytes) -> list[str]:
    """B524-D: reasons to refuse because a fused Game Boy payload set is present."""
    reasons: list[str] = []
    i = blob.find(GBD_DIR_MAGIC)
    while i >= 0:
        if _is_gb_directory(blob, i):
            reasons.append(f"Game Boy directory {GBD_DIR_MAGIC.decode()} at 0x{i:X}")
        i = blob.find(GBD_DIR_MAGIC, i + 1)
    return reasons


def _is_gb_directory(blob: bytes, i: int) -> bool:
    """True iff a PDNAGBD2 directory block (magic, count, N entries, size, magic) starts at i."""
    if i + 12 > len(blob):
        return False
    count = int.from_bytes(blob[i + 8:i + 12], "little")
    if not 0 < count <= GBD_MAX_COUNT:
        return False
    t = i + 12 + GBD_ENTRY_BYTES * count
    if t + GBD_TRAILER_BYTES > len(blob):
        return False
    size = int.from_bytes(blob[t:t + 4], "little")
    return size == 12 + GBD_ENTRY_BYTES * count + GBD_TRAILER_BYTES and \
        blob[t + 4:t + 12] == GBD_DIR_MAGIC


def scan_path(path: str) -> list[str]:
    """Reasons to refuse `path`, looking inside a .zip."""
    if zipfile.is_zipfile(path):
        out: list[str] = []
        with zipfile.ZipFile(path) as zf:
            for member in zf.namelist():
                out += [f"{member}: {r}" for r in scan_blob(zf.read(member))]
        return out
    with open(path, "rb") as fh:
        return scan_blob(fh.read())


def main(argv: list[str]) -> int:
    if not argv:
        print("usage: release_guard.py FILE [FILE ...]", file=sys.stderr)
        return 2
    rc = 0
    for path in argv:
        try:
            reasons = scan_path(path)
        except OSError as exc:
            print(f"release_guard: cannot read {path}: {exc}", file=sys.stderr)
            return 2
        if reasons:
            rc = 1
            print(f"REFUSED {path}")
            for r in reasons:
                print(f"  - {r}")
            print("  A fused image holds a game ROM: never attach it to a release.")
        else:
            print(f"ok      {path}")
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""B524-D: fuse_gb.py then fuse_rom.py compose on one image; the reverse is refused; the
20 MiB limit holds on the total; release_guard refuses a GB-fused binary. Everything is
synthetic: a fake PokeDNA base, a fake 32 KiB Game Boy ROM with a valid header checksum,
a fake 16 MiB Gen-3-shaped game. No real ROM bytes.

    python3 tests/host_fuse_compose_test.py
"""
from __future__ import annotations

import importlib.util
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
FAILS: list[str] = []


def check(cond: bool, msg: str) -> None:
    if not cond:
        FAILS.append(msg)
        print("FAIL:", msg)


def load(name: str):
    spec = importlib.util.spec_from_file_location(name, TOOLS / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


def run(script: str, *args: str, env: dict[str, str] | None = None) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, "-I", str(TOOLS / script), *map(str, args)],
                          capture_output=True, text=True, env=env)


def make_base(size: int) -> bytes:
    b = bytearray(b"\x5a" * size)
    b[0xA0:0xA7] = b"PokeDNA"
    b[0x400:0x410] = b"PDNAFUSE" + bytes(8)        # fuse_rom.py record, unfused
    b[0x800:0x810] = b"PDNAGBD1" + bytes(8)        # fuse_gb.py record, unfused
    return bytes(b)


def make_gb() -> bytes:
    rom = bytearray((i * 7 + 1) & 0xFF for i in range(0x8000))
    x = 0
    for k in range(0x134, 0x14D):
        x = (x - rom[k] - 1) & 0xFF
    rom[0x14D] = x
    return bytes(rom)


def make_game(fuse_rom) -> bytes:
    g = bytearray(b"\x11" * fuse_rom.FUSE_GAME_BYTES)
    g[0xAC:0xB0] = b"BPEE"
    g[0xB2] = 0x96
    g[0xBC] = 0
    return bytes(g)


def main() -> int:
    fuse_gb = load("fuse_gb")
    fuse_rom = load("fuse_rom")
    guard = load("release_guard")

    # constants mirrored by hand must equal fuse_rom.py's own
    check(fuse_gb.FOR_ROM_LIMIT == fuse_rom.FUSE_LIMIT == 20 * 2**20, "20 MiB limit mirrored")
    check(fuse_gb.FUSE_GAME_BYTES == fuse_rom.FUSE_GAME_BYTES == 16 * 2**20, "16 MiB game mirrored")
    check(fuse_gb.FUSE_TRAILER_BYTES == fuse_rom.TRAILER_BYTES, "trailer size mirrored")
    check(fuse_gb.FUSE_TAIL_PAD == fuse_rom.TAIL_PAD, "tail pad mirrored")
    check(fuse_gb.FUSE_TRAILER_MAGIC == fuse_rom.TRAILER_MAGIC, "trailer magic mirrored")

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        base = tmp / "base.gba"
        base.write_bytes(make_base(0x10000))
        gb = tmp / "Red.gb"
        gb.write_bytes(make_gb())
        game = tmp / "game.gba"
        game.write_bytes(make_game(fuse_rom))

        # 1. gb then rom: both --check pass
        g1 = tmp / "g1.gba"
        r = run("fuse_gb.py", base, gb, "-o", g1, "--for-rom", "--no-loc")
        check(r.returncode == 0, f"fuse_gb --for-rom ok (rc {r.returncode}: {r.stderr[-200:]})")
        check(run("fuse_gb.py", "--check", g1).returncode == 0, "fuse_gb --check on GB-fused base")
        f1 = tmp / "f1.gba"
        r = run("fuse_rom.py", g1, game, "-o", f1, "--yes")
        check(r.returncode == 0, f"fuse_rom on a GB-fused base ok (rc {r.returncode}: {r.stderr[-200:]})")
        check(run("fuse_rom.py", "--check", f1).returncode == 0, "fuse_rom --check on the composed image")
        r = run("fuse_gb.py", "--check", f1)
        check(r.returncode == 0, f"fuse_gb --check on the composed image ({r.stdout[-300:]})")
        if not f1.exists():
            print("host_fuse_compose_test: composed image missing, cannot continue")
            return 1
        blob = f1.read_bytes()
        check(len(blob) < fuse_rom.FUSE_LIMIT, "composed image ends below 20 MiB")
        # the base CRC covers the GB data: flip one GB payload byte -> fuse_rom --check fails
        bad = bytearray(blob)
        g1_blob = g1.read_bytes()
        rec_off = fuse_gb.locate_record(g1_blob, "g1")
        dir_off, dir_size = fuse_gb.read_record(g1_blob, rec_off)
        rom_entry = next(e for e in fuse_gb.parse_directory(g1_blob, dir_off, dir_size)
                         if e["type"] == fuse_gb.TYPE_ROM_GEN1)
        check(rom_entry["size"] > 0x200, "the fused ROM payload is longer than the flipped offset")
        bad[rom_entry["offset"] + 0x200] ^= 1   # a byte INSIDE the fused ROM payload, from the directory
        (tmp / "bad.gba").write_bytes(bytes(bad))
        check(run("fuse_rom.py", "--check", tmp / "bad.gba").returncode != 0,
              "base CRC covers the GB data (a flipped byte fails fuse_rom --check)")

        # 2. rom then gb: refused with the order message
        r = run("fuse_gb.py", f1, gb, "-o", tmp / "x.gba", "--no-loc")
        check(r.returncode != 0 and "run fuse_gb.py first, then fuse_rom.py" in (r.stdout + r.stderr),
              "fuse_gb refuses an input fuse_rom already fused (with the order message)")
        check(not (tmp / "x.gba").exists(), "refusal writes no output")

        # 3. over 20 MiB: --for-rom refuses, the plain 32 MiB cap accepts, fuse_rom refuses the total
        big = tmp / "big.gba"
        big.write_bytes(make_base(4 * 2**20 + 4096))
        r = run("fuse_gb.py", big, gb, "-o", tmp / "gbig.gba", "--for-rom", "--no-loc")
        check(r.returncode != 0 and "limit" in (r.stdout + r.stderr), "--for-rom refuses a base that cannot take a 16 MiB ROM under 20 MiB")
        r = run("fuse_gb.py", big, gb, "-o", tmp / "gplain.gba", "--no-loc")
        check(r.returncode == 0, "without --for-rom the 32 MiB cap applies and this fits")
        r = run("fuse_rom.py", tmp / "gplain.gba", game, "-o", tmp / "fbig.gba", "--yes")
        check(r.returncode != 0 and not (tmp / "fbig.gba").exists(), "fuse_rom refuses the over-20-MiB total")
        # the boundary: one byte under the cap passes, at the cap refuses
        try:
            fuse_gb.check_cap(fuse_rom.FUSE_LIMIT - fuse_gb.FUSE_GAME_BYTES - 64 - 16384 - 256, True, None)
            ok_edge = True
        except fuse_gb.FuseError:
            ok_edge = False
        check(ok_edge, "for-rom cap: the largest image that still fits is accepted")
        try:
            fuse_gb.check_cap(fuse_rom.FUSE_LIMIT - fuse_gb.FUSE_GAME_BYTES - 64 - 16384 + 1, True, None)
            refused = False
        except fuse_gb.FuseError:
            refused = True
        check(refused, "for-rom cap: one byte more is refused")

        # 3b. no C compiler, none of either kind: the fuse goes on without LOC records (B582)
        empty = tmp / "empty-path"
        empty.mkdir()
        stub = tmp / "stub-path"
        stub.mkdir()
        (stub / "cc").write_text("#!/bin/sh\necho 'no developer tools were found' >&2\nexit 1\n")
        (stub / "cc").chmod(0o755)
        for label, path in (("no cc", empty), ("a Mac's placeholder cc", stub)):
            out = tmp / f"{path.name}.gba"
            r = run("fuse_gb.py", base, gb, "-o", out, "--for-rom", env={"PATH": str(path)})
            check(r.returncode == 0, f"{label}: fuse ok (rc {r.returncode}: {r.stderr[-200:]})")
            check("no C compiler" in r.stdout, f"{label}: says so")
            check(out.exists() and out.read_bytes() == g1.read_bytes(), f"{label}: same bytes as --no-loc")

        # 4. release_guard
        check(guard.scan_path(str(g1)) != [], "release_guard refuses a GB-fused binary")
        check(guard.scan_path(str(f1)) != [], "release_guard refuses the composed image")
        check(guard.scan_path(str(base)) == [], "release_guard accepts the clean base")
        lit = tmp / "lit.gba"
        lit.write_bytes(make_base(0x1000) + b"PDNAGBD2 as a bare magic literal in code")
        check(guard.scan_path(str(lit)) == [], "release_guard does not refuse the bare magic text alone")

    if FAILS:
        print(f"host_fuse_compose_test: {len(FAILS)} FAILED")
        return 1
    print("host_fuse_compose_test: ALL OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_release_guard_test.py - P451: tools/release_guard.py refuses fused images, passes clean ones.

Synthetic images only (a PRNG base, a PRNG game titled "PDNA SYNTHETIC"), fused with
tools/fuse_rom.py at test time.

    python3 tests/host_release_guard_test.py
"""
import os
import random
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GUARD = os.path.join(ROOT, "tools", "release_guard.py")
FUSE = os.path.join(ROOT, "tools", "fuse_rom.py")
MAGIC, FTR = b"PDNAFUSE", b"PDNAFTR1"
FAILS = []
N = 0


def check(cond, what):
    global N
    N += 1
    if not cond:
        FAILS.append(what)
        print(f"FAIL: {what}")


def guard(*paths):
    r = subprocess.run([sys.executable, GUARD, *paths], capture_output=True, text=True)
    return r.returncode, r.stdout


def main():
    rng = random.Random(451)
    with tempfile.TemporaryDirectory(prefix="pdna_guard_") as td:
        base = bytearray(rng.randbytes(200000))
        base[0x1000:0x1010] = MAGIC + bytes(8)
        base[0xA0:0xA7] = b"PokeDNA"
        base_p = os.path.join(td, "clean.gba")
        open(base_p, "wb").write(base)
        game = bytearray(rng.randbytes(16 * 2**20))
        game[0xAC:0xB0], game[0xB2] = b"BPEE", 0x96
        game_p = os.path.join(td, "game.gba")
        open(game_p, "wb").write(game)
        fused_p = os.path.join(td, "fused.gba")
        r = subprocess.run([sys.executable, FUSE, base_p, game_p, "-o", fused_p, "--yes"], capture_output=True)
        check(r.returncode == 0, "fixture: fuse_rom.py made a fused image")

        rc, out = guard(base_p)
        check(rc == 0 and out.startswith("ok"), "a clean image (zero record) passes")
        rc, out = guard(fused_p)
        check(rc == 1 and "REFUSED" in out and "non-zero" in out and "trailer magic" in out, "a fused image is refused")
        rc, _ = guard(base_p, fused_p)
        check(rc == 1, "one bad asset among several fails the run")

        only_ftr = bytearray(base)
        only_ftr[0x5000:0x5008] = FTR
        p = os.path.join(td, "ftr.gba")
        open(p, "wb").write(only_ftr)
        rc, out = guard(p)
        check(rc == 1 and "trailer magic" in out and "locator record" not in out, "the trailer magic alone is refused")

        rec_only = bytearray(base)
        rec_only[0x1008:0x100C] = (0x1000).to_bytes(4, "little")
        p = os.path.join(td, "rec.gba")
        open(p, "wb").write(rec_only)
        rc, out = guard(p)
        check(rc == 1 and "non-zero PDNAFUSE locator record" in out, "a non-zero record alone is refused")
        rec_only[0x1008:0x100C] = bytes(4)
        rec_only[0x100C] = 1                           # a non-zero SIZE only
        open(p, "wb").write(rec_only)
        check(guard(p)[0] == 1, "a non-zero record size alone is refused")

        z = os.path.join(td, "release.zip")
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as zf:
            zf.write(base_p, "PokeDNA-artless.gba")
        check(guard(z)[0] == 0, "a zip of a clean image passes")
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as zf:
            zf.write(base_p, "PokeDNA-artless.gba")
            zf.write(fused_p, "fused/PokeDNA.gba")
        rc, out = guard(z)
        check(rc == 1 and "fused/PokeDNA.gba" in out, "a zip holding a fused image is refused")

        check(guard()[0] == 2, "no arguments is a usage error")
        check(guard(os.path.join(td, "nope.gba"))[0] == 2, "a missing file is an error")
    print(f"host_release_guard: {N} checks, {len(FAILS)} failed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())

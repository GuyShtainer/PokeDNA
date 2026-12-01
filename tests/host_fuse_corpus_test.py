#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_fuse_corpus_test.py - P451: the byte-identity pass over REAL 16 MiB game dumps.

Reads the directory named by the environment variable PDNA_ROM_CORPUS (the owner's own
cartridge dumps); SKIPPED when it is unset or holds no 16 MiB .gba. For each dump it fuses it
into a synthetic base with tools/fuse_rom.py and with the pure-C core (tests/fuse_probe.c),
requires the two files to be identical and `--check` to pass, and counts the aligned IRQ
words (the Omega kernel rewrites up to 32 of them; more would be skipped by its patcher).

It prints ONLY pass/fail per file (the file's position in the sorted list, never its name,
hash or an offset): nothing from a real ROM may reach a log that could be committed.

    PDNA_ROM_CORPUS=/path/to/dumps python3 tests/host_fuse_corpus_test.py
"""
import glob
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import fuse_rom as fr  # noqa: E402

KERNEL_EMAX = 32


def aligned_irq_words(game):
    n = 0
    for w in fr.IRQ_WORDS:
        pat = w.to_bytes(4, "little")
        i = game.find(pat)
        while i >= 0:
            n += i % 4 == 0
            i = game.find(pat, i + 1)
    return n


def main():
    corpus = os.environ.get("PDNA_ROM_CORPUS", "")
    roms = sorted(p for p in glob.glob(os.path.join(corpus, "*.gba"))
                  if os.path.getsize(p) == fr.FUSE_GAME_BYTES) if corpus else []
    if not roms:
        print("SKIP (PDNA_ROM_CORPUS is unset or holds no 16 MiB .gba)")
        return 0
    fails = 0
    with tempfile.TemporaryDirectory(prefix="pdna_fuse_corpus_") as td:
        probe = os.path.join(td, "fuse_probe")
        cc = subprocess.run(["cc", "-std=c11", "-I", os.path.join(ROOT, "source"),
                             os.path.join(ROOT, "tests", "fuse_probe.c"),
                             os.path.join(ROOT, "source", "fuse_core.c"),
                             os.path.join(ROOT, "source", "pdna_romver.c"), "-o", probe])
        if cc.returncode:
            print("BUILD FAILED")
            return 1
        rng = random.Random(7)
        base = bytearray(rng.randbytes(947892))
        base[0x1000:0x1010] = fr.MAGIC + bytes(8)
        base[0xA0:0xA7] = b"PokeDNA"
        base_p = os.path.join(td, "base.gba")
        with open(base_p, "wb") as fh:
            fh.write(base)
        for k, rom in enumerate(roms):
            out_p, c_p = os.path.join(td, "o.gba"), os.path.join(td, "c.gba")
            py = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "fuse_rom.py"),
                                 base_p, rom, "-o", out_p, "--yes"], capture_output=True)
            cr = subprocess.run([probe, "build", base_p, rom, c_p], capture_output=True)
            ck = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "fuse_rom.py"),
                                 "--check", out_p], capture_output=True)
            with open(rom, "rb") as fh:
                irq = aligned_irq_words(fh.read())
            same = py.returncode == 0 and cr.returncode == 0 and \
                open(out_p, "rb").read() == open(c_p, "rb").read()
            ok = same and ck.returncode == 0 and irq <= KERNEL_EMAX
            fails += not ok
            print(f"corpus dump {k + 1}/{len(roms)}: identity {'pass' if same else 'FAIL'}, "
                  f"--check {'pass' if ck.returncode == 0 else 'FAIL'}, "
                  f"irq-word cap {'pass' if irq <= KERNEL_EMAX else 'FAIL'}")
            for p in (out_p, c_p):
                if os.path.exists(p):
                    os.unlink(p)
    print(f"host_fuse_corpus: {len(roms)} dumps, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

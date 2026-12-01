#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_fuse_rom_test.py - P451: tools/fuse_rom.py against the pure-C core (source/fuse_core.c).

Every fixture is generated here from a seeded PRNG (title "PDNA SYNTHETIC"); nothing real is
read and nothing is written outside a temp dir. For each of three synthetic games:
  * the script's output is cmp-identical to the file tests/fuse_probe.c builds from fuse_core
    (layout, trailer, canonical CRC32 + FNV, base CRC, record) - Python vs C identity;
  * `--check` passes and the C validate verdict agrees with the Python mirror's;
  * `--force` on the fused output reproduces it byte for byte (clean base == already-fused base);
  * refusals: an already-fused base without --force, a game that is not 16 MiB, a game holding
    "PDNAFUSE", a base that pushes the file past 20 MiB (the exact boundary, Python and C agree),
    no --yes on a closed stdin, an output that would overwrite an input;
  * `--check` fails, with the right words, on a corrupted trailer, sampled byte, unsampled byte,
    base byte and tail-pad byte.

    python3 tests/host_fuse_rom_test.py
"""
import os
import random
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOL = os.path.join(ROOT, "tools", "fuse_rom.py")
sys.path.insert(0, os.path.join(ROOT, "tools"))
import fuse_rom as fr  # noqa: E402

FAILS = []
NCHK = 0


def check(cond, what):
    global NCHK
    NCHK += 1
    if not cond:
        FAILS.append(what)
        print(f"FAIL: {what}")


def make_base(rng, length, rec_at=0x1000):
    b = bytearray(rng.randbytes(length))
    b[rec_at:rec_at + 16] = fr.MAGIC + bytes(8)
    b[0xA0:0xA7] = b"PokeDNA"
    return bytes(b)


def make_game(rng, code, rev, irq=False, ftr=False):
    g = bytearray(rng.randbytes(fr.FUSE_GAME_BYTES))
    g[0:0xC0] = bytes(0xC0)
    g[0xA0:0xAC] = b"PDNA SYNTHET"
    g[0xAC:0xB0] = code
    g[0xB2] = 0x96
    g[0xBC] = rev
    g[0:4] = (0xEA00002E).to_bytes(4, "little")
    if irq:
        a = fr.win_anchor(len(g), 5) + 64                 # inside sampled window 5
        for k, w in enumerate((0x03007FFC, 0x03FFFFFC, 0x03007FFC)):
            g[a + 4 * k:a + 4 * k + 4] = w.to_bytes(4, "little")
        g[0x90001:0x90005] = (0x03007FFC).to_bytes(4, "little")     # an UNALIGNED lookalike
        g[0x80000:0x80004] = (0x03FFFFFC).to_bytes(4, "little")
    if ftr:
        g[0x123456:0x12345E] = fr.TRAILER_MAGIC
    # scrub accidental locator magics the PRNG might have produced
    while fr.MAGIC in g:
        i = g.find(fr.MAGIC)
        g[i] ^= 0xFF
    return bytes(g)


def run(*args, stdin=None, cwd=None):
    return subprocess.run([sys.executable, TOOL, *args], capture_output=True, text=True,
                          stdin=stdin if stdin is not None else subprocess.DEVNULL, cwd=cwd)


def rd(p):
    with open(p, "rb") as fh:
        return fh.read()


def wr(p, b):
    with open(p, "wb") as fh:
        fh.write(b)


def info_line(probe, path):
    r = subprocess.run([probe, "info", path], capture_output=True, text=True)
    check(r.returncode == 0, f"probe info rc {r.returncode} for {path}")
    return dict(kv.split("=", 1) for kv in r.stdout.split())


def corrupt(blob, at):
    b = bytearray(blob)
    b[at] ^= 0x20
    return bytes(b)


def main():
    rng = random.Random(0xF05E)
    with tempfile.TemporaryDirectory(prefix="pdna_fuse_rom_") as td:
        probe = os.path.join(td, "fuse_probe")
        cc = subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-I", os.path.join(ROOT, "source"),
                             os.path.join(ROOT, "tests", "fuse_probe.c"),
                             os.path.join(ROOT, "source", "fuse_core.c"),
                             os.path.join(ROOT, "source", "pdna_romver.c"), "-o", probe],
                            capture_output=True, text=True)
        if cc.returncode:
            print("BUILD FAILED\n" + cc.stderr[:600])
            return 1

        base_p = os.path.join(td, "base.gba")
        for n, (blen, rec_at) in enumerate(((947892, 0x1000), (100001, 0x24), (65536, 0xA39F0 % 65536))):
            wr(base_p, make_base(rng, blen, rec_at))
            code, rev, irq, ftr = ((b"BPEE", 0, False, False), (b"AXVE", 1, True, False),
                                   (b"BPRE", 1, True, True))[n]
            game_p = os.path.join(td, "game.gba")
            wr(game_p, make_game(rng, code, rev, irq, ftr))
            out_p = os.path.join(td, f"out{n}.gba")
            r = run(base_p, game_p, "-o", out_p, "--yes")
            check(r.returncode == 0, f"[{n}] fuse rc {r.returncode}: {r.stderr[-200:]}")
            check("do not share or upload it" in r.stderr, f"[{n}] notice printed to stderr")
            fused = rd(out_p)

            # Python vs C: the same bytes
            cout = os.path.join(td, f"cout{n}.gba")
            cr = subprocess.run([probe, "build", base_p, game_p, cout])
            check(cr.returncode == 0, f"[{n}] C build rc {cr.returncode}")
            check(fused == rd(cout), f"[{n}] python output cmp-identical to the C core's")

            # --check, and the verdict agreement
            r = run("--check", out_p)
            check(r.returncode == 0 and "image is CONSISTENT" in r.stdout and "boot check (as PokeDNA runs it): OK" in r.stdout,
                  f"[{n}] --check passes: {r.stdout[-200:]} {r.stderr[-200:]}")
            inf = info_line(probe, out_p)
            g = rd(game_p)
            gc, gf = fr.game_hashes(g)
            check(inf["verdict"] == "OK" and int(inf["crc"], 16) == gc and int(inf["fnv"], 16) == gf and
                  int(inf["trailer_crc"], 16) == gc, f"[{n}] C recomputes the Python hashes")
            tr = fr.unpack_trailer(fused[len(fused) - fr.TAIL_PAD - 64:len(fused) - fr.TAIL_PAD])
            want = f"PokeDNA-{code.decode()}-r{rev}-{tr['base_crc']:08X}.gba"
            check(inf["name"] == want == fr.fused_name(code, rev, tr["base_crc"]),
                  f"[{n}] file name PokeDNA-<CODE>-r<rev>-<8hex base CRC>.gba agrees in C and Python")
            check(f"{tr['game_crc']:08X}" not in want and f"{tr['name_crc']:08X}" not in want,
                  f"[{n}] the name carries nothing of the game's own hash")
            # "record zeroed" = the magic kept, offset and size 0: exactly MAGIC + 8 zero bytes
            import zlib
            ro, so = fr.read_record(fused, fr.locate_record(fused, "x"))
            z = bytearray(fused[:ro]); rp = fr.locate_record(fused, "x")
            z[rp:rp + 16] = b"PDNAFUSE" + bytes(8)
            check(zlib.crc32(bytes(z)) & 0xFFFFFFFF == tr["base_crc"], f"[{n}] base CRC is over the record as PDNAFUSE + 8 zero bytes")
            z[rp:rp + 8] = bytes(8)
            check(zlib.crc32(bytes(z)) & 0xFFFFFFFF != tr["base_crc"], f"[{n}] ...and not over a record whose magic was erased too")
            if irq:        # canonical rule is live: hashing the RAW game would differ
                import zlib
                check(zlib.crc32(g) & 0xFFFFFFFF != gc, f"[{n}] the canonical CRC differs from the raw one")

            # default name, in a clean cwd
            cwd = os.path.join(td, f"cwd{n}")
            os.mkdir(cwd)
            r = run(base_p, game_p, "--yes", cwd=cwd)
            check(r.returncode == 0 and os.listdir(cwd) == [inf["name"]] and rd(os.path.join(cwd, inf["name"])) == fused,
                  f"[{n}] default output name is {inf['name']}")

            # --force on the fused file == fuse from the clean base
            f2 = os.path.join(td, f"force{n}.gba")
            r = run(out_p, game_p, "-o", f2, "--force", "--yes")
            check(r.returncode == 0 and rd(f2) == fused, f"[{n}] --force on a fused base is byte-identical")
            r = run(out_p, game_p, "-o", f2 + "x", "--yes")
            check(r.returncode == 1 and "ALREADY fused" in r.stderr and not os.path.exists(f2 + "x"),
                  f"[{n}] an already-fused base without --force is refused")

            if n == 0:
                refusals(td, probe, base_p, game_p, out_p, fused, rng)
                corruptions(td, probe, out_p, fused)

        boundary(td, probe, rng)
    print(f"host_fuse_rom: {NCHK} checks, {len(FAILS)} failed")
    return 1 if FAILS else 0


def refusals(td, probe, base_p, game_p, out_p, fused, rng):
    g = rd(game_p)
    bad_p = os.path.join(td, "bad.gba")
    o = os.path.join(td, "never.gba")
    wr(bad_p, g[:-4])
    r = run(base_p, bad_p, "-o", o, "--yes")
    check(r.returncode == 1 and "exactly" in r.stderr and not os.path.exists(o), "a game that is not 16 MiB is refused")
    wr(bad_p, g[:0x100000] + fr.MAGIC + g[0x100008:])
    r = run(base_p, bad_p, "-o", o, "--yes")
    check(r.returncode == 1 and "PDNAFUSE" in r.stderr and not os.path.exists(o), "a game holding PDNAFUSE is refused")
    r = run(base_p, game_p, "-o", o)
    check(r.returncode == 1 and "--yes" in r.stderr and not os.path.exists(o), "no --yes on a closed stdin is refused")
    r = run(base_p, game_p, "-o", base_p, "--yes")
    check(r.returncode == 1 and "overwrite" in r.stderr, "an output that would overwrite an input is refused")
    # P451 review F6: a base whose header title is not PokeDNA (e.g. a game ROM) is refused with the cart's words
    nob = os.path.join(td, "notpdna.gba")
    nb = bytearray(rd(base_p)); nb[0xA0:0xA7] = b"Emerald"
    wr(nob, bytes(nb))
    r = run(nob, game_p, "-o", o, "--yes")
    check(r.returncode == 1 and "Not a usable PokeDNA .gba." in r.stderr and not os.path.exists(o),
          "a base whose title does not start PokeDNA is refused")
    big = os.path.join(td, "bigbase.gba")
    wr(big, make_base(rng, 5 * 2**20))
    r = run(big, game_p, "-o", o, "--yes")
    check(r.returncode == 1 and "20 MiB" in r.stderr and not os.path.exists(o), "a base that pushes the file past 20 MiB is refused")
    # a game code outside the five Gen-3 ones is refused (the cart refuses it too)
    odd = bytearray(g); odd[0xAC:0xB0] = b"ZZZZ"
    wr(bad_p, bytes(odd))
    r = run(base_p, bad_p, "-o", o, "--yes")
    check(r.returncode == 1 and "five Gen-3" in r.stderr and not os.path.exists(o), "an unknown game code is refused")
    # --help shows no -o example
    r = run("--help")
    check("-o" not in "".join(l for l in (fr.__doc__ or "").splitlines() if "python3 tools/fuse_rom.py" in l), "the usage example has no -o")
    check("do not share or upload it" in r.stdout, "--help carries the notice")


def boundary(td, probe, rng):
    game_p = os.path.join(td, "bgame.gba")
    wr(game_p, make_game(rng, b"BPEE", 0))
    for blen, ok in ((0x3FBF00, True), (0x3FBF01, False)):
        base_p = os.path.join(td, "bbase.gba")
        wr(base_p, make_base(rng, blen))
        o = os.path.join(td, "bout.gba")
        if os.path.exists(o):
            os.unlink(o)
        r = run(base_p, game_p, "-o", o, "--yes")
        cr = subprocess.run([probe, "build", base_p, game_p, os.path.join(td, "bcout.gba")])
        check((r.returncode == 0) == ok and (cr.returncode == 0) == ok,
              f"the 20 MiB boundary at base {blen:#x}: python rc {r.returncode}, C rc {cr.returncode}, expected ok={ok}")
        if ok:
            check(os.path.getsize(o) < 0x01400000, "boundary image ends below 20 MiB")
            check(rd(o) == rd(os.path.join(td, "bcout.gba")), "boundary image identical in C")


def corruptions(td, probe, out_p, fused):
    off, size = fr.read_record(fused, fr.locate_record(fused, "x"))
    toff = off + size
    cases = (
        ("trailer byte (magic)", toff + 2, "BAD_TRAILER", "boot check verdict BAD_TRAILER"),
        ("trailer byte (hash field)", toff + 26, "BAD_TRAILER", "boot check verdict BAD_TRAILER"),
        ("sampled game byte", off + fr.win_anchor(size, 3) + 100, "BAD_HASH", "boot check verdict BAD_HASH"),
        ("game code byte", off + 0xAC, "WRONG_HEADER", "boot check verdict WRONG_HEADER"),
        ("unsampled game byte", off + 0x300000 + 0x1234, "OK", "canonical CRC32 does not match"),
        ("base byte", 0x5000, "OK", "base's CRC32 does not match"),
        ("tail pad byte", toff + 64 + 100, "OK", "tail pad is not all 0xFF"),
    )
    for label, at, verdict, msg in cases:
        p = os.path.join(td, "corrupt.gba")
        wr(p, corrupt(fused, at))
        r = run("--check", p)
        check(r.returncode == 1 and msg in r.stderr, f"--check fails on a corrupted {label}: {r.stderr[-160:]}")
        check(info_line(probe, p)["verdict"] == verdict, f"C verdict for a corrupted {label} is {verdict}")
        check(fr.boot_verdict(rd(p), fr.locate_record(rd(p), "x")) == verdict, f"python mirror verdict for a corrupted {label} is {verdict}")
    # an image whose tail pad is cut short: boots (cart reads only the trailer) but --check says so
    p = os.path.join(td, "short.gba")
    wr(p, fused[:-5000])
    r = run("--check", p)
    check(r.returncode == 1 and "trailer says" in r.stderr, "--check fails on a truncated tail pad")


if __name__ == "__main__":
    sys.exit(main())

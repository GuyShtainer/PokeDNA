#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b514f_fruit_measure.py -- B514-F step 1: where do wFruitTreeFlags (4 B) and wDailyFlags1 land in the Gen-2 .sav?

Test tooling only.  Per game: copy the corpus save, boot the retail ROM (RTC pinned), poke the 4 tree bytes to
A5 5A 3C C3 and wDailyFlags1 bit 4, save in game, diff the .sav against the pre-save copy.  The corpus is read-only.

    /usr/local/bin/python3 tools/b514f_fruit_measure.py [gold|crystal ...]        (no -I: the mGBA bindings need the user site)
"""
from __future__ import annotations

import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b509_crystal_proofs as bp  # noqa: E402

GAMES = {
    # name: (rom, save, wDailyFlags1 WRAM, wFruitTreeFlags WRAM, expected daily save off, expected tree save off)
    "gold": ("Gold.gbc", "Gold.sav", 0xD968, 0xD971, 0x27D0, 0x27D9),
    "crystal": ("Crystal.gbc", "Crystal.sav", 0xDC1E, 0xDC27, 0x27AC, 0x27B5),
}
PATTERN = bytes([0xA5, 0x5A, 0x3C, 0xC3])
OUT = bp.MAIN / "tmp" / "b513-f-out" / "measure"


class Gen2(bp.Crystal):
    def __init__(self, rom: str, sav: bytes, outdir: Path, tag: str) -> None:
        gr = bp.need_gb_roundtrip()
        self.gr = gr
        self.out = Path(outdir)
        self.out.mkdir(parents=True, exist_ok=True)
        sp = self.out / f"{tag}_in.sav"
        sp.write_bytes(sav)
        self.g = gr.GbDriver(bp.CORPUS / rom, sp, vendor=bp.VENDOR, log=lambda *a, **k: None, rtc=bp.RTC_TUESDAY)
        self.tag = tag
        self.n = 0


def runs(a: bytes, b: bytes) -> list:
    out, i = [], 0
    n = min(len(a), len(b))
    while i < n:
        if a[i] != b[i]:
            j = i
            while j < n and a[j] != b[j]:
                j += 1
            out.append((i, j))
            i = j
        else:
            i += 1
    return out


def measure(name: str) -> int:
    rom, sav, wd, wt, exp_d, exp_t = GAMES[name]
    c = Gen2(rom, (bp.CORPUS / sav).read_bytes(), OUT, name)
    c.continue_game()
    d0 = c.u8(wd)
    t0 = c.g.read_mem(wt, 4)
    print(f"[{name}] loaded: wDailyFlags1={d0:#04x} wFruitTreeFlags={bytes(t0).hex()} pos={c.mem_pos()}")
    for k, v in enumerate(PATTERN):
        c.poke(wt + k, v)
    c.poke(wd, d0 | 0x10)
    print(f"[{name}] poked: daily={c.u8(wd):#04x} tree={bytes(c.g.read_mem(wt, 4)).hex()}")
    pre = c.sram()
    txt = c.save_in_game()
    print(f"[{name}] save text: {txt[-60:]!r}")
    post = c.sram()
    (OUT / f"{name}_after.sav").write_bytes(c.g.save_bytes())
    for lo, hi in runs(pre, post):
        print(f"[{name}] diff {lo:#06x}..{hi - 1:#06x} ({hi - lo} B): {pre[lo:hi].hex()} -> {post[lo:hi].hex()}")
    ok = post[exp_t:exp_t + 4] == PATTERN and post[exp_d] & 0x10
    print(f"[{name}] expected tree@{exp_t:#06x}={post[exp_t:exp_t + 4].hex()} daily@{exp_d:#06x}={post[exp_d]:#04x}: "
          f"{'MATCH' if ok else 'MISMATCH'}")
    # mirror: search the whole SRAM for the pattern
    hits = [i for i in range(len(post) - 3) if post[i:i + 4] == PATTERN]
    print(f"[{name}] pattern at: {[hex(h) for h in hits]}")
    return 0 if ok else 1


def main(argv: list) -> int:
    rc = 0
    for g in (argv or list(GAMES)):
        rc |= measure(g)
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

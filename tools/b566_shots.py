#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b566_shots.py -- lane B566-A: ten old GitHub issues measured on v3.2.0 (emulator evidence).

    python3 tools/b566_shots.py --delta pokedna-delta-artless.gba --card CARD.gba --out DIR --only ISSUE [--only ISSUE]
    python3 tools/b566_shots.py --delta ... --out DIR --drive GAME "START,DOWN*3,A,shot:x"

--delta  `make delta-artless NOPLANT=1` (the save is the ROM's own flash; fused Gen-3 ROM).
--card   the shipped artless build with only the card driver swapped (tools/b548c_vsd_vehicle.patch), built in a
         scratch copy; needed for anything that writes files.
Each issue group writes to DIR/i<N>/ and depends on no other group.  Corpus saves are only read.  Frames are game
art: DIR must be under tmp/.

Key script tokens (comma separated): KEY or KEY*n (tap, then settle), A+B (chord), w<N> (run N frames),
shot:<name>, film:<KEY>:<N>:<name> (press KEY and keep every one of the next N frames).
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import pdna_paths  # noqa: E402

CORPUS = pdna_paths.roms_dir()
SETTLE = 60


def fuse(vehicle: Path, game: str, sav: bytes, work: Path, stem: str | None = None) -> Path:
    """vehicle + save bytes + <game>.gba -> work/<stem>.gba (mGBA writes its .sav beside it)."""
    work.mkdir(parents=True, exist_ok=True)
    stem = stem or game
    sp, mid, out = work / f"{stem}_in.sav", work / f"{stem}_mid.gba", work / f"{stem}.gba"
    sp.write_bytes(sav)
    for stale in (work / f"{stem}.sav", out):
        stale.unlink(missing_ok=True)
    for cmd in ([sys.executable, str(HERE / "fuse_sav.py"), str(vehicle), str(sp), "-o", str(mid)],
                [sys.executable, str(HERE / "fuse_rom.py"), str(mid), str(CORPUS / f"{game}.gba"),
                 "-o", str(out), "--yes"]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + (r.stdout + r.stderr)[-600:])
    mid.unlink()
    sp.unlink()
    return out


class Drive:
    """A booted session plus the key-script language of this lane."""

    def __init__(self, image: Path, out: Path, prefix: str = "", card: Path | None = None) -> None:
        out.mkdir(parents=True, exist_ok=True)
        self.out = out
        self.mgba = gb_shots.load_mgba()
        self.s = gb_shots.Session(*self.mgba, image, out, prefix, vsd_img=card)
        self.prefix = prefix

    def frame(self):
        return self.s.screen.to_pil().convert("RGB")

    def save(self, name: str) -> Path:
        p = self.out / f"{self.prefix}{name}.png"
        self.frame().save(p)
        return p

    def film(self, key: str, n: int, name: str) -> list:
        """Press `key` and keep each of the next n frames (the key is down for the first 3)."""
        mask = 0
        for k in key.split("+"):
            mask |= gb_shots.KEY[k] if k != "-" else 0
        frames = []
        self.s.core.set_keys(raw=mask)
        for i in range(n):
            if i == gb_shots.HOLD:
                self.s.core.set_keys(raw=0)
            self.s.run(1)
            frames.append(self.frame())
        self.s.core.set_keys(raw=0)
        d = self.out / f"{self.prefix}{name}"
        d.mkdir(exist_ok=True)
        for i, f in enumerate(frames):
            f.save(d / f"f{i:03d}.png")
        return frames

    def keys(self, spec: str, settle: int = SETTLE) -> None:
        for tok in spec.split(","):
            tok = tok.strip()
            if not tok:
                continue
            if tok.startswith("shot:"):
                self.save(tok[5:])
            elif tok.startswith("film:"):
                _, key, n, name = tok.split(":")
                self.film(key, int(n), name)
            elif tok[0] == "w" and tok[1:].isdigit():
                self.s.run(int(tok[1:]))
            else:
                key, _, n = tok.partition("*")
                for _i in range(int(n or 1)):
                    self.s.tap(*key.split("+"), settle=settle)


BOOT = "w120,A,w200"                       # the boot notice, then the box grid


def sheet(cells, out: Path, cols: int = 4, scale: int = 3) -> None:
    """cells: [(png path or PIL image, caption)] -> one 3x nearest contact sheet."""
    from PIL import Image, ImageDraw
    w, h, cap, pad = 240 * scale, 160 * scale, 16, 4
    rows = (len(cells) + cols - 1) // cols
    img = Image.new("RGB", (cols * (w + pad) + pad, rows * (h + cap + pad) + pad), (50, 50, 50))
    d = ImageDraw.Draw(img)
    for i, (src, text) in enumerate(cells):
        im = src if hasattr(src, "resize") else Image.open(src).convert("RGB")
        x, y = pad + (i % cols) * (w + pad), pad + (i // cols) * (h + cap + pad)
        img.paste(im.resize((w, h), Image.NEAREST), (x, y + cap))
        d.text((x + 2, y + 2), text, fill=(255, 255, 0))
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


GROUPS: dict = {}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--delta", type=Path, required=True)
    ap.add_argument("--card", type=Path)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[])
    ap.add_argument("--drive", nargs=2, metavar=("GAME", "KEYS"))
    a = ap.parse_args(argv)
    if a.drive:
        game, spec = a.drive
        work = a.out / "drive"
        img = work / f"{game}.gba"
        if not img.exists():
            img = fuse(a.delta.resolve(), game, (CORPUS / f"{game}.sav").read_bytes(), work)
        (work / f"{game}.sav").unlink(missing_ok=True)
        Drive(img, work).keys(BOOT + "," + spec)
        return 0
    bad = 0
    for name in a.only:
        bad += GROUPS[name](a, a.out.resolve() / f"i{name}") or 0
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

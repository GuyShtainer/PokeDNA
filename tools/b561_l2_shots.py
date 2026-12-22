#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l2_shots.py -- B561-L2: the longer PLACES list and the dungeon line on the region map, shot in mGBA.

Vehicle: `make delta-artless NOPLANT=1` (pokedna-delta-artless.gba) fused with a corpus ROM and its save
(fuse_sav.py, then fuse_rom.py), one image per game, made by --make-images.  States go to the library set
`map-places` (PDNA_STATES_DIR, default <main>/states); a state that still fits the image is loaded, not replayed.

    python3 tools/b561_l2_shots.py --delta pokedna-delta-artless.gba --img-dir DIR --out DIR [--make-images]

Shots (4):  emerald-list (L at the widest region view, cursor on row 9: the list scrolls, both marks),
NAVEL ROCK TOP opened (an event island), DESERT UNDERPASS opened (the largest new map, 139 x 23),
firered-region (cursor on Lavender Town: town and dungeon names on two lines).
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import g3_shots  # noqa: E402
import pdna_states as ps  # noqa: E402
import pdna_paths  # noqa: E402
import gb_contact_sheet  # noqa: E402
import gb_claims  # noqa: E402

BIG, SET = gb_shots.BIG_SETTLE, gb_shots.SETTLE
NAV_MAP = 16                                   # source/pdna_layout.h PDNA_NAV_ITEMS, Gen 3
FR_ZOOM = 3                                    # FireRed boots in a Center (map 4,5): the region view is L x3
ZOOM_OUT = 4                                   # MGFX_ZOOM_MAX: L x4 from 1:1 = the widest region view
SET_NAME = "map-places"
CORPUS = pdna_paths.roms_dir()
ROMS = {"Emerald": "Emerald", "FireRed": "FireRed"}


def make_images(delta: Path, img_dir: Path) -> None:
    img_dir.mkdir(parents=True, exist_ok=True)
    for g in ROMS:
        mid = img_dir / f"{g}-sav.gba"
        out = img_dir / f"{g}.gba"
        subprocess.run([sys.executable, str(HERE / "fuse_sav.py"), str(delta), str(CORPUS / f"{g}.sav"), "-o", str(mid), "--force"], check=True)
        subprocess.run([sys.executable, str(HERE / "fuse_rom.py"), str(mid), str(CORPUS / f"{g}.gba"), "-o", str(out), "--force", "--yes"], check=True)
        mid.unlink()


def boot_map(s) -> None:
    """Fused Gen-3 image: boot notice, A, START, DOWN x16 (Map), A (chooser), A (view)."""
    s.run(300); s.tap("A", settle=300); s.run(200)
    s.tap("START", settle=BIG); s.press_n("DOWN", NAV_MAP, settle=SET)
    s.tap("A", settle=BIG); s.run(200); s.tap("A", settle=BIG); s.run(300)


def to_widest(s, n: int = ZOOM_OUT) -> None:
    for _ in range(n):
        s.tap("L", settle=BIG); s.run(200)


def places_recipe(img: Path, rows_down: int) -> ps.Recipe:
    def fn(s) -> None:
        boot_map(s); to_widest(s)
        s.tap("L", settle=BIG); s.run(100)       # at the widest view L opens PLACES
        s.press_n("DOWN", rows_down, settle=SET); s.run(30)
    return ps.Recipe(save=f"Emerald.sav+Emerald.gba (fused {img.name})", fn=fn,
                     text=f"run 300, A, run 200, START, DOWN x16 (Map), A, A, L x{ZOOM_OUT} (widest region view), L (PLACES), DOWN x{rows_down}")


class Rig:
    def __init__(self, core, image, img: Path, out: Path, prefix: str) -> None:
        out.mkdir(parents=True, exist_ok=True)
        self.img, self.out = img, out
        self.s = gb_shots.Session(core, image, img, out, prefix)
        self.frames: list[tuple[Path, str]] = []

    def shot(self, name: str, caption: str, **kw) -> Path:
        p = self.s.shot(name, caption, **kw)
        self.frames.append((p, caption))
        return p

    def has(self, text: str) -> bool:
        return bool(gb_claims.find(self.s.screen.to_pil().convert("RGB"), text))

    def mem32(self, sym: str) -> int:
        a = g3_shots.sym_addr(self.img, sym)[0]
        m = self.s.core.memory.u8
        v = sum((m[a + i] & 0xFF) << (8 * i) for i in range(4))
        return v - (1 << 32) if v & (1 << 31) else v


def save_png(rig: Rig, name: str) -> None:
    rig.s.screen.to_pil().convert("RGB").save(ps.state_path(SET_NAME, name).with_suffix(".png"))


def run_emerald(core, image, img_dir: Path, out: Path) -> list:
    img = img_dir / "Emerald.gba"
    frames = []
    # row 9 = index 8 (NAVEL ROCK BOTTOM): the list has scrolled, "^" above, "v" below
    def fresh(tag: str) -> Rig:
        return Rig(core, image, img, out / "emerald", f"em_{tag}_")
    rig = fresh("list")
    ps.start_from(rig.s, SET_NAME, "emerald-list", places_recipe(img, 8),
                  what="Emerald map viewer, PLACES list (21 rows) with the cursor on row 9 (NAVEL ROCK BOTTOM): scrolled, ^ and v marks")
    save_png(rig, "emerald-list")
    rig.shot("01_list_row9", "Emerald PLACES list, cursor on row 9 (NAVEL ROCK BOTTOM, rows 2-9 shown): list scrolled, ^ above and v below", allow_same=True)
    frames += rig.frames
    for tag, up, down, want, cap in (
            ("02_navel_top", 1, 0, "NAVEL ROCK TOP", "A on NAVEL ROCK TOP (26.75): an event island opens in the tile view"),
            ("03_underpass", 0, 9, "DESERT UNDERPASS", "A on DESERT UNDERPASS (24.98, 139 x 23): the largest new map opens (or is refused)")):
        r = fresh(tag)
        ps.start_from(r.s, SET_NAME, "emerald-list", places_recipe(img, 8), what="(loaded)")
        r.s.press_n("UP", up, settle=SET); r.s.press_n("DOWN", down, settle=SET); r.s.run(30)
        r.shot(tag + "_pick", f"cursor on {want} before A", allow_same=True)
        r.s.tap("A", settle=BIG * 4); r.s.run(900)
        r.shot(tag, cap, allow_same=True)
        frames += r.frames[1:]
    return frames


def run_firered(core, image, img_dir: Path, out: Path) -> list:
    img = img_dir / "FireRed.gba"
    rig = Rig(core, image, img, out / "firered", "fr_")
    s = rig.s

    def fn(sess) -> None:
        boot_map(sess); to_widest(sess, FR_ZOOM)
        sess.run(200)
        # walk the cursor to Lavender Town (grid 18,6) by reading the cursor cell back
        for _ in range(60):
            x, y = rig.mem32("s_cgx"), rig.mem32("s_cgy")
            if (x, y) == (18, 6):
                break
            key = "RIGHT" if x < 18 else "LEFT" if x > 18 else "DOWN" if y < 6 else "UP"
            sess.tap(key, settle=2); sess.run(20)
        sess.run(60)
    rec = ps.Recipe(save=f"FireRed.sav+FireRed.gba (fused {img.name})", fn=fn,
                    text=f"run 300, A, run 200, START, DOWN x16 (Map), A, A, L x{FR_ZOOM} (FireRed starts in a Pokemon Center: the region view is 3 steps out), then D-pad until the cursor cell reads (18,6) (Lavender Town)")
    ps.start_from(s, SET_NAME, "firered-region", rec,
                  what="FireRed region map, widest view, cursor on Lavender Town: town and dungeon names on two lines")
    save_png(rig, "firered-region")
    print("  cursor cell:", rig.mem32("s_cgx"), rig.mem32("s_cgy"))
    rig.shot("04_lavender", "FireRed region map, cursor on Lavender Town: town line, then the dungeon name on the middle line", allow_same=True)
    return rig.frames


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--delta", type=Path)
    ap.add_argument("--img-dir", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--make-images", action="store_true")
    a = ap.parse_args(argv)
    if a.make_images:
        make_images(a.delta, a.img_dir)
    core, image = gb_shots.load_mgba()
    a.out.mkdir(parents=True, exist_ok=True)
    frames = run_emerald(core, image, a.img_dir, a.out) + run_firered(core, image, a.img_dir, a.out)
    sheet = a.out / "sheet-b561-l2.png"
    gb_contact_sheet.render_sheet(frames, sheet, scale=3, cols=2)
    print("sheet:", sheet)
    return 0


if __name__ == "__main__":
    sys.exit(main())

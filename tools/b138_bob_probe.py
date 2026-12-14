#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b138_bob_probe.py -- B138: does the Pokedex grid's icon-bob redraw show a wave on mGBA?

Boots a fused delta-artless image, opens the dex grid (state library set `dex-bob`), then captures EVERY frame
(stride 1) for N frames.  A tick = a run of frames where the grid area changes.  For each tick the cells whose
pixels differ between the steady frame before and after are the "changing" cells; each frame of the tick
classifies each changing cell as OLD (equals the before pose), NEW (equals the after pose) or TORN (neither:
rows from both).  A frame is MIXED when the changing cells are not all old and not all new.

    python3 -I tools/b138_bob_probe.py IMAGE.gba --game emerald|gold --out DIR [--frames 220] [--tag NAME]

Writes DIR/<tag>-report.json, DIR/<tag>-strip.png (the first full tick, 3x nearest, changing cells boxed:
red = old, green = new, yellow = torn) and prints one table per tick.  The perf `bob.dex` line is read from
mGBA's log after leaving the dex.  Never touches the SD or the corpus; run it on a delta-artless image only.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import perf_parity  # noqa: E402
import pdna_states as ps  # noqa: E402

COLS, ROWS = 7, 3                 # source/pdna_pick.c dex_geom: 7x3 cells
PITCH_X, PITCH_Y = 33, 34
ORIGIN_X, ORIGIN_Y = 8, 24
CELL = 32
MAX_GAP = 3                       # frames without change that still belong to one tick
EM_PAGE_DOWNS = 76                # Emerald.sav: 76 DOWN presses land on the page with 15 of 21 cells caught (pokeball template scan)
NAV_DEX = 6                       # START menu row Pokedex (Gen 3 and Gen 1/2 mounts)
STATE_SET = "dex-bob"
VENDOR = "/Users/guyshtainer/VSCodeProjects/gba-toolkit/projects/rec2mp4/vendor"
BOX_COLOUR = {"old": (255, 0, 0), "new": (0, 255, 0), "torn": (255, 255, 0)}

Cell = tuple[int, int]            # (col, row)


def cell_box(cell: Cell) -> tuple[int, int, int, int]:
    col, row = cell
    assert 0 <= col < COLS and 0 <= row < ROWS
    x = ORIGIN_X + col * PITCH_X
    y = ORIGIN_Y + row * PITCH_Y
    return (x, y, x + CELL, y + CELL)


def all_cells() -> list[Cell]:
    return [(c, r) for r in range(ROWS) for c in range(COLS)]


def grid_box() -> tuple[int, int, int, int]:
    return (0, ORIGIN_Y - 2, 240, ORIGIN_Y + ROWS * PITCH_Y)


def crops(img) -> dict:
    """Per-cell raw bytes of one frame (PIL RGB image)."""
    return {cell: img.crop(cell_box(cell)).tobytes() for cell in all_cells()}


def torn_rows(img, ref_old, ref_new, cell: Cell) -> "tuple[int, int]":
    """(rows matching old, rows matching new) of one cell against the two reference crops (raw RGB bytes)."""
    box = cell_box(cell)
    data = img.crop(box).tobytes()
    stride = CELL * 3
    n_old = n_new = 0
    for r in range(CELL):
        row = data[r * stride:(r + 1) * stride]
        n_old += row == ref_old[r * stride:(r + 1) * stride]
        n_new += row == ref_new[r * stride:(r + 1) * stride]
    return n_old, n_new


def find_ticks(frame_crops: list, grid_bytes: list) -> list:
    """[(first_changed_index, last_changed_index)] of every complete tick (not touching the capture's ends)."""
    changed = [i for i in range(1, len(grid_bytes)) if grid_bytes[i] != grid_bytes[i - 1]]
    ticks: list = []
    for i in changed:
        if ticks and i - ticks[-1][1] <= MAX_GAP:
            ticks[-1][1] = i
        else:
            ticks.append([i, i])
    return [(a, b) for a, b in ticks if a >= 1 and b < len(grid_bytes) - 1]


def classify_tick(frame_crops: list, first: int, last: int) -> dict:
    """Per-frame class of every changing cell for the tick spanning frames first..last (pre = first-1, post = last)."""
    pre, post = frame_crops[first - 1], frame_crops[last]
    changing = [c for c in all_cells() if pre[c] != post[c]]
    frames = []
    for i in range(first - 1, last + 1):
        cls = {}
        for c in changing:
            cur = frame_crops[i][c]
            cls[c] = "old" if cur == pre[c] else "new" if cur == post[c] else "torn"
        n_old = sum(v == "old" for v in cls.values())
        n_new = sum(v == "new" for v in cls.values())
        n_torn = len(cls) - n_old - n_new
        mixed = n_torn > 0 or (n_old > 0 and n_new > 0)
        frames.append({"frame": i, "old": n_old, "new": n_new, "torn": n_torn, "mixed": mixed, "cls": cls})
    return {"first": first, "last": last, "changing": changing, "frames": frames}


def summarize_tick(tick: dict) -> dict:
    mixed = [f["frame"] for f in tick["frames"] if f["mixed"]]
    order = []
    for f in tick["frames"]:
        for c, v in f["cls"].items():
            if v != "old" and c not in order:
                order.append(c)
    return {
        "first_frame": tick["first"], "last_frame": tick["last"], "changing_cells": len(tick["changing"]),
        "mixed_frames": len(mixed), "first_mixed": mixed[0] if mixed else None,
        "last_mixed": mixed[-1] if mixed else None,
        "torn_per_frame": [f["torn"] for f in tick["frames"]],
        "frames_span": tick["last"] - tick["first"] + 1,
        "cell_order": [f"{c[0]},{c[1]}" for c in order],
        "per_frame": [(f["frame"], f["old"], f["new"], f["torn"]) for f in tick["frames"]],
    }


def make_strip(images: list, tick: dict, path: Path, scale: int = 3) -> None:
    """3x nearest strip of grid crops for the tick's frames, changing cells boxed by class, two frames per row."""
    from PIL import Image, ImageDraw
    gx0, gy0, gx1, gy1 = grid_box()
    tile_w, tile_h = (gx1 - gx0) * scale, (gy1 - gy0) * scale
    n = len(tick["frames"])
    per_row = 2
    rows = (n + per_row - 1) // per_row
    sheet = Image.new("RGB", (tile_w * per_row + 4 * (per_row - 1), (tile_h + 14) * rows), (40, 40, 40))
    draw = ImageDraw.Draw(sheet)
    for k, f in enumerate(tick["frames"]):
        tile = images[f["frame"]].crop(grid_box()).resize((tile_w, tile_h), Image.NEAREST)
        td = ImageDraw.Draw(tile)
        for c, v in f["cls"].items():
            x0, y0, x1, y1 = cell_box(c)
            td.rectangle([(x0 - gx0) * scale, (y0 - gy0) * scale, (x1 - gx0) * scale - 1, (y1 - gy0) * scale - 1],
                         outline=BOX_COLOUR[v], width=2)
        ox, oy = (k % per_row) * (tile_w + 4), (k // per_row) * (tile_h + 14)
        sheet.paste(tile, (ox, oy + 14))
        draw.text((ox + 2, oy + 1), f"frame {f['frame']}  old {f['old']} new {f['new']} torn {f['torn']}",
                  fill=(255, 255, 255))
    sheet.save(path)


def recipe_for(game: str, image: Path) -> ps.Recipe:
    def boot(session) -> None:
        if game == "emerald":
            session.run(300)
            session.tap("A", settle=300)
            session.run(200)
        else:
            session.run(700)
            session.run(300)
    steps = (ps.tap("START", 40), ps.press("DOWN", NAV_DEX, 12), ps.tap("A", 40))
    if game == "gold":
        steps += (ps.run(300), ps.tap("A", 300))
    else:
        steps += (ps.press("DOWN", EM_PAGE_DOWNS, 4), ps.run(200))
    text = {"emerald": "run 300, A (boot notice), run 200, then ",
            "gold": "run 700, run 300 (Gold.sav + Emerald ROM icons, no Gold ROM), then "}[game]
    return ps.Recipe(save=f"{game}.sav (fused {image.name})", steps=steps, fn=boot,
                     text=text + ps.Recipe("", steps).describe().split(": ", 1)[1])


def perf_lines(lines: list, since: int) -> list:
    return [m.strip() for m in lines[since:] if "bob.dex" in m]


def run_probe(image: Path, game: str, out: Path, frames: int, tag: str, suffix: str = "") -> dict:
    core_mod, image_mod, lines = perf_parity.load_mgba_capturing(VENDOR)
    out.mkdir(parents=True, exist_ok=True)
    s = gb_shots.Session(core_mod, image_mod, image, out, f"{tag}_")
    mark = len(lines)
    res = ps.start_from(s, STATE_SET, f"{game}-dex-grid{suffix}", recipe_for(game, image),
                        what=f"{game.capitalize()} Pokedex grid page 1 (delta-artless image, bob running), idle",
                        mgba_ver=ps.mgba_version())
    print(f"state {STATE_SET}/{game}-dex-grid{suffix}: loaded={res.loaded} ({res.reason})", flush=True)
    images, frame_crops, grid_bytes = [], [], []
    for _ in range(frames):
        s.run(1)
        img = s.screen.to_pil().convert("RGB")
        images.append(img)
        frame_crops.append(crops(img))
        grid_bytes.append(img.crop(grid_box()).tobytes())
    s.tap("B", settle=200)
    s.run(200)
    perf = perf_lines(lines, mark)
    ticks = [classify_tick(frame_crops, a, b) for a, b in find_ticks(frame_crops, grid_bytes)]
    rep = {"image": image.name, "game": game, "frames": frames, "perf": perf,
           "art_cells": sum(1 for c in all_cells() if frame_crops[0][c] != frame_crops[0][(0, 0)] or c == (0, 0)),
           "ticks": [summarize_tick(t) for t in ticks]}
    if ticks:
        make_strip(images, ticks[0], out / f"{tag}-strip.png")
        if len(ticks) > 1:
            make_strip(images, ticks[1], out / f"{tag}-strip2.png")
    (out / f"{tag}-report.json").write_text(json.dumps(rep, indent=1))
    return rep


def print_report(rep: dict) -> None:
    print(f"== {rep['game']} {rep['image']}: {rep['frames']} frames, {len(rep['ticks'])} complete ticks ==")
    for k, t in enumerate(rep["ticks"]):
        print(f" tick {k}: frames {t['first_frame']}..{t['last_frame']} (span {t['frames_span']}), changing cells "
              f"{t['changing_cells']}, mixed frames {t['mixed_frames']} (first {t['first_mixed']}, last {t['last_mixed']}), "
              f"torn/frame {t['torn_per_frame']}")
        print(f"   order {' '.join(t['cell_order'])}")
        print(f"   (frame, old, new, torn) {t['per_frame']}")
    for line in rep["perf"]:
        print(" perf:", line)


def main(argv: "list[str]") -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("image", type=Path)
    ap.add_argument("--game", choices=("emerald", "gold"), required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--frames", type=int, default=220)
    ap.add_argument("--tag", default=None)
    ap.add_argument("--state-suffix", default="", help="state name suffix for a prototype image, e.g. -fence")
    a = ap.parse_args(argv[1:])
    if not a.image.is_file():
        print(f"no image {a.image}", file=sys.stderr)
        return 2
    rep = run_probe(a.image, a.game, a.out, a.frames, a.tag or a.game, a.state_suffix)
    print_report(rep)
    return 0 if rep["ticks"] else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))

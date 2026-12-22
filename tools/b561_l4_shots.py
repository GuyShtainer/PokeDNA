#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l4_shots.py -- B561-L4: the male and female sign in both PokeDNA fonts, shot headlessly in mGBA.

Vehicle: this tree's pokedna-delta-artless.gba (`make delta-artless NOPLANT=1`) fused with the corpus Emerald.sav
(tools/fuse_sav.py, no game ROM registered, so the species picker is the TEXT LIST, not the icon grid).
Route (the b218 idea in tools/g3_shots.py, re-measured on this save): A (dismiss "ITEMS WAITING") -> R x6 (box 7,
0 of 30 filled, cursor on an empty cell) -> A (cell menu) -> A (CREATE, pick_species(1), cursor on No.001) -> DOWN x28 (No.029 NIDORAN female) / x31 (No.032 NIDORAN male).
  Top line "No.NN  NIDORAN<sign>" = ui_text (the FIXED sys8 font; the sign is our glyph plotted into a space).
  Rows = sp_row -> ui_ptext_fit (the PROPORTIONAL font; the sign is glyph 128/129 of ui_font.c); one row is selected.
States (library set `ui-text`): nidoran-picker (No.029), nidoran-m-picker (No.032).

    python3 tools/b561_l4_shots.py --image pokedna-delta-artless.gba --out DIR

PDNA_STATES_DIR picks the state library (default: the repo's states/).  Retail art never enters the repo: DIR is under tmp/.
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
import gb_claims  # noqa: E402
import gb_contact_sheet  # noqa: E402
import pdna_states as ps  # noqa: E402

BIG = gb_shots.BIG_SETTLE
SET_NAME = "ui-text"
HDR_X, HDR_Y = 4, 2                 # pdna_pick.c: ui_text(4, 2, UI_TITLE, "No.%u  %s")
SIGN_INDEX = len("No.29  NIDORAN")  # fixed-font cell of the sign (8 px per cell)


def roms_dir() -> Path:
    toolkit = os.environ.get("PDNA_TOOLKIT", str(HERE.parent.parent.parent))
    return Path(os.environ.get("PDNA_ROMS", str(Path(toolkit) / "roms")))


def fuse(image: Path, out_dir: Path) -> Path:
    """Fuse the corpus Emerald.sav onto the delta-artless image (the save is only read; the fused copy is new)."""
    fused = out_dir / "ui_text_emerald.gba"
    subprocess.run([sys.executable, str(HERE / "fuse_sav.py"), str(image), str(roms_dir() / "Emerald.sav"),
                    "-o", str(fused)], check=True, capture_output=True)
    return fused


def reach_picker(s: "gb_shots.Session", downs: int) -> None:
    """Box screen -> the species picker (text list) with the cursor `downs` rows below No.001."""
    s.tap("A", settle=BIG)              # the "ITEMS WAITING" notice this save opens with
    s.press_n("R", 6, settle=BIG)       # box 7: empty (0/30), the cursor starts on its first, empty cell
    s.tap("A", settle=BIG)              # empty cell -> EMPTY / CREATE / PASTE / CANCEL
    s.tap("A", settle=BIG)              # CREATE -> pick_species(1)
    s.press_n("DOWN", downs)
    s.run(60)


def header_sign_ink(img, glyph_code: int) -> int:
    """How many of the sign glyph's own ink pixels sit, in one colour, at the header cell where ui_text plots it."""
    rows = gb_claims.UI_FONT_BITS[(glyph_code - 32) * 8:(glyph_code - 32) * 8 + 8]
    x0 = HDR_X + 8 * SIGN_INDEX
    px = img.load()
    want = [(c, r) for r in range(8) for c in range(8) if rows[r] >> c & 1]
    cols = {px[x0 + c, HDR_Y + r] for c, r in want}
    others = {px[x0 + c, HDR_Y + r] for r in range(8) for c in range(8) if not rows[r] >> c & 1 and c < 6}
    if len(cols) != 1 or cols & others:
        raise RuntimeError(f"header sign cell at x={x0}: ink colours {cols}, background colours {others}")
    return len(want)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--image", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    a = ap.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    fused = fuse(a.image, a.out)
    frames = []
    for state, downs, code, label in (("nidoran-picker", 28, 129, "No.029 NIDORAN female"),
                                      ("nidoran-m-picker", 31, 128, "No.032 NIDORAN male")):
        s = gb_shots.Session(core_mod, image_mod, fused, a.out, "b561l4_")
        rec = ps.Recipe(save="Emerald.sav fused onto delta-artless (no game ROM)",
                        fn=lambda sess, d=downs: reach_picker(sess, d),
                        text=f"boot; A, R x6, A (cell menu), A (CREATE), DOWN x{downs}")
        res = ps.start_from(s, SET_NAME, state, rec,
                            what=f"species picker as the TEXT list (no game ROM), cursor on {label}: header "
                                 f"(fixed font) and rows (proportional font) both show the sign")
        print(f"[{state}] {'loaded' if res.loaded else 'made'} ({res.reason})")
        p = s.shot(state, f"species picker text list, cursor on {label}: sign in the header (fixed font) "
                          f"and in the selected + neighbouring rows (proportional font)", allow_same=True)
        from PIL import Image
        n = header_sign_ink(Image.open(p).convert("RGB"), code)
        print(f"  header sign glyph {code}: {n} ink pixels found in one colour at x={HDR_X + 8 * SIGN_INDEX}")
        frames.append((p, f"{label}: header + rows"))
    gb_contact_sheet.render_sheet(frames, a.out / "sheet-b561-l4.png", scale=3, cols=2)
    print("sheet:", a.out / "sheet-b561-l4.png")
    return 0


if __name__ == "__main__":
    sys.exit(main())

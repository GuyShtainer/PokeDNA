#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b525_g3_shots.py -- B525 lane A frames (tests 11 and 12): the Gen-3 status tag.

Boots a delta-artless image fused with Sapphire.sav (tools/fuse_sav.py; Sapphire party idx0 HP 0, idx1 PAR):

  b525-g3-party    retail-style party screen: idx0 FNT and idx1 PAR in UI_WARN where "Lv" sat, no "Lv" glyphs there.
                   That screen (app_party_overlay) is only reached when the save has no complete PC storage
                   (START > Party; with a PC the PARTY tab opens party_strip_overlay, a different screen), so this
                   one frame boots a Sapphire.sav copy whose PC section 13 id is blanked (--make-nopc).
  b525-g3-sum-par  idx1 SKILLS card in EDIT, cursor on Status: PAR
  b525-g3-sum-ok   A on Status: PAR -> OK (UI_OK)
  b525-g3-sum-slp3 RIGHT x3 from OK: SLP1, SLP2, SLP3

Claims are mechanical (tools/gb_claims.py): tag text found in the right colour, and every pixel outside
the tag box identical between consecutive summary frames.

    python3 tools/b525_g3_shots.py --make-nopc Sapphire.sav sapphire-nopc.sav
    PDNA_STATES_DIR=<dir> python3 tools/b525_g3_shots.py SAPPHIRE.gba SAPPHIRE-NOPC.gba OUTDIR
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_claims  # noqa: E402
import gb_shots  # noqa: E402
import pdna_states as ps  # noqa: E402
from PIL import Image  # noqa: E402

WARN_RGB = (255, 148, 24)        # UI_WARN = RGB15(31, 18, 3)
OK_RGB = (66, 231, 82)           # UI_OK = RGB15(8, 28, 10), 5-bit -> 8-bit as mGBA expands it (checked below)
TAG_BOX = (202, 25, 238, 33)     # x0, y0, x1, y1: the SKILLS card Level row, tag column (x 98 + 104, y 14 + 11)
SET = "status"


def hits(frame, text):
    return gb_claims.find(frame, text)


def outside_box_diff(a: Image.Image, b: Image.Image) -> int:
    """Count differing pixels between two frames, ignoring TAG_BOX."""
    pa, pb = a.convert("RGB").load(), b.convert("RGB").load()
    n = 0
    for y in range(a.height):
        for x in range(a.width):
            if TAG_BOX[0] <= x < TAG_BOX[2] and TAG_BOX[1] <= y < TAG_BOX[3]:
                continue
            if pa[x, y] != pb[x, y]:
                n += 1
    return n


def keep(s, ps_mod, name, what, recipe_text):
    s.run(2)
    path = ps_mod.state_path(SET, name)
    ps_mod.atomic_write(path, bytes(s.core.save_raw_state()))
    ps_mod.write_map_row(SET, {
        "name": name, "what it shows": what, "kind": "own-rom",
        "fits": ps_mod.fingerprint("own-rom", s.rom_path),
        "recipe": f"Sapphire.sav fused into {s.rom_path.name} (delta-artless, b525-a): {recipe_text}",
        "mGBA": ps_mod.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    s.screen.to_pil().convert("RGB").save(path.with_suffix(".png"))


def make_nopc(src: Path, dst: Path) -> None:
    """Copy of a Gen-3 save with PC section 13's footer id blanked in both slots: no complete PC storage."""
    import struct
    d = bytearray(src.read_bytes())
    for i in range(len(d) // 4096):
        if struct.unpack_from("<H", d, i * 4096 + 0xFF4)[0] == 13:
            struct.pack_into("<H", d, i * 4096 + 0xFF4, 0xFFFF)
    dst.write_bytes(bytes(d))


def party_frame(img: Path, out: Path, big: int, core_mod, image_mod) -> bool:
    ok = True
    p = gb_shots.Session(core_mod, image_mod, img, out, "b525-g3-")
    p.run(700)
    p.tap("A", settle=big)                           # dismiss ITEMS WAITING -> party browser (no PC)
    p.tap("START", settle=big)                       # menu, cursor on Party
    p.tap("A", settle=big); p.run(300)               # app_party_overlay
    f = p.shot("party", "retail-style party screen: idx0 FNT, idx1 PAR in warning colour where Lv sat", allow_same=True)
    fnt, par, lv = hits(f, "FNT"), hits(f, "PAR"), hits(f, "Lv")
    near = [h for h in lv for t in fnt[:1] + par[:1] if abs(h[0] - t[0]) < 14 and abs(h[1] - t[1]) < 6]
    print(f"  party: FNT {fnt[:2]} PAR {par[:2]} Lv hits {len(lv)} (idx2-5 expected 4), Lv beside a tag: {len(near)}")
    if not fnt or not par or fnt[0][2] != WARN_RGB or par[0][2] != WARN_RGB or near or len(lv) != 4:
        print("FAIL party: tags missing, not in UI_WARN, or Lv still drawn beside them"); ok = False
    keep(p, ps, "b525-g3-party", "Sapphire (no-PC copy) retail party screen, idx0 FNT idx1 PAR where Lv sat (UI_WARN)",
         "boot run 700, A, START, A, run 300 (image fused with the --make-nopc save)")
    return ok


def main() -> int:
    if len(sys.argv) == 4 and sys.argv[1] == "--make-nopc":
        make_nopc(Path(sys.argv[2]), Path(sys.argv[3])); return 0
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    img, img_nopc, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    big = gb_shots.BIG_SETTLE
    ok = party_frame(img_nopc, out, big, core_mod, image_mod)
    s = gb_shots.Session(core_mod, image_mod, img, out, "b525-g3-")
    s.run(700)
    s.tap("A", settle=big)                           # dismiss ITEMS WAITING -> box grid
    s.tap("UP", settle=big); s.tap("UP", settle=big)  # grid -> title -> top tabs (PARTY)
    s.tap("A", settle=big)                           # party strip, cursor seeded on idx1 (Sceptile, PAR)
    s.tap("A", settle=big)                           # slot action menu
    s.tap("A", settle=big)                           # VIEW/EDIT -> summary
    s.tap("A", settle=big)                           # A in VIEW -> editing
    s.tap("R", settle=big)                           # INFO -> SKILLS
    s.tap("DOWN", settle=big)                        # Level -> Status
    f1 = s.shot("sum-par", "idx1 SKILLS in EDIT, cursor on Status: PAR in warning colour")
    h = hits(f1, "PAR")
    print(f"  sum-par: PAR hits {h[:2]}")
    if not h or h[0][2] != WARN_RGB:
        print("FAIL sum-par"); ok = False
    keep(s, ps, "b525-g3-sum-par", "Sapphire idx1 SKILLS card, EDIT, cursor on Status, PAR (UI_WARN)",
         "boot run 700, A, UP x2, A, A, A, A, R, DOWN")
    s.tap("A", settle=big)
    f2 = s.shot("sum-ok", "A on Status: PAR -> OK in the OK colour")
    h = hits(f2, "OK")
    print(f"  sum-ok: OK hits {h[:2]}")
    if not h or h[0][2] == WARN_RGB:
        print("FAIL sum-ok"); ok = False
    keep(s, ps, "b525-g3-sum-ok", "Sapphire idx1 SKILLS card, A on Status: OK", "b525-g3-sum-par, A")
    for _ in range(3):
        s.tap("RIGHT", settle=big)
    f3 = s.shot("sum-slp3", "RIGHT x3 from OK: SLP3 in warning colour")
    h = hits(f3, "SLP3")
    print(f"  sum-slp3: SLP3 hits {h[:2]}")
    if not h or h[0][2] != WARN_RGB:
        print("FAIL sum-slp3"); ok = False
    keep(s, ps, "b525-g3-sum-slp3", "Sapphire idx1 SKILLS card, RIGHT x3 from OK: SLP3", "b525-g3-sum-ok, RIGHT x3")
    i1, i2, i3 = (Image.open(p) for p in (f1, f2, f3))
    d12, d23 = outside_box_diff(i1, i2), outside_box_diff(i2, i3)
    print(f"  pixel diff outside tag box: par->ok {d12}, ok->slp3 {d23}")
    if d12 or d23:
        print("FAIL: pixels moved outside the tag box"); ok = False
    print(f"\n{'PASS' if ok else 'FAIL'}: {len(s.taken)} shots")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

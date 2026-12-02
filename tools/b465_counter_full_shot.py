#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b465_counter_full_shot.py -- B465 (P470-ENDFIX-B): a Game Boy lift with bank.meta at 0xFFFFFFFF must show the Bank
counter-full panel, not "Could not write to the card".

Vehicle: a delta-artless image fused with one Game Boy ROM+save (tools/make_r1_fixture.py's r1-xfer.gba works: Gold on picker
row 1).  The runner builds its own --vsd image from a template tree holding /PokeDNA/bank/bank.meta with the serial counter
(bytes 10..13) at 0xFFFFFFFF, grabs Gold BOX1 slot 0, lifts it into the Bank and expects the panel.  Exit 1 when a claim fails.

    python3 tools/b465_counter_full_shot.py --image r1-xfer.gba --out DIR
"""
from __future__ import annotations

import argparse
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_shots     # noqa: E402
import dgb_shots    # noqa: E402

BANK_BOXES = 16


def meta_bytes(serial: int) -> bytes:
    """bank.meta as pdna_bank.c meta_save() writes it: "PKVBNK", version 2, 16 boxes, LE serial at 10..13, 16 x (9 name + 1 wp)."""
    b = bytearray(16 + BANK_BOXES * 10)
    b[0:6] = b"PKVBNK"
    b[8], b[9] = 2, BANK_BOXES
    b[10:14] = serial.to_bytes(4, "little")
    return bytes(b)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--image", type=Path, required=True)
    ap.add_argument("--out", type=Path, default=Path("/tmp/b465_out"))
    ap.add_argument("--serial", type=lambda v: int(v, 0), default=0xFFFFFFFF)
    ap.add_argument("--which", default="gold")
    a = ap.parse_args()
    core_mod, image_mod = gb_shots.load_mgba()
    a.out.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp(prefix="b465_"))
    tree = tmp / "tmpl"
    (tree / "PokeDNA" / "bank").mkdir(parents=True)
    (tree / "PokeDNA" / "bank" / "bank.meta").write_bytes(meta_bytes(a.serial))
    img = dgb_shots._vsd_mkimg_from_tree(tmp / "sd16.img", tree)
    s = gb_shots.Session(core_mod, image_mod, a.image, a.out, "b465_", vsd_img=img)
    print(f"== B465: GB lift with bank.meta serial {a.serial:#x} ==")
    dgb_shots.boot_to_gb_session(s, a.image, which=a.which)
    s.shot("00_grid", "B465: the Game Boy box grid, cursor on slot 0", allow_same=True)
    s.tap("SEL", settle=100)
    s.tap("A", settle=150)
    s.shot("01_grabbed", "B465: SEL -> MOVE, A grabs slot 0 (footer 'A drop  B cancel')", claim=["A drop  B cancel"])
    s.tap("UP", settle=gb_shots.BIG_SETTLE); s.run(60)
    s.tap("UP", settle=150); s.run(100)
    s.shot("02_bank_hop", "B465: 2 x UP, still carrying, on the Bank grid")
    s.tap("A", settle=gb_shots.BIG_SETTLE); s.run(100)
    s.shot("03_drop", "B465: A on the empty Bank cell (the one-time origin prompt, or already the refusal)", allow_same=True)
    s.tap("A", settle=gb_shots.BIG_SETTLE); s.run(200)
    s.shot("04_refusal", "B465: the lift is refused with the counter-full panel, not the card text",
           allow_same=True, claim=["The Bank counter is full.", "Nothing moved. Not the card."],
           claim_absent=["Could not write to the card"])
    gb_shots.flush_live_vsd_sessions()
    ok = not s.any_claim_failed
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

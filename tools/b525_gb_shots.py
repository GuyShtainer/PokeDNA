#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b525_gb_shots.py -- B525 lane B frames (tests 13 and 14): the Game Boy Status row on the summary INFO card.

Images are `make delta-artless` fused with ONE Game Boy ROM+save each (tools/fuse_gb.py), so the boot lands on
the box grid with no picker:

  b525-g1-box-frz    Red.sav box 2 idx1 (FRZ 0x20): INFO card, "FRZ" in UI_WARN
  b525-g1-box-ok     EDIT, cursor on Status, A: "OK" in UI_OK
  b525-g2-party-psn  Gold.sav with party idx0 := PSN (tools: host_gbsurgery_tool --op mstatus party 0 8):
                     INFO card, "PSN" Status row in UI_WARN

    python3 tools/b525_gb_shots.py RED_FUSED.gba GOLD_PSN_FUSED.gba OUTDIR
"""
from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_claims  # noqa: E402
import gb_shots  # noqa: E402
import pdna_states as ps  # noqa: E402

WARN_RGB = (255, 148, 24)        # UI_WARN = RGB15(31, 18, 3)
SET = "status"


def keep(s, name, what, recipe):
    s.run(2)
    path = ps.state_path(SET, name)
    ps.atomic_write(path, bytes(s.core.save_raw_state()))
    ps.write_map_row(SET, {
        "name": name, "what it shows": what, "kind": "own-rom",
        "fits": ps.fingerprint("own-rom", s.rom_path),
        "recipe": f"{s.rom_path.name} (delta-artless + fuse_gb, b525-b): {recipe}",
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    s.screen.to_pil().convert("RGB").save(path.with_suffix(".png"))


def first(frame, text):
    h = gb_claims.find(frame, text)
    return h[0] if h else None


def main() -> int:
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    red, gold, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    out.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod = gb_shots.load_mgba()
    big = gb_shots.BIG_SETTLE
    ok = True
    # ---- Red box 2 idx1 (FRZ) ----
    s = gb_shots.Session(core_mod, image_mod, red, out, "b525-g1-")
    s.run(700); s.run(gb_shots.BIG_SETTLE)
    s.tap("R", settle=big)                  # box 2
    s.tap("RIGHT", settle=big)              # idx1
    s.tap("A", settle=big)                  # slot menu
    s.tap("A", settle=big)                  # VIEW/EDIT -> summary (INFO)
    f1 = s.shot("box-frz", "Red box 2 idx1 INFO card: Status FRZ in the warning colour")
    h = first(f1, "FRZ"); print(f"  box-frz: FRZ {h}")
    if not h or h[2] != WARN_RGB:
        print("FAIL box-frz"); ok = False
    keep(s, "b525-g1-box-frz", "Red box 2 idx1 summary INFO, Status FRZ (UI_WARN)",
         "boot, run 700, R, RIGHT, A, A")
    s.tap("A", settle=big)                  # VIEW -> EDIT
    for _ in range(int(__import__("os").environ.get("B525_DOWNS", "4"))):
        s.tap("DOWN", settle=big)           # cursor to the last-registered row (Status)
    f2 = s.shot("box-edit", "EDIT, cursor expected on Status")
    s.tap("A", settle=big)                  # FRZ -> OK
    f3 = s.shot("box-ok", "A on Status: FRZ -> OK in the OK colour")
    h = first(f3, "OK"); print(f"  box-ok: OK {h}")
    if not h or h[2] == WARN_RGB or first(f3, "FRZ"):
        print("FAIL box-ok"); ok = False
    keep(s, "b525-g1-box-ok", "Red box 2 idx1 summary EDIT, A on Status: OK (UI_OK)", "b525-g1-box-frz, A, DOWN x4, A")
    # ---- Gold party idx0 (PSN) ----
    t = gb_shots.Session(core_mod, image_mod, gold, out, "b525-g2-")
    t.run(700); t.run(gb_shots.BIG_SETTLE)
    t.tap("L", settle=big)                  # party
    t.tap("A", settle=big); t.tap("A", settle=big)
    f4 = t.shot("party-psn", "Gold party idx0 INFO card: Status PSN row")
    h = first(f4, "PSN"); print(f"  party-psn: PSN {h}")
    if not h or h[2] != WARN_RGB:
        print("FAIL party-psn"); ok = False
    keep(t, "b525-g2-party-psn", "Gold party idx0 summary INFO, Status PSN (UI_WARN)", "boot, run 700, L, A, A (save has party idx0 := PSN)")
    print(f"\n{'PASS' if ok else 'FAIL'}: {len(s.taken) + len(t.taken)} shots")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())

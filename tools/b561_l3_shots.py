#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l3_shots.py -- mGBA shots, saved states and the powder byte check for lane B561-L3 (flags and counters).

    python3 tools/b561_l3_shots.py --vehicle PokeDNA/pokedna-delta-artless.gba --out DIR [--only shots|powder]
    (run with `python3`, not `python3 -I`: Pillow lives in the user site)

Groups
  shots   three shots + a contact sheet, each state kept in the library (PDNA_STATES_DIR, default <out>/states):
          g3-twins/emerald-hidden-items  Emerald FLAGS tab, Hidden Items open: names that were cut alike now differ and fit
          flags-names/firered-hidden     FireRed FLAGS tab, Hidden Items open at the 200 px name; ON/off column untouched
          flags-names/emerald-legends    Emerald FLAGS tab, Legends open, A on a row: the question and its words in the box
  powder  Emerald COUNTERS tab: Berry Powder = 12,345, leave, save.  In the saved chip only SaveBlock2's sector differs
          (the 4 powder bytes), Money / Coins / first counter decode unchanged, powder decodes to 12,345; then retail
          Emerald boots that save (Continue) and powder reads 12,345 in memory (u32 at SB2+0x1F4 xor u32 at SB2+0xAC).
The corpus saves are only read: every fuse and every boot works on copies inside --out.
"""
from __future__ import annotations

import argparse
import os
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_shots  # noqa: E402
import gb_claims  # noqa: E402
import gb_contact_sheet  # noqa: E402
import pdna_states as ps  # noqa: E402
import pdna_paths  # noqa: E402
import b509_retail_proofs as rp  # noqa: E402

BIG, SET = gb_shots.BIG_SETTLE, gb_shots.SETTLE
CORPUS = pdna_paths.roms_dir()
POWDER = 12345
SB2_POWDER, SB2_KEY = 0x1F4, 0xAC            # Emerald SaveBlock2
SB1_MONEY, SB1_COINS, SB1_STATS = 0x490, 0x494, 0x159C   # Emerald SaveBlock1 (money/coins/gameStats, xor the key)


def fuse(vehicle: Path, game: str, work: Path) -> Path:
    """vehicle + a COPY of <game>.sav + <game>.gba -> work/<game>.gba (mGBA writes its .sav beside it)."""
    work.mkdir(parents=True, exist_ok=True)
    sp, a, out = work / f"{game}_in.sav", work / f"{game}_a.gba", work / f"{game}.gba"
    sp.write_bytes((CORPUS / f"{game}.sav").read_bytes())
    for f in (work / f"{game}.sav", out):
        if f.exists():
            f.unlink()
    for cmd in ([sys.executable, str(HERE / "fuse_sav.py"), str(vehicle), str(sp), "-o", str(a)],
                [sys.executable, str(HERE / "fuse_rom.py"), str(a), str(CORPUS / f"{game}.gba"), "-o", str(out), "--yes"]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + (r.stdout + r.stderr)[-400:])
    a.unlink()
    return out


class Rig:
    def __init__(self, core_mod, image_mod, image: Path, out: Path, prefix: str) -> None:
        out.mkdir(parents=True, exist_ok=True)
        self.image = image
        self.s = gb_shots.Session(core_mod, image_mod, image, out, prefix)
        self.frames: list[tuple[Path, str]] = []

    def has(self, text: str) -> bool:
        return bool(gb_claims.find(self.s.screen.to_pil().convert("RGB"), text))

    def shot(self, name: str, caption: str) -> Path:
        p = self.s.shot(name, caption, allow_same=True)
        self.frames.append((p, caption))
        return p


def boot_recipe(game: str, upto: str):
    """Fused image -> Flags & counters FLAGS tab (all sections folded).  Steps are data so the MAP row prints them."""
    steps = [ps.run(300), ps.tap("A", 300), ps.run(200), ps.tap("START", BIG), ps.press("DOWN", 8, SET),
             ps.tap("A", BIG), ps.tap("R", BIG)]
    return ps.Recipe(save=f"{game}.sav (fused {game}.gba, delta-artless)", steps=tuple(steps))


def to_section(rig: Rig, jumps: int) -> None:
    """From the folded FLAGS tab: SELECT jumps to the section header, A unfolds it."""
    rig.s.press_n("SEL", jumps, settle=SET)
    rig.s.tap("A", settle=BIG)


def group_shots(core_mod, image_mod, vehicle: Path, out: Path) -> bool:
    bad = False
    sheet_frames: list[tuple[Path, str]] = []
    # 1. Emerald Hidden Items (section 7 of 0..): the names are no longer cut to the same 22 letters
    r = Rig(core_mod, image_mod, fuse(vehicle, "Emerald", out / "img"), out / "shots-emerald", "em_")
    ps.start_from(r.s, "g3-twins", "emerald-flags-tab", boot_recipe("Emerald", "tab"),
                  what="Emerald Flags & counters, FLAGS tab, sections folded")
    to_section(r, 7)
    for _ in range(60):
        if r.has("Underwater 124"):
            break
        r.s.press_n("DOWN", 10, settle=2); r.s.run(10)
    r.s.press_n("DOWN", 2, settle=SET); r.s.run(30)
    r.shot("01_hidden_items", "Emerald FLAGS tab, Hidden Items scrolled to the Underwater 124 rows (they were cut to the same 22 letters): "
                              "each row is now its own spot and fits before the ON/off column")
    ps.atomic_write(ps.state_path("g3-twins", "emerald-hidden-items"), bytes(r.s.core.save_raw_state()))
    ps.write_map_row("g3-twins", {
        "name": "emerald-hidden-items", "what it shows": "Emerald FLAGS tab, Hidden Items open, scrolled to the Underwater 124 rows: uncut place names fit before ON/off",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r.image),
        "recipe": ("Emerald.sav (fused Emerald.gba, delta-artless): emerald-flags-tab, SELECT x7, tap A, DOWN x10 until Underwater 124 shows, DOWN x2 "
                   "(tools/b561_l3_shots.py shots)").replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    sheet_frames += r.frames
    # 2. Emerald Legends: A on a row -> the question
    r2 = Rig(core_mod, image_mod, r.image, out / "shots-legends", "lg_")
    ps.start_from(r2.s, "g3-twins", "emerald-flags-tab", boot_recipe("Emerald", "tab"),
                  what="Emerald Flags & counters, FLAGS tab, sections folded")
    to_section(r2, 6)
    r2.shot("02_legends", "Emerald FLAGS tab, Legends open: the 18 rows, 'X defeated' then 'X caught', then 'Regi doors opened'")
    r2.s.tap("DOWN", settle=SET)
    r2.s.tap("A", settle=BIG); r2.s.run(30)
    r2.shot("03_legends_confirm", "A on the first Legends row: the question box with its words (no CAUTION box); B keeps the flag")
    ps.atomic_write(ps.state_path("flags-names", "emerald-legends-confirm"), bytes(r2.s.core.save_raw_state()))
    ps.write_map_row("flags-names", {
        "name": "emerald-legends-confirm", "what it shows": "Emerald FLAGS tab, Legends row 1, A pressed: the confirm question and its words",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r2.image),
        "recipe": ("Emerald.sav (fused Emerald.gba, delta-artless): g3-twins/emerald-flags-tab, SELECT x6, tap A, tap DOWN, tap A "
                   "(tools/b561_l3_shots.py shots)").replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    r2.s.tap("B", settle=BIG)
    # 3. FireRed Hidden Items at the 200 px name
    r3 = Rig(core_mod, image_mod, fuse(vehicle, "FireRed", out / "img"), out / "shots-firered", "fr_")
    ps.start_from(r3.s, "flags-names", "firered-flags-tab", boot_recipe("FireRed", "tab"),
                  what="FireRed Flags & counters, FLAGS tab, sections folded")
    to_section(r3, 6)
    found = False
    for _ in range(60):
        if r3.has("Gorgeous Stardust 2"):
            found = True
            break
        r3.s.press_n("DOWN", 10, settle=2); r3.s.run(10)
    r3.s.run(30)
    r3.shot("04_firered_widest", "FireRed FLAGS tab, Hidden Items scrolled to 'Five Island Resort Gorgeous Stardust 2' "
                                 "(200 px, the widest name): it ends before the ON/off column, which is untouched")
    if not found:
        print("  [claim] 'Gorgeous Stardust 2' not found on screen"); bad = True
    ps.atomic_write(ps.state_path("flags-names", "firered-hidden"), bytes(r3.s.core.save_raw_state()))
    ps.write_map_row("flags-names", {
        "name": "firered-hidden", "what it shows": "FireRed FLAGS tab, Hidden Items open, scrolled to the 200 px name 'Five Island Resort Gorgeous Stardust 2'",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r3.image),
        "recipe": ("FireRed.sav (fused FireRed.gba, delta-artless): flags-names/firered-flags-tab, SELECT x6, tap A, "
                   "DOWN x10 until the row shows (tools/b561_l3_shots.py shots)").replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    sheet_frames += r3.frames[-1:]
    sheet_frames = [f for f in sheet_frames]
    gb_contact_sheet.render_sheet(sheet_frames + r2.frames, out / "sheet-b561-l3.png", scale=3, cols=2)
    return bad


# ---- powder byte check ---------------------------------------------------------------------------------------------
def flash_diff(a: bytes, b: bytes):
    return rp.diff_report(a, b)


def sb2_u32(sav: bytes, off: int) -> int:
    return struct.unpack_from("<I", rp.logical(sav)[0], off)[0]


def decode(sav: bytes) -> dict:
    lg = rp.logical(sav)
    key = struct.unpack_from("<I", lg[0], SB2_KEY)[0]
    chunk = rp.SB1_CHUNK
    full = b"".join(lg[i].ljust(chunk, b"\0") for i in (1, 2, 3, 4))
    u32 = lambda off: struct.unpack_from("<I", full, off)[0]
    return {"key": key, "money": u32(SB1_MONEY) ^ key, "coins": (struct.unpack_from("<H", full, SB1_COINS)[0]) ^ (key & 0xFFFF),
            "stat0": u32(SB1_STATS) ^ key, "powder": sb2_u32(sav, SB2_POWDER) ^ key}


def group_powder(core_mod, image_mod, vehicle: Path, out: Path) -> bool:
    work = out / "powder"
    work.mkdir(parents=True, exist_ok=True)
    before = (CORPUS / "Emerald.sav").read_bytes()
    fused = fuse(vehicle, "Emerald", work)
    d = rp.Dna(fused, work, "pw_")
    d.tap("START", settle=60); d.s.press_n("DOWN", 8, settle=12); d.tap("A", settle=120)
    d.s.tap("DOWN", settle=12); d.s.tap("DOWN", settle=12)            # Money -> Coins -> Berry Powder
    d.shot("01_counters", "Emerald COUNTERS tab, cursor on Berry Powder")
    d.tap("A", settle=120)
    for _ in range(12):
        d.s.tap("B", settle=4)                                       # clear the seeded digits
    d.tap("A", settle=8)
    for _ in range(4):
        d.tap("RIGHT", settle=8); d.tap("A", settle=8)               # 1 2 3 4 5 on the digit row
    d.shot("02_osk", "BERRY POWDER keyboard with 12345 typed")
    d.tap("START", settle=120)
    d.shot("03_after_entry", "back on the counters, Berry Powder row")
    d.tap("B", settle=120)                                           # leave the editor: stages the SB2 sector
    d.shot("04_left", "left Flags & counters (the exit staged the change)")
    for k in ("UP", "UP", "RIGHT"):
        d.tap(k, settle=60)
    d.tap("A", settle=120); d.shot("05_save_dialog")
    d.tap("A", settle=180); d.s.run(3500); d.shot("06_saved")
    after = d.flash()
    lines, diffs = flash_diff(before, after)
    print("\n".join(lines))
    d_before, d_after = decode(before), decode(after)
    print("before", d_before); print("after ", d_after)
    ok = True
    sids = {sid for sid, *_ in diffs}
    offs = sorted(o for sid, o, *_ in diffs)
    if sids != {0}:
        print(f"  [FAIL] differing sectors {sorted(sids)} (want only sector 0 = SaveBlock2)"); ok = False
    if not offs or offs[0] < SB2_POWDER or offs[-1] > SB2_POWDER + 3:
        print(f"  [FAIL] differing offsets {[hex(o) for o in offs]} (want inside 0x1F4..0x1F7)"); ok = False
    for k in ("money", "coins", "stat0", "key"):
        if d_before[k] != d_after[k]:
            print(f"  [FAIL] {k} changed {d_before[k]} -> {d_after[k]}"); ok = False
    if d_after["powder"] != POWDER:
        print(f"  [FAIL] powder decodes to {d_after['powder']}"); ok = False
    print("  [{}] saved chip: only SB2 sector differs, powder = {}".format("ok" if ok else "FAIL", d_after["powder"]))
    # retail boot: Continue, read SB2 in memory
    rt = rp.Retail(CORPUS / "Emerald.gba", after, work, rp.RTC_PIN, "rt_")
    rt.script(rp.BOOT)
    rt.script("s01_continued")
    sb2 = rt.u32(rp.SB2_PTR)
    key = rt.u32(sb2 + SB2_KEY)
    mem = rt.u32(sb2 + SB2_POWDER) ^ key
    print(f"  retail memory: SB2 at {sb2:#x}, key {key:#x}, powder {mem}")
    if mem != POWDER:
        print("  [FAIL] retail memory powder != 12345"); ok = False
    else:
        print("  [ok]   retail Emerald Continue reads Berry Powder 12345 from the saved chip")
    return not ok


GROUPS = {"shots": group_shots, "powder": group_powder}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--vehicle", type=Path, required=True, help="pokedna-delta-artless.gba")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[], choices=sorted(GROUPS))
    a = ap.parse_args(argv)
    os.environ.setdefault("PDNA_STATES_DIR", str(a.out / "states"))
    core_mod, image_mod = gb_shots.load_mgba()
    a.out.mkdir(parents=True, exist_ok=True)
    bad = False
    for name in (a.only or list(GROUPS)):
        print(f"== {name} ==")
        bad = GROUPS[name](core_mod, image_mod, a.vehicle.resolve(), a.out.resolve()) or bad
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

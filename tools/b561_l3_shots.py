#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b561_l3_shots.py -- mGBA shots, saved states and the powder byte check for lane B561-L3 (flags and counters).

    python3 tools/b561_l3_shots.py --vehicle PokeDNA/pokedna-delta-artless.gba --out DIR [--only shots|powder]
    (run with `python3`, not `python3 -I`: Pillow lives in the user site; build the vehicle with `make delta-artless NOPLANT=1`:
     without NOPLANT the vehicle plants a Chikorita in PC box 0 slots 26-29 on every save open and the byte check fails)

Groups
  shots   three shots + a contact sheet, each state kept in the library (PDNA_STATES_DIR, default <out>/states):
          g3-twins/emerald-hidden-items  Emerald FLAGS tab, Hidden Items open: names that were cut alike now differ and fit
          flags-names/firered-hidden     FireRed FLAGS tab, Hidden Items open at the 200 px name; ON/off column untouched
          flags-names/emerald-legends    Emerald FLAGS tab, Legends open, A on a row: the question and its words in the box
  powder  COUNTERS tab, three games (POWDER_CASES): Emerald Berry Powder = 12,345 (u32 SB2+0x1F4 xor SB2+0xAC), FireRed Berry
          Powder = 12,345 (u32 SB2+0xAF8 xor SB2+0xF20), Ruby Volcanic ash = 1,234 (plain u16 SB1+0x13D0): type it on the
          third counter row, leave, save.  In the saved chip only that field's bytes differ (and the checksum of its sector),
          every other sector's footer is untouched; Emerald also decodes Money / Coins / first counter unchanged;
          then the RETAIL game boots the saved chip (Continue) and reads the typed value from memory.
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
SHEET_FRAMES: list = []                      # (png, caption) of every frame worth the final sheet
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
        if r.has("Underwater 127"):
            break
        r.s.press_n("DOWN", 10, settle=2); r.s.run(10)
    r.s.press_n("DOWN", 2, settle=SET); r.s.run(30)
    r.shot("01_hidden_items", "Emerald FLAGS tab, Hidden Items scrolled to the Underwater 127 rows: 'Underwater 127 HP Up' "
                              "(it read 'Hp Up') and the other names are uncut and fit before the ON/off column")
    ps.atomic_write(ps.state_path("g3-twins", "emerald-hidden-items"), bytes(r.s.core.save_raw_state()))
    ps.write_map_row("g3-twins", {
        "name": "emerald-hidden-items", "what it shows": "Emerald FLAGS tab, Hidden Items open, scrolled to the Underwater 127 rows: 'HP Up' reads right, uncut names fit before ON/off",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r.image),
        "recipe": ("Emerald.sav (fused Emerald.gba, delta-artless): emerald-flags-tab, SELECT x7, tap A, DOWN x10 until Underwater 127 shows, DOWN x2 "
                   "(tools/b561_l3_shots.py shots)").replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    sheet_frames += r.frames
    # 2. Emerald Legends: A on a row -> the question
    r2 = Rig(core_mod, image_mod, r.image, out / "shots-legends", "lg_")
    ps.start_from(r2.s, "g3-twins", "emerald-flags-tab", boot_recipe("Emerald", "tab"),
                  what="Emerald Flags & counters, FLAGS tab, sections folded")
    to_section(r2, 6)
    r2.shot("02_legends", "Emerald FLAGS tab, Legends open: the first rows of 18 ('X defeated', then 'X went away', "
                          "'X caught', 'Regi doors opened' are further down)")
    r2.s.tap("DOWN", settle=SET)
    r2.s.tap("A", settle=BIG); r2.s.run(30)
    r2.shot("03_confirm_defeated", "A on 'Groudon defeated' (on a defeated row): 'It can come back, even if caught.' "
                                   "in the question box, no CAUTION box; B keeps the flag")
    ps.atomic_write(ps.state_path("flags-names", "emerald-legends-confirm"), bytes(r2.s.core.save_raw_state()))
    ps.write_map_row("flags-names", {
        "name": "emerald-legends-confirm", "what it shows": "Emerald FLAGS tab, Legends row 1 (Groudon defeated), A pressed: the confirm question and its words",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r2.image),
        "recipe": ("Emerald.sav (fused Emerald.gba, delta-artless): g3-twins/emerald-flags-tab, SELECT x6, tap A, tap DOWN, tap A "
                   "(tools/b561_l3_shots.py shots)").replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    r2.s.tap("B", settle=BIG)
    r2.s.press_n("DOWN", 7, settle=SET)                              # row 1 -> row 8, 'Mew went away'
    r2.s.tap("A", settle=BIG); r2.s.run(30)
    r2.shot("04_confirm_away", "A on 'Mew went away' (on a went-away row): 'It stays away until a League win.'")
    ps.atomic_write(ps.state_path("flags-names", "emerald-legends-confirm-away"), bytes(r2.s.core.save_raw_state()))
    ps.write_map_row("flags-names", {
        "name": "emerald-legends-confirm-away", "what it shows": "Emerald FLAGS tab, Legends row 8 (Mew went away), A pressed: the confirm question and its words",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r2.image),
        "recipe": ("Emerald.sav (fused Emerald.gba, delta-artless): g3-twins/emerald-flags-tab, SELECT x6, tap A, DOWN x8, tap A "
                   "(tools/b561_l3_shots.py shots)").replace("|", "/"),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})
    r2.s.tap("B", settle=BIG)
    r2.s.press_n("DOWN", 5, settle=SET)                              # row 8 -> row 13, 'Lugia caught'
    r2.s.tap("A", settle=BIG); r2.s.run(30)
    r2.shot("05_confirm_caught", "A on 'Lugia caught' (on a caught row): 'It will not appear any more.'")
    ps.atomic_write(ps.state_path("flags-names", "emerald-legends-confirm-caught"), bytes(r2.s.core.save_raw_state()))
    ps.write_map_row("flags-names", {
        "name": "emerald-legends-confirm-caught", "what it shows": "Emerald FLAGS tab, Legends row 13 (Lugia caught), A pressed: the confirm question and its words",
        "kind": "own-rom", "fits": ps.fingerprint("own-rom", r2.image),
        "recipe": ("Emerald.sav (fused Emerald.gba, delta-artless): g3-twins/emerald-flags-tab, SELECT x6, tap A, DOWN x13, tap A "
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
    SHEET_FRAMES[:] = sheet_frames + r2.frames
    gb_contact_sheet.render_sheet(SHEET_FRAMES, out / "sheet-b561-l3.png", scale=3, cols=2)
    return bad


# ---- powder / ash byte check ---------------------------------------------------------------------------------------
# One case per game.  `sector` is the Gen-3 sector id holding the field (0 = SaveBlock2, 1..4 = SaveBlock1 chunks of 0xF80),
# `off` the offset inside that sector; `key` is the xor key's offset in SaveBlock2 (None = plain value).  The offsets are
# written out here on purpose, independent of source/gen3_trainer.c.  `ptr` is the retail pointer to SaveBlock2 (or the
# fixed SaveBlock1 address when `fixed`).
POWDER_CASES = [
    dict(game="Emerald", title="Berry Powder", value=12345, width=4, sector=0, off=0x1F4, key=0xAC, ptr=0x03005D90, fixed=False,
         field="u32 SB2+0x1F4 xor SB2+0xAC"),
    dict(game="FireRed", title="Berry Powder", value=12345, width=4, sector=0, off=0xAF8, key=0xF20, ptr=0x0300500C, fixed=False,
         field="u32 SB2+0xAF8 xor SB2+0xF20"),
    dict(game="Ruby", title="Volcanic ash", value=1234, width=2, sector=2, off=0x450, key=None, ptr=0x02025734, fixed=True,
         field="plain u16 SB1+0x13D0 (sector 2 + 0x450)"),
]
FOOT = 0xFF4                                  # a sector's data area: everything before the footer


def raw_sectors(sav: bytes) -> dict:
    """sector id -> its 0xFF4 data bytes in the active slot (no size table: the whole data area is compared)."""
    m = rp.active_slot(sav)
    return {sid: sav[p * rp.SECT:p * rp.SECT + FOOT] for sid, p in m.items()}


def field_value(sav: bytes, c: dict) -> int:
    sec = raw_sectors(sav)
    mask = (1 << (8 * c["width"])) - 1
    v = int.from_bytes(sec[c["sector"]][c["off"]:c["off"] + c["width"]], "little")
    if c["key"] is not None:
        v ^= struct.unpack_from("<I", sec[0], c["key"])[0]
    return v & mask


def check_chip(before: bytes, after: bytes, c: dict) -> bool:
    """Only the field's bytes differ in the data areas; every sector footer except the field's sector is unchanged; the field decodes."""
    sb, sa = raw_sectors(before), raw_sectors(after)
    mb, ma = rp.active_slot(before), rp.active_slot(after)
    ok = True
    diffs = [(sid, i) for sid in sb for i in range(FOOT) if sb[sid][i] != sa[sid][i]]
    want = {(c["sector"], c["off"] + k) for k in range(c["width"])}
    print("  data diff:", ", ".join(f"sector {s}+0x{i:X}" for s, i in diffs) or "none")
    if not diffs or not set(diffs) <= want:
        print(f"  [FAIL] differing bytes not inside the field {sorted(want)}"); ok = False
    for sid in range(14):
        fb, fa = rp.foot(before, mb[sid]), rp.foot(after, ma[sid])
        moved = fb[1] != fa[1] or fb[3] != fa[3] or mb[sid] != ma[sid]
        print(f"  footer sector {sid:2d}: phys {mb[sid]}->{ma[sid]} checksum 0x{fb[1]:04X}->0x{fa[1]:04X} counter {fb[3]}->{fa[3]}"
              + ("   <- the field's sector" if sid == c["sector"] else ""))
        if sid != c["sector"] and moved:
            print(f"  [FAIL] sector {sid} footer moved"); ok = False
    if value_of(after, c) != c["value"]:
        print(f"  [FAIL] field decodes to {value_of(after, c)}"); ok = False
    return ok


def value_of(sav: bytes, c: dict) -> int:
    return field_value(sav, c)


def decode(sav: bytes) -> dict:
    """Emerald only: Money / Coins / first counter, xor the key."""
    lg = rp.logical(sav)
    key = struct.unpack_from("<I", lg[0], SB2_KEY)[0]
    chunk = rp.SB1_CHUNK
    full = b"".join(lg[i].ljust(chunk, b"\0") for i in (1, 2, 3, 4))
    u32 = lambda off: struct.unpack_from("<I", full, off)[0]
    return {"key": key, "money": u32(SB1_MONEY) ^ key, "coins": (struct.unpack_from("<H", full, SB1_COINS)[0]) ^ (key & 0xFFFF),
            "stat0": u32(SB1_STATS) ^ key}


def retail_value(rt, c: dict) -> int:
    if c["fixed"]:
        return rt.u16(c["ptr"] + 0x13D0)
    sb2 = rt.u32(c["ptr"])
    return rt.u32(sb2 + c["off"]) ^ rt.u32(sb2 + c["key"])


def group_powder(core_mod, image_mod, vehicle: Path, out: Path) -> bool:
    bad = False
    for c in POWDER_CASES:
        bad = one_powder(vehicle, out, c) or bad
    return bad


def one_powder(vehicle: Path, out: Path, c: dict) -> bool:
    game, tag = c["game"], c["game"][:2].lower()
    print(f"-- {game}: {c['title']} = {c['value']:,} ({c['field']})")
    work = out / f"powder-{game.lower()}"
    work.mkdir(parents=True, exist_ok=True)
    before = (CORPUS / f"{game}.sav").read_bytes()
    fused = fuse(vehicle, game, work)
    d = rp.Dna(fused, work, tag + "_")
    d.tap("START", settle=60); d.s.press_n("DOWN", 8, settle=12); d.tap("A", settle=120)
    d.s.tap("DOWN", settle=12); d.s.tap("DOWN", settle=12)            # Money -> Coins -> the third row
    d.shot(f"01_counters", f"{game} COUNTERS tab, cursor on {c['title']}")
    d.tap("A", settle=120)
    for _ in range(12):
        d.s.tap("B", settle=4)                                       # clear the seeded digits
    d.tap("A", settle=8)
    for _ in range(len(str(c["value"])) - 1):
        d.tap("RIGHT", settle=8); d.tap("A", settle=8)               # 1 2 3 4 (5) on the digit row
    d.shot("02_osk", f"{c['title'].upper()} keyboard with {c['value']} typed")
    d.tap("START", settle=120)
    pth = d.s.shot("03_after_entry", f"{game}: back on the counters, {c['title']} row = {c['value']:,}", allow_same=True)
    SHEET_FRAMES.append((pth, f"{game} COUNTERS tab after typing {c['title']} {c['value']:,}: the row shows the value"))
    d.tap("B", settle=120)                                           # leave the editor: stages the sector
    d.shot("04_left", "left Flags & counters (the exit staged the change)")
    for k in ("UP", "UP", "RIGHT"):
        d.tap(k, settle=60)
    d.tap("A", settle=120); d.shot("05_save_dialog")
    d.tap("A", settle=180); d.s.run(3500); d.shot("06_saved")
    after = d.flash()
    (work / f"{game}_after.sav").write_bytes(after)             # kept beside the shots so the diff can be re-read
    if game == "Emerald":
        d0, d1 = decode(before), decode(after)
        print("before", d0); print("after ", d1)
    ok = check_chip(before, after, c)
    if game == "Emerald":
        for k in ("money", "coins", "stat0", "key"):
            if d0[k] != d1[k]:
                print(f"  [FAIL] {k} changed {d0[k]} -> {d1[k]}"); ok = False
    print("  [{}] saved chip: only the {} bytes (and their sector's checksum) differ, field = {}".format(
        "ok" if ok else "FAIL", c["title"], value_of(after, c)))
    # retail boot: Continue, read the field in memory
    rt = rp.Retail(CORPUS / f"{game}.gba", after, work, rp.RTC_PIN, "rt_")
    rt.script(rp.BOOT)
    rt.script("s01_continued")
    mem = retail_value(rt, c)
    print(f"  retail memory: {c['title']} = {mem}")
    if mem != c["value"]:
        print(f"  [FAIL] retail {game} reads {mem}, not {c['value']}"); ok = False
    else:
        print(f"  [ok]   retail {game} Continue reads {c['title']} {c['value']} from the saved chip")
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
    if len(SHEET_FRAMES) > 1:
        gb_contact_sheet.render_sheet(SHEET_FRAMES, a.out / "sheet-b561-l3-all.png", scale=3, cols=2)
        print("sheet", a.out / "sheet-b561-l3-all.png")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

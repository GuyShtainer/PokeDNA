#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b567_v4_shots.py -- lane B567-V4: the Game Boy screens the V2 sweep did not reach (measure only).

    python3 tools/b567_v4_shots.py plant  --delta DELTA.gba --images DIR
    python3 tools/b567_v4_shots.py run    --images DIR --out DIR [--only GROUP] ...
    python3 tools/b567_v4_shots.py drive  --images DIR --out DIR --name N IMAGE "START,shot:x"
    python3 tools/b567_v4_shots.py timing --images DIR --out DIR
    python3 tools/b567_v4_shots.py card   --vehicle VSD.gba --out DIR [--only TOUR] ...

`plant` writes scratch copies of the corpus saves (longest names, most money, DVs 0 and 15, egg, shiny, Pokerus,
mail, Unown, Day Care boarders, one-mon party) and fuses each with the delta build. The corpus is only read.
`timing` counts the blank frames of a portrait decode and tries keys inside them; `run` reuses b567_v2_shots' key
language; `card` runs on the virtual SD (tools/b548c_vsd_vehicle.patch).
Frames are game art: --out must be under tmp/. PDNA_ROMS names the ROM folder.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b567_v2_shots as v2  # noqa: E402
import pdna_paths  # noqa: E402

GB = pdna_paths.roms_dir() / "gb"
ROMS = {"Red": "Red.gb", "Yellow": "Yellow.gb", "Gold": "Gold.gbc", "Crystal": "Crystal.gbc"}

# --- planted saves: offsets are the ones source/gb_fields.c and gen1_save.h / gen2_save.c name ----------------------
GS_MIRROR = ((0x2009, 0x222E, 0x15C7), (0x222F, 0x23D8, 0x3D96), (0x23D9, 0x2855, 0x0C6B),
             (0x2856, 0x2889, 0x7E39), (0x288A, 0x2D68, 0x10E8))
C_MIRROR = ((0x2009, 0x2B82, 0x1209),)


def g1_name(text: str, size: int = 11) -> bytes:
    """text (A-Z only) in the Game Boy character set, terminated and padded to size."""
    body = bytes(0x80 + ord(c) - ord("A") for c in text)
    return (body + b"\x50" * size)[:size]


def g1_fix(sav: bytearray) -> None:
    """Gen 1 main checksum: the complement of the byte sum of 0x2598..0x3522."""
    sav[0x3523] = ~sum(sav[0x2598:0x3523]) & 0xFF


def g2_fix(sav: bytearray, crystal: bool) -> None:
    """Gen 2: rebuild the backup copy, then both little-endian 16-bit sums."""
    mirror, last, p_at, b_at = (C_MIRROR, 0x2B82, 0x2D0D, 0x1F0D) if crystal else (GS_MIRROR, 0x2D68, 0x2D69, 0x7E6D)
    for lo, hi, dst in mirror:
        sav[dst:dst + hi - lo + 1] = sav[lo:hi + 1]
    sav[p_at:p_at + 2] = (sum(sav[0x2009:last + 1]) & 0xFFFF).to_bytes(2, "little")
    backup = sum(sum(sav[dst:dst + hi - lo + 1]) for lo, hi, dst in mirror)
    sav[b_at:b_at + 2] = (backup & 0xFFFF).to_bytes(2, "little")


def plant_g1(sav: bytearray) -> bytearray:
    """Red/Yellow: longest names, most money and coins; party 1 at the maximum, party 2 at zero; one boarder."""
    sav[0x2598:0x2598 + 11] = g1_name("WWWWWWW")
    sav[0x25F6:0x25F6 + 11] = g1_name("MMMMMMM")
    sav[0x25F3:0x25F6] = b"\x99\x99\x99"
    sav[0x2850:0x2852] = b"\x99\x99"
    party, mons = 0x2F2C, 0x2F2C + 8
    ots, nicks = mons + 6 * 44, mons + 6 * 44 + 6 * 11
    m0, m1 = mons, mons + 44
    sav[m0 + 14:m0 + 17] = b"\x12\x4F\x80"            # exp well past level 100 of any curve
    sav[m0 + 17:m0 + 27] = b"\xFF" * 10               # stat exp at the maximum
    sav[m0 + 27:m0 + 29] = b"\xFF\xFF"                # all DVs 15
    sav[m0 + 33] = 100
    sav[m0 + 12:m0 + 14] = b"\xFF\xFF"                # OT id 65535
    sav[m0 + 1:m0 + 3] = (999).to_bytes(2, "big")
    for at in range(34, 44, 2):
        sav[m0 + at:m0 + at + 2] = (999).to_bytes(2, "big")
    sav[m1 + 17:m1 + 29] = bytes(12)                  # stat exp 0, DVs 0
    sav[ots:ots + 11] = g1_name("WWWWWWW")
    sav[nicks:nicks + 11] = g1_name("WWWWWWWWWW")
    sav[0x2CF4] = 1
    sav[0x2CF5:0x2CF5 + 11] = g1_name("WWWWWWWWWW")
    sav[0x2D00:0x2D00 + 11] = g1_name("WWWWWWW")
    sav[0x2D0B:0x2D0B + 33] = sav[m0:m0 + 33]
    assert sav[party] >= 2
    g1_fix(sav)
    return sav


def plant_g1_one(sav: bytearray) -> bytearray:
    """Red: a party of one (the last-Pokemon refusals)."""
    sav[0x2F2C] = 1
    sav[0x2F2E] = 0xFF
    g1_fix(sav)
    return sav


def plant_g2(sav: bytearray, crystal: bool, boarders: int) -> bytearray:
    """Gold/Crystal: party = maxed shiny mail holder with Pokerus, zeroed mon, egg, Unown; 1 or 2 boarders."""
    party = 0x2865 if crystal else 0x288A
    money = 0x23DC if crystal else 0x23DB
    mons = party + 8
    ots, nicks = mons + 6 * 48, mons + 6 * 48 + 6 * 11
    sav[0x200B:0x200B + 11] = g1_name("WWWWWWW")
    sav[money:money + 3] = (999999).to_bytes(3, "big")
    sav[money + 3:money + 6] = (999999).to_bytes(3, "big")      # mum's money
    coins = 0x23E3 if crystal else 0x23E2
    sav[coins:coins + 2] = (9999).to_bytes(2, "big")
    box_names = 0x2703 if crystal else 0x2727
    sav[box_names:box_names + 9] = g1_name("WWWWWWWW", 9)
    m0, m1, m2, m3 = (mons + i * 48 for i in range(4))
    sav[m0 + 1] = 0x9E                                          # FLOWER MAIL
    sav[m0 + 6:m0 + 8] = b"\xFF\xFF"
    sav[m0 + 11:m0 + 21] = b"\xFF" * 10
    sav[m0 + 21:m0 + 23] = b"\xFA\xAA"                          # shiny: atk 15, def/spd/spc 10
    sav[m0 + 27] = 255
    sav[m0 + 28] = 0x13                                         # Pokerus strain 1, 3 days
    sav[m0 + 31] = 100
    sav[m0 + 8:m0 + 11] = b"\x12\x4F\x80"
    for at in (34, 36, 38, 40, 42, 44, 46):
        sav[m0 + at:m0 + at + 2] = (999).to_bytes(2, "big")
    sav[m1 + 11:m1 + 23] = bytes(12)
    sav[m1 + 27] = 0
    sav[m1 + 28] = 0x10                                         # Pokerus, cured
    sav[party + 3] = 0xFD                                       # slot 3 is an egg
    sav[m2 + 27] = 5                                            # egg cycles
    sav[m3] = 201                                               # Unown
    sav[party + 4] = 201
    sav[m3 + 21:m3 + 23] = b"\x00\x00"                          # letter A
    sav[ots:ots + 11] = g1_name("WWWWWWW")
    sav[nicks:nicks + 11] = g1_name("WWWWWWWWWW")
    flag, nick, ot, rec, lady, nick2, ot2, rec2 = (
        (0x2A83, 0x2A84, 0x2A8F, 0x2A9A, 0x2ABA, 0x2ABD, 0x2AC8, 0x2AD3) if crystal else
        (0x2AA8, 0x2AA9, 0x2AB4, 0x2ABF, 0x2ADF, 0x2AE2, 0x2AED, 0x2AF8))
    sav[flag] |= 1
    sav[nick:nick + 11] = g1_name("WWWWWWWWWW")
    sav[ot:ot + 11] = g1_name("WWWWWWW")
    sav[rec:rec + 32] = sav[m0:m0 + 32]
    if boarders == 2:
        sav[lady] |= 1
        sav[nick2:nick2 + 11] = g1_name("MMMMMMMMMM")
        sav[ot2:ot2 + 11] = g1_name("MMMMMMM")
        sav[rec2:rec2 + 32] = sav[m1:m1 + 32]
    unown_dex = 0x2A67 if crystal else 0x2A8C
    sav[unown_dex:unown_dex + 26] = bytes([1, 2, 26]) + bytes(23)
    g2_fix(sav, crystal)
    return sav


def planted() -> dict:
    """image name -> (game whose ROM it uses, save bytes). Plain names are the corpus saves."""
    raw = {g: bytearray((GB / f"{g}.sav").read_bytes()) for g in ROMS}
    out = {g: (g, bytes(raw[g])) for g in ROMS}
    out["RedX"] = ("Red", bytes(plant_g1(bytearray(raw["Red"]))))
    out["YellowX"] = ("Yellow", bytes(plant_g1(bytearray(raw["Yellow"]))))
    out["RedOne"] = ("Red", bytes(plant_g1_one(bytearray(raw["Red"]))))
    out["GoldX"] = ("Gold", bytes(plant_g2(bytearray(raw["Gold"]), False, 2)))
    out["GoldDC1"] = ("Gold", bytes(plant_g2(bytearray(raw["Gold"]), False, 1)))
    out["CrystalX"] = ("Crystal", bytes(plant_g2(bytearray(raw["Crystal"]), True, 2)))
    return out


def plant(delta: Path, images: Path) -> None:
    """Write images/<name>.gba for every planted save."""
    images.mkdir(parents=True, exist_ok=True)
    for name, (game, sav) in planted().items():
        (images / name).mkdir(exist_ok=True)
        sp = images / name / f"{game}.sav"          # fuse_gb pairs a save with its ROM by file name
        sp.write_bytes(sav)
        r = subprocess.run([sys.executable, str(HERE / "fuse_gb.py"), str(delta), str(GB / ROMS[game]), str(sp),
                            "-o", str(images / f"{name}.gba")], capture_output=True, text=True)
        sp.unlink()
        sp.parent.rmdir()
        if r.returncode:
            raise SystemExit(f"fuse {name} failed: {(r.stdout + r.stderr)[-600:]}")
        print("fused", name, flush=True)


# --- emulator walks ---------------------------------------------------------------------------------------------
GROUPS: dict[str, tuple[str, str]] = {}


def add(name: str, image: str, first: str, *steps: str) -> None:
    GROUPS[name] = (image, v2.walk(first, *steps))


PARTY = v2.nav("party", 900)
W = ",w900"
# party mon 1: view the four cards, then edit each one (L/R change card while editing), then open the move picker
CARDS = ("A,w900", "RIGHT,w600", "RIGHT,w600", "RIGHT,w600", "RIGHT,w600",
         "A,w400", "DOWN*3", "DOWN*8", "R,w600", "DOWN*2", "DOWN*5", "R,w600", "DOWN", "R,w600", "L,w600",
         "UP,A,w900", "DOWN*60,w400", "START,w600", "R,w600", "SEL,w600", "B,w600", "B,w600")
for _img, _key in (("RedX", "ed-red"), ("GoldX", "ed-gold"), ("CrystalX", "ed-crystal"), ("YellowX", "ed-yellow")):
    add(_key, _img, PARTY + ",A" + W, *CARDS)


# Pickers, the flat editor, party tour and legality. A party cell opens a menu first; its first row is VIEW.
OPEN = PARTY + ",A,w300,A" + W
for _img, _k in (("RedX", "red"), ("GoldX", "gold"), ("CrystalX", "crystal")):
    add(f"mv-{_k}", _img, OPEN + ",RIGHT,w600,RIGHT,w600,A,w600", "A,w1200", "DOWN*8,w300", "RIGHT,w300",
        "START,w300", "START,w300", "START,w300", "R,w300", "R,w300", "L*2,w300", "SEL,w600", "B,w300",
        "DOWN*400,w300", "B,w600")
    add(f"flat-{_k}", _img, OPEN + ",SEL,w600", "w4", "DOWN*16,w300", "DOWN*8,w300", "DOWN*40,w300")
    add(f"tour-{_k}", _img, OPEN, "w4", "DOWN,w900", "DOWN,w900", "DOWN,w900", "DOWN,w900",
        "DOWN,w900", "RIGHT,w600", "UP,w900", "UP,w900", "UP,w900", "UP,w900", "RIGHT,w600", "RIGHT,w600")
    add(f"legal-{_k}", _img, "w4", "A,DOWN,A,w900" if _k == "red" else "A,DOWN*2,A,w900", "DOWN*30,w300", "R,w3000", "DOWN*30,w300", "B,w600",
        "START,w600", "B,w600", "B,w600")
    add(f"create-{_k}", _img, "L,w900,L,w1500", "A,w600", "A,w1200", "DOWN*8,w300", "START,w600", "B,w600", "R,w600",
        "R,w600", "L*2,w600", "SEL,w900", "B,w600", "DOWN*420,w600", "B,w600", "B,w600")
for _img, _k in (("GoldX", "gold"), ("CrystalX", "crystal")):
    add(f"item-{_k}", _img, OPEN + ",SEL,w600", "DOWN*4,A,w1200", "DOWN*8,w300", "R,w600", "R,w600",
        "L*2,w600", "START,w600", "B,w600", "SEL,w900", "B,w600", "DOWN*400,w300", "B,w600")

# Forms, flags, map lists, day care, and the full / last / empty messages.
for _img, _k in (("GoldX", "gold"), ("CrystalX", "crystal")):
    add(f"unown-{_k}", _img, v2.nav("dex"), "w4", "DOWN,A,w900", "DOWN*6,w300", "DOWN*30,w300", "A,w600", "B,w900",
        "B,w900")
for _img, _k in (("RedX", "red"), ("GoldX", "gold")):
    add(f"raw-{_k}", _img, v2.nav("flags", 900), "R,w600", "DOWN*900,w600", "UP*900,w600", "DOWN*900,w600", "A,w900",
        "DOWN*8,w300", "SEL,w600", "B,w600", "A,w900", "B,w600", "DOWN*3000,w900", "B,w600")
    add(f"maplist-{_k}", _img, v2.nav("map"), "w4", "START,w16000", "DOWN,w1500", "UP,w1500", "UP,w1500",
        *["RIGHT,w3000", "UP,w2000"] * 7, "SEL,w2000", "B,w3000")
    add(f"mapview-{_k}", _img, v2.nav("map"), "A,w16000", "SEL,w3000", "SEL,w3000", "A,w1200", "B,w1200",
        "START,w9000", "RIGHT,w1200", "A,w9000", "B,w9000", "B,w3000")
for _img, _k in (("RedX", "red1"), ("GoldDC1", "gold1"), ("GoldX", "gold2"), ("CrystalX", "crystal2")):
    add(f"dc-{_k}", _img, v2.nav("daycare", 900), "w4", "A,w600", "B,w600", "RIGHT,w600", "A,w600", "B,w600",
        "DOWN,w600", "A,w600")
for _img, _k in (("RedX", "red"), ("YellowX", "yellow")):
    add(f"full-{_k}", _img, PARTY, "A,w300,DOWN*3,A,w900", "A,w600")
    add(f"boxfull-{_k}", _img, "w4", "A,w300,DOWN*3,A,w900", "A,w600")
add("last-red", "RedOne", PARTY, "A,w300", "DOWN*6,A,w900", "B,w600", "A,w300,DOWN*2,A,w900", "B,w600",
    "A,w300,DOWN*4,A,w900", "B,w600", "RIGHT,A,w600", "B,w600", "DOWN,A,w600")
for _img, _k in (("RedX", "red"), ("GoldX", "gold"), ("Yellow", "yellow-orig")):
    add(f"space-{_k}", _img, "w4", "R,w900,R,w900,R,w900,R,w900", "RIGHT,DOWN*3,w900", "A,w600", "A,w1500",
        "DOWN*8,w300", "START,w600", "B,w600", "SEL,w900", "B,w600", "B,w600", "B,w600")
    add(f"trainer-{_k}", _img, v2.nav("trainer"), "w4", "w3000", "RIGHT,w900", "RIGHT,w900", "B,w900")

# The species picker: an empty cell (plain Yellow, box 10 holds one Pokemon), CREATE, then the picker's own keys.
for _img, _k in (("Yellow", "yellow-orig"), ("Gold", "gold-orig")):
    add(f"species-{_k}", _img, "L,w900,L,w1500" if _img == "Yellow" else "L,w900,L,w1500",
        "RIGHT*5,DOWN*4,w300" if _img == "Yellow" else "w3000,LEFT,w900,DOWN,w900,DOWN,w900", "A,w900", "A,w2500", "DOWN*8,w900", "R,w1200", "START,w900", "START,w900", "START,w900",
        "SEL,w1200", "B,w900", "START,w900", "DOWN*400,w900", "B,w900")
# The two "no room" attempts (MOVE TO BOX, DUPLICATE; Gold's box popup has ITEM, Gen 1's not).
for _img, _k, _it in (("RedX", "red", 0), ("GoldX", "gold", 1)):
    add(f"noroom-{_k}", _img, "w4", f"A,w300,DOWN*{2 + _it},A,w900", "A,w900", "B,w600", "B,w600",
        f"A,w300,DOWN*{4 + _it},A,w900", "A,w900")

for _img, _k, _it in (("RedX", "red", 0), ("GoldX", "gold", 1)):
    add(f"full-move-{_k}", _img, "w4", f"A,w300,DOWN*{2 + _it},A,w900", "DOWN*30,w600", "A,w900", "A,w900", "B,w600")

# Gen 1 type data: the species picker scrolled to No.081 (Magnemite is pure Electric in Gen 1).
add("types-yellow", "Yellow", "L,w900,L,w1500", "RIGHT*5,DOWN*4,w300,A,w900,A,w2500", "DOWN*80,w1500")

# The map lists across every map (SEL chooser, "Where"), then each group and its last row (UP wraps from the first).
for _img, _k in (("RedX", "red"), ("GoldX", "gold")):
    add(f"maplist-all-{_k}", _img, v2.nav("map"), "w4,START,w16000,SEL,w2000,DOWN*4,w900,A,w9000", "B,w30000",
        *["RIGHT,w9000", "UP,w6000"] * 7)


# --- fault 1: blank frames while a GB portrait decodes, and what a key press does meanwhile ------------------------
PORTRAIT = (12, 22, 68, 74)   # inside the info panel's checkerboard: two colours = no picture yet
BOX_WALK = ["RIGHT"] * 5 + ["DOWN"] + ["LEFT"] * 5 + ["DOWN"] + ["RIGHT"] * 5
BOX_SLOTS = [2, 3, 4, 5, 6, 12, 11, 10, 9, 8, 7, 13, 14, 15, 16, 17, 18]


def _blank_span(d, key: str) -> tuple:
    """(blank frames, first, last) for one fresh press of `key`."""
    frames = d.film(key, 420, "m")
    for f in (d.out / "m").glob("*.png"):
        f.unlink()
    hit = [i for i, f in enumerate(frames) if len(f.crop(PORTRAIT).getcolors(5000)) <= 2]
    return (len(hit), hit[0] if hit else None, hit[-1] if hit else None)


def timing(images: Path, out: Path) -> None:
    from PIL import ImageChops
    work = out / "f1"
    for img in ("Gold", "Crystal"):
        d = v2.booted(images, img, out, "", work / f"{img}-party")
        d.keys(v2.nav("party", 900), settle=60)
        d.keys("w900")
        for slot in range(2, 7):
            span = _blank_span(d, "RIGHT")
            d.keys("w300")
            print(f"{img} party slot {slot}: blank/first/last {span}")
        d = v2.booted(images, img, out, "", work / f"{img}-box")
        d.keys("w900")
        for key, slot in zip(BOX_WALK, BOX_SLOTS):
            span = _blank_span(d, key)
            d.keys("w300")
            print(f"{img} box 1 slot {slot}: blank/first/last {span}")

    def at_slot12(tag: str):
        d = v2.booted(images, "Gold", out, "", work / tag)
        d.keys("w900")
        d.keys("RIGHT*5", settle=300)
        return d

    def tap(d, key: str, hold: int) -> None:
        d.s.core.set_keys(raw=v2.b6.gb_shots.KEY[key])
        d.s.run(hold)
        d.s.core.set_keys(raw=0)

    def same(a, b) -> bool:
        return ImageChops.difference(a, b).getbbox() is None

    d = at_slot12("only")
    tap(d, "DOWN", 3)
    d.keys("w900")
    only = d.frame()
    for key in ("LEFT", "R", "A", "B"):
        d = at_slot12(f"late-{key}")
        tap(d, "DOWN", 3)
        d.keys("w900")
        tap(d, key, 3)
        d.keys("w900")
        late = d.frame()
        for at, hold in ((30, 3), (30, 30), (100, 3), (30, 300)):
            d = at_slot12(f"k-{key}-{at}-{hold}")
            tap(d, "DOWN", 3)
            d.s.run(at - 3)
            tap(d, key, hold)
            d.keys("w900")
            got = d.frame()
            verdict = "LOST" if same(got, only) else "acted, as if pressed after" if same(got, late) else "other"
            print(f"Gold slot 12: {key} at frame {at} held {hold}: {verdict}")


# --- the screens that need a card: file list, save question, History, the Bank, Day Care ----------------------------
_EDIT = ("w=w1200 pop=A view=A w2=w1500 edit=A dn=DOWN r=RIGHT b=B w4=w900 b2=B w5=w900 b3=B w6=w900 rep=B w7=w600")
_DROP = "w=w1200 sel=SEL grab=A u1=UP u2=UP tab=A w4=w3000 drop=A w5=w3000"
CARD_TOURS = {   # name: (save opened, Gen-3 ROM on the card, Gold.sav is the planted GoldX, "label=keys" steps)
    "gold-menu": ("Gold.sav", False, False, "fm=START fm-b=B o=open"),
    "gold-save": ("Gold.sav", False, False,
                  f"o=open {_EDIT} save=film:A:600 w8=w900 o2=open w9=w1500 st=START hist=RIGHT,DOWN*8,A "
                  "w10=w1500 h-a=A w11=w900 h-b=B"),
    "gold-bank": ("Gold.sav", False, False,
                  "o=open w=w1200 sel=SEL grab=A u1=UP u2=UP u3=LEFT tab=A w4=w3000 drop=A w5=w3000 pop=A x=B "
                  "back=B w6=w1500"),
    "gold-bank-empty": ("Gold.sav", False, False, "o=open w=w1200 st=START bank=DOWN,A w=w3000 cell=A ok=A"),
    "red-bank": ("Red.sav", False, False, f"o=open {_DROP}"),
    "daycare-norom": ("Gold.sav", False, True, "o=open w=w1200 st=START dc=DOWN,DOWN,A w2=w9000"),
    "daycare-rom": ("Gold.sav", True, True, "o=open w=w1200 st=START dc=DOWN,DOWN,A w2=w9000"),
}


def card(vehicle: Path, out: Path, only: list) -> None:
    """`vehicle` is the artless build with tools/b548c_vsd_vehicle.patch applied (see tools/b559_vsd.py)."""
    import b559_vsd
    import perf_vsd
    from PIL import ImageChops
    for name, (save, gen3, planted_gold, steps) in CARD_TOURS.items():
        if only and name not in only:
            continue
        run = b559_vsd.Run(argparse.Namespace(vehicle=str(vehicle), out=str(out / "card")), name)
        files = {f"/{n}": (GB / n).read_bytes() for n in ("Red.sav", "Gold.sav", "Red.gb", "Gold.gbc")}
        if planted_gold:
            files["/Gold.sav"] = planted()["GoldX"][1]
        cfg = "romgb1=/Red.gb\nromgb2=/Gold.gbc\nromask=1\nanim=0\nicdecl=1\n"
        if gen3:
            files["/Emerald.gba"] = (run.roms / "Emerald.gba").read_bytes()
            cfg += "romem=/Emerald.gba\n"
        files["/PokeDNA/config.cfg"] = cfg.encode()
        img = run.out / "card.img"
        perf_vsd.build_img(run.gs._vsd_img_bin(), img, files)
        run.boot(img)
        cells: list = []

        def shot(label: str) -> None:
            p = run.out / f"s{len(cells):02d}.png"
            run.rig.s.screen.to_pil().convert("RGB").save(p)
            cells.append((p, f"s{len(cells):02d} {label}"))

        shot("boot")
        for label, keys in (t.split("=", 1) for t in steps.split()):
            if keys == "open":
                run.open(save)
            elif keys.startswith("film:"):        # keep the frames that differ: a timed message would be missed
                _, key, n = keys.split(":")
                last = None
                run.rig.s.core.set_keys(raw=run.gs.KEY[key])
                for i in range(int(n)):
                    if i == 3:
                        run.rig.s.core.set_keys(raw=0)
                    run.rig.s.run(1)
                    im = run.rig.s.screen.to_pil().convert("RGB")
                    if i % 4 == 0 and (last is None or ImageChops.difference(im, last).getbbox()):
                        shot(f"{label} f{i}")
                        last = im
            elif keys[0] == "w":
                run.rig.s.run(int(keys[1:]))
            else:
                run.keys(keys)
            shot(f"{label} {keys}")
        v2.b6.sheet(cells, out / "sheets" / f"card-{name}.png", scale=2)
        run.off()
        img.unlink()
        print("card tour", name, len(cells), "shots", flush=True)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("plant")
    p.add_argument("--delta", type=Path, required=True)
    p.add_argument("--images", type=Path, required=True)
    p = sub.add_parser("card")
    p.add_argument("--vehicle", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--only", action="append", default=[])
    p = sub.add_parser("timing")
    p.add_argument("--images", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    for cmd in ("run", "drive"):
        p = sub.add_parser(cmd)
        p.add_argument("--images", type=Path, required=True)
        p.add_argument("--out", type=Path, required=True)
        p.add_argument("--only", action="append", default=[])
        if cmd == "drive":
            p.add_argument("--name", required=True)
            p.add_argument("image")
            p.add_argument("spec")
    a = ap.parse_args(argv)
    if a.cmd == "plant":
        plant(a.delta.resolve(), a.images.resolve())
    elif a.cmd == "card":
        card(a.vehicle.resolve(), a.out.resolve(), a.only)
    elif a.cmd == "timing":
        timing(a.images.resolve(), a.out.resolve())
    elif a.cmd == "drive":
        v2.run_group(a.name, a.image, a.spec, a.images.resolve(), a.out.resolve())
    else:
        for name, (image, spec) in GROUPS.items():
            if not a.only or name in a.only:
                v2.run_group(name, image, spec, a.images.resolve(), a.out.resolve())
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate source/gb_legal_gen.c -- the fact tables of the Game Boy legitimacy check (B562 S1).

WHAT: from the four known cartridge dumps (Red, Yellow, Gold, Crystal rev 1.1) it builds, merged over
all four games and written as NUMBERS ONLY (no names, no per-game copies):
  a) per species, what it can learn that its earlier stages cannot (TM/HM/tutor moves as a 12-byte
     bitmap over the 95 distinct ones, everything else as move-id lists);
  b) the lowest level a species was found at;
  c) the species a species evolves from, and whether its line can breed;
  d) the Gen-1 catch rates and the item ids no Gen-2 item uses;
  e) the Gen-2 in-game trades and the Gen-1 trade species.

WHY ROMS: the ROM corpus is the owner's own dumps outside the repo (pdna_paths.roms_dir()/gb). Every file is
checked by SHA-1; any other file stops the run and nothing is written. Every table is located at a known offset
and stopped on when its first 6 bytes or its count differ. After merging, the result must equal the
ANCHORS below (measured 2026-12-22, docs/B562-lanes/brief-s1.md); a difference STOPS the run. A wrong number
here can make the app accuse a real Pokemon, so an anchor is never adjusted to go green.

    python3 -I tools/gen_gb_legal.py                      # writes source/gb_legal_gen.c
    python3 -I tools/gen_gb_legal.py --mutant NAME --out PATH   # test only: skips anchors, see MUTANTS

Hand data (each with its source) is in HAND_* below. Reference decomps are cited, never copied.
"""
from __future__ import annotations

import argparse
import hashlib
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import pdna_paths  # noqa: E402

OUT_DEFAULT = ROOT / "source" / "gb_legal_gen.c"
NDEX = 251
MOVE_MAX = 251

SHA1 = {
    "Red.gb": "ea9bcae617fdf159b045185467ae58b2e4a48b9a",
    "Yellow.gb": "cc7d03262ebfaf2f06772c1a480c7d9d5f4a38e1",
    "Gold.gbc": "d8b8a3600a465308c9953dfa04f0081c05bdcb94",
    "Crystal.gbc": "f2f52230b536214ef7c9924f483392993e226cfb",
}

MUTANTS = ("yrod", "egg", "yrates", "offset", "hash")

# ---- anchors (measured 2026-12-22) -------------------------------------------------------------
ANCHOR_EVOS_GEN2 = 122
ANCHOR_TMS = 95
ANCHOR_PAIRS = 11348
ANCHOR_PAIR_CRC = 0x4F56C813
ANCHOR_BITS, ANCHOR_IDS = 4864, 1263
ANCHOR_PREVO_CRC = 0xFC49F4B4
ANCHOR_FLOOR_SUM, ANCHOR_FLOOR_CRC = 2969, 0x768F60C9
ANCHOR_RATE_CRC = 0x6C49697E
ANCHOR_FLOORS = bytes(int(x) for x in """
5 16 32 5 16 36 5 16 36 3 4 7 3 4 7 2 7 36 2 6 2 7 4 10 3 3 5 10 2 16 16 2 16 16 5 5 5 5 3 3 2 13 5 14 14 5 24 5 10 2
16 5 18 5 10 3 15 5 5 3 10 10 5 15 15 5 14 14 3 12 12 5 20 2 23 23 5 40 5 15 5 30 5 4 29 5 28 5 15 5 5 3 15 15 5 5 16 5 15 5
23 5 5 5 12 20 20 5 5 16 5 35 5 5 5 5 20 5 10 5 5 5 5 20 15 14 5 5 5 15 5 5 5 5 5 5 5 5 40 5 40 5 5 50 50 50 5 10 55 70
0 5 16 32 5 14 36 5 18 30 2 6 2 4 3 7 3 7 13 5 27 5 5 5 5 5 5 25 5 15 30 14 5 18 5 10 3 18 27 5 5 5 5 4 15 5 5 5 5 5
5 5 5 5 31 2 5 5 5 15 5 5 5 5 5 2 25 5 38 5 33 5 5 25 5 5 5 5 24 20 2 25 5 5 5 5 20 5 5 5 5 5 40 40 40 5 20 55 40 40 0
""".split())
NOBREED = (144, 145, 146, 150, 151, 201, 243, 244, 245, 249, 250, 251)

# ---- hand data ---------------------------------------------------------------------------------
# Decomp files and lines below are pret's, numbers only, at these commits (read 2026-12-22):
#   pokered    ea49f472bf4391e6f5241c007a8044a88dd6a8b0
#   pokeyellow 0a0851546ff65f65c4bb2af2b95e279e709a8653
#   pokegold   a0dad0957ac8a9ffa67e950ee3ab6715a212ded5
#   pokecrystal 8e8f7e20052a596371a77022f0392c285e51bbf1
# species -> floor. Sources: Electrode: Gold ROM 0x114DBC/0x114DE7/0x114E12 = 5C 65 17, Crystal 0x6D104 = 5D 65 17.
# Lugia, Ho-Oh: Gold 0x11C1C0 = 5C F9 28 / 0x16E928 = 5C FA 28. Raikou, Entei, Suicune: Crystal 0x1850E9 =
# 5D F5 28; roamers pokegold engine/overworld/wildmons.asm:492-500. Articuno, Zapdos, Moltres: pokered
# data/maps/objects SeafoamIslandsB4F.asm:22, PowerPlant.asm:36, VictoryRoad2F.asm:36. Mewtwo: pokered
# CeruleanCaveB1F.asm:15. Beedrill 7: Silver, pokegold data/wild/kanto_grass.asm:291.
HAND_FLOOR = {101: 23, 249: 40, 250: 40, 243: 40, 244: 40, 245: 40,
              144: 50, 145: 50, 146: 50, 150: 70, 15: 7}
# Dizzy Punch (move 146) for the seven Odd Egg babies: pokecrystal data/events/odd_eggs.asm.
# Extreme Speed (move 245) for Dratini (147): pokecrystal engine/events/dratini.asm:77.
HAND_MOVES = {172: (146,), 173: (146,), 174: (146,), 236: (146,), 238: (146,), 239: (146,), 240: (146,),
              147: (245,)}
# received species of the Red, Blue, Yellow in-game trades: pokered (Red, Blue) and pokeyellow
# data/events/trades.asm, every npctrade row except Yellow's Mew and Pidgeot (both marked unused there).
GEN1_TRADE = (30, 122, 15, 86, 83, 108, 124, 101, 114, 29, 51, 89, 47, 112, 87, 67)
# Gen-2 trades (species, DV word, OT id) the ROMs must give: 13 rows, 9 distinct
TRADES_BOTH = ((66, 0x3766, 37460), (95, 0x9666, 48926), (100, 0x9888, 29189), (142, 0x9666, 26491))
TRADES_GOLD = ((112, 0x7766, 283), (78, 0x9666, 15616))
TRADES_CRYSTAL = ((85, 0x7766, 283), (178, 0x9686, 15616), (82, 0x9666, 50082))
UNUSED_ITEMS = (6, 25, 45, 50, 56, 70, 90, 100, 115, 116, 120, 129, 135, 136, 137, 141, 142, 145, 147, 148,
                149, 153, 154, 155, 162, 171, 176, 179, 190, 195, 220, 250, 251, 252, 253, 254, 255)
CRYSTAL_NAMED = (70, 115, 116, 129)  # Crystal gave names to these four; they are key items, so they stay refused
YELLOW_EXTRA_RATES = ((148, 27), (149, 9))  # Dragonair 27, Dragonite 9


class Stop(Exception):
    """A ROM, table or anchor differs from the brief: nothing is written."""


def stop(msg: str) -> None:
    raise Stop(msg)


# ---- ROM access ---------------------------------------------------------------------------------
def load_roms(rom_dir: Path) -> dict[str, bytes]:
    """Return {file name: bytes}; Stop (naming the file) on a missing file or a SHA-1 other than the known one."""
    roms = {}
    for name, digest in SHA1.items():
        path = rom_dir / name
        if not path.is_file():
            stop(f"ROM missing: {path}")
        data = path.read_bytes()
        got = hashlib.sha1(data).hexdigest()
        if got != digest:
            stop(f"ROM {name}: SHA-1 {got} is not the known {digest}")
        roms[name] = data
    return roms


def off(bank: int, ptr: int) -> int:
    """File offset of a pointer `ptr` read in bank `bank` (below 0x4000 it is the offset itself)."""
    return ptr if ptr < 0x4000 else bank * 0x4000 + ptr - 0x4000


def u16(rom: bytes, at: int) -> int:
    return rom[at] | (rom[at + 1] << 8)


def expect_head(rom: bytes, what: str, at: int, hexhead: str) -> None:
    """Stop unless the first bytes at `at` equal `hexhead` (a hex string of any even length up to 6 bytes)."""
    got = rom[at:at + len(hexhead) // 2].hex()
    if got != hexhead:
        stop(f"{what}: first bytes at 0x{at:06X} are {got}, expected {hexhead}")


def expect_count(what: str, got: int, want: int) -> None:
    if got != want:
        stop(f"{what}: count {got}, expected {want}")


# ---- Gen 1 ---------------------------------------------------------------------------------------
def gen1_index_to_dex(rom: bytes, at: int) -> list[int]:
    expect_head(rom, "Gen-1 index->dex", at, "707320231564")
    return list(rom[at:at + 190])


def gen1_evo_learn(rom: bytes, at: int, i2d: list[int], want_evo: int, want_moves: int, head: str):
    """Return ({dex: [moves]}, [(from, to, level)]) of Gen 1 evolutions + level-up; counts checked."""
    expect_head(rom, "Gen-1 evolutions", at, head)
    learn: dict[int, list[int]] = {}
    evos: list[tuple[int, int, int]] = []
    seen = set()
    for idx in range(190):
        dex = i2d[idx]
        if dex == 0:
            continue
        ptr = u16(rom, at + 2 * idx)
        pos = off(0x0E, ptr)
        if dex in seen:
            stop(f"Gen-1 evolutions: dex {dex} listed twice")
        seen.add(dex)
        pos = _gen1_evos_at(rom, pos, dex, i2d, evos)
        moves = []
        for _ in range(64):
            if rom[pos] == 0:
                break
            moves.append(rom[pos + 1])
            pos += 2
        learn[dex] = moves
    expect_count("Gen-1 evolutions", len(evos), want_evo)
    expect_count("Gen-1 level-up moves", sum(len(m) for m in learn.values()), want_moves)
    return learn, evos


def _gen1_evos_at(rom: bytes, pos: int, dex: int, i2d: list[int], evos: list) -> int:
    for _ in range(8):
        kind = rom[pos]
        if kind == 0:
            return pos + 1
        if kind == 1:
            level, sp, pos = rom[pos + 1], rom[pos + 2], pos + 3
        elif kind == 2:
            level, sp, pos = 0, rom[pos + 3], pos + 4
        elif kind == 3:
            level, sp, pos = 0, rom[pos + 2], pos + 3
        else:
            stop(f"Gen-1 evolution kind {kind}")
        evos.append((dex, i2d[sp - 1], level))
    stop("Gen-1 evolution list does not end")
    return pos


def gen1_base(rom: bytes, at: int, nrows: int, head: str) -> dict[int, bytes]:
    expect_head(rom, "Gen-1 base stats", at, head)
    rows = {}
    for i in range(nrows):
        row = rom[at + 28 * i:at + 28 * i + 28]
        if row[0] != i + 1:
            stop(f"Gen-1 base stats row {i}: dex byte {row[0]}")
        rows[i + 1] = row
    return rows


def gen1_tm_moves(rom: bytes, at: int) -> list[int]:
    expect_head(rom, "Gen-1 TM/HM", at, "050d0e12195c")
    return list(rom[at:at + 55])


def gen1_wild(rom: bytes, at: int, i2d: list[int], nmaps: int, head: str, want_lists: int, want_slots: int):
    """Return the (level, dex) slots of the Gen-1 map tables (grass, water); lists and slots counted once each."""
    expect_head(rom, "Gen-1 wild pointers", at, head)
    if u16(rom, at + 2 * nmaps) != 0xFFFF:
        stop("Gen-1 wild pointers: no FFFF after the map pointers")
    ptrs = sorted({u16(rom, at + 2 * m) for m in range(nmaps)})
    slots, nslots = [], 0
    for p in ptrs:
        pos = off(3, p)
        for _kind in range(2):
            rate = rom[pos]
            pos += 1
            if rate:
                for k in range(10):
                    slots.append((rom[pos + 2 * k], i2d[rom[pos + 2 * k + 1] - 1]))
                pos += 20
                nslots += 10
    expect_count("Gen-1 wild lists", len(ptrs), want_lists)
    expect_count("Gen-1 wild slots", nslots, want_slots)
    return slots


def gen1_rod_pair(rom: bytes, at: int, i2d: list[int]):
    expect_head(rom, "Gen-1 good rod", at, "0a9d0a47")
    return [(rom[at + 2 * k], i2d[rom[at + 2 * k + 1] - 1]) for k in range(2)]


def red_super_rod(rom: bytes, at: int, i2d: list[int]):
    expect_head(rom, "Red super rod", at, "007d69017d69")
    ptrs, pos = [], at
    for _ in range(40):
        if rom[pos] == 0xFF:
            break
        ptrs.append(u16(rom, pos + 1))
        pos += 3
    expect_count("Red super rod rows", len(ptrs), 33)
    slots = []
    distinct = sorted(set(ptrs))
    for p in distinct:
        pos = off(3, p)
        for k in range(rom[pos]):
            slots.append((rom[pos + 1 + 2 * k], i2d[rom[pos + 2 + 2 * k] - 1]))
    expect_count("Red super rod lists", len(distinct), 10)
    expect_count("Red super rod slots", len(slots), 31)
    return slots


def yellow_super_rod(rom: bytes, at: int, i2d: list[int]):
    expect_head(rom, "Yellow super rod", at, "001b0a180a1b")
    slots, rows, pos = [], 0, at
    for _ in range(64):
        if rom[pos] == 0xFF:
            break
        for k in range(4):
            slots.append((rom[pos + 2 + 2 * k], i2d[rom[pos + 1 + 2 * k] - 1]))
        rows += 1
        pos += 9
    expect_count("Yellow super rod rows", rows, 31)
    return slots


# ---- Gen 2 ---------------------------------------------------------------------------------------
def gen2_evo_learn(rom: bytes, at: int, bank: int, head: str, want_moves: int):
    """Return ({dex: [moves]}, [(from, to, level)]) for Gen 2 (251 pointer table, bank 0x10)."""
    expect_head(rom, "Gen-2 evolutions", at, head)
    learn, evos = {}, []
    for dex in range(1, NDEX + 1):
        pos = off(bank, u16(rom, at + 2 * (dex - 1)))
        for _ in range(8):
            kind = rom[pos]
            if kind == 0:
                pos += 1
                break
            if kind == 1:
                level, sp, pos = rom[pos + 1], rom[pos + 2], pos + 3
            elif kind == 5:
                level, sp, pos = rom[pos + 1], rom[pos + 3], pos + 4
            elif kind in (2, 3, 4):
                level, sp, pos = 0, rom[pos + 2], pos + 3
            else:
                stop(f"Gen-2 evolution kind {kind} for dex {dex}")
            evos.append((dex, sp, level))
        else:
            stop("Gen-2 evolution list does not end")
        moves = []
        for _ in range(64):
            if rom[pos] == 0:
                break
            moves.append(rom[pos + 1])
            pos += 2
        learn[dex] = moves
    expect_count("Gen-2 evolutions", len(evos), ANCHOR_EVOS_GEN2)
    expect_count("Gen-2 level-up moves", sum(len(m) for m in learn.values()), want_moves)
    return learn, evos


def gen2_egg(rom: bytes, at: int, head: str, want_species: int, want_moves: int) -> dict[int, list[int]]:
    expect_head(rom, "Gen-2 egg moves", at, head)
    egg = {}
    for dex in range(1, NDEX + 1):
        pos = off(8, u16(rom, at + 2 * (dex - 1)))
        moves = []
        for _ in range(32):
            if rom[pos] == 0xFF:
                break
            moves.append(rom[pos])
            pos += 1
        if moves:
            egg[dex] = moves
    expect_count("Gen-2 egg species", len(egg), want_species)
    expect_count("Gen-2 egg moves", sum(len(m) for m in egg.values()), want_moves)
    return egg


def gen2_base(rom: bytes, at: int) -> dict[int, bytes]:
    expect_head(rom, "Gen-2 base data", at, "012d31312d41")
    rows = {}
    for dex in range(1, NDEX + 1):
        row = rom[at + 32 * (dex - 1):at + 32 * dex]
        if row[0] != dex:
            stop(f"Gen-2 base data row {dex}: dex byte {row[0]}")
        rows[dex] = row
    return rows


def gen2_tm_moves(rom: bytes, at: int, n: int) -> list[int]:
    expect_head(rom, "Gen-2 TM/HM", at, "df1daecd2e5c")
    return list(rom[at:at + n])


def gen2_grass(rom: bytes, at: int, nrows: int, head: str) -> list[tuple[int, int]]:
    expect_head(rom, "Gen-2 grass", at, head)
    slots, rows = [], 0
    for _ in range(80):
        pos = at + 47 * rows
        if rom[pos] == 0xFF:
            break
        for k in range(21):
            slots.append((rom[pos + 5 + 2 * k], rom[pos + 6 + 2 * k]))
        rows += 1
    expect_count("Gen-2 grass rows", rows, nrows)
    return slots


def gen2_water(rom: bytes, at: int, nrows: int, head: str) -> list[tuple[int, int]]:
    expect_head(rom, "Gen-2 water", at, head)
    slots, rows = [], 0
    for _ in range(80):
        pos = at + 9 * rows
        if rom[pos] == 0xFF:
            break
        for k in range(3):
            slots.append((rom[pos + 3 + 2 * k], rom[pos + 4 + 2 * k]))
        rows += 1
    expect_count("Gen-2 water rows", rows, nrows)
    return slots


def gen2_fish(rom: bytes, at: int, head: str, tg_at: int):
    """Fish groups plus their 22 time groups. Return the (level, species) slots, time-group references included."""
    expect_head(rom, "Gen-2 fish groups", at, head)
    expect_head(rom, "Gen-2 fish time groups", tg_at, "de147814de28")
    groups = [(u16(rom, at + 7 * g + 1 + 2 * r)) for g in range(13) for r in range(3)]
    slots, refs = [], []
    for p in sorted(set(groups)):
        pos = off(0x24, p)
        for _ in range(16):
            chance, sp, lv = rom[pos], rom[pos + 1], rom[pos + 2]
            if sp == 0:
                refs.append(lv)
            else:
                slots.append((lv, sp))
            pos += 3
            if chance == 0xFF:
                break
        else:
            stop("Gen-2 fish list does not end")
    for tg in range(22):
        for k in range(2):
            slots.append((rom[tg_at + 4 * tg + 1 + 2 * k], rom[tg_at + 4 * tg + 2 * k]))
    if not refs or max(refs) > 22 or min(refs) < 0:
        stop(f"Gen-2 fish time-group references {sorted(set(refs))} outside 0..22")
    return slots


def gen2_trees(rom: bytes, at: int, head: str, sets: tuple[int, ...], two_lists: tuple[int, ...],
               rocks: int) -> list[tuple[int, int]]:
    expect_head(rom, "Gen-2 trees and rocks", at, head)
    slots = []
    for s in two_lists + (rocks,):
        pos = off(0x2E, u16(rom, at + 2 * s))
        if pos != sets[s]:
            stop(f"Gen-2 tree set {s}: offset 0x{pos:06X}, expected 0x{sets[s]:06X}")
        for _ in range(2 if s != rocks else 1):
            for _k in range(16):
                chance, sp, lv = rom[pos], rom[pos + 1], rom[pos + 2]
                if chance == 0xFF:
                    pos += 1
                    break
                slots.append((lv, sp))
                pos += 3
            else:
                stop("Gen-2 tree list does not end")
    return slots


def gen2_contest(rom: bytes, at: int) -> list[tuple[int, int]]:
    expect_head(rom, "Gen-2 bug contest", at, "140a0712140d")
    slots = []
    for k in range(11):
        row = rom[at + 4 * k:at + 4 * k + 4]
        slots.append((row[2], row[1]))
        slots.append((row[3], row[1]))
    return slots


def gen2_trades(rom: bytes, at: int, n: int, head: str) -> list[tuple[int, int, int]]:
    expect_head(rom, "Gen-2 trades", at, head)
    rows = []
    for k in range(n):
        r = rom[at + 32 * k:at + 32 * k + 32]
        rows.append((r[2], (r[14] << 8) | r[15], r[17] | (r[18] << 8)))
    return rows


def item_names(rom: bytes, at: int, head: str) -> list[bytes]:
    expect_head(rom, "item names", at, head)
    names, cur, pos = [], bytearray(), at
    while len(names) < 255:
        b = rom[pos]
        pos += 1
        if b == 0x50:
            names.append(bytes(cur))
            cur = bytearray()
        else:
            cur.append(b)
    return names


TERU = bytes((0x93, 0x84, 0x91, 0x94))


def unused_item_ids(rom: bytes, at: int) -> list[int]:
    return [i + 1 for i, n in enumerate(item_names(rom, at, "8c8092938491")) if n.startswith(TERU)]


# ---- reading everything -------------------------------------------------------------------------
class Facts:
    """Everything read from the four ROMs, before merging."""

    def __init__(self, roms: dict[str, bytes], mutant: str | None):
        self.mutant = mutant
        self.read_gen1(roms["Red.gb"], roms["Yellow.gb"])
        self.read_gen2(roms["Gold.gbc"], roms["Crystal.gbc"])

    def read_gen1(self, red: bytes, yel: bytes) -> None:
        off_adj = 1 if self.mutant == "offset" else 0
        r_i2d = gen1_index_to_dex(red, 0x041024 + off_adj)
        y_i2d = gen1_index_to_dex(yel, 0x0410B1)
        self.r_learn, self.r_evos = gen1_evo_learn(red, 0x03B05C, r_i2d, 72, 728, "d871e671f271")
        self.y_learn, self.y_evos = gen1_evo_learn(yel, 0x03B1E5, y_i2d, 72, 755, "61736f737b73")
        self.r_base = gen1_base(red, 0x0383DE, 150, "012d31312d41")
        expect_head(red, "Red Mew base stats", 0x00425B, "976464646464")
        mew = red[0x00425B:0x00425B + 28]
        if mew[0] != 151:
            stop("Red Mew base stats: dex byte is not 151")
        self.r_base[151] = mew
        self.y_base = gen1_base(yel, 0x0383DE, 151, "012d31312d41")
        self.r_tm = gen1_tm_moves(red, 0x013773)
        self.y_tm = gen1_tm_moves(yel, 0x01232D)
        self.wild: list[tuple[int, int]] = []
        self.wild += gen1_wild(red, 0x00CEEB, r_i2d, 248, "dd50dd50dd50", 59, 570)
        self.wild += gen1_wild(yel, 0x00CB95, y_i2d, 249, "894d894d894d", 60, 630)
        self.wild += gen1_rod_pair(red, 0x00E27F, r_i2d) + gen1_rod_pair(yel, 0x00E12C, y_i2d)
        self.wild += red_super_rod(red, 0x00E919, r_i2d)
        if self.mutant != "yrod":
            self.wild += yellow_super_rod(yel, 0x0F5EDA, y_i2d)

    def read_gen2(self, gold: bytes, cry: bytes) -> None:
        self.g_learn, self.g_evos = gen2_evo_learn(gold, 0x0427BD, 0x10, "b369ce69ed69", 2207)
        self.c_learn, self.c_evos = gen2_evo_learn(cry, 0x0425B1, 0x10, "a767c267e167", 2215)
        self.g_egg = gen2_egg(gold, 0x0239FE, "f47b3c7e3c7e", 106, 478)
        self.c_egg = gen2_egg(cry, 0x023B11, "077d507f507f", 105, 480)
        self.g_base = gen2_base(gold, 0x051B0B)
        self.c_base = gen2_base(cry, 0x051424)
        self.g_tm = gen2_tm_moves(gold, 0x011A66, 57)
        self.c_tm = gen2_tm_moves(cry, 0x01167A, 60)
        w = self.wild
        w += gen2_grass(gold, 0x02AB35, 61, "030205050503") + gen2_grass(gold, 0x02B7C0, 30, "034b0a05140f")
        w += gen2_grass(gold, 0x02BE1C, 4, "0a021919190c")
        w += gen2_water(gold, 0x02B669, 38, "0316050fc214") + gen2_water(gold, 0x02BD43, 24, "070c0a0a7605")
        w += gen2_water(gold, 0x02BED9, 1, "03310a147614")
        w += gen2_grass(cry, 0x02A5E9, 61, "030205050503") + gen2_grass(cry, 0x02B274, 30, "03540a051403")
        w += gen2_grass(cry, 0x02B8D0, 2, "034e0a0a0a03")
        w += gen2_water(cry, 0x02B11D, 38, "0316050fc214") + gen2_water(cry, 0x02B7F7, 24, "03530a147614")
        expect_head(cry, "Crystal water swarm", 0x02B92F, "ff")
        w += gen2_fish(gold, 0x0929F7, "80526a5b6a67", 0x092BDE) + gen2_fish(cry, 0x092488, "80e364ec64f8", 0x09266F)
        w += gen2_trees(gold, 0x0BA470, "7c649c64c264", {1: 0xBA49C, 2: 0xBA4C2, 3: 0xBA4E8}, (1, 2), 3)
        crystal_sets = {1: 0xB82FA, 2: 0xB8320, 3: 0xB8346, 4: 0xB836C, 5: 0xB8392, 6: 0xB83B8, 7: 0xB83DE}
        w += gen2_trees(cry, 0x0B82E8, "fa42fa422043", crystal_sets, (1, 2, 3, 4, 5, 6), 7)
        w += gen2_contest(gold, 0x097BB8) + gen2_contest(cry, 0x097D87)
        self.g_trades = gen2_trades(gold, 0x0FCC24, 6, "0060428c9492")
        self.c_trades = gen2_trades(cry, 0x0FCE58, 7, "003f428c9492")
        self.g_unused = unused_item_ids(gold, 0x1B0000)
        self.c_unused = unused_item_ids(cry, 0x1C8000)


# ---- merging ------------------------------------------------------------------------------------
def check_trades(f: Facts) -> list[tuple[int, int, int]]:
    """Return the 9 distinct trade rows; Stop unless the ROMs hold exactly the 13 rows of the brief."""
    gold = set(f.g_trades)
    cry = set(f.c_trades)
    if gold != set(TRADES_BOTH + TRADES_GOLD) or cry != set(TRADES_BOTH + TRADES_CRYSTAL):
        stop(f"in-game trades differ: gold {sorted(gold)} crystal {sorted(cry)}")
    return sorted(gold | cry)


def check_items(f: Facts) -> None:
    if f.g_unused != list(UNUSED_ITEMS):
        stop(f"Gold unused item ids differ: {f.g_unused}")
    cry_unused = set(f.c_unused)
    if cry_unused != set(UNUSED_ITEMS) - set(CRYSTAL_NAMED):
        stop(f"Crystal unused item ids differ: {sorted(cry_unused)}")


def tm_bitmap_moves(f: Facts) -> list[int]:
    moves = sorted(set(f.r_tm) | set(f.y_tm) | set(f.g_tm) | set(f.c_tm))
    expect_count("distinct TM/HM/tutor moves", len(moves), ANCHOR_TMS)
    return moves


def bits_to_moves(row: bytes, start: int, nbytes: int, moves: list[int]) -> set[int]:
    out = set()
    for i, mv in enumerate(moves):
        if i < nbytes * 8 and (row[start + i // 8] >> (i % 8)) & 1:
            out.add(mv)
    return out


def full_learn(f: Facts) -> dict[int, set[int]]:
    """The union over the four games of every way a species learns a move itself (no earlier stages)."""
    full = {d: set() for d in range(1, NDEX + 1)}
    for learn in (f.r_learn, f.y_learn, f.g_learn, f.c_learn):
        for d, mv in learn.items():
            full[d] |= set(mv)
    for base, tms in ((f.r_base, f.r_tm), (f.y_base, f.y_tm)):
        for d, row in base.items():
            full[d] |= {m for m in row[15:19] if m} | bits_to_moves(row, 20, 7, tms)
    for base, tms in ((f.g_base, f.g_tm), (f.c_base, f.c_tm)):
        for d, row in base.items():
            full[d] |= bits_to_moves(row, 24, 8, tms)
    eggs = (f.g_egg, f.c_egg) if f.mutant != "egg" else ()
    for egg in eggs:
        for d, mv in egg.items():
            full[d] |= set(mv)
    for d, mv in HAND_MOVES.items():
        full[d] |= set(mv)
    for d, mvs in full.items():
        if any(m < 1 or m > MOVE_MAX for m in mvs):
            stop(f"species {d} has a move id outside 1..{MOVE_MAX}")
    return full


def all_evos(f: Facts) -> list[tuple[int, int, int]]:
    """Distinct (from, to, level) rows of the four games; Gen 1 must be a subset of Gen 2's species pairs."""
    pairs2 = {(a, b) for a, b, _ in f.g_evos}
    if {(a, b) for a, b, _ in f.c_evos} != pairs2:
        stop("Gold and Crystal disagree on the evolution pairs")
    for a, b, _ in f.r_evos + f.y_evos:
        if (a, b) not in pairs2:
            stop(f"Gen-1 evolution {a}->{b} is not in Gen 2")
    return sorted(set(f.g_evos + f.c_evos + f.r_evos + f.y_evos))


def prevo_table(evos: list[tuple[int, int, int]]) -> list[int]:
    prevo = [0] * (NDEX + 1)
    for a, b, _ in evos:
        if prevo[b] not in (0, a):
            stop(f"species {b} has two earlier stages")
        prevo[b] = a
    return prevo


def root_of(prevo: list[int], dex: int) -> int:
    for _ in range(4):
        if prevo[dex] == 0:
            return dex
        dex = prevo[dex]
    stop(f"species {dex}: evolution chain too long or cyclic")
    return dex


def walked(full: dict[int, set[int]], prevo: list[int]) -> dict[int, set[int]]:
    """Moves per species with the earlier stages walked (parents first)."""
    out: dict[int, set[int]] = {}
    for d in range(1, NDEX + 1):
        chain, cur = [], d
        for _ in range(4):
            chain.append(cur)
            if prevo[cur] == 0:
                break
            cur = prevo[cur]
        out[d] = set().union(*(full[c] for c in chain))
    return out


def can_breed_table(f: Facts, prevo: list[int]) -> list[bool]:
    """Index by species: True when any species of the line is not 0xFF in the base-data byte +23 of either game."""
    root_ok: dict[int, bool] = {}
    for d in range(1, NDEX + 1):
        if f.g_base[d][23] != f.c_base[d][23]:
            stop(f"egg-group byte of species {d} differs between Gold and Crystal")
        root_ok[root_of(prevo, d)] = root_ok.get(root_of(prevo, d), False) or f.g_base[d][23] != 0xFF
    return [False] + [root_ok[root_of(prevo, d)] for d in range(1, NDEX + 1)]


def floors(f: Facts, evos: list[tuple[int, int, int]], prevo: list[int], breed: list[bool]) -> list[int]:
    """Lowest level per species (index 1..251, [0] unused); 0 = none."""
    inf = 255
    fl = [inf] * (NDEX + 1)
    for lv, sp in f.wild:
        if 1 <= sp <= NDEX and lv > 0:
            fl[sp] = min(fl[sp], lv)
    for d, v in HAND_FLOOR.items():
        fl[d] = min(fl[d], v)
    for d in range(1, NDEX + 1):
        if prevo[d] == 0 and breed[d]:
            fl[d] = min(fl[d], 5)
    for _ in range(NDEX):
        changed = False
        for a, b, lv in evos:
            cand = max(fl[a], lv)
            if cand < fl[b]:
                fl[b] = cand
                changed = True
        if not changed:
            break
    else:
        stop("floors did not settle")
    fl[151] = fl[251] = 0
    return [0 if v == inf else v for v in fl]


def split_storage(full: dict[int, set[int]], prevo: list[int], tms: list[int]):
    """Return (bitmaps[251] of 12 bytes, id lists[251]) holding only what a species has and its earlier stages do not."""
    walk = walked(full, prevo)
    tmset = set(tms)
    bitmaps, lists = [], []
    for d in range(1, NDEX + 1):
        have = walk[prevo[d]] if prevo[d] else set()
        own = full[d] - have
        bm = bytearray(12)
        for i, mv in enumerate(tms):
            if mv in own:
                bm[i // 8] |= 1 << (i % 8)
        bitmaps.append(bytes(bm))
        lists.append(sorted(own - tmset))
    return bitmaps, lists


def gen1_rates(f: Facts) -> list[int]:
    """Red's catch rate for dex 1..151 (Mew from its own row), +8 in the base row."""
    return [f.r_base[d][8] for d in range(1, 152)]


def check_yellow_rates(f: Facts) -> None:
    diff = [(d, f.y_base[d][8]) for d in range(1, 152) if f.y_base[d][8] != f.r_base[d][8]]
    ok = [x for x in diff if x in YELLOW_EXTRA_RATES]
    if len(ok) != len(YELLOW_EXTRA_RATES):
        stop(f"Yellow rates differ from Red's at {diff}; expected to include {YELLOW_EXTRA_RATES}")
    for d, rate in diff:
        if (d, rate) not in YELLOW_EXTRA_RATES:
            print(f"note: Yellow rate of species {d} is {rate}, Red's {f.r_base[d][8]}; "
                  "not in the brief's extra list")


# ---- anchors ------------------------------------------------------------------------------------
def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def check_anchors(walk: dict[int, set[int]], prevo: list[int], fl: list[int], bitmaps, lists, rates: list[int],
                  breed: list[bool]) -> None:
    errs = []
    pairs = sum(len(walk[d]) for d in walk)
    pair_blob = b"".join(bytes([len(walk[d])]) + bytes(sorted(walk[d])) for d in range(1, NDEX + 1))
    nbits = sum(bin(b).count("1") for bm in bitmaps for b in bm)
    nids = sum(len(x) for x in lists)
    floor_bytes = bytes(fl[1:])
    checks = [
        ("pairs", pairs, ANCHOR_PAIRS), ("pair CRC", crc32(pair_blob), ANCHOR_PAIR_CRC),
        ("bitmap bits", nbits, ANCHOR_BITS), ("list ids", nids, ANCHOR_IDS),
        ("prevo CRC", crc32(bytes(prevo[1:])), ANCHOR_PREVO_CRC),
        ("floor sum", sum(floor_bytes), ANCHOR_FLOOR_SUM), ("floor CRC", crc32(floor_bytes), ANCHOR_FLOOR_CRC),
        ("rate CRC", crc32(bytes(rates)), ANCHOR_RATE_CRC),
        ("cannot-breed set", tuple(d for d in range(1, NDEX + 1) if not breed[d]), NOBREED),
    ]
    for what, got, want in checks:
        if got != want:
            errs.append(f"{what}: got {got}, want {want}")
    if floor_bytes != ANCHOR_FLOORS:
        diff = [(d + 1, floor_bytes[d], ANCHOR_FLOORS[d]) for d in range(NDEX) if floor_bytes[d] != ANCHOR_FLOORS[d]]
        errs.append("floors differ (species, got, anchor): " + ", ".join(map(str, diff)))
    if errs:
        stop("ANCHORS NOT REACHED:\n  " + "\n  ".join(errs))


# ---- output -------------------------------------------------------------------------------------
def c_array(ctype: str, name: str, vals, per_line: int = 16, fmt: str = "{}") -> str:
    vals = list(vals)
    lines = []
    for i in range(0, len(vals), per_line):
        lines.append("  " + ",".join(fmt.format(v) for v in vals[i:i + per_line]) + ",")
    return f"static const {ctype} {name}[{len(vals)}] = {{\n" + "\n".join(lines) + "\n};\n"


C_BODY = r"""
/* ---- accessors (pure C, bounds-checked; dex 0 or > 251 answers like the fallback) ---- */
#define NDEX 251

static uint16_t root_of(uint16_t dex) {
  uint16_t d = dex;
  for (int i = 0; i < 4; i++) {
    uint16_t p = k_prevo[d - 1];
    if (p == 0) break;
    d = p;
  }
  return d;
}

bool gbl_have(void) { return true; }

static bool has_move(uint16_t dex, uint8_t move) {
  int bit = -1;
  for (int i = 0; i < GBL_NTM; i++) {
    if (k_tmmove[i] == move) { bit = i; break; }
  }
  if (bit >= 0) return ((k_bits[dex - 1][bit >> 3] >> (bit & 7)) & 1) != 0;
  for (uint16_t i = k_lstoff[dex - 1]; i < k_lstoff[dex]; i++) {
    if (k_lst[i] == move) return true;
  }
  return false;
}

bool gbl_can_learn(uint16_t dex, uint8_t move) {
  if (dex < 1 || dex > NDEX) return true;
  uint16_t d = dex;
  for (int i = 0; i < 4 && d != 0; i++) {
    if (has_move(d, move)) return true;
    d = k_prevo[d - 1];
  }
  return false;
}

uint8_t gbl_floor(uint16_t dex) { return (dex < 1 || dex > NDEX) ? 0 : k_floor[dex - 1]; }
uint16_t gbl_prevo(uint16_t dex) { return (dex < 1 || dex > NDEX) ? 0 : k_prevo[dex - 1]; }
bool gbl_can_breed(uint16_t dex) {
  if (dex < 1 || dex > NDEX) return true;
  return ((k_breed[(dex - 1) >> 3] >> ((dex - 1) & 7)) & 1) != 0;
}

bool gbl_catch_ok(uint16_t dex, uint8_t byte) {
  if (dex < 1 || dex > NDEX) return true;
  if (byte == 0 || ((k_unused[byte >> 3] >> (byte & 7)) & 1) == 0) return true;
  uint16_t line = root_of(dex);
  for (uint16_t d = 1; d <= 151; d++) {
    if (k_rate[d - 1] == byte && root_of(d) == line) return true;
  }
  for (int i = 0; i < GBL_NXRATE; i++) {
    if (k_xrate[i][1] == byte && root_of(k_xrate[i][0]) == line) return true;
  }
  return false;
}

bool gbl_is_trade(uint16_t dex, uint8_t ot0, uint16_t dvs, uint16_t otid) {
  if (dex < 1 || dex > NDEX) return false;
  uint16_t line = root_of(dex);
  if (ot0 == 0x5D) {
    for (int i = 0; i < GBL_NTRADE1; i++) {
      if (root_of(k_trade1[i]) == line) return true;
    }
  }
  for (int i = 0; i < GBL_NTRADE2; i++) {
    if (k_trade2[i].dvs == dvs && k_trade2[i].otid == otid && root_of(k_trade2[i].dex) == line) return true;
  }
  return false;
}
"""


def render(f: Facts, tms, bitmaps, lists, prevo, fl, breed, rates, trades, unused_bits) -> str:
    offs, tot = [0], 0
    for lst in lists:
        tot += len(lst)
        offs.append(tot)
    flat = [m for lst in lists for m in lst]
    breed_bits = bytearray(32)
    for d in range(1, NDEX + 1):
        if breed[d]:
            breed_bits[(d - 1) >> 3] |= 1 << ((d - 1) & 7)
    hdr = ("/* GENERATED by tools/gen_gb_legal.py -- do not edit; git-ignored (B562 S1).\n"
           " * Fact tables of the Game Boy legitimacy check, all four games merged, numbers only. */\n"
           '#include "gb_legal_tbl.h"\n\n'
           f"#define GBL_NTM {len(tms)}\n#define GBL_NXRATE {len(YELLOW_EXTRA_RATES)}\n"
           f"#define GBL_NTRADE1 {len(GEN1_TRADE)}\n#define GBL_NTRADE2 {len(trades)}\n\n")
    parts = [hdr,
             c_array("uint8_t", "k_prevo", prevo[1:]),
             c_array("uint8_t", "k_floor", fl[1:], 25),
             c_array("uint8_t", "k_tmmove", tms),
             "static const uint8_t k_bits[251][12] = {\n"
             + "\n".join("  {" + ",".join(str(b) for b in bm) + "}," for bm in bitmaps) + "\n};\n",
             c_array("uint16_t", "k_lstoff", offs),
             c_array("uint8_t", "k_lst", flat, 25),
             c_array("uint8_t", "k_breed", breed_bits),
             c_array("uint8_t", "k_rate", rates, 25),
             "static const uint8_t k_xrate[GBL_NXRATE][2] = {"
             + ",".join("{%d,%d}" % x for x in YELLOW_EXTRA_RATES) + "};\n",
             c_array("uint8_t", "k_unused", unused_bits),
             c_array("uint8_t", "k_trade1", GEN1_TRADE),
             "static const struct { uint16_t dex; uint16_t dvs; uint16_t otid; } k_trade2[GBL_NTRADE2] = {\n"
             + ",\n".join("  {%d,0x%04X,%d}" % t for t in trades) + ",\n};\n",
             C_BODY]
    return "\n".join(parts)


def build(rom_dir: Path, mutant: str | None):
    roms = load_roms(rom_dir)
    f = Facts(roms, mutant)
    check_items(f)
    trades = check_trades(f)
    check_yellow_rates(f)
    tms = tm_bitmap_moves(f)
    full = full_learn(f)
    evos = all_evos(f)
    prevo = prevo_table(evos)
    breed = can_breed_table(f, prevo)
    fl = floors(f, evos, prevo, breed)
    bitmaps, lists = split_storage(full, prevo, tms)
    rates = gen1_rates(f)
    unused_bits = bytearray(32)
    for i in UNUSED_ITEMS:
        unused_bits[i >> 3] |= 1 << (i & 7)
    walk = walked(full, prevo)
    return f, tms, walk, prevo, fl, breed, bitmaps, lists, rates, trades, bytes(unused_bits), evos


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--mutant", choices=MUTANTS, help="test only: skip the anchors, apply one mutant")
    ap.add_argument("--out", type=Path, default=OUT_DEFAULT)
    ap.add_argument("--roms", type=Path, default=None)
    args = ap.parse_args(argv)
    if args.mutant and args.out == OUT_DEFAULT:
        print("a mutant must write to its own --out path", file=sys.stderr)
        return 2
    rom_dir = args.roms or pdna_paths.roms_dir() / "gb"
    try:
        f, tms, walk, prevo, fl, breed, bitmaps, lists, rates, trades, unused_bits, _evos = build(rom_dir, args.mutant)
        if args.mutant in (None, "hash", "offset"):
            check_anchors(walk, prevo, fl, bitmaps, lists, rates, breed)
        else:
            print(f"MUTANT {args.mutant}: anchors skipped")
    except Stop as err:
        print(f"gen_gb_legal: STOP: {err}", file=sys.stderr)
        return 2
    text = render(f, tms, bitmaps, lists, prevo, fl, breed, rates, trades, unused_bits)
    if args.mutant == "yrates":
        text = text.replace("{148,27},{149,9}", "{0,0},{0,0}")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text, encoding="utf-8")
    print(f"wrote {args.out}: {len(text)} bytes of source")
    return 0


if __name__ == "__main__":
    sys.exit(main())

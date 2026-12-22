#!/usr/bin/env python3
"""Generate source/statics.c — the SCRIPT-PLACED Pokemon table.

    python3 tools/gen_statics.py --from-rom          # from the repo root
    python3 tools/gen_statics.py --from-rom --check  # cross-check only, write nothing

WHY THIS TABLE EXISTS
  The wild-encounter table (source/encounters.c) describes one way a Pokemon can be
  obtained: stepping into grass, surfing, fishing, smashing a rock. The legality
  encounter hook used to reason as if it described the ONLY way, and that is wrong in a
  way that accuses real Pokemon.

  The Kecleon are the proof. In RSE a Kecleon on Route 119/120 is an INVISIBLE object
  event revealed with the Devon Scope; battling it runs a map script, and the script
  fixes the level itself:

      data/scripts/kecleon.inc:74      setwildbattle SPECIES_KECLEON, 30
      data/maps/Route120/scripts.inc:193  setwildbattle SPECIES_KECLEON, 30

  The route's wild table says L25-25 for the same species (src/data/wild_encounters.json,
  MAP_ROUTE119/120 land_mons), because that row is the rare Kecleon that walks into the
  grass. So a legitimately caught Devon-Scope Kecleon is met at L30 in a place whose wild
  table tops out at 25 — and the hook flagged it. The route's data simply does not
  describe how that Pokemon is obtained.

  The same shape is everywhere: the Regis (L40), Groudon/Kyogre (L70 in Emerald, L45 in
  R/S), Sudowoodo (L40), the FRLG legendary birds (L50), Snorlax (L30), and the Hypno
  that has Lostelle in Berry Forest (L30). And the mirror image of it is the GIFT: the
  Johto starters, Beldum, Castform, the fossils, Lapras, Eevee, the store Magikarp.

WHAT IS READ, AND HOW IT IS FOUND
  Two script-engine commands, whose byte layout is fixed by the macros in
  `assets/upstream/pokeemerald/asm/macros/event.inc`:

      setwildbattle  (opcode 0xB6, 6 bytes)   B6 <u16 species> <u8 level> <u16 item>
      givemon        (opcode 0x79, 15 bytes)  79 <u16 species> <u8 level> <u16 item>
                                              <4 zero bytes> <4 zero bytes> <1 zero byte>

  (Opcodes from data/script_cmd_table.inc:139 and :200. The same numbering holds in
  FRLG — see the SELF-CHECK section below for how that is demonstrated rather than
  assumed.)

  The addresses are NOT hardcoded. A raw byte scan of a 16 MiB image finds the real
  commands but also a couple of dozen coincidences in graphics and audio data, so the
  scan is confined to the EVENT-SCRIPT REGION, which is itself derived from the ROM: walk
  gMapGroups -> every map header -> its mapScripts pointer and the script pointer of
  every object / coord / background event, and take the range those pointers span. Every
  real placement lives in that span (it is where the linker puts the .inc files) and
  every coincidence measured on all five carts lives outside it.

  gMapGroups IS per-version and is the same table as source/rom_map.c:34-46, exactly
  as tools/gen_encounters.py does — nothing in the ROM points at it.

THE GATE THAT AUTHORISES TRUSTING THE OTHER FOUR CARTS
  For Emerald this tree has the full pokeemerald checkout, so the generator greps every
  data/**/*.inc for setwildbattle/givemon and requires the ROM scan to produce EXACTLY
  the same multiset of (species, level, command) — no missing entry, no extra one. If a
  byte scan reproduces a decomp's script data exactly on the one game where that can be
  measured, the same scan is trustworthy on the four where it cannot. (Same argument,
  same shape, as crosscheck_emerald in tools/gen_encounters.py.)

  SELF-CHECK on the other carts, printed for the reader rather than asserted: the result
  is version-correct in ways a wrong opcode could not fake. Ruby yields GROUDON L45 and
  no Kyogre; Sapphire yields KYOGRE L45 and no Groudon; Emerald yields both at L70 (Terra
  Cave / Marine Cave) plus Sudowoodo; FireRed and LeafGreen yield the three birds at L50,
  Mewtwo at L70 and Snorlax at L30. Those are the games' own facts.

WHAT THE TABLE NOW CARRIES BESIDE THE TWO COMMANDS (slice B1 of the legitimacy check)
  Every row is (species, level, level_hi, kind, place): `place` is the region-map
  section of the map whose script reaches the command, the record's met place.
  The place comes from a WALK, not a guess: every map's mapScripts table, object,
  coord and background scripts are decoded instruction by instruction (operand
  lengths as in source/rom_script.c) through goto / call / goto_if / call_if, and each
  command address is attributed to every map that reaches it. A script shared by four
  maps (kecleon.inc) therefore gives one row per place.
  Kinds: 1 setwildbattle, 2 givemon, 3 prize/starter/dojo (givemon whose species is a
  script variable: only the species listed in PRIZES below, each required to have a
  `setvar` of it on that map), 4 event island (setvar 0x8004/5/6 then `special`; only
  the listed species), 5 roamer, 6 Feebas tile. Kinds 3-6 are never read by
  pk_static_any, pk_static_count or pk_static_at_level: those stay the answer to "does
  this game script-place it" for kinds 1 and 2 only, so event and roamer rows cannot
  silence the availability check for Mew, Lugia, Deoxys or the beasts.
  HAND_ROWS are the facts no script command holds (starters and roamers are C code,
  Feebas is a tile list) and the one command the walk cannot reach (Emerald
  Sudowoodo). Outbreak rows ({u16 species, u16 moves[4], u8 level, u8 place}, five per
  Hoenn ROM) are found by shape, never by address; the same five rows in Ruby and
  Sapphire are stored once.
  Placement counts are checked per game against EXPECT; any difference stops the run.
  Before anything is read, a dump whose SHA-1 is not the retail one (tools/retail_roms.py)
  stops the run.

WHAT THIS TABLE DELIBERATELY DOES NOT CLAIM
  - COMPLETENESS OVER EVERY ACQUISITION ROUTE. Anything that is neither a script
    command nor in HAND_ROWS is absent. Eggs and in-game trades need no entry: met
    level 0 and met location 0xFE already exempt them.

Output source/statics.c is git-ignored (generate-locally policy, same as
source/encounters.c / source/learnsets2.c). The API it implements is the COMMITTED
source/statics.h.
"""
import pdna_paths  # noqa: E402
import retail_roms  # noqa: E402
import argparse
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ROMS = str(pdna_paths.roms_dir())
DEFAULT_DECOMP = str(pdna_paths.main_checkout() / "assets" / "upstream" / "pokeemerald")
OUT = os.path.join(ROOT, "source", "statics.c")

ROM_BASE = 0x08000000
MAX_SPECIES = 411          # Chimecho; 412 is SPECIES_EGG (matches gen_encounters.py)
MAX_ITEM = 376             # ITEMS_COUNT-1 in Emerald, the widest of the five

OP_SETWILDBATTLE = 0xB6    # data/script_cmd_table.inc:200
OP_GIVEMON       = 0x79    # data/script_cmd_table.inc:139

# The kinds, mirrored in source/statics.h.
K_BATTLE = 1
K_GIFT   = 2
K_PRIZE  = 3   # givemon whose species is a script variable: prizes, starters, dojo; or a hand row
K_EVENT  = 4   # event island: setvar 0x8004/0x8005/0x8006 then `special`
K_ROAM   = 5   # roamer (C code): hand row
K_FEEBAS = 6   # Feebas tile (C code list): hand row
KIND_NAME = {K_BATTLE: "setwildbattle", K_GIFT: "givemon", K_PRIZE: "prize/starter",
             K_EVENT: "event island", K_ROAM: "roamer", K_FEEBAS: "feebas"}

# Place ids no game uses: "any Hoenn route" and "any Kanto route" (statics.h).
PLACE_ANY_HOENN = 0xF0
PLACE_ANY_KANTO = 0xF1

# Species (Gen-3 internal ids; reference/pokeemerald_data/include/constants/species.h).
SP = dict(CLEFAIRY=35, ABRA=63, HITMONLEE=106, HITMONCHAN=107, SCYTHER=123, PINSIR=127,
          PORYGON=137, DRATINI=147, MEW=151, SUDOWOODO=185, RAIKOU=243, ENTEI=244,
          SUICUNE=245, LUGIA=249, HO_OH=250, TREECKO=277, TORCHIC=280, MUDKIP=283,
          FEEBAS=328, LATIAS=407, LATIOS=408, DEOXYS=410, BULBASAUR=1, CHARMANDER=4,
          SQUIRTLE=7)

# Kind 3, the givemon rows whose species is a script variable [M: read from the dumps,
# 2026-12-22]. (species, level, place, variable). Each needs a command at that place with
# that level and variable, and a `setvar <variable> <species>` reachable on the same
# place: the dead branch of each ROM (FireRed Pinsir 18, LeafGreen Scyther 25) is never
# listed, so it is never emitted.
_DOJO = [(SP["HITMONLEE"], 25, 0x62, 0x4001), (SP["HITMONCHAN"], 25, 0x62, 0x4001)]
_START = [(SP["BULBASAUR"], 5, 0x58, 0x4002), (SP["CHARMANDER"], 5, 0x58, 0x4002),
          (SP["SQUIRTLE"], 5, 0x58, 0x4002)]
PRIZES = {
    "FireRed":   [(SP["ABRA"], 9, 0x5E, 0x4001), (SP["CLEFAIRY"], 8, 0x5E, 0x4001),
                  (SP["DRATINI"], 18, 0x5E, 0x4001), (SP["SCYTHER"], 25, 0x5E, 0x4001),
                  (SP["PORYGON"], 26, 0x5E, 0x4001)] + _DOJO + _START,
    "LeafGreen": [(SP["ABRA"], 7, 0x5E, 0x4001), (SP["CLEFAIRY"], 12, 0x5E, 0x4001),
                  (SP["PINSIR"], 18, 0x5E, 0x4001), (SP["DRATINI"], 24, 0x5E, 0x4001),
                  (SP["PORYGON"], 18, 0x5E, 0x4001)] + _DOJO + _START,
}

# Kind 4: (species, level, place). `setvar` triple + `special`: about 90 other Emerald
# scripts look the same, so only these are accepted and every one must be found.
# Emerald species and levels: pokeemerald (commit 5eff78649e7170a877b961ef0b3da13b81a16038) data/maps/
# FarawayIsland_Interior/scripts.inc:126 (Mew), BirthIsland_Exterior/scripts.inc:82 (Deoxys),
# NavelRock_Bottom/scripts.inc:54 (Lugia), NavelRock_Top/scripts.inc:58 (Ho-Oh),
# SouthernIsland_Interior/scripts.inc:104,108 (Latios, Latias). FireRed and LeafGreen species and levels:
# measured on the FireRed rev 1 and LeafGreen rev 0 dumps (the local pokefirered copy has no map scripts).
# Place numbers: entry index in src/data/region_map/region_map_sections.json of pokeemerald (same commit)
# and, for 0xAE and 0xBB, of pokefirered (commit df4449a27cd78dd747ce269e47d3ab4a0149d8f4).
_FRLG_EVENT = [(SP["LUGIA"], 70, 0xAE), (SP["HO_OH"], 70, 0xAE), (SP["DEOXYS"], 30, 0xBB)]
EVENTS = {
    "Emerald": [(SP["MEW"], 30, 0xC9), (SP["DEOXYS"], 30, 0xC8), (SP["LUGIA"], 70, 0xD3),
                (SP["HO_OH"], 70, 0xD3), (SP["LATIAS"], 50, 0x49), (SP["LATIOS"], 50, 0x49)],
    "FireRed": _FRLG_EVENT, "LeafGreen": _FRLG_EVENT,
}

# Rows no script command holds. (species, level, level_hi, kind, place)
# Commits: pokeemerald 5eff78649e7170a877b961ef0b3da13b81a16038, pokeruby
# 63a8cbf0016b351a4e68f7036fa0b77e23d2f2c1, pokefirered df4449a27cd78dd747ce269e47d3ab4a0149d8f4.
# Starters, level 5: pokeemerald src/battle_setup.c:923 and starter_choose.c:115; pokeruby
# src/battle_setup.c:877 and starter_choose.c:50. Their place, Route 101 (0x10), was measured on seven
# starters in our own test saves.
# Roamers: level 40, pokeemerald src/roamer.c:87-92 and pokeruby src/roamer.c:65 with ROAMER_SPECIES
# (include/constants/species.h:1283,1285); level 50, pokefirered src/roamer.c:87-105.
# Feebas, L20-25: pokeemerald src/wild_encounter.c:67, pokeruby src/wild_encounter.c:23. Route 119 (0x22).
_RSE_START = [(SP[n], 5, 5, K_PRIZE, 0x10) for n in ("TREECKO", "TORCHIC", "MUDKIP")]
_FEEBAS = [(SP["FEEBAS"], 20, 25, K_FEEBAS, 0x22)]       # [M: row bytes 14 19 48 01]
_ROAM_FRLG = [(SP[n], 50, 50, K_ROAM, PLACE_ANY_KANTO) for n in ("RAIKOU", "ENTEI", "SUICUNE")]
HAND_ROWS = {
    "Sapphire":  _RSE_START + _FEEBAS + [(SP["LATIAS"], 40, 40, K_ROAM, PLACE_ANY_HOENN)],
    "Ruby":      _RSE_START + _FEEBAS + [(SP["LATIOS"], 40, 40, K_ROAM, PLACE_ANY_HOENN)],
    "Emerald":   _RSE_START + _FEEBAS + [(SP["LATIAS"], 40, 40, K_ROAM, PLACE_ANY_HOENN),
                                         (SP["LATIOS"], 40, 40, K_ROAM, PLACE_ANY_HOENN)],
    "FireRed":   _ROAM_FRLG,
    "LeafGreen": _ROAM_FRLG,
}
# The one script command the walk cannot reach: (game, species, level, kind) -> place.
# pokeemerald (commit above) data/maps/BattleFrontier_OutsideEast/scripts.inc:127; 0x3A is
# MAPSEC_BATTLE_FRONTIER in src/data/region_map/region_map_sections.json.
HAND_PLACE = {("Emerald", SP["SUDOWOODO"], 40, K_BATTLE): 0x3A}   # Battle Frontier

# Row counts the plan measured, per game: (kinds 1+2, kind 3, kind 4) with hand rows
# counted where the plan counted them. Any other count stops the run.
EXPECT = {"Sapphire": (14, 3, 0), "Ruby": (14, 3, 0), "Emerald": (18, 3, 6),
          "FireRed": (15, 10, 3), "LeafGreen": (15, 10, 3)}
EXPECT_OUTBREAK = 5


GAMES = [("Sapphire", 1), ("Ruby", 2), ("Emerald", 3), ("FireRed", 4), ("LeafGreen", 5)]

# (game code @0xAC, revision @0xBC) -> (gMapGroups, group count).
# The same addresses as this project's own source/rom_map.c:34-46, via tools/gen_encounters.py —
# keep the three in step; do not "improve" these without checking there.
VERSIONS = {
    ("BPEE", 0): (0x08486578, 34),
    ("AXVE", 0): (0x08308588, 34),
    ("AXVE", 1): (0x083085A0, 34),
    ("AXVE", 2): (0x083085A0, 34),
    ("AXPE", 0): (0x08308518, 34),
    ("AXPE", 1): (0x08308530, 34),
    ("AXPE", 2): (0x08308530, 34),
    ("BPRE", 0): (0x083526A8, 43),
    ("BPRE", 1): (0x08352718, 43),
    ("BPGE", 0): (0x08352688, 43),
    ("BPGE", 1): (0x083526F8, 43),
}


# OPERAND bytes per opcode (the opcode byte is not counted); 0xFF = trainerbattle
# (variable), 0xFE = not a command. Same numbers as k_len / k_tb in source/rom_script.c
# (one table covers all five games up to 0xC6, which is where every script walked here
# stays; anything unknown stops that path instead of guessing).
_V, _X = 0xFF, 0xFE
OPLEN = [
    0,0,0,0,4,4,5,5,1,1,2,2,0,0,1,5,  2,5,5,5,2,8,4,4,4,4,4,2,2,5,5,5,
    8,4,4,4,4,2,4,0,2,2,2,2,4,0,0,2,  0,2,0,3,2,0,2,1,1,7,7,7,2,7,7,7,
    7,7,4,0,4,4,4,4,2,4,4,2,2,2,2,6,  8,2,4,2,4,2,4,6,4,4,0,3,_V,0,0,0,
    2,2,2,6,2,3,0,4,0,0,0,0,0,0,2,4,  5,5,0,4,4,4,0,1,4,14,2,4,2,3,1,2,
    3,3,3,3,3,5,4,4,4,2,3,0,0,0,0,2,  5,5,5,3,2,3,2,1,2,2,1,4,2,3,2,2,
    0,4,8,0,2,0,1,2,5,4,8,2,4,4,0,4,  4,7,0,2,2,2,5,0,4,4,4,5,5,4,4,5,
    2,2,2,1,7,0,3,1,4,0,0,0,5,2,2,0,  2,7,3,2,0,2,0,7,0,0,0,4,1,3,3,4,
    7,3,5] + [_X] * (256 - 0xE3)
TB_LEN = [8,12,12,4,12,8,16,12,16,8,8,8,8,_X,_X,_X]   # trainerbattle tail by type
assert len(OPLEN) == 256

OP_END, OP_RETURN, OP_CALL, OP_GOTO, OP_GOTO_IF, OP_CALL_IF = 0x02, 0x03, 0x04, 0x05, 0x06, 0x07
OP_SETVAR, OP_SPECIAL, OP_TRAINERBATTLE = 0x16, 0x25, 0x5C
WALK_STEPS = 6000          # hard bound on instructions decoded per map


class RomError(Exception):
    pass


class Rom:
    """A retail Gen-3 cartridge dump, opened read-only."""

    def __init__(self, path):
        with open(path, "rb") as f:
            self.d = f.read()
        self.path = path
        if len(self.d) != 16 * 1024 * 1024:
            raise RomError("%s: %d bytes, not a 16 MiB retail image" % (path, len(self.d)))
        if self.d[0xB2] != 0x96:
            raise RomError("%s: missing the 0x96 GBA header byte" % path)
        self.code = self.d[0xAC:0xB0].decode("ascii", "replace")
        self.rev = self.d[0xBC]
        if (self.code, self.rev) not in VERSIONS:
            raise RomError("%s: unknown build %s rev %d" % (path, self.code, self.rev))
        self.map_groups, self.group_count = VERSIONS[(self.code, self.rev)]
        self._derive_groups()

    def ok(self, addr, length=1):
        if addr < ROM_BASE:
            return False
        return addr - ROM_BASE + length <= len(self.d)

    def u8(self, a):
        return self.d[a - ROM_BASE]

    def u16(self, a):
        o = a - ROM_BASE
        return self.d[o] | (self.d[o + 1] << 8)

    def u32(self, a):
        o = a - ROM_BASE
        return int.from_bytes(self.d[o:o + 4], "little")

    def _derive_groups(self):
        """Per-group map counts from consecutive pointer differences — the trick
        rom_map.c:82-109 uses, because the counts live only in the symbol sizes."""
        self.gptr, self.gsize = [], []
        for i in range(self.group_count):
            p = self.u32(self.map_groups + 4 * i)
            if not self.ok(p, 4):
                raise RomError("%s: gMapGroups[%d] = %08X out of bounds" % (self.path, i, p))
            self.gptr.append(p)
        for i in range(self.group_count):
            end = self.gptr[i + 1] if i + 1 < self.group_count else self.map_groups
            if end <= self.gptr[i] or (end - self.gptr[i]) & 3:
                raise RomError("%s: map group %d is not a whole pointer array" % (self.path, i))
            self.gsize.append((end - self.gptr[i]) >> 2)
        self.total_maps = sum(self.gsize)

    # ---- the event-script region -------------------------------------------
    def script_region(self):
        """Span of every script pointer any map header can reach.

        Map header layout is identical in RSE and FRLG for the fields used here
        (+0x04 events, +0x08 mapScripts; rom_map.c:196 relies on the same stability for
        +0x14). MapEvents is {u8 nObj, u8 nWarp, u8 nCoord, u8 nBg, ptr obj, ptr warp,
        ptr coord, ptr bg}; an object event is 24 bytes with its script at +0x10, a coord
        event 16 bytes with its script at +0x08, a bg event 12 bytes with its script (or
        an item id, for the hidden-item kind — harmless, it just widens nothing) at +0x08.

        A malformed pointer is skipped rather than fatal: this is a BOUND, and the only
        thing that matters is that it contains every real script. The count is returned so
        the caller can refuse a region derived from almost nothing."""
        ptrs = []
        for g in range(self.group_count):
            for m in range(self.gsize[g]):
                h = self.u32(self.gptr[g] + 4 * m)
                if not self.ok(h, 0x18):
                    continue
                ms = self.u32(h + 0x08)
                if ms and self.ok(ms):
                    ptrs.append(ms)
                ev = self.u32(h + 0x04)
                if not self.ok(ev, 0x14):
                    continue
                counts = (self.u8(ev), self.u8(ev + 2), self.u8(ev + 3))     # obj, coord, bg
                bases  = (self.u32(ev + 0x04), self.u32(ev + 0x0C), self.u32(ev + 0x10))
                stride = (24, 16, 12)
                inner  = (0x10, 0x08, 0x08)
                for n, base, st, off in zip(counts, bases, stride, inner):
                    if not n or not self.ok(base, st * n):
                        continue
                    for i in range(n):
                        p = self.u32(base + st * i + off)
                        if p and self.ok(p):
                            ptrs.append(p)
        if len(ptrs) < 500:
            raise RomError("%s: only %d script pointers reachable — gMapGroups is wrong"
                           % (self.path, len(ptrs)))
        return min(ptrs), max(ptrs), len(ptrs)

    # ---- the scan -----------------------------------------------------------
    def scan(self, lo, hi):
        """[(species, level, kind, address)] for every command in [lo, hi]."""
        hits = []
        for a in range(lo, hi + 1):
            b = self.u8(a)
            if b != OP_SETWILDBATTLE and b != OP_GIVEMON:
                continue
            if not self.ok(a, 15):
                continue
            sp, lvl, item = self.u16(a + 1), self.u8(a + 3), self.u16(a + 4)
            if not (1 <= sp <= MAX_SPECIES and 1 <= lvl <= 100 and item <= MAX_ITEM):
                continue
            if b == OP_GIVEMON:
                # The macro's nine trailing zero bytes (event.inc:1040-1042). They are
                # what makes the givemon scan noise-free: measured over all five carts,
                # this test alone leaves zero coincidences even before the region filter.
                if self.d[a - ROM_BASE + 6:a - ROM_BASE + 15] != b"\0" * 9:
                    continue
                hits.append((sp, lvl, K_GIFT, a))
            else:
                hits.append((sp, lvl, K_BATTLE, a))
        return hits

    # ---- the script walk -----------------------------------------------------
    def cmd_len(self, pc):
        """Bytes of the instruction at pc, or -1 when it is not a known command."""
        op = self.u8(pc)
        if op == OP_TRAINERBATTLE:
            if not self.ok(pc, 2):
                return -1
            t = self.u8(pc + 1)
            if t >= 16 or TB_LEN[t] == _X:
                return -1
            return 6 + TB_LEN[t]
        n = OPLEN[op]
        return -1 if n == _X else 1 + n

    def map_roots(self, h):
        """Every script entry point of the map whose header is at h."""
        roots = []
        ms = self.u32(h + 0x08)
        p = ms
        while ms and self.ok(p, 5) and self.u8(p) != 0 and len(roots) < 64:
            kind, ptr = self.u8(p), self.u32(p + 1)
            p += 5
            if kind in (2, 4):                 # {u16 var, u16 value, ptr} tables, var 0 ends
                q = ptr
                while self.ok(q, 8) and self.u16(q) != 0 and len(roots) < 64:
                    roots.append(self.u32(q + 4))
                    q += 8
            else:
                roots.append(ptr)
        ev = self.u32(h + 0x04)
        if self.ok(ev, 0x14):
            nobj, ncoord, nbg = self.u8(ev), self.u8(ev + 2), self.u8(ev + 3)
            obj, coord, bg = self.u32(ev + 4), self.u32(ev + 12), self.u32(ev + 16)
            if nobj and self.ok(obj, 24 * nobj):
                roots += [self.u32(obj + 24 * i + 0x10) for i in range(nobj)]
            if ncoord and self.ok(coord, 16 * ncoord):          # script at +12
                roots += [self.u32(coord + 16 * i + 12) for i in range(ncoord)]
            if nbg and self.ok(bg, 12 * nbg):                   # script at +8, kinds 0-4
                roots += [self.u32(bg + 12 * i + 8) for i in range(nbg)
                          if self.u8(bg + 12 * i + 5) < 5]
        return [r for r in roots if r and self.ok(r)]

    def walk_map(self, roots):
        """Set of instruction addresses reachable from roots: linear decode, following
        goto, call, goto_if and call_if; end, return and unknown commands stop a path."""
        seen, todo, steps = set(), list(roots), 0
        while todo:
            pc = todo.pop()
            while pc not in seen and self.ok(pc) and steps < WALK_STEPS:
                steps += 1
                n = self.cmd_len(pc)
                if n < 0 or not self.ok(pc, n):
                    break
                seen.add(pc)
                op = self.u8(pc)
                if op in (OP_END, OP_RETURN):
                    break
                if op in (OP_GOTO, OP_CALL):
                    todo.append(self.u32(pc + 1))
                    if op == OP_GOTO:
                        break
                elif op in (OP_GOTO_IF, OP_CALL_IF):
                    todo.append(self.u32(pc + 2))
                pc += n
        return seen

    def reach(self):
        """{command address: sorted places of every map whose scripts reach it}."""
        out = {}
        for g in range(self.group_count):
            for m in range(self.gsize[g]):
                h = self.u32(self.gptr[g] + 4 * m)
                if not self.ok(h, 0x18):
                    continue
                place = self.u8(h + 0x14)
                for a in self.walk_map(self.map_roots(h)):
                    out.setdefault(a, set()).add(place)
        return {a: sorted(v) for a, v in out.items()}

    def var_gives(self, lo, hi):
        """[(address, variable, level)]: givemon whose species is a script variable."""
        out = []
        for a in range(lo, hi + 1):
            if self.u8(a) != OP_GIVEMON or not self.ok(a, 15):
                continue
            var = self.u16(a + 1)
            if var >= 0x4000 and self.d[a - ROM_BASE + 6:a - ROM_BASE + 15] == b"\0" * 9:
                out.append((a, var, self.u8(a + 3)))
        return out

    def setvars(self, lo, hi):
        """[(address, variable, value)] for every setvar in the region."""
        return [(a, self.u16(a + 1), self.u16(a + 3)) for a in range(lo, hi + 1)
                if self.u8(a) == OP_SETVAR and self.ok(a, 5)]

    def event_islands(self, lo, hi):
        """[(address, species, level)]: setvar 0x8004 / 0x8005 / 0x8006, then `special`."""
        out = []
        for a in range(lo, hi + 1):
            if not self.ok(a, 17) or self.u8(a) != OP_SETVAR or self.u16(a + 1) != 0x8004:
                continue
            if (self.u8(a + 5) == OP_SETVAR and self.u16(a + 6) == 0x8005 and
                    self.u8(a + 10) == OP_SETVAR and self.u16(a + 11) == 0x8006 and
                    self.u8(a + 15) == OP_SPECIAL):
                out.append((a, self.u16(a + 3), self.u16(a + 8)))
        return out

    def outbreaks(self):
        """Outbreak rows {u16 species, u16 moves[4], u8 level, u8 place}: the one run of
        five rows in the image whose species are Hoenn ids, whose moves are valid and
        distinct with the zeros last, and whose place is a Hoenn route (0x10-0x31).
        [(species, (m0, m1, m2, m3), level, place)] or [] when this ROM has none; more
        than one such run is an error."""
        d = self.d

        def good(o):
            sp, m0, m1, m2, m3, lv, pl = struct.unpack_from("<5H2B", d, o)
            ms = (m0, m1, m2, m3)
            nz = [m for m in ms if m]
            return (277 <= sp <= MAX_SPECIES and m0 > 0 and max(ms) <= 354 and
                    list(ms) == nz + [0] * (4 - len(nz)) and len(set(nz)) == len(nz) and
                    1 <= lv <= 100 and 0x10 <= pl <= 0x31)
        runs, o = [], 0
        while o + 12 <= len(d):
            if not good(o):
                o += 4
                continue
            k = 0
            while o + 12 * (k + 1) <= len(d) and good(o + 12 * k):
                k += 1
            if k >= 3:
                runs.append((o, k))
            o += 12 * k
        runs = [r for r in runs if r[1] >= EXPECT_OUTBREAK]
        if not runs:
            return []
        if len(runs) != 1 or runs[0][1] != EXPECT_OUTBREAK:
            raise RomError("%s: outbreak shape matched %r, expected one run of %d"
                           % (self.path, runs, EXPECT_OUTBREAK))
        o = runs[0][0]
        rows = []
        for i in range(EXPECT_OUTBREAK):
            sp, m0, m1, m2, m3, lv, pl = struct.unpack_from("<5H2B", d, o + 12 * i)
            rows.append((sp, (m0, m1, m2, m3), lv, pl))
        return rows


# ---------------------------------------------------------------------------
# The Emerald gate: the ROM scan must reproduce the decomp's script sources exactly.
# ---------------------------------------------------------------------------
def _defines(path, prefix):
    out = {}
    for line in open(path, encoding="utf-8", errors="replace"):
        m = re.match(r"\s*#define\s+(" + prefix + r"\w+)\s+(0[xX][0-9A-Fa-f]+|\d+)\s*$",
                     line.rstrip())
        if m:
            out[m.group(1)] = int(m.group(2), 0)
    return out


def species_names():
    p = os.path.join(ROOT, "reference", "pokeemerald_data", "include", "constants", "species.h")
    if not os.path.exists(p):
        return {}
    names = {}
    for k, v in _defines(p, "SPECIES_").items():
        names.setdefault(v, k[len("SPECIES_"):])
    return names


def decomp_truth(decomp):
    """Multiset {(species, level, kind): count} from every data/**/*.inc in the checkout."""
    spec_h = os.path.join(ROOT, "reference", "pokeemerald_data", "include",
                          "constants", "species.h")
    data = os.path.join(decomp, "data")
    if not os.path.isdir(data) or not os.path.exists(spec_h):
        return None
    spec = _defines(spec_h, "SPECIES_")
    truth = {}
    for root, _, files in os.walk(data):
        for fn in files:
            if not fn.endswith(".inc"):
                continue
            for line in open(os.path.join(root, fn), encoding="utf-8", errors="replace"):
                m = re.match(r"\s*(setwildbattle|givemon)\s+(SPECIES_\w+)\s*,\s*(\d+)", line)
                if not m:
                    continue
                sp = spec.get(m.group(2))
                if sp is None:
                    continue
                k = K_BATTLE if m.group(1) == "setwildbattle" else K_GIFT
                key = (sp, int(m.group(3)), k)
                truth[key] = truth.get(key, 0) + 1
    return truth


def crosscheck_emerald(hits, decomp, names):
    truth = decomp_truth(decomp)
    if truth is None:
        return None
    got = {}
    for sp, lvl, k, _ in hits:
        got[(sp, lvl, k)] = got.get((sp, lvl, k), 0) + 1
    problems = []
    for key in sorted(set(truth) | set(got)):
        sp, lvl, k = key
        if truth.get(key, 0) != got.get(key, 0):
            problems.append("%-12s L%-3d %-13s decomp x%d vs rom x%d"
                            % (names.get(sp, "#%d" % sp), lvl, KIND_NAME[k],
                               truth.get(key, 0), got.get(key, 0)))
    return {"truth": truth, "got": got, "problems": problems}


# ---------------------------------------------------------------------------
# Rows: every command with its place, plus the listed variable-species, event and hand rows
# ---------------------------------------------------------------------------
def build_rows(rom, name, hits, lo, hi, reach):
    """Sorted [(species, level, level_hi, kind, place)] for one ROM. Raises RomError when a
    command has no place and no HAND_PLACE entry, when a listed prize or event row is not
    in the ROM, or when the per-game counts differ from EXPECT."""
    rows = set()
    for sp, lvl, k, a in hits:
        places = reach.get(a)
        if not places:
            hand = HAND_PLACE.get((name, sp, lvl, k))
            if hand is None:
                raise RomError("%s: command at %08X (species %d L%d) is reached by no map "
                               "and has no hand place" % (name, a, sp, lvl))
            places = [hand]
        for pl in places:
            rows.add((sp, lvl, lvl, k, pl))

    gives, sets = rom.var_gives(lo, hi), rom.setvars(lo, hi)
    for sp, lvl, pl, var in PRIZES.get(name, []):
        have_give = any(v == var and l == lvl and pl in reach.get(a, ()) for a, v, l in gives)
        have_set = any(v == var and val == sp and pl in reach.get(a, ())
                       for a, v, val in sets)
        if not (have_give and have_set):
            raise RomError("%s: prize species %d L%d place %02X: command %s, setvar %s"
                           % (name, sp, lvl, pl, have_give, have_set))
        rows.add((sp, lvl, lvl, K_PRIZE, pl))

    islands = rom.event_islands(lo, hi)
    for sp, lvl, pl in EVENTS.get(name, []):
        found = [a for a, s_, l in islands if s_ == sp and l == lvl and pl in reach.get(a, ())]
        if not found:
            raise RomError("%s: event island species %d L%d place %02X not found"
                           % (name, sp, lvl, pl))
        rows.add((sp, lvl, lvl, K_EVENT, pl))

    for r in HAND_ROWS.get(name, []):
        rows.add(r)

    out = sorted(rows, key=lambda r: (r[0], r[1], r[3], r[4], r[2]))
    got = (sum(1 for r in out if r[3] in (K_BATTLE, K_GIFT)),
           sum(1 for r in out if r[3] == K_PRIZE), sum(1 for r in out if r[3] == K_EVENT))
    if got != EXPECT[name]:
        raise RomError("%s: row counts (battle+gift, prize, event) %r, expected %r"
                       % (name, got, EXPECT[name]))
    return out


# ---------------------------------------------------------------------------
# Emit
# ---------------------------------------------------------------------------
def emit(tables, stats, outbreaks, out_path, names):
    nbytes = (MAX_SPECIES + 1 + 7) // 8
    with open(out_path, "w") as c:
        c.write("/* GENERATED by tools/gen_statics.py --from-rom - do not edit.\n"
                " *\n"
                " * Pokemon a MAP SCRIPT places (setwildbattle) or hands over (givemon), with\n"
                " * the region-map section of the map that reaches the command, plus the\n"
                " * prizes, event islands, roamers and Feebas rows and the mass-outbreak rows.\n"
                " * Read out of retail cartridge dumps. See source/statics.h for the contract\n"
                " * and tools/gen_statics.py for how each row is found.\n")
        for name, _ in GAMES:
            s = stats.get(name)
            if not s:
                c.write(" *   %-9s ROM not available at generation time -> empty table\n" % name)
                continue
            c.write(" *\n *   %-9s scripts %08X..%08X -> %d row(s):\n"
                    % (name, s["lo"], s["hi"], len(tables[name])))
            for sp, lvl, hi, k, pl in tables[name]:
                c.write(" *      %-13s L%-3d%s  %-13s place %02X\n"
                        % (names.get(sp, "#%d" % sp), lvl, "-%d" % hi if hi != lvl else "   ",
                           KIND_NAME[k], pl))
        c.write(" */\n#define PK_STATICS_IMPL\n#include \"statics.h\"\n\n")
        c.write("#define NSPECIES %d\n#define ANYBYTES %d\n\n" % (MAX_SPECIES + 1, nbytes))

        for name, _ in GAMES:
            rows = tables.get(name, [])
            sym = name.lower()
            if not rows:
                c.write("/* %s: no ROM at generation time */\n\n" % name)
                continue
            c.write("static const PkStaticEntry s_st_%s[%d] = {\n" % (sym, len(rows)))
            for i in range(0, len(rows), 3):
                c.write("  " + " ".join("{%3d,%3d,%3d,%d,0x%02X}," % r
                                        for r in rows[i:i + 3]) + "\n")
            c.write("};\n")
            bits = bytearray(nbytes)
            for sp, _, _, k, _ in rows:
                if k in (K_BATTLE, K_GIFT):          # kinds 1 and 2 only: statics.h
                    bits[sp >> 3] |= 1 << (sp & 7)
            c.write("static const uint8_t s_any_%s[ANYBYTES] = {%s};\n\n"
                    % (sym, ",".join("0x%02x" % b for b in bits)))

        c.write("typedef struct { const PkStaticEntry* rows; uint16_t n; uint16_t n12;"
                " const uint8_t* any; } PkStaticTable;\n")
        c.write("static const PkStaticTable s_tab[6] = {\n  {0,0,0,0},   /* index 0 is unused:"
                " game ids start at 1 (Sapphire) */\n")
        for name, gid in GAMES:
            rows = tables.get(name, [])
            sym = name.lower()
            if rows:
                # n12 = distinct (species, level, kind) of kinds 1 and 2: pk_static_count's
                # answer, unchanged by the place column.
                n12 = len({(r[0], r[1], r[3]) for r in rows if r[3] in (K_BATTLE, K_GIFT)})
                c.write("  {s_st_%s, %d, %d, s_any_%s},   /* %d %s */\n"
                        % (sym, len(rows), n12, sym, gid, name))
            else:
                c.write("  {0, 0, 0, 0},   /* %d %s - table not generated */\n" % (gid, name))
        c.write("};\n\n")

        c.write("static const PkOutbreak s_outbreak[%d] = {\n" % max(len(outbreaks), 1))
        for sp, mv, lv, pl in outbreaks:
            c.write("  {%d, {%d,%d,%d,%d}, %d, 0x%02X},   /* %s */\n"
                    % (sp, mv[0], mv[1], mv[2], mv[3], lv, pl, names.get(sp, "#%d" % sp)))
        if not outbreaks:
            c.write("  {0, {0,0,0,0}, 0, 0},   /* no outbreak table in any ROM */\n")
        c.write("};\n#define N_OUTBREAK %d\n\n" % len(outbreaks))

        c.write(r"""static const PkStaticTable* tab(uint8_t g){
  return (g >= 1 && g <= 5) ? &s_tab[g] : 0;
}

bool pk_static_have_data(void){
  for (int i = 1; i <= 5; i++) if (s_tab[i].n) return true;
  return false;
}

/* Kinds 1 and 2 only, one per distinct (species, level, kind): the places do not count. */
int pk_static_count(uint8_t g){ const PkStaticTable* t = tab(g); return t ? (int)t->n12 : 0; }

/* The bitmap holds kinds 1 and 2 only: an event, roamer or prize row must not make the
 * availability check think this game places that species by script. */
int pk_static_any(uint8_t g, uint16_t species){
  const PkStaticTable* t = tab(g);
  if (!t || !t->n) return PK_STATIC_NO_DATA;
  if (species >= NSPECIES) return PK_STATIC_NO;
  return (t->any[species >> 3] >> (species & 7)) & 1 ? PK_STATIC_YES : PK_STATIC_NO;
}

/* The rows are sorted by (species, level, kind, place), so a linear walk of one species'
 * slice is bounded by the handful of rows it has (the longest is a few). */
int pk_static_list(uint8_t g, uint16_t species, const PkStaticEntry** out){
  const PkStaticTable* t = tab(g);
  if (!t || !t->n) return 0;
  int i = 0, n = 0;
  while (i < (int)t->n && t->rows[i].species < species) i++;
  while (i + n < (int)t->n && t->rows[i + n].species == species) n++;
  if (n && out) *out = &t->rows[i];
  return n;
}

int pk_static_at_level(uint8_t g, uint16_t species, uint8_t level){
  const PkStaticTable* t = tab(g);
  if (!t || !t->n) return PK_STATIC_NO_DATA;
  const PkStaticEntry* r = 0;
  int n = pk_static_list(g, species, &r);
  for (int i = 0; i < n; i++)
    if ((r[i].kind == PK_STATIC_BATTLE || r[i].kind == PK_STATIC_GIFT) && r[i].level == level)
      return PK_STATIC_YES;
  return PK_STATIC_NO;
}

int pk_static_has_rows(uint8_t g, uint16_t species){
  const PkStaticTable* t = tab(g);
  if (!t || !t->n) return PK_STATIC_NO_DATA;
  return pk_static_list(g, species, 0) > 0 ? PK_STATIC_YES : PK_STATIC_NO;
}

static bool place_hit(uint8_t row_place, uint8_t place){
  if (row_place == PK_PLACE_ANY_HOENN) return place >= 0x10 && place <= 0x31;
  if (row_place == PK_PLACE_ANY_KANTO) return place >= 0x65 && place <= 0x7D;
  return row_place == place;
}

int pk_static_match(uint8_t g, uint16_t species, uint8_t level, uint8_t place){
  const PkStaticTable* t = tab(g);
  if (!t || !t->n) return PK_STATIC_NO_DATA;
  const PkStaticEntry* r = 0;
  int n = pk_static_list(g, species, &r), best = 0;
  for (int i = 0; i < n; i++)
    if (level >= r[i].level && level <= r[i].level_hi && place_hit(r[i].place, place) &&
        (best == 0 || r[i].kind < best))
      best = r[i].kind;
  return best;
}

int pk_outbreak_count(void){ return N_OUTBREAK; }

const PkOutbreak* pk_outbreak_match(uint16_t species, uint8_t level, uint8_t place){
  for (int i = 0; i < N_OUTBREAK; i++)
    if (s_outbreak[i].species == species && s_outbreak[i].level == level &&
        s_outbreak[i].place == place) return &s_outbreak[i];
  return 0;
}
""")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--from-rom", action="store_true",
                    help="read the script commands out of the retail dumps (the only mode)")
    ap.add_argument("--roms", default=DEFAULT_ROMS, help="directory holding <Game>.gba")
    ap.add_argument("--decomp", default=DEFAULT_DECOMP,
                    help="pokeemerald checkout used to GATE the Emerald extraction")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--check", action="store_true", help="cross-check only; write nothing")
    args = ap.parse_args()

    if not args.from_rom:
        ap.error("--from-rom is required: the cartridge is the source; see the docstring")

    bad = retail_roms.wrong_dumps(args.roms)
    if bad:
        for line in bad:
            print("  " + line + " -> refusing to write")
        return 1

    names = species_names()
    tables, stats, missing, all_hits, outbreak_rows = {}, {}, [], {}, {}
    for name, _ in GAMES:
        path = os.path.join(args.roms, name + ".gba")
        if not os.path.exists(path):
            missing.append(name)
            print("  %-10s MISSING (%s) -> empty table, the hook stays silent for this game"
                  % (name, path))
            continue
        rom = Rom(path)
        lo, hi, nptr = rom.script_region()
        hits = rom.scan(lo, hi)
        all_hits[name] = hits
        try:
            rows = build_rows(rom, name, hits, lo, hi, rom.reach())
            ob = rom.outbreaks()
        except RomError as e:
            print("  %-10s %s -> refusing to write" % (name, e))
            return 1
        tables[name] = rows
        outbreak_rows[name] = ob
        stats[name] = {"lo": lo, "hi": hi, "nptr": nptr, "hits": len(hits)}
        print("  %-10s %s rev %d  scripts %08X..%08X (%d ptrs)  %d command(s) -> %d row(s), "
              "%d species, %d outbreak row(s)"
              % (name, rom.code, rom.rev, lo, hi, nptr, len(hits), len(rows),
                 len({r[0] for r in rows}), len(ob)))
        for sp, lvl, lhi, k, pl in rows:
            print("        %-13s L%-3d%s %-13s place %02X"
                  % (names.get(sp, "#%d" % sp), lvl, "-%d" % lhi if lhi != lvl else "   ",
                     KIND_NAME[k], pl))

    # Ruby and Sapphire carry the same outbreak rows (checked, not assumed); one list.
    if "Ruby" in outbreak_rows and "Sapphire" in outbreak_rows:
        if outbreak_rows["Ruby"] != outbreak_rows["Sapphire"]:
            print("Ruby and Sapphire outbreak rows differ -> refusing to write")
            return 1
    outbreaks = sorted({r for v in outbreak_rows.values() for r in v},
                       key=lambda r: (r[0], r[2], r[3], r[1]))

    # THE GATE. Emerald is the one cart with a full decomp in this tree; if the byte scan
    # reproduces its script sources exactly, the same scan is trustworthy on the four
    # carts where nothing exists to compare against.
    if "Emerald" in all_hits:
        cc = crosscheck_emerald(all_hits["Emerald"], args.decomp, names)
        if cc is None:
            print("\ngate: SKIPPED (no pokeemerald checkout at %s) — NOT writing a table\n"
                  "      that nothing verified. Point --decomp at a checkout." % args.decomp)
            return 1
        print("\ngate vs pokeemerald data/**/*.inc: %d command(s) in the decomp, "
              "%d distinct (species, level, kind)"
              % (sum(cc["truth"].values()), len(cc["truth"])))
        if cc["problems"]:
            for p in cc["problems"]:
                print("    ! " + p)
            print("  %d mismatch(es) — the extraction is NOT clean, refusing to write"
                  % len(cc["problems"]))
            return 1
        print("  EXACT MATCH: every setwildbattle/givemon in the checkout, and nothing else.")
    else:
        print("\ngate: SKIPPED (no Emerald.gba) — refusing to write an ungated table")
        return 1

    if args.check:
        print("\n--check: nothing written")
        return 0

    emit(tables, stats, outbreaks, args.out, names)
    total = sum(len(v) for v in tables.values())
    print("\nstatics.c: %d rows over %d game(s), ~%d B of const data "
          "(%d B rows + %d B species bitmaps + table-of-tables)"
          % (total, len(tables), total * 6 + 5 * ((MAX_SPECIES + 1 + 7) // 8) + 6 * 12 + len(outbreaks) * 12,
             total * 6, 5 * ((MAX_SPECIES + 1 + 7) // 8)))
    if missing:
        print("missing ROMs: %s" % ", ".join(missing))
    print("written:", args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())

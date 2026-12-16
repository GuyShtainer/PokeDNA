#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b536_npc_shot.py -- B536 step 2: NPCs are present after a real Gen-2 Continue on a warped save (retail Gold, mGBA).

The corpus Gold save is placed in Elm's Lab (group 24 number 5, block y2 x4) by the surgery tool (`warp2x 24 5 2 4`) and
the retail ROM is booted through gb_roundtrip's real Continue.  After the fade settles the overworld frame is kept and
the engine's object-struct table (wObjectStructs 0xd1fd, 13 x 0x28 bytes, byte 0 = sprite id, byte 1 = map-object
index; pokegold.sym) is read back: slot 0 is the player, any other slot with a sprite id is a spawned NPC.

    PDNA_TOOLKIT=<gba-toolkit> /usr/local/bin/python3 tools/b536_npc_shot.py [OUTDIR]   (default <main>/tmp/b536-pins-out/npc)
Output frames are retail art: they live under tmp/, never in the repo.  Exit 1 unless the lab's SCIENTIST (0x3c) and POKE_BALL (0x54) sprites are live in wObjectStructs."""
from __future__ import annotations

import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gb_retail_gate as g  # noqa: E402
import pdna_paths  # noqa: E402

CORPUS = pdna_paths.roms_dir() / "gb"
MAIN = pdna_paths.main_checkout()
OUT = Path(sys.argv[1]) if len(sys.argv) > 1 else MAIN / "tmp" / "b536-pins-out" / "npc"
OBJ_ADDR, OBJ_N, OBJ_LEN = 0xD1FD, 13, 0x28


def main() -> int:
    OUT.mkdir(parents=True, exist_ok=True)
    binary = g.build_tool(OUT)
    rom, sav = CORPUS / "Gold.gbc", CORPUS / "Gold.sav"
    edited = OUT / "gold_lab.sav"
    rc, _so, se = g.run_surgery(binary, sav, edited, [["warp2x", "24", "5", "2", "4"]], rom=rom)
    if rc:
        print("surgery failed:", se.strip())
        return 2
    sys.path.insert(0, str(HERE))
    import gb_roundtrip as rt
    rep, gb = rt.roundtrip(str(rom), str(edited), str(OUT / "boot"), want_party=False, vendor=str(g.DEFAULT_VENDOR),
                           rtc=rt._parse_rtc("2004-09-06 10:00:00"), log=lambda *a, **k: None)
    print("verdict", rep.get("verdict"))
    gb.step(900)   # let the map fade-in and the first idle frames finish
    gb.screenshot(OUT / "gold_lab_continue.png", scale=2)
    raw = bytes(gb.read_mem(OBJ_ADDR, OBJ_N * OBJ_LEN))
    live = [(i, raw[i * OBJ_LEN], raw[i * OBJ_LEN + 1]) for i in range(OBJ_N) if raw[i * OBJ_LEN] not in (0, 0xFF)]
    print("object structs (slot, sprite, map-object idx):", live)
    npcs = [t for t in live if t[0] != 0]
    print("NPC structs live:", len(npcs))
    sprites = {t[1] for t in npcs}
    # oracle (pokegold sprite_constants.asm, facts only): SPRITE_SCIENTIST 0x3c = the aide, SPRITE_POKE_BALL 0x54 = a starter ball
    print("expect sprites {0x3c scientist, 0x54 poke ball} live:", {0x3C, 0x54} <= sprites)
    return 0 if rep.get("verdict") == "accept" and {0x3C, 0x54} <= sprites else 1


if __name__ == "__main__":
    sys.exit(main())

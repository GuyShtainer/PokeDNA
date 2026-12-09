#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-X4 part B: retail-gate cases for the Gen-2 CROSS-MAP place (--op warp2x).

Every case runs on Gold AND Crystal through a real Continue boot of a save written by the
surgery tool's `warp2x GROUP NUMBER BX BY` (the SAME gb2xwarp_build + gb2xwarp_apply the place
screen calls). Every expectation is pinned independently of the code under test:

  maps    New Bark (24,4) is where the corpus saves stand. Route 29 = (24,3); Cherrygrove City =
          (26,3), 20x9 blocks (constants/map_constants.asm, group 26 map 3). Two road seams:
          New Bark -west-> Route 29 -west-> Cherrygrove.
  oracle  warps and object events of the landing maps are read straight off the ROM at the
          `<Map>_MapEvents` labels of the decomp's symbol file (assets/upstream/<repo>/symbols):
          a different reader from source/rom_gbmap2.c. Object event bytes are (sprite, y+4, x+4,
          movement, ..., event flag lo, hi); warps are (y, x, dest warp, group, number).
  WRAM    every address comes from the same symbol file (wMapGroup.., wObjectStructs, wMapObjects,
          wObjectMasks); an object struct holds the map object index at +1 and MAP_X/MAP_Y at
          +0x10/+0x11 (both +4).
  seam    Route 29's west connection into Cherrygrove has offset 0: Cherrygrove x=39 -> Route 29 x=0,
          same y (host_romgbmap2_test.c seam_pin pins the same numbers).
  ball    EVENT_ROUTE_29_POTION = bit 1709 on both games (tools/gb_mlflip_case.py:9); the ball is
          the Route 29 object whose event flag is 1709 in the ROM's own table.
  write   the primary-copy write set is derived from the symbol addresses (file offset = 0x2009 +
          symbol - wGameData); every other changed byte must be the mirror copy of a declared byte
          (gen2_save.c's mirror map, copied here as literals) or one of the two checksums.

FINDING (P472-X4, fixed by P472-FX3B): Continue runs MapSetupScript_Continue, which calls neither
LoadMapObjects nor InitializeVisibleSprites, so an NPC already inside the screen at the first frame would have
NO struct until the player stepped away and back. gb2xwarp_apply now creates those structs (the "people" case:
the Cherrygrove youngster is present at the first frame and stays), and writes the landing map's scene pointer
(the "scene" case). The "npc" and "ball" cases still start their people outside the window and walk them in,
which proves the object table, the masks and the positions through the game's own spawn.

MUTANT NOTE: a stale object struct seeded into the save (see _seed_stale_structs) sits INSIDE the landing screen,
so the game's own Continue keeps it; the "leave structs 1-12" mutant of the writer is RED here. (The first seed
sat off screen, where the game deletes it itself, and could not fail.)

Entry point: run_x4b_case(name, info, rom, sav, work, binary, python, vendor, tally), same signature as
run_flags_case. `python3 tools/gb2_xmap_case.py --mutants` builds the mutated surgery tools and prints
which ones the cases catch.
"""
from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import gb_retail_gate as g

PROJECT = g.PROJECT_ROOT
SYM_FILES = {"gold": "pokegold/symbols/pokegold.sym", "crystal": "pokecrystal/symbols/pokecrystal.sym"}
CASE = "xmap2 (P472-X4-B)"

NEW_BARK, ROUTE29, CHERRYGROVE, CG_POKECENTER = (24, 4), (24, 3), (26, 3), (26, 5)
CG_DIMS = (20, 9)                 # blocks
BALL_FLAG = 1709
FLAGS_BYTE_BIT = 5                # 1709 % 8
STEP = "12:40"                    # a 12-frame hold is exactly one Gen-2 step (probed on both games)
SLOW = "12:150"                   # a step that ends in a door fade
WRITE_BASE = 0x2009               # file offset of wGameData in both games
PRIMARY_END = {"gold": 0x2D68, "crystal": 0x2B82}
CHECKSUMS = {"gold": (0x2D69, 0x7E6D), "crystal": (0x2D0D, 0x1F0D)}      # primary, backup (two bytes each)
MIRRORS = {                       # source/gen2_save.c k_gs_mirror / k_c_mirror: (from, to inclusive, dest)
    "gold": ((0x2009, 0x222E, 0x15C7), (0x222F, 0x23D8, 0x3D96), (0x23D9, 0x2855, 0x0C6B),
             (0x2856, 0x2889, 0x7E39), (0x288A, 0x2D68, 0x10E8)),
    "crystal": ((0x2009, 0x2B82, 0x1209),),
}
STRUCT_LEN = 40
NSTRUCT = 13                      # player + 12


# ---------------------------------------------------------------- oracles (symbols + ROM)

def _sym_table(name):
    path = PROJECT / "assets" / "upstream" / SYM_FILES[name]
    if not path.exists():
        raise FileNotFoundError(f"{path} missing: rsync assets/upstream from the main checkout")
    table = {}
    for line in path.read_text().splitlines():
        m = re.match(r"([0-9a-f]{2}):([0-9a-f]{4}) (\S+)$", line.strip())
        if m and m.group(3) not in table:
            table[m.group(3)] = (int(m.group(1), 16), int(m.group(2), 16))
    return table


def _events(name, rom_bytes, table, label):
    """(warps, objects) of `<label>` read off the ROM: warps (y,x,dest,group,num), objects 13 bytes."""
    bank, addr = table[label]
    p = bank * 0x4000 + addr - 0x4000 + 2          # skip the 2 filler bytes
    n = rom_bytes[p]
    warps = [tuple(rom_bytes[p + 1 + 5 * i: p + 6 + 5 * i]) for i in range(n)]
    p += 1 + 5 * n
    p += 1 + 8 * rom_bytes[p]                      # coord events
    p += 1 + 5 * rom_bytes[p]                      # bg events
    n = rom_bytes[p]
    objs = [tuple(rom_bytes[p + 1 + 13 * i: p + 14 + 13 * i]) for i in range(n)]
    return warps, objs


def _declared_set(table):
    """File-offset spans [lo, hi) of the primary-copy write set, from the symbol addresses."""
    ram = lambda s: table[s][1]
    delta = WRITE_BASE - ram("wGameData")
    spans = [(ram("wMapGroup"), 4), (ram("wPlayerStruct") + 0x10, 4), (ram("wPlayerObject") + 2, 2),
             (ram("wMap1Object"), 240), (ram("wObjectMasks"), 16), (ram("wObject1Struct"), 12 * STRUCT_LEN),
             (ram("wCurMapObjectEventCount"), 3), (ram("wCurMapSceneScriptPointer"), 2), (ram("wCmdQueue"), 64)]
    return [(a + delta, a + delta + n) for a, n in spans]


def _mirror_of(name, off):
    for lo, hi, dest in MIRRORS[name]:
        if lo <= off <= hi:
            return dest + off - lo
    return None


def _diff_ok(name, orig, edited, table):
    """(ok, stray offsets): `edited` differs from `orig` only inside the declared set, its mirror
    copy and the two checksums. STATUS_FLAGS2 / PLAYER_STATE / the spawn flag are never in the set."""
    spans = _declared_set(table)
    allowed_mirror = set()
    for lo, hi in spans:
        for off in range(lo, hi):
            m = _mirror_of(name, off)
            if m is not None:
                allowed_mirror.add(m)
    cs = {CHECKSUMS[name][0], CHECKSUMS[name][0] + 1, CHECKSUMS[name][1], CHECKSUMS[name][1] + 1}
    stray = []
    for i in range(len(orig)):
        if orig[i] == edited[i]:
            continue
        if any(lo <= i < hi for lo, hi in spans) or i in allowed_mirror or i in cs:
            continue
        stray.append(i)
    return len(orig) == len(edited) and not stray, stray[:6]


# ---------------------------------------------------------------- boot + decode

class Layout:
    """WRAM addresses of one game, all from its symbol file."""

    def __init__(self, table):
        a = lambda s: table[s][1]
        self.map = a("wMapGroup")
        self.structs = a("wObjectStructs")
        self.objs = a("wMapObjects")
        self.masks = a("wObjectMasks")
        self.status2 = a("wStatusFlags2")
        self.scene = a("wCurMapSceneScriptPointer")
        self.reads = [(self.map, 4), (self.structs, NSTRUCT * STRUCT_LEN), (self.objs, 256), (self.masks, 16),
                      (self.scene, 2)]


def _decode(lay, mem):
    def raw(addr, n):
        h = (mem or {}).get(f"{addr:#06x}")
        return bytes.fromhex(h) if isinstance(h, str) and len(h) == 2 * n else None
    return {"map": list(raw(lay.map, 4) or b""), "structs": raw(lay.structs, NSTRUCT * STRUCT_LEN),
            "objs": raw(lay.objs, 256), "masks": raw(lay.masks, 16), "scene": list(raw(lay.scene, 2) or b"")}


def _active(st):
    """Spawned NPC structs: (slot, sprite, map object index, x, y) in map coordinates."""
    out = []
    for i in range(1, NSTRUCT):
        s = st["structs"][i * STRUCT_LEN:(i + 1) * STRUCT_LEN]
        if s[0]:
            out.append((i, s[0], s[1], s[0x10] - 4, s[0x11] - 4))
    return out


def _seed_stale_structs(name, sav, table, dst):
    """A copy of `sav` whose object struct slot 1 holds a stale NPC (sprite $29, map object 1) INSIDE the landing
    screen of the `warp2x 26 3 0 6` placement (MAP and LAST_MAP x,y = 6,17; the player stands at 4,16), with the
    primary checksum redone: the place must zero it, or the boot shows a ghost. The game deletes only structs that
    are off screen, so a seed outside the screen would be wiped by Continue itself and prove nothing."""
    data = bytearray(sav.read_bytes())
    slot1 = WRITE_BASE + table["wObject1Struct"][1] - table["wGameData"][1]
    data[slot1:slot1 + 2] = bytes((0x29, 1))
    data[slot1 + 0x10:slot1 + 0x14] = bytes((6, 17, 6, 17))
    cs_off = CHECKSUMS[name][0]
    total = sum(data[WRITE_BASE:PRIMARY_END[name] + 1]) & 0xFFFF
    data[cs_off:cs_off + 2] = total.to_bytes(2, "little")
    dst.write_bytes(bytes(data))
    return dst


def _stage(binary, rom, sav, ops, work, tag):
    edited = work / f"x4b_{tag}.sav"
    rc, out, err = g.run_surgery(binary, sav, edited, ops, rom=rom)
    return rc, err.strip(), edited


def _play(python, vendor, lay, rom, edited, work, tag, walk):
    """Real Continue boot, then `walk` (BUTTON or BUTTON:F:S). -> (rc, rep, boot state, [walk states])."""
    args = ["--expect", "accept", "--no-party"]
    for addr, n in lay.reads:
        args += ["--read-mem", f"{addr:#06x}:{n}"]
    if walk:
        args += ["--walk", ",".join(w if w.count(":") == 2 else f"{w}:{STEP}" for w in walk)]
    rc, rep, out, err = g.boot(python, rom, edited, work / f"x4b_{tag}", vendor,
                               work / f"x4b_{tag}.json", extra_args=args)
    return (rc, rep, _decode(lay, rep.get("mem")),
            [_decode(lay, m) for m in rep.get("mem_walk") or []])


def _shot(work, tag, name, files):
    """Copy chosen frames to $PDNA_XMAP2_SHOTS as <game>-<tag>-<file>."""
    dst = os.environ.get("PDNA_XMAP2_SHOTS")
    if not dst:
        return
    Path(dst).mkdir(parents=True, exist_ok=True)
    for f in files:
        src = work / f"x4b_{tag}" / f
        if src.exists():
            shutil.copy(src, Path(dst) / f"{name}-{tag}-{f}")


def _keep_state(rom, edited, tag, name, what, walk, ops_text):
    """When $PDNA_XMAP2_STATES is set: replay the boot in-process and keep the end state in the
    retail save-state library (states/retail) with a MAP row. Never runs in the gate."""
    if not os.environ.get("PDNA_XMAP2_STATES"):
        return
    sys.path.insert(0, str(Path(os.environ["PDNA_XMAP2_STATES"]) / "tools"))
    import gb_roundtrip as rt
    import pdna_states as ps
    rep, gb = rt.roundtrip(str(rom), str(edited), str(Path(os.environ.get("TMPDIR", "/tmp")) / f"x4b_state_{tag}"),
                           want_party=False, vendor=str(g.DEFAULT_VENDOR), rtc=rt._parse_rtc("2004-09-06 10:00:00"),
                           walk=[(w.split(":")[0], 12, 40) if w.count(":") != 2 else
                                 (w.split(":")[0], int(w.split(":")[1]), int(w.split(":")[2])) for w in walk] or None,
                           log=lambda *a, **k: None)
    state = bytes(gb._core.save_raw_state())
    sname = f"{name}-x4b-{tag}"
    root = ps.states_root() / "retail"
    ps.atomic_write(root / f"{sname}.state", state)
    gb.screenshot(root / f"{sname}.png")
    ps.write_map_row("retail", {
        "name": sname, "what it shows": what, "kind": "retail", "fits": ps.fingerprint("retail", rom),
        "recipe": f"{Path(edited).name} = corpus {name} save + surgery `{ops_text}`; gb_roundtrip boot: Continue, "
                  f"to the overworld" + (f"; then walk {','.join(walk)}" if walk else ""),
        "mGBA": ps.mgba_version(), "made": __import__("datetime").date.today().isoformat()})


# ---------------------------------------------------------------- the case

def run_x4b_case(name, info, rom, sav, work, binary, python, vendor, tally):
    if info["gen"] != 2:
        tally.skip_case(CASE, "Gen 1 has run_xmap_case (X3)")
        return
    try:
        table = _sym_table(name)
    except FileNotFoundError as exc:
        tally.record(CASE, False, str(exc))
        return
    lay = Layout(table)
    rom_bytes = Path(rom).read_bytes()
    cg_warps, cg_objs = _events(name, rom_bytes, table, "CherrygroveCity_MapEvents")
    pc_warps, _ = _events(name, rom_bytes, table, "CherrygrovePokecenter1F_MapEvents")
    _, r29_objs = _events(name, rom_bytes, table, "Route29_MapEvents")
    orig = sav.read_bytes()
    gp, nm = CHERRYGROVE

    # dims: the op's own bounds against the literal 20x9 (never read back from the locator)
    for bx, by, want in ((CG_DIMS[0], 0, False), (0, CG_DIMS[1], False), (CG_DIMS[0] - 1, CG_DIMS[1] - 1, True)):
        rc, err, _ = _stage(binary, rom, sav, [["warp2x", str(gp), str(nm), str(bx), str(by)]], work, "dims")
        if (rc == 0) != want:
            tally.record(CASE + " dims", False, f"warp2x {bx} {by} rc={rc} want {'ok' if want else 'refusal'} vs the "
                         f"literal {CG_DIMS[0]}x{CG_DIMS[1]} Cherrygrove | {err!r}")
            return

    def place(tag, ops, walk):
        rc, err, edited = _stage(binary, rom, sav, ops, work, tag)
        if rc != 0:
            return None, err, edited
        return _play(python, vendor, lay, rom, edited, work, tag, walk), "", edited

    # 0. control: the untouched corpus save boots on New Bark
    rc0, rep0, st0, _ = _play(python, vendor, lay, rom, sav, work, "ctl", [])

    # 1. two seams away
    res, err, ed1 = place("seams", [["warp2x", "26", "3", "10", "4"]], [])
    if res is None:
        tally.record(CASE + " two seams", False, f"surgery refused: {err}")
        return
    rc, rep, st, _ = res
    _shot(work, "seams", name, ["05-overworld.png"])
    _keep_state(rom, ed1, "cherrygrove", name, "Gold/Crystal after a Continue on a save placed in Cherrygrove City "
                f"block (10,4) by warp2x (two seams from New Bark): the game's own first frame", [],
                "warp2x 26 3 10 4")
    ok = rc == 0 and rc0 == 0 and st0["map"][:2] == list(NEW_BARK) and st["map"] == [26, 3, 8, 20]
    tally.record(CASE + " two seams", ok,
                 f"control boots map {st0['map'][:2]} (want {list(NEW_BARK)}); placed boot group/number/Y/X={st['map']} "
                 f"(want [26, 3, 8, 20]) rc={rc}")
    # the singular scene pointer: the game's own GetCurrentMapSceneID would write the landing map's scene variable,
    # wCherrygroveCitySceneID in the symbol file (Gold d6cf / Crystal d98a); the control still holds New Bark's
    want_scene = list(table["wCherrygroveCitySceneID"][1].to_bytes(2, "little"))
    ctl_scene = list(table["wNewBarkTownSceneID"][1].to_bytes(2, "little"))
    tally.record(CASE + " scene", rc == 0 and st["scene"] == want_scene and st0["scene"] == ctl_scene,
                 f"wCurMapSceneScriptPointer at the placed boot {st['scene']} (want wCherrygroveCitySceneID {want_scene}); "
                 f"control on New Bark {st0['scene']} (want {ctl_scene})")

    # 2. one step in each direction from tile (14,6): down, up, left, right. (Block (11,3) = tile (22,6) was the
    # first choice, but the youngster now exists at the first frame and wandered under it on Crystal.)
    res, err, _ = place("steps", [["warp2x", "26", "3", "7", "3"]], ["DOWN", "UP", "LEFT", "RIGHT"])
    if res is None:
        tally.record(CASE + " steps", False, f"surgery refused: {err}")
    else:
        rc, rep, st, ws = res
        want = [[26, 3, 7, 14], [26, 3, 6, 14], [26, 3, 6, 13], [26, 3, 6, 14]]
        got = [w["map"] for w in ws]
        player_ok = all(w["structs"][0x10] == w["map"][3] + 4 and w["structs"][0x11] == w["map"][2] + 4 for w in ws)
        tally.record(CASE + " steps", rc == 0 and st["map"] == [26, 3, 6, 14] and got == want and player_ok,
                     f"boot {st['map']} (want [26,3,6,14]); down/up/left/right -> {got} (want {want}); "
                     f"player struct MAP_X/MAP_Y follow={player_ok}")

    # 3. walk off the east edge into Route 29
    res, err, _ = place("edge", [["warp2x", "26", "3", "19", "3"]], ["RIGHT", "RIGHT", "RIGHT"])
    if res is None:
        tally.record(CASE + " edge", False, f"surgery refused: {err}")
    else:
        rc, rep, st, ws = res
        got = [w["map"] for w in ws]
        want = [[26, 3, 6, 39], [24, 3, 6, 0], [24, 3, 6, 1]]
        _shot(work, "edge", name, ["07-walk-02.png"])
        tally.record(CASE + " edge", rc == 0 and st["map"] == [26, 3, 6, 38] and got == want,
                     f"boot {st['map']} (want [26,3,6,38]); three steps east -> {got} (want {want}: the seam into "
                     f"Route 29 {list(ROUTE29)} at x 0, same y)")

    # 4. one door and back out: the Pokecenter door
    door = next((w for w in cg_warps if w[3:] == CG_POKECENTER), None)
    arrival = pc_warps[door[2] - 1] if door and 0 < door[2] <= len(pc_warps) else None
    if door is None or arrival is None:
        tally.record(CASE + " door", False, f"oracle: no Cherrygrove warp to {CG_POKECENTER}: {cg_warps}")
    else:
        dy, dx = door[0], door[1]                    # the door tile (29, 3)
        res, err, ed4 = place("door", [["warp2x", "26", "3", str(dx // 2), str(dy // 2 + 1)]],
                              ["RIGHT", "UP", f"DOWN:{SLOW}", f"DOWN:{SLOW}"])
        if res is None:
            tally.record(CASE + " door", False, f"surgery refused: {err}")
        else:
            rc, rep, st, ws = res
            _shot(work, "door", name, ["07-walk-02.png", "07-walk-03.png", "07-walk-04.png"])
            _keep_state(rom, ed4, "pokecenter", name, "Gold/Crystal standing inside Cherrygrove Pokecenter 1F after a "
                        "Continue on a warp2x save at the door, then RIGHT, UP through the door", ["RIGHT", "UP"],
                        f"warp2x 26 3 {dx // 2} {dy // 2 + 1}")
            inside = ws[1]["map"] if len(ws) > 1 else []
            # Crystal spends its first DOWN turning round; the first walk state back on Cherrygrove is the exit
            outside = next((w["map"] for w in ws[2:] if w["map"][:2] == [26, 3]), [])
            ok = (rc == 0 and st["map"] == [26, 3, dy + 1, dx - 1] and ws[0]["map"] == [26, 3, dy + 1, dx]
                  and inside == [26, 5, arrival[0], arrival[1]]
                  and outside[:2] == [26, 3] and outside[3:] == [dx] and outside[2] in (dy, dy + 1))
            tally.record(CASE + " door", ok,
                         f"boot {st['map']} (want [26,3,{dy + 1},{dx - 1}]); east {ws[0]['map']}; door up -> {inside} "
                         f"(want [26,5,{arrival[0]},{arrival[1]}], the ROM's own arrival warp); back out -> {outside} "
                         f"(want [26,3,{dy}|{dy + 1},{dx}])")

    # 5. one NPC at its object-event position, spawned by the game itself
    idx = len(cg_objs)                               # the last object: stands outside the first screen
    sprite, oy, ox = cg_objs[idx - 1][0], cg_objs[idx - 1][1] - 4, cg_objs[idx - 1][2] - 4
    stale = _seed_stale_structs(name, sav, table, work / "x4b_stale.sav")
    rc, err, ed5 = _stage(binary, rom, stale, [["warp2x", "26", "3", "0", "6"]], work, "npc")
    res = None if rc != 0 else _play(python, vendor, lay, rom, ed5, work, "npc", ["RIGHT"] * 4)
    if res is None:
        tally.record(CASE + " npc", False, f"surgery refused: {err}")
    else:
        rc, rep, st, ws = res
        _shot(work, "npc", name, ["07-walk-04.png"])
        table_ok = all(list(st["objs"][(i + 1) * 16 + 1:(i + 1) * 16 + 5]) == [o[0], o[1], o[2], o[3]]
                       for i, o in enumerate(cg_objs)) and not any(st["objs"][(len(cg_objs) + 1) * 16 + 1:(len(cg_objs) + 1) * 16 + 2])
        boot_empty = not _active(st)
        spawned = [a for w in ws for a in _active(w) if a[2] == idx]
        found = spawned[-1] if spawned else None
        ok = rc == 0 and table_ok and boot_empty and found == (found[0] if found else 0, sprite, idx, ox, oy)
        tally.record(CASE + " npc", ok,
                     f"wMapObjects rows == the ROM's {len(cg_objs)} objects: {table_ok}; structs 1-12 empty at boot: "
                     f"{boot_empty}; after walking it into range the game spawned (slot,sprite,idx,x,y)={found} "
                     f"(want sprite {sprite} idx {idx} at x {ox} y {oy} from the ROM table)")

    # 5b. P472-FX3B: people already inside the first screen exist at the first frame and stay (the writer
    # creates their object structs; Continue does not). Placement 26 3 10 4 = tile (20, 8); the oracle window is
    # written the other way round from the writer's: signed ints, (X+1-wXCoord) in [0,12), (Y+1-wYCoord) in [0,11).
    ppl = [(i + 1, o) for i, o in enumerate(cg_objs) if o[0] and 0 <= o[2] + 1 - 20 < 12 and 0 <= o[1] + 1 - 8 < 11]
    res, err, ed5b = place("people", [["warp2x", "26", "3", "10", "4"]], ["LEFT", "LEFT", "LEFT", "RIGHT", "RIGHT", "RIGHT"])
    if res is None or not ppl:
        tally.record(CASE + " people", False, f"surgery refused: {err}; in-window people from the ROM: {ppl}")
    else:
        rc, rep, st, ws = res
        _shot(work, "people", name, ["05-overworld.png", "07-walk-03.png", "07-walk-06.png"])
        want = {idx: o[0] for idx, o in ppl}
        boot_seen = {a[2]: a[1] for a in _active(st)}
        stays = all({a[2]: a[1] for a in _active(w)}.get(idx) == spr for w in ws for idx, spr in want.items())
        tally.record(CASE + " people", rc == 0 and boot_seen == want and stays and len(ws) == 6,
                     f"in-window people from the ROM table (idx: sprite) {want}; structs active at the first frame "
                     f"{boot_seen}; each still present after all six walk steps: {stays}")

    # 6. SRAM write set, on the Cherrygrove save
    edited = ed1.read_bytes()
    sram_ok, stray = _diff_ok(name, orig, edited, table)
    st2 = edited[WRITE_BASE + lay.status2 - table["wGameData"][1]] == orig[WRITE_BASE + lay.status2 - table["wGameData"][1]]
    tally.record(CASE + " sram diff", sram_ok and st2,
                 f"only the declared write set + mirror + checksums differ: {sram_ok}, stray={[hex(i) for i in stray]}; "
                 f"STATUS_FLAGS2 untouched={st2}")

    # 7. the item mask follows the flag (owed from M1-B)
    ball_i = next((i + 1 for i, o in enumerate(r29_objs) if o[11] | (o[12] << 8) == BALL_FLAG), None)
    if ball_i is None:
        tally.record(CASE + " ball", False, f"oracle: no Route 29 object carries flag {BALL_FLAG}")
        return
    bsprite, by_, bx_ = r29_objs[ball_i - 1][0], r29_objs[ball_i - 1][1] - 4, r29_objs[ball_i - 1][2] - 4
    flag_off = g.SAV_FLAGS_FILE_BASE[name] + BALL_FLAG // 8
    for flag, label, shots in ((1, "ball absent", "07-walk-05.png"), (0, "ball present", "07-walk-05.png")):
        tag = f"ball{flag}"
        res, err, edb = place(tag, [["flagset", str(BALL_FLAG), str(flag)], ["warp2x", "24", "3", "20", "1"]],
                              ["RIGHT"] * 5)
        if res is None:
            tally.record(CASE + " " + label, False, f"surgery refused: {err}")
            continue
        rc, rep, st, ws = res
        _shot(work, tag, name, [shots])
        _keep_state(rom, edb, tag, name, f"Gold/Crystal on Route 29 after a Continue on a warp2x save with "
                    f"EVENT_ROUTE_29_POTION={flag}, walked 5 steps east: the Potion ball is "
                    f"{'absent' if flag else 'present'}", ["RIGHT"] * 5,
                    f"flagset {BALL_FLAG} {flag}; warp2x 24 3 20 1")
        saved_bit = (edb.read_bytes()[flag_off] >> FLAGS_BYTE_BIT) & 1
        mask = st["masks"][ball_i]
        seen = [a for w in ws for a in _active(w) if a[2] == ball_i]
        want_mask = 0xFF if flag else 0
        want_seen = (not seen) if flag else (bool(seen) and seen[-1][1:] == (bsprite, ball_i, bx_, by_))
        tally.record(CASE + " " + label, rc == 0 and saved_bit == flag and mask == want_mask and want_seen
                     and st["map"] == [24, 3, 2, 40],
                     f"flag {BALL_FLAG}={saved_bit}, boot {st['map']} (want [24,3,2,40]), mask byte {ball_i}="
                     f"{mask:#04x} (want {want_mask:#04x}); after walking east the ball (sprite {bsprite} idx {ball_i}"
                     f" at x {bx_} y {by_} in the ROM) struct: {seen[-1] if seen else None} (want "
                     f"{'none' if flag else 'present'})")


# ---------------------------------------------------------------- mutants (manual, not in the gate)

MUTANTS = {
    "skip group/number": ("source/gb2_warp.c", "for (int i = 0; i < GB2W_NFIELDS && st == GBS_OK; i++) st = gbs_write_field(s, o->pos[i], &v->pos[i], 1);",
                          "for (int i = 2; i < GB2W_NFIELDS && st == GBS_OK; i++) st = gbs_write_field(s, o->pos[i], &v->pos[i], 1);"),
    "skip object rebuild": ("source/gb2_warp.c", "if (st == GBS_OK) st = gbs_write_field(s, o->objs, v->objs, GB2X_OBJS_LEN);",
                            ""),
    "leave structs 1-12": ("source/gb2_warp.c", ": put_zeros(s, o->structs, GB2X_STRUCTS_LEN);", ": GBS_OK;"),
    "clear STATUS_FLAGS2": ("source/gb2_warp.c", "  return st;\n}\n\nstatic GbsStatus take_snap",
                            "  { uint8_t z = 0; if (st == GBS_OK) st = gbs_write_field(s, gbf_off(game_of(s), GBF_G2_STATUS_FLAGS2), &z, 1); }\n"
                            "  return st;\n}\n\nstatic GbsStatus take_snap"),
    "skip people structs": ("source/gb2_warp.c", "  if (st == GBS_OK) st = put_people(s, &o, b, masks);\n", ""),
    "zero the scene pointer": ("source/gb2_warp.c", "masks, b->ptr, NULL, b->scene, NULL, b->nobj", "masks, b->ptr, NULL, NULL, NULL, b->nobj"),
    "ignore the flag": ("source/gb2_warp.c", "return event_flag_set(s, game_of(s), flag) ? 0xFFu : 0u;", "return 0u;"),
}


class _Quiet(g.Tally):
    """A Tally that keeps the names of the failed lines instead of printing every line."""

    def __init__(self, sav_name):
        super().__init__(sav_name)
        self.reds = []

    def record(self, case, ok, detail=""):
        if ok:
            self.ok += 1
        else:
            self.fail += 1
            self.reds.append(case.replace(CASE + " ", ""))
        return ok


def _mutant_main():
    scratch = Path(os.environ.get("X4B_MUT_DIR", PROJECT / "tmp" / "p472-x4b-work" / "mut"))
    if scratch.exists():
        shutil.rmtree(scratch)
    scratch.mkdir(parents=True)
    results = {}
    for label, (rel, old, new) in MUTANTS.items():
        d = scratch / re.sub(r"\W+", "_", label)
        for sub in ("source", "tests"):
            shutil.copytree(PROJECT / sub, d / sub)
        src = (d / rel).read_text()
        if old not in src:
            results[label] = "PATCH FAILED (anchor not found)"
            continue
        patched = src.replace(old, new, 1)
        if "game_of_s(" in patched:
            patched = patched.replace("game_of(s)", "game_of(s)")
        (d / rel).write_text(patched)
        binary = d / "hgbsurg"
        cmd = ["cc", "-std=c11", "-w", "-I", "source", "-I", "tests"] + g.SURGERY_SRCS + ["-o", str(binary)]
        proc = subprocess.run(cmd, cwd=d, capture_output=True, text=True)
        if proc.returncode != 0:
            results[label] = "BUILD FAILED: " + proc.stderr[-300:]
            continue
        info = g.GAMES["gold"]
        tally = _Quiet("gold")
        work = d / "scratch"
        work.mkdir()
        run_x4b_case("gold", info, g.DEFAULT_CORPUS / info["rom"], g.DEFAULT_CORPUS / info["sav"], work, binary,
                     sys.executable, g.DEFAULT_VENDOR, tally)
        results[label] = ("RED: " + "; ".join(tally.reds)) if tally.reds else "SURVIVED"
    for label, res in results.items():
        print(f"mutant {label!r}: {res}")


if __name__ == "__main__":
    if "--mutants" in sys.argv:
        _mutant_main()
    else:
        print(__doc__)

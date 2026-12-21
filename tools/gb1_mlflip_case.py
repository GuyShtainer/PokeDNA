#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""P472-M2-B: retail-gate case for the Gen-1 map lists' flag flip (Red and Yellow).

The lists screen flips a row's flag with gbfl_set_in (source/gb_flags_rw.h) in the row's own region and one gbs_finish;
the surgery tool's `flagin REGION INDEX 0|1` op runs the SAME gbfl_set_in + gbs_finish. So this case proves, on the
real Red and Yellow saves, what the screen's write does to the cartridge. The flag is the Viridian Forest Potion ball
(map 0x33, object at step (12,29)): toggle id 0x65 = 101 on BOTH games (constants/toggle_constants.asm
TOGGLE_VIRIDIAN_FOREST_ITEM_2; the object sits at (12,29) in each game's objects/ViridianForest.asm). Red's object
index is 5, Yellow's 7 (its map has two more trainers before the balls), so its sprite slot is index + 1.

  CLEAR pass: flagin tog 101 0, place beside the ball with warp1x (block 6,14 = step 12,28), Continue boot.
  SET pass:   flagin tog 101 1, same place, same boot.
Per pass the case checks:
  1. the SRAM diff of the flagin alone: exactly the toggle byte (file 0x2852 + 12, bit 5) and the checksum byte;
  2. after the Continue boot, wToggleableObjectFlags (0xD5A6 Red, 0xD5A5 Yellow) holds the bit as written;
  3. the ball's sprite slot (wSpriteStateData1 0xC100 + 16 * slot): image index 0xFF when the ball is hidden, anything else
     when it is shown (the picture id must be non-zero in both: the slot is the ball's) -- and the two frames differ (the boot's own shot is kept for the sheet).
Mutant: if the op wrote the event region instead of the toggle region, the SRAM diff names the wrong byte and the pass fails.
Entry point: run_mlflip1_case(name, info, rom, sav, work, binary, python, vendor, tally).
"""
from __future__ import annotations

import hashlib
from pathlib import Path

import gb_retail_gate as g

CASE = "mlflip1 (P472-M2-B, Viridian Forest Potion toggle)"
FOREST_MAP = 0x33
BALL_TOGGLE = 101                      # 0x65: TOGGLE_VIRIDIAN_FOREST_ITEM_2 in both games
BALL_BLOCK = (6, 14)                   # the ball stands at step (12,29): the player lands at step (12,28), above it
TOGGLE_FILE_BASE = 0x2852              # GBF_TOGGLE_OBJ_FLAGS, 32 bytes (gb_fields.c)
TOGGLE_WRAM = {"red": 0xD5A6, "yellow": 0xD5A5}   # wToggleableObjectFlags (pokered / pokeyellow symbols)
CHECKSUM_OFF = 0x3523
SPRITE_BASE = 0xC100                   # wSpriteStateData1, 16 bytes a slot; byte 0 = picture id, byte 2 = image index (0xFF = hidden)
BALL_SLOT = {"red": 6, "yellow": 8}    # object index + 1 (the player is slot 0)


def _pass(name: str, label: str, value: int, sav: Path, rom: Path, work: Path, binary: Path, python: str,
          vendor: Path) -> tuple[bool, str, bytes | None]:
    """One pass: write the toggle bit to `value`, check the SRAM diff, place beside the ball, boot, read memory.
    Returns (ok, detail, the boot's frame bytes or None)."""
    raw = sav.read_bytes()
    flag_only = work / f"mlflip1_{label}_flag.sav"
    rc, _, err = g.run_surgery(binary, sav, flag_only, [["flagin", "tog", str(BALL_TOGGLE), str(value)]])
    if rc != 0:
        return False, f"{label}: flagin refused: {err.strip()}", None
    new = flag_only.read_bytes()
    byte_off = TOGGLE_FILE_BASE + BALL_TOGGLE // 8
    bit = 1 << (BALL_TOGGLE % 8)
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    want_diff = [] if ((raw[byte_off] & bit) != 0) == bool(value) else sorted([byte_off, CHECKSUM_OFF])
    if len(raw) != len(new) or diff != want_diff:
        return False, f"{label}: SRAM diff {[hex(i) for i in diff]} want {[hex(i) for i in want_diff]}", None
    placed = work / f"mlflip1_{label}.sav"
    rc, _, err = g.run_surgery(binary, sav, placed,
                               [["flagin", "tog", str(BALL_TOGGLE), str(value)],
                                ["warp1x", str(FOREST_MAP), str(BALL_BLOCK[0]), str(BALL_BLOCK[1])]], rom=rom)
    if rc != 0:
        return False, f"{label}: place refused: {err.strip()}", None
    slot_addr = SPRITE_BASE + 16 * BALL_SLOT[name]
    rc, rep, _, e = g.boot(python, rom, placed, work / f"mlflip1_{label}", vendor, work / f"mlflip1_{label}.json",
                           extra_args=["--expect", "accept", "--no-party",
                                       "--read-mem", f"{TOGGLE_WRAM[name] + BALL_TOGGLE // 8:#06x}:1",
                                       "--read-mem", f"{slot_addr:#06x}:3"])
    mem = rep.get("mem") or {}
    tog = mem.get(f"{TOGGLE_WRAM[name] + BALL_TOGGLE // 8:#06x}")
    pic = mem.get(f"{slot_addr:#06x}")
    tog_bit = None if not isinstance(tog, str) else (int(tog, 16) >> (BALL_TOGGLE % 8)) & 1
    sp = bytes.fromhex(pic) if isinstance(pic, str) and len(pic) == 6 else None
    shots = sorted((work / f"mlflip1_{label}").glob("*.png"))
    frame = shots[-1].read_bytes() if shots else None
    present = sp is not None and sp[2] != 0xFF
    ok = rc == 0 and tog_bit == value and sp is not None and sp[0] != 0 and present == (value == 0)
    return ok, (f"{label}: bit={tog_bit} (want {value}) ball sprite pic/state/image={pic!r} "
                f"({'present' if present else 'absent'}, want {'absent' if value else 'present'})"
                + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e))), frame


def run_mlflip1_case(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """Gen-1 CLEAR and SET passes of the lists' toggle-region flip; Gen 2 skips (its own case runs)."""
    if info["gen"] != 1:
        tally.skip_case(CASE, "Gen 2 has its own mlflip case")
        return
    res = [_pass(name, label, value, sav, rom, work, binary, python, vendor)
           for label, value in (("clear", 0), ("set", 1))]
    frames = [r[2] for r in res]
    differ = all(frames) and hashlib.sha256(frames[0]).digest() != hashlib.sha256(frames[1]).digest()
    ok = all(r[0] for r in res) and differ
    tally.record(CASE, ok, " | ".join(r[1] for r in res) + f" | frames differ={differ}")
    run_mlflip1_ssanne(name, info, rom, sav, work, binary, python, vendor, tally)
    run_mlflip1_brock(name, info, rom, sav, work, binary, python, vendor, tally)
    run_mlflip1_blaine_rel(name, info, rom, sav, work, binary, python, vendor, tally)
    run_mlflip1_silph_rel(name, info, rom, sav, work, binary, python, vendor, tally)
    run_mlflip1_route22(name, info, rom, sav, work, binary, python, vendor, tally)


CASE_B = "mlflip1 (B533, EVENT_BEAT_BROCK)"
BROCK_INDEX = 119                      # EVENT_BEAT_BROCK: the Gen-1 script-trainer Trainers row's flag (B533 story class)
G1_CKSUM_OFF = 0x3523
G1_CKSUM_FROM = 0x2598                 # the Gen-1 main checksum covers 0x2598..0x3522 (255 - the byte sum)


def _g1_checksum(raw: bytes) -> int:
    return (255 - sum(raw[G1_CKSUM_FROM:G1_CKSUM_OFF])) & 0xFF


def run_mlflip1_brock(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """B533: flip the Red Brock row's flag (event bit 119) both ways: only that one bit changes in the
    event region, the checksum stays valid, and a Continue boot reads the new bit from wEventFlags."""
    if info["gen"] != 1 or name != "red":
        tally.skip_case(CASE_B, "Red only (the plan's pinned game)")
        return
    base = g.SAV_FLAGS_FILE_BASE[name]
    byte_off = base + BROCK_INDEX // 8
    bit = BROCK_INDEX % 8
    raw = sav.read_bytes()
    for label, src_bytes, want in (("corpus", None, None), ("set", None, 1), ("clear", None, 0)):
        src = sav
        if label != "corpus":
            pre = work / f"mlflip1b_{label}_pre.sav"
            rc, _o, err = g.run_surgery(binary, sav, pre, [["flagset", str(BROCK_INDEX), "0" if want else "1"]])
            if rc != 0:
                tally.record(f"{CASE_B} {label}", False, f"could not pre-set the opposite bit: {err.strip()}")
                continue
            src = pre
        cur_raw = src.read_bytes()
        cur = (cur_raw[byte_off] >> bit) & 1
        w = (0 if cur else 1) if want is None else want
        if cur == w:
            tally.record(f"{CASE_B} {label}", False, f"vacuous pass: the bit is already {w}")
            continue
        edited = work / f"mlflip1b_{label}.sav"
        rc, _o, err = g.run_surgery(binary, src, edited, [["flagset", str(BROCK_INDEX), str(w)]])
        if rc != 0:
            tally.record(f"{CASE_B} {label}", False, f"surgery refused: {err.strip()}")
            continue
        new = edited.read_bytes()
        diff = [i for i in range(len(cur_raw)) if cur_raw[i] != new[i]]
        region = range(base, base + 320)
        in_region = [i for i in diff if i in region]
        ck_ok = new[G1_CKSUM_OFF] == _g1_checksum(new)
        one_bit = in_region == [byte_off] and (cur_raw[byte_off] ^ new[byte_off]) == (1 << bit)
        outside = [i for i in diff if i not in region]
        addr = g.EVENT_FLAGS_WRAM[name] + BROCK_INDEX // 8
        rc, rep, _o, e = g.boot(python, rom, edited, work / f"mlflip1b_{label}", vendor, work / f"mlflip1b_{label}.json",
                                extra_args=["--expect", "accept", "--read-mem", f"{addr:#06x}:1"])
        h = (rep.get("mem") or {}).get(f"{addr:#06x}")
        got = None if not isinstance(h, str) else (int(h, 16) >> bit) & 1
        ok = len(new) == len(cur_raw) and one_bit and ck_ok and outside in ([], [G1_CKSUM_OFF]) and rc == 0 and got == w
        tally.record(f"{CASE_B} {label}", ok,
                     f"bit {BROCK_INDEX} (file {byte_off:#x}.{bit}) -> {w}: changed={[hex(i) for i in diff]} only-that-bit={one_bit} "
                     f"checksum valid={ck_ok} | boot wEventFlags bit={got} (want {w})"
                     + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))


CASE_S = "mlflip1_ssanne (B548-C1, FS_STATE byte)"
SSANNE_IDX = 117                       # wSSAnne2FCurScript = wGameProgressFlags + 117 (the lists' FS_STATE row, value 4)
SSANNE_VAL = 4
G1_STATE_FILE = 0x289C                 # GBF_G1_MAP_SCRIPTS, 200 bytes (gb_fields.c)
SSANNE_WRAM = {"yellow": 0xD664}       # pokeyellow.sym: wGameProgressFlags $D5EF + 117


def run_mlflip1_ssanne(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """B548-C1: flip the SS Anne rival's state byte to 4 (beaten): the SRAM diff is that one byte plus the checksum,
    and a Continue boot reads wSSAnne2FCurScript == 4."""
    if info["gen"] != 1 or name != "yellow":
        tally.skip_case(CASE_S, "Yellow only (the plan's pinned game)")
        return
    off = G1_STATE_FILE + SSANNE_IDX
    raw = sav.read_bytes()
    pre = work / "mlflip1s_pre.sav"
    if raw[off] != 0:                  # start from byte 0 so the flip is not vacuous
        rc, _o, err = g.run_surgery(binary, sav, pre, [["mapscript", str(SSANNE_IDX), "0"]])
        if rc != 0:
            tally.record(CASE_S, False, f"could not zero the byte: {err.strip()}")
            return
        raw = pre.read_bytes()
        src = pre
    else:
        src = sav
    edited = work / "mlflip1s.sav"
    rc, _o, err = g.run_surgery(binary, src, edited, [["mapscript", str(SSANNE_IDX), str(SSANNE_VAL)]])
    if rc != 0:
        tally.record(CASE_S, False, f"surgery refused: {err.strip()}")
        return
    new = edited.read_bytes()
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    ck_ok = new[G1_CKSUM_OFF] == _g1_checksum(new)
    addr = SSANNE_WRAM[name]
    rc, rep, _o, e = g.boot(python, rom, edited, work / "mlflip1s", vendor, work / "mlflip1s.json",
                            extra_args=["--expect", "accept", "--read-mem", f"{addr:#06x}:1"])
    h = (rep.get("mem") or {}).get(f"{addr:#06x}")
    got = None if not isinstance(h, str) else int(h, 16)
    ok = (len(new) == len(raw) and sorted(diff) == sorted({off, G1_CKSUM_OFF}) and new[off] == SSANNE_VAL
          and raw[off] == 0 and ck_ok and rc == 0 and got == SSANNE_VAL)
    tally.record(CASE_S, ok, f"state byte {SSANNE_IDX} (file {off:#x}) 0 -> {SSANNE_VAL}: changed={[hex(i) for i in diff]} "
                 f"checksum valid={ck_ok} | boot wSSAnne2FCurScript={got} (want {SSANNE_VAL})"
                 + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))


CASE_R = "mlflip1_blaine_rel (B548-C, related flags)"
BLAINE_MAP, BLAINE_OBJ = 166, 0        # Cinnabar Gym; Blaine = object 0, own event 665 (write-shape proof only)
BLAINE_BADGE_WRAM = 0xD356             # wObtainedBadges (Red.sav's 0x2602)


def run_mlflip1_blaine_rel(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """B548-C: un-beat Blaine with his related flags (the lists' flip write): the SRAM diff is exactly events 664-672 cleared,
    badge bit 6, gym bit 6 and the checksum; a Continue boot reads wObtainedBadges bit 6 = 0."""
    if info["gen"] != 1 or name != "red":
        tally.skip_case(CASE_R, "Red only (the plan's pinned game)")
        return
    base = g.SAV_FLAGS_FILE_BASE[name]
    raw = sav.read_bytes()
    edited = work / "mlflip1r.sav"
    rc, _o, err = g.run_surgery(binary, sav, edited, [["relflip", str(BLAINE_MAP), str(BLAINE_OBJ), "0"]], rom=rom)
    if rc != 0:
        tally.record(CASE_R, False, f"surgery refused: {err.strip()}")
        return
    new = edited.read_bytes()
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    ev0, ev1 = base + 664 // 8, base + 672 // 8
    vac = raw[ev0] == 0 and raw[ev1] & 1 == 0
    ok_ev = raw[ev0] == 0xFF and raw[ev1] & 1 == 1 and new[ev0] == 0 and new[ev1] & 1 == 0
    ok_badge = (raw[0x2602] ^ new[0x2602]) == 0x40 and not new[0x2602] & 0x40
    ok_gym = (raw[0x29D6] ^ new[0x29D6]) == 0x40 and not new[0x29D6] & 0x40
    exact = sorted(diff) == sorted([ev0, ev1, 0x2602, 0x29D6, G1_CKSUM_OFF])
    ck_ok = new[G1_CKSUM_OFF] == _g1_checksum(new)
    rc, rep, _o, e = g.boot(python, rom, edited, work / "mlflip1r", vendor, work / "mlflip1r.json",
                            extra_args=["--expect", "accept", "--read-mem", f"{BLAINE_BADGE_WRAM:#06x}:1"])
    h = (rep.get("mem") or {}).get(f"{BLAINE_BADGE_WRAM:#06x}")
    got = None if not isinstance(h, str) else (int(h, 16) >> 6) & 1
    ok = (len(new) == len(raw) and not vac and ok_ev and ok_badge and ok_gym and exact and ck_ok and rc == 0 and got == 0)
    tally.record(CASE_R, ok, f"changed={[hex(i) for i in diff]} events664-672 cleared={ok_ev} badge6={ok_badge} gym6={ok_gym} "
                 f"only-those={exact} checksum valid={ck_ok} | boot wObtainedBadges bit6={got} (want 0)"
                 + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))


CASE_G = "mlflip1_silph_rel (B548-D, map-script related toggles)"
SILPH_MAP, SILPH_OBJ, SILPH_EVENT = 235, 2, 1935   # Silph Co. 11F, Giovanni = object 2, own event 1935 (0x2AE4 bit 7)
SILPH_HIDE = ("SAFFRON_CITY_{1-7} SAFFRON_CITY_E SAFFRON_CITY_F SILPH_CO_2F_{2-5} SILPH_CO_3F_{1-2} SILPH_CO_4F_{1-3} "
              "SILPH_CO_5F_{1-4} SILPH_CO_6F_{1-3} SILPH_CO_7F_{1-4} SILPH_CO_8F_{1-3} SILPH_CO_9F_{1-3} SILPH_CO_10F_{1-2} "
              "SILPH_CO_11F_1 SILPH_CO_11F_JAMES SILPH_CO_11F_2 SILPH_CO_11F_JESSIE")   # Yellow's list: 41 names
SILPH_SHOW = "SAFFRON_CITY_{8-9} SAFFRON_CITY_A SAFFRON_CITY_B SAFFRON_CITY_C SAFFRON_CITY_D"


def _tog_names(text: str) -> list[str]:
    import re
    return [m.group(1) for m in re.finditer(r"^\s*const TOGGLE_(\w+)", text, re.M)]


def _expand(spec: str) -> list[str]:
    import re
    out: list[str] = []
    for tok in spec.split():
        m = re.fullmatch(r"(\w+)_\{(\w)-(\w)\}", tok)
        if m:
            a, b = m.group(2), m.group(3)
            for c in range(ord(a), ord(b) + 1):
                out.append(f"{m.group(1)}_{chr(c)}")
        else:
            out.append(tok)
    return out


def run_mlflip1_silph_rel(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """B548-D: un-beat Giovanni on Silph 11F (Yellow: the far-call path, the longest list): the own event 1935 clears, the 41
    hides clear and the 6 shows set (toggle region), nothing else but the checksum; a Continue boot reads SAFFRON_CITY_1 = 0,
    SAFFRON_CITY_8 = 1 and event 1935 = 0. The Game Corner rocket (a T row) flips one toggle: the write shape mlflip1_case proves."""
    if info["gen"] != 1 or name != "yellow":
        tally.skip_case(CASE_G, "Yellow only (the far-call path, the longer list)")
        return
    root = Path(__file__).resolve().parent.parent
    names = _tog_names((root / "assets/upstream/pokeyellow/constants/toggle_constants.asm").read_text())
    hide = [names.index(n) for n in _expand(SILPH_HIDE)]
    show = [names.index(n) for n in _expand(SILPH_SHOW)]
    raw = sav.read_bytes()
    exp = bytearray(raw)
    ev_off, ev_bit = g.SAV_FLAGS_FILE_BASE[name] + SILPH_EVENT // 8, SILPH_EVENT % 8
    exp[ev_off] &= ~(1 << ev_bit) & 0xFF
    for t in hide:
        exp[TOGGLE_FILE_BASE + t // 8] &= ~(1 << (t % 8)) & 0xFF
    for t in show:
        exp[TOGGLE_FILE_BASE + t // 8] |= 1 << (t % 8)
    exp[G1_CKSUM_OFF] = _g1_checksum(bytes(exp))
    pre_ok = (raw[ev_off] >> ev_bit) & 1 == 1 and all(raw[TOGGLE_FILE_BASE + t // 8] >> (t % 8) & 1 for t in hide) \
        and not any(raw[TOGGLE_FILE_BASE + t // 8] >> (t % 8) & 1 for t in show)
    edited = work / "mlflip1g.sav"
    rc, _o, err = g.run_surgery(binary, sav, edited, [["relflip", str(SILPH_MAP), str(SILPH_OBJ), "0"]], rom=rom)
    if rc != 0:
        tally.record(CASE_G, False, f"surgery refused: {err.strip()}")
        return
    new = edited.read_bytes()
    diff = [i for i in range(len(raw)) if raw[i] != new[i]]
    exact = bytes(exp) == new
    a_h, a_s = TOGGLE_WRAM[name] + hide[0] // 8, TOGGLE_WRAM[name] + show[0] // 8
    a_e = g.EVENT_FLAGS_WRAM[name] + SILPH_EVENT // 8
    rc, rep, _o, e = g.boot(python, rom, edited, work / "mlflip1g", vendor, work / "mlflip1g.json",
                            extra_args=["--expect", "accept", "--read-mem", f"{a_h:#06x}:1", "--read-mem", f"{a_s:#06x}:1",
                                        "--read-mem", f"{a_e:#06x}:1"])
    mem = rep.get("mem") or {}

    def bit(addr, b):
        h = mem.get(f"{addr:#06x}")
        return None if not isinstance(h, str) else (int(h, 16) >> b) & 1
    got_h, got_s, got_e = bit(a_h, hide[0] % 8), bit(a_s, show[0] % 8), bit(a_e, ev_bit)
    ok = (pre_ok and len(hide) == 41 and len(show) == 6 and exact and rc == 0 and got_h == 0 and got_s == 1 and got_e == 0)
    tally.record(CASE_G, ok, f"changed={len(diff)} bytes {[hex(i) for i in diff]} | event {SILPH_EVENT} cleared, {len(hide)} hide bits cleared, "
                 f"{len(show)} show bits set, exact-image-match={exact}, pre-win save={pre_ok} | boot SAFFRON_CITY_1={got_h} (want 0) "
                 f"SAFFRON_CITY_8={got_s} (want 1) event={got_e} (want 0)" + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))


CASE_22 = "mlflip1_route22 (B548-F1, the rival's paired object toggle)"
R22_MAP, R22_BLOCK = 33, (15, 2)       # Route 22; block (15,2) = step (30,4), one step right of the trigger tile (29,4)
R22_SCRIPT_IDX = 26                    # wRoute22CurScript = wGameProgressFlags + 26 (file 0x289C + 26, WRAM 0xD60A in Red)
JOY_IGNORE = 0xCD6B                    # wJoyIgnore: 0xFF while a scripted movement owns the pad
R22_CURSCRIPT_WRAM = 0xD60A
R22_CASES = (                          # label, leader map/obj, own value, the toggle that must end up shown, its id (Red)
    ("brock-unbeat", 54, 0, 0, 22),    # un-beat Brock: events 1312 / 1319 set back, rival-1 toggle must end SHOWN (the save is first made hidden)
    ("giovanni-beat", 45, 0, 1, 23),   # beat Giovanni: 1313 / 1319 set, rival-2 toggle must end SHOWN (the save has it hidden)
)


def run_mlflip1_route22(name, info, rom, sav, work, binary, python, vendor, tally) -> None:
    """B548-F1 (review F1): the lists' related flip for Brock (un-beat) and Giovanni (beat) writes the Route 22 rival's events;
    the rival object must come with them or the Route 22 trigger freezes the player (wJoyIgnore stays 0xFF). Per case: the save
    gets the toggle HIDDEN first (the state a real mid-game save has), the lists' flip runs (relflip), wRoute22CurScript = 0, the
    player is placed beside the trigger, a Continue boot walks LEFT onto it, and wJoyIgnore must fall back to 0 within 900 frames."""
    if info["gen"] != 1 or name != "red":
        tally.skip_case(CASE_22, "Red only (the plan's pinned game)")
        return
    for label, mp, obj, val, tog in R22_CASES:
        ops = [["flagin", "tog", str(tog), "1"],
               ["relflip", str(mp), str(obj), str(val)],
               ["flagin", "evt", "1319", "1"],
               ["mapscript", str(R22_SCRIPT_IDX), "0"],
               ["warp1x", str(R22_MAP), str(R22_BLOCK[0]), str(R22_BLOCK[1])]]
        edited = work / f"mlflip1_r22_{label}.sav"
        rc, _o, err = g.run_surgery(binary, sav, edited, ops, rom=rom)
        if rc != 0:
            tally.record(f"{CASE_22} {label}", False, f"surgery refused: {err.strip()}")
            continue
        # walk LEFT onto the trigger, then wait in three 300-frame polls (900 frames) reading wJoyIgnore each time
        walk = "LEFT:20:40,LEFT:0:300,LEFT:0:300,LEFT:0:300"
        rc, rep, _o, e = g.boot(python, rom, edited, work / f"mlflip1_r22_{label}", vendor, work / f"mlflip1_r22_{label}.json",
                                extra_args=["--expect", "accept", "--no-party", "--read-mem", f"{JOY_IGNORE:#06x}:1",
                                            "--read-mem", f"{R22_CURSCRIPT_WRAM:#06x}:1", "--walk", walk])
        polls = []
        for m in rep.get("mem_walk") or []:
            j, c = m.get(f"{JOY_IGNORE:#06x}"), m.get(f"{R22_CURSCRIPT_WRAM:#06x}")
            polls.append((None if not isinstance(j, str) else int(j, 16), None if not isinstance(c, str) else int(c, 16)))
        freed = len(polls) == 4 and any(p[1] not in (None, 0) for p in polls) and polls[-1][0] == 0   # the trigger fired, and the pad is free again
        shots = sorted((work / f"mlflip1_r22_{label}").glob("07-walk-*.png"))
        if shots:
            (work / f"mlflip1_r22_{label}_after.png").write_bytes(shots[-1].read_bytes())
        tally.record(f"{CASE_22} {label}", rc == 0 and freed,
                     f"[wJoyIgnore, wRoute22CurScript] after LEFT then each 300 frames = {polls} (want wRoute22CurScript advanced = the trigger fired, and wJoyIgnore 0 at the end)"
                     + ("" if rc == 0 else " | stderr: " + g.stderr_tail(e)))

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b509_retail_proofs.py -- B509-R2B: retail-game proofs that PokeDNA's daily-reset / one-time re-give flips
really change what the real game does.

Everything here is test tooling: a from-the-published-spec Gen-3 save reader/patcher (sector framing + checksums), a headless
retail-Emerald driver with a pinned RTC (mGBA core.rtc.use_fixed), and the diff that proves two saves differ only
in the named flag plus checksums.  The real ROMs/saves come from the read-only corpus and are only copied.

    python3 -I tools/b509_retail_proofs.py CMD ...
"""
from __future__ import annotations

import os
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CORPUS = Path("/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms")
VENDOR = "/Users/guyshtainer/VSCodeProjects/gba-toolkit/projects/rec2mp4/vendor"

# ---------------------------------------------------------------- Gen-3 save framing (Emerald) --------------------
SECT = 0x1000
SIZES = [0xF2C, 0xF80, 0xF80, 0xF80, 0xD98] + [0xF80] * 8 + [0x7D0]     # data bytes per sector id 0..13
SB1_OFF, SB1_FLAGS, SB1_VARS = 1, 0x1270, 0x139C                        # Emerald SaveBlock1 (flags / vars offsets)
SB1_CHUNK = 0xF80
SB2_ENC = 0xAC                                                          # SaveBlock2.encryptionKey


def foot(sav: bytes, phys: int) -> "tuple[int, int, int, int]":
    return struct.unpack_from("<HHII", sav, phys * SECT + 0xFF4)       # id, checksum, signature, counter


def checksum(data: bytes) -> int:
    s = sum(struct.unpack("<%dI" % (len(data) // 4), data)) & 0xFFFFFFFF
    return ((s >> 16) + (s & 0xFFFF)) & 0xFFFF


def active_slot(sav: bytes) -> "dict[int, int]":
    """sector id -> physical sector index of the active (highest counter, all-valid) slot."""
    best = None
    for base in (0, 14):
        m, cnt = {}, 0
        for p in range(base, base + 14):
            sid, cs, sig, c = foot(sav, p)
            if sig != 0x08012025 or sid > 13:
                m = None
                break
            m[sid] = p
            cnt = max(cnt, c)
        if m is not None and len(m) == 14 and (best is None or cnt > best[0]):
            best = (cnt, m)
    if best is None:
        raise ValueError("no valid Gen-3 slot")
    return best[1]


def fix_sector(buf: bytearray, phys: int, sid: int) -> None:
    n = SIZES[sid]
    struct.pack_into("<H", buf, phys * SECT + 0xFF6, checksum(bytes(buf[phys * SECT:phys * SECT + n])))


def sb1_patch(sav: bytes, edits: "dict[int, bytes]") -> bytes:
    """Write bytes at SaveBlock1 offsets in the ACTIVE slot and fix those sectors' checksums."""
    buf = bytearray(sav)
    m = active_slot(sav)
    touched = set()
    for off, data in edits.items():
        for i, b in enumerate(data):
            o = off + i
            sid = SB1_OFF + o // SB1_CHUNK
            buf[m[sid] * SECT + o % SB1_CHUNK] = b
            touched.add(sid)
    for sid in touched:
        fix_sector(buf, m[sid], sid)
    return bytes(buf)


def sb1_get(sav: bytes, off: int, n: int) -> bytes:
    m = active_slot(sav)
    out = bytearray()
    for i in range(n):
        o = off + i
        out.append(sav[m[SB1_OFF + o // SB1_CHUNK] * SECT + o % SB1_CHUNK])
    return bytes(out)


def flag_get(sav: bytes, f: int) -> int:
    return (sb1_get(sav, SB1_FLAGS + f // 8, 1)[0] >> (f % 8)) & 1


def flag_set(sav: bytes, f: int, v: int) -> bytes:
    b = sb1_get(sav, SB1_FLAGS + f // 8, 1)[0]
    b = (b | (1 << (f % 8))) if v else (b & ~(1 << (f % 8)) & 0xFF)
    return sb1_patch(sav, {SB1_FLAGS + f // 8: bytes([b])})


def var_get(sav: bytes, v: int) -> int:
    return struct.unpack("<H", sb1_get(sav, SB1_VARS + (v - 0x4000) * 2, 2))[0]


def var_set(sav: bytes, v: int, val: int) -> bytes:
    return sb1_patch(sav, {SB1_VARS + (v - 0x4000) * 2: struct.pack("<H", val)})


def sb2_or(sav: bytes, off: int, bit: int) -> bytes:
    buf = bytearray(sav)
    m = active_slot(sav)
    buf[m[0] * SECT + off] |= bit
    fix_sector(buf, m[0], 0)
    return bytes(buf)


def warp_to(sav: bytes, group: int, num: int, x: int, y: int) -> bytes:
    """What PokeDNA's own placement writes (source/gen3_warp.c g3warp_apply): SaveBlock1 continueGameWarp (+0xC, 8 bytes)
    and SaveBlock2 specialSaveWarpFlags (+9) |= 1; the game then runs its own warp on Continue."""
    w = struct.pack("<bbbxhh", group, num, -1, x, y)
    return sb2_or(sb1_patch(sav, {0x0C: w}), 0x09, 0x01)


def show_at(sav: bytes, group: int, num: int, x: int, y: int) -> bytes:
    """Also point SaveBlock1 pos/location at the spot so PokeDNA's map view opens there (the game ignores both on a
    continueGameWarp Continue and rewrites them)."""
    return sb1_patch(sav, {0x00: struct.pack("<hh", x, y), 0x04: struct.pack("<bbbxhh", group, num, -1, x, y)})


def logical(sav: bytes) -> "dict[int, bytes]":
    """sector id -> data bytes of the active slot (checksums/footers excluded)."""
    m = active_slot(sav)
    return {sid: sav[p * SECT:p * SECT + SIZES[sid]] for sid, p in m.items()}


def diff_report(a: bytes, b: bytes) -> "tuple[list[str], list[tuple[int, int, int]]]":
    """(text lines, logical diffs [(sector id, offset in sector, a byte, b byte)]) of the two saves' active slots,
    plus a footer line per sector (checksum / counter / physical slot)."""
    la, lb = logical(a), logical(b)
    ma, mb = active_slot(a), active_slot(b)
    lines, diffs = [], []
    for sid in range(14):
        for i in range(SIZES[sid]):
            if la[sid][i] != lb[sid][i]:
                diffs.append((sid, i, la[sid][i], lb[sid][i]))
    for sid, i, x, y in diffs:
        if sid in (1, 2, 3, 4):
            o = (sid - 1) * SB1_CHUNK + i
            where = f"SB1+0x{o:X}"
            if SB1_FLAGS <= o < SB1_FLAGS + 0x12C:
                where += f" (flag byte {(o - SB1_FLAGS)}: flags {8 * (o - SB1_FLAGS)}..{8 * (o - SB1_FLAGS) + 7} = 0x{8 * (o - SB1_FLAGS):X}..)"
        else:
            where = f"sector {sid}+0x{i:X}"
        lines.append(f"  data diff: {where}: {x:02X} -> {y:02X}")
    for sid in range(14):
        fa, fb = foot(a, ma[sid]), foot(b, mb[sid])
        if fa[1] != fb[1] or fa[3] != fb[3] or ma[sid] != mb[sid]:
            lines.append(f"  footer sector {sid}: phys {ma[sid]}->{mb[sid]} checksum 0x{fa[1]:04X}->0x{fb[1]:04X} counter {fa[3]}->{fb[3]}")
    return lines, diffs


def cmd_diff(args: "list[str]") -> int:
    a, b = Path(args[0]).read_bytes(), Path(args[1]).read_bytes()
    lines, diffs = diff_report(a, b)
    print("\n".join(lines) or "  (no differences)")
    return 0


# ---------------------------------------------------------------- retail driver ---------------------------------
KEYS = {"A": 0, "B": 1, "SELECT": 2, "START": 3, "RIGHT": 4, "LEFT": 5, "UP": 6, "DOWN": 7, "R": 8, "L": 9}
SB1_PTR, SB2_PTR = 0x03005D8C, 0x03005D90        # Emerald (BPEE) gSaveBlock1Ptr / gSaveBlock2Ptr


class Retail:
    """Headless retail-game core on a given .sav with the RTC pinned. Mirrors tools/g3_retail_walk.py."""

    def __init__(self, rom: Path, sav: bytes, outdir: Path, rtc: str, tag: str = "") -> None:
        sys.path.insert(0, VENDOR)
        import mgba.core, mgba.image, mgba.log, mgba.vfs   # noqa: E401
        mgba.log.silence()
        self.out = Path(outdir)
        self.out.mkdir(parents=True, exist_ok=True)
        self.core = mgba.core.load_path(str(rom))
        self.img = mgba.image.Image(*self.core.desired_video_dimensions())
        self.core.set_video_buffer(self.img)
        self.vf = mgba.vfs.VFile.fromEmpty()
        self.vf.write(sav, len(sav))
        self.vf.seek(0, 0)
        self.core.load_save(self.vf)
        import datetime
        self.core.rtc.use_fixed(datetime.datetime.fromisoformat(rtc))
        self.rtc = rtc
        self.core.reset()
        self.tag = tag
        self.n = 0

    def run(self, n: int) -> None:
        for _ in range(n):
            self.core.run_frame()

    def tap(self, k: str, hold: int = 8, settle: int = 16) -> None:
        self.core.set_keys(raw=1 << KEYS[k])
        self.run(hold)
        self.core.set_keys(raw=0)
        self.run(settle)

    def hold(self, k: str, frames: int) -> None:
        self.core.set_keys(raw=1 << KEYS[k])
        self.run(frames)
        self.core.set_keys(raw=0)
        self.run(8)

    def shot(self, name: str) -> Path:
        p = self.out / f"{self.tag}{name}.png"
        self.img.to_pil().convert("RGB").save(p)
        return p

    def u8(self, addr: int) -> int:
        return self.core.memory.u8[addr] & 0xFF

    def u16(self, addr: int) -> int:
        return self.u8(addr) | self.u8(addr + 1) << 8

    def u32(self, addr: int) -> int:
        return self.u16(addr) | self.u16(addr + 2) << 16

    def sb1(self) -> int:
        return self.u32(SB1_PTR)

    def var(self, v: int) -> int:
        return self.u16(self.sb1() + SB1_VARS + (v - 0x4000) * 2)

    def flag(self, f: int) -> int:
        return (self.u8(self.sb1() + SB1_FLAGS + f // 8) >> (f % 8)) & 1

    def berries(self) -> "list[tuple[int, int]]":
        """(item id, quantity) of the Berries pocket (quantities are XORed with SaveBlock2's low key half)."""
        key = self.u32(self.u32(SB2_PTR) + SB2_ENC) & 0xFFFF
        base = self.sb1() + 0x790
        out = []
        for i in range(46):
            it, q = self.u16(base + 4 * i), self.u16(base + 4 * i + 2) ^ key
            if it:
                out.append((it, q))
        return out

    def pocket(self, off: int, n: int) -> "list[tuple[int, int]]":
        key = self.u32(self.u32(SB2_PTR) + SB2_ENC) & 0xFFFF
        base = self.sb1() + off
        return [(self.u16(base + 4 * i), self.u16(base + 4 * i + 2) ^ key) for i in range(n) if self.u16(base + 4 * i)]

    def item_qty(self, item: int) -> int:
        """Quantity of one item id in the Items pocket (SaveBlock1 +0x560, 30 slots)."""
        return sum(q for it, q in self.pocket(0x560, 30) if it == item)

    def berry_total(self) -> int:
        return sum(q for _, q in self.berries())

    def script(self, steps: str) -> None:
        """comma list: wN wait, A/B/START/UP/DOWN/LEFT/RIGHT tap, holdDIR:N, sNAME shot."""
        for st in (s.strip() for s in steps.split(",")):
            if not st:
                continue
            if st[0] == "w":
                self.run(int(st[1:]))
            elif st[0] == "s":
                print("shot", self.shot(st[1:]))
            elif st.startswith("hold"):
                k, n = st[4:].split(":")
                self.hold(k, int(n))
            else:
                self.tap(st)


def cmd_retail(args: "list[str]") -> int:
    """retail ROM SAV OUTDIR RTC SCRIPT : run a script, print VAR_DAYS / berries."""
    rom, sav, out, rtc, script = args[0], args[1], args[2], args[3], args[4]
    r = Retail(Path(rom), Path(sav).read_bytes(), Path(out), rtc)
    r.script(script)
    print("VAR_DAYS", r.var(0x4040), "berries", r.berries(), "flag0x92D", r.flag(0x92D), "flag0x931", r.flag(0x931))
    return 0


# ---------------------------------------------------------------- PokeDNA vehicle driver -------------------------
def fuse(vehicle: Path, sav: bytes, workdir: Path, name: str) -> Path:
    """vehicle + fused save + fused Emerald ROM -> workdir/name.gba (a private copy: mGBA writes <name>.sav beside it)."""
    import subprocess
    workdir.mkdir(parents=True, exist_ok=True)
    sp = workdir / f"{name}_in.sav"
    sp.write_bytes(sav)
    a = workdir / f"{name}_a.gba"
    out = workdir / f"{name}.gba"
    for f in (workdir / f"{name}.sav", out):
        if f.exists():
            f.unlink()
    for cmd in ([sys.executable, str(ROOT / "tools/fuse_sav.py"), str(vehicle), str(sp), "-o", str(a)],
                [sys.executable, str(ROOT / "tools/fuse_rom.py"), str(a), str(CORPUS / "Emerald.gba"), "-o", str(out), "--yes"]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + (r.stdout + r.stderr)[-400:])
    a.unlink()
    return out


class Dna:
    """PokeDNA delta-artless vehicle in mGBA (gb_shots.Session) fused with a Gen-3 save + the Emerald ROM."""

    def __init__(self, fused: Path, outdir: Path, tag: str) -> None:
        sys.path.insert(0, str(ROOT / "tools"))
        import gb_shots as gs
        core_mod, image_mod = gs.load_mgba()
        self.gs = gs
        self.s = gs.Session(core_mod, image_mod, fused, outdir, tag)
        self.fused = fused
        import mgba.vfs
        self.vf = mgba.vfs.VFile.fromEmpty()          # our own flash backing, so the written chip can be read back
        self.s.core.load_save(self.vf)
        self.s.core.reset()
        self.s.run(180)
        self.s.run(300)
        self.s.tap("A", settle=300)      # the boot notice
        self.s.run(200)

    def tap(self, *k: str, settle: int = 40) -> None:
        self.s.tap(*k, settle=settle)

    def shot(self, name: str, cap: str = "") -> None:
        self.s.shot(name, cap or name, allow_same=True)

    def flash(self) -> bytes:
        """The emulated 128 KiB flash chip as written so far."""
        self.s.run(2)
        self.vf.seek(0, 0)
        return self.vf.read_all()


RTC_PIN = "2026-01-01 12:00:00"
BOOT = "w600,A,w200,A,w150,A,w200,A,w400"        # logos, title, CONTINUE, the warp-in


def talk(sav: bytes, outdir: Path, tag: str, face: str = "UP", pre: str = "", presses: int = 14, rtc: str = RTC_PIN) -> dict:
    """Continue the given save in retail Emerald, face `face`, talk, press A through the text; returns the evidence."""
    r = Retail(CORPUS / "Emerald.gba", sav, outdir, rtc, tag + "_")
    r.script(BOOT)
    ev = {"tag": tag, "rtc": rtc, "VAR_DAYS": r.var(0x4040), "berries_before": r.berry_total(),
          "flags_before": {hex(f): r.flag(f) for f in (0x92D, 0x931, 0x113)},
          "items_before": r.pocket(0x560, 30)}
    r.script("s01_loaded")
    if pre:
        r.script(pre)
    r.script(face + ",w20,A,w120,s02_talk")
    for i in range(presses):
        r.tap("A", settle=70)
        if i == 2:
            r.script("s03_text3")
    r.script("w120,s04_end")
    ev.update(berries_after=r.berry_total(), VAR_DAYS_after=r.var(0x4040),
              flags_after={hex(f): r.flag(f) for f in (0x92D, 0x931, 0x113)}, items_after=r.pocket(0x560, 30))
    ev["items_changed"] = sorted(set(ev["items_after"]) ^ set(ev["items_before"]))
    ev["berry_delta"] = ev["berries_after"] - ev["berries_before"]
    return ev


def cmd_talk(args: "list[str]") -> int:
    ev = talk(Path(args[0]).read_bytes(), Path(args[1]), args[2], *(args[3:4] or ["UP"]))
    print(ev)
    return 0


def open_panel(d: "Dna") -> None:
    """Gen-3 map view of the save's own map (nav item 16 -> info page -> map), then START: the list panel."""
    d.s.run(100)
    d.tap("START", settle=60)
    d.s.press_n("DOWN", 16, settle=12)
    d.tap("A", settle=200)
    d.tap("A", settle=300)
    d.tap("START", settle=300)
    d.s.run(1500)        # the ROM scan behind the panel


def save_exit(d: "Dna") -> bytes:
    """Leave the panel, map view and info page (B x3), then box grid -> UP, UP -> RIGHT (SAVE tab) -> A, A: the exit
    save with its verified flash write; returns the flash chip as written."""
    for _ in range(3):
        d.tap("B", settle=120)
    d.tap("UP", settle=60)
    d.tap("UP", settle=60)
    d.tap("RIGHT", settle=60)
    d.tap("A", settle=120)
    d.shot("save_dialog")
    d.tap("A", settle=180)
    d.s.run(3500)
    d.shot("saved")
    return d.flash()


def dna_flip(base: bytes, work: Path, outdir: Path, tag: str, downs: int, taps: int = 2) -> bytes:
    """Open `base` in PokeDNA, go `downs` rows down the PEOPLE list, A to flip (taps = A presses: row + confirm),
    save through the exit save, return the written flash."""
    outdir.mkdir(parents=True, exist_ok=True)
    f = fuse(ROOT / "pokedna-delta-artless.gba", base, work, tag)
    d = Dna(f, outdir, tag + "_")
    open_panel(d)
    for _ in range(downs):
        d.tap("DOWN", settle=60)
    d.shot("panel_before")
    d.tap("A", settle=60)
    d.shot("dialog")
    for _ in range(taps - 1):
        d.tap("A", settle=120)
    d.shot("panel_after")
    return save_exit(d)


COMMANDS = {"diff": cmd_diff, "retail": cmd_retail, "talk": cmd_talk}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in COMMANDS:
        sys.exit(__doc__ + "\ncommands: " + ", ".join(COMMANDS))
    sys.exit(COMMANDS[sys.argv[1]](sys.argv[2:]))

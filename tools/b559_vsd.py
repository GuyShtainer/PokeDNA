#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b559_vsd.py -- B559-D: the safer save proven in the SHIPPED app on the virtual SD (plan tests 15-18).

Vehicle: the shipped PDNA_ARTLESS build with ONLY the card driver swapped:
    git apply tools/b548c_vsd_vehicle.patch && make PDNA_ARTLESS=1 rebuild; keep the .gba; git checkout source lib
Test only, never shipped, and the patched source is never committed.

    python3 tools/b559_vsd.py {15|16|17|18|all} --vehicle X.gba --out DIR

15  a real save (Emerald, then Crystal), leave and reopen
16  a write that lies 8 sectors into the in-place write, then power cycle: repaired on open
17  both slots damaged (the question, B then A); newer slot damaged only (older save, .kept.sav)
18  a transfer whose Crystal write fails from the in-place write on, then power cycle

Needs PDNA_ROMS (Emerald.gba, gb/Crystal.gbc, gb/Crystal.sav); they are copied onto the card image, never written.
Every check prints `CHECK ok|FAIL <what>`; exit status 0 only if all hold. `all` runs the four side by side,
at most three at once. Frames are game art: DIR must be outside the repository or under tmp/.
The virtual SD is a flat image: these results say nothing about what a real card does when power is lost."""
from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
SEC = 512
SECOND = "/PokeDNA/second/"
TESTS = ("15", "16", "17", "18")


# --- the card image, read from the host (long names; tools/vsd_fatget.py reads 8.3 names only) ------------------
class Card:
    """A FAT16 image as tools/vsd_img.c builds it (no partition table)."""

    def __init__(self, data: bytes):
        self.d = data
        bps, spc, rsv, nfat, rootent, _t16, _m, fatsz = struct.unpack_from("<HBHBHHBH", data, 11)
        if bps != SEC or not fatsz:
            raise ValueError("not the FAT16 image the vehicle uses")
        self.spc = spc
        self.fat = rsv * SEC
        self.root = (rsv + nfat * fatsz) * SEC
        self.rootsz = rootent * 32
        self.data_off = self.root + self.rootsz
        self.files: dict[str, tuple[int, list[int]]] = {}
        self._walk("", data[self.root:self.root + self.rootsz])

    def _chain(self, c: int) -> list[int]:
        out: list[int] = []
        while 2 <= c < 0xFFF8 and len(out) < 0x10000:
            out.append(c)
            c = struct.unpack_from("<H", self.d, self.fat + 2 * c)[0]
        return out

    def _cluster(self, c: int) -> int:
        return self.data_off + (c - 2) * self.spc * SEC

    def _walk(self, prefix: str, raw: bytes) -> None:
        lfn: dict[int, str] = {}
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = {}
                continue
            if e[11] == 0x0F:
                lfn[e[0] & 0x1F] = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le", "replace")
                continue
            short = e[:8].decode("latin1").rstrip()
            ext = e[8:11].decode("latin1").rstrip()
            short = short.lower() if e[12] & 0x08 else short     # FatFs keeps an all-lower-case 8.3 name this way
            ext = ext.lower() if e[12] & 0x10 else ext
            name = "".join(lfn[k] for k in sorted(lfn)).split("\x00")[0] or short + ("." + ext if ext else "")
            lfn = {}
            if name in (".", "..") or e[11] & 0x08:
                continue
            clus = struct.unpack_from("<H", e, 26)[0]
            size = struct.unpack_from("<I", e, 28)[0]
            path = f"{prefix}/{name}"
            chain = self._chain(clus)
            if e[11] & 0x10:
                self._walk(path, b"".join(self.d[self._cluster(c):self._cluster(c) + self.spc * SEC] for c in chain))
            else:
                self.files[path] = (size, chain)

    def read(self, path: str) -> bytes:
        size, chain = self.files[path]
        return b"".join(self.d[self._cluster(c):self._cluster(c) + self.spc * SEC] for c in chain)[:size]

    def sectors(self, path: str) -> list[int]:
        """The file's data sectors in file order."""
        _size, chain = self.files[path]
        return [self._cluster(c) // SEC + i for c in chain for i in range(self.spc)]

    def second(self, sav_name: str, ext: str = ".sav") -> list[str]:
        """The second-copy files of one save: <name>.<8 hex><ext>."""
        head = SECOND + sav_name + "."
        return [p for p in self.files if p.startswith(head) and p.endswith(ext)
                and len(p) == len(head) + 8 + len(ext)]

    def flip(self, path: str, offsets: list[int]) -> bytes:
        """A copy of the image with one byte of `path` flipped at each file offset."""
        d = bytearray(self.d)
        secs = self.sectors(path)
        for off in offsets:
            d[secs[off // SEC] * SEC + off % SEC] ^= 0x5A
        return bytes(d)


# --- Gen-3 / Gen-2 save facts the checks need --------------------------------------------------------------------
def g3_slot_counter(sav: bytes, slot: int) -> int:
    off = slot * 0xE000
    if struct.unpack_from("<I", sav, off + 0xFF8)[0] != 0x08012025:
        return -1
    return struct.unpack_from("<I", sav, off + 0xFFC)[0]


def g3_pc_mon(sav: bytes, box: int, slot: int) -> bytes:
    """The 80-byte PC record (0-based box/slot) of the newer slot: sections 5..13 carry 3968 bytes each."""
    s = max((0, 1), key=lambda n: g3_slot_counter(sav, n))
    pc = {}
    for i in range(14):
        sec = sav[s * 0xE000 + i * 0x1000:s * 0xE000 + (i + 1) * 0x1000]
        sid = struct.unpack_from("<H", sec, 0xFF4)[0]
        if 5 <= sid <= 13:
            pc[sid] = sec[:3968]
    buf = b"".join(pc[k] for k in sorted(pc))
    off = 4 + (box * 30 + slot) * 80
    return buf[off:off + 80]


def g2_box(sav: bytes, box: int) -> tuple[int, bytes]:
    """(count, species list) of a Crystal box (0-based) as stored in SRAM banks 2 and 3."""
    off = (0x4000 if box < 7 else 0x6000) + (box % 7) * 0x450
    n = sav[off]
    return n, sav[off + 1:off + 1 + n]


# --- one emulator session on one card ----------------------------------------------------------------------------
class Run:
    def __init__(self, a: argparse.Namespace, name: str):
        import gb_shots as gs
        import perf_parity as pp
        import pdna_paths
        self.gs = gs
        self.name = name
        self.veh = Path(a.vehicle).resolve()
        self.out = Path(a.out).resolve() / name
        self.out.mkdir(parents=True, exist_ok=True)
        self.core, self.imod, self.lines = pp.load_mgba_capturing(str(pdna_paths.rec2mp4_vendor()))
        self.roms = pdna_paths.roms_dir()
        self.fails = 0
        self.rig = None
        self.writes: list[tuple[int, int]] | None = None

    def check(self, ok: bool, what: str) -> bool:
        print(f"CHECK {'ok' if ok else 'FAIL'} {self.name}: {what}", flush=True)
        self.fails += 0 if ok else 1
        return ok

    def new_card(self, stem: str, bak: int | None = None) -> Path:
        import perf_vsd as pv
        cfg = "romem=/Emerald.gba\nromgb2=/Crystal.gbc\nromask=1\nanim=0\nicdecl=1\n"
        if bak is not None:
            cfg += f"bak={bak}\n"
        files = {"/Emerald.sav": (ROOT / "tests/fixtures/POKEMON_EMER_BPEE00.sav").read_bytes(),
                 "/Emerald.gba": (self.roms / "Emerald.gba").read_bytes(),
                 "/Crystal.sav": (self.roms / "gb" / "Crystal.sav").read_bytes(),
                 "/Crystal.gbc": (self.roms / "gb" / "Crystal.gbc").read_bytes(),
                 "/PokeDNA/config.cfg": cfg.encode()}
        img = self.out / f"{stem}.img"
        pv.build_img(self.gs._vsd_img_bin(), img, files)
        return img

    def copy_card(self, src: Path, stem: str) -> Path:
        dst = self.out / f"{stem}.img"
        shutil.copyfile(src, dst)
        return dst

    def boot(self, img: Path) -> None:
        """Power on with this card: a new core, no fault knob set."""
        import perf_vsd as pv
        self.rig = pv.Rig(self.core, self.imod, self.lines, self.veh, img, {}, "")
        self.rig.quiet(idle=300)
        self.rig.s.out_dir = self.out
        self.img = img
        self.log0 = len(self.lines)
        self.writes = None
        self.arm_at = -1
        self.arm = None
        image = self.rig.image
        inner = image.write

        def write(sector, payload):
            if self.writes is not None:
                if len(self.writes) == self.arm_at:
                    self.arm(image)
                self.writes.append((sector, len(payload) // SEC))
            return inner(sector, payload)
        image.write = write

    def record(self, arm_at: int = -1, arm=None) -> None:
        """Start logging writes as (sector, count); `arm(image)` runs before write call number arm_at."""
        self.writes, self.arm_at, self.arm = [], arm_at, arm

    def keys(self, spec: str) -> None:
        """'DOWN*2,A' -- each press waits for the card to go quiet."""
        for tok in spec.split(","):
            k, _, n = tok.partition("*")
            for _i in range(int(n or 1)):
                self.rig.key(k, 40)
                self.rig.quiet(idle=90, cap=400000)
                self.rig.s.run(60)

    def open(self, name: str) -> None:
        """Pick the root file `name` in the card picker (folders first, then every name holding '.sav', A-Z);
        the app's own log line says what was opened."""
        files = self.card().files
        shown = sorted((p[1:] for p in files if p.count("/") == 1 and ".sav" in p.lower()), key=str.lower)
        down = 1 + shown.index(name)
        self.keys(f"DOWN*{down},A")
        self.check(f"save: open /{name}" in self.log(), f"the picker opened /{name}")

    def card(self) -> Card:
        return Card(bytes(self.rig.image.data))

    def off(self) -> None:
        """Power off: what landed on the card is what stays."""
        self.rig.s.vsd_flush()
        self.rig = None

    def log(self) -> list[str]:
        return [x for x in self.lines[self.log0:] if not x.startswith("SWI")]

    def shows(self, *texts: str) -> bool:
        import gb_claims
        img = self.rig.s.screen.to_pil().convert("RGB")
        return all(gb_claims.find(img, t) for t in texts)

    def shot(self, name: str, caption: str) -> None:
        self.rig.s.shot(name, caption, allow_same=True)

    def no_notice(self) -> bool:
        titles = ("SAVE REPAIRED", "SAVE NOT FINISHED", "SAVE DAMAGED", "DAMAGED SAVE", "NOT SAVED")
        said = [x for x in self.log() if "cut off" in x or "repair" in x or "put back" in x]
        return not said and not any(self.shows(t) for t in titles)


def junk(card: Card) -> list[str]:
    return [p for p in card.files if p.lower().endswith((".tmp", ".wip"))]


def step3_index(writes, sav_secs: set[int], rec_secs: set[int]) -> int:
    """The write call that starts the in-place write: the first into the save's own sectors after the record."""
    rec = [i for i, (s, n) in enumerate(writes) if rec_secs & set(range(s, s + n))]
    if not rec:
        raise ValueError("the healthy run never wrote the record")
    for i, (s, n) in enumerate(writes):
        if i > rec[-1] and sav_secs & set(range(s, s + n)):
            return i
    raise ValueError("the healthy run never wrote the save after the record")


def spans(writes, start: int, secs: set[int]) -> str:
    calls = [(s, n) for s, n in writes[start:] if secs & set(range(s, s + n))]
    return f"{len(calls)} calls, sizes {sorted({n for _s, n in calls})}"


# Key routes (each press is waited for). A release from the box grid commits at once on Gen 3; on Gen 2 it is
# staged and written when the save is left.
OPEN_EM = "DOWN*2,A"            # the card picker lists PokeDNA/, Crystal.sav, Emerald.sav, ...
OPEN_CR = "DOWN,A"
RELEASE_ASK = "A,DOWN*8,A"      # cell menu, RELEASE, "Release this Pokemon?"
CR_LEAVE = "B,A,A"              # leave (the not-transferable page), then "Save changes?" yes


def save_emerald(r: Run, img: Path) -> None:
    r.boot(img)
    r.keys(OPEN_EM + "," + RELEASE_ASK)
    r.keys("A")


def t15(r: Run) -> None:
    img = r.new_card("card")
    before = Card(img.read_bytes())
    em0, cr0 = before.read("/Emerald.sav"), before.read("/Crystal.sav")
    save_emerald(r, img)
    r.shot("f1_saved", "Emerald: one box release, saved")
    r.check(r.shows("SAVED", "Edit written + verified."), "Emerald: the SAVED notice is on screen")
    r.keys("A")
    c = r.card()
    copies = c.second("Emerald.sav")
    r.check(len(copies) == 1 and c.read(copies[0]) == c.read("/Emerald.sav"),
            "Emerald: .sav is byte-identical to its second copy")
    r.check(g3_pc_mon(em0, 0, 0) != bytes(80) and g3_pc_mon(c.read("/Emerald.sav"), 0, 0) == bytes(80),
            "Emerald: the edit (box 1 slot 1 released) is in the save")
    r.check(len(c.second("Emerald.sav", ".rec")) == 1, "Emerald: the .rec record exists")
    r.check(not junk(c), f"Emerald: no .tmp/.wip on the card {junk(c)}")
    saved = c.read("/Emerald.sav")
    r.off()
    r.boot(img)
    r.keys(OPEN_EM)
    r.shot("reopen_emerald", "Emerald reopened")
    r.check(r.shows("PARTY", "SAVE") and r.no_notice(), "Emerald: reopened to the box grid, no notice")
    r.check(r.card().read("/Emerald.sav") == saved, "Emerald: reopening did not change .sav")
    r.off()

    r.boot(img)
    r.keys(OPEN_CR + "," + RELEASE_ASK + ",A," + CR_LEAVE)
    r.check(any("gb exit: write OK" in x for x in r.log()), "Crystal: the app reports the save written")
    c = r.card()
    cr1 = c.read("/Crystal.sav")
    copies = c.second("Crystal.sav")
    r.check(len(copies) == 1 and c.read(copies[0]) == cr1, "Crystal: .sav is byte-identical to its second copy")
    cur = 0x2D10
    r.check(cr1 != cr0 and cr0[cur] == 20 and cr1[cur] == 19, f"Crystal: the edit is in the save "
            f"(current box count {cr0[cur]} -> {cr1[cur]})")
    r.check(len(c.second("Crystal.sav", ".rec")) == 1, "Crystal: the .rec record exists")
    r.check(not junk(c), f"Crystal: no .tmp/.wip on the card {junk(c)}")
    r.off()
    r.boot(img)
    r.keys(OPEN_CR)
    r.shot("reopen_crystal", "Crystal reopened")
    r.check(r.shows("SAVE") and r.no_notice(), "Crystal: reopened to the box grid, no notice")
    r.check(r.card().read("/Crystal.sav") == cr1, "Crystal: reopening did not change .sav")
    r.off()


def t16(r: Run) -> None:
    pristine = r.new_card("pristine", bak=2)
    em0 = Card(pristine.read_bytes()).read("/Emerald.sav")
    sav_secs = set(Card(pristine.read_bytes()).sectors("/Emerald.sav"))

    img = r.copy_card(pristine, "healthy")
    r.boot(img)
    r.keys(OPEN_EM + "," + RELEASE_ASK)
    r.record()
    r.keys("A")
    writes = r.writes
    c = r.card()
    want = c.read("/Emerald.sav")
    idx = step3_index(writes, sav_secs, set(c.sectors(c.second("Emerald.sav", ".rec")[0])))
    print(f"INFO 16: healthy run {len(writes)} write calls; step 3 starts at call {idx} "
          f"(sector {writes[idx][0]}, {writes[idx][1]} sectors); step 3 is {spans(writes, idx, sav_secs)}")
    r.check(want != em0, "healthy run wrote a new save")
    r.off()

    img = r.copy_card(pristine, "cut")
    r.boot(img)
    r.keys(OPEN_EM + "," + RELEASE_ASK)

    def lie(image):
        image.lie_after = 8
    r.record(idx, lie)
    r.keys("A")
    print(f"INFO 16: fault = lie_after 8 set before write call {idx}; {r.rig.image.lied_sectors} sectors lied")
    r.shot("torn_emerald", "Emerald: the write stopped landing")
    r.check(r.shows("SAVE NOT FINISHED"), "the app shows SAVE NOT FINISHED")
    c = r.card()
    torn = c.read("/Emerald.sav")
    r.check(torn != em0 and torn != want, "the .sav on the card is torn (neither the old save nor the new one)")
    copies = c.second("Emerald.sav")
    r.check(len(copies) == 1 and c.read(copies[0]) == want, "the second copy on the card is the whole new save")
    r.off()

    r.boot(img)
    r.keys(OPEN_EM)
    r.shot("f2_repaired", "Emerald opened after the power cut")
    r.check(r.shows("SAVE REPAIRED"), "SAVE REPAIRED is shown")
    r.keys("A")
    r.shot("after_repair", "the box grid after the repair")
    c = r.card()
    now = c.read("/Emerald.sav")
    r.check(now == c.read(c.second("Emerald.sav")[0]) and now == want, ".sav is byte-identical to the copy")
    r.check(g3_pc_mon(now, 0, 0) == bytes(80), "the edit is there (box 1 slot 1 released)")
    jl = [x for x in r.log() if x.startswith("journal: open cursor")]
    for x in [x for x in r.log() if "cut off" in x or "repair" in x or x.startswith("journal:")]:
        print("INFO 16: log:", x)
    r.check(len(jl) == 1 and jl[0].endswith(" offer 0"), "the undo journal offered nothing (log: 'offer 0')")
    r.check(r.shows("PARTY", "SAVE"), "no journal offer screen: the box grid is up")
    r.check(not [p for p in c.files if ".bak" in p], "backups off: no .bak was written")
    r.off()

    # the same cut, but the session goes on: the card works again, the save is left and the edit declined
    img = r.copy_card(pristine, "cut_leave")
    r.boot(img)
    r.keys(OPEN_EM + "," + RELEASE_ASK)
    r.record(idx, lie)
    r.keys("A")
    r.check(r.shows("SAVE NOT FINISHED") and r.card().read("/Emerald.sav") not in (em0, want),
            "leave row: SAVE NOT FINISHED over a torn .sav")
    r.writes = None
    r.rig.image.lie_after, r.rig.image.lying = -1, False                # faults off
    r.keys("A,B")
    r.shot("leave_prompt", "left the box grid with the save unfinished")
    r.check(r.shows("Save changes?"), "leaving asks 'Save changes?'")
    r.keys("B")
    r.shot("leave_repaired", "answered B: the discard repairs the save first")
    r.check(r.shows("SAVE REPAIRED"), "declined: SAVE REPAIRED is shown")
    r.keys("A")
    c = r.card()
    r.check(c.read("/Emerald.sav") == c.read(c.second("Emerald.sav")[0]) == want,
            "declined: .sav is byte-identical to the copy")
    r.off()


def t17(r: Run) -> None:
    base = r.new_card("base")
    save_emerald(r, base)
    r.keys("A")
    c = r.card()
    saved = c.read("/Emerald.sav")
    cpath = c.second("Emerald.sav")[0]
    copy = c.read(cpath)
    r.off()
    sections = [n * 0x1000 + 0x100 for n in range(3)]

    img = r.copy_card(base, "both")
    img.write_bytes(Card(img.read_bytes()).flip("/Emerald.sav", sections + [0xE000 + o for o in sections]))
    damaged = Card(img.read_bytes()).read("/Emerald.sav")
    r.boot(img)
    r.keys(OPEN_EM)
    r.shot("f3_question", "both slots damaged: the question")
    r.check(r.shows("DAMAGED SAVE", "Nothing in this save loads."), "the question is asked")
    r.keys("B")
    r.shot("after_no", "answered B")
    c = r.card()
    r.check(c.read("/Emerald.sav") == damaged, "B: .sav is unchanged")
    r.check(c.read(cpath) == copy, "B: the second copy is unchanged")
    r.off()
    r.boot(img)
    r.keys(OPEN_EM)
    r.check(r.shows("Nothing in this save loads."), "opened again: the question is asked again")
    r.keys("A")
    r.shot("after_yes", "answered A")
    c = r.card()
    r.check(c.read("/Emerald.sav") == copy, "A: .sav is byte-identical to the copy")
    baks = [p for p in c.files if p.startswith("/Emerald.sav") and ".bak" in p and c.read(p) == damaged]
    r.check(bool(baks), f"A: the damaged file is kept in a .bak {baks}")
    r.off()

    newer = max((0, 1), key=lambda n: g3_slot_counter(saved, n))
    img = r.copy_card(base, "newer_data")
    img.write_bytes(Card(img.read_bytes()).flip("/Emerald.sav", [newer * 0xE000 + o for o in sections]))
    damaged = Card(img.read_bytes()).read("/Emerald.sav")
    r.boot(img)
    r.keys(OPEN_EM)
    r.shot("newer_data_flipped", f"newer slot (slot {newer}): one data byte flipped in three sections")
    # A wrong data checksum is not a broken slot: the game loads the other copy, and PokeDNA says so (read-only).
    r.check(r.shows("SAVE MISMATCH", "The game loads the other copy."),
            "newer slot, three DATA bytes flipped: SAVE MISMATCH, the other copy is named")
    r.check(r.card().read("/Emerald.sav") == damaged, "data flips: opening did not change .sav")
    r.off()

    img = r.copy_card(base, "newer")
    footers = [newer * 0xE000 + n * 0x1000 + 0xFF8 for n in range(3)]     # the sector signature
    img.write_bytes(Card(img.read_bytes()).flip("/Emerald.sav", footers))
    damaged = Card(img.read_bytes()).read("/Emerald.sav")
    r.boot(img)
    r.keys(OPEN_EM)
    r.shot("f4_older", f"newer slot (slot {newer}): three sector signatures flipped")
    r.check(r.shows("Opened the older save."), "newer slot, three FOOTERS flipped: 'Opened the older save.' is shown")
    r.check(r.card().read("/Emerald.sav") == damaged, "footers: opening did not change .sav")
    r.keys("A")
    r.rig.s.run(200)                                                # the box grid paints after the notice
    if r.shows("Recorded steps found"):
        r.shot("older_offer", "opening the older save: the undo journal offers the step it lost")
        print("INFO 17: the older save then offers 'Recorded steps found ... re-apply?'; answered B (discard)")
        r.keys("B")
        r.rig.s.run(200)
    r.keys("RIGHT," + RELEASE_ASK + ",A")
    r.shot("older_saved", "an edit on the older save, saved")
    r.check(r.shows("SAVED"), "the edit is saved")
    r.keys("A")
    c = r.card()
    kept = c.second("Emerald.sav", ".kept.sav")
    r.check(len(kept) == 1 and c.read(kept[0]) == copy, "the old copy is now .kept.sav, byte-identical")
    now = c.second("Emerald.sav")
    r.check(len(now) == 1 and c.read(now[0]) == c.read("/Emerald.sav") and c.read(now[0]) != copy,
            "the new save has its own second copy, identical to .sav")
    r.off()

    # one frame of the read-only folder (the card above: a copy, a record and a kept copy)
    r.boot(img)
    r.keys("A")
    r.shot("folder_pokedna", "the PokeDNA folder")
    names = sorted({p.split("/")[2] for p in Card(img.read_bytes()).files if p.startswith("/PokeDNA/")
                    and p.count("/") >= 3})
    r.keys("DOWN*" + str(names.index("second")) + ",A" if names.index("second") else "A")
    r.shot("second_folder", "/PokeDNA/second opened in the save picker")
    r.check(r.shows("Emerald.~.kept.sav"), "the kept copy's row shows the end of its name")
    mine = sorted((p.rsplit("/", 1)[1] for p in Card(img.read_bytes()).files if p.startswith(SECOND)
                   and not p.endswith(".rec")), key=str.lower)          # B565: the list leaves the records out
    down = [i for i, n in enumerate(mine) if n.endswith(".sav") and not n.endswith(".kept.sav")][0]
    r.keys(f"DOWN*{down},A" if down else "A")
    r.shot("second_opened", "the second copy opened from its folder")
    r.rig.s.run(200)
    # the footer words are drawn by the Fly screen when the save is read-only: START menu, second column
    r.keys("START,RIGHT,DOWN*3,A")
    r.shot("second_fly", "the opened second copy: a screen with the read-only footer")
    r.check(r.shows("Copy over your .sav"), "the opened second copy shows the read-only footer words")
    for x in r.log():
        if x.startswith("save:"):
            print("INFO 17: log (second folder):", x)
    r.off()

    # Settings, Delete ALL backups: a whole save drops the second copy too (control); an older-half session keeps it
    for stem, flips in (("clear_whole", []), ("clear_older", footers)):
        img = r.copy_card(base, stem)
        if flips:
            img.write_bytes(Card(img.read_bytes()).flip("/Emerald.sav", flips))
        before = Card(img.read_bytes())
        sav0 = before.read("/Emerald.sav")
        r.check(before.second("Emerald.sav") == [cpath] and before.read(cpath) == copy,
                f"{stem}: the second copy is on the card before")
        r.boot(img)
        r.keys(OPEN_EM)
        if flips:
            r.check(r.shows("Opened the older save."), f"{stem}: the session is on the older half")
            r.keys("A")
            r.rig.s.run(200)
            if r.shows("Recorded steps found"):
                r.keys("B")
                r.rig.s.run(200)
        r.keys("START,RIGHT,DOWN*9,A,DOWN*8,A")                # START menu -> Settings -> Clear backups
        r.shot(f"{stem}_ask", f"{stem}: the Delete ALL backups question")
        r.check(r.shows("Delete ALL backups?"), f"{stem}: the question is asked")
        r.keys("A")
        r.shot(f"{stem}_done", f"{stem}: after A")
        r.check(r.shows("CLEARED", "removed."), f"{stem}: CLEARED is shown")
        r.check(r.shows("PokeDNA's copy is kept." if flips else "PokeDNA's copy too."),
                f"{stem}: the message says what became of the second copy")
        c = r.card()
        r.check(c.read("/Emerald.sav") == sav0, f"{stem}: .sav is unchanged")
        if flips:
            r.check(c.second("Emerald.sav") == [cpath] and c.read(cpath) == copy,
                    f"{stem}: the second copy (the only whole newer save) is still on the card")
        else:
            r.check(c.second("Emerald.sav") == [], f"{stem}: the second copy is removed with the backups")
        r.off()


XFER_EM = "DOWN*2,A,A,DOWN*3,A,UP,UP,R*4,A,DOWN*5,B,A,A"   # box 1 slot 1 -> Bank box 5, save Emerald
XFER_CR = "DOWN,A,UP*3,R*4,A,DOWN*6,A"                      # Crystal: Bank box 5, TO GAME, what won't transfer
MAGNEMITE, CR_BOX = 81, 12                                  # national number; game box 13 (0-based 12)


def bank_has(card: Card, rec: bytes) -> list[str]:
    """Bank files holding this mon (matched by its personality and OT id, the record's first 8 bytes)."""
    return [p for p in card.files if p.startswith("/PokeDNA/bank/") and p.lower().endswith(".box")
            and rec[:8] in card.read(p)]


def t18(r: Run) -> None:
    base = r.new_card("base")
    pristine = Card(base.read_bytes())
    mon = g3_pc_mon(pristine.read("/Emerald.sav"), 0, 0)
    cr0 = pristine.read("/Crystal.sav")
    r.boot(base)
    r.keys(XFER_EM)
    c = r.card()
    r.check(g3_pc_mon(c.read("/Emerald.sav"), 0, 0) == bytes(80) and bool(bank_has(c, mon)),
            "Emerald leg: the Pokemon left the Emerald box and is in the Bank; Emerald saved")
    r.off()

    img = r.copy_card(base, "healthy")
    sav_secs = set(Card(img.read_bytes()).sectors("/Crystal.sav"))
    r.boot(img)
    r.keys(XFER_CR)
    r.record()
    r.keys("A")
    writes = r.writes
    c = r.card()
    idx = step3_index(writes, sav_secs, set(c.sectors(c.second("Crystal.sav", ".rec")[0])))
    want = c.read("/Crystal.sav")
    print(f"INFO 18: healthy run {len(writes)} write calls; Crystal step 3 starts at call {idx} "
          f"(sector {writes[idx][0]}, {writes[idx][1]} sectors); step 3 is {spans(writes, idx, sav_secs)}")
    n0, _ = g2_box(cr0, CR_BOX)
    n1, sp = g2_box(want, CR_BOX)
    r.check(r.shows("SENT TO GAME") and n1 == n0 + 1 and MAGNEMITE in sp,
            f"healthy transfer: in Crystal box 13 ({n0} -> {n1})")
    r.check(not bank_has(c, mon), "healthy transfer: the Bank slot is emptied")
    r.off()

    img = r.copy_card(base, "cut")
    r.boot(img)
    r.keys(XFER_CR)

    def fail(image):
        image.fail_all_writes = True
    r.record(idx, fail)
    r.keys("A")
    print(f"INFO 18: fault = fail_all_writes on from write call {idx}; {r.rig.image.write_fails} calls failed")
    r.shot("f5_transfer", "the Crystal write failed during a transfer")
    r.check(r.shows("SAVE NOT FINISHED", "The transfer may have landed."),
            "SAVE NOT FINISHED with 'The transfer may have landed.'")
    c = r.card()
    r.check(c.read(c.second("Crystal.sav")[0]) == want, "the Crystal second copy is the whole new save")
    ledger = sorted(p for p in c.files if p.startswith("/PokeDNA/xfer/"))
    print(f"INFO 18: at the cut: Crystal.sav {'old' if c.read('/Crystal.sav') == cr0 else 'not old'}; "
          f"Bank holds the mon: {bank_has(c, mon)}; ledger files: {ledger}")
    r.off()

    r.boot(img)
    r.keys(OPEN_CR)
    r.shot("cut_reopen_crystal", "Crystal opened after the cut")
    repaired = r.shows("SAVE REPAIRED")
    if repaired:
        r.keys("A")
    c = r.card()
    now = c.read("/Crystal.sav")
    n2, sp2 = g2_box(now, CR_BOX)
    in_cr = n2 == n0 + 1 and MAGNEMITE in sp2
    r.check(repaired or now == want or now == cr0, f"Crystal opens as a whole save (repair shown: {repaired})")
    r.keys("UP*3,R*4")
    r.shot("cut_bank", "the Bank opened from Crystal after the cut")
    for x in r.log():
        if x.startswith(("xfer:", "gen12:", "gb ")):
            print("INFO 18: log (Crystal):", x)
    r.off()

    r.boot(img)
    r.open("Emerald.sav")
    r.shot("cut_reopen_emerald", "Emerald opened after the cut")
    for x in r.log():
        if x.startswith("xfer:"):
            print("INFO 18: log (Emerald):", x)
    c = r.card()
    em = c.read("/Emerald.sav")
    in_em = g3_pc_mon(em, 0, 0)[:8] == mon[:8]
    bank = bank_has(c, mon)
    print(f"INFO 18: after both opens: in Crystal {in_cr}, in Emerald's box {in_em}, in the Bank {bank}")
    # The route goes through the Bank (Emerald is saved without it, and the Bank slot empties only once Crystal holds
    # it), so a Crystal write that lands nothing leaves the Pokemon in the Bank alone: that is not a loss.
    r.check(in_cr or in_em or bool(bank), "the Pokemon is not lost: in a save or in the Bank")
    r.keys("START,RIGHT,DOWN*7,A")                                 # START menu -> Transfers
    r.shot("cut_transfers", "the Transfers screen after the cut")
    r.check(r.shows("TRANSFER RECORDS", "MAGNEMITE", "Parked: Gen-3 original"),
            "the Transfers screen lists it")
    ledger = sorted(p for p in c.files if p.startswith("/PokeDNA/xfer/") and p.lower().endswith(".pds"))
    r.check(bool(ledger), f"the transfer is still listed: its record is on the card {ledger}")
    r.off()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("test", choices=TESTS + ("all",))
    ap.add_argument("--vehicle", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    if a.test == "all":
        def one(t: str) -> int:
            p = subprocess.run([sys.executable, str(Path(__file__).resolve()), t, "--vehicle", a.vehicle,
                                "--out", a.out], capture_output=True, text=True)
            keep = [x for x in p.stdout.splitlines() if x.startswith(("CHECK", "INFO", "RESULT"))]
            print("\n".join(keep + ([p.stderr[-1500:]] if p.returncode else [])), flush=True)
            return p.returncode
        with ThreadPoolExecutor(max_workers=3) as ex:
            rcs = list(ex.map(one, TESTS))
        print(f"ALL {'ok' if not any(rcs) else 'FAIL'} " + " ".join(f"{t}:{rc}" for t, rc in zip(TESTS, rcs)))
        return 1 if any(rcs) else 0
    r = Run(a, a.test)
    {"15": t15, "16": t16, "17": t17, "18": t18}[a.test](r)
    print(f"RESULT {a.test}: {r.fails} failed")
    return 1 if r.fails else 0


if __name__ == "__main__":
    sys.exit(main())

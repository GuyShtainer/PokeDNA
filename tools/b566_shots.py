#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b566_shots.py -- lane B566-A: ten old GitHub issues measured on v3.2.0 (emulator evidence).

    python3 tools/b566_shots.py --delta pokedna-delta-artless.gba --card CARD.gba --out DIR --only ISSUE [--only ISSUE]
    python3 tools/b566_shots.py --delta ... --out DIR --drive GAME "START,DOWN*3,A,shot:x"

--delta  `make delta-artless NOPLANT=1` (the save is the ROM's own flash; fused Gen-3 ROM).
--card   the shipped artless build with only the card driver swapped (tools/b548c_vsd_vehicle.patch), built in a
         scratch copy; needed for anything that writes files.
Each issue group writes to DIR/i<N>/ and depends on no other group.  Corpus saves are only read.  Frames are game
art: DIR must be under tmp/.

Key script tokens (comma separated): KEY or KEY*n (tap, then settle), A+B (chord), w<N> (run N frames),
shot:<name>, film:<KEY>:<N>:<name> (press KEY and keep every one of the next N frames).
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import b509_retail_proofs as rp  # noqa: E402
import gb_shots  # noqa: E402
import pdna_paths  # noqa: E402

CORPUS = pdna_paths.roms_dir()
SETTLE = 60


def fuse(vehicle: Path, game: str, sav: bytes, work: Path, stem: str | None = None) -> Path:
    """vehicle + save bytes + <game>.gba -> work/<stem>.gba (mGBA writes its .sav beside it)."""
    work.mkdir(parents=True, exist_ok=True)
    stem = stem or game
    sp, mid, out = work / f"{stem}_in.sav", work / f"{stem}_mid.gba", work / f"{stem}.gba"
    sp.write_bytes(sav)
    for stale in (work / f"{stem}.sav", out):
        stale.unlink(missing_ok=True)
    for cmd in ([sys.executable, str(HERE / "fuse_sav.py"), str(vehicle), str(sp), "-o", str(mid)],
                [sys.executable, str(HERE / "fuse_rom.py"), str(mid), str(CORPUS / f"{game}.gba"),
                 "-o", str(out), "--yes"]):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fuse failed: " + (r.stdout + r.stderr)[-600:])
    mid.unlink()
    sp.unlink()
    return out


class Drive:
    """A booted session plus the key-script language of this lane."""

    def __init__(self, image: Path, out: Path, prefix: str = "", card: Path | None = None) -> None:
        out.mkdir(parents=True, exist_ok=True)
        self.out = out
        self.mgba = gb_shots.load_mgba()
        self.s = gb_shots.Session(*self.mgba, image, out, prefix, vsd_img=card)
        self.prefix = prefix

    def frame(self):
        return self.s.screen.to_pil().convert("RGB")

    def save(self, name: str) -> Path:
        p = self.out / f"{self.prefix}{name}.png"
        self.frame().save(p)
        return p

    def film(self, key: str, n: int, name: str) -> list:
        """Press `key` and keep each of the next n frames (the key is down for the first 3)."""
        mask = 0
        for k in key.split("+"):
            mask |= gb_shots.KEY[k] if k != "-" else 0
        frames = []
        self.s.core.set_keys(raw=mask)
        for i in range(n):
            if i == gb_shots.HOLD:
                self.s.core.set_keys(raw=0)
            self.s.run(1)
            frames.append(self.frame())
        self.s.core.set_keys(raw=0)
        d = self.out / f"{self.prefix}{name}"
        d.mkdir(exist_ok=True)
        for i, f in enumerate(frames):
            f.save(d / f"f{i:03d}.png")
        return frames

    def keys(self, spec: str, settle: int = SETTLE) -> None:
        for tok in spec.split(","):
            tok = tok.strip()
            if not tok:
                continue
            if tok.startswith("shot:"):
                self.save(tok[5:])
            elif tok.startswith("film:"):
                _, key, n, name = tok.split(":")
                self.film(key, int(n), name)
            elif tok[0] == "w" and tok[1:].isdigit():
                self.s.run(int(tok[1:]))
            else:
                key, _, n = tok.partition("*")
                for _i in range(int(n or 1)):
                    self.s.tap(*key.split("+"), settle=settle)


BOOT = "w120,A,w200"                       # the boot notice, then the box grid


def sheet(cells, out: Path, cols: int = 4, scale: int = 3) -> None:
    """cells: [(png path or PIL image, caption)] -> one 3x nearest contact sheet."""
    from PIL import Image, ImageDraw
    w, h, cap, pad = 240 * scale, 160 * scale, 16, 4
    rows = (len(cells) + cols - 1) // cols
    img = Image.new("RGB", (cols * (w + pad) + pad, rows * (h + cap + pad) + pad), (50, 50, 50))
    d = ImageDraw.Draw(img)
    for i, (src, text) in enumerate(cells):
        im = src if hasattr(src, "resize") else Image.open(src).convert("RGB")
        x, y = pad + (i % cols) * (w + pad), pad + (i // cols) * (h + cap + pad)
        img.paste(im.resize((w, h), Image.NEAREST), (x, y + cap))
        d.text((x + 2, y + 2), text, fill=(255, 255, 0))
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


GROUPS: dict = {}


# b509_retail_proofs sums only 0xD98 bytes of sector 4; Emerald's is 0xF08 (waldaPhrase sits above 0xD98).
rp.SIZES[4] = 0xF08

# ---- save patching (clean offsets, written out here on purpose) -------------------------------------------------
PC_CHUNK, PC_SID0 = 3968, 5              # PC storage = sectors 5..13
PC_WALLPAPERS = 4 + 14 * 30 * 80 + 14 * 9
WALDA_PATTERN = 0x3D70 + 21              # SaveBlock1.waldaPhrase.patternId


def pc_patch(sav: bytes, edits: dict) -> bytes:
    """{PC storage offset: bytes} written into the active slot, sector checksums fixed."""
    buf, where, touched = bytearray(sav), rp.active_slot(sav), set()
    for off, data in edits.items():
        for i, b in enumerate(data):
            sid = PC_SID0 + (off + i) // PC_CHUNK
            buf[where[sid] * rp.SECT + (off + i) % PC_CHUNK] = b
            touched.add(sid)
    for sid in touched:
        rp.fix_sector(buf, where[sid], sid)
    return bytes(buf)


# ---- issue 1: wallpapers ---------------------------------------------------------------------------------------
# Emerald: retail PC (Oldale Pokemon Center, MOVE POKEMON) against PokeDNA's box grid, on the same patched save.
RETAIL_TO_PC = ("w200,holdUP:40,w30,A,w150,A,w150,A,w150,A,w150,DOWN,A,w300,A,w300,DOWN,DOWN,A,w400,sbox")
BOX0_EMPTY = bytes(30 * 80)


def wp_save(wp: int) -> bytes:
    sav = (CORPUS / "Emerald.sav").read_bytes()
    edits = {0: b"\0", 4: BOX0_EMPTY, PC_WALLPAPERS: bytes([min(wp, 16)])}
    sav = pc_patch(sav, edits)
    if wp >= 16:
        sav = rp.sb1_patch(sav, {WALDA_PATTERN: bytes([wp - 16]), WALDA_PATTERN + 1: b"\x01"})
    return rp.warp_to(sav, 2, 2, 10, 3)


def issue1_compare(out: Path) -> None:
    """retail (x, y) is PokeDNA (x-2, y-4).  Mask: retail rows <42 (title: PokeDNA draws its own name strip), rows
    >=156 (PokeDNA's key footer), columns 80-81 (retail's transparent pixels show the PC screen behind) and the
    cursor shadow box x92..107 y48..56."""
    from PIL import Image, ImageChops, ImageDraw
    ids = sorted(int(p.name[2:4]) for p in (out / "dna").glob("wp??_box.png"))
    for wp in ids:
        r = Image.open(out / "retail" / f"wp{wp:02d}_box.png").convert("RGB").crop((80, 42, 238, 156))
        d = Image.open(out / "dna" / f"wp{wp:02d}_box.png").convert("RGB").crop((78, 38, 236, 152))
        diff = ImageChops.difference(r, d)
        for x0, y0, x1, y1 in ((0, 0, 1, 113), (12, 6, 27, 14)):
            ImageDraw.Draw(diff).rectangle((x0, y0, x1, y1), fill=(0, 0, 0))
        n = sum(1 for px in diff.getdata() if px != (0, 0, 0))
        print(f"wp{wp:02d}: {n} differing pixels of {r.width * r.height}")
    for name, group in (("standard", range(16)), ("walda", range(16, 32))):
        cells = [(out / side / f"wp{wp:02d}_box.png", f"id {wp} {'retail' if side == 'retail' else 'PokeDNA'}")
                 for wp in group if wp in ids for side in ("retail", "dna")]
        if cells:
            sheet(cells, out.parent / "sheets" / f"issue1-{name}.png", cols=4)


def issue1(a, out: Path) -> int:
    out.mkdir(parents=True, exist_ok=True)
    for wp in (a.ids or range(32)):
        sav = wp_save(wp)
        r = rp.Retail(CORPUS / "Emerald.gba", sav, out / "retail", rp.RTC_PIN, f"wp{wp:02d}_")
        r.script(rp.BOOT)
        r.script(RETAIL_TO_PC)
        img = fuse(a.delta.resolve(), "Emerald", sav, out / "img", "wp")
        d = Drive(img, out / "dna", f"wp{wp:02d}_")
        d.keys(BOOT + ",w60,shot:box")
        print("wp", wp, "done", flush=True)
    shutil.rmtree(out / "img")
    issue1_compare(out)
    return 0


GROUPS["1"] = issue1


# ---- film helpers ----------------------------------------------------------------------------------------------
def distinct(frames) -> list:
    """[(frame number, image)] for every frame that differs from the one before it."""
    out, prev = [], None
    for i, f in enumerate(frames):
        b = f.tobytes()
        if b != prev:
            out.append((i, f))
        prev = b
    return out


def strip(films: dict, out: Path, crop=None, cols: int = 5, scale: int = 3) -> None:
    """One sheet of every distinct frame of each film: {name: frames}."""
    from PIL import Image, ImageDraw
    cells = [(f.crop(crop) if crop else f, f"{n} f{i:03d}") for n, fr in films.items() for i, f in distinct(fr)]
    w, h = cells[0][0].width * scale, cells[0][0].height * scale
    rows = (len(cells) + cols - 1) // cols
    img = Image.new("RGB", (cols * (w + 4), rows * (h + 18)), (255, 0, 255))
    d = ImageDraw.Draw(img)
    for i, (f, text) in enumerate(cells):
        x, y = (i % cols) * (w + 4), (i // cols) * (h + 18)
        img.paste(f.resize((w, h), Image.NEAREST), (x, y + 16))
        d.text((x + 2, y + 3), text, fill=(0, 0, 0))
    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)


# ---- issue 2: grab and carry -----------------------------------------------------------------------------------
# Box 1 slot 2 emptied in a copy, so the drop is a plain drop.  SELECT = the orange MOVE hand, A grabs.
def issue2(a, out: Path) -> int:
    sav = pc_patch((CORPUS / "Emerald.sav").read_bytes(), {0: b"\0", 4 + 80: bytes(80)})
    d = Drive(fuse(a.delta.resolve(), "Emerald", sav, out / "img", "carry"), out)
    d.keys(BOOT + ",SEL,w60,shot:start")
    films = {"pick-up": d.film("A", 60, "pickup")}
    d.keys("w40,shot:held")
    films["move"] = d.film("RIGHT", 40, "move")
    d.keys("w40,shot:moved")
    films["drop"] = d.film("A", 60, "drop")
    d.keys("w60,shot:dropped")
    for n, fr in films.items():
        strip({n: fr}, out.parent / "sheets" / f"issue2-{n}.png")
        strip({n: fr}, out.parent / "sheets" / f"issue2-{n}-hand.png", crop=(78, 12, 150, 72), scale=4)
        print(n, "distinct frames at", [i for i, _ in distinct(fr)])
    shutil.rmtree(out / "img")
    # the retail reference: the same mon on the same save, held in Emerald's own PC
    r = rp.Retail(CORPUS / "Emerald.gba", rp.warp_to(sav, 2, 2, 10, 3), out / "retail", rp.RTC_PIN, "mag_")
    r.script(rp.BOOT)
    r.script(RETAIL_TO_PC)
    r.script("w60,A,w90,smenu,A,w120,sheld")
    from PIL import Image
    a_ = Image.open(out / "held.png").crop((80, 14, 120, 74))
    b_ = Image.open(out / "retail" / "mag_held.png").crop((82, 14, 122, 74))
    sheet([(out / "held.png", "PokeDNA held"), (out / "retail" / "mag_held.png", "retail held")],
          out.parent / "sheets" / "issue2-held.png", cols=2)
    pair = Image.new("RGB", (90, 60), (255, 0, 255))
    pair.paste(a_, (0, 0))
    pair.paste(b_, (50, 0))
    pair.resize((720, 480), Image.NEAREST).save(out.parent / "sheets" / "issue2-fist-zoom.png")
    return 0


GROUPS["2"] = issue2


# ---- issue 3: flicker ------------------------------------------------------------------------------------------
# screen: (keys from the box grid to the screen, the one key whose next 30 frames are all kept).  A cursor move or a
# value change on each screen; the card-only screens (file list) are in issue 3f.
SUM = "A,A,w90"
MENU = "START,w40,"
FLICK = {
    "summary-next-card": (SUM, "RIGHT"), "summary-next-mon": (SUM, "DOWN"), "summary-iv-row": (SUM + ",RIGHT*2,w40,A,w40", "DOWN"),
    "start-menu": ("START,w40", "DOWN"), "start-menu-column": ("START,w40", "RIGHT"),
    "trainer-card": (MENU + "DOWN*3,A,w90", "DOWN"), "trainer-flip": (MENU + "DOWN*3,A,w90", "R"),
    "counters-row": (MENU + "DOWN*8,A,w90", "DOWN"), "counters-to-flags": (MENU + "DOWN*8,A,w90", "R"),
    "flags-row": (MENU + "DOWN*8,A,w90,R,w60", "DOWN"), "keyboard-cursor": (MENU + "DOWN*8,A,w90,A,w90", "RIGHT"),
    "keyboard-insert": (MENU + "DOWN*8,A,w90,A,w90", "A"),
    "box-cursor": ("", "RIGHT"), "box-next": ("", "R"), "box-carry-move": ("SEL,w40,A,w90", "RIGHT"),
    "bag-row": (MENU + "DOWN*7,A,w40,A,w90", "DOWN"), "bag-pocket": (MENU + "DOWN*7,A,w40,A,w90", "RIGHT"),
    "dex-cursor": (MENU + "DOWN*6,A,w120", "RIGHT"), "dex-scroll": (MENU + "DOWN*6,A,w120,DOWN*2,w40", "DOWN"),
    "bases-list": (MENU + "DOWN*9,A,w90", "DOWN"), "bases-detail": (MENU + "DOWN*9,A,w90,DOWN,A,w90", "DOWN"),
    "map-lists": (MENU + "RIGHT,DOWN*5,A,w90,A,w120,START,w1500", "RIGHT"),
    "map-lists-row": (MENU + "RIGHT,DOWN*5,A,w90,A,w120,START,w1500,RIGHT,w900", "DOWN"),
    "map-pan": (MENU + "RIGHT,DOWN*5,A,w90,A,w120", "RIGHT"),
    "settings-row": (MENU + "RIGHT,DOWN*9,A,w90", "DOWN"), "settings-value": (MENU + "RIGHT,DOWN*9,A,w90", "A"),
    "records-page": (MENU + "RIGHT,DOWN,A,w90", "R"),
}


def card_run(a, out: Path, name: str = "card"):
    """A tools/b559_vsd.py Run (FAT card image, waits for the card to go quiet) on --card."""
    import b559_vsd as bv
    return bv.Run(argparse.Namespace(vehicle=a.card, out=out), name)


# The card file list: (keys after boot, the filmed key).  "DOWN*2" is Emerald.sav.
CARD_FLICK = {
    "files-cursor": ("", "DOWN"), "files-menu-open": ("DOWN*2", "START"), "files-menu-cursor": ("DOWN*2,START", "DOWN"),
    "files-sort": ("", "SEL"),
}


def issue3_card(a, out: Path) -> None:
    r = card_run(a, out)
    card = r.new_card("flick")
    for name, (setup, key) in CARD_FLICK.items():
        if a.screen and name not in a.screen:
            continue
        r.boot(r.copy_card(card, "run"))
        if setup:
            r.keys(setup)
        r.rig.s.run(90)
        d = Drive.__new__(Drive)
        d.s, d.out, d.prefix = r.rig.s, out, ""
        before = d.frame()
        frames = [before] + d.film(key, 200 if name == "files-sort" else 30, name)   # sort saves the config first
        strip({name: frames}, out.parent / "sheets" / f"issue3-{name}.png", cols=4, scale=2)
        print(f"{name}: changed at frames", [i - 1 for i, _ in distinct(frames)][1:], flush=True)
    for p in out.glob("card/*.img"):
        p.unlink()


def issue3(a, out: Path) -> int:
    if a.card:
        issue3_card(a, out)
    if a.screen and all(n in CARD_FLICK for n in a.screen):
        return 0
    img = fuse(a.delta.resolve(), "Emerald", (CORPUS / "Emerald.sav").read_bytes(), out / "img", "f")
    for name, (setup, key) in FLICK.items():
        if a.screen and name not in a.screen:
            continue
        (out / "img" / "f.sav").unlink(missing_ok=True)
        run = img
        if name.startswith("map-lists"):     # this save stands in a Secret Base (empty lists): show Route 104 instead
            run = fuse(a.delta.resolve(), "Emerald", rp.show_at((CORPUS / "Emerald.sav").read_bytes(), 0, 19, 20, 20),
                       out / "img", "town")
            (out / "img" / "town.sav").unlink(missing_ok=True)
        d = Drive(run, out)
        d.keys(BOOT + "," + setup + ",w40")
        before = d.frame()
        frames = [before] + d.film(key, 30, name)
        strip({name: frames}, out.parent / "sheets" / f"issue3-{name}.png", cols=4, scale=2)
        print(f"{name}: changed at frames", [i - 1 for i, _ in distinct(frames)][1:], flush=True)
    shutil.rmtree(out / "img")
    return 0


GROUPS["3"] = issue3


# ---- issue 8: Secret Bases -----------------------------------------------------------------------------------
BASES = MENU + "DOWN*9,A,w90"
SB_BASE, SB_SIZE, SB_PARTY_OFF = 0x1A9C, 160, 0x34     # Emerald (source/gen3_save.h, gen3_secretbase.h)


def sb_records(sav: bytes) -> list:
    """(slot, class byte record) of the 20 base records in the save's active slot."""
    lg = rp.logical(sav)
    sb1 = b"".join(lg[i] for i in (1, 2, 3, 4))
    return [(i, sb1[SB_BASE + i * SB_SIZE:SB_BASE + (i + 1) * SB_SIZE]) for i in range(20)]


def issue8(a, out: Path) -> int:
    sav0 = (CORPUS / "Emerald.sav").read_bytes()
    img = fuse(a.delta.resolve(), "Emerald", sav0, out / "img", "f")

    def fresh():
        (out / "img" / "f.sav").unlink(missing_ok=True)
        return Drive(img, out)

    fresh().keys(f"{BOOT},{BASES},shot:list,A,w90,shot:own,B,w40,DOWN,A,w90,shot:friend,SEL,w60,shot:owner-look,B,w40,"
                 "A,w120,shot:mon-view,RIGHT,w60,shot:mon-skills")
    fresh().keys(f"{BOOT},{BASES},DOWN,SEL,w60,shot:clear-ask,B,w40,shot:after-cancel")
    fresh().keys(f"{BOOT},{MENU}DOWN*7,A,w40,DOWN,A,w90,shot:decor,A,w60,shot:decor-desk,A,w60,shot:decor-actions,"
                 "DOWN*2,A,w60,shot:decor-putaway")
    names = ["list", "own", "friend", "owner-look", "mon-view", "mon-skills", "clear-ask", "after-cancel", "decor",
             "decor-desk", "decor-actions", "decor-putaway"]
    sheet([(out / f"{n}.png", n) for n in names], out.parent / "sheets" / "issue8.png")
    shutil.rmtree(out / "img")
    bad = 0
    if a.card:
        import perf_vsd as pv
        r = card_run(a, out)
        card = out / "card" / "sb.img"
        card.parent.mkdir(parents=True, exist_ok=True)
        pv.build_img(r.gs._vsd_img_bin(), card, {
            "/Emerald.sav": sav0, "/Emerald.gba": (CORPUS / "Emerald.gba").read_bytes(),
            "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nromask=1\nanim=0\nicdecl=1\n"})
        r.boot(card)
        r.keys("DOWN,A")                                 # the picker: PokeDNA/, Emerald.sav
        r.keys("START,DOWN*9,A,DOWN,A")
        r.shot("card-friend", "friend base before")
        r.keys("A,RIGHT,A,LEFT")                         # mon 1: SKILLS card, edit mode, Level one down
        r.shot("card-edit", "level changed")
        r.keys("B,B")
        r.shot("card-ask", "save question")
        r.keys("A")
        r.shot("card-after", "back after the write")
        r.keys("B,B")
        r.shot("card-left", "back on the boxes")
        r.keys("B")                                      # leaving the save: the staged write is offered
        r.shot("card-exit-ask", "leaving the save")
        r.keys("A")
        r.shot("card-written", "after the save")
        sav1 = r.card().read("/Emerald.sav")
        (out / "Emerald.after.sav").write_bytes(sav1)
        r.off()                                          # flush the card: power off / on, the edit must still be there
        r.boot(card)
        r.keys("DOWN,A,START,DOWN*9,A,DOWN,A")
        r.shot("card-reread", "after a power cycle")
        diffs = [(s, i, o, n) for (s, old), (_s, new) in zip(sb_records(sav0), sb_records(sav1))
                 for i, (o, n) in enumerate(zip(old, new)) if o != n]
        for s, i, o, n in diffs:
            print(f"base slot {s} record+0x{i:02X}: {o} -> {n}")
        print("changed bytes in the 20 base records:", len(diffs))
        lv = [(s, i) for s, i, o, n in diffs if i == SB_PARTY_OFF + 96 and (o, n) == (100, 99)]
        print("CHECK", "ok" if lv and len(diffs) == 1 else "FAIL", "one friend level byte 100 -> 99")
        bad = 0 if lv and len(diffs) == 1 else 1
        card.unlink()
    return bad


GROUPS["8"] = issue8


# ---- issues 10, 11, 12: the summary ----------------------------------------------------------------------------
PERMS = ("GAEM GAME GEAM GEMA GMAE GMEA AGEM AGME AEGM AEMG AMGE AMEG EGAM EGMA EAGM EAMG EMGA EMAG MGAE MGEA "
         "MAGE MAEG MEGA MEAG").split()


def long_mon_save(sav: bytes) -> bytes:
    """Box 1 slot 1 made the widest case: 10-letter nickname, 7-letter OT, long item, moves and met place, all EVs
    and contest values at maximum.  The record stays a valid one (checksum recomputed)."""
    import struct
    lg = rp.logical(sav)
    pc = b"".join(lg[i][:3968] for i in range(5, 14))
    r = bytearray(pc[4:84])
    pid, ot = struct.unpack_from("<II", r, 0)
    d = bytearray(b"".join(struct.pack("<I", x ^ pid ^ ot) for x in struct.unpack_from("<12I", r, 32)))
    g, at, ev, mi = (PERMS[pid % 24].index(c) * 12 for c in "GAEM")
    struct.pack_into("<H", d, g + 2, 188)                              # SILVERPOWDER
    struct.pack_into("<4H4B", d, at, 9, 120, 225, 245, 15, 5, 20, 5)   # THUNDERPUNCH SELFDESTRUCT DRAGONBREATH EXTREMESPEED
    d[ev:ev + 12] = bytes([85] * 6 + [255] * 6)
    d[mi + 1] = 69                                                     # UNDERWATER SEAFLOOR CAVERN
    r[8:18] = bytes([0xD1] * 10)                                       # "WWWWWWWWWW"
    r[20:27] = bytes([0xD1] * 7)
    struct.pack_into("<H", r, 28, sum(struct.unpack("<24H", d)) & 0xFFFF)
    r[32:] = b"".join(struct.pack("<I", x ^ pid ^ ot) for x in struct.unpack("<12I", bytes(d)))
    return pc_patch(sav, {4: bytes(r)})


def session(a, out: Path, game: str, sav: bytes, stem: str):
    """-> a function that boots `sav` fresh (same fused image)."""
    img = fuse(a.delta.resolve(), game, sav, out / "img", stem)

    def fresh():
        (out / "img" / f"{stem}.sav").unlink(missing_ok=True)
        d = Drive(img, out)
        d.keys(BOOT)
        return d
    return fresh


def issue10(a, out: Path) -> int:
    sav = (CORPUS / "Emerald.sav").read_bytes()
    for tag, data in (("long", long_mon_save(sav)), ("real", sav)):
        d = session(a, out, "Emerald", data, tag)()
        d.keys("A,A,w150")
        for card in range(9):
            d.save(f"{tag}-card{card}")
            d.keys("RIGHT,w90")
        sheet([(out / f"{tag}-card{c}.png", f"{tag} card {c + 1}/9") for c in range(9)],
              out.parent / "sheets" / f"issue10-{tag}.png", cols=3)
    shutil.rmtree(out / "img")
    return 0


GROUPS["10"] = issue10


SPRITE_BOX = (12, 14, 80, 78)          # the summary's portrait frame


def first_mon(sav: bytes) -> int:
    """First occupied slot of box 1, the box the tool opens on (PC sections 5..13; an empty slot is all zero)."""
    lg = rp.logical(sav)
    pc = b"".join(lg[i][:3968] for i in range(5, 14))
    return next(s for s in range(30) if any(pc[4 + s * 80:][:80]))


def issue11(a, out: Path) -> int:
    """Box 1 slots 1..3 (Emerald motion families 9 wobble, 0 squish, 2 shake): every frame from opening the
    summary; Ruby and FireRed: the first occupied slot."""
    from PIL import Image
    for game, slots in (("Emerald", (0, 1, 2)), ("Ruby", None), ("FireRed", None)):
        slots = slots or (first_mon((CORPUS / f"{game}.sav").read_bytes()),)
        fresh = session(a, out, game, (CORPUS / f"{game}.sav").read_bytes(), game)
        for slot in slots:
            name = f"{game}-slot{slot + 1}"
            d = fresh()
            if slot:
                d.keys(",".join([f"DOWN*{slot // 6}"] * (slot >= 6) + [f"RIGHT*{slot % 6}"] * (slot % 6 > 0)))
            d.keys("A")                               # the mon menu; VIEW is on the cursor
            frames = d.film("A", 240, name)
            crops = [f.crop(SPRITE_BOX) for f in frames]
            poses = []
            for i, c in enumerate(crops):
                if not poses or c.tobytes() != crops[i - 1].tobytes():
                    poses.append(i)
            late = len({c.tobytes() for c in crops[150:]})
            print(f"{name}: portrait changes at {len(poses)} of 240 frames; distinct poses after frame 150: {late}")
            picks = [poses[min(len(poses) - 1, round(k * (len(poses) - 1) / 11))] for k in range(12)]
            strip_img = Image.new("RGB", (12 * 68 * 3 + 44, 64 * 3), (255, 0, 255))
            for k, i in enumerate(picks):
                strip_img.paste(crops[i].resize((204, 192), Image.NEAREST), (k * 208, 0))
            strip_img.save(out / f"{name}-poses.png")
    rows = sorted(out.glob("*-poses.png"))
    from PIL import ImageDraw
    img = Image.new("RGB", (12 * 68 * 3 + 44, len(rows) * 210), (50, 50, 50))
    dr = ImageDraw.Draw(img)
    for i, p in enumerate(rows):
        dr.text((2, i * 210 + 2), p.stem, fill=(255, 255, 0))
        img.paste(Image.open(p), (0, i * 210 + 16))
    img.save(out.parent / "sheets" / "issue11.png")
    shutil.rmtree(out / "img")
    return 0


GROUPS["11"] = issue11


def issue12(a, out: Path) -> int:
    """Box 1 slot 5 (normal) and slot 10 (shiny) are the same species; SELECT flips front/back."""
    fresh = session(a, out, "Emerald", (CORPUS / "Emerald.sav").read_bytes(), "f")
    for tag, route in (("normal", "RIGHT*4"), ("shiny", "DOWN,RIGHT*3")):
        d = fresh()
        d.keys(f"{route},A,A,w150,shot:{tag}-front,SEL,w150,shot:{tag}-back,SEL,w150,shot:{tag}-front-again,SEL,w30,"
               f"DOWN,w150,shot:{tag}-next-mon")
    names = [f"{t}-{n}" for t in ("normal", "shiny") for n in ("front", "back", "front-again", "next-mon")]
    sheet([(out / f"{n}.png", n) for n in names], out.parent / "sheets" / "issue12.png")
    shutil.rmtree(out / "img")
    return 0


GROUPS["12"] = issue12


def card_listing(c) -> dict:
    """Every file on the card but the two games, their saves' ROMs and the config, with its size."""
    return {p: c.files[p][0] for p in sorted(c.files) if not p.lower().endswith((".gba", ".gbc", ".cfg"))
            and not p.startswith("/Crystal")}


def show_files(tag: str, c) -> None:
    print(f"  files [{tag}]: " + "; ".join(f"{p} {n}" for p, n in card_listing(c).items()), flush=True)


SETTINGS = "START,RIGHT,DOWN*9,A"


def issue14(a, out: Path) -> int:
    """One card per Backups mode: two box releases (two saves), the card listed after each, then Clear backups."""
    r = card_run(a, out)
    fails = []

    def check(ok: bool, what: str) -> None:
        print(f"CHECK {'ok' if ok else 'FAIL'}: {what}", flush=True)
        fails.extend([] if ok else [what])

    cells = []
    modes = () if a.screen == ["later"] else ("new-each-save", "one-rolling", "skip")
    for mode, name in enumerate(modes):
        img = r.new_card(name, bak=mode)
        r.boot(img)
        r.keys("DOWN*2,A," + SETTINGS)
        r.shot(f"{name}-setting", "the Backups row")
        r.keys("B")
        states = [r.card().read("/Emerald.sav")]
        for n, move in ((1, ""), (2, "RIGHT,")):
            r.keys(move + "A,DOWN*8,A,A")
            r.shot(f"{name}-save{n}", "after the release")
            r.keys("A")
            c = r.card()
            states.append(c.read("/Emerald.sav"))
            show_files(f"{name} save {n}", c)
        baks = {p: c.read(p) for p in c.files if p.startswith("/Emerald.sav.bak")}
        print("  backups:", {p: next((f"= .sav before save {i + 1}" for i, v in enumerate(states[:2]) if v == b),
                                    "other bytes") for p, b in baks.items()}, flush=True)
        check(states[0] != states[1] != states[2], f"{name}: both saves changed .sav")
        want = {0: [("/Emerald.sav.bak", 0), ("/Emerald.sav.bak1", 1)], 1: [("/Emerald.sav.bak", 1)], 2: []}[mode]
        check(sorted(baks) == [p for p, _ in want] and all(baks[p] == states[i] for p, i in want),
              f"{name}: backup files are exactly {want}")
        second = {p: c.read(p) for p in c.files if p.startswith("/PokeDNA/second/")}
        r.keys(SETTINGS + ",DOWN*8,A")
        r.shot(f"{name}-clear-ask", "Clear backups question")
        r.keys("A")
        r.shot(f"{name}-clear-done", "after the yes")
        r.keys("A")
        c = r.card()
        show_files(f"{name} after Clear backups", c)
        check(not [p for p in c.files if ".bak" in p.lower()], f"{name}: no .bak left")
        check(c.read("/Emerald.sav") == states[2], f"{name}: live .sav unchanged by Clear backups")
        print("  second copy files before clear:", sorted(second), flush=True)
        kept = {p: c.read(p) == v for p, v in second.items() if p in c.files}
        print("  second copy files after clear (True = unchanged; {} = all removed):", kept, flush=True)
        if mode == 0:
            r.keys("UP*8,A")
            r.shot("toggle-after", "Backups row after one A")
            r.keys("B")
            r.off()
            r.boot(img)
            cfg = r.card().read("/PokeDNA/config.cfg").decode("latin1")
            print("  config after one A on the Backups row:", [x for x in cfg.split() if x.startswith("bak=")])
        r.off()
        cells += [(r.out / f"{name}-{t}.png", f"{name} {t}") for t in ("setting", "save2", "clear-ask", "clear-done")]
        img.unlink()
    # Clear backups in a session that has not written the save: the second copy goes too while the .sav is whole.
    img = r.new_card("later", bak=0)
    r.boot(img)
    r.keys("DOWN*2,A,A,DOWN*8,A,A,A")                # one release, saved
    r.off()
    r.boot(img)
    r.keys("DOWN*2,A")
    c = r.card()
    live = c.read("/Emerald.sav")
    second = {p: c.read(p) for p in c.files if p.startswith("/PokeDNA/second/")}
    print("  second copy files before clear:", sorted(second), flush=True)
    r.keys(SETTINGS + ",DOWN*8,A,A")
    r.shot("later-clear-done", "Clear backups after a power cycle")
    c = r.card()
    show_files("after a power cycle, then Clear backups", c)
    check(not [p for p in c.files if ".bak" in p.lower()], "later: no .bak left")
    check(c.read("/Emerald.sav") == live, "later: live .sav unchanged")
    check(len(second) == 2 and not [p for p in second if p in c.files],
          "later: PokeDNA's second copy and .rec are removed too (the screen says so), live .sav being whole")
    r.off()
    cells.append((r.out / "later-clear-done.png", "later session: clear done"))
    img.unlink()
    sheet(cells, out.parent / "sheets" / f"issue14{'-later' if not modes else ''}.png", cols=4, scale=2)
    return 1 if fails else 0


GROUPS["14"] = issue14


HISTORY = "START,RIGHT,DOWN*8,A"
RELEASE = "A,DOWN*8,A,A,A"      # box cell: RELEASE, yes (written at once), dismiss SAVED


def issue15(a, out: Path) -> int:
    """File menu on a card image: duplicate, rename to a taken name, rename, save under the new name, delete backups.
    Each step starts from a power cycle; the card is listed after each."""
    r = card_run(a, out)
    fails = []
    shots = []

    def check(ok: bool, what: str) -> None:
        print(f"CHECK {'ok' if ok else 'FAIL'}: {what}", flush=True)
        fails.extend([] if ok else [what])

    img = r.new_card("ops", bak=0)

    def boot() -> None:
        if r.rig:
            r.off()
        r.boot(img)

    def shot(name: str, caption: str) -> None:
        r.shot(name, caption)
        shots.append((r.out / f"{name}.png", name))

    def state(tag: str) -> dict:
        c = r.card()
        files = {p: c.read(p) for p in card_listing(c) if "log" not in p and "gbart" not in p and "gbicon" not in p}
        journal = sorted({p.split("/")[3] for p in files if p.startswith("/PokeDNA/journal/") and p.count("/") > 3}
                         - {"r"})
        print(f"  [{tag}] saves: {sorted(p for p in files if p.count('/') == 1)}")
        print(f"  [{tag}] second: {sorted(p[16:] for p in files if p.startswith('/PokeDNA/second/'))}")
        print(f"  [{tag}] journal dirs: {journal}  other journal: "
              f"{sorted(p for p in files if p.startswith('/PokeDNA/journal/r/'))}", flush=True)
        return files

    def picker() -> list:
        return sorted((p[1:] for p in r.card().files if p.count("/") == 1 and ".sav" in p.lower()), key=str.lower)

    def on(name: str) -> str:
        return f"DOWN*{1 + picker().index(name)}"

    def file_menu(name: str, row: int) -> None:
        r.keys(f"{on(name)},START,A" + (f",DOWN*{row}" if row else ""))

    boot()
    r.keys("DOWN*2,A," + RELEASE)
    boot()
    boot()
    r.keys("DOWN*2,A," + HISTORY)
    shot("orig-history", "History of the original after its one save (control)")
    s0 = state("start: one save made and its history viewed")
    boot()
    file_menu("Emerald.sav", 0)
    r.keys("A")
    shot("dup-done", "Duplicate")
    s1 = state("after Duplicate")
    check(s1.get("/Emerald copy.sav") == s0["/Emerald.sav"] == s1["/Emerald.sav"], "duplicate is byte-equal, original unchanged")
    check({p for p in s1} - {p for p in s0} == {"/Emerald copy.sav"}, "Duplicate adds only the copy (no .bak, record, journal)")

    boot()
    file_menu("Emerald copy.sav", 1)
    r.keys("A")
    r.keys("L*4,B*5")                                   # "Emerald copy.sav" -> "Emerald.sav"
    shot("rename-taken-typed", "the taken name typed")
    r.keys("START")
    shot("rename-taken", "Rename to a taken name")
    s2 = state("after rename to a taken name")
    check(s2 == s1, "rename to a taken name changes no file")

    boot()
    r.keys(on("Emerald copy.sav") + ",A")
    r.keys(HISTORY)
    shot("copy-history", "History of the duplicate, before any edit of it")

    boot()
    file_menu("Emerald.sav", 1)
    r.keys("A")
    r.keys("L*4,A")                                     # "Emerald.sav" -> "Emerald1.sav"
    r.keys("START")
    shot("rename-done", "Rename")
    s3 = state("after Rename Emerald.sav -> Emerald1.sav")
    check(s3.get("/Emerald1.sav") == s0["/Emerald.sav"] and "/Emerald.sav" not in s3, "renamed file is byte-equal")
    check(all(s3[p] == v for p, v in s2.items() if p != "/Emerald.sav"), "rename leaves .bak, second copy, .rec, journal as they were")

    boot()
    r.keys(on("Emerald1.sav") + ",A")
    shot("renamed-open", "the renamed save opened")
    r.keys(HISTORY)
    shot("renamed-history", "History of the renamed save")
    boot()
    r.keys(on("Emerald1.sav") + ",A,RIGHT," + RELEASE)
    s4 = state("after one save of Emerald1.sav")
    boot()
    r.keys(on("Emerald1.sav") + ",A," + HISTORY)
    shot("renamed-history-after-save", "History of the renamed save after its own save")

    boot()
    file_menu("Emerald1.sav", 2)
    r.keys("A")
    shot("delbak-ask", "Delete backups question")
    r.keys("A")
    shot("delbak-done", "Delete backups")
    s5 = state("after Delete backups on Emerald1.sav")
    gone = sorted(set(s4) - set(s5))
    print("  removed:", gone)
    check(gone and all(p.startswith("/Emerald1.sav.bak") for p in gone) and s5["/Emerald1.sav"] == s4["/Emerald1.sav"],
          "only Emerald1.sav's backups removed, live file unchanged")
    r.off()
    sheet(shots, out.parent / "sheets" / "issue15.png", cols=3, scale=2)
    img.unlink()
    return 1 if fails else 0


GROUPS["15"] = issue15


def box_records(sav: bytes) -> list:
    """The 420 PC records of the newer slot."""
    import b559_vsd as bv
    return [bv.g3_pc_mon(sav, b, sl) for b in range(14) for sl in range(30)]


def issue16(a, out: Path) -> int:
    """One card: MOVE a Ruby box mon into the Bank and save; power cycle; open FireRed and send it to the game."""
    import perf_vsd as pv
    r = card_run(a, out)
    fails = []
    shots = []

    def check(ok: bool, what: str) -> None:
        print(f"CHECK {'ok' if ok else 'FAIL'}: {what}", flush=True)
        fails.extend([] if ok else [what])

    def step(keys: str, name: str) -> None:
        r.keys(keys)
        r.shot(name, keys)
        shots.append((r.out / f"{name}.png", name))

    def cells() -> list:
        c = r.card()
        if "/PokeDNA/bank/box00.box" not in c.files:
            return []
        box = c.read("/PokeDNA/bank/box00.box")
        return [box[i * 80:80 + i * 80] for i in range(30)]   # 2400 bytes, no header

    img = r.out / "xfer.img"
    files = {f"/{g}.sav": (CORPUS / f"{g}.sav").read_bytes() for g in ("Ruby", "FireRed")}
    files["/Emerald.gba"] = (r.roms / "Emerald.gba").read_bytes()
    files["/PokeDNA/config.cfg"] = b"romem=/Emerald.gba\nromask=1\nanim=0\nicdecl=1\nbak=0\n"
    pv.build_img(r.gs._vsd_img_bin(), img, files)
    ruby0, fire0 = files["/Ruby.sav"], files["/FireRed.sav"]
    rec = box_records(ruby0)[1]                       # box 1 slot 2

    r.boot(img)
    step("DOWN*2,A,RIGHT", "ruby-pick")
    step("A,DOWN*3,A", "ruby-move")
    step("UP,UP,UP", "ruby-bank-tab")
    step("DOWN,A", "ruby-drop")
    step("B", "ruby-leave-bank")
    step("B", "ruby-ask")
    step("A", "ruby-saved")
    step("A", "ruby-after")
    c = r.card()
    ruby1 = c.read("/Ruby.sav")
    where = [i for i, v in enumerate(cells()) if v == rec]
    check(len(where) == 1, f"the Ruby record (80 bytes) is in Bank box 1, cell(s) {where}")
    check(box_records(ruby1)[1] == bytes(80), "Ruby.sav: box 1 slot 2 is empty after the save")
    check(box_records(ruby1)[2:] == box_records(ruby0)[2:] and box_records(ruby1)[0] == box_records(ruby0)[0],
          "Ruby.sav: every other PC record unchanged")
    if not where:
        sheet(shots, out.parent / "sheets" / "issue16.png", cols=4, scale=2)
        return 1
    slot = where[0]
    r.off()

    r.boot(img)
    step("DOWN,A", "fire-open")
    step("START,DOWN,A", "fire-bank")
    route = ",".join([f"DOWN*{slot // 6}"] * (slot >= 6) + [f"RIGHT*{slot % 6}"] * (slot % 6 > 0))
    if route:
        step(route, "fire-cursor")
    step("A", "fire-menu")
    step("DOWN*6,A", "fire-togame")
    step("A", "fire-confirm")
    step("B", "fire-back")
    step("B", "fire-ask")
    c = r.card()
    fire1 = c.read("/FireRed.sav")
    landed = [(i // 30 + 1, i % 30 + 1) for i, v in enumerate(box_records(fire1)) if v == rec]
    check(len(landed) == 1, f"FireRed.sav holds the identical 80-byte record at (box, slot) {landed}")
    changed = [i for i, (x, y) in enumerate(zip(box_records(fire0), box_records(fire1))) if x != y]
    check(len(changed) == 1, f"FireRed.sav: exactly one PC record changed ({changed})")
    check(cells()[slot] == rec, "the Bank keeps its copy (TO GAME copies, pdna_main.c app_inject_to_game)")
    check(c.read("/Ruby.sav") == ruby1, "Ruby.sav untouched by the FireRed leg")
    r.off()
    r.boot(img)
    r.shot("fire-reboot", "power cycle")
    shots.append((r.out / "fire-reboot.png", "fire-reboot"))
    step("DOWN,A", "fire-reopen")
    if landed == [(1, 1)]:
        step("A", "fire-reopen-menu")
        step("A", "fire-reopen-summary")
    r.off()
    sheet(shots, out.parent / "sheets" / "issue16.png", cols=4, scale=2)
    img.unlink()
    return 1 if fails else 0


GROUPS["16"] = issue16


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--delta", type=Path, required=True)
    ap.add_argument("--card", type=Path)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--only", action="append", default=[])
    ap.add_argument("--ids", type=int, nargs="*", help="issue 1: wallpaper ids")
    ap.add_argument("--screen", nargs="*", help="issue 3: only these screens")
    ap.add_argument("--drive", nargs=2, metavar=("GAME", "KEYS"))
    a = ap.parse_args(argv)
    if a.drive:
        game, spec = a.drive
        work = a.out / "drive"
        img = work / f"{game}.gba"
        if not img.exists():
            img = fuse(a.delta.resolve(), game, (CORPUS / f"{game}.sav").read_bytes(), work)
        (work / f"{game}.sav").unlink(missing_ok=True)
        Drive(img, work).keys(BOOT + "," + spec)
        return 0
    bad = 0
    for name in a.only:
        bad += GROUPS[name](a, a.out.resolve() / f"i{name}") or 0
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

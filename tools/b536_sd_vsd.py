#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b536_sd_vsd.py -- B536 lane b536-sd: cart rows GBROM-1/2 and ZD-1 (b)-(d) proven on the virtual SD.

Vehicle: delta-artless + tools/perf_vsd/regsd_vehicle.patch (EMU_REGSD; committed, `git apply` it on a clean tree; tests/host_regsd_patch_test.py keeps it applying)
under the VSD harness (a real FAT16 image served to the unchanged app code).

  yellow   GBROM-1: Settings > Game ROM > Gen 1 ROM > Yellow.gb registers to the end (no abort, per-pass log lines)
  crystal  GBROM-2: Settings > Game ROM > Gen 2 ROM > Crystal.gbc registers to the end (same checks)
  zd1c     ZD-1 (c): a bad ledger .tmp in the way of a Bank -> Game Boy drop is set aside as .tmp.bad
  zd1b     ZD-1 (b): a truncated Bank box file reads UNREAD ("Bank unread"), not LOST (control: an empty valid box)
  zd1d     ZD-1 (d): with writes refused, an orphan ledger .tmp still shows as the GB ORIGINAL

usage: b536_sd_vsd.py {yellow|crystal|zd1c|zd1b|zd1d} --vehicle X.gba --elf X.elf [--out DIR]
Every check is a line `CHECK ok|FAIL <what>`; PNGs land in --out. Exit 0 only when every check holds.
Only the wall-clock stopwatch (real SD KB/s) stays with the cart: the VSD counts reads, not milliseconds."""
from __future__ import annotations

import atexit
import shutil
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_claims                 # noqa: E402
import gb_shots as gs            # noqa: E402
import perf_parity as pp         # noqa: E402
import perf_vsd as pv            # noqa: E402
import pdna_paths                # noqa: E402

BIG = gs.BIG_SETTLE
FAILS: list[str] = []


def check(ok: bool, what: str) -> None:
    print(("CHECK ok   " if ok else "CHECK FAIL ") + what)
    if not ok:
        FAILS.append(what)


class Env:
    """The booted core, the log capture and the card builder shared by every scenario."""

    def __init__(self, args):
        self.out = Path(args.out)
        self.out.mkdir(parents=True, exist_ok=True)
        self.work = Path(tempfile.mkdtemp(prefix="b536_"))
        atexit.register(shutil.rmtree, self.work, ignore_errors=True)   # ~130 MB of card images per run
        self.roms = pdna_paths.roms_dir()
        self.core, self.imod, self.lines = pp.load_mgba_capturing(str(pdna_paths.rec2mp4_vendor()))
        self.vbin = gs._vsd_img_bin()
        self.syms = pv.nm_syms(Path(args.elf), ("perf_sd", "emu_fr", "emu_fb", "emu_fs", "g_pc"))
        self.vehicle = args.vehicle
        self.fused = self.work / "f.gba"
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_sav.py"), args.vehicle,
                            str(self.roms / "Emerald.sav"), "-o", str(self.fused)], capture_output=True, text=True)
        if r.returncode:
            sys.exit("fuse_sav failed " + r.stderr[-300:])

    def fuse_damaged(self) -> Path:
        """Emerald.sav with the NEWER slot's trainer/bag sector (id 1) corrupted: the app then shows the intact older copy
        read-only ('Game loads the damaged copy'), so app_can_edit() is false for the whole session."""
        import struct
        sav = bytearray((self.roms / "Emerald.sav").read_bytes())
        cnt = [struct.unpack("<I", sav[sl * 0xE000 + 0xFFC:sl * 0xE000 + 0x1000])[0] for sl in (0, 1)]
        newer = 0 if cnt[0] >= cnt[1] else 1
        hit = None
        for sec in range(14):
            o = newer * 0xE000 + sec * 0x1000
            if struct.unpack("<H", sav[o + 0xFF4:o + 0xFF6])[0] == 1:
                hit = o
        sav[hit + 0x20] ^= 0xFF
        bad = self.work / "EmeraldDamaged.sav"
        bad.write_bytes(bytes(sav))
        self.damaged_sav = bytes(sav)
        out = self.work / "fdmg.gba"
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_sav.py"), self.vehicle, str(bad), "-o", str(out)],
                           capture_output=True, text=True)
        if r.returncode:
            sys.exit("fuse_sav (damaged) failed " + r.stderr[-300:])
        return out

    def fuse_gb(self) -> Path:
        """Emerald.sav + Red.gb/Red.sav fused into the vehicle (the Gen 3 -> Game Boy drop needs a GB save to land in)."""
        out = self.work / "fgb.gba"
        r = subprocess.run([sys.executable, str(ROOT / "tools" / "fuse_gb.py"), str(self.fused), str(self.roms / "gb" / "Red.gb"),
                            str(self.roms / "gb" / "Red.sav"), "-o", str(out), "--force"], capture_output=True, text=True)
        if r.returncode:
            sys.exit("fuse_gb failed " + r.stderr[-300:])
        return out

    def image(self, name: str, files: dict) -> Path:
        img = self.work / (name + ".img")
        pv.build_img(self.vbin, img, files)
        return img

    def boot(self, img: Path, tag: str, rom: "Path | None" = None, protect: bool = False):
        n0 = len(self.lines)
        gs.set_default_vsd(None, protect=protect)      # protect: a write-protected volume, from the very first frame
        rig = pv.Rig(self.core, self.imod, self.lines, rom or self.fused, img, self.syms, tag)
        gs.set_default_vsd(None)
        rig.quiet(idle=300)
        rig.n0 = n0
        rig.img = img
        return rig

    def shot(self, rig, name: str, caption: str, claim=None, absent=None) -> None:
        rig.s.out_dir = self.out
        rig.s.shot(name, caption, allow_same=True, claim=claim, claim_absent=absent)
        if rig.s.any_claim_failed:
            check(False, f"{name}: claim failed")

    def tap(self, rig, key: str, settle: int = BIG) -> None:
        rig.key(key, settle)
        rig.quiet()


def gb_slot_to_picker(env: Env, rig, row_downs: int) -> None:
    """Boot screen -> Menu > Settings > Game ROM > (row_downs DOWN) the Gen 1 / Gen 2 row -> A: the .gb/.gbc picker."""
    env.tap(rig, "START", 200)
    for _ in range(20):
        rig.key("DOWN")
    rig.quiet()
    env.tap(rig, "A", 200)                       # Settings
    for _ in range(3):
        rig.key("DOWN")
    env.tap(rig, "A", 200)                       # Game ROM row -> menu
    for _ in range(row_downs):
        rig.key("DOWN")
    env.tap(rig, "A", 200)                       # Gen N ROM row -> picker


def scn_register(env: Env, gen: int, rom_name: str, rom_rel: str, picker_downs: int, tag: str) -> None:
    files = {"/Emerald.gba": (env.roms / "Emerald.gba").read_bytes(),
             f"/{rom_name}": (env.roms / rom_rel).read_bytes(),
             "/PokeDNA/config.cfg": b"romem=/Emerald.gba\nanim=0\nicdecl=1\n"}
    img = env.image(tag, files)
    rig = env.boot(img, f"{tag}_")
    gb_slot_to_picker(env, rig, 1 + gen)         # row 0 Change ROM, 1 art toggle, 2 Gen 1, 3 Gen 2
    env.shot(rig, f"{tag}_01_picker", f"Gen {gen} ROM picker lists {rom_name} on the virtual card")
    for _ in range(picker_downs):
        rig.key("DOWN")
    env.shot(rig, f"{tag}_02_cursor", f"cursor on {rom_name}")
    n1 = len(env.lines)
    rig.key("A", 0)
    # progress frame: the first frame (past 10 scan repaints) on which the scan screen is up
    seen = 0
    for _ in range(4000):
        rig.s.run(1)
        if gb_claims.find(rig.s.screen.to_pil().convert("RGB"), "CHECKING GAME BOY ROM", proportional=False):
            seen += 1
            if seen >= 10:
                break
    env.shot(rig, f"{tag}_03_progress", "CHECKING GAME BOY ROM progress screen mid-scan "
             "(bar, KB, elapsed, B cancel)", claim=["CHECKING GAME BOY ROM"])
    rig.quiet(idle=300, cap=1_500_000)
    env.shot(rig, f"{tag}_04_registered", f"Gen {gen} ROM registered message: the scan reached its end",
             claim=["GAME ROM"])
    reg = [ln for ln in env.lines[n1:] if "gb art:" in ln]
    for ln in reg:
        print("  LOG", ln)
    check(any(f"gb art: gen{gen} registered /{rom_name}" in ln for ln in reg), f"log: gen{gen} registered /{rom_name}")
    check(any("(sprites) located" in ln for ln in reg), "log: per-pass line for the sprite locator (loc1 located)")
    if gen == 2:
        check(any("(icons) located" in ln for ln in reg), "log: per-pass line for the icon locator (loc2 located)")
    check(not any("stopped" in ln or "registration failed" in ln or "timeout" in ln.lower() for ln in reg),
          "log: no stop / failure / timeout line")
    env.tap(rig, "A", 200)                       # dismiss
    rig.s.vsd_flush()
    cfg = pv.fatget(img, "POKEDNA/CONFIG.CFG").decode("latin1")
    check(f"/{rom_name}" in cfg, f"config.cfg on the card names /{rom_name} after registration")


# ---------------------------------------------------------------------------------------------------------------
# ZD-1 (b)-(d): the transfer ledger (/PokeDNA/xfer/<key>.pds) and the Bank box files (/PokeDNA/bank/boxNN.box)
# ---------------------------------------------------------------------------------------------------------------
XFER = "/PokeDNA/xfer"
BOX_BYTES = 2400                      # source/pdna_bank.c: BOX_RECS * REC_BYTES; any other length reads as BAD
GARBAGE = b"GARBAGE-10"               # the 10-byte file the HW row says to plant


def fat_get_lfn(img: Path, path: str) -> bytes:
    """One file's bytes out of a FAT16 image, long file names understood (tools/vsd_fatget.py is 8.3-only, and a ledger
    file is `<16 hex>.pds`). Read-only. `path` is /-separated, matched case-insensitively against the long name."""
    import struct
    raw_img = Path(img).read_bytes()
    off = struct.unpack("<I", raw_img[454:458])[0] * 512 if (raw_img[510:512] == b"\x55\xaa" and raw_img[0] not in (0xEB, 0xE9)) else 0
    bs = raw_img[off:off + 512]
    bps, spc, rsv, nfat, rootent, tot16, _, fatsz = struct.unpack("<HBHBHHBH", bs[11:24])
    root = off + (rsv + nfat * fatsz) * bps
    data = root + rootent * 32
    fat = raw_img[off + rsv * bps: off + rsv * bps + fatsz * bps]

    def chain(c):
        out = []
        while 2 <= c < 0xFFF8:
            out.append(c)
            c = struct.unpack("<H", fat[c * 2:c * 2 + 2])[0]
        return out

    def read(c):
        return b"".join(raw_img[data + (x - 2) * spc * bps: data + (x - 1) * spc * bps] for x in chain(c))

    def entries(raw):
        lfn = []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = []
                continue
            if e[11] == 0x0F:
                lfn.insert(0, (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le").split("\x00")[0].split("￿")[0])
                continue
            short = (e[:8].decode("latin1").strip() + ("." + e[8:11].decode("latin1").strip() if e[8:11].strip() else ""))
            yield ("".join(lfn) or short), e[11], struct.unpack("<H", e[26:28])[0], struct.unpack("<I", e[28:32])[0]
            lfn = []

    raw = raw_img[root:root + rootent * 32]
    parts = [x for x in path.split("/") if x]
    for k, part in enumerate(parts):
        hit = next(((a, c, z) for n, a, c, z in entries(raw) if n.upper() == part.upper()), None)
        if hit is None:
            raise FileNotFoundError(path)
        _, cl, sz = hit
        content = read(cl)
        if k == len(parts) - 1:
            return content[:sz]
        raw = content
    raise FileNotFoundError(path)


LEDGER_SRC = ("gb_sidecar bank_cell gb_edit gen1_save gen1_write gen2_save gen2_write gen3_edit gen3_mon gen3_box "
              "gen3_save gen3_daycare data_tables item_map_g2g3").split()


def rekey_ledger(env: Env, template: bytes, key_hex: str, native: bool) -> bytes:
    """tools/b536_mkledger.c (the product's own gb_sidecar.c does the framing and crcs): the template re-keyed, and
    optionally rewritten as a CLAIMED NATIVE_HOME / ABROAD_G3 record."""
    exe = env.work / "b536_mkledger"
    if not exe.exists():
        r = subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "source"), str(ROOT / "tools" / "b536_mkledger.c"),
                            *[str(ROOT / "source" / (n + ".c")) for n in LEDGER_SRC], "-o", str(exe)], capture_output=True, text=True)
        if r.returncode:
            sys.exit("mkledger build failed " + r.stderr[-400:])
    tin, tout = env.work / "tpl.pds", env.work / "out.pds"
    tin.write_bytes(template)
    r = subprocess.run([str(exe), str(tin), key_hex, str(tout)] + (["native"] if native else []), capture_output=True, text=True)
    if r.returncode:
        sys.exit("mkledger failed " + r.stderr[-300:])
    return tout.read_bytes()


def ledger_files(rig, img: Path) -> dict:
    """{path: size} of the xfer dir on the card, via the image lister (flushes first)."""
    rig.s.vsd_flush()
    out = subprocess.run([str(gs._vsd_img_bin()), "list", str(img)], capture_output=True, text=True).stdout
    res = {}
    for ln in out.splitlines():
        f = ln.split()
        if len(f) >= 2 and f[0].startswith(XFER + "/"):
            res[f[0]] = int(f[1])
    return res


def drop_to_game_boy(env: Env, rig, tag: str, shoot: bool = True) -> None:
    """Gen 3 save session on the fused GB vehicle -> pick Red.sav -> Bank (the planted Bulbasaur, box 3 slot 1) ->
    MOVE -> carry it onto a GB box -> drop -> loss screen -> A = transfer (the ledger write)."""
    rig.key("B", 300)                                  # "add your game ROMs?" first-run prompt: no thanks
    rig.quiet()
    rig.key("DOWN", 100)
    rig.key("A", 600)                                  # PICK A SAVE -> Red.sav
    rig.quiet()
    for _ in range(3):
        rig.key("UP", 100)                             # GB grid -> into the Bank
    rig.quiet()
    for _ in range(4):
        rig.key("UP", 60)
    rig.key("R", 150); rig.key("R", 150)               # Bank box 1 -> 3 (index 2): the planted plain Gen 3 cell
    rig.quiet()
    if shoot:
        env.shot(rig, f"{tag}_01_bank_cell", "Bank box 3: the planted Bulbasaur cell that will be sent to the Game Boy save")
    rig.key("A", 150); rig.quiet()                     # cell menu
    for _ in range(3):
        rig.key("DOWN", 80)
    rig.key("A", 150); rig.quiet()                     # MOVE -> carrying
    for _ in range(5):
        rig.key("DOWN", 150)                           # off the Bank's bottom edge -> back on the GB grid
    rig.quiet()
    for _ in range(5):
        rig.key("R", 150)                              # past the party pseudo-box to a box with room
    rig.quiet()
    for _ in range(4):
        rig.key("DOWN", 60)
    for _ in range(4):
        rig.key("RIGHT", 60)
    rig.key("A", 300); rig.quiet()                     # drop -> the item question
    rig.key("A", 300); rig.quiet()                     # item to the Bag -> the loss screen
    if shoot:
        env.shot(rig, f"{tag}_02_loss_screen", "drop on GB BOX: 'What won't transfer / Kept in /PokeDNA/xfer'",
                 claim=["WHAT WON'T TRANSFER", "Kept in /PokeDNA/xfer"])
    rig.key("A", 300); rig.quiet()                     # A = transfer: gb_paste_write writes the ledger first
    rig.s.run(300)
    if shoot:
        env.shot(rig, f"{tag}_03_after_confirm", "A = transfer: the ledger write has run; the emulator build then "
                 "refuses the Game Boy save write (in-session only)", claim=["GAME BOY SAVE"])


def learn_ledger(env: Env) -> tuple:
    """Baseline drop with no .tmp in the way: returns (key_hex, ledger bytes) of the file the app itself wrote."""
    rom = env.fuse_gb()
    img = env.image("zd1_base", {"/PokeDNA/config.cfg": b"anim=0\n"})
    rig = env.boot(img, "base_", rom)
    drop_to_game_boy(env, rig, "base", shoot=False)
    files = ledger_files(rig, img)
    pds = [p for p in files if p.lower().endswith(".pds")]
    check(len(pds) == 1, f"baseline drop wrote exactly one ledger file: {sorted(files)}")
    key = Path(pds[0]).name.split(".")[0].upper()
    data = fat_get_lfn(img, pds[0])
    print(f"  baseline ledger {pds[0]} {len(data)} B")
    return key, data


def scn_zd1c(env: Env) -> None:
    key, _ = learn_ledger(env)
    rom = env.fuse_gb()
    img = env.image("zd1c", {"/PokeDNA/config.cfg": b"anim=0\n", f"{XFER}/{key}.pds.tmp": GARBAGE})
    rig = env.boot(img, "zd1c_", rom)
    n1 = len(env.lines)
    drop_to_game_boy(env, rig, "zd1c")
    files = ledger_files(rig, img)
    names = sorted(Path(p).name.upper() for p in files)
    print("  card xfer dir:", {Path(p).name: n for p, n in files.items()})
    log = [ln for ln in env.lines[n1:] if "xfer_heal" in ln or "gen12: sidecar" in ln]
    for ln in log:
        print("  LOG", ln)
    check(f"{key}.PDS" in names, f"{key}.pds written fresh")
    check(f"{key}.PDS.TMP.BAD" in names, f"the garbage .tmp was set aside as {key}.pds.tmp.bad")
    check(f"{key}.PDS.TMP" not in names, "no .pds.tmp left in the way")
    sizes = {Path(p).name.upper(): n for p, n in files.items()}
    check(sizes.get(f"{key}.PDS.TMP.BAD") == len(GARBAGE), "the set-aside file is the untouched 10-byte original (kept, not deleted)")
    check(any("bad .tmp set aside as .tmp.bad (OK)" in ln for ln in log), "log: 'xfer_heal: ... bad .tmp set aside as .tmp.bad (OK)'")
    check(any("gen12: sidecar" in ln and "OK" in ln for ln in log), "log: the ledger write itself reported OK")
    shot_listing(env, "zd1c_04_card_listing", f"card /PokeDNA/xfer after the transfer: {key}.pds fresh + {key}.pds.tmp.bad "
                 "(the 10-byte garbage kept aside)", files)


def shot_listing(env: Env, name: str, caption: str, files: dict) -> None:
    """A rendered text frame of the card listing (a lister output, NOT an emulator screenshot) -- labelled as such."""
    from PIL import Image, ImageDraw
    im = Image.new("RGB", (480, 160), (16, 24, 48))
    d = ImageDraw.Draw(im)
    d.text((6, 4), "CARD LISTING (vsd_img list, host render)", fill=(255, 200, 80))
    y = 20
    for p, n in sorted(files.items()):
        d.text((6, y), f"{p}  {n} B", fill=(220, 230, 255)); y += 12
    d.text((6, 144), caption[:78], fill=(150, 200, 150))
    im.save(env.out / f"{name}.png")
    print(f"  [ok]   {name}.png  {caption}")


def open_transfers(env: Env, rig, name: str, caption: str, claim=None, absent=None, prompt: bool = True) -> None:
    """Gen 3 session -> START -> the nav menu's Transfers row (18 DOWN from Party) -> A: the TRANSFERS screen."""
    if prompt:
        rig.key("B", 300)                              # first-run "add your game ROMs?" prompt: no thanks
        rig.quiet()
    rig.key("START", 200); rig.quiet()
    for _ in range(18):
        rig.key("DOWN", 30)
    rig.quiet()
    rig.key("A", 300)
    rig.quiet(idle=400, cap=400000)                    # the ledger walk reads every ledger and Bank box file
    env.shot(rig, name + "_list", caption + " [list row]")
    rig.key("SEL", 300); rig.quiet()                   # SEL = info: the row's one-line verdict
    env.shot(rig, name, caption, claim=claim, absent=absent)


def scn_zd1b(env: Env) -> None:
    key, ledger = learn_ledger(env)
    ledger = rekey_ledger(env, ledger, key, native=True)   # same key, rewritten as a claimed native-home record
    cfg = {"/PokeDNA/config.cfg": b"anim=0\n", f"{XFER}/{key}.pds": ledger}
    # control first: box 3 (index 2, where the transferred Bulbasaur lived) is a VALID, EMPTY box file
    img = env.image("zd1b_ctl", {**cfg, "/PokeDNA/bank/box02.box": bytes(BOX_BYTES)})
    rig = env.boot(img, "zd1bc_")
    open_transfers(env, rig, "01_control_lost", "control: valid empty Bank box 3 -> the record is LOST ('Only the record is left')",
                   claim=["Only the record is left."], absent=["Bank unread"])
    # the case: the same box file cut to half
    img = env.image("zd1b", {**cfg, "/PokeDNA/bank/box02.box": bytes(BOX_BYTES // 2)})
    rig = env.boot(img, "zd1b_")
    open_transfers(env, rig, "02_truncated_unread", "truncated Bank box 3 file -> UNREAD ('Bank unread; re-open later')",
                   claim=["Bank unread; re-open later."], absent=["Only the record is left."])


def pc_first_key(sav: bytes, slot: int) -> str:
    """xr_key_g3 (FNV-1a-64 over the first 8 bytes) of PC box 1 slot 1 in one Gen 3 save slot: the PC buffer is sectors
    id 5..13 back to back (3968 B each, the last 2000), a u32 current-box first, then the 80-byte box records."""
    import struct
    parts = {}
    for sec in range(14):
        o = slot * 0xE000 + sec * 0x1000
        sid = struct.unpack("<H", sav[o + 0xFF4:o + 0xFF6])[0]
        parts[sid] = sav[o:o + (2000 if sid == 13 else 3968)]
    pc = b"".join(parts[i] for i in range(5, 14))
    rec8 = pc[4:12]
    assert any(rec8), "box 1 slot 1 is empty in the shown copy"
    h = 14695981039346656037
    for b in rec8:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016X}"


def scn_zd1d(env: Env) -> None:
    key, ledger = learn_ledger(env)
    dmg = env.fuse_damaged()
    # 1. which mon is the cursor on at boot, and what is its ledger key? (read from the app's own PC buffer)
    img0 = env.image("zd1d0", {"/PokeDNA/config.cfg": b"anim=0\n"})
    rig = env.boot(img0, "zd1d0_", dmg)
    rig.key("B", 300); rig.quiet()
    env.shot(rig, "00_boot", "the app's own notice on the damaged-newer-copy save: 'SAVE MISMATCH ... read-only'",
             claim=["SAVE MISMATCH", "read-only"])
    rig.key("A", 300); rig.quiet()
    mkey = pc_first_key(env.damaged_sav, 1)          # the intact (older) copy is the one shown
    print(f"  PC box 1 slot 1 of the shown copy -> ledger key {mkey}")
    env.shot(rig, "01_cursor_mon", "PC box 1, cursor on slot 1")
    rig.key("A", 300); rig.quiet()
    env.shot(rig, "02_menu_no_ledger", "control: that mon's menu with NO ledger file: no GB ORIGINAL row", absent=["GB ORIGINAL"])
    # 2. TRANSFERS in the same read-only session, an orphan <key>.pds.tmp (a torn ledger write) on a write-refusing card
    orphan = rekey_ledger(env, ledger, key, native=True)
    img = env.image("zd1d", {"/PokeDNA/config.cfg": b"anim=0\n", f"{XFER}/{key}.pds.tmp": orphan,
                             "/PokeDNA/bank/box02.box": bytes(BOX_BYTES)})
    n1 = len(env.lines)
    rig = env.boot(img, "zd1d_", dmg, protect=True)
    rig.s.run(200)
    env.shot(rig, "03a_card_locked", "write-refusing card: the app's own 'LOG NOT SAVING ... Card locked, full, or unwritable?' notice",
             claim=["LOG NOT SAVING"])
    rig.key("A", 300); rig.quiet()                     # LOG NOT SAVING
    rig.key("B", 300); rig.quiet()                     # first-run ROM prompt: no thanks
    env.shot(rig, "03b_save_mismatch", "same session: SAVE MISMATCH, this copy shown read-only (app_can_edit() is false)",
             claim=["SAVE MISMATCH", "read-only"])
    rig.key("A", 300); rig.quiet()                     # SAVE MISMATCH
    open_transfers(env, rig, "03_transfers_orphan_tmp", "read-only session, write-refusing card, orphan <key>.pds.tmp: TRANSFERS",
                   prompt=False)
    for ln in [ln for ln in env.lines[n1:] if "orphan" in ln or "xfer" in ln]:
        print("  LOG", ln)
    files = ledger_files(rig, img)
    print("  card xfer dir:", {Path(p).name: n for p, n in files.items()})

    # 3. the same orphan on an ordinary EDITABLE session (intact save): a healthy card heals it and the row shows;
    #    a write-protected card cannot heal it, and app_can_edit() stays true, so the row does NOT show
    mkey = pc_first_key((env.roms / "Emerald.sav").read_bytes(), 0)
    orphan = rekey_ledger(env, ledger, mkey, native=False)
    for prot, nm, cap in ((False, "04_editable_healthy_card", "editable session, healthy card: the orphan .tmp is healed at boot -> GB ORIGINAL row offered"),
                          (True, "05_editable_locked_card", "editable session, WRITE-PROTECTED card: heal impossible, orphan stays -> NO GB ORIGINAL row")):
        n_before = len(env.lines)
        img2 = env.image("zd1d_e" + str(int(prot)), {"/PokeDNA/config.cfg": b"anim=0\n", f"{XFER}/{mkey}.pds.tmp": orphan})
        rig2 = env.boot(img2, f"zd1de{int(prot)}_", None, protect=prot)
        rig2.s.run(200)
        if prot:
            rig2.key("A", 300); rig2.quiet()           # LOG NOT SAVING
        rig2.key("B", 300); rig2.quiet()               # first-run ROM prompt
        if prot:
            rig2.key("A", 300); rig2.quiet()           # "ITEMS WAITING ... Waiting items unreadable" (only on the locked card)
        rig2.key("A", 300); rig2.quiet()               # the cursor mon's menu
        # D3: a menu must be PROVEN up before "no GB ORIGINAL" means anything (an empty box grid passes it vacuously):
        # claim a row every menu has first (ok in both cases), then the GB ORIGINAL row's presence/absence.
        env.shot(rig2, nm + "_menu_up", "the cursor mon's menu is open (control for the GB ORIGINAL claim)", claim=["VIEW / EDIT"])
        env.shot(rig2, nm, cap, claim=["GB ORIGINAL"] if not prot else ["VIEW / EDIT"], absent=["GB ORIGINAL"] if prot else None)
        fl = ledger_files(rig2, img2)
        names = {Path(p).name.upper() for p in fl}
        print(f"  [{nm}] card xfer dir:", {Path(p).name: n for p, n in fl.items()})
        if prot:   # the heal could not run: the orphan is still the only copy
            check(f"{mkey}.PDS.TMP" in names and f"{mkey}.PDS" not in names, f"{nm}: card state (orphan .tmp still there, no .pds)")
        else:      # the boot heal renamed it
            check(f"{mkey}.PDS" in names and f"{mkey}.PDS.TMP" not in names, f"{nm}: card state (healed: .pds there, no .tmp)")
            check(any("primary missing, restored from .tmp" in ln for ln in env.lines[n_before:]), f"{nm}: log: 'xfer: ... primary missing, restored from .tmp'")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("scenario", choices=("yellow", "crystal", "zd1c", "zd1b", "zd1d"))
    ap.add_argument("--vehicle", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--out", default=str(ROOT / "tmp" / "b536-sd-out" / "frames"))
    a = ap.parse_args()
    env = Env(a)
    if a.scenario == "yellow":
        scn_register(env, 1, "Yellow.gb", "gb/Yellow.gb", 2, "yellow")
    elif a.scenario == "crystal":
        scn_register(env, 2, "Crystal.gbc", "gb/Crystal.gbc", 1, "crystal")
    else:
        {"zd1c": scn_zd1c, "zd1b": scn_zd1b, "zd1d": scn_zd1d}[a.scenario](env)
    print("RESULT", "FAIL" if FAILS else "OK", f"({len(FAILS)} failed)")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())

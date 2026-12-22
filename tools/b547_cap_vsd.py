#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b547_cap_vsd.py -- B547 L2p/L2b: the emulator runner for the no-limit ledger chains, on the virtual SD (VSD).

Vehicle: delta-artless + tools/perf_vsd/regsd_vehicle.patch (see tools/b536_sd_vsd.py); this runner reuses its Env and
helpers (check, fuse_gb, image, boot, shot, fat_get_lfn, rekey_ledger, ledger_files, drop_to_game_boy, learn_ledger,
shot_listing, open_transfers, pc_first_key). One subcommand per scenario.

  fix       build tools/b547_fixtures.c, run each command once into --out/fixtures/ (the self-check lines print)
  c         (c) parcel cap: items.pdp with 16 entries; the item menu's Gen-3 Bag row refuses (frame c_parcel_full)
  n1 n2 r b  L2b: native 9th send, plain 9th drop, load-reconcile reads more/, the "More records not shown." footer
  k1 k2 k3  L2c: RE-KEY on a chunk row, on a stranded chunk, refused onto a target with only .01 (the Transfers buttons)
  k5        B555: a re-key cut short (new primary already copied) is resumed by the same buttons
  k6        B555: RE-KEY onto a key that already holds a different, foreign primary: NOT RE-LINKED box (both lines), then '1 of 1 failed', card untouched
  k4        L2d: RE-KEY of an orphan .02 (no .01, no primary): refused, '1 failed', every file byte-identical
  d         (d) PC-sourced send: Emerald PC box 1 slot 1 -> Bank -> Red (frames d1-d3 + CHECKs); the check-side mutant
            (compare against PC box 1 slot 2) must FAIL

usage: b547_cap_vsd.py {fix|c|d|n1|n2|r|b|k1|k2|k3|k4|k5|k6} --vehicle X.gba --elf X.elf [--out DIR]
Run with plain python3 (PIL; not -I). Every check is a line `CHECK ok|FAIL <what>`. Exit 0 only when every check holds.
States: each screen a run reaches is saved into states/xfer-cap/ (PDNA_STATES_DIR overrides the library root)."""
from __future__ import annotations

import argparse
import hashlib
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import b536_sd_vsd as b          # noqa: E402
import gb_claims                 # noqa: E402
import gb_shots as gs            # noqa: E402
import pdna_states as ps         # noqa: E402

SET_NAME = "xfer-cap"
XFER = b.XFER
FIXTURE_SRC = ("xfer_chain xfer_io xfer_heal xfer_reconcile gen3_clip gen12_convert xfer_rec gb_sidecar bank_cell item_parcel gb_edit gen1_save gen1_write gen2_save "
               "gen2_write gen3_edit gen3_mon gen3_box gen3_save gen3_daycare data_tables item_map_g2g3 savefile log").split()
TEMPLATE_CACHE = "tpl.pds"          # the app's own ledger (learn_ledger), cached beside the outputs: one boot, once
UI_SEL = None                        # resolved lazily (the selected row's panel colour), see sel_row_is


def build_fixtures(work: Path) -> Path:
    """tools/b547_fixtures.c linked with the chain test's own source list (xr_chunk_parse lives in FatFs-bound xfer_chain.c)."""
    exe = work / "b547_fixtures"
    srcs = [str(ROOT / "source" / (n + ".c")) for n in FIXTURE_SRC]
    srcs += [str(ROOT / "lib/fatfs/ff.c"), str(ROOT / "lib/fatfs/ffunicode.c"), str(ROOT / "tests/hostfat/ramdisk.c")]
    r = subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf",
                        "-Dvsniprintf=vsnprintf", "-I", str(ROOT / "tests/hostfat"), "-I", str(ROOT / "lib/fatfs"),
                        "-I", str(ROOT / "source"), str(ROOT / "tools/b547_fixtures.c"), *srcs, "-o", str(exe)],
                       capture_output=True, text=True)
    if r.returncode:
        sys.exit("b547_fixtures build failed " + r.stderr[-600:])
    return exe


def run_fx(exe: Path, *args) -> str:
    r = subprocess.run([str(exe), *map(str, args)], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"b547_fixtures {args[0]} failed: {r.stderr[-400:]}")
    return r.stdout


def card_files(outdir: Path, dest: str = XFER) -> dict:
    """A fixtures outdir (<KEY>.pds + more/<KEY>.NN.pds) as {card path: bytes}."""
    files = {}
    for p in sorted(outdir.rglob("*.pds")):
        rel = p.relative_to(outdir).as_posix()
        files[f"{dest}/{rel}"] = p.read_bytes()
    return files


def template(env: "b.Env", cache: Path) -> tuple:
    """(key_hex, ledger bytes) of a real ledger the app wrote: cached after the first boot."""
    kf, tf = cache / "tpl.key", cache / TEMPLATE_CACHE
    if kf.exists() and tf.exists():
        return kf.read_text().strip(), tf.read_bytes()
    key, data = b.learn_ledger(env)
    cache.mkdir(parents=True, exist_ok=True)
    kf.write_text(key)
    tf.write_bytes(data)
    return key, data


def scn_fix(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    base = Path(args.out).parent / "fixtures"
    base.mkdir(parents=True, exist_ok=True)
    key, data = template(env, base)
    (base / "tpl.pds").write_bytes(data)
    tpl = str(base / "tpl.pds")
    out = {}
    out["fill9"] = run_fx(exe, "fill", tpl, key, base / "fill9", 9)           # a primary of 8 + one chunk of 1
    out["fill17"] = run_fx(exe, "fill", tpl, key, base / "fill17", 17)        # 8 + 8 + 1
    out["fillg3"] = run_fx(exe, "fill-g3", tpl, key, base / "fillg3", 3, 280)
    o80 = base / "orig80.bin"
    o80.write_bytes(bytes(range(80)))
    out["entryg3"] = run_fx(exe, "entry-g3", tpl, key, base / "entryg3", "01", o80)
    for n in (15, 16):
        out[f"parcel{n}"] = run_fx(exe, "parcel", n, base / f"items{n}.pdp")
    for k, v in out.items():
        print(f"  [{k}]\n" + "".join("    " + ln + "\n" for ln in v.splitlines()), end="")
        b.check(v.count("ok ") >= 1 and "FAIL" not in v, f"fixtures {k}: every output re-reads (self-check lines ok)")
    names = sorted(p.name for p in (base / "fill17" / "more").iterdir())
    b.check(names == [f"{key}.01.pds", f"{key}.02.pds"], f"fill 17 = primary + chunks .01 .02 named {names}")


# ---------------------------------------------------------------------------------------------------------------
# states (the undo-timing pattern: a state + the VSD image saved beside it; see states/undo-timing/MAP.md)
# ---------------------------------------------------------------------------------------------------------------
def save_state(rig, name: str, what: str, recipe: str, rom: Path) -> None:
    rig.s.vsd_flush()
    st = ps.state_path(SET_NAME, name)
    img = st.with_suffix(".img")
    ps.atomic_write(st, bytes(rig.s.core.save_raw_state()))
    ps.atomic_write(img, Path(rig.s.vsd.image.path).read_bytes())
    ps.write_map_row(SET_NAME, {
        "name": name, "what it shows": what, "kind": "own-rom", "fits": ps.fingerprint("own-rom", rom),
        "recipe": recipe + f" [state needs its VSD image {img.name} beside it]",
        "mGBA": ps.mgba_version(), "made": "2026-12-22"})
    print(f"  [state] {st}")


# ---------------------------------------------------------------------------------------------------------------
# (c) parcel cap
# ---------------------------------------------------------------------------------------------------------------
def walk_to_item_question(env: "b.Env", rig) -> None:
    """The first half of b536's drop_to_game_boy (Bank box 3 Bulbasaur -> MOVE -> a GB box -> A) up to the item question."""
    rig.key("B", 300); rig.quiet()                     # first-run ROM prompt: no thanks
    rig.key("DOWN", 100)
    rig.key("A", 600); rig.quiet()                     # PICK A SAVE -> Red.sav
    for _ in range(3):
        rig.key("UP", 100)
    rig.quiet()
    for _ in range(4):
        rig.key("UP", 60)
    rig.key("R", 150); rig.key("R", 150); rig.quiet()  # Bank box 3: the planted Bulbasaur
    rig.key("A", 150); rig.quiet()
    for _ in range(3):
        rig.key("DOWN", 80)
    rig.key("A", 150); rig.quiet()                     # MOVE -> carrying
    for _ in range(5):
        rig.key("DOWN", 150)
    rig.quiet()
    for _ in range(5):
        rig.key("R", 150)
    rig.quiet()
    for _ in range(4):
        rig.key("DOWN", 60)
    for _ in range(4):
        rig.key("RIGHT", 60)
    rig.key("A", 300); rig.quiet()                     # drop -> the item question


def row_hit(rig, text: str):
    """(x, y, colour) of `text` on the current frame, else None."""
    hits = gb_claims.find(rig.s.screen.to_pil().convert("RGB"), text, proportional=False)
    return hits[0] if hits else None


def scn_c(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    fx.mkdir(parents=True, exist_ok=True)
    run_fx(exe, "parcel", 16, fx / "items16.pdp")
    pdp = (fx / "items16.pdp").read_bytes()
    sha0 = hashlib.sha1(pdp).hexdigest()
    rom = env.fuse_gb()
    img = env.image("c_parcel", {"/PokeDNA/config.cfg": b"anim=0\n", f"{XFER}/items.pdp": pdp})
    rig = env.boot(img, "c_", rom)
    walk_to_item_question(env, rig)
    env.shot(rig, "c0_item_question", "the item question on a Bank Bulbasaur dropped onto Red, 16 parcel entries waiting",
             claim=["WHERE DOES ITS ITEM GO?"])
    # Red + Potion lists the Game Boy rows (Bag, PC, Bank Pokemon, Gen-3 PC Pokemon); with 16 parcel entries only the Gen-3 row
    # that travels in the parcel is dim (the brief named "Gen-3 Bag", which is listed only for items with no GB counterpart)
    for _ in range(3):
        rig.key("DOWN", 60)
    rig.quiet()
    env.shot(rig, "c1_cursor_on_dim_row", "cursor on the dim 'Gen-3 PC Pokemon' row (the parcel row listed for this item)",
             claim=["Gen-3 PC Pokemon"])
    rig.key("A", 300); rig.quiet()
    env.shot(rig, "c_parcel_full", "A on the dim Gen-3 PC Pokemon row with 16 parcel entries: the refusal notice",
             claim=["16 items wait already.", "Deliver them in a Gen-3 save."])
    save_state(rig, "c-item-menu-parcel-full", "Red drop's item question refusal: '16 items wait already.' notice (over the item menu)",
               "fixture parcel 16 -> /PokeDNA/xfer/items.pdp, config anim=0; boot fgb vehicle, B, DOWN, A (PICK A SAVE Red), UP x3, UP x4, R x2, "
               "A, DOWN x3, A (MOVE), DOWN x5, R x5, DOWN x4, RIGHT x4, A (item question), DOWN x3 (Gen-3 PC Pokemon), A", rom)
    rig.s.vsd_flush()
    after = b.fat_get_lfn(img, f"{XFER}/items.pdp")
    b.check(hashlib.sha1(after).hexdigest() == sha0, f"items.pdp sha1 unchanged ({sha0[:12]})")


def pc_box1_slot(sav: bytes, slot_idx: int) -> tuple:
    """(record80, held_item, save_slot) of PC box 1 slot `slot_idx` (0-based) in the NEWEST save slot (higher save counter wins).
    The PC buffer is sectors id 5..13 back to back (3968 B each, the last 2000), a u32 current-box first, then 80-byte records."""
    cnt = [struct.unpack("<I", sav[sl * 0xE000 + 0xFFC:sl * 0xE000 + 0x1000])[0] for sl in (0, 1)]
    sl = 0 if cnt[0] >= cnt[1] else 1
    parts = {}
    for sec in range(14):
        o = sl * 0xE000 + sec * 0x1000
        sid = struct.unpack("<H", sav[o + 0xFF4:o + 0xFF6])[0]
        parts[sid] = sav[o:o + (2000 if sid == 13 else 3968)]
    pc = b"".join(parts[i] for i in range(5, 14))
    rec = pc[4 + 80 * slot_idx:4 + 80 * (slot_idx + 1)]
    pid, otid = struct.unpack("<II", rec[:8])
    order = [i for i in range(24)]
    import itertools
    perms = list(itertools.permutations(range(4)))        # GAEM order table: index = personality % 24 in lexicographic order
    grp = perms[pid % 24].index(0)                         # position of substructure 0 (growth)
    words = struct.unpack("<3I", rec[32 + 12 * grp:32 + 12 * grp + 12])
    w0 = words[0] ^ pid ^ otid
    return rec, (w0 >> 16) & 0xFFFF, sl, cnt


def ledger_entries(data: bytes) -> list:
    """[(kind, state, claimed, original80)] of a ledger file: header 18 B, entries of 128 B (flags byte +1, original80 +40)."""
    n = data[5]
    out = []
    for i in range(n):
        e = data[18 + i * 128:18 + (i + 1) * 128]
        fl = e[1]
        out.append(((fl >> 3) & 1, (fl >> 1) & 3, fl & 1, bytes(e[40:120])))
    return out


def scn_d(env: "b.Env", args) -> None:
    sav = (env.roms / "Emerald.sav").read_bytes()
    rec1, item1, sl, cnt = pc_box1_slot(sav, 0)
    rec2, item2, _, _ = pc_box1_slot(sav, 1)
    print(f"  Emerald.sav save counters {cnt} -> newest slot {sl}; PC box 1 slot 1 held item {item1}, slot 2 item {item2}")
    if item1 != 0:
        sys.exit("STOP: PC box 1 slot 1 holds an item; gbsc_orig_for_dest strips it, so the byte match would not hold")
    b.check(item1 == 0, "PC box 1 slot 1 holds no item (newest save slot, so the byte match can hold)")
    key = b.pc_first_key(sav, sl)
    rom = env.fuse_gb()
    img = env.image("d_send", {"/PokeDNA/config.cfg": b"anim=0\n"})
    n1 = len(env.lines)
    rig = env.boot(img, "d_", rom)
    rig.key("B", 300); rig.quiet()                     # first-run ROM prompt
    rig.key("A", 300); rig.quiet()                     # PICK A SAVE -> Gen 3 save
    rig.key("A", 300); rig.quiet()                     # PC box 1 slot 1 cell menu
    for _ in range(3):
        rig.key("DOWN", 80)
    rig.key("A", 150); rig.quiet()                     # MOVE -> carrying
    for _ in range(2):
        rig.key("UP", 150)                             # PARTY tab, then the Bank
    rig.quiet()
    for _ in range(4):
        rig.key("R", 150)                              # Bank box 5: empty
    rig.quiet()
    rig.key("A", 300); rig.quiet()                     # drop into the empty box
    env.shot(rig, "d1_bank_from_pc", "Bank box 5 holds the Magnemite moved out of the Emerald PC (box 1 slot 1, MOVE; the Bank "
             "cell is the copy that left the PC)", claim=["BANK 5"])
    save_state(rig, "d1-bank-from-pc", "Emerald session: PC box 1 slot 1 (Magnemite) dropped into empty Bank box 5, staged, not yet saved",
               "empty card (config anim=0), fgb vehicle; B, A (Gen 3 save), A (cell menu), DOWN x3, A (MOVE), UP x2, R x4, A (drop)", rom)
    for _ in range(5):
        rig.key("DOWN", 100)                           # (the explored flow moves the cursor off the dropped cell first)
    rig.quiet()
    rig.key("B", 300); rig.quiet()                     # Save changes? -> yes
    rig.key("A", 600); rig.quiet()
    rig.key("A", 300); rig.quiet()                     # SAVED notice
    rig.key("DOWN", 100)
    rig.key("A", 600); rig.quiet()                     # PICK A SAVE -> Red.sav
    for _ in range(3):
        rig.key("UP", 100)
    rig.quiet()
    for _ in range(4):
        rig.key("UP", 60)
    rig.quiet()
    for _ in range(4):
        rig.key("R", 150)                              # Bank box 5
    rig.quiet()
    for _ in range(4):
        rig.key("DOWN", 100)                           # to the row the Magnemite was dropped on
    rig.quiet()
    rig.key("A", 150); rig.quiet()
    for _ in range(3):
        rig.key("DOWN", 80)
    rig.key("A", 150); rig.quiet()                     # MOVE -> carrying
    for _ in range(5):
        rig.key("DOWN", 150)
    rig.quiet()
    for _ in range(5):
        rig.key("R", 150)
    rig.quiet()
    for _ in range(4):
        rig.key("DOWN", 60)
    for _ in range(4):
        rig.key("RIGHT", 60)
    rig.key("A", 300); rig.quiet()                     # drop onto a Red box with room (no item: straight to the loss screen)
    env.shot(rig, "d2_loss_screen", "Bank cell carried onto a Red box: WHAT WON'T TRANSFER (the loss list; A = transfer, B = cancel)",
             claim=["WHAT WON'T TRANSFER", "Kept in /PokeDNA/xfer"])
    save_state(rig, "d2-loss-screen", "Red session: the Bank-held Emerald-PC Magnemite dropped on a Red box: WHAT WON'T TRANSFER",
               "d1 flow, B, A (save), A, DOWN, A (Red.sav), UP x3, UP x4, R x4, DOWN x4, A, DOWN x3, A (MOVE), DOWN x5, R x5, DOWN x4, RIGHT x4, A",
               rom)
    rig.key("A", 300); rig.quiet()                     # A = transfer: the ledger write
    rig.s.run(300)
    log = [ln for ln in env.lines[n1:] if "gen12: sidecar" in ln]
    for ln in log:
        print("  LOG", ln)
    files = b.ledger_files(rig, img)
    pds = [p for p in files if p.lower().endswith(".pds")]
    b.check(len(pds) == 1, f"exactly one new .pds on the card: {sorted(files)}")
    b.check(any("gen12: sidecar" in ln and ": OK" in ln for ln in log), "log: 'gen12: sidecar <path>: OK'")
    if pds:
        data = b.fat_get_lfn(img, pds[0])
        ents = ledger_entries(data)
        b.check(len(ents) == 1 and ents[0][0] == 0, f"the entry is kind G3_HOME (kind bit {[e[0] for e in ents]})")
        got = ents[0][3] if ents else b""
        h = 14695981039346656037
        for byte in got[:8]:
            h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
        b.check(f"{h:016X}" == key, f"xr_key_g3(orig80) {h:016X} == the PC record's key {key} (the file NAME is gbsc_key of the Game Boy mon: {Path(pds[0]).name})")
        b.check(got == rec1, "orig80 is byte-identical to the 80-byte PC box 1 slot 1 record")
        b.check(got != rec2, "check-side mutant: the same compare against PC box 1 slot 2 FAILs (as it must)")
        print(f"  orig80 {got[:12].hex()}...  PC1 {rec1[:12].hex()}...  PC2 {rec2[:12].hex()}...")
    rig.s.vsd_flush()
    img_after = env.work / "d_after.img"
    shutil.copyfile(img, img_after)
    rig2 = env.boot(img_after, "d3_", None)             # fresh boot, Emerald (the plain fused save)
    open_transfers(env, rig2, "d3_parked_row", "fresh Emerald boot, TRANSFERS: the Magnemite's row (Bank cell consumed, entry PENDING; "
                   "GB save fused on the vehicle)", claim=["Gen-3 original; see load screen"], rom=rom)


def open_transfers(env, rig, name, caption, claim=None, rom=None):
    b.open_transfers(env, rig, name, caption, claim=claim)
    save_state(rig, "d3-transfers-parked", "Fresh Emerald boot, TRANSFERS screen (SEL info) on the PC-origin Magnemite row: Parked: Gen-3 original",
               "card of the d run after the transfer (state needs its image), fresh boot on the plain fused Emerald, B, START, DOWN x18, A, SEL",
               env.fused)


def scn_explore(env: "b.Env", args) -> None:
    """Dev aid: PDNA_KEYS="B A UP*2 A" (token*n repeats) on the plain fused Emerald (PDNA_GB=1: the Red-fused one), a shot per
    key into --out/explore/; PDNA_CARD=<dir> adds a fixtures outdir to /PokeDNA/xfer."""
    import os
    rom = env.fuse_gb() if os.environ.get("PDNA_GB") else env.fused
    files = {"/PokeDNA/config.cfg": b"anim=0\n"}
    if os.environ.get("PDNA_CARD"):
        files.update(card_files(Path(os.environ["PDNA_CARD"])))
    img = env.image("explore", files)
    rig = env.boot(img, "x_", rom)
    env.out = Path(args.out) / "explore"
    env.out.mkdir(parents=True, exist_ok=True)
    i = 0
    for tok in os.environ["PDNA_KEYS"].split():
        k, _, n = tok.partition("*")
        for _ in range(int(n or 1)):
            rig.key(k, 150)
        rig.quiet()
        i += 1
        env.shot(rig, f"x{i:02d}_{tok.replace('*', 'x')}", f"after {tok}")


# ---------------------------------------------------------------------------------------------------------------
# L2b: N1 / N2 / R / footer (the no-limit chain, seen on screen)
# ---------------------------------------------------------------------------------------------------------------
MORE = XFER + "/more"
MORE_TXT = "More records not shown."


def sha(data: bytes) -> str:
    return hashlib.sha1(data).hexdigest()


def n1_template(env: "b.Env", cache: Path) -> tuple:
    """(key, ledger bytes) of the file the app writes for TO GAME on the planted native Chikorita (Bank box 1 slot 0), empty card."""
    kf, tf = cache / "tpl_n1.key", cache / "tpl_n1.pds"
    if kf.exists() and tf.exists():
        return kf.read_text().strip(), tf.read_bytes()
    img = env.image("n1_base", {"/PokeDNA/config.cfg": b"anim=0\n"})
    rig = env.boot(img, "n1b_", None)
    bank_to_game(rig)
    files = b.ledger_files(rig, img)
    pds = [p for p in files if p.lower().endswith(".pds")]
    b.check(len(pds) == 1, f"N1 baseline TO GAME wrote exactly one ledger file: {sorted(files)}")
    key = Path(pds[0]).name.split(".")[0].upper()
    data = b.fat_get_lfn(img, pds[0])
    cache.mkdir(parents=True, exist_ok=True)
    kf.write_text(key)
    tf.write_bytes(data)
    return key, data


def bank_to_game(rig, shots=None) -> None:
    """Emerald session: Bank box 1 slot 0 (the planted native Chikorita) -> cell menu -> TO GAME -> loss screen -> A -> SENT notice -> A.
    shots = optional callable(tag) run on the loss screen and on the SENT notice."""
    rig.key("B", 300); rig.quiet()                     # first-run ROM prompt
    for _ in range(3):
        rig.key("UP", 150)                             # Gen-3 grid -> PARTY tab -> ... -> the Bank
    rig.quiet()
    for _ in range(4):
        rig.key("UP", 150)                             # the cursor enters at the bottom row; up to slot 0
    rig.quiet()
    rig.key("A", 150); rig.quiet()                     # cell menu
    for _ in range(5):
        rig.key("DOWN", 80)                            # VIEW/LEGALITY/MOVE/DUPLICATE/EXPORT -> TO GAME
    rig.key("A", 300); rig.quiet()                     # WHAT WON'T TRANSFER
    if shots:
        shots("loss")
    rig.key("A", 300); rig.quiet()                     # transfer: xfer_down_write
    rig.s.run(300)
    if shots:
        shots("sent")
    rig.key("A", 300); rig.quiet()


def open_transfers_l(env, rig, name, caption, claim=None, absent=None, prompt=True, cap=1500000, sel=False) -> None:
    """Gen 3 session -> START -> Transfers (18 DOWN) -> A; the claim reads the LIST frame (the footer and the rows live there)."""
    if prompt:
        rig.key("B", 300); rig.quiet()
    rig.key("START", 200); rig.quiet()
    for _ in range(18):
        rig.key("DOWN", 30)
    rig.quiet()
    rig.key("A", 300)
    rig.quiet(idle=400, cap=cap)                       # the walk reads every ledger file
    env.shot(rig, name, caption, claim=claim, absent=absent)
    if sel:
        rig.key("SEL", 300); rig.quiet()
        env.shot(rig, name + "_sel", caption + " [SEL info]")


def card_sha(img: Path) -> str:
    return sha(Path(img).read_bytes())


def scn_n1(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    key, tpl = n1_template(env, fx)
    cell = ledger_entries(tpl)[0][3]
    (fx / "tpl_n1.pds").write_bytes(tpl)
    print(f"  N1 key {key}; baseline ledger {len(tpl)} B, entry 0 orig80 {cell[:10].hex()}...")
    outdir = fx / "n1_fill8"
    run_fx(exe, "fill", fx / "tpl_n1.pds", key, outdir, 8)
    prim = (outdir / f"{key}.pds").read_bytes()
    files = {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)}
    img = env.image("n1_run", files)
    n1 = len(env.lines)
    rig = env.boot(img, "n1_", None)
    bank_to_game(rig, shots=lambda t: env.shot(rig, f"n1_{t}", "N1 TO GAME on the planted Chikorita with an 8-entry ledger waiting: "
                                               + ("the loss screen" if t == "loss" else "the SENT TO GAME notice"),
                                               absent=["TOO MANY TRANSFERS", "SIDECAR FULL"]))
    log = [ln for ln in env.lines[n1:] if "xfer_down" in ln or "gen12: sidecar" in ln]
    for ln in log:
        print("  LOG", ln)
    rig.s.vsd_flush()
    allf = b.ledger_files(rig, img)
    print("  card files:", {Path(p).as_posix().split("/PokeDNA/")[1]: n for p, n in allf.items()})
    b.check(any(f"xfer_down {MORE}/{key}.01.pds: OK".lower() in ln.lower() for ln in log), f"log: 'gen12: xfer_down {MORE}/{key}.01.pds: OK'")
    after = b.fat_get_lfn(img, f"{XFER}/{key}.pds")
    b.check(sha(after) == sha(prim), f"primary sha1 before == after ({sha(prim)[:12]})")
    chunk = b.fat_get_lfn(img, f"{MORE}/{key}.01.pds")
    ents = ledger_entries(chunk)
    b.check(len(ents) == 1, f"more/{key}.01.pds holds exactly 1 entry (count {len(ents)})")
    b.check(ents and ents[0][3] == cell, "its orig80 == the real cell (the baseline's entry 0)")
    img2 = env.work / "n1_after.img"
    shutil.copyfile(img, img2)
    listing = dict(allf)
    rig2 = env.boot(img2, "n1t_", None)
    open_transfers_l(env, rig2, "n1_transfers", "N1: Transfers after the 9th send (8 planted + 1 new)",
                      claim=["TRANSFER RECORDS", "CHIKORITA from SILVER", "unproven"], absent=["TOO MANY TRANSFERS", MORE_TXT])
    save_state(rig2, "n1-transfers-9rows", "Fresh Emerald boot on the N1 card: TRANSFERS list with 9 rows (8 planted + the new send in more/)",
               "fixture fill tpl_n1 K 8 (tpl_n1 = the app's own ledger from TO GAME on Bank box 1 slot 0, empty card), config anim=0; vehicle "
               "(delta-artless + regsd patch), B, UP x3, UP x4, A, DOWN x5, A, A, A (TO GAME); fresh boot on the card after it: B, START, DOWN x18, A",
               env.fused)
    b.shot_listing(env, "n1_listing", f"/PokeDNA/xfer and /PokeDNA/xfer/more after the 9th send ({key}.pds + more/{key}.01.pds)", listing)


def scn_n2(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    key2, tpl = template(env, fx)
    (fx / "tpl.pds").write_bytes(tpl)
    outdir = fx / "n2_fillg3"
    run_fx(exe, "fill-g3", fx / "tpl.pds", key2, outdir, 8, 280)
    prim = (outdir / f"{key2}.pds").read_bytes()
    img = env.image("n2_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    rom = env.fuse_gb()
    n1 = len(env.lines)
    rig = env.boot(img, "n2_", rom)
    b.drop_to_game_boy(env, rig, "n2", shoot=False)
    env.shot(rig, "n2_after_drop", "N2: the first screen after A = transfer, 8 entries waiting (the vehicle then refuses the GB save write)",
             claim=["GAME BOY SAVE"], absent=["SIDECAR FULL"])
    save_state(rig, "n2-after-drop", "Red session: the 9th plain drop done (ledger chunk written), first screen after A",
               "fixture fill-g3 tpl K2 8 280 (tpl = the app's own ledger from the Bank Bulbasaur drop, empty card), config anim=0; fgb vehicle; "
               "the b536 drop_to_game_boy walk (B, DOWN, A, UP x3, UP x4, R x2, A, DOWN x3, A, DOWN x5, R x5, DOWN x4, RIGHT x4, A, A, A)", rom)
    log = [ln for ln in env.lines[n1:] if "gen12: sidecar" in ln]
    for ln in log:
        print("  LOG", ln)
    rig.s.vsd_flush()
    allf = b.ledger_files(rig, img)
    print("  card files:", {Path(p).as_posix().split("/PokeDNA/")[1]: n for p, n in allf.items()})
    b.check(not any("SIDECAR FULL" in ln for ln in env.lines[n1:]), "SIDECAR FULL never logged")
    b.check(any(f"gen12: sidecar {MORE}/{key2}.01.pds: OK".lower() in ln.lower() for ln in log), f"log: 'gen12: sidecar {MORE}/{key2}.01.pds: OK'")
    b.check(sha(b.fat_get_lfn(img, f"{XFER}/{key2}.pds")) == sha(prim), f"primary sha1 unchanged ({sha(prim)[:12]})")
    ents = ledger_entries(b.fat_get_lfn(img, f"{MORE}/{key2}.01.pds"))
    rec = ledger_entries(tpl)[0][3]
    print(f"  more/<K2>.01.pds entry: kind bit {ents[0][0]}, state {ents[0][1]}, claimed {ents[0][2]}")
    b.check(len(ents) == 1 and ents[0][3] == rec, "more/<K2>.01.pds: 1 entry, orig80 == the dropped record (the baseline's)")
    allcard = subprocess.run([str(b.gs._vsd_img_bin()), "list", str(img)], capture_output=True, text=True).stdout
    boxes = [ln.split()[0] for ln in allcard.splitlines() if "/bank/" in ln and ln.split()[0].lower().endswith(".box")]
    print("  bank files on the card:", [ln.split()[0] for ln in allcard.splitlines() if "/bank/" in ln])
    # the planted Bulbasaur lives in Bank box 3; a consumed cell leaves that box empty, and an empty box has no file (indirect proof)
    b.check(not boxes, f"no Bank box file on the card after the drop (the only planted cell, box 3 slot 1, was consumed): {boxes}")


def scn_r(env: "b.Env", args) -> None:
    import os
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    _, tpl = template(env, fx)
    (fx / "tpl.pds").write_bytes(tpl)
    sav = (env.roms / "Emerald.sav").read_bytes()
    rec1, item1, sl, cnt = pc_box1_slot(sav, 0)
    key = b.pc_first_key(sav, sl)
    print(f"  R: newest slot {sl} (counters {cnt}); pc_first_key {key}; PC box 1 slot 1 item {item1}")
    outdir = fx / "r_card"
    o80 = fx / "r_pc_b1s1.bin"
    o80.write_bytes(rec1)
    run_fx(exe, "fill-g3", fx / "tpl.pds", key, outdir, 8, 280)
    run_fx(exe, "entry-g3", fx / "tpl.pds", key, outdir, "01", o80)
    prim = (outdir / f"{key}.pds").read_bytes()
    img = env.image("r_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    n1 = len(env.lines)
    rig = env.boot(img, "r_", None)
    env.shot(rig, "r0_boot", "R: Emerald loaded with the 8-entry primary + a more/ entry for PC box 1 slot 1")
    rig.key("B", 300); rig.quiet()
    env.shot(rig, "r1_prompt", "R: the '1 POKEMON TRANSFERRED' prompt (the match came from more/)", claim=["TRANSFERRED"])
    rig.key("B", 300); rig.quiet()                     # B = keep both
    env.shot(rig, "r2_after_keep", "R: after B (keep both)")
    log = [ln for ln in env.lines[n1:] if "gen3: reconcile" in ln or "xfer: reconcile" in ln]
    for ln in log:
        print("  LOG", ln)
    rig.s.vsd_flush()
    b.check(any(f"{MORE}/{key}.01.pds updated (keep-asked)".lower() in ln.lower() for ln in log),
            f"log: 'gen3: reconcile: {MORE}/{key}.01.pds updated (keep-asked)'")
    b.check(sha(b.fat_get_lfn(img, f"{XFER}/{key}.pds")) == sha(prim), "primary sha1 unchanged")


def make_native_files(env, exe, fx: Path, n: int, tpl_path: Path) -> dict:
    files = {}
    for i in range(n):
        k = f"{0x1000000000000000 + i * 0x0101010101:016X}"
        files[f"{XFER}/{k}.pds"] = b.rekey_ledger(env, tpl_path.read_bytes(), k, native=True)
    return files


def scn_b(env: "b.Env", args) -> None:
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    key, tpl = n1_template(env, fx)
    tpl_path = fx / "tpl_n1.pds"
    tpl_path.write_bytes(tpl)
    cfg = {"/PokeDNA/config.cfg": b"anim=0\n"}
    # 65 one-entry files: the frame
    planted = make_native_files(env, exe, fx, 65, tpl_path)
    img = env.image("b65", {**cfg, **planted})
    names0 = {ln.split()[0] for ln in subprocess.run([str(b.gs._vsd_img_bin()), "list", str(img)], capture_output=True, text=True).stdout.splitlines() if ln.strip()}
    rig = env.boot(img, "b65_", None)
    open_transfers_l(env, rig, "b_capped", "(b): Transfers with 65 one-entry ledger files planted", claim=[MORE_TXT])
    rig.s.vsd_flush()
    # the whole image changes on any boot (journal, MIGRATED marker), so the proof is per planted file: all 65 byte-identical
    same = sum(1 for pth, data in planted.items() if sha(b.fat_get_lfn(img, pth)) == sha(data))
    names1 = {ln.split()[0] for ln in subprocess.run([str(b.gs._vsd_img_bin()), "list", str(img)], capture_output=True, text=True).stdout.splitlines() if ln.strip()}
    print("  files added by the boot + walk:", sorted(names1 - names0))
    b.check(same == 65 and not any(n.startswith(XFER + "/") and n.lower().endswith(".pds") and n not in planted for n in names1 - names0),
            f"all 65 planted ledger files byte-identical after the Transfers walk ({same}/65), no ledger file added")
    save_state(rig, "b-transfers-capped", "Fresh Emerald boot, 65 one-entry ledger files planted: TRANSFERS list with the footer 'More records not shown.'",
               "config anim=0 + 65 x rekey_ledger(tpl_n1, key_i, native=True) as /PokeDNA/xfer/<key_i>.pds (key_i = 0x1000000000000000 + i*0x0101010101); "
               "vehicle, B, START, DOWN x18, A", env.fused)
    # control: exactly 64 files
    img = env.image("b64", {**cfg, **make_native_files(env, exe, fx, 64, tpl_path)})
    rig = env.boot(img, "b64_", None)
    open_transfers_l(env, rig, "b64_ctl", "(b) control: exactly 64 files, footer must be absent", absent=[MORE_TXT])
    b.check(not rig.s.any_claim_failed, "64 files: footer 'More records not shown.' absent")
    # control: 10 files x 7 entries = 70 rows
    files = dict(cfg)
    for i in range(10):
        k = f"{0x2000000000000000 + i * 0x0101010101:016X}"
        d = fx / f"b70_{i}"
        run_fx(exe, "fill", tpl_path, k, d, 7)
        files.update(card_files(d))
    img = env.image("b70", files)
    rig = env.boot(img, "b70_", None)
    open_transfers_l(env, rig, "b70_ctl", "(b) control: 10 files x 7 entries = 70 rows, footer must show", claim=[MORE_TXT])
    b.check(not rig.s.any_claim_failed, "10 x 7 rows: footer 'More records not shown.' shown")


# ---------------------------------------------------------------------------------------------------------------
# L2c: RE-KEY ("Re-link record") on a chunk row (K1), on a stranded chunk (K2), refused onto a target with only .01 (K3)
# ---------------------------------------------------------------------------------------------------------------
KA = "1A2B3C4D5E6F7081"        # the stale file key: matches no PC mon (the key of PC box 1 slot 1 is new_key, read from the save)
STALE_TXT = "not linked"
FAILED_TXT = "SOME NOT APPLIED"


def card_snapshot(img: Path, prefix: str = XFER) -> dict:
    """{path: sha1} of every ledger file (.pds, also under more/) on the card image."""
    out = subprocess.run([str(b.gs._vsd_img_bin()), "list", str(img)], capture_output=True, text=True).stdout
    snap = {}
    for ln in out.splitlines():
        f = ln.split()
        if f and f[0].startswith(prefix + "/") and f[0].lower().endswith(".pds"):
            snap[f[0]] = sha(b.fat_get_lfn(img, f[0]))
    return snap


def chain_entries(img: Path, key: str) -> list:
    """Every entry (kind, state, claimed, orig80) of the chain <key>: primary, then more/<key>.NN.pds in order (absent files skipped)."""
    out = []
    for path in [f"{XFER}/{key}.pds"] + [f"{MORE}/{key}.{nn:02X}.pds" for nn in range(1, 4)]:
        try:
            out += ledger_entries(b.fat_get_lfn(img, path))
        except FileNotFoundError:
            pass
    return out


def k_setup(env, args, name: str, build) -> tuple:
    """Common set-up: fixtures exe, the native template, the stale record's PC mon. build(exe, fx, tpl_path, key_new, rec_path, outdir) fills outdir."""
    exe = build_fixtures(env.work)
    fx = Path(args.out).parent / "fixtures"
    _, tpl = n1_template(env, fx)
    tpl_path = fx / "tpl_n1.pds"
    tpl_path.write_bytes(tpl)
    sav = (env.roms / "Emerald.sav").read_bytes()
    rec1, _item, sl, _cnt = pc_box1_slot(sav, 0)
    new_key = b.pc_first_key(sav, sl)
    rec_path = fx / "k_pc_b1s1.bin"
    rec_path.write_bytes(rec1)
    outdir = fx / name
    if outdir.exists():
        shutil.rmtree(outdir)
    build(exe, fx, tpl_path, new_key, rec_path, outdir)
    print(f"  {name}: stale key {KA}, the PC box 1 slot 1 mon's own key (the RE-KEY target) {new_key}")
    return new_key, outdir


def k_open_row(env, rig, tag: str) -> int:
    """Gen 3 session -> Transfers; returns the index of the 'not linked' row (read from the frame), the cursor still on row 0."""
    rig.key("B", 300); rig.quiet()                     # first-run ROM prompt
    rig.key("START", 200); rig.quiet()
    for _ in range(18):
        rig.key("DOWN", 30)
    rig.quiet()
    rig.key("A", 300)
    rig.quiet(idle=400, cap=1500000)
    env.shot(rig, f"{tag}_list", f"{tag}: Transfers list before any choice, the stale row says '{STALE_TXT}'", claim=[STALE_TXT])
    hits = gb_claims.find(rig.s.screen.to_pil().convert("RGB"), STALE_TXT, proportional=True)
    hit = hits[0] if hits else None
    idx = round((hit[1] - 18) / 13) if hit else -1
    print(f"  {tag}: '{STALE_TXT}' at y={hit[1] if hit else None} -> row index {idx}")
    return idx


def k_rekey_buttons(env, rig, tag: str, idx: int, expect_fail: bool) -> None:
    """DOWN to the row, A (action popup), A on its first entry (Re-link record), START, A (confirm): the real buttons of RE-KEY -> apply."""
    for _ in range(idx):
        rig.key("DOWN", 40)
    rig.quiet()
    env.shot(rig, f"{tag}_selected", f"{tag}: cursor on the '{STALE_TXT}' row")
    rig.key("A", 200); rig.quiet()
    env.shot(rig, f"{tag}_popup", f"{tag}: the ACTION popup on that row, first entry 'Re-link record'", claim=["Re-link record"])
    rig.key("A", 200); rig.quiet()                     # the first entry = RE-KEY (the only action the row allows)
    env.shot(rig, f"{tag}_chosen", f"{tag}: Re-link record chosen (row shown as pending)")
    rig.key("START", 300); rig.quiet()
    env.shot(rig, f"{tag}_confirm", f"{tag}: APPLY CHANGES? 1 changes, 0 deletes", claim=["APPLY CHANGES?"])
    rig.key("A", 300)
    rig.quiet(idle=400, cap=3000000)                   # apply, then the re-walk
    if expect_fail == "summary":                       # L2d K4: the loop refused the row itself, no app_xfer_pid_rekey box
        env.shot(rig, f"{tag}_after_apply", f"{tag}: the only notice, the apply's summary", claim=[FAILED_TXT, "1 of 1 failed"], absent=["RE-LINK NOT FINISHED"])
    elif expect_fail == "dup":                         # B555-F4: the target already has a primary that is not our own cut-short move
        env.shot(rig, f"{tag}_refused", f"{tag}: first notice, NOT RE-LINKED with both lines of its text (the loop refused the row before any move)",
                 claim=["NOT RE-LINKED", "A record already exists there,", "or the card could not be read."], absent=["RE-LINK NOT FINISHED", "ALREADY LINKED"])
        rig.key("A", 300); rig.quiet(idle=400, cap=3000000)
        env.shot(rig, f"{tag}_after_apply", f"{tag}: second notice, the apply's summary", claim=[FAILED_TXT, "1 of 1 failed"])
    elif expect_fail:
        env.shot(rig, f"{tag}_refused", f"{tag}: first notice, app_xfer_pid_rekey refused the move (text for the Transfers screen: no 'Saved.')",
                 claim=["RE-LINK NOT FINISHED", "link move did not finish"], absent=["Saved"])
        rig.key("A", 300); rig.quiet(idle=400, cap=3000000)
        env.shot(rig, f"{tag}_after_apply", f"{tag}: second notice, the apply's summary", claim=[FAILED_TXT, "1 of 1 failed"])
    else:
        env.shot(rig, f"{tag}_after_apply", f"{tag}: the apply ended", absent=[FAILED_TXT, "failed"])


def k_log(env, n0: int, key_pat: str = "") -> list:
    log = [ln for ln in env.lines[n0:] if "reconcile" in ln or "xfer_chain" in ln or "rekey" in ln.lower()]
    for ln in log:
        print("  LOG", ln)
    return log


def scn_k1(env: "b.Env", args) -> None:
    def build(exe, fx, tpl, new_key, rec, outdir):
        run_fx(exe, "fill", tpl, KA, outdir, 8)                  # primary: 8 native entries
        run_fx(exe, "stale", tpl, KA, outdir, "01", rec)         # more/KA.01: the one stale-key entry
    new_key, outdir = k_setup(env, args, "k1_card", build)
    img = env.image("k1_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    snap0 = card_snapshot(img)
    ents0 = chain_entries(img, KA)
    b.check(len(ents0) == 9 and set(snap0) == {f"{XFER}/{KA}.pds", f"{MORE}/{KA}.01.pds"},
            f"K1 card before: chain {KA} = primary + .01, 9 entries ({len(ents0)}); files {sorted(snap0)}")
    n0 = len(env.lines)
    rig = env.boot(img, "k1_", None)
    idx = k_open_row(env, rig, "k1")
    b.check(idx >= 0, "K1: the 'not linked' row is on the list (the entry in .01 reads as a stale key)")
    save_state(rig, "k1-rekey-chunk-row", "Fresh Emerald boot, TRANSFERS list: chain of 9 (8 in the primary + 1 stale-key entry in more/<K>.01), the row says 'not linked'; cursor on row 1",
               "tpl_n1 (the app's own ledger from Bank box 1 slot 0 TO GAME) -> fixtures fill K 8 + stale K 01 <PC box 1 slot 1 record> (K = " + KA + "), config anim=0; "
               "vehicle (delta-artless + regsd patch), B, START, DOWN x18, A", env.fused)
    k_rekey_buttons(env, rig, "k1", idx, expect_fail=False)
    log = k_log(env, n0)
    rig.s.vsd_flush()
    snap1 = card_snapshot(img)
    ents1 = chain_entries(img, new_key)
    print("  card files after:", sorted(snap1))
    b.check(set(snap1) == {f"{XFER}/{new_key}.pds", f"{MORE}/{new_key}.01.pds"}, f"K1: after RE-KEY the card holds exactly {new_key}.pds + more/{new_key}.01.pds, old files gone: {sorted(snap1)}")
    b.check(len(ents1) == 9 and ents1 == ents0, f"K1: count {len(ents1)} == 9 and every entry (kind/state/claimed/orig80) equals the one before")
    b.check(any("apply" in ln and "rekeyed=1" in ln and "failed=0" in ln for ln in log), "K1: log 'reconcile: apply ... rekeyed=1 ... failed=0'")
    img2 = env.work / "k1_after.img"
    shutil.copyfile(img, img2)
    rig2 = env.boot(img2, "k1t_", None)
    open_transfers_l(env, rig2, "k1_transfers_after", "K1: Transfers on a fresh boot after the RE-KEY: the 9 entries are listed under the new key; no 'not linked' row left",
                      claim=["TRANSFER RECORDS"], absent=[STALE_TXT])


def scn_k2(env: "b.Env", args) -> None:
    def build(exe, fx, tpl, new_key, rec, outdir):
        run_fx(exe, "stale", tpl, KA, outdir, "01", rec)         # ONLY more/KA.01.pds: the primary is not there
    new_key, outdir = k_setup(env, args, "k2_card", build)
    img = env.image("k2_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    snap0 = card_snapshot(img)
    ents0 = chain_entries(img, KA)
    b.check(set(snap0) == {f"{MORE}/{KA}.01.pds"} and len(ents0) == 1, f"K2 card before: only more/{KA}.01.pds, 1 entry: {sorted(snap0)}")
    n0 = len(env.lines)
    rig = env.boot(img, "k2_", None)
    idx = k_open_row(env, rig, "k2")
    b.check(idx >= 0, "K2: the stranded chunk's entry is listed as 'not linked'")
    if idx < 0:
        return
    k_rekey_buttons(env, rig, "k2", idx, expect_fail=False)
    log = k_log(env, n0)
    rig.s.vsd_flush()
    snap1 = card_snapshot(img)
    ents1 = chain_entries(img, new_key)
    print("  card files after:", sorted(snap1))
    b.check(f"{MORE}/{new_key}.01.pds" in snap1 and not any(KA.lower() in p.lower() for p in snap1),
            f"K2: the entry now lives in more/{new_key}.01.pds, nothing is left under the old key: {sorted(snap1)}")
    b.check(len(ents1) == 1 and ents1 == ents0, "K2: the one entry survived unchanged (kind/state/claimed/orig80)")
    b.check(any("apply" in ln and "rekeyed=1" in ln and "failed=0" in ln for ln in log), "K2: log 'reconcile: apply ... rekeyed=1 ... failed=0'")
    img2 = env.work / "k2_after.img"
    shutil.copyfile(img, img2)
    rig2 = env.boot(img2, "k2t_", None)
    open_transfers_l(env, rig2, "k2_transfers_after", "K2: Transfers on a fresh boot after the RE-KEY: the surviving entry is listed (restorable), not 'not linked'",
                      claim=["TRANSFER RECORDS", "restorable"], absent=[STALE_TXT])


def scn_k3(env: "b.Env", args) -> None:
    def build(exe, fx, tpl, new_key, rec, outdir):
        run_fx(exe, "fill", tpl, KA, outdir, 8)
        run_fx(exe, "stale", tpl, KA, outdir, "01", rec)         # the whole source chain
        tgt = fx / "k3_target"
        if tgt.exists():
            shutil.rmtree(tgt)
        run_fx(exe, "fill", tpl, new_key, tgt, 9)                # target chain K': primary + .01 ...
        (tgt / f"{new_key}.pds").unlink()                        # ... of which only more/K'.01.pds stays on the card
        for pth in tgt.rglob("*.pds"):
            dst = outdir / pth.relative_to(tgt)
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(pth, dst)
    new_key, outdir = k_setup(env, args, "k3_card", build)
    img = env.image("k3_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    snap0 = card_snapshot(img)
    want = {f"{XFER}/{KA}.pds", f"{MORE}/{KA}.01.pds", f"{MORE}/{new_key}.01.pds"}
    b.check(set(snap0) == want, f"K3 card before: source chain whole + target with only .01: {sorted(snap0)}")
    n0 = len(env.lines)
    rig = env.boot(img, "k3_", None)
    idx = k_open_row(env, rig, "k3")
    b.check(idx >= 0, "K3: the 'not linked' row is on the list")
    if idx < 0:
        return
    k_rekey_buttons(env, rig, "k3", idx, expect_fail=True)
    save_state(rig, "k3-rekey-refused", "Fresh Emerald boot, TRANSFERS: RE-KEY onto a key that has only more/<K'>.01.pds was refused; the 'SOME NOT APPLIED / 1 of 1 failed' notice is on screen (after the 'LINK NOT UPDATED' one)",
               "fixtures: fill K 8 + stale K 01 (K = " + KA + ") plus fill K' 9 with the primary K'.pds removed (K' = the PC box 1 slot 1 mon's own key), config anim=0; "
               "vehicle, B, START, DOWN x18, A, DOWN x8 to the 'not linked' row, A, A, START, A, A", env.fused)
    log = k_log(env, n0)
    rig.s.vsd_flush()
    snap1 = card_snapshot(img)
    b.check(snap1 == snap0, f"K3: every ledger file byte-identical after the refusal ({len(snap1)}/{len(snap0)} files, same names and sha1)")
    b.check(any("apply" in ln and "rekeyed=0" in ln and "failed=1" in ln for ln in log), "K3: log 'reconcile: apply ... rekeyed=0 ... failed=1'")
    b.check(any("not surely absent" in ln for ln in log), "K3: log 'xfer_chain: rekey: the new key's files are not surely absent'")


def scn_k5(env: "b.Env", args) -> None:
    """B555: K1's fixture at 2 entries + .01, with the new key's primary already copied (a re-key cut after its first file):
    the same buttons must finish the move (rekeyed=1, failed=0), not say NOT RE-LINKED."""
    def build(exe, fx, tpl, new_key, rec, outdir):
        run_fx(exe, "fill", tpl, KA, outdir, 2)
        run_fx(exe, "stale", tpl, KA, outdir, "01", rec)
        run_fx(exe, "fill", tpl, new_key, outdir, 2)             # the half-done move: the new primary, same entries
        a = (outdir / f"{KA}.pds").read_bytes()
        n = (outdir / f"{new_key}.pds").read_bytes()
        assert len(a) == len(n) and a[18:] == n[18:], "K5 build: the new primary must equal the old one past the header"
    new_key, outdir = k_setup(env, args, "k5_card", build)
    img = env.image("k5_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    snap0 = card_snapshot(img)
    ents0 = chain_entries(img, KA)
    want = {f"{XFER}/{KA}.pds", f"{MORE}/{KA}.01.pds", f"{XFER}/{new_key}.pds"}
    b.check(len(ents0) == 3 and set(snap0) == want, f"K5 card before: old chain primary + .01 (3 entries: {len(ents0)}) and the new primary copied: {sorted(snap0)}")
    n0 = len(env.lines)
    rig = env.boot(img, "k5_", None)
    idx = k_open_row(env, rig, "k5")
    b.check(idx >= 0, "K5: the 'not linked' row is on the list")
    if idx < 0:
        return
    save_state(rig, "k5-rekey-resume", "Fresh Emerald boot, TRANSFERS list: old chain K (2 entries + 1 stale-key entry in more/<K>.01) and the new key's primary already copied (a re-key cut short); the 'not linked' row is there",
               "fixtures: fill K 2 + stale K 01 <PC box 1 slot 1 record> + fill K' 2 (K = " + KA + ", K' = the mon's own key), config anim=0; "
               "vehicle (delta-artless + regsd patch), B, START, DOWN x18, A", env.fused)
    k_rekey_buttons(env, rig, "k5", idx, expect_fail=False)
    log = k_log(env, n0)
    rig.s.vsd_flush()
    snap1 = card_snapshot(img)
    ents1 = chain_entries(img, new_key)
    print("  card files after:", sorted(snap1))
    b.check(set(snap1) == {f"{XFER}/{new_key}.pds", f"{MORE}/{new_key}.01.pds"}, f"K5: after RE-KEY the card holds exactly {new_key}.pds + more/{new_key}.01.pds: {sorted(snap1)}")
    b.check(len(ents1) == 3 and ents1 == ents0, f"K5: count {len(ents1)} == 3 and every entry equals the one before")
    b.check(any("apply" in ln and "rekeyed=1" in ln and "failed=0" in ln for ln in log), "K5: log 'reconcile: apply ... rekeyed=1 ... failed=0'")


def scn_k6(env: "b.Env", args) -> None:
    """B555-F4: the target key already holds a DIFFERENT primary (3 entries against the source chain's 9): not our cut-short move, so the box
    NOT RE-LINKED shows (both lines), the summary says 1 of 1 failed, and not one ledger file changes."""
    def build(exe, fx, tpl, new_key, rec, outdir):
        run_fx(exe, "fill", tpl, KA, outdir, 8)
        run_fx(exe, "stale", tpl, KA, outdir, "01", rec)         # the whole source chain: 9 entries
        run_fx(exe, "fill-g3", tpl, new_key, outdir, 3, 280)     # the foreign primary K'.pds: 3 Gen-3 entries of another species (its own records, no clash on the list)
    new_key, outdir = k_setup(env, args, "k6_card", build)
    img = env.image("k6_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    snap0 = card_snapshot(img)
    want = {f"{XFER}/{KA}.pds", f"{MORE}/{KA}.01.pds", f"{XFER}/{new_key}.pds"}
    b.check(set(snap0) == want and len(chain_entries(img, KA)) == 9 and len(chain_entries(img, new_key)) == 3,
            f"K6 card before: source chain whole (9 entries) + a foreign primary of 3 entries on the target key: {sorted(snap0)}")
    n0 = len(env.lines)
    rig = env.boot(img, "k6_", None)
    idx = k_open_row(env, rig, "k6")
    b.check(idx >= 0, "K6: the 'not linked' row is on the list")
    if idx < 0:
        return
    k_rekey_buttons(env, rig, "k6", idx, expect_fail="dup")
    save_state(rig, "k6-rekey-refused-dup", "Fresh Emerald boot, TRANSFERS: RE-KEY onto a key that already has a different primary was refused (NOT RE-LINKED box dismissed); the 'SOME NOT APPLIED / 1 of 1 failed' notice is on screen",
               "fixtures: fill K 8 + stale K 01 (K = " + KA + ") plus fill-g3 K' 3 280 (the foreign primary; K' = the PC box 1 slot 1 mon's own key), config anim=0; "
               "vehicle, B, START, DOWN x18, A, DOWN to the 'not linked' row, A, A, START, A, A", env.fused)
    log = k_log(env, n0)
    rig.s.vsd_flush()
    snap1 = card_snapshot(img)
    b.check(snap1 == snap0, f"K6: every ledger file byte-identical after the refusal ({len(snap1)}/{len(snap0)} files, same names and sha1)")
    b.check(any("apply" in ln and "rekeyed=0" in ln and "failed=1" in ln for ln in log), "K6: log 'reconcile: apply ... rekeyed=0 ... failed=1'")
    b.check(any("RE-KEY refused, target already exists" in ln for ln in log), "K6: log 'row N RE-KEY refused, target already exists'")


def scn_k4(env: "b.Env", args) -> None:
    def build(exe, fx, tpl, new_key, rec, outdir):
        run_fx(exe, "stale", tpl, KA, outdir, "02", rec)         # ONLY more/KA.02.pds: no .01, no primary (a gap)
    new_key, outdir = k_setup(env, args, "k4_card", build)
    img = env.image("k4_run", {"/PokeDNA/config.cfg": b"anim=0\n", **card_files(outdir)})
    snap0 = card_snapshot(img)
    b.check(set(snap0) == {f"{MORE}/{KA}.02.pds"}, f"K4 card before: only more/{KA}.02.pds (no .01, no primary): {sorted(snap0)}")
    n0 = len(env.lines)
    rig = env.boot(img, "k4_", None)
    idx = k_open_row(env, rig, "k4")
    b.check(idx >= 0, "K4: the orphan .02's entry is listed as 'not linked'")
    if idx < 0:
        return
    k_rekey_buttons(env, rig, "k4", idx, expect_fail="summary")
    log = k_log(env, n0)
    rig.s.vsd_flush()
    snap1 = card_snapshot(img)
    b.check(snap1 == snap0, f"K4: every ledger file byte-identical after the refusal ({len(snap1)}/{len(snap0)} files, same names and sha1)")
    b.check(any("apply" in ln and "rekeyed=0" in ln and "failed=1" in ln for ln in log), "K4: log 'reconcile: apply ... rekeyed=0 ... failed=1'")
    b.check(any("RE-KEY failed, no primary" in ln for ln in log), "K4: log 'row N RE-KEY failed, no primary' (the gap test)")


SCENARIOS = {"fix": scn_fix, "c": scn_c, "d": scn_d, "explore": scn_explore, "n1": scn_n1, "n2": scn_n2, "r": scn_r, "b": scn_b, "k1": scn_k1, "k2": scn_k2, "k3": scn_k3, "k4": scn_k4, "k5": scn_k5, "k6": scn_k6}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("scenario", choices=sorted(SCENARIOS))
    ap.add_argument("--vehicle", required=True)
    ap.add_argument("--elf", required=True)
    ap.add_argument("--out", default=str(ROOT / "tmp" / "b547-out" / "frames"))
    a = ap.parse_args()
    env = b.Env(a)
    SCENARIOS[a.scenario](env, a)
    print("RESULT", "FAIL" if b.FAILS else "OK", f"({len(b.FAILS)} failed)")
    return 1 if b.FAILS else 0


if __name__ == "__main__":
    sys.exit(main())

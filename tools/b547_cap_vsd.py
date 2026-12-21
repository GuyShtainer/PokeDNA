#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b547_cap_vsd.py -- B547 L2p/L2b: the emulator runner for the no-limit ledger chains, on the virtual SD (VSD).

Vehicle: delta-artless + tools/perf_vsd/regsd_vehicle.patch (see tools/b536_sd_vsd.py); this runner reuses its Env and
helpers (check, fuse_gb, image, boot, shot, fat_get_lfn, rekey_ledger, ledger_files, drop_to_game_boy, learn_ledger,
shot_listing, open_transfers, pc_first_key). One subcommand per scenario.

  fix       build tools/b547_fixtures.c, run each command once into --out/fixtures/ (the self-check lines print)
  c         (c) parcel cap: items.pdp with 16 entries; the item menu's Gen-3 Bag row refuses (frame c_parcel_full)
  d         (d) PC-sourced send: Emerald PC box 1 slot 1 -> Bank -> Red (frames d1-d3 + CHECKs); the check-side mutant
            (compare against PC box 1 slot 2) must FAIL

usage: b547_cap_vsd.py {fix|c|d} --vehicle X.gba --elf X.elf [--out DIR]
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


SCENARIOS = {"fix": scn_fix, "c": scn_c, "d": scn_d, "explore": scn_explore}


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

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b514_gb_proofs.py -- B513-R: Gen-2 fruit-tree wording shots and the Gen-1/2 re-give proofs (mGBA, test tooling only).

The vehicle is a delta-artless image copied to <out>/vehicle/pokedna-delta-artless.gba (so a gate that runs `make clean` in the
tree cannot delete it).  Frames and saves live under <MAIN>/tmp/b513-r-out/ (never the repo).

    /usr/local/bin/python3 tools/b514_gb_proofs.py tree-shots gold|crystal
    /usr/local/bin/python3 tools/b514_gb_proofs.py person-daily          (Crystal: a person DAILY row, text unchanged)
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import b514f_shots as f  # noqa: E402
import b509_crystal_proofs as bp  # noqa: E402

MAIN = bp.MAIN
OUT = Path(os.environ["B514_OUT"]) if os.environ.get("B514_OUT") else MAIN / "tmp" / "b513-r-out"   # B535: a lane points it at its own out dir
VEHICLE = OUT / "vehicle"
f.ROOT = VEHICLE            # Panel2 fuses ROOT/pokedna-delta-artless.gba
f.OUT = OUT / "shots" / "tree"


def save_state(p: "f.Panel2", set_name: str, name: str, what: str, recipe: str) -> None:
    import b509_shots as b9

    class R:
        pass
    r = R()
    r.s, r.image = p.s, p.out / f"{p.tag}_{p.game}.gba"
    b9.save_state(r, set_name, name, what, recipe)


def save_retail_state(core, set_name: str, name: str, what: str, recipe: str, rom: Path, png=None) -> None:
    """A retail-core state (keyed by the ROM's sha1) + its MAP row; `core` is an mgba core (core.save_raw_state)."""
    import datetime
    import pdna_states as ps
    path = ps.state_path(set_name, name)
    path.parent.mkdir(parents=True, exist_ok=True)
    ps.atomic_write(path, bytes(core.save_raw_state()))
    ps.write_map_row(set_name, {"name": name, "what it shows": what, "kind": "retail", "fits": ps.fingerprint("retail", rom),
                                "recipe": recipe.replace("|", "/"), "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()})
    if png is not None:
        import shutil
        shutil.copyfile(png, path.with_suffix(".png"))
    print(f"  [state] {set_name}/{name}")


def cmd_tree_shots(game: str) -> int:
    sav = f.placed_save(game)
    p = f.Panel2(game, sav, f.OUT / game, "n")
    boot = "boot, START, DOWN x16, A, A (view), START (panel)"
    p.open_panel()
    p.key("RIGHT", settle=60)
    p.shot("01_trees_ready", f"{game}: Trees tab, cursor on the Fruit tree row (ready): detail 'Fruit tree: has fruit.' 'A=mark picked'")
    p.key("A", settle=60)
    p.shot("02_dialog_ready", f"{game}: A on the ready tree: the FRUIT TREE dialog, 'Its fruit shows as picked.'")
    save_state(p, "map-names", f"{game}-tree-dialog", f"{game} Route 29 panel, Trees tab: FRUIT TREE dialog open on the ready tree (3M line)",
               boot + ", RIGHT x1, A")
    p.key("A", settle=60)
    p.shot("03_caution", f"{game}: A (YES): the one-per-visit CAUTION")
    p.key("A", settle=60)
    p.s.run(300)
    p.shot("04_trees_picked", f"{game}: the row after the flip: 'today', detail 'picked today.' 'A=fruit again'")
    p.key("A", settle=60)
    p.shot("05_dialog_picked", f"{game}: A on the picked tree: the FRUIT TREE dialog, 'It has fruit again today.'")
    p.key("A", settle=60)
    p.s.run(300)
    p.shot("06_trees_back", f"{game}: after A (YES): the row is ready again")
    p.key("SEL", settle=60)
    p.key("A", settle=40)
    p.key("B", settle=60)
    p.s.run(2500)
    p.key("DOWN", 3)
    p.key("A", settle=60)
    p.s.run(2500)
    p.shot("07_list_tree", f"{game}: full-screen People list, first row Fruit tree")
    p.key("A", settle=60)
    p.shot("08_list_dialog", f"{game}: full-screen dialog on the Fruit tree row (FRUIT TREE, ready: 'Its fruit shows as picked.')")
    return 0


def cmd_person_daily(args: list) -> int:
    """Crystal National Park gate (10,15): the officer's DAILY row; the person dialog text must be unchanged."""
    x, y = (int(args[0]), int(args[1])) if len(args) >= 2 else (4, 5)
    out = f.OUT / "crystal-gate"
    out.mkdir(parents=True, exist_ok=True)
    dst = out / "gate.sav"
    f.surgery("crystal", bp.CORPUS / "Crystal.sav", dst, [["warp2x", "10", "15", str(x), str(y)]])
    p = f.Panel2("crystal", dst, out, "g")
    p.open_panel()
    p.shot("01_people", "crystal: National Park gate (10,15), People, this map")
    p.key("DOWN", 3, settle=40)
    p.shot("02_daily_row", "crystal: the Gate officer DAILY row (ready): detail 'Daily gift:' 'ready to give.' 'A=mark given' (person words)")
    p.key("A", settle=60)
    p.shot("03_daily_dialog", "crystal: A on the person DAILY row: the DAILY GIFT dialog, 'This person gives one gift a day.' (unchanged)")
    p.key("B", settle=60)
    return 0


# ------------------------------------------------------------------ B2: Route 29 tree, both directions ----------------
import b509_crystal_proofs as _bp  # noqa: E402

TREE = {"gold": dict(rom="Gold.gbc", sav="Gold.sav", trees=0x27D9, mirror=0x106B, daily=0x27D0),
        "crystal": dict(rom="Crystal.gbc", sav="Crystal.sav", trees=0x27B5, mirror=0x19B5, daily=0x27AC)}


def panel_flip_tree(game: str, sav_path: Path, out: Path, tag: str):
    """Boot delta on `sav_path`, flip the Fruit tree row (A, A, A through dialog/caution/confirm), return (image before, after)."""
    base = sav_path.read_bytes()
    p = f.Panel2(game, sav_path, out, tag)
    p.open_panel()
    p.key("RIGHT", settle=60)
    p.shot("01_row", f"{game}: Trees tab, Fruit tree row before the flip")
    pp = _bp.Panel.__new__(_bp.Panel)       # reuse find_images / image on this session
    pp.s = p.s
    hits = [h for h in pp.find_images(base) if pp.image(h) == base[:0x8000]]   # Gold's .sav = 0x8000 image + a 48 B RTC footer
    if not hits:
        raise SystemExit("no pristine resident image found")
    h0 = hits[0]
    before = pp.image(h0)
    for k, n in enumerate(("dialog", "caution")):
        p.key("A", settle=60)
        p.shot(f"02_{k}_{n}", f"{game}: A press {k + 1} ({n})")
    p.key("A", settle=60)
    p.s.run(300)
    p.shot("03_after", f"{game}: row after the flip")
    after = pp.image(h0)
    return before, after, p


# The Gold fruit-tree flip changes exactly these image bytes (B520 as-built review, 2026-12-14): the primary copy and its mirror
# (primary - 0x176E): wDailyFlags1 (the pending all-trees reset), the tree byte and the two bytes after it.
# Crystal (B535, measured twice on 2026-12-15 on the delta-artless vehicle, Route 29 tile 10,2): the same three bytes in the primary
# copy and in its mirror (primary - 0xE00): wDailyFlags1 0x27AC (bit 4 set), the tree byte 0x27B5 (0 -> 1) and the byte after it
# 0x27B6 (4 -> 0).
EXPECT_TREE_DIFF = {"gold": frozenset({0x27D0, 0x27D9, 0x27DB, 0x27DC, 0x1062, 0x106B, 0x106D, 0x106E}),
                    "crystal": frozenset({0x27AC, 0x27B5, 0x27B6, 0x19AC, 0x19B5, 0x19B6})}


def tree_diff_problems(game: str, before: bytes, after: bytes) -> list:
    """Why the before/after image pair is not the expected flip: [] when exactly the pinned offsets changed (no pinned set -> one note)."""
    changed = {i for i, (x, y) in enumerate(zip(before, after)) if x != y}
    want = EXPECT_TREE_DIFF.get(game)
    if want is None:
        return [f"{game}: no pinned offset set, nothing asserted"]
    out = [f"missing 0x{i:04X}" for i in sorted(want - changed)] + [f"unexpected 0x{i:04X}" for i in sorted(changed - want)]
    return out


def cmd_tree_diff(game: str) -> int:
    t = TREE[game]
    out = OUT / "b2" / game / "reset"
    out.mkdir(parents=True, exist_ok=True)
    sav = placed_b2(game)
    before, after, _ = panel_flip_tree(game, sav, out, "d")
    print(game, "tree bytes before", before[t["trees"]:t["trees"] + 4].hex(), "daily", before[t["daily"]:t["daily"] + 1].hex())
    for ln in _bp.diff_lines(before, after):
        print("IMG", ln)
    print(game, "differing bytes:", sum(x != y for x, y in zip(before, after)))
    problems = tree_diff_problems(game, before, after)
    for pr in problems:
        print("TREE-DIFF", pr)
    return 1 if problems and game in EXPECT_TREE_DIFF else 0


FIXSUM_C = r"""
#include <stdio.h>
#include <stdint.h>
#include "gen2_save.h"
/* fixsum GAME(gs|crystal) FILE: recompute the repo's own primary + backup checksums over FILE (in place), print old -> new. */
int main(int c, char** v) {
  static uint8_t b[65536]; FILE* f = fopen(v[2], "rb"); if (!f) return 2; size_t n = fread(b, 1, sizeof b, f); fclose(f);
  G2Version ver = v[1][0] == 'c' ? G2_VER_CRYSTAL : G2_VER_GS; (void)n;
  uint32_t po = g2_checksum_primary_off(ver), bo = g2_checksum_backup_off(ver);
  uint16_t p = g2_checksum_primary(b, ver), q = g2_checksum_backup(b, ver);
  printf("primary @0x%X %02X%02X -> %04X ; backup @0x%X %02X%02X -> %04X\n", po, b[po + 1], b[po], p, bo, b[bo + 1], b[bo], q);
  b[po] = p & 255; b[po + 1] = p >> 8; b[bo] = q & 255; b[bo + 1] = q >> 8;
  f = fopen(v[2], "wb"); fwrite(b, 1, n, f); fclose(f); return 0;
}
"""


def fix_sums(game: str, sav: bytes, work: Path) -> bytes:
    """The repo's own g2_checksum_primary/backup, stored back over `sav` (the panel image carries stale sums until its close)."""
    import subprocess
    exe = work / "fixsum"
    if not exe.exists():
        (work / "fixsum.c").write_text(FIXSUM_C)
        r = subprocess.run(["cc", "-std=c11", "-I", str(HERE.parent / "source"), str(work / "fixsum.c"),
                            str(HERE.parent / "source" / "gen2_save.c"), "-o", str(exe)], capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("fixsum build: " + r.stderr[-300:])
    tmp = work / f"fix_{game}.sav"
    tmp.write_bytes(sav)
    r = subprocess.run([str(exe), "gs" if game == "gold" else "crystal", str(tmp)], capture_output=True, text=True)
    print("   fixsum:", r.stdout.strip())
    return tmp.read_bytes()


class Retail2:
    """Retail Gold/Crystal in mGBA, RTC pinned to a Tuesday, over _bp.Crystal's helpers (ROM chosen per game)."""

    def __init__(self, game: str, sav: bytes, out: Path, tag: str) -> None:
        import datetime
        gr = _bp.need_gb_roundtrip()
        self.game, self.out, self.tag, self.n = game, out, tag, 0
        out.mkdir(parents=True, exist_ok=True)
        sp = out / f"{tag}_in.sav"
        sp.write_bytes(sav)
        self.g = gr.GbDriver(_bp.CORPUS / TREE[game]["rom"], sp, vendor=_bp.VENDOR, log=lambda *a, **k: None, rtc=_bp.RTC_TUESDAY)
        self.c = _bp.Crystal.__new__(_bp.Crystal)       # borrow continue_game / talk / save_in_game / shot / text
        self.c.gr, self.c.out, self.c.g, self.c.tag, self.c.n = gr, out, self.g, tag, 0

    def talk(self, face: str) -> list:
        c = self.c
        c.continue_game()
        seen = c.talk(face, presses=6)
        return seen

    def save(self) -> bytes:
        self.c.save_in_game()
        return self.g.save_bytes()[:0x8000]

    def bag_berries(self) -> int:
        return -1


def placed_b2(game: str) -> Path:
    """Route 29 (24.3) block (5,1) = tile (10,2): the fruit tree object is at tile (12,2) (read from the retail object table)."""
    dst = OUT / "b2" / game / "b2_base.sav"
    dst.parent.mkdir(parents=True, exist_ok=True)
    f.surgery(game, _bp.CORPUS / TREE[game]["sav"], dst, [["warp2x", "24", "3", "5", "1"]])
    return dst


def cmd_tree_proof(game: str, face: str) -> int:
    t = TREE[game]
    out = OUT / "b2" / game
    out.mkdir(parents=True, exist_ok=True)
    base = placed_b2(game).read_bytes()
    # step 0: a retail-written base.  The corpus saves carry a stale daily-reset timer, so the game's own reset fires at every
    # boot and would undo any panel flip.  One retail boot + in-game save on the pinned day sets the timer; later boots that day
    # do not reset.
    ra = Retail2(game, base, out, "y")                     # retail save no. 1: stamps the daily-reset timer (measured on Gold:
    ra.c.continue_game()                                   # one save is not enough, the next boot still clears bit 4)
    sa = ra.save()
    r0 = Retail2(game, sa, out, "z")
    r0.c.continue_game()
    wdelta = {"gold": 0xB198, "crystal": 0xB472}[game]      # save offset -> WRAM address (found by a 64-byte probe at run time)
    r0.c.poke(t["daily"] + wdelta, 0x10)                    # the retail save only stamps its reset timer once the day's flag is set
    s1 = r0.save()
    s0 = s1                                                 # tree ready, bit 4 set (this day's reset done)
    (out / "s0.sav").write_bytes(s0)
    print(game, "S0 (retail-saved, no talk): tree bytes", s0[t["trees"]:t["trees"] + 4].hex(), "daily", hex(s0[t["daily"]]))
    # (d) reverse: S0 (tree ready) -> picked in the panel
    before, after, _p = panel_flip_tree(game, out / "s0.sav", out, "d")
    for ln in _bp.diff_lines(before, after):
        print("D-IMG", ln)
    picked = fix_sums(game, after, out)
    (out / "picked.sav").write_bytes(picked)
    # (a) control: retail talk on the picked save gives nothing
    r = Retail2(game, picked, out, "a")
    print("A control talk:")
    for ln in r.talk(face):
        print("   ", ln)
    # (b) picked -> ready in the panel
    before2, after2, _p2 = panel_flip_tree(game, out / "picked.sav", out, "b")
    for ln in _bp.diff_lines(before2, after2):
        print("B-IMG", ln)
    ready = fix_sums(game, after2, out)
    (out / "ready.sav").write_bytes(ready)
    # (c) retail talk on the ready save, then save in game
    r2 = Retail2(game, ready, out, "c")
    print("C talk:")
    for ln in r2.talk(face):
        print("   ", ln)
    post = r2.save()
    (out / "post.sav").write_bytes(post)
    # control: the same ready save, booted and saved in game with NO talk (the corpus saves were never written by retail, so the
    # first retail save rewrites map/clock bytes; talk-vs-control isolates the berry)
    r3 = Retail2(game, ready, out, "k")
    r3.c.continue_game()
    ctl = r3.save()
    (out / "control.sav").write_bytes(ctl)
    lo = [(a, b_) for a, b_ in ((0x1209, 0x1F10), (0x2009, 0x2D70))]
    n = 0
    for i, (x, y) in enumerate(zip(ctl, post)):
        if x != y and any(a <= i < b_ for a, b_ in lo):
            print(f"C-VS-CONTROL 0x{i:04X}: {x:02X} -> {y:02X}")
            n += 1
    print("C-VS-CONTROL total", n, "bytes in the game-data spans")
    return 0



def cmd_tree_where(game: str) -> int:
    """Where is the Route 29 tree?  Trees tab, START = go there, A = the place dialog names the cell."""
    out = OUT / "b2" / game / "where"
    p = f.Panel2(game, placed_b2(game), out, "w")
    p.open_panel()
    p.key("RIGHT", settle=60)
    p.key("START", settle=600)
    p.shot("01_there", f"{game}: START on the tree row (map view)")
    p.key("A", settle=90)
    p.shot("02_dialog", f"{game}: A in the map view, the place dialog")
    return 0



def cmd_tree_states(game: str) -> int:
    """Retail-core states (keyed by the ROM sha1): standing beside the Route 29 tree, the day's tree picked / ready."""
    out = OUT / "b2" / game
    for tag in ("picked", "ready"):
        r = Retail2(game, (out / f"{tag}.sav").read_bytes(), out / "states", tag[:2])
        c = r.c
        c.continue_game()
        c.g.step(16 * 1 + 2, "RIGHT")
        c.g.step(20)
        shot = c.shot("beside_tree")
        rom = _bp.CORPUS / TREE[game]["rom"]
        save_retail_state(c.g._core, "gift-proofs", f"{game}-route29-tree-{tag}",
                          f"Retail {game.title()}, Route 29, standing beside the fruit tree, tree {tag} (RTC 2026-01-06 10:00 pinned): A talks to it",
                          f"{tag}.sav = corpus {TREE[game]['sav']} + warp2x 24 3 5 1, two retail in-game saves (stamp the daily timer), panel-flipped, sums re-stored; boot, continue, RIGHT x1",
                          rom, png=shot)
    return 0


def cmd_red_potion() -> int:
    """B3: Red Route 1 Youngster (flag 960 = bit 0 of d7bf, wEventFlags d747): clear it in WRAM, save in game (the SRAM offset of
    the flag is measured by that diff), talk (a second Potion), save again and diff.  Game side only (G2 has not merged)."""
    import gb_retail_gate as grg
    gr = _bp.need_gb_roundtrip()
    out = OUT / "b3"
    out.mkdir(parents=True, exist_ok=True)
    binary = grg.build_tool(out)
    rom = _bp.CORPUS / "Red.gb"
    placed = out / "placed.sav"
    rc, _so, se = grg.run_surgery(binary, _bp.CORPUS / "Red.sav", placed, [["warp1x", "12", "2", "13"]], rom=rom)
    if rc:
        raise SystemExit("surgery: " + se)
    base = placed.read_bytes()
    drv = gr.GbDriver(rom, placed, vendor=_bp.VENDOR, log=lambda *a, **k: None, rtc=_bp.RTC_TUESDAY)
    c = _bp.Crystal.__new__(_bp.Crystal)
    c.gr, c.out, c.g, c.tag, c.n = gr, out, drv, "r", 0

    def save_gen1(downs: int = 4) -> None:       # the START menu remembers its cursor: 4 downs the first time, 0 afterwards
        drv.tap("START"); drv.step(30)
        for _ in range(downs):                   # POKeDEX, POKeMON, ITEM, PLAYER, SAVE
            drv.tap("DOWN"); drv.step(6)
        drv.tap("A"); drv.step(60)
        c.shot("save_ask")
        drv.tap("A"); drv.step(60)
        c.shot("save_over")
        for _ in range(8):
            drv.tap("A"); drv.step(120)
            if "saved" in c.text().lower():
                break
        c.shot("saved")
        drv.tap("B"); drv.step(30)

    c.continue_game()
    print("pos map", hex(drv.read_mem(0xD35E, 1)[0]), "y", drv.read_mem(0xD361, 1)[0], "x", drv.read_mem(0xD362, 1)[0])
    flag_addr = 0xD747 + 960 // 8
    for i in range(1, 8):                        # freeze every NPC (movement byte C2x6 = 0xFF stay) so the talk is repeatable
        c.poke(0xC206 + 0x10 * i, 0xFF)
    drv.step(30)
    print("sprites (y,x screen px):", [(i, drv.read_mem(0xC104 + 0x10 * i, 1)[0], drv.read_mem(0xC106 + 0x10 * i, 1)[0], drv.read_mem(0xC102 + 0x10 * i, 1)[0]) for i in range(0, 4)])
    before = drv.read_mem(flag_addr, 1)[0]
    print(f"flag 960 at WRAM 0x{flag_addr:04X} = 0x{before:02X} (bit 0 = {before & 1}); Potion count before: bag n = {drv.read_mem(0xD31C, 1)[0]}")
    c.poke(flag_addr, before & ~1)
    save_gen1()
    cleared = drv.save_bytes()[:0x8000]
    (out / "cleared.sav").write_bytes(cleared)
    d1 = [(i, x, y) for i, (x, y) in enumerate(zip(base, cleared)) if x != y and 0x2598 <= i < 0x3524]
    print("SAVE1 data-span diff (placed -> saved with bit 0 cleared):", [f"0x{i:04X}: {x:02X}->{y:02X}" for i, x, y in d1])
    # state: beside the Youngster, flag clear, before the talk
    drv.step(20)
    shot = c.shot("beside_youngster")
    save_retail_state(drv._core, "gift-proofs", "red-route1-youngster",
                      "Retail Red, Route 1 beside the Youngster (tile 4,26), flag 960 cleared in WRAM and saved: A talks (RIGHT first) and a second Potion arrives",
                      "Red.sav + warp1x 12 2 13; boot, continue; poke d7bf bit 0 clear; START, DOWN x4, A (save), A, A..", rom, png=shot)
    for _ in range(2):                           # walk up beside the (frozen) Youngster at tile 5,24
        drv.tap("UP"); drv.step(40)
    print("after walk: y", drv.read_mem(0xD361, 1)[0], "x", drv.read_mem(0xD362, 1)[0])
    seen = c.talk("RIGHT", presses=9)
    for _ in range(3):
        drv.tap("B"); drv.step(40)
    c.shot("after_talk")
    for ln in seen:
        print("   ", ln)
    print("flag after talk", hex(drv.read_mem(flag_addr, 1)[0]), "bag n", drv.read_mem(0xD31C, 1)[0])
    save_gen1(0)
    post = drv.save_bytes()[:0x8000]
    (out / "post.sav").write_bytes(post)
    d2 = [(i, x, y) for i, (x, y) in enumerate(zip(cleared, post)) if x != y and 0x2598 <= i < 0x3524]
    print("SAVE2 data-span diff (cleared -> after talk + save):", [f"0x{i:04X}: {x:02X}->{y:02X}" for i, x, y in d2])
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if a and a[0] == "tree-shots":
        sys.exit(cmd_tree_shots(a[1]))
    if a and a[0] == "person-daily":
        sys.exit(cmd_person_daily(a[1:]))
    if a and a[0] == "tree-diff":
        sys.exit(cmd_tree_diff(a[1]))
    if a and a[0] == "tree-proof":
        sys.exit(cmd_tree_proof(a[1], a[2] if len(a) > 2 else "RIGHT:1"))
    if a and a[0] == "tree-where":
        sys.exit(cmd_tree_where(a[1]))
    if a and a[0] == "tree-states":
        sys.exit(cmd_tree_states(a[1]))
    if a and a[0] == "red-potion":
        sys.exit(cmd_red_potion())
    raise SystemExit(__doc__)

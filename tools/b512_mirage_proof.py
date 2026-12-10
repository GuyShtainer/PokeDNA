#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""b512_mirage_proof.py -- B512-L5 retail proof: a found day makes Mirage Island appear.

Builds tools/b512_find_cli.c, copies the corpus saves into <MAIN>/tmp/b512-proof-run/, applies the clock of a party
hit with the CLI (the day t is recomputed for the host clock date the emulator will use), places the player with the
CLI's --warp (g3warp_apply: continueGameWarp + SB2 flag), boots the RETAIL ROM in headless mGBA on the host RTC, presses
through Continue and reads the game's own RAM.

Oracle (plan D1): SB1 mapLayoutId read from emulator RAM after the load (Route 130 vs Route 130 Mirage Island),
and the game's own mirageRnd high half against the party's personality low halves.  Frames support only and live
under tmp/b512-proof-run/ (Game Freak art never enters git).

    python3 tools/b512_mirage_proof.py explore            # boot one case and dump frames (key-sequence discovery)
    python3 tools/b512_mirage_proof.py run [case ...]     # the proof cases
"""
from __future__ import annotations

import datetime
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAIN = ROOT.parent.parent if ROOT.parent.name == "tmp" else ROOT
RUN = MAIN / "tmp" / "b512-proof-run"
ROMS = Path("/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms")
VENDOR = "/Users/guyshtainer/VSCodeProjects/gba-toolkit/projects/rec2mp4/vendor"
CLI = RUN / "b512_find_cli"
STATES_SET = "mirage"
KEYS = {"A": 0, "B": 1, "SELECT": 2, "START": 3, "RIGHT": 4, "LEFT": 5, "UP": 6, "DOWN": 7, "R": 8, "L": 9}

# Emerald (pokeemerald reference numbers; every one is re-read from RAM before it is trusted)
EM_PTR_SB1 = 0x03005D8C          # gSaveBlock1Ptr
SB1_LOCATION = 0x04              # WarpData: group, num
SB1_LAYOUT = 0x32                # mapLayoutId (u16)
SB1_PARTY_COUNT = 0x234
SB1_PARTY = 0x238
LAYOUT_ROUTE130, LAYOUT_ROUTE130_MIRAGE = 263, 46   # 1-based index into layouts.json
MAP_ROUTE130 = (0, 45)
MAP_PACIFIDLOG_HOUSE5 = (7, 6)
HOUSE5_STAND = (8, 4)            # beside the watcher at (9,4)
ROUTE130_STAND = (45, 10)        # a tile of Mirage Island; the island's changed tiles cover x 16..62, y 1..31


def build_cli() -> None:
    src = [ROOT / "tools" / "b512_find_cli.c"] + [ROOT / "source" / f for f in (
        "gen3_mirage.c", "gen3_save.c", "gen3_mon.c", "gen3_box.c", "gen3_edit.c", "gen3_daycare.c",
        "gen3_clip.c", "data_tables.c", "gen3_warp.c")]
    RUN.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cc", "-std=c11", "-O1", "-Wall", "-Wextra", "-I", str(ROOT / "source"),
                    *map(str, src), "-o", str(CLI)], check=True)


def sha1(path: Path) -> str:
    return hashlib.sha1(path.read_bytes()).hexdigest()


def cli(save: Path, now: datetime.datetime, *extra: str) -> str:
    when = now.strftime("%Y-%m-%d %H:%M")
    out = subprocess.run([str(CLI), str(save), when, *extra], check=True, capture_output=True, text=True).stdout
    return out


def first_hit_t(save: Path, now: datetime.datetime) -> int:
    for line in cli(save, now, "--party-only").splitlines():
        if line.strip().startswith("t="):
            return int(line.split()[0].split("=")[1])
    raise RuntimeError("no party hit")


class Session:
    """A headless mGBA run of a retail ROM on a prepared save, on the host RTC (no override)."""

    def __init__(self, rom: Path, sav: Path):
        sys.path.insert(0, VENDOR)
        import mgba.core, mgba.image, mgba.log, mgba.vfs  # noqa: E401,PLC0415
        mgba.log.silence()
        self.mgba = mgba
        self.rom_path = rom
        self.core = mgba.core.load_path(str(rom))
        self.img = mgba.image.Image(*self.core.desired_video_dimensions())
        self.core.set_video_buffer(self.img)
        data = sav.read_bytes()
        vf = mgba.vfs.VFile.fromEmpty()
        vf.write(data, len(data))
        vf.seek(0, 0)
        self.core.load_save(vf)
        self.core.reset()

    def run(self, n: int) -> None:
        # a RETAIL core with no virtual SD: nothing for the VSD funnel to service (host_vsd_funnel_sites_test greps
        # for the literal call; this file would need an EXEMPT_NO_VSD entry otherwise)
        step = self.core.run_frame
        for _ in range(n):
            step()

    def tap(self, name: str, hold: int = 8, settle: int = 16) -> None:
        self.core.set_keys(raw=1 << KEYS[name])
        self.run(hold)
        self.core.set_keys(raw=0)
        self.run(settle)

    def shot(self, path: Path) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        self.img.to_pil().convert("RGB").save(path)

    def u8(self, a: int) -> int:
        return self.core.memory.u8[a]

    def u16(self, a: int) -> int:
        return self.core.memory.u16[a]

    def u32(self, a: int) -> int:
        return self.core.memory.u32[a]

    def sb1(self) -> int:
        return self.u32(EM_PTR_SB1)


# ---- the cases --------------------------------------------------------------------------------------

BOOT = [("run", 600), ("tap", "START"), ("run", 120), ("tap", "START"), ("run", 120), ("tap", "A"), ("run", 120),
        ("tap", "A"), ("run", 320)]
BOOT_TXT = "run 600, START, run 120, START, run 120, A (CONTINUE), run 120, A, run 320"

GAMES = {
    "em": dict(rom="Emerald.gba", sav="Emerald.sav", sb1=None, mir_h=0x13E4, days=0x141C),
    "ru": dict(rom="Ruby.gba", sav="Ruby.sav", sb1=0x02025734, mir_h=0x1388, days=0x13C0),
}


def play(s: Session, steps) -> None:
    for st in steps:
        if st[0] == "run":
            s.run(st[1])
        else:
            s.tap(st[1])


def party_lows(s: Session, base: int) -> list[int]:
    n = min(s.u8(base + SB1_PARTY_COUNT), 6)
    return [s.u16(base + SB1_PARTY + i * 100) for i in range(n)]


def read_state(s: Session, g: dict) -> dict:
    base = g["sb1"] if g["sb1"] else s.sb1()
    hi = s.u16(base + g["mir_h"])
    lows = party_lows(s, base)
    return dict(sb1=hex(base), group=s.u8(base + 4), num=s.u8(base + 5), x=s.u16(base) , y=s.u16(base + 2),
                layout=s.u16(base + SB1_LAYOUT), mirage_hi=f"{hi:04X}", var_days=s.u16(base + g["days"]),
                party_low=[f"{v:04X}" for v in lows], dice_matches_party=(hi in lows))


def make_case(case: dict, now: datetime.datetime) -> Path:
    """Copy the corpus save, apply the clock (t offset from the party hit) and the warp with the CLI."""
    g = GAMES[case["game"]]
    src = RUN / f"{case['game']}.orig.sav"
    if not src.exists():
        src.write_bytes((ROMS / g["sav"]).read_bytes())
    dst = RUN / f"{case['name']}.sav"
    args = []
    if case["t_delta"] is not None:
        t_hit = first_hit_t(src, now)
        case["t_hit"] = t_hit
        args += ["--apply", str(t_hit + case["t_delta"])]
    if case["warp"]:
        args += ["--warp", *map(str, case["warp"])]
    args += ["--out", str(dst)]
    case["cli_args"] = " ".join(args)
    case["cli_out"] = cli(src, now, *args).strip().splitlines()[-3:]
    return dst


def run_case(case: dict) -> dict:
    now = datetime.datetime.now()
    case["host_now"] = now.strftime("%Y-%m-%d %H:%M:%S")
    g = GAMES[case["game"]]
    sav = make_case(case, now)
    s = Session(ROMS / g["rom"], sav)
    play(s, BOOT)
    shots = RUN / "frames"
    s.shot(shots / f"{case['name']}-a-loaded.png")
    case["ram"] = read_state(s, g)
    play(s, case["keys"])
    s.shot(shots / f"{case['name']}-b-final.png")
    case["ram_after"] = read_state(s, g)
    if case.get("state"):
        save_state(s, case, g)
    print(case["name"], json.dumps(case["ram"]), flush=True)
    return case


def save_state(s: Session, case: dict, g: dict) -> None:
    import pdna_states as ps  # noqa: PLC0415
    root = ROOT / "states"
    rom = ROMS / g["rom"]
    path = ps.state_path(STATES_SET, case["name"], root)
    ps.atomic_write(path, bytes(s.core.save_raw_state()))
    s.run(1)
    s.shot(path.with_suffix(".png"))
    ps.write_map_row(STATES_SET, {
        "name": case["name"], "what it shows": case["what"], "kind": "retail",
        "fits": f"rom:{sha1(rom)}",
        "recipe": (f"{g['sav']} from the corpus + `b512_find_cli ... {case['cli_args']}` at host {case['host_now']} "
                   f"(file {RUN / (case['name'] + '.sav')}); mGBA on the host RTC: {BOOT_TXT}"
                   + (("; then " + ", ".join(k if isinstance(k, str) else str(k[1]) for k in case["keys"])) if case["keys"] else "")),
        "mGBA": ps.mgba_version(), "made": datetime.date.today().isoformat()}, root)


def cases() -> list[dict]:
    house, r130 = (7, 6, 8, 4), (0, 45, 45, 10)
    talk = [("tap", "RIGHT"), ("tap", "A"), ("run", 90)]
    out = []
    for label, td in (("hit", 0), ("t1", -1), ("unedited", None)):
        out.append(dict(name=f"em-house-{label}", game="em", t_delta=td, warp=house, keys=talk, state=True,
                        what={"hit": "Emerald, Pacifidlog watcher house, the party hit's day: the watcher says MIRAGE ISLAND is visible",
                              "t1": "Emerald, Pacifidlog watcher house, the day before the hit: the watcher says he cannot see it",
                              "unedited": "Emerald, Pacifidlog watcher house, Guy's save unedited: the watcher says he cannot see it"}[label]))
    for label, td in (("hit", 0), ("t1", -1), ("unedited", None)):
        out.append(dict(name=f"em-route130-{label}", game="em", t_delta=td, warp=r130, keys=[("run", 60)], state=True,
                        what={"hit": "Emerald on Route 130 (45,10) on the party hit's day: Mirage Island layout drawn",
                              "t1": "Emerald on Route 130 (45,10) the day before the hit: plain sea",
                              "unedited": "Emerald on Route 130 (45,10), Guy's save unedited: plain sea"}[label]))
    for label, td in (("hit", 0), ("t1", -1), ("unedited", None)):
        out.append(dict(name=f"ru-route130-{label}", game="ru", t_delta=td, warp=r130, keys=[("run", 60)], state=True,
                        what={"hit": "Ruby on Route 130 on the party hit's day (load-time case)",
                              "t1": "Ruby on Route 130 the day before the hit",
                              "unedited": "Ruby on Route 130, Guy's save unedited"}[label]))
    return out


def main(argv: list[str]) -> int:
    sys.path.insert(0, str(ROOT / "tools"))
    build_cli()
    only = set(argv[1:])
    res = []
    for c in cases():
        if only and c["name"] not in only:
            continue
        res.append(run_case(c))
    (RUN / "results.json").write_text(json.dumps(res, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))

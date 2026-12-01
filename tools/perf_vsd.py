#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""perf_vsd.py -- P452 lane M: the SD-read baseline, counted on the virtual SD.

Drives the private EMU_REGSD vehicle (tools/perf_vsd/regsd_vehicle.patch applied to the
tree, then `make delta-artless`) under the VSD harness through the perf_parity navigation
and prints, per action, how many disk_read calls / sectors / multi-sector calls / write
sectors the app issued and how many ROM-reader f_read calls / bytes / seeks it made.

Two configs, same Gen-3 ROM and save, same warm card (the measured run is the SECOND launch):
  R  ROM rung   : /PokeDNA/config.cfg registers the ROM, no icons.bin
  C  icons.bin  : the same card after Settings > Extract art (icons.bin + art.idx)

The VSD is speed-blind: it counts reads, not milliseconds. The numbers are the app's own
perf_sd / emu_fr/fb/fs counters, read straight out of emulated EWRAM (symbols from the ELF),
cross-checked by a wrapper on VsdImage.read/write (the V columns).

The ROM and save come from a corpus directory (--roms or $PDNA_ROMS); it is read-only here,
the ROM is COPIED onto the image. Nothing from them is written to a tracked file.

Exit status: non-zero if an expected perf/emu line never appeared, or if the two measured
runs of a config disagree (determinism pin).
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import gb_shots as gs            # noqa: E402
import perf_parity as pp         # noqa: E402

PY = sys.executable
SETTLE, BIG = gs.SETTLE, gs.BIG_SETTLE
KEYS = ("r", "s", "m", "w", "ws", "fr", "fb", "fs", "vr", "vs")


class Missing(Exception):
    pass


class Rig:
    """One booted vehicle session on one image, with counters, a quiet-wait and the log."""

    def __init__(self, core_mod, image_mod, lines, fused: Path, img: Path, syms: dict, tag: str):
        self.lines = lines
        self.syms = syms
        self.n_log0 = len(lines)
        self.v = {"r": 0, "s": 0, "calls": 0}
        self.s = gs.Session(core_mod, image_mod, fused, Path(tempfile.gettempdir()), tag, vsd_img=img)
        image = self.s.vsd.image
        rd, wr = image.read, image.write

        def rd2(sector, count, _o=rd):
            self.v["r"] += 1; self.v["s"] += count; self.v["calls"] += 1
            return _o(sector, count)

        def wr2(sector, payload, _o=wr):
            self.v["calls"] += 1
            return _o(sector, payload)
        image.read, image.write = rd2, wr2
        self.image = image

    # -- counters -------------------------------------------------------------------
    def _u32(self, addr: int) -> int:
        m = self.s.core.memory.u8
        return sum((m[addr + i] & 0xFF) << (8 * i) for i in range(4))

    def peek(self) -> dict:
        sd = self.syms["perf_sd"]
        return {"r": self._u32(sd), "s": self._u32(sd + 4), "m": self._u32(sd + 8),
                "w": self._u32(sd + 12), "ws": self._u32(sd + 16),
                "fr": self._u32(self.syms["emu_fr"]), "fb": self._u32(self.syms["emu_fb"]),
                "fs": self._u32(self.syms["emu_fs"]),
                "vr": self.v["r"], "vs": self.v["s"]}

    def quiet(self, idle: int = 200, cap: int = 60000) -> int:
        q = n = 0
        while q < idle and n < cap:
            c = self.v["calls"]
            self.s.run(1); n += 1
            q = q + 1 if self.v["calls"] == c else 0
        if n >= cap:
            raise Missing("VSD I/O never went quiet")
        return n

    def key(self, name: str, settle: int = SETTLE) -> None:
        """A tap that tolerates long I/O (Session.tap raises when the card never quiesces)."""
        self.s.core.set_keys(raw=gs.KEY[name]); self.s.run(gs.HOLD)
        self.s.core.set_keys(raw=0); self.s.run(settle)

    def hold(self, name: str, frames: int) -> None:
        self.s.core.set_keys(raw=gs.KEY[name]); self.s.run(frames)
        self.s.core.set_keys(raw=0); self.s.run(SETTLE)

    def act(self, fn) -> dict:
        a = self.peek(); n0 = len(self.lines)
        fn(); self.quiet()
        b = self.peek()
        d = {k: b[k] - a[k] for k in KEYS}
        d["_lines"] = [l for l in self.lines[n0:] if l.startswith(("perf ", "emu "))]
        return d


def nm_syms(elf: Path, names) -> dict:
    nm = shutil.which("arm-none-eabi-nm") or "/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm"
    out = subprocess.run([nm, str(elf)], capture_output=True, text=True, check=True).stdout
    got = {}
    for ln in out.splitlines():
        p = ln.split()
        if len(p) == 3 and p[2] in names:
            got[p[2]] = int(p[0], 16)
    miss = [n for n in names if n not in got]
    if miss:
        raise Missing(f"symbols missing from the ELF: {miss} (build the vehicle: patch + make delta-artless)")
    return got


def build_img(vbin: Path, out: Path, files: dict, mb: int = 64) -> None:
    t = Path(tempfile.mkdtemp(prefix="pvsd_t_"))
    for p, data in files.items():
        q = t / p.lstrip("/"); q.parent.mkdir(parents=True, exist_ok=True); q.write_bytes(data)
    if out.exists():
        out.unlink()
    r = subprocess.run([str(vbin), "mkimg", str(out), str(mb), str(t)], capture_output=True, text=True)
    shutil.rmtree(t)
    if r.returncode:
        raise Missing(f"mkimg failed: {r.stderr[-400:]}")


def fatget(img: Path, path: str) -> bytes:
    r = subprocess.run([PY, str(ROOT / "tools" / "vsd_fatget.py"), str(img), path], capture_output=True)
    if r.returncode or not r.stdout:
        raise Missing(f"vsd_fatget {path}: {r.stderr[-200:]!r}")
    return r.stdout


_MARK = re.compile(r"emu mark (\S+): sd (\d+)r/(\d+)s/(\d+)m (\d+)w/(\d+)s fr (\d+)/(\d+)/(\d+)")
_PHASE = re.compile(r"perf phase (\d+): \d+ ms sd (\d+)r/(\d+)s/(\d+)m (\d+)w/(\d+)s")


def marks(lines, n0) -> list:
    """emu mark lines since n0 -> [(name, cumulative dict)]."""
    out = []
    for l in lines[n0:]:
        m = _MARK.match(l)
        if m:
            v = [int(x) for x in m.groups()[1:]]
            out.append((m.group(1), dict(zip(("r", "s", "m", "w", "ws", "fr", "fb", "fs"), v))))
    return out


def phases(lines) -> list:
    """'perf phase N: T ms sd ...' -> [(N, cumulative dict)] in log order."""
    out = []
    for l in lines:
        m = _PHASE.match(l)
        if m:
            v = [int(x) for x in m.groups()]
            out.append((v[0], dict(zip(("r", "s", "m", "w", "ws"), v[1:]))))
    return out


def diff(a: dict, b: dict) -> dict:
    return {k: b[k] - a[k] for k in b if k in a}


def run_config(tag, core_mod, image_mod, lines, fused, base_img, syms, vbin, workdir, nav=True) -> dict:
    """One measured launch on a COPY of base_img. Returns {row: counters, '_boot': ..., '_phases': ...}."""
    img = workdir / f"{tag}.img"
    shutil.copyfile(base_img, img)
    rig = Rig(core_mod, image_mod, lines, fused, img, syms, f"{tag}_")
    rig.quiet(idle=300)
    res = {"_marks": marks(lines, rig.n_log0), "_phases": phases(lines[rig.n_log0:])}
    # the span lines the boot printed itself ("perf boot: ... sd Nr/Ns/Mm Ww/Ws", "emu span boot: fr ...")
    res["_bootlines"] = [l for l in lines[rig.n_log0:] if l.startswith(("perf boot", "emu span boot"))]
    if len(res["_bootlines"]) != 2:
        raise Missing("boot printed no 'perf boot' + 'emu span boot' pair (got %d)" % len(res["_bootlines"]))
    if not res["_marks"]:
        raise Missing("no 'emu mark' lines: the vehicle patch is not in this build")
    if not res["_phases"]:
        raise Missing("no 'perf phase' lines: load_phase_n counter missing")
    rig.s.vsd_flush()
    if not nav:
        res["_img"] = img
        return res
    rows = {}

    def nav_open(downs):
        rig.key("START", BIG)
        for _ in range(downs):
            rig.key("DOWN")
        rig.key("A", BIG)

    def row(name, fn):
        rows[name] = rig.act(fn)

    # second save open: B at the box grid re-enters view_save("")
    row("second save open", lambda: rig.key("B", BIG))
    res["_phases2"] = phases(rows["second save open"]["_lines"])
    if not res["_phases2"]:
        raise Missing("second save open produced no perf phase lines")
    rig.quiet()
    # box flips and hover (on the box grid)
    def flip(k):
        n = [0]
        r = rig.act(lambda: rig.key(k, BIG))
        n[0] = sum(1 for l in r["_lines"] if l.startswith("perf box.flip"))
        r["flips"] = n[0]
        return r
    rows["box flip R"] = flip("R")
    rows["box flip L"] = flip("L")
    if rows["box flip R"]["flips"] != 1 or rows["box flip L"]["flips"] != 1:
        raise Missing("box.flip marker count != 1 per L/R tap")
    row("box hover (single tap)", lambda: rig.key("RIGHT", BIG))
    row("box hover (held 45 frames)", lambda: rig.hold("RIGHT", 45))
    rig.key("LEFT", BIG)
    # trainer card, return
    row("trainer card open", lambda: nav_open(3))
    row("box return (from trainer)", lambda: rig.key("B", BIG))
    row("bag open", lambda: nav_open(7))
    row("bag pocket change (R)", lambda: rig.key("R", BIG))
    row("box return (from bag)", lambda: (rig.key("B", BIG), rig.key("B", BIG)))
    row("dex open", lambda: nav_open(6))
    rows["dex page down x12"] = rig.act(lambda: [rig.key("DOWN", 20) for _ in range(12)])
    row("box return (from dex)", lambda: (rig.key("B", BIG), rig.key("B", BIG)))
    # summary
    row("summary open", lambda: (rig.key("A", BIG), rig.key("A", BIG)))
    row("summary cursor step (DOWN)", lambda: rig.key("DOWN", BIG))
    rig.key("B", BIG); rig.key("B", BIG); rig.quiet()
    # the rollups print on exit: leave the box once so box.hover / dex.page / box.load flush
    n0 = len(lines)
    rig.key("START", BIG); rig.key("DOWN"); rig.key("DOWN"); rig.key("DOWN"); rig.key("A", BIG); rig.quiet()
    res["_exitlines"] = [l for l in lines[n0:] if l.startswith(("perf ", "emu "))]
    rig.s.vsd_flush()
    res["_rows"] = rows
    res["_img"] = img
    return res


def strip(res: dict) -> dict:
    """The deterministic payload (no paths, no logs of timing) for the two-run comparison."""
    out = {"marks": res["_marks"], "phases": res["_phases"], "phases2": res.get("_phases2")}
    out["rows"] = {k: {kk: v[kk] for kk in KEYS} | ({"flips": v["flips"]} if "flips" in v else {})
                   for k, v in res.get("_rows", {}).items()}
    out["bootlines"] = [re.sub(r"\d+ ms", "N ms", l) for l in res.get("_bootlines", [])]
    out["spanlines"] = {k: [re.sub(r"\d+ ms", "N ms", l) for l in v["_lines"]] for k, v in res.get("_rows", {}).items()}
    out["exit"] = [l for l in res.get("_exitlines", []) if not l.startswith("perf ") or " ms" not in l.split(":")[0]]
    return out


def table(rows: dict) -> str:
    h = "| action | disk_read calls | sectors | multi-sector calls | ROM-reader f_read | bytes | seeks | write sectors | VSD reads/sectors |\n|---|---|---|---|---|---|---|---|---|\n"
    for k, v in rows.items():
        h += f"| {k} | {v['r']} | {v['s']} | {v['m']} | {v['fr']} | {v['fb']} | {v['fs']} | {v['ws']} | {v['vr']}/{v['vs']} |\n"
    return h


def boot_table(mk: list) -> str:
    h = "| boot step | disk_read calls | sectors | multi | f_read | bytes | seeks | write calls | write sectors |\n|---|---|---|---|---|---|---|---|---|\n"
    prev = {k: 0 for k in ("r", "s", "m", "w", "ws", "fr", "fb", "fs")}
    for name, c in mk:
        d = diff(prev, c); prev = c
        h += f"| {name} | {d['r']} | {d['s']} | {d['m']} | {d['fr']} | {d['fb']} | {d['fs']} | {d['w']} | {d['ws']} |\n"
    h += "| **total to last mark** | " + " | ".join(str(prev[k]) for k in ("r", "s", "m", "fr", "fb", "fs", "w", "ws")) + " |\n"
    return h


def phase_table(ph: list, end: dict | None) -> str:
    h = "| load phase | disk_read calls | sectors | multi | write calls | write sectors |\n|---|---|---|---|---|---|\n"
    for i, (n, c) in enumerate(ph):
        nxt = ph[i + 1][1] if i + 1 < len(ph) else end
        if nxt is None:
            continue
        d = diff(c, nxt)
        h += f"| phase {n}{' (to end of open)' if i + 1 == len(ph) else ''} | {d['r']} | {d['s']} | {d['m']} | {d['w']} | {d['ws']} |\n"
    return h


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--roms", default=os.environ.get("PDNA_ROMS"), help="corpus dir (read-only): Emerald.gba + Emerald.sav")
    ap.add_argument("--vendor", default=os.environ.get("PDNA_MGBA_VENDOR"))
    ap.add_argument("--vehicle", type=Path, default=ROOT / "pokedna-delta-artless.gba")
    ap.add_argument("--elf", type=Path, default=ROOT / "pokedna-delta-artless.elf")
    ap.add_argument("--work", type=Path, default=Path(tempfile.gettempdir()) / "perf_vsd_work")
    ap.add_argument("--out", type=Path, default=ROOT / "tmp" / "P452-BASELINE-raw.json")
    ap.add_argument("--runs", type=int, default=2)
    a = ap.parse_args(argv)
    if not a.roms:
        sys.exit("pass --roms DIR or set PDNA_ROMS")
    vendor = a.vendor or str(ROOT.parent / "rec2mp4" / "vendor")
    roms = Path(a.roms)
    rom, sav = (roms / "Emerald.gba").read_bytes(), roms / "Emerald.sav"
    a.work.mkdir(parents=True, exist_ok=True)
    core_mod, image_mod, lines = pp.load_mgba_capturing(vendor)
    vbin = gs._vsd_img_bin()
    syms = nm_syms(a.elf, ("perf_sd", "emu_fr", "emu_fb", "emu_fs"))
    fused = a.work / "vehicle_fused.gba"
    r = subprocess.run([PY, str(ROOT / "tools" / "fuse_sav.py"), str(a.vehicle), str(sav), "-o", str(fused)],
                       capture_output=True, text=True)
    if r.returncode:
        sys.exit("fuse_sav failed: " + r.stderr[-300:])
    cfg = b"romem=/Emerald.gba\nanim=0\nicdecl=1\n"   # P452-D1: icons.bin is absent in config R -- a declined offer keeps the boot measurable
    tmplR = a.work / "tmplR.img"
    build_img(vbin, tmplR, {"/Emerald.gba": rom, "/PokeDNA/config.cfg": cfg})

    # 1. extraction session -> icons.bin + art.idx for config C
    ext = a.work / "extract.img"
    shutil.copyfile(tmplR, ext)
    rig = Rig(core_mod, image_mod, lines, fused, ext, syms, "x_")
    rig.quiet(idle=300)
    rig.key("START", BIG)
    for _ in range(20): rig.key("DOWN")
    rig.key("A", BIG)
    for _ in range(4): rig.key("DOWN")
    rig.key("A", BIG)
    rig.s.core.set_keys(raw=gs.KEY["A"]); rig.s.run(3); rig.s.core.set_keys(raw=0)
    rig.quiet(idle=300, cap=120000)
    rig.s.vsd_flush()
    icons, idx = fatget(ext, "POKEDNA/ART/ICONS.BIN"), fatget(ext, "POKEDNA/ART/ART.IDX")
    if len(icons) < 400000:
        sys.exit("extraction did not produce a full icons.bin")
    tmplC = a.work / "tmplC.img"
    build_img(vbin, tmplC, {"/Emerald.gba": rom, "/PokeDNA/config.cfg": cfg,
                            "/PokeDNA/art/icons.bin": icons, "/PokeDNA/art/art.idx": idx})

    result, bad = {}, 0
    for tag, tmpl in (("R", tmplR), ("C", tmplC)):
        # 2. warm-up launch on a fresh card (also the "first launch" numbers), then flush = the warm card
        first = run_config(tag + "_first", core_mod, image_mod, lines, fused, tmpl, syms, vbin, a.work, nav=False)
        runs = []
        for i in range(a.runs):
            runs.append(run_config(f"{tag}_m{i}", core_mod, image_mod, lines, fused, first["_img"], syms, vbin,
                                   a.work))
        det = [json.dumps(strip(x), sort_keys=True) for x in runs]
        same = all(d == det[0] for d in det)
        print(f"[{tag}] determinism over {a.runs} runs: {'IDENTICAL' if same else 'DIFFERENT'}")
        if not same:
            bad += 1
        result[tag] = {"first": {"marks": first["_marks"], "phases": first["_phases"], "bootlines": first["_bootlines"]},
                       "warm": strip(runs[0]), "exit_lines": runs[0]["_exitlines"],
                       "deterministic": same}
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(result, indent=1, default=str))
    print("wrote", a.out)
    return 1 if bad else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Missing as e:
        print(f"[perf_vsd FAILED] {e}", file=sys.stderr)
        sys.exit(2)

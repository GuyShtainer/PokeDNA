#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/pdna_states.py host test (no emulator): fingerprint mismatch remakes, a match loads, the state
write is atomic, MAP rows append and replace.  Usage: host_pdna_states_test.py [pdna_states.py]
(the path is for the mutant runs)."""
import importlib.util
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MOD = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "tools" / "pdna_states.py"
spec = importlib.util.spec_from_file_location("pdna_states_under_test", MOD)
ps = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = ps
spec.loader.exec_module(ps)
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


class FakeCore:
    def __init__(self):
        self.ticks = 0
        self.loaded = []
        self.refuse = False

    def save_raw_state(self):
        return b"STATE%06d" % self.ticks

    def load_raw_state(self, data):
        self.loaded.append(bytes(data))
        return not self.refuse


class FakeSession:
    def __init__(self, image):
        self.core = FakeCore()
        self.rom_path = image
        self.log = []

    def run(self, n):
        self.core.ticks += n
        self.log.append(("run", n))

    def tap(self, *names, settle):
        self.core.ticks += 1
        self.log.append(("tap", names, settle))

    def press_n(self, name, n, settle):
        self.core.ticks += n
        self.log.append(("press", name, n, settle))


REC = ps.Recipe("Gold.sav", (ps.run(700), ps.tap("START", 60), ps.press("DOWN", 16, 20), ps.tap(("A", "B"), 5)))
V = "mGBA 0.10.5"

with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    root = td / "states"
    img = td / "img.gba"
    img.write_bytes(b"build one")

    print("fingerprints")
    fp1 = ps.fingerprint("own-rom", img, repo=td)
    check(fp1.startswith("img:") and "+git:" in fp1, "own-rom fingerprint = image sha1 + git sha")
    check(ps.fingerprint("retail", img).startswith("rom:"), "retail fingerprint = rom: + sha1")
    check(ps.fits("own-rom", fp1, fp1.split("+")[0] + "+git:deadbeef"), "same image, other git sha still fits")
    img.write_bytes(b"build two")
    fp2 = ps.fingerprint("own-rom", img, repo=td)
    check(not ps.fits("own-rom", fp1, fp2), "other image bytes do not fit")
    img.write_bytes(b"build one")

    print("first call replays the recipe and stores state + row")
    s = FakeSession(img)
    r = ps.get_or_make(s, "gb-map", "gold-map", REC, what="Gold map", mgba_ver=V, root=root, repo=td)
    check(not r.loaded and r.reason == "no MAP row", "no state yet -> recipe replayed")
    check(len(s.log) == 5 and s.log[0] == ("run", 700) and s.log[3] == ("tap", ("A", "B"), 5) and s.log[4] == ("run", 1), "all four steps ran in order, then the one refresh frame")
    check(r.path.read_bytes() == b"STATE%06d" % (700 + 1 + 16 + 1), "state file holds the core's state")
    row = ps.read_map("gb-map", root)["gold-map"]
    check(row["kind"] == "own-rom" and row["mGBA"] == V and "Gold.sav" in row["recipe"] and "DOWN x16" in row["recipe"],
          "MAP row has kind, mGBA version and the recipe text")
    check(not list((root / "gb-map").glob("*.tmp")), "no .tmp left behind")

    print("matching fingerprint loads, does not replay")
    s2 = FakeSession(img)
    r2 = ps.get_or_make(s2, "gb-map", "gold-map", REC, what="Gold map", mgba_ver=V, root=root, repo=td)
    check(r2.loaded and s2.log == [("run", 1)] and s2.core.loaded == [r.path.read_bytes()], "state loaded, one refresh frame, recipe not replayed")

    print("mismatch remakes")
    img.write_bytes(b"build three")
    s3 = FakeSession(img)
    r3 = ps.get_or_make(s3, "gb-map", "gold-map", REC, what="Gold map", mgba_ver=V, root=root, repo=td)
    check(not r3.loaded and r3.reason == "fingerprint differs" and len(s3.log) == 5 and s3.core.loaded == [],
          "new image -> recipe replayed, old state not loaded")
    check(ps.read_map("gb-map", root)["gold-map"]["fits"] == ps.fingerprint("own-rom", img, repo=td), "row's fits updated")
    s4 = FakeSession(img)
    r4 = ps.get_or_make(s4, "gb-map", "gold-map", REC, what="Gold map", mgba_ver="mGBA 0.11.0", root=root, repo=td)
    check(not r4.loaded and r4.reason.startswith("mGBA"), "other mGBA version -> remade")
    s5 = FakeSession(img)
    s5.core.refuse = True
    r5 = ps.get_or_make(s5, "gb-map", "gold-map", REC, what="Gold map", mgba_ver="mGBA 0.11.0", root=root, repo=td)
    check(not r5.loaded and r5.reason == "core refused the stored state", "core refusing a stored state -> remade")

    print("retail states key on the ROM only")
    rom = td / "Gold.gbc"
    rom.write_bytes(b"retail rom")
    s6 = FakeSession(img)
    ps.get_or_make(s6, "retail", "gold", REC, what="Gold", kind="retail", rom=rom, mgba_ver=V, root=root)
    img.write_bytes(b"build four")                     # the own-ROM image moved; retail must not care
    s7 = FakeSession(img)
    r7 = ps.get_or_make(s7, "retail", "gold", REC, what="Gold", kind="retail", rom=rom, mgba_ver=V, root=root)
    check(r7.loaded and s7.log == [("run", 1)], "retail state survives an image change")

    print("atomic write")
    target = td / "a" / "x.state"
    ps.atomic_write(target, b"old")
    seen = {}
    real_replace = ps.os.replace

    def spy(src, dst):
        seen["final_before_rename"] = Path(dst).read_bytes()
        seen["tmp_at_rename"] = Path(src).read_bytes()
        seen["src"] = str(src)
        real_replace(src, dst)

    ps.os.replace = spy
    try:
        ps.atomic_write(target, b"newer-and-longer")
    finally:
        ps.os.replace = real_replace
    check(seen.get("final_before_rename") == b"old", "final path still held the old bytes until the rename")
    check(seen.get("tmp_at_rename") == b"newer-and-longer" and seen["src"].endswith(".tmp"), "the new bytes were complete in <name>.tmp at the rename")
    check(target.read_bytes() == b"newer-and-longer", "renamed over the target")

    print("MAP rows append and replace")
    m = {"name": "a", "what it shows": "A | pipe", "kind": "own-rom", "fits": "f", "recipe": "r", "mGBA": V, "made": "2026-12-08"}
    ps.write_map_row("set1", m, root)
    ps.write_map_row("set1", dict(m, name="b"), root)
    ps.write_map_row("set1", dict(m, name="a", recipe="r2"), root)
    rows = ps.read_map("set1", root)
    check(list(rows) == ["a", "b"], "two rows, order kept")
    check(rows["a"]["recipe"] == "r2" and rows["a"]["what it shows"] == "A / pipe", "row a replaced, pipe escaped")
    check((root / "set1" / "MAP.md").read_text().count("\n| a |") == 1, "no duplicate row for a")

    print("name validation")
    try:
        ps.state_path("gb-map", "../evil", root)
        check(False, "path-escaping state name refused")
    except ValueError:
        check(True, "path-escaping state name refused")

print(f"pdna_states: {'ALL OK' if not fails else str(fails) + ' FAILED'}")
sys.exit(1 if fails else 0)

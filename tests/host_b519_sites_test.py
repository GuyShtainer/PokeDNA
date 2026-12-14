#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B519-B pin: the gift walker follows Yellow's bank-switch hop (gw_tramp in rom_gbmap.c). Source pins: gw_tramp stays out of line
(its 21 B window is not paid by rgm1x_gift's frame), is called only from rgm1x_gift, and the far window clamp (no byte past 0x7FFF)
exists. With --mutants each behaviour has a named mutant applied to a scratch copy of the REAL source: the C ones are rebuilt with
host_gbmaplist1_test.c (its own header cc line) and must go RED on a Yellow check with Red's checks all passing; the source ones
must fail this file's pins.
Usage: host_b519_sites_test.py [source-dir]   |   --mutants"""
import os, re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
SRC = (SRCDIR / "rom_gbmap.c").read_text()
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


m = re.search(r"static __attribute__\(\(noinline\)\) bool gw_tramp\(", SRC)
check(m is not None, "gw_tramp is static noinline")
gift = SRC[SRC.index("bool rgm1x_gift("):] if "bool rgm1x_gift(" in SRC else ""
gift = gift[:gift.index("\n}\n")] if "\n}\n" in gift else gift
calls = [x.start() for x in re.finditer(r"gw_tramp\(", SRC)]
check(len(calls) == 2 and m is not None and calls[0] == m.end() - len("gw_tramp(") and "if (!gw_tramp(x, b, &w.base, &off)) return false;" in gift,
      "gw_tramp is defined once and called only from rgm1x_gift (result checked)")
check("if (wl > 0x8000u - w.base) wl = 0x8000u - w.base;" in gift and "x->size - off < GW_WIN" in gift, "the far window is clamped to the bank end and the file")
check("i = 0;" in gift and "uint32_t i = 1;" in gift, "the far walk starts at its first byte (no text_asm byte)")

if "--mutants" not in sys.argv:
    print("host_b519_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
    sys.exit(1 if fails else 0)

# ---- mutants. name: (replacements, kind). "s" = the pins above must fail; "c" = rebuild host_gbmaplist1_test.c: RED on Yellow, Red clean.
SHAPE = "if (k != 1u && k != 5u && k != 15u && s[k] != k_bs[k]) return false;"
MUTANTS = {
    "a-follow-disabled": ([("if (b[1] == 0x06u && b[3] == 0x21u && b[6] == 0xCDu && b[9] == 0xC3u) {", "if (0 && b[1] == 0x06u) {")], "c"),
    "b-shape-check-skipped": ([(SHAPE, "")], "c"),
    "c-tail-probe-skipped": ([("  if (!gw_probe(x, rd16(b + 10), true)) return false;\n", "")], "c"),
    "d-far-walk-starts-at-1": ([("    i = 0;\n  }", "    i = 1;\n  }")], "c"),
    "e-bank-from-hdr": ([("if (!gw_tramp(x, b, &w.base, &off)) return false;", "if (!gw_tramp(x, b, &w.base, &off)) return false;\n    off = fileoff(hdr->bank, w.base);")], "c"),
    "f-e9-check-dropped": ([(" || s[20] != 0xE9u", "")], "c"),
    "g-gw-tramp-inlined": ([("static __attribute__((noinline)) bool gw_tramp(", "static bool gw_tramp(")], "s"),
    "h-window-clamp-removed": ([("    if (wl > 0x8000u - w.base) wl = 0x8000u - w.base;\n", "")], "c"),
}


def cc_line(testfile):
    txt = (ROOT / "tests" / testfile).read_text()
    mm = re.search(r"^ \*\s+(cc -std.*?)(?:&&|\n \*/)", txt, re.S | re.M)
    line = re.sub(r"\\\n \*\s*", " ", mm.group(1))
    return re.sub(r"\s+", " ", line.replace("\\", "")).strip().split()


print("mutants:")
(ROOT / "tmp").mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
    for name, (reps, kind) in MUTANTS.items():
        txt = SRC
        bad = [o for o, _ in reps if txt.count(o) != 1]
        if bad:
            check(False, f"mutant {name}: target text occurs {[txt.count(o) for o, _ in reps]} times")
            continue
        for o, n in reps:
            txt = txt.replace(o, n)
        d = Path(td) / name
        d.mkdir()
        if kind == "s":
            (d / "rom_gbmap.c").write_text(txt)
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(d)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (pins rc={rc})")
            continue
        (d / "source").mkdir()
        for s in SRCDIR.glob("*"):
            os.symlink(s, d / "source" / s.name)
        os.remove(d / "source" / "rom_gbmap.c")
        (d / "source" / "rom_gbmap.c").write_text(txt)
        os.symlink(ROOT / "tests", d / "tests")
        if (ROOT / "assets").exists():
            os.symlink(ROOT / "assets", d / "assets")
        line = cc_line("host_gbmaplist1_test.c")
        line[line.index("-o") + 1] = str(d / "t")
        cc = subprocess.run(line + ["-w"], capture_output=True, text=True, cwd=str(d))
        if cc.returncode:
            check(False, f"mutant {name}: does not build: {cc.stderr[:300]}")
            continue
        r = subprocess.run([str(d / "t")], capture_output=True, text=True, cwd=str(d))
        yfail = len(re.findall(r"FAIL \[Yellow", r.stdout))
        rfail = len(re.findall(r"FAIL \[Red", r.stdout))
        check(r.returncode == 1 and yfail > 0 and rfail == 0, f"mutant {name} -> RED on Yellow ({yfail} Yellow FAIL, {rfail} Red FAIL)")

print("host_b519_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)

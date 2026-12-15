#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B522-G sites pin: in app_icon_rom_open (pdna_main.c) rom_hand_open is called on rom_open's success and is NOT
inside the rom_mon_open success block, in BOTH the fused and the SD branch; box_oam.c takes the glove anchor from
rom_hand_anchor (no private table); rom_hand.c pins the two Ruby/Sapphire rows with their revision.

Usage: host_b522g_sites_test.py [source-dir]   |   --mutants   (each named mutant, on a scratch copy, must go RED)."""
import re, shutil, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"


def strip(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def block(text, start):
    """Text of the {...} block whose '{' is at index `start`."""
    i, d = start + 1, 1
    while i < len(text) and d:
        d += (text[i] == "{") - (text[i] == "}")
        i += 1
    return text[start:i]


def pins(src):
    f = []
    main = strip((Path(src) / "pdna_main.c").read_text())
    m = re.search(r"^(?:static )?void app_icon_rom_open\([^)]*\)\s*\{", main, re.M)
    if not m:
        return ["app_icon_rom_open not found"]
    fn = block(main, m.end() - 1)
    calls = [x.start() for x in re.finditer(r"\brom_hand_open\(", fn)]
    if len(calls) != 2:
        f.append("rom_hand_open is called %d times in app_icon_rom_open (want 2: fused + SD)" % len(calls))
    mons = [x for x in re.finditer(r"if \(rom_mon_open\(", fn)]
    if len(mons) != 2:
        f.append("expected 2 rom_mon_open success blocks, found %d" % len(mons))
    for mm in mons:
        b0 = fn.index("{", mm.end())
        blk = block(fn, b0)
        if "rom_hand_open(" in blk:
            f.append("rom_hand_open is nested inside a rom_mon_open success block")
    # each call sits in a rom_open success block: after rom_chrome_open and before rom_mon_open
    chromes = [x.start() for x in re.finditer(r"\brom_chrome_open\(", fn)]
    if len(chromes) == 2 and len(mons) == 2 and len(calls) == 2:
        for c, h, mo in zip(chromes, sorted(calls), [x.start() for x in mons]):
            if not (c < h < mo):
                f.append("rom_hand_open is not between rom_chrome_open and rom_mon_open")
    if fn.count("boxoam_rom_hand(&s_romhand)") != 2:
        f.append("boxoam_rom_hand(&s_romhand) is not called after each open")
    if "boxoam_rom_hand(0)" not in fn:
        f.append("boxoam_rom_hand(0) reset missing")

    oam = strip((Path(src) / "box_oam.c").read_text())
    if "k_hand_anchor" in oam:
        f.append("box_oam.c still carries its own k_hand_anchor table")
    if not re.search(r"rom_hand_anchor\(s_romhand, frame, &\w+, &\w+\)", oam):
        f.append("load_rom_hand_frame does not call rom_hand_anchor")

    rh = strip((Path(src) / "rom_hand.c").read_text())
    for code, rev in (("AXVE", 2), ("AXPE", 1)):
        if not re.search(r'\{\s*"%s",\s*%d,\s*0x08[0-9A-Fa-f]{6},\s*0x08[0-9A-Fa-f]{6}' % (code, rev), rh):
            f.append("rom_hand.c has no %s rev %d pin row" % (code, rev))
    if not re.search(r"k_pins\[i\]\.version == rc->version", rh):
        f.append("rom_hand_open no longer compares the revision byte")
    return f


def rep(old, new):
    return lambda t: t.replace(old, new, 1)


NEST = "      if (rom_mon_open(&s_iconrom, &s_iconrom_ctx)) {\n"
MUTANTS = [
    ("a SD branch re-nests rom_hand_open", "pdna_main.c",
     lambda t: rep(NEST, NEST + "        rom_hand_open(&s_romhand, &s_iconrom_ctx);\n")(
         re.sub(r"      rom_hand_open\(&s_romhand, &s_iconrom_ctx\);[^\n]*\n", "", t, count=1))),
    ("b fused branch re-nests rom_hand_open", "pdna_main.c",
     lambda t: rep("    if (rom_mon_open(&s_iconrom, &s_iconrom_ctx)) {\n",
                   "    if (rom_mon_open(&s_iconrom, &s_iconrom_ctx)) {\n      rom_hand_open(&s_romhand, &s_iconrom_ctx);\n")(
         re.sub(r"    rom_hand_open\(&s_romhand, &s_iconrom_ctx\);[^\n]*\n", "", t, count=1))),
    ("c drop the Ruby pin row", "rom_hand.c", lambda t: re.sub(r'  \{ "AXVE"[^\n]*\n', "", t, count=1)),
    ("d drop the revision compare", "rom_hand.c", rep("k_pins[i].version == rc->version", "1")),
    ("e box_oam keeps a private anchor table again", "box_oam.c",
     rep("rom_hand_anchor(s_romhand, frame, &adx, &ady);", "adx = ady = 0; /* k_hand_anchor */")),
]


def main():
    if "--mutants" not in sys.argv:
        f = pins(SRCDIR)
        for m in f:
            print("FAIL", m)
        print("host_b522g: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, fname, fn in MUTANTS:
        d = Path(tempfile.mkdtemp())
        for n in ("pdna_main.c", "box_oam.c", "rom_hand.c"):
            shutil.copy(SRCDIR / n, d / n)
        t = (d / fname).read_text()
        t2 = fn(t)
        if t2 == t:
            print("  mutant", name, "pattern not found FAIL")
            bad += 1
            continue
        (d / fname).write_text(t2)
        red = bool(pins(d))
        print("  mutant", name, "RED" if red else "SURVIVED")
        bad += not red
        shutil.rmtree(d)
    return 1 if bad else 0


sys.exit(main())

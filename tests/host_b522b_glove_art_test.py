#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B522-B1 pin: the original fallback glove in source/art_fallbacks.c matches tools/gen_glove_art.py and
keeps the numbers the cursor code relies on (tip opaque, bbox, palette indices 4/5 unused, 0 transparent).
Usage: host_b522b_glove_art_test.py [root-dir]   |   --mutants"""
import re, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
BASE = Path(ARGS[0]) if ARGS else ROOT
# B522-H (the Gemini glove): pose -> (tip or None, exact opaque bbox (x0, y0, x1, y1) inclusive in the 32x32 cell).
# cursor/bounce tip = BOXOAM_GLOVE_TIP_X/Y (3,19), the leftmost opaque column; reach has its own tip; grab sits a row lower.
POSES = {"cursor": ((3, 19), (3, 5, 17, 20)), "bounce": ((3, 19), (3, 5, 17, 20)),
         "reach": ((3, 20), (3, 5, 18, 21)), "grab": (None, (4, 6, 17, 19))}
ORANGE = {1: (248, 200, 120), 2: (24, 28, 56), 3: (248, 144, 24), 11: (240, 120, 16), 12: (192, 88, 8)}
HEAD = "__attribute__((weak)) const uint8_t hand_oam_%s_tiles[HAND_OAM_TILES * HAND_OAM_TILE_BYTES] = {\n"


def array_span(t, name):
    a = t.index(HEAD % name) + len(HEAD % name)
    return a, t.index("};", a)


def decode(t, name):
    a, b = array_span(t, name)
    data = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", t[a:b])]
    if len(data) != 512:
        return None
    px = [[0] * 32 for _ in range(32)]
    i = 0
    for ty in range(4):
        for tx in range(4):
            for r in range(8):
                for k in range(4):
                    px[ty * 8 + r][tx * 8 + 2 * k] = data[i] & 15
                    px[ty * 8 + r][tx * 8 + 2 * k + 1] = data[i] >> 4
                    i += 1
    return px


def pins(root):
    f = []
    t = (root / "source" / "art_fallbacks.c").read_text()
    r = subprocess.run([sys.executable, "-I", str(root / "tools" / "gen_glove_art.py"), "--check"], capture_output=True, text=True)
    if r.returncode != 0:
        f.append("gen_glove_art.py --check: %s" % (r.stderr.strip() or r.stdout.strip()))
    pal = dict((int(k), int(v, 16)) for k, v in re.findall(r"\[(\d+)\] = 0x([0-9A-Fa-f]{4})", t))
    if pal.get(0, 0) != 0:
        f.append("palette[0] is not transparent (0)")
    if 4 in pal or 5 in pal:
        f.append("palette slot 4/5 is set (the box overwrites them)")
    for name, (tip, size) in POSES.items():
        px = decode(t, name)
        if px is None:
            f.append("%s: array is not 512 bytes" % name); continue
        used = {v for row in px for v in row}
        if used & {4, 5}:
            f.append("%s: art uses index 4/5" % name)
        xs = [x for row in px for x, v in enumerate(row) if v]
        ys = [y for y, row in enumerate(px) if any(row)]
        if not xs:
            f.append("%s: empty art" % name); continue
        box = (min(xs), min(ys), max(xs), max(ys))
        if box != size:
            f.append("%s: bbox %s, want %s" % (name, box, size))
        if tip and name != "reach" and tip[0] != min(xs):
            f.append("%s: tip x %d is not the leftmost opaque column %d" % (name, tip[0], min(xs)))
        if tip and px[tip[1]][tip[0]] == 0:
            f.append("%s: tip pixel %s is transparent" % (name, tip))
        if any(v not in pal and v != 0 for v in used):
            f.append("%s: uses a palette index with no colour" % name)
    # the orange colourway: 5 roles, same slots as the white palette, slot 0 transparent, no 4/5
    om = re.search(r"hand_oam_pal_orange\[16\] = \{(.*?)\};", t, re.S)
    if not om:
        f.append("hand_oam_pal_orange table missing")
    else:
        opal = dict((int(k), int(v, 16)) for k, v in re.findall(r"\[(\d+)\] = 0x([0-9A-Fa-f]{4})", om.group(1)))
        want = dict((i, (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)) for i, (r, g, b) in ORANGE.items())
        want[0] = 0
        if opal != want:
            f.append("hand_oam_pal_orange differs from the sampled orange.webp roles")
        if set(opal) != set(pal):
            f.append("orange palette slots %s differ from the white palette slots %s" % (sorted(opal), sorted(pal)))
    return f


def rewrite(t, name, px):
    a, b = array_span(t, name)
    data = []
    for ty in range(4):
        for tx in range(4):
            for r in range(8):
                for k in range(4):
                    data.append(px[ty * 8 + r][tx * 8 + 2 * k] | (px[ty * 8 + r][tx * 8 + 2 * k + 1] << 4))
    body = "".join("  " + ",".join("0x%02X" % v for v in data[i:i + 16]) + ",\n" for i in range(0, 512, 16))
    return t[:a] + body + t[b:]


def m_tip(t):
    px = decode(t, "cursor"); px[19][3] = 0; return rewrite(t, "cursor", px)


def m_idx4(t):
    px = decode(t, "grab"); px[8][6] = 4; return rewrite(t, "grab", px)


def m_shift(t):
    px = decode(t, "cursor"); px = px[1:] + [[0] * 32]; return rewrite(t, "cursor", px)


def m_byte(t):
    # one interior fill pixel changes (white -> light shade) with no regeneration: only --check can see it
    px = decode(t, "reach"); assert px[9][10] == 3, px[9]; px[9][10] = 11; return rewrite(t, "reach", px)


def m_orange(t):
    return re.sub(r"(hand_oam_pal_orange.*?\[3\] = 0x)[0-9A-Fa-f]{4}", r"\g<1>7FFF", t, count=1, flags=re.S)


def m_old(t):
    # the cursor drawn again as the old 20x21 glove (OLD_CURSOR, offset (2,0)): tip (3,19) kept opaque so only the bbox pin sees it
    px = [[0] * 32 for _ in range(32)]
    for y, row in enumerate(OLD_CURSOR):
        for x, ch in enumerate(row):
            px[y][2 + x] = {".": 0, "e": 1, "o": 2, "w": 3, "l": 11, "m": 12}[ch]
    return rewrite(t, "cursor", px)


OLD_CURSOR = """............oooo
...........olwweoo
.........oooomwwweo
.......ooewwwllwwweo
.....ooewwwwwwwlwwwlo
....oewwwwwwwwwwmwwlo
...owwwwwwwwwwwwwmllo
..oewlwwwwwwwwwwwmomo
..olmwwwwwwwwwwwwloo
..oolwlwwwwwwwwwwlo
...olmwwwwwwwwwwwlo
...omllmwwwwwwwwwlo
....olmowwwwlmwwwlo
....omowwwwlomwwlo
....oowwwloomlwwlo
...oewwwlomlllllo
..oewwwloolloooo
.owwwwlo..oo
.owwwlo
.olllo
..ooo""".split("\n")

MUTANTS = [("a tip pixel -> 0", m_tip, "tip pixel"), ("b one pixel index 4", m_idx4, "index 4/5"),
           ("c CURSOR art shifted up a row", m_shift, "bbox"), ("d one array byte, no regenerate", m_byte, "--check"),
           ("e orange fill set to white", m_orange, "orange"),
           ("f cursor restored to the old 20x21 art", m_old, "bbox")]


def main():
    if "--mutants" not in sys.argv:
        f = pins(BASE)
        for m in f: print("FAIL", m)
        print("host_b522b_glove_art: %s" % ("FAIL" if f else "ok"))
        return 1 if f else 0
    bad = 0
    for name, fn, want in MUTANTS:
        d = Path(tempfile.mkdtemp())
        (d / "source").mkdir(); (d / "tools").mkdir()
        shutil.copy(BASE / "tools" / "gen_glove_art.py", d / "tools" / "gen_glove_art.py")
        t = (BASE / "source" / "art_fallbacks.c").read_text()
        (d / "source" / "art_fallbacks.c").write_text(fn(t))
        fails = pins(d)
        ok = any(want in x for x in fails)
        print("  mutant", name, "RED" if ok else "SURVIVED", "(%d findings)" % len(fails)); bad += not ok
        shutil.rmtree(d)
    return 1 if bad else 0

sys.exit(main())

#!/usr/bin/env python3
"""Generate the ORIGINAL fallback glove cursor (B522-B1) for source/art_fallbacks.c.

Our own drawing: a white cartoon glove, thick outline, banded cuff (top right), the finger
pointing down-left. Four poses, each 32x32 px (16 tiles, 4bpp, tonc 1D, tiles row-major 4x4).
The grids below are the artwork's used area anchored at (0,0); the generator pads them with
transparent to 32x32. One char per palette role:
  .  index 0   transparent        o  index 2   dark outline
  e  index 1   light edge         w  index 3   white fill
  l  index 11  light shade        m  index 12  mid shade
Indices 4 and 5 are never used (the box screen overwrites them).

Usage: gen_glove_art.py            print the C block (between the BEGIN/END markers)
       gen_glove_art.py --check    exit 1 if source/art_fallbacks.c's block differs
       gen_glove_art.py --png F    also write a preview PNG (needs PIL)
Stdlib only; run with python3 -I.
"""
import sys
from pathlib import Path

ROLE = {".": 0, "e": 1, "o": 2, "w": 3, "l": 11, "m": 12}
# RGB per used palette index (BGR555 is derived); 0 is transparent.
RGB = {1: (236, 238, 246), 2: (24, 28, 56), 3: (255, 255, 255), 11: (212, 216, 232), 12: (160, 168, 196)}
TILES, TILE_BYTES, CELL = 16, 32, 32
BEGIN = "/* BEGIN gen_glove_art.py (generated: do not edit by hand) */"
END = "/* END gen_glove_art.py */"
# pose -> (grid, expected tip (x, y) or None, expected bbox (w, h))
TIPS = {"cursor": ((3, 19), (18, 20)), "bounce": ((3, 19), (17, 20)),
        "reach": ((6, 17), (23, 18)), "grab": (None, (18, 17))}
ORDER = ("cursor", "reach", "bounce", "grab")  # the order art_fallbacks.c has always used

GRIDS = {
    "cursor": """
.........ooo......
........oeeeo.....
.......ommwweo....
........ommwweo...
.....oooewmmwweo..
...ooeeewwwmmwweo.
.ooeewwwwwwwmmwweo
oeewwwwwwwwwwmmlo.
oewwlwwwwwwwwwmo..
oemloewwwwwwwlo...
.ooo.omwwwwwwweo..
....oewwwwwwwwlo..
....oewwwwwwwwweo.
...oewwwmwwmwwmo..
..oewwwloewmwwlo..
..oewwlo.omwmlo...
.oewwmo..ooeoo....
.oewwlo....o......
.oemlo............
..ooo.............
""",
    "bounce": """
........ooo......
.......oeeeo.....
......ommwweo....
.......ommwweo...
.....ooewmmwweo..
...ooeewwwmmwweo.
.ooeewwwwwwmmwweo
oeewwwwwwwwwmmlo.
oewwwwwwwwwwwmo..
oemlmwwwwwwwmo...
.oooemmwwwwwlo...
....oewwwwwwweo..
....oewwwwwwwmo..
...oewwwmwmwwlo..
..oewwwmmmwwlo...
..oewwloommlo....
.oewwmo..ooo.....
.oewwlo..........
.oemlo...........
..ooo............
""",
    "reach": """
..............ooo......
.............oeeeo.....
............ommwweo....
.............ommwweo...
...........ooewmmwweo..
.....ooo..oeewwwmmwweo.
.ooooeeeooewwwwwwmmwweo
oeeeewwweewwwwwwwwmmlo.
oemmmmlwwwwwwwwwwlomo..
.ooooooewwwwwwwwmo.o...
.......oewwwwwwwmo.....
......oewwwwwwwwmo.....
.....oewwwlmwwwwmo.....
....oewwwloewwwwlo.....
...oewwwlo.oewwlo......
...oewwlo..oemlo.......
...oemlo....ooo........
....ooo................
""",
    "grab": """
........ooo......
.......oeeeo.....
......ommwweo....
.......ommwweo...
.....ooewmmwweo..
....oeewwwmmwweo.
...oewwwwwwmmwweo
...oewwwwwwwmmlo.
...oewwwwwwwwmo..
...oewwwwwwwmo...
.oommmmmmmmwlo...
oeewwwwwwwwlo....
ommwwmwwmwwweo...
oelwwmwwmwmlo....
.ooewmwwmwmo.....
...oemmmmmlo.....
....ooooooo......
""",
}


def pixels(name):
    """32x32 list of palette indices for pose `name`."""
    rows = [r for r in GRIDS[name].strip("\n").split("\n")]
    assert 0 < len(rows) <= CELL, name
    px = [[0] * CELL for _ in range(CELL)]
    for y, row in enumerate(rows):
        assert 0 < len(row) <= CELL, (name, y)
        for x, ch in enumerate(row):
            assert ch in ROLE, (name, x, y, ch)
            px[y][x] = ROLE[ch]
    return px


def encode(px):
    """tonc 1D 4bpp: 4x4 tiles row-major; per tile 8 rows x 4 bytes, low nibble = left pixel."""
    out = bytearray()
    for ty in range(CELL // 8):
        for tx in range(CELL // 8):
            for r in range(8):
                y = ty * 8 + r
                for i in range(4):
                    x = tx * 8 + 2 * i
                    out.append(px[y][x] | (px[y][x + 1] << 4))
    assert len(out) == TILES * TILE_BYTES
    return bytes(out)


def bbox(px):
    xs = [x for row in px for x, v in enumerate(row) if v]
    ys = [y for y, row in enumerate(px) if any(row)]
    assert xs and ys and min(xs) == 0 and min(ys) == 0
    return max(xs) + 1, max(ys) + 1


def check_art():
    for name, (tip, size) in TIPS.items():
        px = pixels(name)
        w, h = bbox(px)
        assert abs(w - size[0]) <= 1 and abs(h - size[1]) <= 1, (name, w, h, size)
        assert all(v not in (4, 5) for row in px for v in row), name + ": index 4/5 used"
        assert {v for row in px for v in row} <= set(ROLE.values()), name
        if tip:
            assert px[tip[1]][tip[0]] != 0, (name, "tip not opaque")
        # index 0 outside the shape: every transparent pixel is outside the 4-neighbour fill (outline closes it)
        for y, row in enumerate(px):
            for x, v in enumerate(row):
                if v == 0:
                    continue
                if v != 2:  # a filled pixel must not touch transparency (the outline closes the shape)
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        nx, ny = x + dx, y + dy
                        assert 0 <= nx < CELL and 0 <= ny < CELL and px[ny][nx] != 0, (name, x, y)


def c_block():
    check_art()
    pal = [0] * 16
    for idx, (r, g, b) in RGB.items():
        pal[idx] = (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10)
    lines = [BEGIN,
             "__attribute__((weak)) const uint16_t hand_oam_pal[16] = {",
             "  [0] = 0x0000,      /* slot 0 transparent */"]
    names = {1: "light edge", 2: "dark outline", 3: "white fill", 11: "light shade", 12: "mid shade"}
    for idx in sorted(names):
        lines.append("  [%d] = 0x%04X,%s/* %s */" % (idx, pal[idx], " " * (6 if idx < 10 else 5), names[idx]))
    lines.append("};")
    for name in ORDER:
        data = encode(pixels(name))
        lines.append("__attribute__((weak)) const uint8_t hand_oam_%s_tiles[HAND_OAM_TILES * HAND_OAM_TILE_BYTES] = {" % name)
        for i in range(0, len(data), 16):
            lines.append("  " + ",".join("0x%02X" % b for b in data[i:i + 16]) + ",")
        lines.append("};")
        lines.append("")
    lines[-1] = END
    return "\n".join(lines) + "\n"


def write_png(path):
    from PIL import Image  # optional
    sheet = Image.new("RGB", (CELL * 4 * 4, CELL * 4 * 2), (0, 0, 0))
    for bi, bg in enumerate(((40, 80, 160), (60, 140, 70))):
        for pi, name in enumerate(ORDER):
            px = pixels(name)
            for y in range(CELL):
                for x in range(CELL):
                    c = RGB.get(px[y][x], bg)
                    for sy in range(4):
                        for sx in range(4):
                            sheet.putpixel((pi * CELL * 4 + x * 4 + sx, bi * CELL * 4 + y * 4 + sy), c)
    sheet.save(path)


def main(argv):
    target = Path(__file__).resolve().parent.parent / "source" / "art_fallbacks.c"
    blk = c_block()
    if "--png" in argv:
        try:
            write_png(argv[argv.index("--png") + 1])
        except ImportError:
            print("PIL not importable: no preview", file=sys.stderr)
    if "--check" in argv:
        text = target.read_text()
        a, b = text.find(BEGIN), text.find(END)
        if a < 0 or b < 0 or text[a:b + len(END)] + "\n" != blk:
            print("art_fallbacks.c glove block differs from tools/gen_glove_art.py", file=sys.stderr)
            return 1
        print("glove block matches")
        return 0
    sys.stdout.write(blk)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

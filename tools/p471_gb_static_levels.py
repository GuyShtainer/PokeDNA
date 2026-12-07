#!/usr/bin/env python3 -I
"""P471-D probe: print species/level pairs of the scripted fixed wild encounters.

Reads Gold.gbc and Crystal.gbc read-only; writes nothing.  The load-wild-mon
script command is `op species level`.  The opcode is found by calibration: the
one byte that precedes BOTH known pairs (Lugia, Ho-Oh) of that ROM, so no
opcode number is assumed.  Usage: p471_gb_static_levels.py [ROM_DIR]
"""
import sys
from pathlib import Path

DEFAULT_DIR = Path("/Users/guyshtainer/VSCodeProjects/gba-toolkit/roms/gb")
# ROM file, calibration pairs (species, level).
ROMS = (
    ("Gold.gbc", ((249, 40), (249, 70), (250, 40), (250, 70))),
    ("Crystal.gbc", ((249, 60), (250, 60), (251, 30))),
)
REPORT = (243, 244, 245, 249, 250, 251, 143, 131, 185)


def opcode_before(data, pair):
    return {data[i] for i in range(len(data) - 2) if (data[i + 1], data[i + 2]) == pair}


def calibrate(data, pairs):
    ops = set.intersection(*(opcode_before(data, p) for p in pairs))
    if len(ops) != 1:
        raise SystemExit(f"calibration ambiguous: {sorted(ops)}")
    return ops.pop()


def main(argv):
    rom_dir = Path(argv[1]) if len(argv) > 1 else DEFAULT_DIR
    for name, pairs in ROMS:
        data = (rom_dir / name).read_bytes()
        op = calibrate(data, pairs)
        print(f"{name}: load-wild-mon opcode 0x{op:02X}")
        for sp in REPORT:
            hits = sorted({(i, data[i + 2]) for i in range(len(data) - 2)
                           if data[i] == op and data[i + 1] == sp and 2 <= data[i + 2] <= 100})
            print(f"  species {sp}: levels {[lv for _, lv in hits]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

"""B537 B1: the old Poke Ball caught-mark grid must never come back.

Fails if any distinctive row of the retired 11x11 ball glyph appears in source/
or in a built PokeDNA-artless.gba. Rows are stored split so this file itself
does not contain them whole.
"""
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OLD_ROWS = [
    "1222" + "1112221" + "",   # equator row with centre notch
    "11111" + "411111",        # button row
    "1333" + "1113331",        # lower band row
    "13333" + "33331",         # white bottom row
]
OLD_ROWS = [r[:11] for r in OLD_ROWS]


def scan_source() -> list[str]:
    """Return 'file: row' hits for old rows in tracked-style source files."""
    hits = []
    for path in sorted((ROOT / "source").rglob("*")):
        if path.suffix not in (".c", ".h", ".inc"):
            continue
        text = path.read_text(errors="replace")
        for row in OLD_ROWS:
            if row in text:
                hits.append(f"{path.name}: {row}")
    return hits


def scan_rom() -> list[str]:
    """Return hits in the artless ROM, if one is built."""
    rom = ROOT / "PokeDNA-artless.gba"
    if not rom.exists():
        print("note: no PokeDNA-artless.gba, ROM scan skipped")
        return []
    data = rom.read_bytes()
    return [f"rom: {r}" for r in OLD_ROWS if r.encode() in data]


def main() -> int:
    hits = scan_source() + scan_rom()
    if hits:
        print("FAIL old Poke Ball grid row reappeared:", *hits, sep="\n  ")
        return 1
    print("ok: no old Poke Ball grid row in source/ or the artless ROM")
    return 0


if __name__ == "__main__":
    sys.exit(main())

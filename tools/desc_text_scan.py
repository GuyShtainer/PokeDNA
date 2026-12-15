"""Scan a ROM for three Game Freak description fragments without storing them.

Usage: python3 -I tools/desc_text_scan.py <file.gba>
Prints one line "hit <length>" per fragment found; exit 0 = clean, 1 = hit,
2 = usage/IO error. The fragments are stored only as (length, SHA-256) pairs
(B537 R1, same idea as commit 3c401800 for the tests): every printable-ASCII
run of the file is slid over with each stored length and hashed.
"""
import hashlib
import re
import sys
from pathlib import Path

# (length, sha256) of the item / ability / move description fragments.
FRAGMENT_HASHES = {
    24: "cacff06116ba3d0ec7581b0be4bdd7c1efe99f2b10ad74c8ec40cfdb39c9a674",
    22: "3fefb07b5e0a5981d221de92ebc56a1a302ef34a4c04856072d019b8d743ab98",
    28: "dbf22589411611178d038cf78b0040b36b399b58b1208974acd83af008d1abd1",
}
RUN = re.compile(rb"[\x20-\x7e]{4,}")  # what `strings` prints


def find_hits(data: bytes) -> list[int]:
    """Return the lengths of the stored fragments found in any printable run of data."""
    wanted = {v: k for k, v in FRAGMENT_HASHES.items()}
    found: set[int] = set()
    for match in RUN.finditer(data):
        run = match.group()
        for length in FRAGMENT_HASHES:
            for start in range(0, len(run) - length + 1):
                digest = hashlib.sha256(run[start:start + length]).hexdigest()
                if digest in wanted:
                    found.add(wanted[digest])
    return sorted(found)


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        data = Path(argv[1]).read_bytes()
    except OSError as exc:
        print(f"cannot read {argv[1]}: {exc}", file=sys.stderr)
        return 2
    hits = find_hits(data)
    for length in hits:
        print(f"hit {length}")
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

"""Fail unless every linked object of a build maps to a tracked source or a named allowlist.

Usage: python3 -I tools/check_linked_objects.py <build-dir>   (e.g. build-artless)
B537 N9: the artless build is a denylist (Makefile PDNA_ART_CFILES), so a new gitignored
generator output not on that list would link silently and only the size tripwire would
notice. This check asks `git ls-files` for a tracked .c/.cpp/.s/.S of the same stem for
every .o in the build dir; an object with none must be in GENERATED_FACTUAL.
Exit 0 = clean, 1 = unmapped object(s), 2 = usage/IO error (an empty build dir is an
error, never a pass).
"""
import subprocess
import sys
from pathlib import Path

# Untracked (gitignored) generated tables that are factual data, numbers and names
# written by tools/gen_*.py from the games' own data; never art, never description text.
GENERATED_FACTUAL = {
    "data_tables": "species/move/item/ability NAME tables and base numbers (tools/gen_data.py)",
    "encounters": "wild encounter slot numbers read from the ROM (tools/gen_encounters.py)",
    "evolutions": "evolution method/level numbers (tools/gen_evolutions.py)",
    "gb1_base_gen": "Gen-1 base-stat numbers (tools/gen_gb1_base.py)",
    "gb_legal_gen": "Gen-1/2 legitimacy fact tables, numbers only (tools/gen_gb_legal.py)",
    "gb_fields": "Gen-1/2 save field offsets and bit positions (tools/gen_gbfields.py)",
    "gb_flags": "Gen-1/2 event-flag indices (tools/gen_gbfields.py)",
    "learnsets": "Gen-3 level-up/TM learnset numbers (tools/gen_legality.py)",
    "learnsets2": "Gen-1/2 learnset numbers (tools/gen_learnsets2.py)",
    "ingame_trades": "in-game trade PID/IV/OT-id numbers read from the ROM (tools/gen_trades.py)",
    "statics": "static/gift encounter numbers read from the ROM (tools/gen_statics.py)",
}
SOURCE_SUFFIXES = (".c", ".cpp", ".s", ".S")


def tracked_stems(root: Path) -> set[str]:
    """Return the file stems of every tracked source file."""
    out = subprocess.run(["git", "-C", str(root), "ls-files"], check=True,
                         capture_output=True, text=True).stdout
    return {Path(p).stem for p in out.splitlines() if p.endswith(SOURCE_SUFFIXES)}


def unmapped(objects: list[Path], stems: set[str]) -> list[str]:
    """Return object stems that have neither a tracked source nor an allowlist entry."""
    return sorted(o.stem for o in objects
                  if o.stem not in stems and o.stem not in GENERATED_FACTUAL)


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    build = Path(argv[1])
    objects = sorted(build.glob("*.o"))
    if not objects:
        print(f"check_linked_objects: no .o files in {build} -- the check did NOT run", file=sys.stderr)
        return 2
    root = Path(__file__).resolve().parent.parent
    bad = unmapped(objects, tracked_stems(root))
    if bad:
        print(f"*** FATAL: {len(bad)} linked object(s) in {build} have no tracked source and are not"
              " on the factual-table allowlist (tools/check_linked_objects.py):", file=sys.stderr)
        for name in bad:
            print(f"***   {name}.o", file=sys.stderr)
        return 1
    print(f"check_linked_objects: OK -- {len(objects)} objects, every one tracked or allowlisted factual")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

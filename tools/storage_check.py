#!/usr/bin/env python3
"""PokeDNA storage map check (Guy 2026-12-14: "take control over the volumes of storage you take").

Two maps under docs/storage/:
  in-use.tsv  path, owner (item/lane), made (date), frees_when (the event after which it is unused)
  unused.tsv  path, since (date), why  -- the goal is to keep this map EMPTY: anything here gets deleted
              (git worktree remove for a worktree, ClearCache scan.py --apply --only / --trash for the rest).

Every entry directly under <MAIN>/tmp/ must appear in one of the two maps, and the whole project must stay
under the budget. Prints one summary line; exits 1 on an unmapped entry, a missing in-use path, or an
over-budget project; with --strict also when unused.tsv is not empty.

  python3 -I tools/storage_check.py            check (one line)
  python3 -I tools/storage_check.py --list     sizes of every mapped path, biggest first
  python3 -I tools/storage_check.py --unuse PATH WHY   move a row from in-use to unused
  python3 -I tools/storage_check.py --drop PATH        remove a row once its path is deleted
"""
from __future__ import annotations

import argparse
import datetime
import subprocess
import sys
from pathlib import Path

MAIN = Path(__file__).resolve().parent.parent
MAP_DIR = MAIN / "docs" / "storage"
IN_USE = MAP_DIR / "in-use.tsv"
UNUSED = MAP_DIR / "unused.tsv"
IN_USE_HEADER = "path\towner\tmade\tfrees_when"
UNUSED_HEADER = "path\tsince\twhy"
# Budget (Guy 2026-12-14). Peak = main checkout ~1.5 GB + docs/states ~1 GB + up to 7 live lane worktrees with their
# emulator outputs at ~0.8 GB each. Idle steady state is ~2.5 GB.
BUDGET_WARN_GB = 8.0
BUDGET_HARD_GB = 10.0
# Small files the scratch folder always holds; mapping them adds nothing.
IGNORED_NAMES = {".DS_Store", "pdna-chk.log", "pdna-commit.sh"}


def read_rows(path: Path, header: str) -> list[list[str]]:
    """Return the data rows of a map TSV (creating it with its header if absent)."""
    if not path.exists():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(header + "\n")
        return []
    lines = path.read_text().splitlines()
    if not lines or lines[0] != header:
        raise SystemExit(f"storage_check: {path} must start with the header line: {header}")
    return [line.split("\t") for line in lines[1:] if line.strip()]


def write_rows(path: Path, header: str, rows: list[list[str]]) -> None:
    """Rewrite a map TSV with its header and the given rows."""
    path.write_text("\n".join([header] + ["\t".join(row) for row in rows]) + "\n")


def size_bytes(path: Path) -> int:
    """Disk use of a path in bytes (du -sk), 0 when it does not exist."""
    if not path.exists():
        return 0
    result = subprocess.run(["du", "-sk", str(path)], capture_output=True, text=True, check=False)
    first = result.stdout.split()
    return int(first[0]) * 1024 if first else 0


def resolve(path_text: str) -> Path:
    """A map path is absolute or relative to <MAIN>."""
    path = Path(path_text)
    return path if path.is_absolute() else MAIN / path


def gigabytes(byte_count: int) -> str:
    """Format a byte count as GB with two decimals."""
    return f"{byte_count / 1e9:.2f} GB"


def check(strict: bool, show_list: bool) -> int:
    """Run the check; return the exit status."""
    in_use = read_rows(IN_USE, IN_USE_HEADER)
    unused = read_rows(UNUSED, UNUSED_HEADER)
    mapped = {resolve(row[0]).resolve() for row in in_use + unused}
    problems: list[str] = []
    tmp_dir = MAIN / "tmp"
    for entry in sorted(tmp_dir.iterdir()) if tmp_dir.exists() else []:
        if entry.name in IGNORED_NAMES or entry.name.startswith("clearcache-scan"):
            continue
        if entry.resolve() not in mapped:
            problems.append(f"unmapped tmp/{entry.name}")
    for row in in_use:
        if not resolve(row[0]).exists():
            problems.append(f"in-use path gone (drop its row): {row[0]}")
    total = size_bytes(MAIN)
    if total > BUDGET_HARD_GB * 1e9:
        problems.append(f"over the {BUDGET_HARD_GB:.0f} GB budget")
    if strict and unused:
        problems.append(f"{len(unused)} unused row(s) still on disk")
    if show_list:
        sized = sorted(((size_bytes(resolve(row[0])), "in-use", row[0]) for row in in_use), reverse=True)
        sized += sorted(((size_bytes(resolve(row[0])), "UNUSED", row[0]) for row in unused), reverse=True)
        for byte_count, state, path_text in sized:
            print(f"{gigabytes(byte_count):>10}  {state:6}  {path_text}")
    warn = " WARN over 8 GB" if total > BUDGET_WARN_GB * 1e9 else ""
    verdict = "FAIL" if problems else "OK"
    print(f"storage_check: {verdict}: project {gigabytes(total)} of {BUDGET_HARD_GB:.0f} GB{warn}; "
          f"{len(in_use)} in use, {len(unused)} unused" + ("; " + "; ".join(problems) if problems else ""))
    return 1 if problems else 0


def unuse(path_text: str, why: str) -> int:
    """Move a row from the in-use map to the unused map."""
    in_use = read_rows(IN_USE, IN_USE_HEADER)
    unused = read_rows(UNUSED, UNUSED_HEADER)
    keep = [row for row in in_use if row[0] != path_text]
    if len(keep) == len(in_use):
        raise SystemExit(f"storage_check: {path_text} is not in {IN_USE.name}")
    unused.append([path_text, datetime.date.today().isoformat(), why])
    write_rows(IN_USE, IN_USE_HEADER, keep)
    write_rows(UNUSED, UNUSED_HEADER, unused)
    print(f"storage_check: {path_text} moved to unused")
    return 0


def drop(path_text: str) -> int:
    """Remove a row from either map once its path has been deleted."""
    if resolve(path_text).exists():
        raise SystemExit(f"storage_check: {path_text} still exists; delete it first")
    for path, header in ((IN_USE, IN_USE_HEADER), (UNUSED, UNUSED_HEADER)):
        rows = read_rows(path, header)
        write_rows(path, header, [row for row in rows if row[0] != path_text])
    print(f"storage_check: {path_text} dropped")
    return 0


def main() -> int:
    """Parse arguments and run the chosen action."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--strict", action="store_true", help="also fail while unused.tsv is not empty")
    parser.add_argument("--list", action="store_true", help="print the size of every mapped path")
    parser.add_argument("--unuse", nargs=2, metavar=("PATH", "WHY"), help="move PATH from in-use to unused")
    parser.add_argument("--drop", metavar="PATH", help="remove PATH's row after deleting it")
    args = parser.parse_args()
    if args.unuse:
        return unuse(*args.unuse)
    if args.drop:
        return drop(args.drop)
    return check(args.strict, args.list)


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""pdna_states.py -- the save-state library helper (Guy's rule 2026-12-08;
gba-toolkit docs/kb/save-state-library.md).

A shot tool that needs "the Gold map screen" calls `start_from(session, "gb-map", "gold-map",
recipe, ...)`: the stored mGBA state is loaded when its fingerprint still fits, otherwise the
recipe is replayed once from boot, the new state saved atomically and its MAP.md row rewritten.
Every later caller in the same build then loads it instead of walking the menus again.

Layout (under <MAIN>/states/, gitignored, one folder per project):
    README.md                    index, one line per set
    <set>/MAP.md                 one table row per state
    <set>/<name>.state           the raw mGBA state (written as <name>.state.tmp, then renamed)

Fingerprints
    retail  : "rom:<sha1 of the ROM file>"             valid for as long as that ROM is.
    own-rom : "img:<sha1 of the built image>+git:<8>"  the state fits when the image sha1 is the
              same; the git sha is recorded for the human reader only -- byte-identical images
              have identical RAM layouts, so a commit that did not move the image keeps its states.
A state is also remade when the mGBA version recorded in its row differs from the running one.

The module is pure Python; it never imports mgba.  The session object only needs:
    .core.save_raw_state() / .core.load_raw_state(bytes) -> bool, .run(n), .tap(*names, settle=),
    .press_n(name, n, settle=)
"""
from __future__ import annotations

import datetime
import hashlib
import os
import re
import subprocess
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Sequence, Union

ROOT = Path(__file__).resolve().parent.parent
MAP_COLUMNS = ("name", "what it shows", "kind", "fits", "recipe", "mGBA", "made")
KINDS = ("retail", "own-rom")
LOAD_REFRESH_FRAMES = 1   # frames run after a load (and after a save): the video buffer is stale until one runs
_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]*$")

Step = tuple          # ("run", n) | ("tap", names, settle) | ("press", name, n, settle)
RecipeFn = Callable[[object], None]


def main_checkout() -> Path:
    """The checkout that owns states/: a lane worktree lives at <MAIN>/tmp/<lane>."""
    if ROOT.parent.name == "tmp":
        return ROOT.parent.parent
    return ROOT


def states_root() -> Path:
    env = os.environ.get("PDNA_STATES_DIR")
    return Path(env) if env else main_checkout() / "states"


def state_dir(set_name: str, root: "Path | None" = None) -> Path:
    if not _NAME_RE.match(set_name):
        raise ValueError(f"bad set name {set_name!r}")
    return (root if root is not None else states_root()) / set_name


def state_path(set_name: str, name: str, root: "Path | None" = None) -> Path:
    if not _NAME_RE.match(name):
        raise ValueError(f"bad state name {name!r}")
    return state_dir(set_name, root) / f"{name}.state"


# ---- recipes ---------------------------------------------------------------------------------

@dataclass(frozen=True)
class Recipe:
    """What to do from a fresh Session to reach the screen.  `steps` is data (so the MAP row can
    print it); `fn` is an escape hatch for a boot helper the shot tools already own (then `text`
    must say what it does)."""
    save: str                                   # the save file / image the run starts from
    steps: Sequence[Step] = ()
    fn: "RecipeFn | None" = None
    text: str = ""

    def describe(self) -> str:
        if self.text:
            body = self.text
        else:
            parts = []
            for st in self.steps:
                if st[0] == "run":
                    parts.append(f"run {st[1]}")
                elif st[0] == "tap":
                    parts.append("tap " + "+".join(st[1]))
                elif st[0] == "press":
                    parts.append(f"{st[1]} x{st[2]}")
                else:
                    raise ValueError(f"unknown recipe step {st!r}")
            body = ", ".join(parts)
        return f"{self.save}: {body}".replace("|", "/")

    def replay(self, session: object) -> None:
        if self.fn is not None:
            self.fn(session)
        for st in self.steps:
            kind = st[0]
            if kind == "run":
                session.run(st[1])
            elif kind == "tap":
                session.tap(*st[1], settle=st[2])
            elif kind == "press":
                session.press_n(st[1], st[2], settle=st[3])
            else:
                raise ValueError(f"unknown recipe step {st!r}")


def run(n: int) -> Step:
    return ("run", n)


def tap(names: "str | Sequence[str]", settle: int) -> Step:
    return ("tap", (names,) if isinstance(names, str) else tuple(names), settle)


def press(name: str, n: int, settle: int) -> Step:
    return ("press", name, n, settle)


# ---- fingerprints ----------------------------------------------------------------------------

def sha1_file(path: "Path | str") -> str:
    h = hashlib.sha1()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def git_sha(repo: "Path | None" = None) -> str:
    r = subprocess.run(["git", "-C", str(repo or ROOT), "rev-parse", "--short=8", "HEAD"],
                       capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 and r.stdout.strip() else "nogit"


def fingerprint(kind: str, rom_or_image: "Path | str", repo: "Path | None" = None) -> str:
    if kind == "retail":
        return f"rom:{sha1_file(rom_or_image)}"
    if kind == "own-rom":
        return f"img:{sha1_file(rom_or_image)}+git:{git_sha(repo)}"
    raise ValueError(f"kind must be one of {KINDS}, got {kind!r}")


def fits(kind: str, stored: str, current: str) -> bool:
    """Does a stored fingerprint still describe the current ROM/image?  Own-rom compares the image
    sha1 only (see the module docstring); retail compares the whole string."""
    if kind == "own-rom":
        return _img_part(stored) is not None and _img_part(stored) == _img_part(current)
    return stored == current


def _img_part(fp: str) -> "str | None":
    m = re.match(r"^img:([0-9a-f]{40})(?:\+git:\S+)?$", fp.strip())
    return m.group(1) if m else None


# ---- MAP.md ----------------------------------------------------------------------------------

def _header() -> str:
    return ("| " + " | ".join(MAP_COLUMNS) + " |\n|" + "---|" * len(MAP_COLUMNS) + "\n")


def _cell(text: str) -> str:
    return " ".join(str(text).replace("|", "/").split())


def map_path(set_name: str, root: "Path | None" = None) -> Path:
    return state_dir(set_name, root) / "MAP.md"


def read_map(set_name: str, root: "Path | None" = None) -> "dict[str, dict[str, str]]":
    path = map_path(set_name, root)
    if not path.is_file():
        return {}
    rows: dict[str, dict[str, str]] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line.startswith("|") or line.startswith("|---"):
            continue
        cells = [c.strip() for c in line.strip().strip("|").split("|")]
        if len(cells) != len(MAP_COLUMNS) or cells[0] == MAP_COLUMNS[0]:
            continue
        rows[cells[0]] = dict(zip(MAP_COLUMNS, cells))
    return rows


def write_map_row(set_name: str, row: "dict[str, str]", root: "Path | None" = None) -> None:
    """Append the row, or replace the one with the same name (order of the others is kept)."""
    missing = [c for c in MAP_COLUMNS if c not in row]
    if missing:
        raise ValueError(f"MAP row lacks columns {missing}")
    rows = read_map(set_name, root)
    rows[row["name"]] = {c: _cell(row[c]) for c in MAP_COLUMNS}
    body = f"# {set_name} states\n\nOne row per state. Rule + layout: gba-toolkit docs/kb/save-state-library.md.\n\n"
    body += _header()
    for r in rows.values():
        body += "| " + " | ".join(r[c] for c in MAP_COLUMNS) + " |\n"
    atomic_write(map_path(set_name, root), body.encode("utf-8"))


# ---- atomic write ----------------------------------------------------------------------------

def atomic_write(path: Path, data: bytes) -> None:
    """Write `<path>.tmp`, flush it to disk, then rename over `path`: a parallel lane reads the old
    file or the whole new one, never a half-written state."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    with open(tmp, "wb") as fh:
        fh.write(data)
        fh.flush()
        os.fsync(fh.fileno())
    os.replace(tmp, path)


def mgba_version() -> str:
    """The running libmgba's version string (e.g. "mGBA 0.10.5"); needs the vendor path on sys.path
    (gb_shots.load_mgba() puts it there)."""
    import mgba  # noqa: PLC0415 -- lazy: the host tests never load the emulator
    return str(mgba.libmgba_version_string())


# ---- the one entry point shot tools call -----------------------------------------------------

@dataclass(frozen=True)
class StateResult:
    loaded: bool            # True: an existing state fitted and was loaded; False: remade by recipe
    path: Path
    reason: str             # "fits" or why it was remade


def stale_reason(set_name: str, name: str, kind: str, current_fp: str, mgba_version: str,
                 root: "Path | None" = None) -> "str | None":
    """None when the stored state fits; otherwise a short reason."""
    path = state_path(set_name, name, root)
    row = read_map(set_name, root).get(name)
    if row is None:
        return "no MAP row"
    if not path.is_file():
        return "no state file"
    if row["kind"] != kind:
        return f"kind changed ({row['kind']} -> {kind})"
    if not fits(kind, row["fits"], current_fp):
        return "fingerprint differs"
    if row["mGBA"] != mgba_version:
        return f"mGBA {row['mGBA']} -> {mgba_version}"
    return None


def get_or_make(session: object, set_name: str, name: str, recipe: Recipe, *, what: str,
                kind: str = "own-rom", rom: "Path | str | None" = None, mgba_ver: "str | None" = None,
                root: "Path | None" = None, repo: "Path | None" = None) -> StateResult:
    """Put `session` on the screen `recipe` describes.  `rom` is the file the fingerprint covers
    (default: the session's own image, session.rom_path).  Raises RuntimeError if the core refuses
    a state it just saved or one the library holds for it (never a silent fall-through)."""
    target = rom if rom is not None else getattr(session, "rom_path")
    current = fingerprint(kind, target, repo)
    ver = mgba_ver if mgba_ver is not None else mgba_version()
    reason = stale_reason(set_name, name, kind, current, ver, root)
    path = state_path(set_name, name, root)
    if reason is None:
        if not session.core.load_raw_state(path.read_bytes()):
            reason = "core refused the stored state"
        else:
            session.run(LOAD_REFRESH_FRAMES)   # load_raw_state leaves the video buffer stale until a frame runs
            return StateResult(True, path, "fits")
    recipe.replay(session)
    atomic_write(path, bytes(session.core.save_raw_state()))
    write_map_row(set_name, {
        "name": name, "what it shows": what, "kind": kind, "fits": current,
        "recipe": recipe.describe(), "mGBA": ver,
        "made": datetime.date.today().isoformat()}, root)
    session.run(LOAD_REFRESH_FRAMES)   # same one frame as the load path, so made and loaded callers see one frame
    return StateResult(False, path, reason)


def start_from(session: object, set_name: str, name: str, recipe: Recipe, **kw) -> StateResult:
    """Alias the shot tools import: `pdna_states.start_from(s, 'gb-map', 'gold-map', recipe, what=...)`."""
    return get_or_make(session, set_name, name, recipe, **kw)

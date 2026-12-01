#!/usr/bin/env python3
"""Build Guy's progress page and the entry file's lists from the status folders.

The status folders under docs/status/ are the only source: a file's folder is its
state, its head carries the page line and the price. Recorded hours come from
docs/hours.tsv. Items carry no price here, so the bar counts items done out of items not
parked, and the page shows recorded hours, never time left (a price is still read when an item has one).
Nothing reads the clock, so two runs give the same bytes.

Usage:
    python3 -I tools/mkprogress.py           write docs/progress.html and the lists in docs/status/README.md
    python3 -I tools/mkprogress.py --hours   print recorded hours per item (and hours left where priced), write nothing
"""
from __future__ import annotations

import argparse
import csv
import html
import json
import re
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
STATUS = REPO / "docs" / "status"
ENTRY = STATUS / "README.md"
LEDGER = REPO / "docs" / "hours.tsv"
PAGE = REPO / "docs" / "progress.html"
ENTRY_BUDGET = 60
GEN_BEGIN = "<!-- generated:begin (python3 -I tools/mkprogress.py; do not edit by hand) -->"
GEN_END = "<!-- generated:end -->"

# Folder name, word on the page, CSS class. The folder order is the reading order.
STATES = (
    ("1-in-progress", "now", "doing"),
    ("2-next", "next", "next"),
    ("3-waiting-on-guy", "waiting on you", "guy"),
    ("4-not-started", "to do", "todo"),
    ("5-done", "done", "done"),
    ("6-parked", "parked", "parked"),
)
STATE_NAMES = tuple(name for name, _, _ in STATES)
HANDOFF_NAME = "HANDOFF.md"
HANDOFF_STATE = "1-in-progress"


def find_handoffs() -> tuple[Path, ...]:
    """Return every handoff file: the one HANDOFF.md in the in-progress folder of the title being worked on."""
    return tuple(sorted(STATUS.glob(f"*/{HANDOFF_STATE}/{HANDOFF_NAME}")))
DONE, PARKED, WAITING = "5-done", "6-parked", "3-waiting-on-guy"
# Cart-check asks (hundreds, none blocking) sit in this subfolder so listing a state folder stays cheap (2026-12-01).
STATE_SUBFOLDERS = ("cart",)
ID_PREFIX = {"pokedna": ("P", "B", "ask-")}  # phases P<n>, backlog items B<number>, asks ask-<x>
GOALS_NAME = "GOALS.md"
GOAL_RE = re.compile(r"^- (\S+) \| ([^|]*) \| ([^|]*) \| (.*)$")
HEAD_KEYS = ("id", "title", "order", "kind", "parent", "page", "price", "figure", "stopline",
             "hours", "calibrates", "left", "default", "blocks", "target", "before", "proof")
SECTIONS = {
    "phase": ("What it is", "Exit gate", "Evidence", "Hours", "Pointers", "Lessons and notes"),
    "step": ("What it is", "Exit gate", "Evidence", "Hours", "Pointers", "Lessons and notes"),
    "ask": ("The ask", "Default", "Pointers"),
}
PRICE_RE = re.compile(r"^(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?) (recorded|plan)$")


class StatusError(Exception):
    """A status file, the ledger or the entry file breaks the format."""


@dataclass(frozen=True)
class Price:
    """A range of hours in one unit: 'recorded' (ledger hours) or 'plan' (the November plan's unit)."""

    low: float
    high: float
    unit: str


@dataclass(frozen=True)
class Item:
    """One status file: a phase, a step of a phase, or an ask to Guy."""

    ident: str
    title: str
    order: int
    kind: str
    state: str
    path: Path
    name: str
    page: str
    parent: str
    price: Price | None
    figure: float | None
    stopline: float | None
    claim: str
    calibrates: bool
    left: Price | None
    before: float
    default: str
    blocks: str
    target: str
    sections: dict[str, str]
    proof: str = "-"  # a closed cart check: "emulator" (proven there, Guy 2026-12-01) or "cart"


@dataclass(frozen=True)
class Goal:
    """One goal of a title, from a line of its GOALS.md: '- id | stage | name | gate'."""

    ident: str
    stage: str
    name: str
    gate: str


@dataclass(frozen=True)
class Title:
    """One game: its folder name, its name on the page and its tab order."""

    key: str
    name: str
    order: int


@dataclass(frozen=True)
class Row:
    """One row of the hours ledger."""

    date: str
    bet: str
    phase: str
    hours: float


@dataclass(frozen=True)
class Estimate:
    """Hours spent and hours left for one item or one group of items (recorded unit)."""

    spent: float
    low: float
    high: float
    middle: float

    @property
    def percent(self) -> int:
        """Return spent as a whole percentage of spent plus the middle of what is left."""
        total = self.spent + self.middle
        return round(100 * self.spent / total) if total > 0 else 0


@dataclass(frozen=True)
class Status:
    """Everything the page is built from."""

    asof: str
    goals: dict[str, tuple[Goal, ...]]
    now: tuple[str, ...]
    next_up: tuple[str, ...]
    titles: tuple[Title, ...]
    items: tuple[Item, ...]
    spent: dict[str, float]
    ratio: tuple[float, float] | None
    pace: float
    days: int


# ----------------------------------------------------------------------------- reading

def split_head(path: Path) -> tuple[dict[str, str], str]:
    """Return the key: value head of a status file and the text after it."""
    lines = path.read_text(encoding="utf-8").split("\n")
    if not lines or lines[0] != "---" or "---" not in lines[1:]:
        raise StatusError(f"{rel(path)}: no head between two '---' lines")
    end = lines.index("---", 1)
    head: dict[str, str] = {}
    for line in lines[1:end]:
        key, sep, value = line.partition(": ")
        if not sep or not value.strip():
            raise StatusError(f"{rel(path)}: head line is not 'key: value': {line!r}")
        if key in head:
            raise StatusError(f"{rel(path)}: head key twice: {key}")
        head[key] = value.strip()
    return head, "\n".join(lines[end + 1:])


def rel(path: Path) -> str:
    """Return a path as text relative to the repo."""
    return path.relative_to(REPO).as_posix()


def parse_price(text: str, path: Path, key: str) -> Price | None:
    """Return the price a head value states, or None for '-'."""
    if text == "-":
        return None
    match = PRICE_RE.match(text)
    if not match:
        raise StatusError(f"{rel(path)}: {key} must be 'LOW-HIGH recorded', 'LOW-HIGH plan' or '-': {text!r}")
    low, high = float(match.group(1)), float(match.group(2))
    if low > high:
        raise StatusError(f"{rel(path)}: {key} has low above high: {text!r}")
    return Price(low, high, match.group(3))


def parse_sections(body: str) -> tuple[str, dict[str, str]]:
    """Return the '# name' of a file and its '## section' texts."""
    name = ""
    sections: dict[str, str] = {}
    current = ""
    for line in body.split("\n"):
        if line.startswith("# ") and not name:
            name = line[2:].strip()
        elif line.startswith("## "):
            current = line[3:].strip()
            sections[current] = ""
        elif current:
            sections[current] += line + "\n"
    return name, {key: text.strip() for key, text in sections.items()}


def number(head: dict[str, str], key: str, path: Path) -> float | None:
    """Return a head value as a number, or None when the key is absent."""
    if key not in head:
        return None
    try:
        return float(head[key])
    except ValueError:
        raise StatusError(f"{rel(path)}: {key} is not a number: {head[key]!r}") from None


def parse_item(path: Path, title: str, state: str) -> Item:
    """Read one status file and check it against the fixed template."""
    head, body = split_head(path)
    unknown = [key for key in head if key not in HEAD_KEYS]
    if unknown:
        raise StatusError(f"{rel(path)}: unknown head key(s): {', '.join(unknown)}")
    for key in ("id", "title", "order", "kind", "page"):
        if key not in head:
            raise StatusError(f"{rel(path)}: head lacks '{key}'")
    kind = head["kind"]
    if kind not in SECTIONS:
        raise StatusError(f"{rel(path)}: kind must be phase, step or ask: {kind!r}")
    if head["title"] != title:
        raise StatusError(f"{rel(path)}: title says {head['title']!r} but the file is under {title}/")
    if not head["id"].startswith(ID_PREFIX.get(title, (title + "-",))):
        raise StatusError(f"{rel(path)}: id {head['id']!r} does not start with the title's prefix")
    if not head["order"].isdigit():
        raise StatusError(f"{rel(path)}: order is not a number: {head['order']!r}")
    stem_ok = path.name.startswith("ask-") if kind == "ask" else path.name.startswith(head["order"] + "-")
    if not stem_ok:
        raise StatusError(f"{rel(path)}: the file name must start with 'ask-' (asks) or with the order number")
    if (kind == "step") != ("parent" in head):
        raise StatusError(f"{rel(path)}: 'parent' is for steps, and every step needs one")
    name, sections = parse_sections(body)
    missing = [section for section in SECTIONS[kind] if not sections.get(section)]
    if not name or missing:
        raise StatusError(f"{rel(path)}: needs a '# name' line and these filled sections: {', '.join(missing) or '-'}")
    if kind != "ask" and state == DONE and sections["Evidence"].lower().startswith("none yet"):
        raise StatusError(f"{rel(path)}: a done item needs evidence (commit, gate line or review file)")
    if kind == "ask" and state == DONE and not sections.get("Answer"):
        raise StatusError(f"{rel(path)}: an answered ask needs an '## Answer' section with Guy's words")
    return Item(
        ident=head["id"], title=title, order=int(head["order"]), kind=kind, state=state, path=path,
        name=name, page=head["page"], parent=head.get("parent", ""),
        price=parse_price(head.get("price", "-"), path, "price"),
        figure=number(head, "figure", path), stopline=number(head, "stopline", path),
        claim=head.get("hours", "-"), calibrates=head.get("calibrates", "no") == "yes",
        left=parse_price(head.get("left", "-"), path, "left"),
        before=number(head, "before", path) or 0.0,
        default=head.get("default", "-"), blocks=head.get("blocks", "-"), target=head.get("target", ""),
        sections=sections, proof=head.get("proof", "-"))


def load_titles() -> tuple[Title, ...]:
    """Return the titles: every folder under docs/status/ that holds a TITLE.md."""
    titles = []
    for path in sorted(STATUS.glob("*/TITLE.md")):
        head, _ = split_head(path)
        for key in ("title", "name", "order"):
            if key not in head:
                raise StatusError(f"{rel(path)}: head lacks '{key}'")
        if head["title"] != path.parent.name:
            raise StatusError(f"{rel(path)}: title says {head['title']!r}, folder says {path.parent.name!r}")
        titles.append(Title(head["title"], head["name"], int(head["order"])))
    if not titles:
        raise StatusError("docs/status/: no title folder with a TITLE.md")
    return tuple(sorted(titles, key=lambda title: title.order))


def load_goals(title: Title) -> tuple[Goal, ...]:
    """Return the goals of one title, in file order: the '- id | stage | name | gate' lines of its GOALS.md."""
    path = STATUS / title.key / GOALS_NAME
    if not path.is_file():
        return ()
    goals = [Goal(*match.groups()) for match in
             (GOAL_RE.match(line) for line in path.read_text(encoding="utf-8").split("\n")) if match]
    goals = [Goal(g.ident, g.stage.strip(), g.name.strip(), g.gate.strip()) for g in goals]
    ids = [goal.ident for goal in goals]
    if len(set(ids)) != len(ids):
        raise StatusError(f"{rel(path)}: a goal id is used twice")
    return tuple(goals)


def state_files(state_folder: Path) -> list[Path]:
    """Return the entries of one state folder, with the files of its allowed subfolders (cart checks) in place of them.

    Raises StatusError for any other subfolder. The subfolder only shortens a listing; its files keep the folder's state.
    """
    entries: list[Path] = []
    for path in sorted(state_folder.glob("*")):
        if path.is_dir():
            if path.name not in STATE_SUBFOLDERS:
                raise StatusError(f"{rel(path)}: the only subfolders allowed in a state folder are {', '.join(STATE_SUBFOLDERS)}")
            entries.extend(sorted(path.glob("*")))
        else:
            entries.append(path)
    return entries


def load_items(titles: tuple[Title, ...]) -> tuple[Item, ...]:
    """Read every status file of every title; the folder is the state."""
    items: list[Item] = []
    for title in titles:
        folder = STATUS / title.key
        for child in sorted(folder.iterdir()):
            if child.is_dir() and child.name not in STATE_NAMES:
                raise StatusError(f"{rel(child)}: not a state folder; the states are {', '.join(STATE_NAMES)}")
        for state in STATE_NAMES:
            for path in state_files(folder / state):
                if path.suffix != ".md" or not path.is_file():
                    raise StatusError(f"{rel(path)}: a state folder holds item files (.md) only")
                if state == HANDOFF_STATE and path.name == HANDOFF_NAME:
                    continue  # the handoff lives beside the items it is about; it is not an item
                items.append(parse_item(path, title.key, state))
    check_items(items, {title.key: load_goals(title) for title in titles})
    return tuple(sorted(items, key=lambda item: (item.title, item.order, item.ident)))


def check_items(items: list[Item], goals: dict[str, tuple[Goal, ...]]) -> None:
    """Check what one file cannot know: ids are unique, every step's parent is a phase, every target is a goal."""
    seen: dict[str, Path] = {}
    for item in items:
        if item.ident in seen:
            raise StatusError(f"{rel(item.path)}: id {item.ident} is also in {rel(seen[item.ident])}")
        seen[item.ident] = item.path
    phases = {item.ident for item in items if item.kind == "phase"}
    for item in items:
        if item.kind == "step" and item.parent not in phases:
            raise StatusError(f"{rel(item.path)}: parent {item.parent!r} is not a phase")
        if item.target and item.target not in {goal.ident for goal in goals.get(item.title, ())}:
            raise StatusError(f"{rel(item.path)}: target {item.target!r} is not a goal id of {GOALS_NAME}")


def load_ledger() -> tuple[Row, ...]:
    """Read docs/hours.tsv."""
    rows = []
    with LEDGER.open(encoding="utf-8", newline="") as handle:
        for line, record in enumerate(csv.DictReader(handle, delimiter="\t"), 2):
            try:
                rows.append(Row(record["date"], record["bet"], record["phase"], float(record["hours"])))
            except (KeyError, TypeError, ValueError):
                raise StatusError(f"docs/hours.tsv:{line}: needs date, bet, phase and a number of hours") from None
    return tuple(rows)


def claim_hours(items: tuple[Item, ...], rows: tuple[Row, ...]) -> dict[str, float]:
    """Give every ledger row to exactly one item and return the hours per item id.

    An item claims a ledger phase with 'hours: PHASE', or part of one with
    'hours: PHASE ~ regex' (matched against the bet column). The regex form wins
    over the plain form. A row nobody claims, or two claim, is an error.
    """
    plain: dict[str, list[Item]] = {}
    narrow: dict[str, list[tuple[re.Pattern[str], Item]]] = {}
    for item in items:
        if item.claim == "-":
            continue
        phase, sep, pattern = item.claim.partition(" ~ ")
        if sep:
            narrow.setdefault(phase, []).append((re.compile(pattern), item))
        else:
            plain.setdefault(phase, []).append(item)
    spent = {item.ident: 0.0 for item in items}
    for row in rows:
        owners = [item for pattern, item in narrow.get(row.phase, []) if pattern.search(row.bet)]
        if not owners:
            owners = plain.get(row.phase, [])
        if len(owners) != 1:
            names = ", ".join(owner.ident for owner in owners) or "no item"
            raise StatusError(f"docs/hours.tsv: the row '{row.bet[:60]}' (phase {row.phase}) is claimed by {names}; "
                              "exactly one item's 'hours:' key must claim it")
        spent[owners[0].ident] += row.hours
    return spent


def load_entry() -> tuple[str, tuple[str, ...], tuple[str, ...]]:
    """Return the 'as of' stamp and the hand-written Now and Next lines of the entry file."""
    head, body = split_head(ENTRY)
    if "asof" not in head:
        raise StatusError("docs/status/README.md: head lacks 'asof'")
    _, sections = parse_sections(body)
    lists = []
    for section in ("Now", "Next"):
        lines = tuple(line[2:].strip() for line in sections.get(section, "").split("\n") if line.startswith("- "))
        if not lines:
            raise StatusError(f"docs/status/README.md: '## {section}' needs at least one '- ' line")
        lists.append(lines)
    return head["asof"], lists[0], lists[1]


def load_status() -> Status:
    """Read the status folders, the ledger and the entry file; fail on the first format error."""
    titles = load_titles()
    items = load_items(titles)
    rows = load_ledger()
    spent = claim_hours(items, rows)
    for item in items:
        spent[item.ident] += item.before  # hours the old page recorded before the ledger began
    asof, now, next_up = load_entry()
    calibrating = [item for item in items if item.calibrates]
    for item in calibrating:
        if item.price is None or item.price.unit != "plan":
            raise StatusError(f"{rel(item.path)}: a calibrating item needs a price in the plan unit")
    ratio = None
    recorded = sum(spent[item.ident] for item in calibrating)
    if recorded > 0:
        ratio = (recorded / sum(item.price.high for item in calibrating if item.price),
                 recorded / sum(item.price.low for item in calibrating if item.price))
    days = len({row.date for row in rows})
    pace = sum(row.hours for row in rows) / days if days else 0.0
    goals = {title.key: load_goals(title) for title in titles}
    return Status(asof, goals, now, next_up, titles, items, spent, ratio, pace, days)


# ----------------------------------------------------------------------------- numbers

def estimate(item: Item, status: Status) -> Estimate | None:
    """Return hours spent and left for one item, or None when what is left has no price.

    A phase's hours spent include its steps' hours, so its price is measured against all of them.
    """
    spent = hours_of(item, status)
    if item.state == DONE:
        return Estimate(spent, 0.0, 0.0, 0.0)
    if item.left is not None:
        return Estimate(spent, item.left.low, item.left.high, (item.left.low + item.left.high) / 2)
    if item.price is None:
        return None
    low, high = item.price.low, item.price.high
    if item.price.unit == "plan":
        if status.ratio is None:
            return None
        low, high = low * status.ratio[0], high * status.ratio[1]
    low, high = max(0.0, low - spent), max(0.0, high - spent)
    middle = (low + high) / 2
    if item.figure is not None and item.price.unit == "recorded":
        middle = min(high, max(low, item.figure - spent))
    return Estimate(spent, low, high, middle)


def phases_of(title: str, status: Status) -> list[Item]:
    """Return the title's phases that are not parked, in reading order."""
    return [item for item in status.items if item.title == title and item.kind == "phase" and item.state != PARKED]


def total(title: str, status: Status) -> tuple[Estimate, list[Item]]:
    """Return the estimate over a title's priced phases, and the phases left out as not priced."""
    parts, unpriced = [], []
    for item in phases_of(title, status):
        part = estimate(item, status)
        if part is None:
            unpriced.append(item)
        else:
            parts.append(part)
    summed = Estimate(sum(p.spent for p in parts), sum(p.low for p in parts),
                      sum(p.high for p in parts), sum(p.middle for p in parts))
    return summed, unpriced


def counted(title: str, status: Status) -> list[Item]:
    """Return the title's items the bar counts: phases and steps that are not parked (asks are not work)."""
    return [item for item in status.items if item.title == title and item.kind != "ask" and item.state != PARKED]


def has_prices(title: str, status: Status) -> bool:
    """Return True when some unfinished phase of the title carries a price (or a hand-set 'left')."""
    return any(item.state != DONE and (item.price is not None or item.left is not None)
               for item in phases_of(title, status))


def progress(items: list[Item]) -> tuple[int, int, int]:
    """Return (done, all, whole percent) over a list of counted items."""
    done = sum(1 for item in items if item.state == DONE)
    return done, len(items), (round(100 * done / len(items)) if items else 0)


def hours_of(item: Item, status: Status) -> float:
    """Return recorded hours of an item; a phase also counts the hours of its steps."""
    own = status.spent[item.ident]
    if item.kind != "phase":
        return own
    return own + sum(status.spent[step.ident] for step in status.items if step.parent == item.ident)


def hours_text(value: float) -> str:
    """Return hours for reading: whole numbers from 10 up, one decimal below."""
    if value >= 10:
        return str(round(value))
    return f"{value:.1f}".rstrip("0").rstrip(".")


def span(low: float, high: float, unit: str) -> str:
    """Return 'about LOW to HIGH unit' or 'about N unit' when both ends read the same."""
    first, second = hours_text(low), hours_text(high)
    return f"about {first} {unit}" if first == second else f"about {first} to {second} {unit}"


def days_text(part: Estimate, status: Status) -> str:
    """Return the calendar guess for what is left, at the recorded pace."""
    if status.pace <= 0:
        return "no pace recorded yet"
    low, high = max(1, round(part.low / status.pace)), max(1, round(part.high / status.pace))
    return span(low, high, "working days" if high != 1 else "working day")


# ----------------------------------------------------------------------------- the page

CSS = """
:root {
  --surface: #fbfbfc; --raised: #eef0f3; --hairline: #d9dce2; --ink: #22262d; --muted: #5a616b;
  --accent: #b23a48; --done: #2e7d4f; --progress: #2a6cb0; --guy: #c0691a; --warn: #866a1c; --idle: #858a93;
}
@media (prefers-color-scheme: dark) {
  :root:not([data-theme="light"]) {
    --surface: #14161a; --raised: #1d2026; --hairline: #2b2f37; --ink: #e9ebef; --muted: #a2a8b2;
    --accent: #f08a96; --done: #62c48f; --progress: #78b4ea; --guy: #f0a455; --warn: #dfb94c; --idle: #7b8089;
    color-scheme: dark;
  }
}
:root[data-theme="dark"] {
  --surface: #14161a; --raised: #1d2026; --hairline: #2b2f37; --ink: #e9ebef; --muted: #a2a8b2;
  --accent: #f08a96; --done: #62c48f; --progress: #78b4ea; --guy: #f0a455; --warn: #dfb94c; --idle: #7b8089;
  color-scheme: dark;
}
body { background: var(--surface); color: var(--ink); font: 16px/1.5 -apple-system, system-ui, "Segoe UI", sans-serif; }
.wrap { max-width: 42rem; margin: 0 auto; padding-block: 20px 48px;
  padding-left: max(16px, env(safe-area-inset-left, 0px)); padding-right: max(16px, env(safe-area-inset-right, 0px));
  display: flex; flex-direction: column; gap: 20px; }
h1, h2, h3, p, ul, ol { margin: 0; }
ul, ol { padding: 0; list-style: none; }
h1 { font-size: 1.5rem; line-height: 1.2; text-wrap: balance; }
h2 { font-size: .78rem; letter-spacing: .09em; text-transform: uppercase; color: var(--muted); font-weight: 650; }
.asof, .small { color: var(--muted); font-size: .85rem; }
.now { background: var(--raised); border-left: 4px solid var(--accent); border-radius: 10px; padding: 14px 16px;
  display: flex; flex-direction: column; gap: 8px; }
.now li + li { margin-top: 6px; }
.now .next { border-top: 1px solid var(--hairline); padding-top: 8px; }
.tag { font-size: .72rem; font-weight: 700; letter-spacing: .07em; text-transform: uppercase; color: var(--accent);
  margin-right: 6px; }
.tabs { display: grid; grid-template-columns: 1fr 1fr; gap: 6px; background: var(--raised); border-radius: 12px; padding: 4px; }
.tabs button { font: inherit; font-weight: 600; color: var(--muted); background: transparent; border: 0; border-radius: 9px;
  padding: 10px 8px; min-width: 0; cursor: pointer; }
.tabs button[aria-selected="true"] { background: var(--surface); color: var(--ink); box-shadow: 0 0 0 1px var(--hairline); }
.tabs button:focus-visible, summary:focus-visible { outline: 2px solid var(--progress); outline-offset: 2px; }
.panel { display: flex; flex-direction: column; gap: 22px; }
.panel > h3 { font-size: 1.2rem; }
.meter { display: flex; flex-direction: column; gap: 6px; }
.meter .top { display: flex; align-items: baseline; gap: 10px; flex-wrap: wrap; }
.meter .pct { font-size: 2rem; font-weight: 700; line-height: 1; font-variant-numeric: tabular-nums; }
.meter .label { font-weight: 600; min-width: 0; }
.rough { font-size: .72rem; font-weight: 700; letter-spacing: .06em; text-transform: uppercase; color: var(--warn);
  border: 1px solid var(--warn); border-radius: 999px; padding: 1px 8px; }
.track { height: 12px; background: var(--raised); border-radius: 999px; overflow: hidden; box-shadow: inset 0 0 0 1px var(--hairline); }
.fill { height: 100%; min-width: 6px; background: var(--progress); border-radius: 999px; }
.block { display: flex; flex-direction: column; gap: 8px; }
.road li { display: grid; grid-template-columns: 1.15rem minmax(0, 1fr) auto; gap: 10px; align-items: start;
  padding: 9px 0; border-bottom: 1px solid var(--hairline); }
.road li:last-child { border-bottom: 0; }
.dot { width: .95rem; height: .95rem; border-radius: 50%; margin-top: .3rem; box-sizing: border-box; border: 2px solid var(--idle); }
.done .dot { background: var(--done); border-color: var(--done); }
.doing .dot { border-color: var(--progress); background: radial-gradient(circle, var(--progress) 0 42%, transparent 46%); }
.next .dot { border-color: var(--progress); }
.hrs { color: var(--muted); font-size: .85em; white-space: nowrap; }
.goal { display: flex; flex-direction: column; gap: 6px; padding: 10px 0; border-bottom: 1px solid var(--hairline); }
.goal:last-child { border-bottom: 0; }
.goal h3 { font-size: 1rem; }
.guy .dot { background: var(--guy); border-color: var(--guy); }
.parked .dot { border-style: dashed; }
.word { font-size: .72rem; font-weight: 700; letter-spacing: .05em; text-transform: uppercase; color: var(--muted);
  white-space: nowrap; margin-top: .3rem; }
.done .word { color: var(--done); } .doing .word, .next .word { color: var(--progress); } .guy .word { color: var(--guy); }
.done .what { color: var(--muted); } .doing .what { font-weight: 650; }
.asks li { padding: 8px 0 8px 14px; border-left: 3px solid var(--guy); margin-bottom: 8px; }
details { border: 1px solid var(--hairline); border-radius: 10px; padding: 10px 14px; }
summary { cursor: pointer; font-weight: 600; }
details > div { display: flex; flex-direction: column; gap: 16px; margin-top: 12px; }
details h4 { margin: 0 0 4px; font-size: .9rem; }
.strip { display: grid; grid-template-columns: repeat(auto-fit, minmax(6.5rem, 1fr)); gap: 6px; }
.strip li { background: var(--raised); border-radius: 10px; padding: 8px 10px; display: flex; flex-direction: column; }
.strip .num { font-size: 1.25rem; font-weight: 700; font-variant-numeric: tabular-nums; line-height: 1.2; }
details.fold { padding: 0; }
details.fold > summary { display: grid; grid-template-columns: 1.15rem minmax(0, 1fr) auto; gap: 10px; align-items: start;
  padding: 10px 14px; list-style: none; font-weight: 400; }
details.fold > summary::-webkit-details-marker { display: none; }
details.fold > summary::after { content: "▸"; grid-column: 3; grid-row: 1; justify-self: end; display: none; }
details.fold > div { margin: 0; padding: 0 14px 12px 42px; gap: 8px; }
.fold .facts { display: block; color: var(--muted); font-size: .85em; font-variant-numeric: tabular-nums; }
.block > details.fold + details.fold { margin-top: -2px; }
.mono { font-family: ui-monospace, "SF Mono", Menlo, monospace; font-size: .85em; }
footer { color: var(--muted); font-size: .85rem; border-top: 1px solid var(--hairline); padding-top: 14px; }
"""

SCRIPT = """
(function () {
  var data = JSON.parse(document.getElementById('page-data').textContent);
  var key = 'pokedna-progress-tab';
  var pick = data.start;
  try { var saved = window.localStorage.getItem(key); if (data.tabs.indexOf(saved) !== -1) { pick = saved; } } catch (e) { /* storage blocked: keep the default */ }
  function show(name) {
    data.tabs.forEach(function (tab) {
      var on = tab === name;
      document.getElementById('panel-' + tab).hidden = !on;
      document.getElementById('tab-' + tab).setAttribute('aria-selected', on ? 'true' : 'false');
    });
  }
  data.tabs.forEach(function (tab) {
    document.getElementById('tab-' + tab).addEventListener('click', function () {
      show(tab);
      try { window.localStorage.setItem(key, tab); } catch (e) { /* storage blocked: nothing to remember */ }
    });
  });
  document.getElementById('tabs').hidden = data.tabs.length < 2;
  show(pick);
}());
"""


def esc(text: str) -> str:
    """Return text safe to put inside HTML."""
    return html.escape(text, quote=True)


def meter(label: str, percent: int, line: str, rough: bool) -> str:
    """Return one progress bar with its percentage and its caption."""
    badge = '<span class="rough">rough estimate</span>' if rough else ""
    return (f'<div class="meter"><div class="top"><span class="pct">{percent} %</span>'
            f'<span class="label">{esc(label)}</span>{badge}</div>'
            f'<div class="track" role="img" aria-label="{percent} percent"><div class="fill" style="width:{percent}%"></div></div>'
            f'<p class="small">{esc(line)}</p></div>')


def road(items: list[Item], status: Status) -> str:
    """Return the list of items, one plain line each, with a done / now / to do mark and the hours recorded."""
    words = {name: (word, css) for name, word, css in STATES}
    rows = []
    for item in items:
        if item.page == "-":
            continue
        word, css = words[item.state]
        label = hours_label(item, status)
        hours = f' <span class="hrs">{esc(label)}</span>' if label else ""
        rows.append(f'<li class="{css}"><span class="dot" aria-hidden="true"></span>'
                    f'<span class="what">{esc(item.page)}{hours}</span><span class="word">{esc(word)}</span></li>')
    return '<ol class="road">' + "".join(rows) + "</ol>"


def hours_label(item: Item, status: Status) -> str:
    """Return 'USED / LOW–HIGH h' for a priced item, 'USED h recorded' for an unpriced one with hours, else ''."""
    spent = hours_of(item, status)
    if item.price is not None:
        low, high = hours_text(item.price.low), hours_text(item.price.high)
        estimate_text = low if low == high else f"{low}–{high}"
        return f"{hours_text(spent)} / {estimate_text} h"
    return f"{hours_text(spent)} h recorded" if spent > 0 else ""


def phase_fold(phase: Item, status: Status) -> str:
    """Return one phase as a fold: its line, hours and step count on top; what it is and its steps inside.

    A phase being worked on starts open; every other phase starts closed.
    """
    word, css = {name: (word, css) for name, word, css in STATES}[phase.state]
    steps = [item for item in status.items if item.parent == phase.ident and item.state != PARKED]
    done, count, _ = progress(steps)
    facts = [hours_label(phase, status)] + ([f"{done} of {count} steps done"] if steps else [])
    facts_html = " · ".join(esc(fact) for fact in facts if fact)
    opened = " open" if phase.state == "1-in-progress" else ""
    inside = f'<p class="small">{esc(phase.sections.get("What it is", "").strip())}</p>'
    if steps:
        inside += road(steps, status)
    return (f'<details class="fold {css}"{opened}><summary><span class="dot" aria-hidden="true"></span>'
            f'<span class="what">{esc(phase.page)}<span class="facts">{facts_html}</span></span>'
            f'<span class="word">{esc(word)}</span></summary><div>{inside}</div></details>')


def counts_strip(title: Title, status: Status) -> str:
    """Return the strip of counts: items per state (phases and steps), asks waiting on Guy, hours used / estimate."""
    mine = [item for item in status.items if item.title == title.key and item.kind != "ask"]
    asks = sum(1 for item in status.items if item.title == title.key and item.kind == "ask" and item.state == WAITING)
    tiles = [(str(sum(1 for item in mine if item.state == name)), word) for name, word, _ in STATES]
    tiles.insert(3, (str(asks), "questions for you"))
    emulated = sum(1 for item in status.items if item.title == title.key and item.kind == "ask"
                   and item.state == DONE and item.proof == "emulator")
    if emulated:  # Guy 2026-12-01: show what the emulator proved apart from what waits on him
        tiles.insert(4, (str(emulated), "cart checks proven on emulator"))
    priced = [item for item in phases_of(title.key, status) if item.price is not None]
    if priced:
        used = sum(hours_of(item, status) for item in priced)
        low, high = sum(item.price.low for item in priced), sum(item.price.high for item in priced)
        tiles.append((f"{hours_text(used)} / {hours_text(low)}–{hours_text(high)}", "hours used / estimate"))
    cells = "".join(f'<li><span class="num">{esc(text)}</span><span class="small">{esc(word)}</span></li>'
                    for text, word in tiles)
    return f'<ul class="strip">{cells}</ul>'


def left_line(part: Estimate, status: Status) -> str:
    """Return 'about X to Y agent hours left; about N working days' for an estimate."""
    if part.high <= 0:
        return "Nothing priced is left."
    return f"{span(part.low, part.high, 'agent hours').capitalize()} left; {days_text(part, status)} at the current pace."


def meters(title: Title, status: Status) -> str:
    """Return the title's bars: the priced phase being built (only when one carries a price), then the whole title.

    The whole-title bar counts items done out of items not parked. A time-left line is added only when
    some unfinished phase carries a price; with no prices the page states recorded hours and nothing else.
    """
    out = []
    whole, _ = total(title.key, status)
    phases = phases_of(title.key, status)
    for item in [item for item in phases if item.state == "1-in-progress"]:
        part = estimate(item, status)
        if part is None:
            continue
        line = left_line(part, status)
        if item.price is not None and item.figure is not None:
            line += (f" Priced at {hours_text(item.price.low)} to {hours_text(item.price.high)} agent hours; the plan "
                     f"works with {hours_text(item.figure)}; {hours_text(part.spent)} spent so far.")
        if item.stopline is not None:
            line += f" At {hours_text(item.stopline)} hours the work stops and we re-plan."
        out.append(meter("The phase being built now", part.percent, line, rough=False))
    done, count, percent = progress(counted(title.key, status))
    line = f"{done} of {count} items done; {hours_text(sum(status.spent.values()))} agent hours recorded in all."
    if has_prices(title.key, status):
        line += " " + left_line(whole, status)
    scaled = any(item.price and item.price.unit == "plan" and item.state != DONE for item in phases)
    out.append(meter("Items done, of all not parked", percent, line, rough=scaled))
    return "".join(out)


def goals_block(title: Title, status: Status) -> str:
    """Return the Goals section: each goal with its name, its gate, items done out of items not parked, its items."""
    goals = status.goals.get(title.key, ())
    if not goals:
        return ""
    cards = []
    for goal in goals:
        mine = [item for item in counted(title.key, status) if item.target == goal.ident]
        done, count, _ = progress(mine)
        cards.append(f'<li class="goal"><h3>{esc(goal.name)}</h3><p class="small">Gate: {esc(goal.gate)}</p>'
                     f'<p class="small">{done} of {count} items done.</p>{road(mine, status) if mine else ""}</li>')
    return f'<div class="block"><h2>Goals</h2><ul>{"".join(cards)}</ul></div>'


ASKS_SHOWN = 40  # the page lists at most this many waiting asks in full; the rest are counted in an 'and N more' line


def asks_block(title: Title, status: Status) -> str:
    """Return the 'waiting on you' list: the first ASKS_SHOWN asks with a page line, 'and N more', and the private count."""
    asks = [item for item in status.items if item.title == title.key and item.kind == "ask" and item.state == WAITING]
    shown = [item for item in asks if item.page != "-"]
    hidden = len(asks) - len(shown)
    if not asks:
        return '<p class="small">Nothing waits on you here.</p>'
    rows = "".join(f"<li>{esc(item.page)}</li>" for item in shown[:ASKS_SHOWN])
    more = ""
    if len(shown) > ASKS_SHOWN:
        more += f'<p class="small">and {len(shown) - ASKS_SHOWN} more.</p>'
    if hidden:
        noun = "private decision runs on its default" if hidden == 1 else "private decisions run on their defaults"
        more += f'<p class="small">Plus {hidden} {noun} until you say otherwise.</p>'
    return f'<ul class="asks">{rows}</ul>{more}'


def counting_text(title: Title, status: Status) -> str:
    """Return the small paragraph that says how the numbers are counted."""
    text = (f"The bar counts items done out of all items not parked (phases and steps; asks are not counted). Hours are "
            f"recorded agent working hours read from the hours ledger: {hours_text(sum(status.spent.values()))} in all. "
            "The ledger misses most of the main loop's own time, so real hours run higher. A phase's hours include "
            "its steps. Hours from before the ledger began (the old page's figures) are added to the phases they "
            "belong to. 'Used / estimate' sets a phase's hours against its price, in agent hours.")
    if has_prices(title.key, status):
        text += (f" Some phases carry a price; for those the page also states hours left, and a day count that is a guess "
                 f"at about {hours_text(status.pace)} recorded hours per working day, from {status.days} "
                 + ("day" if status.days == 1 else "days") + " of records.")
    if status.ratio is not None:
        text += (" Prices in the plan's unit are scaled by what finished phases really cost "
                 f"({status.ratio[0]:.2f} to {status.ratio[1]:.2f} recorded hours per planned hour).")
    return text


def more_block(title: Title, status: Status) -> str:
    """Return the 'More' fold: what is parked and how the numbers are counted (steps sit in their phase's fold)."""
    parts = []
    parked = [item for item in status.items
              if item.title == title.key and item.kind == "phase" and item.state == PARKED and item.page != "-"]
    if parked:
        parts.append("<div><h4>Parked, not on the road now</h4>" + road(parked, status) + "</div>")
    parts.append(f'<div><h4>How the numbers are counted</h4><p class="small">{esc(counting_text(title, status))}</p></div>')
    return "<details><summary>More</summary><div>" + "".join(parts) + "</div></details>"


def panel(title: Title, status: Status) -> str:
    """Return one title's tab panel."""
    return (f'<section class="panel" id="panel-{title.key}" role="tabpanel" aria-labelledby="tab-{title.key}">'
            f"<h3>{esc(title.name)}</h3>{counts_strip(title, status)}{meters(title, status)}"
            f'{goals_block(title, status)}'
            f'<div class="block"><h2>The road</h2>{"".join(phase_fold(item, status) for item in phases_of(title.key, status) if item.page != "-")}</div>'
            f'<div class="block"><h2>Waiting on you</h2>{asks_block(title, status)}</div>'
            f"{more_block(title, status)}</section>")


def page_data(status: Status) -> str:
    """Return the JSON the tab script reads, safe inside a script element."""
    busy = [title.key for title in status.titles
            if any(item.state == "1-in-progress" for item in phases_of(title.key, status))]
    numbers = {}
    for title in status.titles:
        done, count, percent = progress(counted(title.key, status))
        numbers[title.key] = {"percent": percent, "done": done, "count": count,
                              "spent": round(sum(status.spent.values()), 2)}
        whole, _ = total(title.key, status)
        if has_prices(title.key, status):
            numbers[title.key].update(left_low=round(whole.low, 1), left_high=round(whole.high, 1))
    data = {"asof": status.asof, "tabs": [title.key for title in status.titles],
            "start": (busy or [status.titles[0].key])[0], "numbers": numbers}
    return json.dumps(data, sort_keys=True).replace("</", "<\\/")


def render_page(status: Status) -> str:
    """Return the whole page: one self-contained file with no doctype, html, head or body tag."""
    now = "".join(f"<li>{esc(line)}</li>" for line in status.now)
    nxt = "".join(f'<p class="next"><span class="tag">Next</span>{esc(line)}</p>' for line in status.next_up)
    tabs = "".join(f'<button type="button" role="tab" id="tab-{title.key}" aria-controls="panel-{title.key}" '
                   f'aria-selected="false">{esc(title.name)}</button>' for title in status.titles)
    panels = "".join(panel(title, status) for title in status.titles)
    return (
        "<title>PokeDNA progress</title>\n"
        '<meta name="claude:viewport-fit-sides" content="cover">\n'
        f"<style>{CSS}</style>\n"
        '<div class="wrap">\n'
        f'<header><h1>PokeDNA progress</h1><p class="asof">An on-cartridge Pokémon save viewer and editor for Gen 1-3, for GBA flashcarts. As of {esc(status.asof)}.</p></header>\n'
        f'<section class="now"><h2>Now</h2><ul>{now}</ul>{nxt}</section>\n'
        f'<div class="tabs" id="tabs" role="tablist" aria-label="Game" hidden>{tabs}</div>\n'
        f"{panels}\n"
        "<footer>Every number here is built from the status folders and the hours ledger by tools/mkprogress.py.</footer>\n"
        "</div>\n"
        f'<script type="application/json" id="page-data">{page_data(status)}</script>\n'
        f"<script>{SCRIPT}</script>\n")


def check_script() -> None:
    """Run 'node --check' on the page's inline script; fail when node is missing or the script is broken."""
    node = shutil.which("node")
    if node is None:
        raise StatusError("node is not on PATH: the page's script cannot be checked")
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "page.js"
        path.write_text(SCRIPT, encoding="utf-8")
        result = subprocess.run([node, "--check", str(path)], capture_output=True, text=True, check=False)
    if result.returncode != 0:
        raise StatusError("node --check failed on the page's script:\n" + result.stderr.strip())


# ----------------------------------------------------------------------------- the entry file

STEP_LINE = 118  # packed step lines stay inside the entry file's readable width


def packed_steps(folder: str, label: str, numbers: list[str]) -> list[str]:
    """Return the step files of one state folder as file-number lines, several per line, so a wide batch of steps
    costs the entry file a few lines instead of one each (its line budget is ENTRY_BUDGET)."""
    if not numbers:
        return []
    head = f"- {label} steps in `{folder}` (file numbers): "
    lines, line = [], head
    for number in numbers:
        if len(line) + len(number) + 2 > STEP_LINE and line != head:
            lines.append(line.rstrip())
            line = "  "
        line += number + ", "
    lines.append(line.rstrip(", "))
    return lines


def entry_lists(status: Status) -> str:
    """Return the generated part of docs/status/README.md: where each open item is, what waits on Guy."""
    lines = [GEN_BEGIN]
    for title in status.titles:
        mine = [item for item in status.items if item.title == title.key]
        lines.append(f"### {title.name} (`docs/status/{title.key}/`)")
        for state in ("1-in-progress", "2-next"):
            for item in mine:
                if item.state == state and item.kind == "phase":
                    lines.append(f"- {state[2:]}: `{rel(item.path)}`")
            steps = [item.path.stem.split("-", 1)[0] for item in mine if item.state == state and item.kind == "step"]
            lines.extend(packed_steps(f"docs/status/{title.key}/{state}/", state[2:], steps))
        waiting = [item for item in mine if item.state == WAITING]
        for item in waiting:
            if item.kind != "ask":
                lines.append(f"- waiting on Guy: `{rel(item.path)}`")
        blocking = [item for item in waiting if item.kind == "ask" and item.blocks != "-"]
        for item in blocking:
            lines.append(f"- Guy must answer (blocks {item.blocks}): `{rel(item.path)}`")
        counts = ", ".join(f"{sum(1 for item in mine if item.state == state)} in `{state}/`"
                           for state in (WAITING, "4-not-started", DONE, PARKED))
        emulated = sum(1 for item in mine if item.kind == "ask" and item.state == DONE and item.proof == "emulator")
        if emulated:
            counts += f" ({emulated} of the done are cart checks proven on emulator)"
        lines.append(f"- files: {counts}")
    lines.append(GEN_END)
    return "\n".join(lines)


def render_entry(status: Status) -> str:
    """Return docs/status/README.md with its generated part rewritten."""
    text = ENTRY.read_text(encoding="utf-8")
    if text.count(GEN_BEGIN) != 1 or text.count(GEN_END) != 1:
        raise StatusError("docs/status/README.md: needs exactly one generated:begin and one generated:end line")
    before, rest = text.split(GEN_BEGIN)
    _, after = rest.split(GEN_END)
    out = before + entry_lists(status) + after
    count = len(out.rstrip("\n").split("\n"))
    if count > ENTRY_BUDGET:
        raise StatusError(f"docs/status/README.md: {count} lines, the budget is {ENTRY_BUDGET}")
    return out


# ----------------------------------------------------------------------------- command line

def print_hours(status: Status) -> None:
    """Print recorded hours per item, per phase and per title; time left only where a price exists."""
    for title in status.titles:
        done, count, percent = progress(counted(title.key, status))
        whole, _ = total(title.key, status)
        priced = has_prices(title.key, status)
        left = f", left {whole.low:.1f} to {whole.high:.1f} h" if priced else ""
        print(f"{title.name}: {percent} % ({done} of {count} items done), recorded {sum(status.spent.values()):.2f} h{left}")
        for item in status.items:
            if item.title != title.key or item.kind == "ask":
                continue
            part = estimate(item, status) if item.price is not None or item.left is not None else None
            extra = "" if part is None or item.state == DONE else f"  left {part.low:.1f} to {part.high:.1f}"
            phase_total = f"  (with steps {hours_of(item, status):6.2f})" if item.kind == "phase" else ""
            indent = "  " if item.kind == "phase" else "    "
            print(f"{indent}{item.ident:12} {item.state:17} recorded {status.spent[item.ident]:6.2f}{phase_total}{extra}")
    if status.ratio is not None:
        print(f"plan unit to recorded hours: {status.ratio[0]:.3f} to {status.ratio[1]:.3f}")
    print(f"pace: {status.pace:.2f} recorded hours per day over {status.days} day(s)")


def main(argv: list[str]) -> int:
    """Build the page and the entry lists, or print the hours table."""
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--hours", action="store_true", help="print the hours table and write nothing")
    args = parser.parse_args(argv)
    try:
        status = load_status()
        if args.hours:
            print_hours(status)
            return 0
        check_script()
        entry, page = render_entry(status), render_page(status)
    except StatusError as error:
        print(f"mkprogress: {error}", file=sys.stderr)
        return 1
    ENTRY.write_text(entry, encoding="utf-8")
    PAGE.write_text(page, encoding="utf-8")
    print(f"mkprogress: wrote {rel(PAGE)} ({len(page.encode('utf-8'))} bytes) and the lists in {rel(ENTRY)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

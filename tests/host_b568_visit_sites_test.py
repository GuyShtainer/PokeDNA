#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B568 (Game Boy map screens): the visit cache's wiring, each pin with a mutant of the real source that must go RED.

The cache itself has its own host C test (tests/host_gbshape_join_test.c); this file pins what only the screens show.
Usage: host_b568_visit_sites_test.py [source_dir]."""
import re
import sys
from pathlib import Path

SRC = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "source"
PINS = []      # (name, predicate over the source texts)
MUTANTS = []   # (name, file, old, new, pin name it must turn red)


class Texts(dict):
    def __missing__(self, key):
        self[key] = (SRC / key).read_text()
        return self[key]


def body(text, name):
    """The definition of function `name` (column-0 signature to the closing column-0 brace)."""
    m = re.search(r"^[A-Za-z][^\n;=]*\b" + re.escape(name) + r"\([^;{]*\)[^;{\n]*\{.*?^}", text, re.S | re.M)
    return m.group(0) if m else ""


def strip_comments(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def order(t, *needles):
    at = 0
    for n in needles:
        at = t.find(n, at)
        if at < 0:
            return False
        at += len(n)
    return True


def pin(name):
    def add(fn):
        PINS.append((name, fn))
        return fn
    return add


def mutant(name, fname, old, new, red):
    MUTANTS.append((name, fname, old, new, red))


SCREENS = ("pdna_gbmap.c", "pdna_gbmap2.c", "pdna_gbregion.c")
SEL = "gbmap1_game_ask(s, true); memset(&vc, 0, sizeof vc); continue;"


@pin("SEL on Red's info page forgets the visit")
def _(T):
    return SEL in strip_comments(body(T["pdna_gbmap.c"], "pdna_gbmap_gen1"))


mutant("SEL keeps the places", "pdna_gbmap.c", "memset(&vc, 0, sizeof vc); continue;", "continue;",
       "SEL on Red's info page forgets the visit")


@pin("each screen starts its visit with an empty cache of its own")
def _(T):
    return all("Gbj%dVisit vc; memset(&vc, 0, sizeof vc);" % g in body(T[f], "pdna_gbmap_gen%d" % g)
               for g, f in ((1, "pdna_gbmap.c"), (2, "pdna_gbmap2.c"))) and \
        not any(re.search(r"^static[^\n(]*Gbj[12]Visit\b[^(\n]*;", T[f], re.M) for f in SCREENS)


mutant("a cache that outlives the visit", "pdna_gbmap2.c", "  Gbj2Visit vc; memset(&vc, 0, sizeof vc);",
       "  static Gbj2Visit vc;", "each screen starts its visit with an empty cache of its own")


@pin("no map screen scans for the places beside the cache")
def _(T):
    return not any(re.search(r"\b(rgm1_open|rgm1x_open|rgm2_open|rgm2_colour_open|rgt_open|gbj1_open|gbj2_open)\(",
                             strip_comments(T[f])) for f in SCREENS)


mutant("the colour scan is back", "pdna_gbmap2.c", "if (!st->colour.ok) return false;",
       "if (!st->colour.ok && !rgm2_colour_open(&st->colour, 0, 0, 0, 0, 0)) return false;",
       "no map screen scans for the places beside the cache")


@pin("a warp is built only from a ROM that passed the title check")
def _(T):
    one = strip_comments(body(T["pdna_gbmap.c"], "gbmap_xbuild"))
    two = strip_comments(body(T["pdna_gbmap2.c"], "gbmap2_xbuild"))
    return order(one, "gbmap_rom_open(", "if (cls == GB1RC_OK) {", "gbj1_visit_open(vc, rom.fused,", "gb1xwarp_build(") and \
        order(two, "if (gbmap2_rom_open(", "== GM2R_OK) {", "gbj2_visit_open(vc, rom.fused,", "gb2xwarp_build(")


mutant("Red warps from a refused ROM", "pdna_gbmap.c", "  if (cls == GB1RC_OK) {   /* RO and WRONG",
       "  {   /* RO and WRONG", "a warp is built only from a ROM that passed the title check")


def results(T):
    return {name: bool(fn(T)) for name, fn in PINS}


def main():
    T = Texts()
    base = results(T)
    fails = 0
    for name, ok in base.items():
        print(f"  {'ok  ' if ok else 'FAIL'} {name}")
        fails += 0 if ok else 1
    for name, fname, old, new, red in MUTANTS:
        if T[fname].count(old) < 1:
            print(f"  FAIL mutant '{name}': its anchor is gone from {fname}")
            fails += 1
            continue
        M = Texts(T)
        M[fname] = T[fname].replace(old, new, 1)
        got = results(M)[red]
        print(f"  {'FAIL SURVIVED' if got else 'ok   RED     '} mutant: {name}")
        fails += 1 if got else 0
    print(f"host_b568_visit_sites_test: {len(PINS)} pins, {len(MUTANTS)} mutants, {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

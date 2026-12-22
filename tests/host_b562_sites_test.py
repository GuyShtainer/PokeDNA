#!/usr/bin/env python3
"""B562 S3 (T7): source-order pins for the Game Boy legality screen.

  1. RO_LEGAL and both A_LEGAL paths call app_gb_legal_open() before the screen.
  2. cell_native() asks bc_is_native() before it asks about the Game Boy session.
  3. A Game Boy source never reaches pk_check_legality2 / rng_open in check_one().
  4. gb_native_take() reads nothing from the card.
  5. gb_copy_native_by_coord() still calls both halves of the split.
  7. The words match the screen: no R sentence without a box, an unread record says so, a glitch cell is swept.
  6. (S4) A Game Boy source takes the Game Boy pick list and checks, never the Gen-3 ones.

`--mutants` breaks each rule in a scratch copy of source/ and requires RED.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.environ.get("B562_SRC", os.path.join(ROOT, "source"))


def read(name):
    with open(os.path.join(SRC, name), encoding="utf-8", errors="replace") as f:
        text = f.read()
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def body(text, head):
    """The braces of the function or block that starts at the first match of `head` with a body."""
    for m in re.finditer(head, text):
        i = text.find("{", m.start())
        semi = text.find(";", m.start())
        if i < 0 or (0 <= semi < i):
            continue        # a prototype
        depth = 0
        for j in range(i, len(text)):
            depth += {"{": 1, "}": -1}.get(text[j], 0)
            if depth == 0:
                return text[i:j + 1]
    return ""


def before(text, a, b):
    return a in text and b in text and text.index(a) < text.index(b)


def check():
    fails = []
    main = read("pdna_main.c")
    leg = read("pdna_legality.c")
    g12 = read("pdna_gen12.c")

    # 1. load before show
    ro = main[main.find("case RO_LEGAL:"):]
    ro = ro[:ro.find("return false;", ro.find("else pdna_legality_show(m0);"))]
    for show in ("pdna_legality_show_cell(", "pdna_legality_show_box_n(", "pdna_legality_show(m0)"):
        if not before(ro, "app_gb_legal_open(rec);", show):
            fails.append("RO_LEGAL: app_gb_legal_open must come before " + show)
    a = main[main.find("case A_LEGAL:"):]
    a = a[:a.find("return false;", a.find("pdna_legality_show_box_n("))]
    if "pdna_legality_show_cell(&m0, rec)" not in a:
        fails.append("A_LEGAL: a native cell must go to pdna_legality_show_cell")
    if not before(a, "app_gb_legal_open(rec);", "pdna_legality_show_box_n("):
        fails.append("A_LEGAL: app_gb_legal_open must come before the box screen")

    # 2. the native test is first
    cn = body(leg, r"static int cell_native\(")
    if not before(cn, "bc_is_native(", "app_gb_session_gen("):
        fails.append("cell_native: bc_is_native must come before the session test")

    # 3. no Gen-3 check for a Game Boy source
    one = body(leg, r"static void check_one\(")
    g3 = body(one, r"if \(src == SRC_GEN3\)")
    rest = one.replace(g3, "", 1)
    if not g3 or "gb_legality_check(" not in rest:
        fails.append("check_one: the GEN3 / GB branches were not found")
    if "pk_check_legality2" in rest or "rng_open(" in rest:
        fails.append("check_one: a Game Boy branch reaches the Gen-3 check or the RNG search")
    if "SRC_GB_UNREADABLE) return SRC_GEN3" in cn or re.search(r"\?\s*SRC_GB\s*:\s*SRC_GEN3", cn):
        fails.append("cell_native: an unreadable Game Boy cell falls back to Gen 3")
    if cn.count("SRC_GB_UNREADABLE") != 2:
        fails.append("cell_native: both Game Boy sources must report unreadable as unreadable")
    if len(re.findall(r"pk_check_legality2\(", leg)) != 1:        # check_one's GEN3 branch only
        fails.append("pdna_legality.c: pk_check_legality2 has a new call site")

    # 4. take is memory only
    take = body(g12, r"static bool gb_native_take\(")
    if not take:
        fails.append("gb_native_take: not found")
    for call in ("gbs_load_list(", "gb_list_read(", "gbs_load(", "f_open(", "f_read(", "sf_read", "gb_has_sidecar("):
        if call in take:
            fails.append("gb_native_take: reads the card (" + call + ")")

    # 5. the carry still does both halves
    by = body(g12, r"static bool gb_copy_native_by_coord\(")
    if "gb_native_list(" not in by or "gb_native_take(" not in by:
        fails.append("gb_copy_native_by_coord: must call gb_native_list and gb_native_take")
    # 6. the pick list of a Game Boy cell
    pl = body(leg, r"static int pick_list\(")
    pc = body(leg, r"static bool pick_check\(")
    if "src == SRC_GEN3) return origin_pick_list(" not in pl or "src == SRC_GB ? origin_pick_list_gb(" not in pl:
        fails.append("pick_list: each source must use its own list")
    if "src == SRC_GB ? origin_pick_check_gb(" not in pc:
        fails.append("pick_check: a Game Boy source must use origin_pick_check_gb")
    if leg.count("origin_pick_list(") != 1 or leg.count("origin_pick_check(") != 1:
        fails.append("pick: a Gen-3 list or check is called outside pick_list / pick_check")
    # 7. words and coverage (as-built review)
    for h in ("help_screen(", "help_screen_gb("):
        if h + "has_box ? ncells : 0)" not in leg:
            fails.append(h + "): promises the R sweep on a screen without a box")
    if len(re.findall(r"help_run\((?:true|false), ncells > 0 \? sw : NULL\)", leg)) != 2 or "if (sw) y = help_para(" not in leg:
        fails.append("help_run: the sweep sentence must go away when there is no box")
    if "Some checks are missing" in body(leg, r"static void report_unreadable\("):
        fails.append("report_unreadable: says a check is missing, but the record could not be read")
    if "do not store where" in leg:
        fails.append("GB help: Crystal does store where a Pokemon was met")
    if "bool occupied = bc_is_native(cell) || src == SRC_GB;" not in body(leg, r"static int sweep_screen\("):
        fails.append("sweep_screen: a Game Boy cell that only its own list can show is skipped")
    if "cell_native(cell, pick, &e) == SRC_GB" not in leg:
        fails.append("sweep pick: a glitch cell must open its own report")
    return fails


def swap(text, old, new):
    assert old in text, "mutant anchor missing: " + old
    return text.replace(old, new, 1)


MUTANTS = [
    ("open-after-show", "pdna_main.c", lambda t: swap(
        swap(t, "case RO_LEGAL: { app_gb_legal_open(rec);", "case RO_LEGAL: {"),
        "else pdna_legality_show(m0);", "else pdna_legality_show(m0); app_gb_legal_open(rec);")),
    ("open-after-show-a", "pdna_main.c", lambda t: swap(
        swap(t, "{ app_gb_legal_open(rec);\n                          int cap", "{ int cap"),
        "slot, cap > 0 ? cap : G3_IN_BOX); }", "slot, cap > 0 ? cap : G3_IN_BOX); app_gb_legal_open(rec); }")),
    ("session-test-first", "pdna_legality.c", lambda t: swap(
        t, "if (!cell) return SRC_GEN3;",
        "if (!cell) return SRC_GEN3;\n  if (app_gb_session_gen() == 99) return SRC_GEN3;")),
    ("unreadable-to-gen3", "pdna_legality.c", lambda t: swap(
        t, "? SRC_GB : SRC_GB_UNREADABLE;", "? SRC_GB : SRC_GEN3;")),
    ("unreadable-checked-as-gen3", "pdna_legality.c", lambda t: swap(
        t, "report_unreadable(R);\n  }", "pk_check_legality2(m, R);\n  }")),
    ("gb-pick-as-gen3", "pdna_legality.c", lambda t: swap(
        t, "src == SRC_GB ? origin_pick_list_gb(e, R, out) : 0;", "origin_pick_list(m, R, out);")),
    ("help-promises-sweep", "pdna_legality.c", lambda t: swap(
        t, "help_screen_gb(has_box ? ncells : 0);", "help_screen_gb(ncells);")),
    ("unread-says-missing", "pdna_legality.c", lambda t: swap(
        t, "This Pokemon could not be read", "Some checks are missing in this build")),
    ("help-crystal", "pdna_legality.c", lambda t: swap(
        t, "Only Crystal saves store where", "Game Boy saves do not store where")),
    ("glitch-cell-skipped", "pdna_legality.c", lambda t: swap(
        t, "bool occupied = bc_is_native(cell) || src == SRC_GB;", "bool occupied = bc_is_native(cell);")),
    ("card-read-in-take", "pdna_gen12.c", lambda t: swap(
        t, "static bool gb_native_take(int box, int slot, GbEditMon* out) {",
        "static bool gb_native_take(int box, int slot, GbEditMon* out) {\n  (void)gbs_load_list(box);")),
]


def mutants():
    bad = 0
    with tempfile.TemporaryDirectory(dir=os.environ.get("TMPDIR")) as d:
        for name, fname, edit in MUTANTS:
            dst = os.path.join(d, name)
            os.makedirs(dst)
            for f in ("pdna_main.c", "pdna_legality.c", "pdna_gen12.c"):
                shutil.copy(os.path.join(ROOT, "source", f), dst)
            path = os.path.join(dst, fname)
            with open(path, encoding="utf-8", errors="surrogateescape") as fh:
                text = fh.read()
            with open(path, "w", encoding="utf-8", errors="surrogateescape") as fh:
                fh.write(edit(text))
            r = subprocess.run([sys.executable, os.path.abspath(__file__)],
                               env=dict(os.environ, B562_SRC=dst), capture_output=True, text=True)
            red = r.returncode != 0 and "FAIL" in r.stdout
            why = next((ln for ln in r.stdout.splitlines() if ln.startswith("FAIL")), "")
            print(f"  mutant {name} -> {'RED' if red else 'SURVIVED'}  {why}")
            bad += 0 if red else 1
    return bad


if __name__ == "__main__":
    found = check()
    for f in found:
        print("FAIL:", f)
    if "--mutants" in sys.argv:
        print("mutants:")
        if mutants():
            found.append("a mutant survived")
    print("host_b562_sites_test:", "ok" if not found else "FAILED")
    sys.exit(1 if found else 0)

#!/usr/bin/env python3
"""B562 item 5620: the rows of the read-only Pokemon menu, and the pins that keep a glitch cell occupied.

The rows are not read from the text: the row-building statements of app_mon_menu_readonly
(source/pdna_main.c) are compiled with stubs and run once per case. The rest (who calls the
menu, and the refused drop) is pinned in the source. `--mutants` breaks each rule in a scratch
copy and requires RED.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.environ.get("B562G_SRC", os.path.join(ROOT, "source"))

STUB = r"""
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "pdna_layout.h"
typedef void (*Fn)(void);
static const char* why_none(uint8_t* r) { (void)r; return 0; }
static bool yes(uint8_t* r) { (void)r; return true; }
typedef struct { Fn view, edit, item, move, paste, create, dup, daycare, export_one, release;
                 const char* (*lift_why)(uint8_t*); bool (*editable)(uint8_t*); } Ops;
static void f(void) {}
/* a writable Game Boy source offering every hook */
static Ops g_ops = { f, f, f, f, f, f, f, f, f, f, why_none, yes };
static Ops* g_src_ops = &g_ops;
static const char* (*g_src_why)(uint8_t*) = 0;
static struct { bool occupied, from_gb; } g_clip = { true, false };
static bool bc_is_native(const uint8_t* r) { (void)r; return false; }
static bool g3orig_row(const uint8_t* r, bool n) { (void)r; (void)n; return false; }
static bool app_can_edit(void) { return true; }
@ENUM@
static int rows(RoMode mode, const char** out) {
  uint8_t recbuf[80] = {0}; uint8_t* rec = recbuf;
#define return return 0 &&
@BODY@
#undef return
  for (int i = 0; i < n; i++) out[i] = lab[i];
  (void)locked; (void)move_why; (void)ro_native; (void)act;
  return n;
}
int main(void) {
  static const struct { const char* name; RoMode m; } c[] = {
    { "glitch", RO_M_GLITCH }, { "look", RO_M_LOOK }, { "empty", RO_M_EMPTY }, { "mon", RO_M_MON } };
  for (int i = 0; i < 4; i++) {
    const char* lab[32]; int n = rows(c[i].m, lab);
    printf("%s:", c[i].name);
    for (int k = 0; k < n; k++) printf("%s%s", k ? "|" : "", lab[k]);
    printf("\n");
  }
  return 0;
}
"""

WANT = {
    "glitch": "LEGALITY|CANCEL",
    "look": "VIEW|LEGALITY|CANCEL",
    "empty": "CREATE|PASTE HERE|CANCEL",
    "mon": "VIEW / EDIT|ITEM|LEGALITY|MOVE TO BOX|COPY|DUPLICATE|TO DAY-CARE|EXPORT .pk|RELEASE|CANCEL",
}


def read(name):
    with open(os.path.join(SRC, name), encoding="utf-8", errors="replace") as f:
        text = f.read()
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def body(text, head):
    m = re.search(head + r"[^;{]*\{", text)
    if not m:
        return ""
    depth = 0
    for j in range(m.end() - 1, len(text)):
        depth += {"{": 1, "}": -1}.get(text[j], 0)
        if depth == 0:
            return text[m.start():j + 1]
    return ""


def run_rows(main_c):
    enum = re.search(r"typedef enum \{ RO_M_MON[^}]*\} RoMode;", main_c)
    fn = body(main_c, r"static bool app_mon_menu_readonly\(")
    start = fn.find("const bool empty = mode == RO_M_EMPTY;")
    end = fn.find("act[n++] = RO_CANCEL;")
    if not enum or start < 0 or end < 0:
        return None, "the row-building block of app_mon_menu_readonly was not found"
    frag = fn[start:end + len("act[n++] = RO_CANCEL;")]
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "rows.c")
        with open(c, "w") as f:
            f.write(STUB.replace("@ENUM@", enum.group(0)).replace("@BODY@", frag))
        exe = os.path.join(d, "rows")
        r = subprocess.run(["cc", "-std=c11", "-I", os.path.join(ROOT, "source"), c, "-o", exe],
                           capture_output=True, text=True)
        if r.returncode:
            return None, "rows.c does not compile: " + r.stderr[:600]
        out = subprocess.run([exe], capture_output=True, text=True).stdout
    return dict(ln.split(":", 1) for ln in out.splitlines()), ""


def check():
    fails = []
    main = read("pdna_main.c")
    box = read("pdna_box.c")

    got, err = run_rows(main)
    if got is None:
        return [err]
    for k, v in WANT.items():
        if got.get(k) != v:
            fails.append(f"rows for the {k} cell are {got.get(k)!r}, want {v!r}")

    mm = body(main, r"\nbool app_mon_menu\(uint8_t\* rec")
    g = mm.find("pdna_gen12_cell_glitch(rec)")
    gblock = mm[g:mm.find("return false;", g)] if g >= 0 else ""
    if "RO_M_GLITCH" not in gblock or g > mm.find("if (prot)"):
        fails.append("app_mon_menu does not give a glitch cell its own menu before anything else")
    ro = mm[mm.find("if (!app_can_edit()) {"):mm.find("if (g_src_ro) {")]
    look = re.search(r"if \(!occupied\) return false;\s*g_ro_leg_block = is_party \? 0 : block;[^{}]*"
                     r"app_mon_menu_readonly\(rec, is_party, &m0, RO_M_LOOK\);\s*g_ro_leg_block = 0;\s*return false;", ro)
    if not look or re.search(r"g_src_ops->view\(rec\)|pdna_inspect\(rec, is_party, false, d, 0, &card\); \}\s*return false;\s*\}\s*$", ro):
        fails.append("the read-only branch: an occupied cell takes RO_M_LOOK with the context set and cleared, an empty one nothing")
    rl = main[main.find("case RO_LEGAL:"):main.find("case RO_G3ORIG:")]
    if "if (!cap && g_ro_leg_block && mode == RO_M_LOOK && !g_src_ops) cap = G3_IN_BOX;" not in rl:
        fails.append("RO_LEGAL: a read-only cart's Gen-3 box does not sweep its 30 cells")

    if not re.search(r"BOXF_BAD \| BOXF_DMG \| BOXF_GLITCH\)\) != 0", body(box, r"static bool box_cell_protected\(")):
        fails.append("a glitch cell is not a protected cell")
    ref = body(box, r"static bool [^\n]*\bbox_refuse_protected\(")
    if not re.search(r"pdna_gen12_cell_glitch", ref) or "PDNA_GB_GLITCH_DROP_L1" not in ref:
        fails.append("box_refuse_protected does not refuse a glitch cell")
    dh = body(box, r"static [^\n]*\bdrop_held\(")
    a, b = dh.find("box_refuse_protected("), dh.find("xfer->")
    if a < 0 or (0 <= b < a):
        fails.append("drop_held does not ask box_refuse_protected before its write arms")
    return fails


def swap(t, a, b):
    assert t.count(a) == 1, (a, t.count(a))
    return t.replace(a, b)


MUTANTS = [
    ("create-on-glitch", "pdna_main.c", lambda t: swap(
        t, "    lab[n] = PDNA_LBL_LEGALITY; act[n++] = RO_LEGAL;\n  } else if (ro_native) {",
        "    lab[n] = PDNA_LBL_LEGALITY; act[n++] = RO_LEGAL;\n"
        "    if (mode == RO_M_GLITCH) { lab[n] = PDNA_LBL_CREATE; act[n++] = RO_CREATE; }\n  } else if (ro_native) {")),
    ("move-on-read-only", "pdna_main.c", lambda t: swap(
        t, "    lab[n] = PDNA_LBL_LEGALITY; act[n++] = RO_LEGAL;\n  } else if (ro_native) {",
        "    lab[n] = PDNA_LBL_LEGALITY; act[n++] = RO_LEGAL;\n"
        "    if (mode == RO_M_LOOK) { lab[n] = PDNA_LBL_MOVE_TO_BOX; act[n++] = RO_MOVE; }\n  } else if (ro_native) {")),
    ("no-drop-refusal", "pdna_box.c", lambda t: swap(
        t, "const bool glitch = pdna_gen12_cell_glitch(recs + (uint32_t)cur * 80);", "const bool glitch = false;")),
    ("drop-held-unasked", "pdna_box.c", lambda t: re.sub(
        r"(\ndrop_held\(|\bdrop_held\([^;{]*\{)(.*?)box_refuse_protected\(", r"\1\2refuse_nothing(", t, count=1, flags=re.S)),
    ("glitch-not-protected", "pdna_box.c", lambda t: swap(
        t, "(BOXF_BAD | BOXF_DMG | BOXF_GLITCH)) != 0; }", "(BOXF_BAD | BOXF_DMG)) != 0; }")),
    ("no-glitch-menu", "pdna_main.c", lambda t: swap(
        t, "if (!is_party && pdna_gen12_cell_glitch(rec)) {", "if (0) {")),
    ("read-only-back-to-view", "pdna_main.c", lambda t: swap(
        t, "(void)app_mon_menu_readonly(rec, is_party, &m0, RO_M_LOOK);", "g_src_ops->view(rec);")),
    ("back-to-bare-inspect", "pdna_main.c", lambda t: swap(
        t, "(void)app_mon_menu_readonly(rec, is_party, &m0, RO_M_LOOK);",
        "if (g_src_ops && g_src_ops->view) (void)app_mon_menu_readonly(rec, is_party, &m0, RO_M_LOOK);\n"
        "    else { uint8_t d[100]; int card = 0; pdna_inspect(rec, is_party, false, d, 0, &card); }")),
    ("context-not-cleared", "pdna_main.c", lambda t: swap(
        t, "RO_M_LOOK);\n    g_ro_leg_block = 0;", "RO_M_LOOK);")),
    ("no-gen3-sweep", "pdna_main.c", lambda t: swap(
        t, "cap = G3_IN_BOX;   /* B563", "cap = 0;   /* B563")),
]


def mutants():
    bad = 0
    for name, fname, edit in MUTANTS:
        with tempfile.TemporaryDirectory() as d:
            for f in ("pdna_main.c", "pdna_box.c"):
                shutil.copy(os.path.join(ROOT, "source", f), d)
            path = os.path.join(d, fname)
            with open(path, encoding="utf-8", errors="surrogateescape") as fh:
                text = fh.read()
            with open(path, "w", encoding="utf-8", errors="surrogateescape") as fh:
                fh.write(edit(text))
            r = subprocess.run([sys.executable, os.path.abspath(__file__)],
                               env=dict(os.environ, B562G_SRC=d), capture_output=True, text=True)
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
            print("FAIL: a mutant survived")
    print("host_b562g_menu_test:", "ok" if not found else "FAILED")
    sys.exit(1 if found else 0)

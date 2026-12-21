#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B513-R sites pin: the Gen-2 fruit-tree wording.  The ARM-side lists need tonc, so these are source-text pins:

  * pdna_gbmaplist.c: k_gml_ops ends with gml_row_tree; gml_row_tree is true only for a GIFT-class row whose key field is
    GBF_FRUIT_TREES_G2 (gbml2_key_field, no name matching);
  * pdna_maplist.c: ml_switch asks row_tree only for ML_SW_GIFT_DAILY and passes it to dlg_text; dlg_text's tree branch follows `done`
    and the person branch (DAILY_3 / DAILY_3M, host_b509l3 pin) is still there; pnl_detail passes the same test to mlf_detail;
  * ml_panelfmt.c: mlf_detail's tree branch is inside the GIFT_DAILY case and follows `done`.
Usage: host_b513r_sites_test.py [source-dir]   |   --mutants  (each mutant is applied to a scratch copy of the REAL source and must go RED)."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SRCDIR = Path(ARGS[0]) if ARGS else ROOT / "source"
FILES = ("pdna_gbmaplist.c", "pdna_maplist.c", "ml_panelfmt.c")
T = {f: (SRCDIR / f).read_text() for f in FILES}
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(0), flags=re.S) if m else ""


gml, ml, pf = T["pdna_gbmaplist.c"], T["pdna_maplist.c"], T["ml_panelfmt.c"]
rt, sw, dt, pd, md = body("gml_row_tree", gml), body("ml_switch", ml), body("dlg_text_ex", ml), body("pnl_detail", ml), body("mlf_detail", pf)
check(all((rt, sw, dt, pd, md)), "gml_row_tree, ml_switch, dlg_text_ex, pnl_detail, mlf_detail found")
m = re.search(r"k_gml_ops = \{([^}]*)\}", gml)
check(bool(m) and re.sub(r"\s+", " ", m.group(1)).strip().endswith("gml_count_kind, gml_row_tree"), "k_gml_ops ends with gml_row_tree")
check("gbml2_key_field(r->flag) == GBF_FRUIT_TREES_G2" in rt and "ML_ROW_CLASS(r) == ML_C_GIFT &&" in rt and "strcmp" not in rt,
      "gml_row_tree: GIFT class and the fruit key field, no name matching")
check("c->ln" in rt, "gml_row_tree bounds k against c->ln")
check(re.search(r"const bool tree = kind == ML_SW_GIFT_DAILY && ops->row_tree && ops->row_tree\(ctx, list, k\);", sw) is not None
      and "ml_row_done(ops, ctx, list, k), tree, peek)" in sw and "dlg_text_ex(&d, kind, shared," in sw, "ml_switch asks row_tree only for GIFT_DAILY and passes it on")
check("dlg_text(&d, kind, 0, false)" in sw, "the explain call stays the 4-argument person text (host_b509l3 pin)")
check(re.search(r"if \(tree\) \{.*?PDNA_ML_DLG_TREE_T.*?done \? PDNA_ML_DLG_TREE_3 : PDNA_ML_DLG_TREE_3M", dt, re.S) is not None,
      "dlg_text: the tree branch follows done (TREE_3 when picked, TREE_3M when ready)")
check("done ? PDNA_ML_DLG_DAILY_3 : PDNA_ML_DLG_DAILY_3M" in dt and "PDNA_ML_DLG_DAILY_T" in dt, "dlg_text: the person branch is unchanged (host_b509l3 pin)")
check("sk == ML_SW_GIFT_DAILY && m->ops->row_tree && m->ops->row_tree(m->ctx, m->list, k)" in pd, "pnl_detail passes the GIFT_DAILY-only tree test to mlf_detail")
check(re.search(r"case ML_SW_GIFT_DAILY: if \(tree\) \{.*?done \? PDNA_A2_D_PICKED_TODAY : PDNA_A2_D_HAS_FRUIT.*?done \? PDNA_A2_A_REGROW : PDNA_A2_A_MARK_PICKED",
                md, re.S) is not None, "mlf_detail: the tree branch sits in the GIFT_DAILY case and follows done")

if "--mutants" not in sys.argv:
    print("host_b513r_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
    sys.exit(1 if fails else 0)

MUTANTS = {
    "a-tree-branch-ignores-done": ("pdna_maplist.c", [("done ? PDNA_ML_DLG_TREE_3 : PDNA_ML_DLG_TREE_3M", "PDNA_ML_DLG_TREE_3")]),
    "b-row-tree-any-gift-row": ("pdna_gbmaplist.c", [(" && gbml2_key_field(r->flag) == GBF_FRUIT_TREES_G2;", ";")]),
    "c-switch-skips-daily-check": ("pdna_maplist.c", [("const bool tree = kind == ML_SW_GIFT_DAILY && ops->row_tree", "const bool tree = ops->row_tree")]),
    "d-detail-ignores-tree": ("pdna_maplist.c", [("sk == ML_SW_GIFT_DAILY && m->ops->row_tree && m->ops->row_tree(m->ctx, m->list, k)", "false")]),
    "e-panelfmt-tree-ignores-done": ("ml_panelfmt.c", [("done ? PDNA_A2_D_PICKED_TODAY : PDNA_A2_D_HAS_FRUIT", "PDNA_A2_D_HAS_FRUIT")]),
    "f-ops-table-drops-row-tree": ("pdna_gbmaplist.c", [("gml_count_kind, gml_row_tree }", "gml_count_kind }")]),
}
print("mutants:")
(ROOT / "tmp").mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
    for name, (f, reps) in MUTANTS.items():
        txt = T[f]
        bad = [o for o, _ in reps if txt.count(o) != 1]
        if bad:
            check(False, f"mutant {name}: target text occurs {[txt.count(o) for o, _ in reps]} times")
            continue
        for o, n in reps:
            txt = txt.replace(o, n)
        d = Path(td) / name
        d.mkdir()
        for g in FILES:
            (d / g).write_text(txt if g == f else T[g])
        rc = subprocess.run([sys.executable, str(Path(__file__)), str(d)], capture_output=True, text=True).returncode
        check(rc == 1, f"mutant {name} -> RED (pins rc={rc})")
print("host_b513r_sites_test: " + ("all checks passed" if not fails else f"{fails} FAILED"))
sys.exit(1 if fails else 0)

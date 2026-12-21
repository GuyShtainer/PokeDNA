#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B514-G2 sites pin: the Gen-1 panel's gift rows (pdna_gbmaplist1.c needs tonc, so the host C tests cannot reach it).

  * g1l_sw_kind sends a GIFT-class row to gbml1_row_kind before the ml_sw_kind fallback;
  * g1l_flip's order: can_edit, FIXED, g1l_known, the gift re-check (gbml1_row_kind >= ML_SW_EXPLAIN_FROM refuses), the region probe,
    the first gbfl_set_in (the gift is re-walked at the flip, never trusted from the dialog).
Usage: host_b514g_sites_test.py [pdna_gbmaplist1.c] [--mutants]  (--mutants: each must go RED on a scratch copy)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
P1 = Path(ARGS[0]) if ARGS else ROOT / "source" / "pdna_gbmaplist1.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(0), flags=re.S) if m else ""


RECHECK = "if (ML_ROW_CLASS(r) == ML_C_GIFT && gbml1_row_kind(c->g, c->x, &c->L, r) >= ML_SW_EXPLAIN_FROM) return false;"
t1 = P1.read_text()
fl, sk = body("g1l_flip", t1), body("g1l_sw_kind", t1)
check(bool(fl) and bool(sk), "g1l_flip and g1l_sw_kind found")
pos = [fl.find(x) for x in ("c->can_edit", "ML_C_FIXED", "g1l_known(c, r)", RECHECK, "g1l_region_ok(c, fs)", "gbfl_set_in(")]
check(all(p >= 0 for p in pos) and pos == sorted(pos) and len(set(pos)) == 6,
      "g1l_flip order: can_edit, FIXED, g1l_known, the gift re-check, the region probe, the first gbfl_set_in")
g, m = sk.find("ML_ROW_CLASS(r) == ML_C_GIFT) return gbml1_row_kind(c->g, c->x, &c->L, r);"), sk.find("ml_sw_kind(")
check(0 <= g < m, "g1l_sw_kind: a GIFT row goes to gbml1_row_kind before the ml_sw_kind fallback")
MUTANTS = {
    "recheck-dropped": (RECHECK, "/* dropped */"),
    "recheck-after-set": (RECHECK + "   /* B514-G2: the gift is re-checked here, not trusted from the dialog */\n", ""),
    "recheck-after-region-probe": ("  " + RECHECK + "   /* B514-G2: the gift is re-checked here, not trusted from the dialog */\n", ""),
    "sw-kind-gift-dropped": ("if (ML_ROW_CLASS(r) == ML_C_GIFT) return gbml1_row_kind(c->g, c->x, &c->L, r);", "/* dropped */"),
}
if "--mutants" in sys.argv:
    print("mutants:")
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (old, new) in MUTANTS.items():
            if name == "recheck-after-set":   # move the re-check line after the first gbfl_set_in statement block
                mt = t1.replace("  " + RECHECK + "   /* B514-G2: the gift is re-checked here, not trusted from the dialog */\n", "", 1)
                mt = mt.replace("  c->flipped = true;\n", "  " + RECHECK + "\n  c->flipped = true;\n", 1)
            elif name == "recheck-after-region-probe":
                mt = t1.replace("  " + RECHECK + "   /* B514-G2: the gift is re-checked here, not trusted from the dialog */\n", "", 1)
                mt = mt.replace("  if (!c->warned) {", "  " + RECHECK + "\n  if (!c->warned) {", 1)
            else:
                if t1.count(old) != 1:
                    check(False, f"mutant {name}: the target text occurs {t1.count(old)} times"); continue
                mt = t1.replace(old, new, 1)
            f = Path(td) / (name + ".c"); f.write_text(mt)
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(f)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")
print(f"host_b514g_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
sys.exit(1 if fails else 0)

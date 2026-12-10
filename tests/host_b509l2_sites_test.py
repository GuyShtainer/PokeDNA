#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B509-L2 sites pin: the Game Boy map lists' ARM-side ops (they need tonc, so the host C tests cannot reach them).

  * gml_flip / g1l_flip: the read-only gate (can_edit) is the FIRST statement, before any key is read or written (M8); a FIXED row is
    refused before any gbml2_key_set / gbfl_set_in (B2: never flag 0xFFFF on Gen 2, never flag 0 / a toggle on Gen 1);
  * gml_flip reads and writes through the region-aware key helpers (gbml2_key_get / gbml2_key_set), never gbfl_get/gbfl_set on the
    raw event index (B1: a daily key >= 2048 must reach the daily region);
  * M5 readers: gml_rowflag answers false for a FIXED row and otherwise reads gbml2_key_get; g1l_rowflag answers false for region
    UNKNOWN (fs > HIDDEN_COIN) and otherwise reads gbfl_get_in;
  * export: the panel exports over gbml2_mask_export (GBML2_KEYS), not a loop bounded by GBML2_FLAGS.
  * B509-F1: gml_flip's order is can_edit, FIXED, gbml2_key_editable, the gift re-check (gbml2_row_kind), then the first gbml2_key_set.
Usage: host_b509l2_sites_test.py [pdna_gbmaplist.c [pdna_gbmaplist1.c]] [--mutants]  (paths for the mutant runs; --mutants runs every mutant
on a scratch copy and each must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
PL = Path(ARGS[0]) if len(ARGS) > 0 else ROOT / "source" / "pdna_gbmaplist.c"
P1 = Path(ARGS[1]) if len(ARGS) > 1 else ROOT / "source" / "pdna_gbmaplist1.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", m.group(0), flags=re.S) if m else ""


def stmts(b):
    return [s.strip() for s in b.split("\n") if s.strip()]


tl, t1 = PL.read_text(), P1.read_text()
gf, g1f = body("gml_flip", tl), body("g1l_flip", t1)
check(bool(gf) and bool(g1f), "both flips found")
for nm, b, setter in (("gml_flip", gf, "gbml2_key_set"), ("g1l_flip", g1f, "gbfl_set_in")):
    s = stmts(b)
    first = next((x for x in s[2:] if x), "")
    check(first.startswith("if (!c->can_edit) return false;"), f"{nm}: can_edit is the first statement (read-only session cannot flip)")
    ce, fx, st = b.find("c->can_edit"), b.find("ML_C_FIXED"), b.find(setter)
    check(0 <= ce < fx < st, f"{nm}: can_edit, then the FIXED refusal, then the first {setter}")
    if nm == "gml_flip":
        ke, gr = b.find("gbml2_key_editable(c->game, r->flag)"), b.find("gbml2_row_kind(c->g, &c->L, r) >= ML_SW_EXPLAIN_FROM")
        check(0 <= fx < ke < gr < st, "gml_flip: FIXED, key_editable, the gift re-check, then the first gbml2_key_set (F8)")
        check(re.search(r"if \(!gbml2_key_editable\(c->game, r->flag\)\) return false;", b) is not None, "gml_flip: an uneditable key returns false")
        check(re.search(r"ML_ROW_CLASS\(r\) == ML_C_GIFT && gbml2_row_kind\(c->g, &c->L, r\) >= ML_SW_EXPLAIN_FROM\) return false;", b) is not None,
              "gml_flip: a gift whose row kind is explain-only returns false")
    check(re.search(r"ML_ROW_CLASS\(r\) == ML_C_FIXED\)\s*return false;", b) is not None, f"{nm}: a FIXED row returns false")
check("gbml2_key_get(c->s, c->game, r->flag)" in gf and "gbml2_key_set(c->s, c->game, r->flag, !was)" in gf,
      "gml_flip reads and writes through the region-aware key helpers")
check(not re.search(r"\bgbfl_(get|set)\(", gf), "gml_flip never touches the raw event index (gbfl_get/gbfl_set)")
rf = body("gml_rowflag", tl)
check(re.search(r"ML_ROW_CLASS\(r\) == ML_C_FIXED\)\s*return false;", rf) is not None and "gbml2_key_get(c->s, c->game, r->flag)" in rf,
      "M5 gml_rowflag: FIXED reads never set, every other row reads its own key's region")
r1 = body("g1l_rowflag", t1)
check("fs > GBML1_FS_HIDDEN_COIN) return false;" in r1 and "gbfl_get_in(c->s, G1L_RAM_GAME, k_fs_field[fs], r->flag)" in r1,
      "M5 g1l_rowflag: region UNKNOWN (a FIXED row) reads false; a located flag reads its own region")
check("gbml2_mask_export(c.L.mask, flags, cap)" in tl and not re.search(r"for\s*\([^)]*GBML2_FLAGS", body("gb2p_export_or_any", tl) or tl),
      "the export goes through gbml2_mask_export (over GBML2_KEYS, daily keys included)")
MUTANTS = {
    "flip-can-edit-dropped": ("g", "if (!c->can_edit) return false;", "/* dropped */"),
    "flip-fixed-dropped": ("g", "if (ML_ROW_CLASS(r) == ML_C_FIXED) return false;          /* B2:", "/* B2:"),
    "flip-key-editable-dropped": ("g", "if (!gbml2_key_editable(c->game, r->flag)) return false;", "/* dropped */"),
    "flip-gift-recheck-dropped": ("g", "if (ML_ROW_CLASS(r) == ML_C_GIFT && gbml2_row_kind(c->g, &c->L, r) >= ML_SW_EXPLAIN_FROM) return false;", "/* dropped */"),
    "flip-gift-recheck-after-set": ("g", "  if (ML_ROW_CLASS(r) == ML_C_GIFT && gbml2_row_kind(c->g, &c->L, r) >= ML_SW_EXPLAIN_FROM) return false;   /* L5: the gift is re-checked here, not trusted from the dialog */\n", ""),
    "g1-can-edit-dropped": ("1", "if (!c->can_edit) return false;", "/* dropped */"),
    "key-helper-bypassed": ("g", "gbml2_key_set(c->s, c->game, r->flag, !was) != GBS_OK", "gbfl_set(c->s, c->game, r->flag, !was) != GBS_OK"),
}
if "--mutants" in sys.argv:
    print("mutants:")
    with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
        for name, (which, old, new) in MUTANTS.items():
            src = tl if which == "g" else t1
            if src.count(old) != 1:
                check(False, f"mutant {name}: the target text occurs {src.count(old)} times")
                continue
            a, b2 = Path(td) / (name + "_a.c"), Path(td) / (name + "_b.c")
            a.write_text(src.replace(old, new) if which == "g" else tl)
            b2.write_text(src.replace(old, new) if which == "1" else t1)
            rc = subprocess.run([sys.executable, str(Path(__file__)), str(a), str(b2)], capture_output=True, text=True).returncode
            check(rc == 1, f"mutant {name} -> RED (rc={rc})")
print(f"host_b509l2_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
sys.exit(1 if fails else 0)

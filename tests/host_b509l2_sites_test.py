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
Usage: host_b509l2_sites_test.py [pdna_gbmaplist.c [pdna_gbmaplist1.c]]  (paths for the mutant runs)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PL = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "source" / "pdna_gbmaplist.c"
P1 = Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / "source" / "pdna_gbmaplist1.c"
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
print(f"host_b509l2_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
sys.exit(1 if fails else 0)

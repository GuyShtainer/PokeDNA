#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B512 sites pin (the Mirage day finder; they need tonc, so the host C tests cannot reach them).

L3a (this block):
  * pdna_mirage: the R key is in the wait_keys mask (whole token, not KEY_RIGHT) and `if (k & KEY_R)` comes BEFORE
    `if (!n) continue;` and BEFORE the app_can_edit gate (D13: an empty party or a read-only cart can still search);
  * pdna_mirfind: noinline; app_box_swap_acquire then ONE release, app_box_swap_canary_ok() before the release, no
    `return` between the acquire and the release (the NULL-acquire return is before it);
  * no siprintf inside the read walkers (mf_see / mf_walk_*), no scan_dir / browse_pick* / sort_entries in pdna_mirfind*.c;
  * the Bank dirty guard: mf_collect reads pdna_bank_has_dirty() before it walks the Bank; pdna_bank_has_dirty returns g_dirty;
  * zero static storage in pdna_mirfind*.c (static functions only, no EWRAM_BSS).
Usage: host_b512_sites_test.py [--mutants]  (--mutants: every mutant runs on in-memory copies and each must go RED)."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"


def strip(t):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", t, flags=re.S)


def body(name, text):
    m = re.search(r"^[^\n;]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return strip(m.group(0)) if m else ""


def load():
    return {"main": (SRC / "pdna_main.c").read_text(), "mf": (SRC / "pdna_mirfind.c").read_text(),
            "sav": (SRC / "pdna_mirfind_sav.c").read_text(), "bank": (SRC / "pdna_bank.c").read_text()}


def checks(T):
    """Return the list of (name, ok)."""
    out = []
    def ck(name, ok): out.append((name, bool(ok)))
    mir = body("pdna_mirage", T["main"])
    ck("pdna_mirage found", mir)
    wk = re.search(r"wait_keys\(([^;]*)\);", mir[mir.find("u16 k"):] if "u16 k" in mir else "")
    toks = [x.strip() for x in wk.group(1).split("|")] if wk else []
    ck("wait_keys mask has the whole token KEY_R", "KEY_R" in toks)
    r, nn, ae = mir.find("if (k & KEY_R)"), mir.find("if (!n) continue;"), mir.find("app_can_edit()")
    ck("R handler exists", r >= 0)
    ck("R is tested before `if (!n) continue;` (D13)", 0 <= r < nn)
    ck("R is tested before the app_can_edit gate (D13)", 0 <= r < ae)
    ck("R calls pdna_mirfind and repaints (pv_valid = false)", re.search(r"if \(k & KEY_R\) \{ pdna_mirfind\([^)]*\); pv_valid = false; continue; \}", mir) is not None)
    ck("footer names R find", '"A appear  U/D  R find  B back" : "R find  B back"' in mir)
    mf = T["mf"]
    ck("pdna_mirfind is noinline", re.search(r"void\s+__attribute__\(\(noinline\)\)\s+pdna_mirfind\(", mf) is not None)
    pm = body("pdna_mirfind", mf)
    ac, ca, rl = pm.find("app_box_swap_acquire(sizeof(MfState))"), pm.find("app_box_swap_canary_ok()"), pm.find("app_box_swap_release()")
    ck("acquire, canary check, release in that order", 0 <= ac < ca < rl)
    ck("exactly one acquire and one release", pm.count("app_box_swap_acquire(") == 1 and pm.count("app_box_swap_release(") == 1)
    ck("no return between the canary/acquire and the release", ac >= 0 and rl > ac and "return" not in pm[pm.find("mf_run(", ac):rl])
    ck("NULL acquire returns before the borrow is held", re.search(r"if \(!s\) \{[^}]*BUSY - try again[^}]*return;", pm) is not None)
    ck("_Static_assert on the arena size", "_Static_assert(sizeof(MfState) <= APP_BOX_SWAP_ACQUIRE_BYTES" in mf)
    for fn in ("mf_see", "mf_walk_party", "mf_walk_pc", "mf_walk_bank"):
        b = body(fn, mf)
        ck(f"{fn} found and has no siprintf/snprintf/sprintf", b and not re.search(r"\b(si|sn)?printf\(", b))
    for nm in ("mf", "sav"):
        t = strip(T[nm])
        ck(f"no scan_dir/browse_pick*/sort_entries in pdna_mirfind{'' if nm == 'mf' else '_sav'}.c",
           not re.search(r"\b(scan_dir|browse_pick\w*|sort_entries)\b", t))
        ck(f"no static storage in pdna_mirfind{'' if nm == 'mf' else '_sav'}.c",
           not [l for l in t.split("\n") if re.match(r"\s*static\b", l) and "(" not in l.split("=")[0]] and "EWRAM_BSS" not in t)
    col = body("mf_collect", mf)
    hd, wb = col.find("pdna_bank_has_dirty()"), col.find("mf_walk_bank(")
    ck("mf_collect reads pdna_bank_has_dirty() before walking the Bank", 0 <= hd < wb)
    ck("the Bank walk is gated by bank_on", re.search(r"if \(s->bank_on\) mf_walk_bank\(s, MF_MODE_COLLECT\);", col) is not None)
    tb = body("mf_table", mf)
    ck("the owner pass skips a dirty Bank", "s->bank_on) mf_walk_bank(s, MF_MODE_OWNERS)" in tb)
    ck("pdna_bank_has_dirty returns g_dirty and nothing else",
       re.search(r"^bool pdna_bank_has_dirty\(void\) \{ return g_dirty; \}$", T["bank"], re.M) is not None)
    return out


def mutants(T):
    def sub(k, a, b, n=1):
        assert T[k].count(a) >= 1, (k, a)
        U = dict(T); U[k] = T[k].replace(a, b, n); return U
    M = {}
    rl = re.search(r"    if \(k & KEY_R\) \{ pdna_mirfind[^\n]*\n", T["main"]).group(0)
    U = dict(T); U["main"] = T["main"].replace(rl, "", 1).replace("    if (!n) continue;\n    if (k & KEY_UP)   { sel = (sel > 0) ? sel - 1 : n - 1; continue; }",
                                                                  "    if (!n) continue;\n" + rl + "    if (k & KEY_UP)   { sel = (sel > 0) ? sel - 1 : n - 1; continue; }", 1)
    M["R after `if (!n) continue;`"] = U
    U = dict(T)
    # place R after the can_edit gate but still before nothing else: only the app_can_edit order check must catch it
    U["main"] = T["main"].replace(rl, "", 1).replace("    if (!app_can_edit()) { msg_wait(\"READ-ONLY\", UI_WARN, app_readonly_why(), 0); continue; }\n    /* app_confirm",
        "    if (!app_can_edit()) { msg_wait(\"READ-ONLY\", UI_WARN, app_readonly_why(), 0); continue; }\n" + rl + "    /* app_confirm", 1)
    M["R after the app_can_edit gate"] = U
    M["KEY_R dropped from the mask (KEY_RIGHT-style substring would pass)"] = sub("main", "KEY_A | KEY_UP | KEY_DOWN | KEY_B | KEY_R)", "KEY_A | KEY_UP | KEY_DOWN | KEY_B | KEY_RIGHT)")
    M["canary check removed"] = sub("mf", "  if (!app_box_swap_canary_ok()) log_line(\"mirfind: arena canary tripped\");\n", "")
    M["release before the canary check"] = sub("mf", "  if (!app_box_swap_canary_ok()) log_line(\"mirfind: arena canary tripped\");\n  app_box_swap_release();",
                                              "  app_box_swap_release();\n  if (!app_box_swap_canary_ok()) log_line(\"mirfind: arena canary tripped\");")
    M["release removed (leaked borrow)"] = sub("mf", "  app_box_swap_release();\n}", "}")
    M["noinline dropped"] = sub("mf", "void __attribute__((noinline)) pdna_mirfind(", "void pdna_mirfind(")
    M["return inside the borrow"] = sub("mf", "  if (!app_box_swap_canary_ok())", "  if (!sb1) return;\n  if (!app_box_swap_canary_ok())")
    M["siprintf in the PC read loop"] = sub("mf", "static void mf_walk_pc(MfState* s, const uint8_t* pc, int mode) {\n  for (int i = 0; i < MF_PC_RECS; i++)",
                                            "static void mf_walk_pc(MfState* s, const uint8_t* pc, int mode) {\n  char q[8];\n  for (int i = 0; i < MF_PC_RECS; i++) { siprintf(q, \"%d\", i); }\n  for (int i = 0; i < MF_PC_RECS; i++)")
    M["scan_dir in pdna_mirfind_sav.c"] = sub("sav", "  return 0;   /* no other", "  scan_dir(0);\n  return 0;   /* no other")
    M["browse_pick_x in pdna_mirfind.c"] = sub("mf", "static int mf_unowned(", "static void mf_x(void) { browse_pick_x(); }\nstatic int mf_unowned(")
    M["Bank dirty guard removed"] = sub("mf", "pdna_bank_has_dirty() ? 0u : 1u", "1u")
    M["Bank walk ungated"] = sub("mf", "  if (s->bank_on) mf_walk_bank(s, MF_MODE_COLLECT);", "  mf_walk_bank(s, MF_MODE_COLLECT);")
    M["owner pass walks a dirty Bank"] = sub("mf", "s->bank_on) mf_walk_bank(s, MF_MODE_OWNERS)", "1) mf_walk_bank(s, MF_MODE_OWNERS)")
    M["pdna_bank_has_dirty always false"] = sub("bank", "bool pdna_bank_has_dirty(void) { return g_dirty; }", "bool pdna_bank_has_dirty(void) { return false; }")
    M["static buffer added"] = sub("mf", "static void mf_vsync(void)", "static uint8_t mf_buf[16];\nstatic void mf_vsync(void)")
    M["EWRAM_BSS added"] = sub("sav", "int mf_sav_walk(", "EWRAM_BSS int mf_z;\nint mf_sav_walk(")
    M["arena assert removed"] = sub("mf", "_Static_assert(sizeof(MfState) <= APP_BOX_SWAP_ACQUIRE_BYTES", "_Static_assert(1")
    return {k: v for k, v in M.items() if v is not None}


def main():
    T = load()
    base = checks(T)
    fails = 0
    for n, ok in base:
        print(f"  {n} {'ok' if ok else 'FAIL'}")
        fails += 0 if ok else 1
    if "--mutants" in sys.argv:
        for name, U in mutants(T).items():
            red = [n for n, ok in checks(U) if not ok]
            print(f"  mutant [{name}]: {'RED (' + red[0] + ')' if red else 'SURVIVED'}")
            fails += 0 if red else 1
    print(f"host_b512_sites_test: {'PASS' if not fails else 'FAIL'} ({len(base)} pins)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

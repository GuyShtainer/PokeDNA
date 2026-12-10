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
    M["scan_dir in pdna_mirfind_sav.c"] = sub("sav", "  total = sv_count(", "  scan_dir(0);\n  total = sv_count(")
    M["browse_pick_x in pdna_mirfind.c"] = sub("mf", "static int mf_unowned(", "static void mf_x(void) { browse_pick_x(); }\nstatic int mf_unowned(")
    M["Bank dirty guard removed"] = sub("mf", "pdna_bank_has_dirty() ? 0u : 1u", "1u")
    M["Bank walk ungated"] = sub("mf", "  if (s->bank_on) mf_walk_bank(s, MF_MODE_COLLECT);", "  mf_walk_bank(s, MF_MODE_COLLECT);")
    M["owner pass walks a dirty Bank"] = sub("mf", "s->bank_on) mf_walk_bank(s, MF_MODE_OWNERS)", "1) mf_walk_bank(s, MF_MODE_OWNERS)")
    M["pdna_bank_has_dirty always false"] = sub("bank", "bool pdna_bank_has_dirty(void) { return g_dirty; }", "bool pdna_bank_has_dirty(void) { return false; }")
    M["static buffer added"] = sub("mf", "static void mf_vsync(void)", "static uint8_t mf_buf[16];\nstatic void mf_vsync(void)")
    M["EWRAM_BSS added"] = sub("sav", "int __attribute__((noinline)) mf_sav_walk(", "EWRAM_BSS int mf_z;\nint __attribute__((noinline)) mf_sav_walk(")
    M["arena assert removed"] = sub("mf", "_Static_assert(sizeof(MfState) <= APP_BOX_SWAP_ACQUIRE_BYTES", "_Static_assert(1")
    return {k: v for k, v in M.items() if v is not None}


# ---------------------------------------------------------------- L3b: the other-saves walker (pdna_mirfind_sav.c)
DRAW = r"\b(ui_\w+|siprintf|sprintf|snprintf|msg_wait|app_confirm|log_line|key_poll|VBlankIntrWait|sv_progress|mf_draw\w*)\("
WRITE = r"\b(f_write|f_unlink|f_rename|f_mkdir|f_truncate|f_sync|f_expand|f_putc|f_puts|f_printf|f_chmod|f_utime|f_forward|f_mkfs|f_setlabel|sf_write\w*|sf_save\w*|sf_backup\w*|sf_copy|FA_WRITE|FA_CREATE_\w+|FA_OPEN_APPEND|FA_OPEN_ALWAYS)\b"


def checks_l3b(T):
    """L3b pins on pdna_mirfind_sav.c. Return (name, ok) pairs."""
    out = []
    def ck(name, ok): out.append((name, bool(ok)))
    sav = T["sav"]
    st = strip(sav)
    ck("L3b: no write/create/rename/delete/mkdir call or flag anywhere in pdna_mirfind_sav.c (read-only on every cart)",
       not re.search(WRITE, st))
    fl, sc, se, sr, ra, cm, wk = (body(n, sav) for n in ("sv_file", "sv_scan", "sv_section", "sv_rec", "sv_read_at", "sv_commit", "mf_sav_walk"))
    ck("L3b: the walker bodies were found", all((fl, sc, se, sr, ra, cm, wk)))
    o, c = fl.find("f_open("), fl.find("f_close(")
    ck("L3b: sv_file opens, scans, closes in that order", 0 <= o < fl.find("sv_scan(") < c)
    ck("L3b: no drawing/log/key call in sv_file", not re.search(DRAW, fl))
    ck("L3b: no drawing/log/key call in anything sv_file reaches (sv_scan, sv_section, sv_rec, sv_read_at)",
       not any(re.search(DRAW, b) for b in (sc, se, sr, ra)))
    ck("L3b: the progress line is drawn in mf_sav_walk before sv_file, and nowhere else",
       0 <= wk.find("sv_progress(") < wk.find("sv_file(") and len(re.findall(r"\bsv_progress\(", st)) == 2)
    ck("L3b: sv_commit is called only after the close and only if every section held",
       re.search(r"ok = sv_scan\(s, mode, &nk\);\n\s*\(void\)f_close\(&s->sav\.f\);\n\s*if \(ok\) sv_commit\(s, mode, nk\);", fl) is not None
       and len(re.findall(r"\bsv_commit\(", st)) == 2)
    ck("L3b: a failed section aborts the file (sv_scan returns false, sv_section checks the checksum)",
       "if (!sv_section(s, mode, nk, slot, sv_id(k))) return false;" in sc and "if (!ss_section_ok(s->work)) return false;" in se)
    ck("L3b: only sv_commit touches the bitmap, the count and the owner arrays",
       st.count("mirage_bm_add(") == 1 and "mirage_bm_add(" in cm and "s->bm" not in sr + se + sc + fl
       and "own_kind[i] =" not in sr + se and "s->count" not in sr + se + sc + fl)
    ck("L3b: the folder is the open save's (app_current_save_path), never g_cwd",
       "app_current_save_path()" in body("sv_dirname", sav) and "g_cwd" not in st)
    ck("L3b: cap 24 files (SV_MAX_FILES, in the count loop)", re.search(r"#define SV_MAX_FILES 24\b", st) is not None
       and "n < SV_MAX_FILES && sv_next(" in body("sv_count", sav))
    el = body("sv_eligible", sav)
    ck("L3b: Gen-3 size gate (>= 0x1C000: Game Boy saves skipped)", re.search(r"#define SV_MIN_SIZE\s+0x1C000u", st) is not None
       and "c->fi.fsize < SV_MIN_SIZE) return false;" in el)
    ck("L3b: only .sav files", '".sav"' in el)
    ck("L3b: the open save is skipped by path", re.search(r"return !\(open_path && sv_ci_eq\(c->path, open_path\)\);", el) is not None)
    ck("L3b: nothing is allocated outside the arena (no static storage, no malloc)", not re.search(r"\b(malloc|calloc|realloc)\(", st))
    return out


def mutants_l3b(T):
    def sub(k, a, b, n=1):
        assert T[k].count(a) >= 1, (k, a)
        U = dict(T); U[k] = T[k].replace(a, b, n); return U
    M = {}
    M["L3b write: f_unlink in sv_file"] = sub("sav", "  (void)f_close(&s->sav.f);", "  (void)f_close(&s->sav.f);\n  (void)f_unlink(s->sav.path);")
    M["L3b write: FA_WRITE open"] = sub("sav", "f_open(&s->sav.f, s->sav.path, FA_READ)", "f_open(&s->sav.f, s->sav.path, FA_READ | FA_WRITE)")
    M["L3b write: f_mkdir in the walk"] = sub("sav", "  total = sv_count(", "  (void)f_mkdir(\"/x\");\n  total = sv_count(")
    M["L3b draw: ui_text in sv_section"] = sub("sav", "  if (!ss_section_ok(s->work)) return false;", "  ui_text(0, 0, 0, \"x\");\n  if (!ss_section_ok(s->work)) return false;")
    M["L3b draw: siprintf in sv_rec"] = sub("sav", "  uint16_t key;\n  uint8_t* st = sv_stage(s);", "  uint16_t key; char q[4]; siprintf(q, \"%d\", box);\n  uint8_t* st = sv_stage(s);")
    M["L3b draw: progress between open and close"] = sub("sav", "  ok = sv_scan(s, mode, &nk);", "  sv_progress(&s->sav, 1, 1);\n  ok = sv_scan(s, mode, &nk);")
    M["L3b draw: progress inside sv_scan"] = sub("sav", "  int slot = ss_pick_slot(c->ft);", "  sv_progress(c, 1, 1);\n  int slot = ss_pick_slot(c->ft);")
    M["L3b commit unconditional"] = sub("sav", "  if (ok) sv_commit(s, mode, nk);", "  sv_commit(s, mode, nk);")
    M["L3b commit before the close"] = sub("sav", "  ok = sv_scan(s, mode, &nk);\n  (void)f_close(&s->sav.f);\n  if (ok) sv_commit(s, mode, nk);",
                                           "  ok = sv_scan(s, mode, &nk);\n  if (ok) sv_commit(s, mode, nk);\n  (void)f_close(&s->sav.f);")
    M["L3b section checksum check removed"] = sub("sav", "  if (!ss_section_ok(s->work)) return false;\n", "")
    M["L3b sv_scan ignores a failed section"] = sub("sav", "    if (!sv_section(s, mode, nk, slot, sv_id(k))) return false;", "    (void)sv_section(s, mode, nk, slot, sv_id(k));")
    M["L3b bitmap written straight from sv_rec"] = sub("sav", "  if (mode == MF_MODE_COLLECT) {\n    if (*nk >= SV_MAX_KEYS) return;", "  if (mode == MF_MODE_COLLECT) {\n    (void)mirage_bm_add(s->bm, key);\n    if (*nk >= SV_MAX_KEYS) return;")
    M["L3b owner set straight from sv_rec"] = sub("sav", "    e[0] = 1; e[1] = (uint8_t)box;", "    s->own_kind[i] = MF_OWN_SAV;\n    e[0] = 1; e[1] = (uint8_t)box;")
    M["L3b folder from g_cwd"] = sub("sav", "const char* p = app_current_save_path();\n  int last", "const char* p = g_cwd;\n  int last")
    M["L3b cap 240"] = sub("sav", "#define SV_MAX_FILES 24", "#define SV_MAX_FILES 240")
    M["L3b cap loop unbounded"] = sub("sav", "while (n < SV_MAX_FILES && sv_next(c)) n++;", "while (sv_next(c)) n++;")
    M["L3b GB size gate lowered"] = sub("sav", "#define SV_MIN_SIZE  0x1C000u", "#define SV_MIN_SIZE  0x1000u")
    M["L3b GB size gate removed"] = sub("sav", "  if (c->fi.fsize < SV_MIN_SIZE) return false;", "")
    M["L3b open save not skipped"] = sub("sav", "return !(open_path && sv_ci_eq(c->path, open_path));", "return open_path != 0;")
    M["L3b any extension"] = sub("sav", 'sv_ci_eq(nm + n - 4u, ".sav")', 'sv_ci_eq(nm + n - 4u, nm + n - 4u)')
    return M


def main():
    T = load()
    base = checks(T) + checks_l3b(T)
    fails = 0
    for n, ok in base:
        print(f"  {n} {'ok' if ok else 'FAIL'}")
        fails += 0 if ok else 1
    if "--mutants" in sys.argv:
        for name, U in {**mutants(T), **mutants_l3b(T)}.items():
            red = [n for n, ok in checks(U) + checks_l3b(U) if not ok]
            print(f"  mutant [{name}]: {'RED (' + red[0] + ')' if red else 'SURVIVED'}")
            fails += 0 if red else 1
    print(f"host_b512_sites_test: {'PASS' if not fails else 'FAIL'} ({len(base)} pins)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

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
import os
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
            "sav": (SRC / "pdna_mirfind_sav.c").read_text(), "tree": (SRC / "mf_tree.c").read_text(),
            "treeh": (SRC / "mf_tree.h").read_text(), "bank": (SRC / "pdna_bank.c").read_text()}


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
    ck("R calls pdna_mirfind and repaints (pv_valid = false)", re.search(r"if \(k & KEY_R\) \{ pdna_mirfind\([^)]*\); pv_valid = false;(?: if \(g_pickup_slot >= 0\) return;)? continue; \}", mir) is not None)
    ck("footer names R find", "n ? PDNA_FOOT_MIRAGE : PDNA_FOOT_MIRAGE_NONE" in mir
       and '"A appear  U/D row  R find a day  B back"' in open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "source", "pdna_layout.h")).read())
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
    M["siprintf in the PC read loop"] = sub("mf", "static void mf_walk_pc(MfState* s, const uint8_t* pc, int mode) {\n  if (!pc) return;                                     /* the PC did not load: no Box rows to list */\n  for (int i = 0; i < MF_PC_RECS; i++)",
                                            "static void mf_walk_pc(MfState* s, const uint8_t* pc, int mode) {\n  if (!pc) return;                                     /* the PC did not load: no Box rows to list */\n  char q[8];\n  for (int i = 0; i < MF_PC_RECS; i++) { siprintf(q, \"%d\", i); }\n  for (int i = 0; i < MF_PC_RECS; i++)")
    M["scan_dir in pdna_mirfind_sav.c"] = sub("sav", "  int total = 0, k = 0,", "  scan_dir(0);\n  int total = 0, k = 0,")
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
    ck("L3b (B518): the open save's path goes to mft_begin in mf_sav_list; no g_cwd in sav or tree",
       re.search(r"mft_begin\(&s->walk, &s->list, app_current_save_path\(\)\)", body("mf_sav_list", sav)) is not None
       and "g_cwd" not in st and "g_cwd" not in strip(T["tree"]))
    ck("L3b (B518): the list cap is MFT_MAX 32 and the walk loop is bounded by it",
       re.search(r"#define MFT_MAX 32\b", strip(T["treeh"])) is not None and re.search(r"i < s->list\.n && i < MFT_MAX; i\+\+\) \{\s*const char\* p", wk) is not None)
    tr = T["tree"]
    ck("L3b (B518): Gen-3 size gate (>= 0x1C000: Game Boy saves skipped), in mf_tree.c",
       re.search(r"#define T_MIN_SIZE\s+0x1C000u", tr) is not None and "w->fi.fsize < T_MIN_SIZE) return false;" in body("t_file_ok", tr))
    ck("L3b (B518): only .sav files, in mf_tree.c", 't_ends(nm, n, ".sav")' in body("t_file_ok", tr))
    ck("L3b (B518): the open save is skipped by path, in mf_tree.c",
       "!t_ci_eq(w->dir, w->open_path) && !t_listed(L, w->dir)" in body("t_candidate", tr))
    ck("L3b: nothing is allocated outside the arena (no static storage, no malloc)", not re.search(r"\b(malloc|calloc|realloc)\(", st))
    return out


def mutants_l3b(T):
    def sub(k, a, b, n=1):
        assert T[k].count(a) >= 1, (k, a)
        U = dict(T); U[k] = T[k].replace(a, b, n); return U
    M = {}
    M["L3b write: f_unlink in sv_file"] = sub("sav", "  (void)f_close(&s->sav.f);", "  (void)f_close(&s->sav.f);\n  (void)f_unlink(s->sav.path);")
    M["L3b write: FA_WRITE open"] = sub("sav", "f_open(&s->sav.f, s->sav.path, FA_READ)", "f_open(&s->sav.f, s->sav.path, FA_READ | FA_WRITE)")
    M["L3b write: f_mkdir in the walk"] = sub("sav", "  int total = 0, k = 0,", "  (void)f_mkdir(\"/x\");\n  int total = 0, k = 0,")
    M["L3b draw: ui_text in sv_section"] = sub("sav", "  if (!ss_section_ok(s->work)) return false;", "  ui_text(0, 0, 0, \"x\");\n  if (!ss_section_ok(s->work)) return false;")
    M["L3b draw: siprintf in sv_rec"] = sub("sav", "  uint16_t key;\n  uint8_t* st = sv_stage(s);", "  uint16_t key; char q[4]; siprintf(q, \"%d\", box);\n  uint8_t* st = sv_stage(s);")
    M["L3b draw: progress between open and close"] = sub("sav", "  ok = sv_scan(s, mode, &nk);", "  sv_progress(0, 1, 1);\n  ok = sv_scan(s, mode, &nk);")
    M["L3b draw: progress inside sv_scan"] = sub("sav", "  int slot = ss_pick_slot(c->ft);", "  sv_progress(0, 1, 1);\n  int slot = ss_pick_slot(c->ft);")
    M["L3b commit unconditional"] = sub("sav", "  if (ok) sv_commit(s, mode, nk);", "  sv_commit(s, mode, nk);")
    M["L3b commit before the close"] = sub("sav", "  ok = sv_scan(s, mode, &nk);\n  (void)f_close(&s->sav.f);\n  if (ok) sv_commit(s, mode, nk);",
                                           "  ok = sv_scan(s, mode, &nk);\n  if (ok) sv_commit(s, mode, nk);\n  (void)f_close(&s->sav.f);")
    M["L3b section checksum check removed"] = sub("sav", "  if (!ss_section_ok(s->work)) return false;\n", "")
    M["L3b sv_scan ignores a failed section"] = sub("sav", "    if (!sv_section(s, mode, nk, slot, sv_id(k))) return false;", "    (void)sv_section(s, mode, nk, slot, sv_id(k));")
    M["L3b bitmap written straight from sv_rec"] = sub("sav", "  if (mode == MF_MODE_COLLECT) {\n    if (*nk >= SV_MAX_KEYS) return;", "  if (mode == MF_MODE_COLLECT) {\n    (void)mirage_bm_add(s->bm, key);\n    if (*nk >= SV_MAX_KEYS) return;")
    M["L3b owner set straight from sv_rec"] = sub("sav", "    e[0] = 1; e[1] = (uint8_t)box;", "    s->own_kind[i] = MF_OWN_SAV;\n    e[0] = 1; e[1] = (uint8_t)box;")
    M["L3b folder from g_cwd"] = sub("sav", "mft_begin(&s->walk, &s->list, app_current_save_path())", "mft_begin(&s->walk, &s->list, g_cwd)")
    M["L3b folder path dropped"] = sub("sav", "mft_begin(&s->walk, &s->list, app_current_save_path())", "mft_begin(&s->walk, &s->list, 0)")
    M["L3b cap 64"] = sub("treeh", "#define MFT_MAX 32", "#define MFT_MAX 64")
    M["L3b walk loop unbounded"] = sub("sav", "i < s->list.n && i < MFT_MAX; i++) {\n    const char* p", "i < s->list.n; i++) {\n    const char* p")
    M["L3b GB size gate lowered"] = sub("tree", "#define T_MIN_SIZE   0x1C000u", "#define T_MIN_SIZE   0x1000u")
    M["L3b GB size gate removed"] = sub("tree", " || w->fi.fsize < T_MIN_SIZE) return false;", ") return false;")
    M["L3b open save not skipped"] = sub("tree", "!t_ci_eq(w->dir, w->open_path) && !t_listed", "1 && !t_listed")
    M["L3b any extension"] = sub("tree", "return n >= 5u && t_ends(nm, n, \".sav\");", "return n >= 5u;")
    return M


# ---- L4 (b512-write): A on a finder row sets the clock and brings the Pokemon. Its own functions, own mutants. ----
MON_MOVERS = r"\b(app_inject\w*|app_party_\w*|app_bank_\w*|pdna_box|start_carry|app_xfer\w*|app_stage_\w*|app_commit\w*|app_hold\w*|app_mark_pc_dirty|pk_write\w*)\("


def l4_checks(T):
    out = []
    def ck(name, ok): out.append((name, bool(ok)))
    mf, main = T["mf"], T["main"]
    use, sc, br, pc = body("mf_use", mf), body("mf_set_clock", mf), body("mf_bring", mf), body("mf_postcheck", mf)
    ck("L4 mf_use/mf_set_clock/mf_bring/mf_postcheck found", use and sc and br and pc)
    ae, ms, mb = use.find("app_can_edit()"), use.find("mf_set_clock("), use.find("mf_bring(")
    ck("A is gated by app_can_edit before any clock or bring step (Omega only)", 0 <= ae < ms and ae < mb)
    ck("a failed gate shows READ-ONLY and returns", re.search(r"if \(!app_can_edit\(\)\) \{ msg_wait\(\"READ-ONLY\"[^}]*return false;", use) is not None)
    ck("no cart RTC -> the NO CART CLOCK panel", "NO CART CLOCK" in use and "gba_rtc_get(&live)" in use)
    ck("t == 0 skips the clock: mf_set_clock only when hit t >= 1", "s->hit[row].t >= 1" in use)
    o = [sc.find(x) for x in ("mf_snap_take(", "gen3_clock_manual(", "clock_daily_repair(", "mf_postcheck(", "clock_commit(")]
    ck("exactly one snapshot, taken first", sc.count("mf_snap_take(") == 1)
    ck("order: snapshot, clock_manual, daily_repair, post-check, commit", all(x >= 0 for x in o) and o == sorted(o))
    ck("clock_commit only through the post-check guard (ok = ok && ...)", "ok = ok && clock_commit(" in sc and "ok = ok && mf_postcheck(" in sc)
    ck("clock_commit named Mirage day, called once", sc.count("clock_commit(") == 1 and '"Mirage day"' in sc)
    ck("a failure restores the snapshot and says NOT STAGED", re.search(r"if \(!ok\) \{\s*mf_snap_restore\(&snap[^}]*NOT STAGED", sc, re.S) is not None)
    ck("the snapshot is 16 SB2 clock bytes + VAR_DAYS + the dice",
       "memcpy(n->clk, sb2 + SB2_OFF_LOCAL_TIME_OFFSET, sizeof n->clk)" in body("mf_snap_take", mf) and "uint8_t clk[16]" in mf
       and "gen3_daily_day_get(" in body("mf_snap_take", mf) and "mirage_get(" in body("mf_snap_take", mf)
       and all(x in body("mf_snap_restore", mf) for x in ("memcpy(", "gen3_daily_day_set(", "mirage_set(")))
    ck("post-check: clock day == today + t AND a one-key bitmap gives t' == 0",
       "today != s->today + s->hit[row].t" in pc and "mirage_bm_add(s->bm, s->hit[row].key)" in pc and "h[0].t == 0" in pc
       and "memset(s->bm, 0" in pc)
    ma = body("mf_ask", mf)
    ck("confirm names the date at 00:05 and Pokerus; mf_set_clock asks first", "Set clock to %04d-%02d-%02d?" in ma and "At 00:05. Pokerus may end." in ma and 0 <= sc.find("mf_ask(") < sc.find("mf_snap_take("))
    ck("no mon-moving call anywhere in pdna_mirfind.c", not re.search(MON_MOVERS, strip(mf)))
    ck("the only mon hand-off is app_set_pickup, once, in mf_bring", strip(mf).count("app_set_pickup(") == 1 and "app_set_pickup(" in br)
    ck("PC hit uses 0-based box/slot", "app_set_pickup(s->own_a[i] - 1, s->own_b[i] - 1)" in br)
    ck("owner texts: party / PC / Bank / other save", all(x in br for x in ("Go to Route 130.", "put it in the party.", "In Bank %d slot %d:", "move it to the party.", "In %.14s box %d:", "In %.14s party:", "Owner not found.", "move it via the Bank.")))
    ck("a day that rolled over since the table fails the post-check, not the write", "today != s->today + s->hit[row].t" in pc)
    ck("footer is A use  SEL +saves  B back", '"A use  SEL +saves  B back"' in body("mf_draw", mf))
    run = body("mf_run", mf)
    ck("A is in the wait mask as a whole token", "KEY_A" in [x.strip() for x in re.search(r"mf_wait\(([^)]*)\)", run).group(1).split("|")])
    ck("A acts only on the table", re.search(r"\(k & KEY_A\) && mf_mode\(s, clock_on\) == MF_SHOW_TABLE", run) is not None)
    # D6: the split halves, both callers.
    cs = body("clock_stage", main)
    ck("D6: clock_stage calls clock_daily_repair then clock_commit",
       0 <= cs.find("clock_daily_repair(") < cs.find("clock_commit(") and "gen3_daily_day_repair" not in cs)
    ck("D6: clock_daily_repair wraps gen3_daily_day_repair on the clock day", "gen3_daily_day_repair(g_sb1, g_game, gen3_clock_game_day(g_sb2, rtc_days, rtc_sec))" in body("clock_daily_repair", main))
    ck("D6: clock_commit holds SB2, or SB1+SB2 when the daily day moved",
       "dfix ? app_hold_sb12(name) : app_hold_sb2(name)" in body("clock_commit", main))
    ck("D6: Clock fix and Clock sync both go through clock_stage", 'clock_stage("Clock fix", &live)' in main and 'clock_stage("Clock sync", &live)' in main)
    sp = body("app_set_pickup", main)
    ck("app_set_pickup validates both indices and only sets the two pickup scalars",
       "box < 0 || box >= G3_TOTAL_BOXES || slot < 0 || slot >= G3_IN_BOX) return false;" in sp and "g_pickup_box = box; g_pickup_slot = slot;" in sp and sp.count("=") >= 2)
    mir = body("pdna_mirage", main)
    ck("pdna_mirage leaves when the finder parked a pickup", re.search(r"pdna_mirfind\([^)]*\);[^\n]*if \(g_pickup_slot >= 0\) return;", mir) is not None)
    m = re.search(r'siprintf\(b, "(Owed[^"]*)", owed\)', mir)
    ck("Owed text <= 29 chars at 5 digits (old day(s) form spilled)", m and len(m.group(1).replace("%d", "99999")) <= 29)
    wp = body("mf_walk_pc", mf)
    ck("F1: mf_walk_pc returns first when pc is NULL", re.match(r"[^{]*\{\s*if \(!pc\) return;", wp) is not None)
    ck("F1: pdna_mirfind's early return does not require pc", re.search(r"if \(!sb1 \|\| !sb2\) return;", body("pdna_mirfind", mf)) is not None)
    ck("F1: the R key passes g_pc only when g_have_pc", "pdna_mirfind(g_sb1, g_sb2, g_have_pc ? g_pc : NULL, g_game)" in mir)
    ck("F2: a party owner reads 'In <save> party:' (own_a == 0)", 'if (s->own_a[i]) siprintf(a, "In %.14s box %d:"' in br and 'else siprintf(a, "In %.14s party:"' in br)
    ck("F2: only the other-save case sets a second line from default", br.count("l2 =") == 4)
    ck("F2: no owner says 'Owner not found.' with no second line", re.search(r'default:\s*siprintf\(a, "Owner not found\."\); break;', br) is not None)
    ck("F2: every owner string <= 29 chars at worst width", all(len(x) <= 29 for x in ("In " + "x" * 14 + " box 99:", "In " + "x" * 14 + " party:", "Owner not found.", "move it via the Bank.")))
    return out


def l4_mutants(T):
    def sub(k, a, b):
        assert a in T[k], (k, a)
        U = dict(T); U[k] = T[k].replace(a, b, 1); return U
    M = {}
    M["L4 A gate removed"] = sub("mf", "  if (!app_can_edit()) { msg_wait(\"READ-ONLY\", UI_WARN, app_readonly_why(), 0); return false; }\n", "")
    M["L4 snapshot after the clock write"] = sub("mf", "  mf_snap_take(&snap, sb1, sb2, game);\n  bool ok = gen3_clock_manual(", "  bool ok = gen3_clock_manual(")
    U = sub("mf", "  ok = ok && clock_commit(", "  mf_snap_take(&snap, sb1, sb2, game);\n  ok = ok && clock_commit("); M["L4 snapshot after the repair"] = U
    M["L4 confirm skipped"] = sub("mf", "  if (!mf_ask(ymd)) return 0;\n", "")
    M["L4 restore removed"] = sub("mf", "    mf_snap_restore(&snap, sb1, sb2, game);\n    log_line", "    log_line")
    M["L4 commit before the post-check"] = sub("mf", "  bool dfix = ok && clock_daily_repair(rtc_days, rtc_sec);\n  ok = ok && mf_postcheck(s, sb1, sb2, game, rtc_days, rtc_sec, row);\n  ok = ok && clock_commit(\"Mirage day\", dfix);",
                                                    "  bool dfix = ok && clock_daily_repair(rtc_days, rtc_sec);\n  ok = ok && clock_commit(\"Mirage day\", dfix);\n  ok = ok && mf_postcheck(s, sb1, sb2, game, rtc_days, rtc_sec, row);")
    M["L4 commit unguarded"] = sub("mf", "ok = ok && clock_commit(", "ok = clock_commit(")
    M["L4 repair dropped"] = sub("mf", "bool dfix = ok && clock_daily_repair(rtc_days, rtc_sec);", "bool dfix = false;")
    M["L4 post-check ignores t'"] = sub("mf", "h[0].t == 0 && ", "")
    M["L4 post-check ignores the clock day"] = sub("mf", "  if (today != s->today + s->hit[row].t) return false;\n", "")
    M["L4 t == 0 also writes the clock"] = sub("mf", "if (s->hit[row].t >= 1) {", "if (s->hit[row].t >= 0) {")
    M["L4 a mon-moving call in mf_bring"] = sub("mf", "    case MF_OWN_PARTY: siprintf(a, ", "    case MF_OWN_PARTY: app_inject_to_game_deferred(0, 0, 0); siprintf(a, ")
    M["L4 second pickup call"] = sub("mf", "static void mf_bring(", "static void mf_x(void) { app_set_pickup(0, 0); }\nstatic void mf_bring(")
    M["L4 PC pickup 1-based"] = sub("mf", "app_set_pickup(s->own_a[i] - 1, s->own_b[i] - 1)", "app_set_pickup(s->own_a[i], s->own_b[i])")
    M["L4 footer reverted"] = sub("mf", '"A use  SEL +saves  B back"', '"SEL +saves  B back"')
    M["L4 A outside the table"] = sub("mf", " && mf_mode(s, clock_on) == MF_SHOW_TABLE && s->n_hit > 0) {\n      if (mf_use", ") {\n      if (mf_use")
    M["L4 A missing from the mask"] = sub("mf", "KEY_SELECT | KEY_A | KEY_B)", "KEY_SELECT | KEY_B)")
    M["L4 clock_stage skips the repair"] = sub("main", "  bool dfix = clock_daily_repair(d, sec);\n  (void)clock_commit(name, dfix);", "  bool dfix = false;\n  (void)clock_commit(name, dfix);")
    M["L4 clock_stage skips the commit"] = sub("main", "  (void)clock_commit(name, dfix);\n}", "  (void)dfix;\n}")
    M["L4 Clock sync bypasses clock_stage"] = sub("main", 'clock_stage("Clock sync", &live);', "(void)app_hold_sb2(\"Clock sync\");")
    M["L4 clock_commit forgets SB1"] = sub("main", "dfix ? app_hold_sb12(name) : app_hold_sb2(name)", "app_hold_sb2(name)")
    M["L4 pickup index unchecked"] = sub("main", "slot >= G3_IN_BOX) return false;", "slot >= 99) return false;")
    M["L4 mirage keeps the parked pickup"] = sub("main", " if (g_pickup_slot >= 0) return; continue; }", " continue; }")
    M["L4 Owed text long again"] = sub("main", '"Owed %d days: writes seed"', '"Owed %d days: writes a seed"')
    M["F1 walk_pc without the NULL guard"] = sub("mf", "  if (!pc) return;                                     /* the PC did not load: no Box rows to list */\n", "")
    M["F1 early return requires pc again"] = sub("mf", "if (!sb1 || !sb2) return;", "if (!sb1 || !sb2 || !pc) return;")
    M["F1 R key passes g_pc unconditionally"] = sub("main", "g_have_pc ? g_pc : NULL, g_game);", "g_pc, g_game);")
    M["F2 party owner says box 0 again"] = sub("mf", 'else siprintf(a, "In %.14s party:", s->sav_owner[i]);', 'else siprintf(a, "In %.14s box %d:", s->sav_owner[i], s->own_a[i]);')
    M["F2 no-owner row says In  box 0"] = sub("mf", '      siprintf(a, "Owner not found."); break;', '      siprintf(a, "In %.14s box %d:", s->sav_owner[i], s->own_a[i]); l2 = "move it via the Bank."; break;')
    M["F2 no-owner text gets a second line"] = sub("mf", '      siprintf(a, "Owner not found."); break;', '      siprintf(a, "Owner not found."); l2 = "move it via the Bank."; break;')
    M["F2 party text too long"] = sub("mf", '"In %.14s party:"', '"In %.14s party on that save:"')
    return M


def main():
    T = load()
    base = checks(T) + checks_l3b(T) + l4_checks(T)
    fails = 0
    for n, ok in base:
        print(f"  {n} {'ok' if ok else 'FAIL'}")
        fails += 0 if ok else 1
    if "--mutants" in sys.argv:
        for name, U in {**mutants(T), **mutants_l3b(T), **l4_mutants(T)}.items():
            red = [n for n, ok in checks(U) + checks_l3b(U) + l4_checks(U) if not ok]
            print(f"  mutant [{name}]: {'RED (' + red[0] + ')' if red else 'SURVIVED'}")
            fails += 0 if red else 1
    print(f"host_b512_sites_test: {'PASS' if not fails else 'FAIL'} ({len(base)} pins)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

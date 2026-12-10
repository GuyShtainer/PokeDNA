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
    ck("R calls pdna_mirfind and repaints (pv_valid = false)", re.search(r"if \(k & KEY_R\) \{ pdna_mirfind\([^)]*\); pv_valid = false;(?: if \(g_pickup_slot >= 0\) return;)? continue; \}", mir) is not None)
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
    ck("owner texts: party / PC / Bank / other save", all(x in br for x in ("Go to Route 130.", "put it in the party.", "In Bank %d slot %d:", "move it to the party.", "In %.14s box %d:", "move it via the Bank.")))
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
    return M


def main():
    T = load()
    base = checks(T) + l4_checks(T)
    fails = 0
    for n, ok in base:
        print(f"  {n} {'ok' if ok else 'FAIL'}")
        fails += 0 if ok else 1
    if "--mutants" in sys.argv:
        for name, U in {**mutants(T), **l4_mutants(T)}.items():
            red = [n for n, ok in checks(U) + l4_checks(U) if not ok]
            print(f"  mutant [{name}]: {'RED (' + red[0] + ')' if red else 'SURVIVED'}")
            fails += 0 if red else 1
    print(f"host_b512_sites_test: {'PASS' if not fails else 'FAIL'} ({len(base)} pins)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

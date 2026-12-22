#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p8_where_sites_test.py -- structural pins for P8 lane A (4460 + D3), pure text, no build:

  (a) the three SfWhere consumers (app_save_finalize in pdna_main.c, gb_persist in pdna_gen12.c,
      box_save_rename_triage in pdna_bank.c) each have an SF_WHERE_UNKNOWN arm whose text shows the shared
      PDNA_SAVE_UNKNOWN_* strings and never a LOST string or gb_rollback().
  (b) pdna_main.c calls sf_set_volume(&fs) right after BOTH f_mount(&fs, ...) sites.
  (c) savefile.c has exactly ONE f_mount( call (inside sf_remount), and it is on the registered volume.
  (d) savefile.c: the rename-unconfirmed log line is worded "rename unconfirmed; copy is in .bak or .baktmp".
Each check is run on the real source (must pass) and on an in-memory mutation (must fail)."""
import re, sys, pathlib
ROOT = pathlib.Path(__file__).resolve().parent.parent
S = ROOT / "source"

def body(src, name):
    m = re.search(r'^(?:static\s+)?(?:bool|void|int|uint8_t|SfStatus)\b[^\n;(]*\b' + re.escape(name) + r'\([^;{]*\)\s*\{', src, re.M)
    if not m: return None
    i = src.index('{', m.end() - 1); d = 0
    for j in range(i, len(src)):
        if src[j] == '{': d += 1
        elif src[j] == '}':
            d -= 1
            if d == 0: return src[i:j + 1]
    return None

def unknown_arm(fb):
    """text from SF_WHERE_UNKNOWN to the end of its arm (next `case`/`default`/`else`/closing brace of the arm)"""
    i = fb.find('SF_WHERE_UNKNOWN')
    if i < 0: return None
    j = i
    m = re.search(r'\n\s*(case SF_WHERE_|default:|\} else)', fb[i + 20:])
    return fb[i:i + 20 + m.start()] if m else fb[i:]

def check_arms(files):
    bad = []
    for fn, f in (("app_save_finalize", "pdna_main.c"), ("gb_persist_ex", "pdna_gen12.c"), ("box_save_rename_triage", "pdna_bank.c")):
        fb = body(files[f], fn)
        if fb is None: bad.append(f"{fn}: not found"); continue
        arm = unknown_arm(fb)
        if arm is None: bad.append(f"{fn}: no SF_WHERE_UNKNOWN arm"); continue
        if "PDNA_SAVE_UNKNOWN_TITLE" not in arm or "PDNA_SAVE_UNKNOWN_L2" not in arm: bad.append(f"{fn}: UNKNOWN arm does not show the UNKNOWN strings")
        if fn == "gb_persist_ex":     # P8 A3 F2: the cross-save tags must roll back (the callers undo their other side on false)
            if "gb_unknown_rolls_back(what_for_log)" not in arm or "if (xs) gb_rollback();" not in arm:
                bad.append("gb_persist: UNKNOWN arm does not roll back for the cross-save tags")
            hb = body(files[f], "gb_unknown_rolls_back")
            for tag in ("xferup", "xferdown", "bank-down"):
                if hb is None or f'"{tag}"' not in hb: bad.append(f"gb_unknown_rolls_back misses the tag {tag}")
            for tag in set(re.findall(r'gb_persist(?:_ex)?\("((?:xfer|bank)[^"]*)"[,)]', files[f])):
                if hb is None or f'"{tag}"' not in hb: bad.append(f"persist tag {tag} is not covered by gb_unknown_rolls_back")
        elif "gb_rollback" in arm: bad.append(f"{fn}: UNKNOWN arm rolls back")
        if "LOST" in arm or "NEITHER" in arm: bad.append(f"{fn}: UNKNOWN arm falls into a LOST string")
    return bad

def check_mounts(files):
    s = files["pdna_main.c"]; bad = []
    sites = [m.start() for m in re.finditer(r'f_mount\(&fs, "", 1\)', s)]
    if len(sites) != 2: bad.append(f"expected 2 f_mount(&fs) sites, found {len(sites)}")
    for k, p in enumerate(sites):
        # the registration follows the mount within the same success path (next 25 lines)
        tail = "\n".join(s[p:].splitlines()[:25])
        if "sf_set_volume(&fs)" not in tail: bad.append(f"mount site {k + 1}: no sf_set_volume(&fs) within 25 lines")
    return bad

def check_one_mount(files):
    s = re.sub(r'/\*.*?\*/', '', files["savefile.c"], flags=re.S)
    s = re.sub(r'//[^\n]*', '', s)
    hits = [m.start() for m in re.finditer(r'\bf_mount\(', s)]
    bad = []
    if len(hits) != 1: bad.append(f"savefile.c has {len(hits)} f_mount( calls, expected 1")
    rb = body(s, "sf_remount")
    if rb is None or "f_mount(s_vol" not in rb: bad.append("the one f_mount is not in sf_remount on s_vol")
    return bad

def check_fil_revive(files):
    """P8 A3 F3: every long-lived FIL that can outlive a re-mount is revived. The read-only GB session's arena FIL is
    revived right after the Bank visit (gb_bank_visit); a new long-lived FIL must join this list."""
    bad = []
    bb = body(files["pdna_gen12.c"], "gb_bank_visit")
    if bb is None or "sf_fil_revive(" not in bb or "g_ro_path" not in bb: bad.append("gb_bank_visit does not revive the read-only session FIL")
    sb = body(files["savefile.c"], "sf_fil_revive")
    if sb is None or "obj.id == f->obj.fs->id" not in sb or "f_open(" not in sb: bad.append("sf_fil_revive lost the FatFs validity test or the re-open")
    return bad

def check_wording(files):
    return [] if "rename unconfirmed; copy is in .bak or .baktmp" in files["savefile.c"] else ["wording missing"]

def check_walk_pending(files):
    src = files["pdna_main.c"]
    m = re.search(r'^static void __attribute__\(\(noinline\)\) gb_reconcile_walk\([^;{]*\)\s*\{', src, re.M)   # body() does not know the attribute
    b = body(src[m.start():].replace("__attribute__((noinline)) ", "", 1), "gb_reconcile_walk") if m else None
    if b is None: return ["gb_reconcile_walk body not found"]
    return [] if "e2.state == XR_STATE_PENDING" in b else ["walk does not skip PENDING entries (G-F1)"]

def check_unown_label(files):
    """B483: the Gen-2 bit-46 flag is labelled 'Unown flag (no effect)' in the generator, and it stays in Key events."""
    g = files["gen_gbfields.py"]; bad = []
    if '"EVENT_MADE_UNOWN_APPEAR_IN_RUINS": "Unown flag (no effect)"' not in g: bad.append("generator LABELS lacks the new Unown label")
    if "Unown in the Ruins" in g: bad.append("generator still has the old Unown label")
    m = re.search(r'^GROUPS_GEN2 = \[.*?^\]', g, re.S | re.M)
    if not m or '"EVENT_MADE_UNOWN_APPEAR_IN_RUINS"' not in m.group(0): bad.append("GROUPS_GEN2 no longer names the Unown flag")
    return bad

def check_b479(files):
    """B479: no 'Transfer undone' wording; the TMP_AND_OLD arm swaps in the transfer line for the cross-save tags."""
    bad = []
    if "Transfer undone" in files["pdna_layout.h"]: bad.append("pdna_layout.h still says 'Transfer undone'")
    fb = body(files["pdna_gen12.c"], "gb_persist_ex")
    i = fb.find("case SF_WHERE_TMP_AND_OLD") if fb else -1
    arm = fb[i:i + 700] if i >= 0 else ""
    if "msg_wait(PDNA_GBEDIT_TMPANDOLD_TITLE, UI_WARN, xs ? PDNA_GBEDIT_XS_TMPANDOLD_L1 : l1, PDNA_GBEDIT_TMPANDOLD_L2);" not in arm \
       or re.search(r"[!\w]xs \? PDNA_GBEDIT_XS_TMPANDOLD_L1", arm) or 'if (!xs) siprintf(l1, "Edit is in %.28s.tmp", nm);' not in arm:
        bad.append("TMP_AND_OLD arm: transfer line / .tmp line not chosen by xs exactly")
    return bad

def check_b481(files):
    """B481: the clock Clear row clears the footer's carry and persists (every held edit) when that moved a byte."""
    fb = body(files["pdna_gbclock.c"], "gbclock_do_clear")
    if fb is None: return ["gbclock_do_clear body not found"]
    bad = []
    if "gbc_clear_rtc_carry(" not in fb: bad.append("gbclock_do_clear does not call gbc_clear_rtc_carry(")
    if 'if (carry_changed) (void)gb_persist("gbclock clear");' not in fb: bad.append("a carry change is not persisted with gb_persist")
    if "saves_now ? PDNA_GBCLOCK_CONFIRM_CLEAR_SAVE_L1 : PDNA_GBCLOCK_CONFIRM_CLEAR_L1" not in fb \
       or "const bool saves_now = gbc_rtc_carry_pending(s) && gb_hold_live();" not in fb:
        bad.append("the Clear confirm does not say 'saves now' when the footer write will save every held edit")
    return bad

def check_b492(d):
    """B492: the Bank UNKNOWN panel says 'May have landed' only when the caller reverts. Pins the arm's ternary, the
    unconditional one-shot clear right after box_save(), the setter body, and the setters' guard and call sites."""
    bad = []
    bk, bx, mn, hd = d["pdna_bank.c"], d["pdna_box.c"], d["pdna_main.c"], d["pdna_bank.h"]
    if not re.search(r"case SF_WHERE_UNKNOWN:[^\n]*\n(?:\s*app_commit_note\(CW_KEEP\);\n)?\s*msg_wait\(PDNA_SAVE_UNKNOWN_TITLE, UI_WARN, PDNA_SAVE_UNKNOWN_L1, "
                     r"g_commit_reverts \? PDNA_GBEDIT_XS_UNKNOWN_L2 : PDNA_SAVE_UNKNOWN_L2\);", bk):
        bad.append("the Bank UNKNOWN arm does not pick the 'May have landed' line from g_commit_reverts")
    if not re.search(r"static bool banksrc_commit\(void\) \{[^\n]*\n  bool ok = box_save\(\);\n  g_commit_reverts = false;", bk):
        bad.append("banksrc_commit does not clear g_commit_reverts unconditionally on the line after box_save()")
    if "void pdna_bank_next_commit_reverts(void) { g_commit_reverts = true; }" not in bk:
        bad.append("the setter does not set g_commit_reverts")
    setter = "if (src->scope == BOXSCOPE_BANK) pdna_bank_next_commit_reverts();"
    if bx.count(setter) != 4: bad.append(f"pdna_box.c has {bx.count(setter)} setters, expected 4")
    for m in re.finditer(re.escape(setter), bx):
        if "src->commit()" not in bx[m.end():m.end() + 160]: bad.append("a pdna_box.c setter is not followed by src->commit() within 160 chars")
    ms = "if (commit) pdna_bank_next_commit_reverts();"
    if mn.count(ms) != 1: bad.append(f"pdna_main.c has {mn.count(ms)} commit setters, expected 1")
    else:
        i = mn.index(ms)
        h = mn.rfind("app_native_cell_edit(uint8_t* rec", 0, i)
        if h < 0 or i - h > 1500 or "if (!commit || !commit()) {" not in mn[i + len(ms):i + len(ms) + 160]:
            bad.append("the pdna_main.c setter is not inside app_native_cell_edit right before its commit")
    if not re.search(r"void pdna_bank_next_commit_reverts\(void\);", hd): bad.append("setter not declared in pdna_bank.h")
    return bad

def check_b504(d):
    """B504 (lane p6-ui): a card fault at the load-time re-apply (IO / VERIFY / STOPPED: nothing applied, nothing discarded) says
    "Could not read the card." and not "no longer fit"; the NOFIT pair stays for the generic arm, after it."""
    bad = []
    mn = d["pdna_main.c"]
    m = re.search(r'app_journal_offer\(uint32_t n, uint32_t avail, const char\* stop\) \{', mn)
    if not m: return ["app_journal_offer not found"]
    i = mn.index('{', m.end() - 1); dp = 0; end = None
    for j in range(i, len(mn)):
        if mn[j] == '{': dp += 1
        elif mn[j] == '}':
            dp -= 1
            if dp == 0: end = j; break
    fb = mn[i:end + 1]
    a = fb.find("k == JRN_E_IO || k == JRN_E_VERIFY || k == JRN_E_STOPPED")
    if a < 0: return ["the read-error arm (k == JRN_E_IO || k == JRN_E_VERIFY || k == JRN_E_STOPPED) is missing"]
    nx = fb.find("} else {", a)
    if "PDNA_REAPPLY_IO_L1, PDNA_REAPPLY_IO_L2" not in fb[a:nx if nx >= 0 else len(fb)]: bad.append("the read-error arm does not show PDNA_REAPPLY_IO_L1/L2")
    f = fb.find("PDNA_REAPPLY_NOFIT_L1")
    if f < 0 or f < a: bad.append("the NOFIT msg_wait is missing or comes before the read-error arm")
    if "The saved steps no longer fit" in mn: bad.append("the literal NOFIT wording is back in pdna_main.c")
    return bad

def check_b500_gap(d):
    """B500 B (lane p6-ui): the GAP state says so in History, keeps the footer hint, and the HALF A SWAP line may promise a retry."""
    bad = []
    h, bx, mn = d["pdna_hist.c"], d["pdna_box.c"], d["pdna_main.c"]
    if "gp = app_undo_gap()" not in h: bad.append("pdna_hist.c does not read gp = app_undo_gap()")
    if "gp ? PDNA_HIST_GAP_L1" not in h: bad.append("History line 1 lacks gp ? PDNA_HIST_GAP_L1")
    if "gp ? PDNA_HIST_GAP_L2" not in h: bad.append("History line 2 lacks gp ? PDNA_HIST_GAP_L2")
    if "const bool retry = (app_undo_live() || app_undo_gap()) && !app_undo_stopped();" not in bx: bad.append("HALF A SWAP retry line lacks (app_undo_live() || app_undo_gap()) && !app_undo_stopped()")
    g = body(mn, "app_undo_gap")
    if g is None or "JA_GAP" not in g: bad.append("app_undo_gap does not test JA_GAP")
    return bad

def check_b494(d):
    """B494 (lane p470-release): release-all keeps ONE rule on PC, Bank and Game Boy. Pins the commit-watch state, the 4 KEEP
    sites (B559 C1: the torn-save notice is the 4th), the STAGED note's order, the revert step, and release_box_all's begin/commit/end + guards."""
    bad = []
    mn, bk, bx = d["pdna_main.c"], d["pdna_bank.c"], d["pdna_box.c"]
    nb = body(mn, "app_commit_note")                                    # L1.1
    if nb is None or "s_cw & CW_ARMED" not in nb: bad.append("app_commit_note does not test CW_ARMED")
    eb = body(mn, "app_commit_watch_end")
    if eb is None or "s_cw = 0;" not in eb: bad.append("app_commit_watch_end does not clear s_cw")
    bb = body(mn, "app_commit_watch_begin")
    if bb is None or "s_cw = CW_ARMED;" not in bb: bad.append("app_commit_watch_begin does not arm")
    mb = body(mn, "msg_wait")
    if mb is None or not mb.lstrip("{ \n").startswith("app_commit_note(CW_PANEL);"): bad.append("msg_wait does not note CW_PANEL first")
    fb = body(mn, "app_save_finalize") or ""                            # L1.2
    ua = unknown_arm(fb) or ""
    if "app_commit_note(CW_KEEP);" not in ua: bad.append("PC UNKNOWN arm lacks CW_KEEP")
    ti = fb.find("case SF_WHERE_TARGET")
    if ti < 0 or "app_commit_note(CW_KEEP | CW_TARGET);" not in fb[ti:fb.find("default:", ti)]: bad.append("PC TARGET arm lacks CW_KEEP | CW_TARGET")
    if "CW_TARGET" in ua: bad.append("CW_TARGET in the PC UNKNOWN arm")
    fi = fb.find('"FLASH WRITE FAILED"')
    if fi < 0 or "app_commit_note(CW_KEEP);" not in fb[max(0, fi - 120):fi]: bad.append("the flash-fail branch lacks CW_KEEP")
    if fi >= 0 and "CW_TARGET" in fb[max(0, fi - 120):fi]: bad.append("CW_TARGET before the FLASH WRITE FAILED panel")
    bu = unknown_arm(body(bk, "box_save_rename_triage") or "") or ""
    if "app_commit_note(CW_KEEP);" not in bu: bad.append("Bank UNKNOWN arm lacks CW_KEEP")
    tn = body(mn.replace("__attribute__((noinline)) ", ""), "save_torn_notice") or ""   # B559: a torn save keeps the edit in RAM too
    ti2 = tn.find("msg_wait(PDNA_TORN_TITLE")
    if ti2 < 0 or "app_commit_note(CW_KEEP);" not in tn[:ti2]: bad.append("the torn-save notice lacks CW_KEEP")
    n = 0
    for f in (mn, bk, bx):
        n += f.count("app_commit_note(CW_KEEP);")
    n2 = sum(f.count("app_commit_note(CW_KEEP | CW_TARGET);") for f in (mn, bk, bx))
    if n != 4 or n2 != 1: bad.append(f"CW_KEEP at {n} sites (expected exactly 4) and CW_KEEP | CW_TARGET at {n2} (expected exactly 1)")
    for w in ("SF_WHERE_TMP_AND_OLD", "SF_WHERE_TMP_ONLY"):             # never in the revert arms
        i = fb.find("case " + w)
        if i >= 0 and "CW_KEEP" in fb[i:fb.find("break;", i)]: bad.append(f"CW_KEEP in {w}")
    cb = body(mn, "app_commit_pc") or ""                                # L1.3
    a, b, c = cb.find("app_partial_refuse()"), cb.find("xg_inject_refuse("), cb.find("app_commit_note(CW_STAGED);")
    e = cb.find("= app_commit_block(")
    if not (0 <= a < c and 0 <= b < c < e): bad.append("CW_STAGED is not between the refusals and app_commit_block")
    ub = body(mn, "app_pc_release_undone") or ""                        # L1.4
    if not re.search(r'app_step_begin\("Release undone"\);\s*app_mark_pc_dirty\(\);\s*app_step_end\(\);\s*\(void\)jrnapp_flush\(\);', ub):
        bad.append("app_pc_release_undone is not begin/mark/end/flush")
    rb = body(bx, "release_box_all") or ""                              # L1.5
    i1, i2, i3 = rb.find("app_commit_watch_begin();"), rb.find("src->commit()"), rb.find("app_commit_watch_end()")
    if not (0 <= i1 < i2 < i3): bad.append("release_box_all: begin/commit/end out of order")
    j1, j2 = rb.find('if (src->scope == BOXSCOPE_PC) app_step_name("Release all");'), rb.find("app_step_name(NULL);")
    if not (0 <= i1 < j1 < i2 < j2 < i3): bad.append('F3: release_box_all lacks app_step_name("Release all") before and app_step_name(NULL) after the commit')
    if "if (!ok && !(cw & CW_KEEP)) {" not in rb or rb.find("memcpy(recs, bak", i3) < 0: bad.append("the memcpy is not guarded by CW_KEEP")
    t = rb.find("if (cw & CW_TARGET) ok = true;")
    if not (rb.find("app_pc_release_undone();") < t < rb.find("if (!ok && (cw & CW_PANEL)) return;")): bad.append("B503: `if (cw & CW_TARGET) ok = true;` is not after the revert block and before the CW_PANEL return")
    if "else if (!(cw & CW_TARGET)) snd_save();" not in rb: bad.append("B503: the sound is not guarded by CW_TARGET")
    if "if (src->scope == BOXSCOPE_PC && (cw & CW_STAGED)) app_pc_release_undone();" not in rb: bad.append("the re-stage is not PC-scope + CW_STAGED")
    if "if (!ok && (cw & CW_PANEL)) return;" not in rb or rb.find("RELEASE FAILED") < rb.find("CW_PANEL)) return"): bad.append("the RELEASE FAILED panel is not guarded by CW_PANEL")
    sb = body(bk, "banksrc_commit") or ""                               # B501 finding 2
    if not re.search(r"if \(!meta_save\(\)\) \{[^}]*?const uint8_t cw = app_commit_watch_end\(\);\s*msg_wait\(PDNA_BANK_META_TITLE[^\n]*\n\s*if \(cw\) \{ app_commit_watch_begin\(\); app_commit_note\(cw\); \}", sb):
        bad.append("banksrc_commit: the NAMES NOT SAVED panel is not shown outside the commit watch (watch_end / msg_wait / re-begin + note)")
    return bad

def load():
    d = {f: (S / f).read_text() for f in ("pdna_main.c", "pdna_gen12.c", "pdna_bank.c", "savefile.c", "pdna_layout.h", "pdna_gbclock.c", "pdna_box.c", "pdna_bank.h", "pdna_hist.c")}
    d["gen_gbfields.py"] = (ROOT / "tools" / "gen_gbfields.py").read_text()
    return d

def main():
    files = load(); rc = 0
    checks = [("arms", check_arms), ("mounts", check_mounts), ("one f_mount", check_one_mount), ("wording", check_wording), ("fil revive", check_fil_revive), ("walk skips PENDING", check_walk_pending), ("B483 label (generator)", check_unown_label), ("B479 wording", check_b479), ("B481 clear", check_b481), ("B492 wording", check_b492), ("B494 release", check_b494), ("B504 read-error panel", check_b504), ("B500 gap state", check_b500_gap)]
    for name, fn in checks:
        b = fn(files)
        print(f"{name}: {'ok' if not b else 'FAIL ' + '; '.join(b)}")
        rc |= bool(b)
    muts = [
        ("arms", "gb_persist UNKNOWN arm: no rollback for transfers", "pdna_gen12.c", "      if (xs) gb_rollback();", ""),   # 6 spaces: gb_persist_ex's own arm, not the torn helper's
        ("arms", "helper misses xferdown", "pdna_gen12.c", 'strcmp(tag, "xferdown") == 0 || ', ""),
        ("arms", "a new transfer tag not covered", "pdna_gen12.c", 'gb_persist_ex("xferup", &maybe_on_card);', 'gb_persist_ex("xferupx", &maybe_on_card);'),
        ("arms", "main UNKNOWN arm dropped", "pdna_main.c", "case SF_WHERE_UNKNOWN:", "case 77:"),
        ("arms", "bank UNKNOWN arm shows LOST", "pdna_bank.c", "case SF_WHERE_UNKNOWN:", "case SF_WHERE_UNKNOWN: /* LOST */ msg_wait(PDNA_BANKSAVE_LOST_TITLE);"),
        ("mounts", "first mount site unregistered", "pdna_main.c", "      sf_set_volume(&fs);                                       /* P8 D3", "      /* P8 D3"),
        ("mounts", "second mount site unregistered", "pdna_main.c", "  sf_set_volume(&fs);     /* P8 D3", "  /* P8 D3"),
        ("one f_mount", "a second f_mount in savefile.c", "savefile.c", "static bool sf_remount(void) {", "static bool sf_remount(void) {\n  f_mount(0, \"\", 0);"),
        ("fil revive", "the Bank visit no longer revives the FIL", "pdna_gen12.c", "(void)sf_fil_revive(", "(void)("),
        ("fil revive", "revive without the validity test", "savefile.c", "obj.id == f->obj.fs->id", "1"),
        ("walk skips PENDING", "a PENDING entry drives a release", "pdna_main.c", " || e2.state == XR_STATE_PENDING) continue;", ") continue;"),
        ("wording", "old wording", "savefile.c", "rename unconfirmed; copy is in .bak or .baktmp", "rename failed; verified copy kept in"),
        ("B483 label (generator)", "old Unown label back", "gen_gbfields.py", '"Unown flag (no effect)"', '"Unown in the Ruins"'),
        ("B479 wording", "old transfer wording back", "pdna_layout.h", '"May have landed. Reopen to check."', '"Transfer undone; check later."'),
        ("B479 wording", "xs switch off", "pdna_gen12.c", "xs ? PDNA_GBEDIT_XS_TMPANDOLD_L1", "false ? PDNA_GBEDIT_XS_TMPANDOLD_L1"),
        ("B481 clear", "carry change routed to the held commit", "pdna_gbclock.c", 'if (carry_changed) (void)gb_persist("gbclock clear");', 'if (carry_changed) (void)gb_hold_commit("gbclock clear");'),
        ("B481 clear", "carry persist unconditional", "pdna_gbclock.c", 'if (carry_changed) (void)gb_persist("gbclock clear");', '(void)gb_persist("gbclock clear");'),
        ("B481 clear", "confirm text switch off", "pdna_gbclock.c", "saves_now ? PDNA_GBCLOCK_CONFIRM_CLEAR_SAVE_L1", "false ? PDNA_GBCLOCK_CONFIRM_CLEAR_SAVE_L1"),
        ("B481 clear", "saves_now ignores the hold", "pdna_gbclock.c", "gbc_rtc_carry_pending(s) && gb_hold_live()", "gbc_rtc_carry_pending(s)"),
        ("B479 wording", "xs inverted", "pdna_gen12.c", "UI_WARN, xs ? PDNA_GBEDIT_XS_TMPANDOLD_L1", "UI_WARN, !xs ? PDNA_GBEDIT_XS_TMPANDOLD_L1"),
        ("B492 wording", "ternary off", "pdna_bank.c", "g_commit_reverts ? PDNA_GBEDIT_XS_UNKNOWN_L2", "false ? PDNA_GBEDIT_XS_UNKNOWN_L2"),
        ("B492 wording", "setter dropped in drop_held_up", "pdna_box.c", "if (src->scope == BOXSCOPE_BANK) pdna_bank_next_commit_reverts();\n  bool ok = src->commit();                                 /* verified bank box_save */", "bool ok = src->commit();                                 /* verified bank box_save */"),
        ("B492 wording", "clear dropped in banksrc_commit", "pdna_bank.c", "  g_commit_reverts = false;", ""),
        ("B492 wording", "ternary strings swapped", "pdna_bank.c", "g_commit_reverts ? PDNA_GBEDIT_XS_UNKNOWN_L2 : PDNA_SAVE_UNKNOWN_L2", "g_commit_reverts ? PDNA_SAVE_UNKNOWN_L2 : PDNA_GBEDIT_XS_UNKNOWN_L2"),
        ("B492 wording", "BANK-scope guard dropped at one site", "pdna_box.c", "if (src->scope == BOXSCOPE_BANK) pdna_bank_next_commit_reverts();", "pdna_bank_next_commit_reverts();"),
        ("B492 wording", "condition inverted", "pdna_bank.c", "g_commit_reverts ? PDNA_GBEDIT", "!g_commit_reverts ? PDNA_GBEDIT"),
        ("B492 wording", "clear only on success", "pdna_bank.c", "  g_commit_reverts = false;", "  if (ok) g_commit_reverts = false;"),
        ("B492 wording", "setter body empty", "pdna_bank.c", "{ g_commit_reverts = true; }", "{ }"),
        ("B492 wording", "main setter dropped", "pdna_main.c", "  if (commit) pdna_bank_next_commit_reverts();\n", ""),
        ("B494 release", "note without the ARMED test", "pdna_main.c", "if (s_cw & CW_ARMED) s_cw |= b;", "s_cw |= b;"),
        ("B494 release", "watch_end without the clear", "pdna_main.c", "uint8_t v = s_cw; s_cw = 0; return v;", "uint8_t v = s_cw; return v;"),
        ("B494 release", "msg_wait stops noting the panel", "pdna_main.c", "  app_commit_note(CW_PANEL);\n  gbglove_dialog_hide();", "  gbglove_dialog_hide();"),
        ("B494 release", "KEEP added to TMP_AND_OLD", "pdna_main.c", '        siprintf(l1, "Edit is in %.28s.tmp", nm);\n        msg_wait("NOT SAVED"', '        siprintf(l1, "Edit is in %.28s.tmp", nm); app_commit_note(CW_KEEP);\n        msg_wait("NOT SAVED"'),
        ("B494 release", "KEEP dropped from PC UNKNOWN", "pdna_main.c", "        app_commit_note(CW_KEEP);\n        msg_wait(PDNA_SAVE_UNKNOWN_TITLE", "        msg_wait(PDNA_SAVE_UNKNOWN_TITLE"),
        ("B494 release", "KEEP dropped from Bank UNKNOWN", "pdna_bank.c", "        app_commit_note(CW_KEEP);\n", ""),
        ("B494 release", "KEEP dropped from the torn-save notice", "pdna_main.c", "  app_commit_note(CW_KEEP);\n  msg_wait(PDNA_TORN_TITLE", "  msg_wait(PDNA_TORN_TITLE"),
        ("B494 release", "KEEP dropped from flash fail", "pdna_main.c", "    app_commit_note(CW_KEEP);\n    msg_wait(\"FLASH WRITE FAILED\"", "    msg_wait(\"FLASH WRITE FAILED\""),
        ("B494 release", "STAGED note above the refusals", "pdna_main.c", "  app_commit_note(CW_STAGED);\n  bool ok = app_commit_block(", "  bool ok = app_commit_block("),
        ("B494 release", "re-stage dropped", "pdna_box.c", "if (src->scope == BOXSCOPE_PC && (cw & CW_STAGED)) app_pc_release_undone();", ""),
        ("B494 release", "CW_PANEL guard dropped", "pdna_box.c", "  if (!ok && (cw & CW_PANEL)) return;", ""),
        ("B494 release", "Release all label dropped", "pdna_box.c", '  if (src->scope == BOXSCOPE_PC) app_step_name("Release all");', ""),
        ("B494 release", "memcpy unguarded", "pdna_box.c", "if (!ok && !(cw & CW_KEEP)) {", "if (!ok) {"),
        ("B494 release", "revert step without the flush", "pdna_main.c", "  app_step_end();\n  (void)jrnapp_flush();\n}\n\n/* ---- borrowed", "  app_step_end();\n}\n\n/* ---- borrowed"),
        ("B494 release", "watch begun after the commit", "pdna_box.c", "  app_commit_watch_begin();                           /* B494: one rule for PC, Bank and Game Boy */\n  if (src->scope == BOXSCOPE_PC) app_step_name(\"Release all\");", "  if (src->scope == BOXSCOPE_PC) app_step_name(\"Release all\");\n  app_commit_watch_begin();"),
        ("B494 release", "meta panel back inside the watch", "pdna_bank.c", "    const uint8_t cw = app_commit_watch_end();\n    msg_wait(PDNA_BANK_META_TITLE, UI_WARN, PDNA_BANK_META_L1, PDNA_BANK_META_L2);\n    if (cw) { app_commit_watch_begin(); app_commit_note(cw); }", "    msg_wait(PDNA_BANK_META_TITLE, UI_WARN, PDNA_BANK_META_L1, PDNA_BANK_META_L2);"),
        ("B494 release", "meta panel shown but watch never re-armed", "pdna_bank.c", " if (cw) { app_commit_watch_begin(); app_commit_note(cw); }", ""),
        ("B479 wording", "siprintf guard inverted", "pdna_gen12.c", 'if (!xs) siprintf(l1, "Edit is in', 'if (xs) siprintf(l1, "Edit is in'),
        ("B504 read-error panel", "arm deleted", "pdna_main.c", "    } else if (k == JRN_E_IO || k == JRN_E_VERIFY || k == JRN_E_STOPPED) {", "    } else if (0) {"),
        ("B504 read-error panel", "IO -> DIVERGED", "pdna_main.c", "k == JRN_E_IO || k == JRN_E_VERIFY", "k == JRN_E_DIVERGED || k == JRN_E_VERIFY"),
        ("B504 read-error panel", "STOPPED dropped", "pdna_main.c", " || k == JRN_E_STOPPED) {   /* B504", ") {   /* B504"),
        ("B504 read-error panel", "arm strings back to NOFIT", "pdna_main.c", "PDNA_REAPPLY_IO_L1, PDNA_REAPPLY_IO_L2", "PDNA_REAPPLY_NOFIT_L1, PDNA_REAPPLY_NOFIT_L2"),
        ("B494 release", "CW_TARGET added to the UNKNOWN note", "pdna_main.c", "        app_commit_note(CW_KEEP);\n        msg_wait(PDNA_SAVE_UNKNOWN_TITLE", "        app_commit_note(CW_KEEP | CW_TARGET);\n        msg_wait(PDNA_SAVE_UNKNOWN_TITLE"),
        ("B494 release", "CW_TARGET added to the flash-fail note", "pdna_main.c", "    app_commit_note(CW_KEEP);\n    msg_wait(\"FLASH WRITE FAILED\"", "    app_commit_note(CW_KEEP | CW_TARGET);\n    msg_wait(\"FLASH WRITE FAILED\""),
        ("B494 release", "TARGET note back to plain KEEP", "pdna_main.c", "app_commit_note(CW_KEEP | CW_TARGET);", "app_commit_note(CW_KEEP);"),
        ("B494 release", "ok = true above the revert block", "pdna_box.c", "  if (!ok && !(cw & CW_KEEP)) {", "  if (cw & CW_TARGET) ok = true;\n  if (!ok && !(cw & CW_KEEP)) {"),
        ("B494 release", "sound guard back to else snd_save", "pdna_box.c", "else if (!(cw & CW_TARGET)) snd_save();", "else snd_save();"),
        ("B500 gap state", "gap line 1 removed", "pdna_hist.c", "gp ? PDNA_HIST_GAP_L1 : ", ""),
        ("B500 gap state", "retry OR dropped at HALF A SWAP", "pdna_box.c", "const bool retry = (app_undo_live() || app_undo_gap())", "const bool retry = app_undo_live()"),
        ("B500 gap state", "JA_GAP -> JA_OK", "pdna_main.c", "bool app_undo_gap(void) { return app_can_edit() && jrnapp_state(&g_rec) == JA_GAP;", "bool app_undo_gap(void) { return app_can_edit() && jrnapp_state(&g_rec) == JA_OK;"),
    ]
    fnmap = dict(checks)
    for chk, label, f, old, new in muts:
        m = dict(files)
        if old not in m[f]:
            print(f"MUTANT {label}: anchor missing"); rc = 1; continue
        m[f] = m[f].replace(old, new, 1)
        red = bool(fnmap[chk](m))
        print(f"mutant {label}: {'RED' if red else 'SURVIVED'}")
        rc |= (not red)
    print("host_p8_where_sites_test:", "ok" if not rc else "FAIL")
    return rc
sys.exit(main())

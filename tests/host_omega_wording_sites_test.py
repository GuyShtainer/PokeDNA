#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_omega_wording_sites_test.py -- P470 LOCK / 540 #153: the refusal WORDING follows the GUARD at every site.

  W1  every `!cart_writable()` refusal (4 sites: the backups modal sel 0/1 and Delete, history clear, clear backups)
      shows the ONE macro PDNA_OMEGA_NEEDS_WHY -- the cart is the only possible reason -- and never app_readonly_why()
  W2  app_readonly_why() / app_readonly_footer() name ours_rejected, counter_parity, counter_tie, game_loads_other IN
      THAT ORDER, then the hack ROM, then the Omega macro
  W3  save_slot_warn() has a dialog branch for counter_parity and for counter_tie, before the damaged-copy branches
  W4  fuse_write_screen's app_can_edit() refusal goes through app_readonly_two_lines(), no literal Omega text
  W5  the Settings art row (guard: art_omega_ok == the cart, NOT app_can_edit) keeps its "Needs EZ-Flash Omega DE" line
      -- the guard there is only the flashcart, so a save-damage reason would be a lie
  W6  gen3_save.c: the parity term, the tie flag and the zero-tail loop exist

Every pin is shown RED on a mutant of the real source.   python3 tests/host_omega_wording_sites_test.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t, name):
    m = re.search(r"\b" + re.escape(name) + r"\s*\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(t) and d:
        d += {"{": 1, "}": -1}.get(t[i], 0)
        i += 1
    return t[m.start():i]


def order(b, *needles):
    pos = [b.find(n) for n in needles]
    return all(p >= 0 for p in pos) and pos == sorted(pos)


def checks(main, gen3, gen12):
    m, g, g12 = strip_comments(main), strip_comments(gen3), strip_comments(gen12)
    out = {}
    # W1: each !cart_writable() guard that opens a refusal is followed (<= 160 chars) by msg_wait(..., PDNA_OMEGA_NEEDS_WHY
    guards = [x.start() for x in re.finditer(r"!cart_writable\(\)\)\s*(\{\s*snd_deny\(\);|\{\s*\n\s*snd_deny\(\);)", m)]
    good = [p for p in guards if re.match(r"[^;]*;\s*msg_wait\(\"READ-ONLY\", UI_WARN, PDNA_OMEGA_NEEDS_WHY, 0\);",
                                          m[p:p + 200].split("{", 1)[1] if "{" in m[p:p + 200] else "")]
    out["W1 four cart_writable() refusals share PDNA_OMEGA_NEEDS_WHY"] = (
        len(guards) == 4 and len(good) == 4 and "Needs EZ-Flash Omega." not in m)
    why, foot = body(m, "app_readonly_why"), body(m, "app_readonly_footer")
    out["W2 why: rejected, parity, tie, loads_other, hack, Omega macro"] = order(
        why, "ours_rejected", "counter_parity", "counter_tie", "game_loads_other", "PDNA_ROMHACK_WHY", "PDNA_OMEGA_NEEDS_WHY")
    out["W2 footer: rejected, parity, tie, loads_other, hack"] = order(
        foot, "ours_rejected", "PDNA_PARITY_FOOT", "PDNA_TIE_FOOT", "game_loads_other", "ROM hack: locked")
    warn = body(m, "save_slot_warn")
    out["W3 dialog: mismatch, parity, tie, damaged"] = order(
        warn, "if (g_vinfo.ours_rejected)", "PDNA_PARITY_TITLE", "PDNA_TIE_TITLE", "else if (g_vinfo.game_loads_other)", "DAMAGED SAVE")
    fuse = body(m, "fuse_write_screen")
    out["W4 fuse refusal uses app_readonly_two_lines, no literal"] = (
        re.search(r"if \(!app_can_edit\(\)\) \{[^}]*app_readonly_two_lines\(&w1, &w2\);\s*fuse_msg\(UI_DIM, w1, w2, 0\);\s*return;", fuse) is not None
        and "Needs EZ-Flash Omega DE" not in fuse)
    out["W5 art row keeps its Omega DE line behind art_omega_ok"] = (
        "bool art_omega_ok = (active_flashcart == EZ_FLASH_OMEGA);" in m and "bool art_selectable = s_iconrom.ok && art_omega_ok;" in m
        and re.search(r"\? \"Register your game ROM first\" : \"Needs EZ-Flash Omega DE\"", m) is not None)
    two = body(m, "app_readonly_two_lines")
    out["W4b two-lines helper: loads_other / hack -> why(), else the Omega DE pair"] = (
        "app_readonly_why()" in two and "PDNA_OMEGA_NEEDS_DE" in two and "PDNA_OMEGA_EVERDRIVE" in two and "game_loads_other" in two)
    out["W6 gen3: parity term, tie flag, zero-tail loop"] = (
        re.search(r"counter_parity\s*=\s*ours_len\s*&&\s*\(\(ll & 1u\) != \(uint32_t\)slot\)", g) is not None
        and re.search(r"counter_tie\s*=\s*other_ok && ours_ok && lo == ls", g) is not None
        and re.search(r"if \(strict && \(id == 0 \|\| id == 4 \|\| id == 13\)\)\s*\{[^}]*3884u[^}]*3848u[^}]*2000u[^}]*if \(sec\[t\] != 0\) return false;", g, re.S) is not None)
    # W7 (D-3): the 3 GB-lift refusal sites say the true reason through gb_lift_ro_why(); the helper puts a locked save first.
    helper = body(g12, "gb_lift_ro_why")
    out["W7 gb lift: 3 sites use gb_lift_ro_why, locked save first, no bare Omega fallback"] = (
        g12.count("gb_lift_ro_why()") == 3 and order(helper, "app_save_locked()", "PDNA_GB_LIFT_WHY_SAVE", "app_rom_hack_active()", "PDNA_GB_LIFT_WHY_OMEGA")
        and g12.count("PDNA_GB_LIFT_WHY_OMEGA") == 1
        and "bool app_save_locked(void) { return g_vinfo.valid && g_vinfo.game_loads_other; }" in m)
    # W8 (D-1 + fix2): once g_game is known, the exact per-game sizes (RS 2192/3136, FRLG 3876/3816, Emerald 3884/3848) lock the slot;
    # the mapping lives in ONE pure helper (gen3_exact_ok_for, tested through real detection in zs354) and pdna_main only calls it.
    elk = body(m, "exact_lock_check")
    exf = body(g, "gen3_exact_ok_for")
    out["W8 exact per-game sector lock after g_game"] = (
        re.search(r"g_game = g_frlg[^;]*;[^{]*exact_lock_check\(sz\);", m, re.S) is not None
        and re.search(r"if \(gen3_exact_ok_for\(g_save, sz, g_vinfo\.slot, g_frlg, \(int\)g_vinfo\.version_guess, tie, g_sb1, g_sb2\)\) return;"
                      r"[^}]*ours_rejected = true; g_vinfo\.game_loads_other = true;[^}]*if \(!g_vinfo\.damaged_fallback\) save_slot_warn\(\);", elk, re.S) is not None
        and "g_vinfo.bases_em == g_vinfo.bases_rs" in elk
        and re.search(r"if \(frlg && sb2 != NULL && rd32\(sb2 \+ SB2_OFF_ENCRYPT_KEY\) == 1u\) return gen3_slot_exact_ok\(save, size, slot, 3876u, 3816u\);"
                      r"\s*if \(version_guess == \(int\)G3_VER_RS\) return gen3_slot_exact_ok\(save, size, slot, 2192u, 3136u\);"
                      r"\s*if \(bases_tie\) return gen3_weak_em_exact_ok\(save, size, slot, sb1, sb2\);"
                      r"\s*return gen3_slot_exact_ok\(save, size, slot, 3884u, 3848u\);", exf) is not None)
    return out


def main():
    main_t = (ROOT / "source/pdna_main.c").read_text()
    gen3_t = (ROOT / "source/gen3_save.c").read_text()
    gen12_t = (ROOT / "source/pdna_gen12.c").read_text()
    bad = 0
    base = checks(main_t, gen3_t, gen12_t)
    for k, v in base.items():
        print(("  ok   " if v else "  FAIL ") + k)
        bad += 0 if v else 1

    def mutant(label, which, old, new, expect):
        nonlocal bad
        src = {"main": main_t, "gen3": gen3_t, "gen12": gen12_t}[which]
        if old not in src:
            print("  FAIL mutant %s: anchor text not found" % label); bad += 1; return
        mm = src.replace(old, new, 1)
        r = checks(mm if which == "main" else main_t, mm if which == "gen3" else gen3_t, mm if which == "gen12" else gen12_t)
        red = [k for k, v in r.items() if not v]
        hit = any(k.startswith(expect) for k in red)
        print(("  ok   " if hit else "  FAIL ") + "mutant %s -> %s RED (red: %s)" % (label, expect, [k[:2] for k in red]))
        bad += 0 if hit else 1

    mutant("a cart_writable() site routed to app_readonly_why", "main",
           "if (!cart_writable()) { snd_deny(); msg_wait(\"READ-ONLY\", UI_WARN, PDNA_OMEGA_NEEDS_WHY, 0); continue; }\n        if (!app_history_bound())",
           "if (!cart_writable()) { snd_deny(); msg_wait(\"READ-ONLY\", UI_WARN, app_readonly_why(), 0); continue; }\n        if (!app_history_bound())", "W1")
    mutant("a literal Omega string back at a cart_writable() site", "main",
           "msg_wait(\"READ-ONLY\", UI_WARN, PDNA_OMEGA_NEEDS_WHY, 0); continue; }\n        if (!app_history_bound())",
           "msg_wait(\"READ-ONLY\", UI_WARN, \"Needs EZ-Flash Omega.\", 0); continue; }\n        if (!app_history_bound())", "W1")
    mutant("parity reason dropped from the why", "main", "  if (g_vinfo.valid && g_vinfo.counter_parity) return PDNA_PARITY_WHY;", "", "W2 why")
    mutant("tie footer dropped", "main", "  if (g_vinfo.valid && g_vinfo.counter_tie) return PDNA_TIE_FOOT;", "", "W2 footer")
    mutant("tie dialog dropped", "main", "      msg_wait(PDNA_TIE_TITLE, UI_WARN, PDNA_TIE_L1, PDNA_TIE_L2);", "      (void)0;", "W3")
    mutant("fuse refusal back to the literal", "main", "app_readonly_two_lines(&w1, &w2); fuse_msg(UI_DIM, w1, w2, 0);",
           "fuse_msg(UI_DIM, \"Needs EZ-Flash Omega DE.\", \"(EverDrive stays read-only)\", 0);", "W4")
    mutant("art row wording routed to app_readonly_why", "main", "!s_iconrom.ok ? \"Register your game ROM first\" : \"Needs EZ-Flash Omega DE\"",
           "!s_iconrom.ok ? \"Register your game ROM first\" : app_readonly_why()", "W5")
    mutant("parity term dropped", "gen3", "counter_parity = ours_len && ((ll & 1u) != (uint32_t)slot);", "counter_parity = false;", "W6")
    mutant("zero-tail check dropped", "gen3", "if (sec[t] != 0) return false;", "if (sec[t] != 0) continue;", "W6")
    mutant("a GB-lift site back to the bare Omega fallback", "gen12", "    return gb_lift_ro_why();\n  GbsStatus", "    return app_rom_hack_active() ? PDNA_ROMHACK_NOTE : PDNA_GB_LIFT_WHY_OMEGA;\n  GbsStatus", "W7")
    mutant("locked-save term dropped from the helper", "gen12", "app_save_locked() ? PDNA_GB_LIFT_WHY_SAVE : ", "", "W7")
    mutant("RS id-4 size wrong in the exact lock", "gen3", "(int)G3_VER_RS) return gen3_slot_exact_ok(save, size, slot, 2192u, 3136u);", "(int)G3_VER_RS) return gen3_slot_exact_ok(save, size, slot, 2192u, 3848u);", "W8")
    mutant("exact lock call dropped", "main", "if (gen3_exact_ok_for(g_save, sz, g_vinfo.slot, g_frlg, (int)g_vinfo.version_guess, tie, g_sb1, g_sb2)) return;", "return;", "W8")
    mutant("tied-bases weak-Emerald step dropped", "gen3", "  if (bases_tie) return gen3_weak_em_exact_ok(save, size, slot, sb1, sb2);\n", "", "W8")
    print("host_omega_wording_sites_test: %s" % ("all pins hold, every mutant red" if not bad else "%d FAILED" % bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p8g_sites_test.py -- pins for P8 lane G (B456 + B457), pure text, no build. Each check runs on the real source
(must pass) and on in-memory mutants (must go RED).
  B456: the "Recorded steps found" re-apply panel's footer is the B action its body names ("B = discard them." ->
        footer "B = discard"), fits the panel (8 px glyphs, 184 px inside the frame), and is the string app_journal_offer
        hands to app_confirm_b; the plain app_confirm keeps "B = no".
  B457: app_journal_rest (the rest point every screen return and the exit reach) drains the ROM handle's pending
        reopen/retry line via app_iconrom_log_drain, and the drain is NOT called from the read path
        (iconrom_fatfs_read runs inside the SD transfer: OS-mode rule)."""
import re, sys, pathlib
S = pathlib.Path(__file__).resolve().parent.parent / "source"

def body(src, name):
    m = re.search(r'^(?:static\s+)?(?:inline\s+)?(?:__attribute__\(\([^)]*\)\)\s+)?(?:bool|void|int)\b[^\n;]*?\b' + re.escape(name) + r'\([^;{]*\)\s*\{', src, re.M)
    if not m: return None
    i = src.index('{', m.end() - 1); d = 0
    for j in range(i, len(src)):
        if src[j] == '{': d += 1
        elif src[j] == '}':
            d -= 1
            if d == 0: return src[i:j + 1]
    return None

def check_footer(f):
    bad = []; m = f["pdna_main.c"]; lay = f["pdna_layout.h"]
    d = re.search(r'#define PDNA_JRN_OFFER_B_FOOT\s+"([^"]*)"', lay)
    if not d: return ["PDNA_JRN_OFFER_B_FOOT missing"]
    foot = d.group(1)
    ob = body(m, "app_journal_offer")
    if ob is None: return ["app_journal_offer not found"]
    bm = re.search(r'recorded step%s not in this save - re-apply\? (B = [a-z ]+)\.', ob)
    if not bm: return ["offer body no longer names B's action"]
    if not bm.group(1).startswith(foot) or foot == "B = no": bad.append(f"footer {foot!r} does not match body {bm.group(1)!r}")
    if len(foot) * 8 > 184: bad.append("footer wider than the panel's 184 px")
    if "app_confirm_discard(\"Recorded steps found\", l1)" not in ob: bad.append("the re-apply panel does not pass the footer")
    cb = body(m, "app_confirm_b")
    if cb is None or "ui_text(28, 106, UI_DIM, b_line)" not in cb: bad.append("app_confirm_b does not draw b_line")
    db = body(m, "app_confirm_discard")
    if db is None or "app_confirm_b(title, l1, PDNA_JRN_OFFER_B_FOOT)" not in db: bad.append("app_confirm_discard does not pass the footer")
    pb = body(m, "app_confirm")
    if pb is None or '"B = no"' not in pb: bad.append("plain app_confirm lost B = no")
    return bad

def check_drain(f):
    bad = []; m = f["pdna_main.c"]
    rb = body(m, "app_journal_rest")
    if rb is None or "app_iconrom_log_drain();" not in rb: bad.append("app_journal_rest does not drain the ROM handle's line")
    fb = body(m, "iconrom_fatfs_read")
    if fb is None or "app_iconrom_log_drain" in fb: bad.append("the drain runs inside the SD read path")
    db = body(m, "app_iconrom_log_drain")
    if db is None or "rom: reopen after card re-mount" not in db: bad.append("drain lost the reopen line")
    return bad

def main():
    f = {n: (S / n).read_text() for n in ("pdna_main.c", "pdna_layout.h")}
    rc = 0
    checks = [("footer", check_footer), ("drain", check_drain)]
    for name, fn in checks:
        b = fn(f); print(f"{name}: {'ok' if not b else 'FAIL ' + '; '.join(b)}"); rc |= bool(b)
    muts = [
        ("footer", "footer back to B = no", "pdna_layout.h", '"B = discard"', '"B = no"'),
        ("footer", "footer says a different action", "pdna_layout.h", '"B = discard"', '"B = keep"'),
        ("footer", "footer too wide", "pdna_layout.h", '"B = discard"', '"B = discard them all now ok"'),
        ("footer", "discard helper drops the footer arg", "pdna_main.c", 'l1, PDNA_JRN_OFFER_B_FOOT); }', 'l1, "B = no"); }'),
        ("footer", "panel calls the plain confirm", "pdna_main.c", 'app_confirm_discard("Recorded steps found", l1)', 'app_confirm("Recorded steps found", l1)'),
        ("footer", "plain confirm loses B = no", "pdna_main.c", 'return app_confirm_b(title, l1, "B = no");', 'return app_confirm_b(title, l1, "B");'),
        ("drain", "rest point no longer drains", "pdna_main.c", "  app_iconrom_log_drain();                      /* B457", "  /* B457"),
        ("drain", "drain moved into the read path", "pdna_main.c", "  rmbl_pause();\n  bool ok = rom_fil_read(&s_iconrom_fil", "  app_iconrom_log_drain();\n  rmbl_pause();\n  bool ok = rom_fil_read(&s_iconrom_fil"),
    ]
    fm = dict(checks)
    for chk, label, fn, old, new in muts:
        m = dict(f)
        if old not in m[fn]: print(f"MUTANT {label}: anchor missing"); rc = 1; continue
        m[fn] = m[fn].replace(old, new, 1)
        red = bool(fm[chk](m)); print(f"mutant {label}: {'RED' if red else 'SURVIVED'}"); rc |= (not red)
    print("host_p8g_sites_test:", "ok" if not rc else "FAIL")
    return rc
sys.exit(main())

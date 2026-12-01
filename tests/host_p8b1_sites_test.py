#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_p8b1_sites_test.py -- P8 lane B1 structural pins (pure text). Each pin is checked on the real
source and then on an in-memory MUTANT; a pin green on its mutant is a defect.

4350/D3: iconrom_fatfs_read goes through rom_fil_read with a reopen fn, both open sites reset the
retry counter, the reopen key is set at the loop site; every long-lived FIL is listed and handled
(s_iconrom_fil, s_ic_fil in icon_store.c, s_rf in pdna_map.c).
4440: both discard paths log on success."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
fails = []


def rd(n):
    return (ROOT / "source" / n).read_text(encoding="utf-8")


def body(t, name):
    for m in re.finditer(r"^[^\n;]*\b" + re.escape(name) + r"\([^;{]*\)\s*\{", t, re.M):
        i = m.end(); d = 1
        while i < len(t) and d:
            d += (t[i] == "{") - (t[i] == "}"); i += 1
        return t[m.start():i]
    return ""


def pin(name, text, pred, mutate):
    if not pred(text):
        fails.append("RED on real source: " + name)
    m = mutate(text)
    if m == text:
        fails.append("mutant is a no-op: " + name)
    elif pred(m):
        fails.append("pin stays GREEN on its mutant: " + name)


main = rd("pdna_main.c")
frd = body(main, "iconrom_fatfs_read")
pin("iconrom_fatfs_read calls rom_fil_read with a reopen fn",
    main, lambda t: "rom_fil_read(&s_iconrom_fil" in body(t, "iconrom_fatfs_read") and "log_line" not in body(t, "iconrom_fatfs_read") and "iconrom_reopen" in body(t, "iconrom_fatfs_read"),
    lambda t: t.replace("rom_fil_read(&s_iconrom_fil", "romfil_gone(&s_iconrom_fil", 1))
pin("iconrom_fatfs_read keeps the rmbl_pause bracket",
    main, lambda t: "rmbl_pause();" in body(t, "iconrom_fatfs_read") and "rmbl_resume();" in body(t, "iconrom_fatfs_read"),
    lambda t: t.replace("rmbl_pause();", "", 1) if False else re.sub(r"(static bool iconrom_fatfs_read[^{]*\{.*?)rmbl_pause\(\);", r"\1", t, count=1, flags=re.S))
pin("iconrom_reopen re-arms fastseek and is keyed on the slot's app_rom_path",
    main, lambda t: "app_rom_path((PkGame)(s_iconrom_game - 1))" in body(t, "iconrom_reopen") and "fastseek_arm(&s_iconrom_fil" in body(t, "iconrom_reopen"),
    lambda t: t.replace("fastseek_arm(&s_iconrom_fil, s_iconrom_clmt, sizeof s_iconrom_clmt / sizeof s_iconrom_clmt[0], \"rom\");\n  return true;", "return true;", 1))
pin("both open sites reset the retry counter (exactly 2)",
    main, lambda t: len(re.findall(r"iconrom_open_note\(", t)) == 3 and "s_iconrom_derr = 0;" in body(t, "iconrom_open_note"),
    lambda t: t.replace("iconrom_open_note(0);", "", 1))
pin("the loop open site keys the reopen on order[i]",
    main, lambda t: "iconrom_open_note((int)order[i] + 1);" in t,
    lambda t: t.replace("iconrom_open_note((int)order[i] + 1);", "", 1))

pin("the art events are drained in the browser loop (log_line stays off the gated chain)",
    main, lambda t: "app_iconrom_log_drain();" in t[t.index("for (;;) {\n    char path[PATH_MAX];"):] and "log_line" not in open(str(ROOT/"source"/"rom_fil_read.c")).read(),
    lambda t: (lambda k: t[:k] + t[k:].replace("app_iconrom_log_drain();", "", 1))(t.index("for (;;) {\n    char path[PATH_MAX];")))   # P8-G: the loop's own call (app_journal_rest now has one too, earlier in the file)

# ---- every long-lived read-only FIL is accounted for (D3 risk 4: a new one must join this list) ----
ic = rd("icon_store.c")
pin("icon_store.c: cache_fill_rows reopens a stale s_ic_fil without counting it in ICON_REOPEN_MAX",
    ic, lambda t: "romfil_stale(&s_ic_fil)" in body(t, "cache_fill_rows") and "re-mount" in body(t, "cache_fill_rows"),
    lambda t: t.replace("romfil_stale(&s_ic_fil)", "0", 1))

mp = rd("pdna_map.c")
# s_rf lives only inside one map visit: every open is paired with a close before the visit returns, so a
# re-mount cannot find it held. Pin the pairing (opens vs closes) and that no save path sits inside.
opens = len(re.findall(r"f_open\(&s_rf\.f", mp))
closes = len(re.findall(r"f_close\(&s_rf\.f\)", mp))
if opens != 1 or closes < 3:
    fails.append("pdna_map.c s_rf open/close shape moved: opens=%d closes=%d (a long-lived s_rf needs the stale reopen)" % (opens, closes))
if re.search(r"s_rf[^;]*\b(sf_write_verified|app_save_finalize|sf_remount)\b", mp):
    fails.append("pdna_map.c: s_rf now sits beside a save path")
pin("pdna_map.c: the visit's exit closes s_rf (the held handle never outlives a visit)",
    mp, lambda t: len(re.findall(r"if \(s_rf\.open\) \{ rmbl_pause\(\); f_close\(&s_rf\.f\); rmbl_resume\(\); s_rf\.open = false; \}", t)) >= 1,
    lambda t: t.replace("if (s_rf.open) { rmbl_pause(); f_close(&s_rf.f); rmbl_resume(); s_rf.open = false; }", ""))

# ---- 4440 ----
pin("app_discard_staged logs success",
    main, lambda t: "discard: card re-read" in body(t, "app_discard_staged"),
    lambda t: t.replace("discard: card re-read", "x", 1))
g12 = rd("pdna_gen12.c")
pin("gb_discard_staged logs success",
    g12, lambda t: "gb exit: discarded, card re-read" in body(t, "gb_discard_staged"),
    lambda t: t.replace("gb exit: discarded, card re-read", "x", 1))

if fails:
    print("host_p8b1_sites_test FAILED:")
    for f in fails:
        print("  " + f)
    sys.exit(1)
print("host_p8b1_sites_test: all pins green on source and red on mutants")

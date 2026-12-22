#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B559 C1: where the second-copy save is called from. The writer itself is tested by its own host suites; this pins the ORDER in
the two save functions (pdna_main.c app_save_finalize, pdna_gen12.c gb_persist_ex), the two discards and app_second_begin.
C2 (the J pins): the open path (view_save, second_open_check and its two helpers), the read-only copy folder and the clear row.
Source pins: each is checked on the real text and then on a mutated copy, which must FAIL it."""
import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402,F401
import re
import sys
from pathlib import Path

S = Path(__file__).resolve().parent.parent / "source"


def strip_comments(t):
    return re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'',
                  lambda m: m.group(0) if m.group(0)[0] in "\"'" else " ", t, flags=re.S)


# a definition's head: the return type on the same line or the one above, with or without __attribute__((noinline))
DEF = r"^(?:[A-Za-z][^\n;{(=]*?(?:__attribute__\(\(\w+\)\)[^\n;{(=]*?)?\s+)?\b"
TAIL = r"\s*\([^;{]*\)\s*\{"


def body(text, name):
    """The brace-matched body of the DEFINITION of `name` ('' when there is none). Text is comment-free."""
    for m in re.finditer(DEF + name + TAIL, text, re.M):
        i = m.end() - 1
        depth = 0
        for j in range(i, len(text)):
            depth += (text[j] == "{") - (text[j] == "}")
            if depth == 0:
                return text[i:j + 1]
    return ""


def before(b, a, c):
    """a occurs, c occurs, and the first a is above the first c."""
    i, j = b.find(a), b.find(c)
    return i >= 0 and j >= 0 and i < j


def sd_arm(b):
    """The card arm of a function with a PDNA_DELTA fork."""
    i = b.find("#else")
    return b[i:] if i >= 0 else ""


def pins(src):
    main, gb = strip_comments(src["main"]), strip_comments(src["gb"])
    fin = sd_arm(body(main, "app_save_finalize"))
    fin_all = body(main, "app_save_finalize")
    per = sd_arm(body(gb, "gb_persist_ex"))
    beg = body(main, "app_second_begin")
    ads = body(main, "app_discard_staged")
    gds = body(gb, "gb_discard_staged")
    ftorn = body(main, "save_torn_notice")
    gtorn = body(gb, "gb_save_torn")
    FB, GB = "app_second_begin(g_path", "app_second_begin(g_ed->path"
    out = []
    out.append(("A1 gen3: begin before the backup", before(fin, FB, "sf_backup_rolling(") and before(fin, FB, "sf_backup(")))
    out.append(("A2 gen3: begin before the write", before(fin, FB, "sf_put_in_place(") and before(fin, FB, "sf_write_verified(")))
    out.append(("A3 gb: begin before the backup", before(per, GB, "sf_backup_rolling(")))
    out.append(("A4 gb: begin before the write", before(per, GB, "sf_put_in_place(") and before(per, GB, "sf_write_verified(")))
    out.append(("B1 gen3: begin after the journal flush", before(fin_all, "jrnapp_flush()", FB)))
    out.append(("B2 gen3: begin after the size gate", before(fin, "g_save_size > (uint32_t)G3_SAVE_FILE_SIZE", FB)))
    out.append(("C1 gen3: the partial check before begin", before(fin_all, "imgf_partial(&g_img)", FB)))
    out.append(("C2 gb: the partial check before begin", before(per, "app_partial_refuse()", GB)))
    out.append(("D1 gen3: a failed begin leaves", re.search(r"if \(!ready\) \{.*?return false;\s*\}\s*char bak", fin, re.S) is not None))
    out.append(("D2 gb: a failed begin leaves", re.search(r"if \(!ready\) \{.*?return false;\s*\}\s*char bak", per, re.S) is not None))
    out.append(("E1 gen3: a torn write leaves before SAVED",
                re.search(r"if \(st == SF_ERR_TORN\) \{ save_torn_notice\(\); return false; \}", fin) is not None
                and before(fin, "st == SF_ERR_TORN", 'msg_wait("SAVED"')))
    out.append(("E2 gen3: the torn notice latches TORN, keeps the edit, never says SAVED",
                "g_second_flags |= SECOND_TORN;" in ftorn and "app_commit_note(CW_KEEP);" in ftorn and '"SAVED"' not in ftorn
                and "PDNA_TORN_TITLE" in ftorn and "imgf_clear" not in ftorn))
    out.append(("E3 gb: a torn write leaves before the saved mark",
                re.search(r"if \(wst == SF_ERR_TORN\) \{ gb_save_torn\([^)]*\); return false; \}", per) is not None
                and before(per, "wst == SF_ERR_TORN", "app_gb_saved()")))
    out.append(("E4 gb: the torn arm latches TORN, rolls a transfer back, marks the card unsure",
                "g_second_flags |= SECOND_TORN;" in gtorn and "if (xs) gb_rollback();" in gtorn and "g_gb_card_unsure = true;" in gtorn
                and "*maybe_on_card = true;" in gtorn and "app_gb_saved" not in gtorn))
    for tag, b, v in (("F1 gen3", fin, "st"), ("F2 gb", per, "wst")):
        out.append((tag + ": whole-file only on SF_ERR_SIZE, after the in-place put",
                    b.count("sf_write_verified(") == 1 and before(b, "sf_put_in_place(", "sf_write_verified(")
                    and re.search(r"if \(" + v + r" == SF_ERR_SIZE\) (\{ whole = true; )?" + v + r" = sf_write_verified\(", b) is not None))
    out.append(("G1 gen3: a damaged other slot is backed up in mode 2",
                re.search(r"if \(g_backup_mode != 2 \|\|[^{]*slot_damaged\[1 - g_vinfo\.slot\]\)\)", fin) is not None))
    out.append(("H1 gen3 discard heals before it reads", before(ads, "app_second_heal(g_path)", "sf_read_full(")
                and re.search(r"ok = app_second_heal\(g_path\);\s*if \(ok\) \{\s*rmbl_pause\(\);\s*ok = sf_read_full\(", ads) is not None))
    out.append(("H2 gb discard heals before it reads",
                re.search(r"if \(!app_second_heal\(g_ed->path\)\) \{\s*app_gb_dirty_clear\(\);\s*return;\s*\}", gds) is not None
                and before(gds, "app_second_heal(", "sf_read_full(")))
    out.append(("I1 begin: repair before keep", before(beg, "sf_second_repair(", "sf_second_keep(")))
    out.append(("I2 begin: repair before the shadow", before(beg, "sf_second_repair(", "second_shadow(")))
    out.append(("I3 begin: repair before the copy", before(beg, "sf_second_repair(", "sf_second_save(")))
    out.append(("I4 begin: a failed repair stops there",
                re.search(r"if \(sf_second_repair\(path\) != SF_OK\) \{ \*why = SF_ERR_TORN; return false; \}", beg) is not None))
    vs = body(main, "view_save")
    chk = body(main, "second_open_check")
    ask = body(main, "second_open_question")
    out.append(("J1 open: the check runs before the Game Boy fork", before(vs, "second_open_check(", "pdna_gen12_size_is_gb(sz)")))
    out.append(("J2 open: a whole save returns before any card access",
                before(chk, "if (state == SS_WHOLE || state == SS_UNKNOWN) return OPEN_ON;", "sf_second_check(")))
    out.append(("J3 open: repair only on proof",
                "if (found == SF_SECOND_PROOF) return second_open_proof(path);" in chk and main.count("second_open_proof(") == 2))
    out.append(("J4 open: the damaged file is backed up before the restore", before(ask, "sf_backup(", "sf_second_restore(")))
    out.append(("J5 open: a failed backup stops the restore",
                re.search(r"if \(st != SF_OK\) \{[^{}]*return OPEN_LEAVE;\s*\}\s*rmbl_pause\(\);\s*st = sf_second_restore\(", ask) is not None))
    out.append(("J6 the copy folder is read-only",
                re.search(r"return active_flashcart == EZ_FLASH_OMEGA && !pdna_romcheck_bad\(\) &&[^;]*!\(g_second_flags & SECOND_RO\)[^;]*;",
                          main) is not None))
    out.append(("J7 delete-all takes the copy only of a whole save",
                re.search(r"int rm = sf_clear_backups\(g_path\);\s*#ifndef PDNA_DELTA\s*if \(g_second_flags & SECOND_WHOLE\) sf_second_clear\(g_path\);",
                          main) is not None and main.count("sf_second_clear(") == 1))
    out.append(("K1 gen3: whole again only after the verified write", before(fin, "if (st != SF_OK) {", "second_saved();")
                and before(fin, "second_saved();", 'msg_wait("SAVED"')))
    out.append(("K2 gb: the saved mark says whole", "second_saved();" in body(main, "app_gb_saved") and main.count("second_saved();") == 2))
    return out


def mut(src, key, fname, old, new):
    """src with `old` -> `new` once inside function fname; asserts the anchor is there."""
    s = src[key]
    m = re.search(DEF + fname + TAIL, s, re.M)
    assert m, f"mutant: {fname} not found"
    k = s.find(old, m.start())
    assert k >= 0, f"mutant anchor not found in {fname}: {old!r}"
    out = dict(src)
    out[key] = s[:k] + new + s[k + len(old):]
    return out


def swap(src, key, fname, first, second):
    """Exchange two snippets inside fname (both must be there, `first` above `second`)."""
    mark = "\x01"
    return mut(mut(mut(src, key, fname, first, mark), key, fname, second, first), key, fname, mark, second)


F3, FG = "app_save_finalize", "gb_persist_ex"
BEG3 = "app_second_begin(g_path"
BEGG = "app_second_begin(g_ed->path"
# (label, pin tag that must go red, function that builds the mutated sources)
MUTANTS = [
    ("MA1 gen3 backup above begin", "A1", lambda s: mut(s, "main", F3, "  SfStatus why = SF_OK;", '  (void)sf_backup(g_path, 0, 0);\n  SfStatus why = SF_OK;')),
    ("MA2 gen3 write above begin", "A2", lambda s: mut(s, "main", F3, "  SfStatus why = SF_OK;", '  (void)sf_put_in_place(g_path, g_save, g_save_size);\n  SfStatus why = SF_OK;')),
    ("MA3 gb backup above begin", "A3", lambda s: mut(s, "gb", FG, "  SfStatus why = SF_OK;", '  (void)sf_backup_rolling(g_ed->path, 0, 0);\n  SfStatus why = SF_OK;')),
    ("MA4 gb write above begin", "A4", lambda s: mut(s, "gb", FG, "  SfStatus why = SF_OK;", '  (void)sf_put_in_place(g_ed->path, g_ed->img, g_ed->len);\n  SfStatus why = SF_OK;')),
    ("MB1 begin above the journal flush", "B1", lambda s: mut(s, "main", F3, "(void)jrnapp_flush();", "(void)app_second_begin(g_path, 0, 0, 0, 0);\n  (void)jrnapp_flush();")),
    ("MB2 begin above the size gate", "B2", lambda s: mut(s, "main", F3, "  if (g_save_size < (uint32_t)G3_SLOT_BYTES", "  (void)app_second_begin(g_path, 0, 0, 0, 0);\n  if (g_save_size < (uint32_t)G3_SLOT_BYTES")),
    ("MC1 gen3 partial check gone", "C1", lambda s: mut(s, "main", F3, "imgf_partial(&g_img)", "0")),
    ("MC2 gb partial check gone", "C2", lambda s: mut(s, "gb", FG, "app_partial_refuse()", "0")),
    ("MD1 gen3 failed begin goes on", "D1", lambda s: mut(s, "main", F3, "PDNA_COPYFAIL_L2);\n    return false;", "PDNA_COPYFAIL_L2);")),
    ("MD2 gb failed begin goes on", "D2", lambda s: mut(s, "gb", FG, "PDNA_COPYFAIL_L2);\n    return false;", "PDNA_COPYFAIL_L2);")),
    ("ME1 gen3 torn write falls through", "E1", lambda s: mut(s, "main", F3, "if (st == SF_ERR_TORN) { save_torn_notice(); return false; }", "if (st == SF_ERR_TORN) { save_torn_notice(); }")),
    ("ME2 gen3 torn not latched", "E2", lambda s: mut(s, "main", "save_torn_notice", "g_second_flags |= SECOND_TORN;", "")),
    ("ME3 gb torn write falls through", "E3", lambda s: mut(s, "gb", FG, "gb_save_torn(what_for_log, maybe_on_card); return false; }\n  if (wst == SF_ERR_RENAME)", "gb_save_torn(what_for_log, maybe_on_card); }\n  if (wst == SF_ERR_RENAME)")),
    ("ME4 gb torn transfer not rolled back", "E4", lambda s: mut(s, "gb", "gb_save_torn", "if (xs) gb_rollback();", "")),
    ("MF1 gen3 whole file on any failure", "F1", lambda s: mut(s, "main", F3, "if (st == SF_ERR_SIZE)", "if (st != SF_OK)")),
    ("MF2 gb whole file on any failure", "F2", lambda s: mut(s, "gb", FG, "if (wst == SF_ERR_SIZE)", "if (wst != SF_OK)")),
    ("MG1 mode 2 never backs up", "G1", lambda s: mut(s, "main", F3, "g_backup_mode != 2 ||", "g_backup_mode != 2 &&")),
    ("MH1 gen3 discard reads first", "H1", lambda s: mut(s, "main", "app_discard_staged", "ok = app_second_heal(g_path);", "ok = true;")),
    ("MH2 gb discard reads a torn save", "H2", lambda s: mut(s, "gb", "gb_discard_staged", "app_gb_dirty_clear();\n    return;\n  }\n  rmbl_pause();", "app_gb_dirty_clear();\n  }\n  rmbl_pause();")),
    ("MI1 keep above repair", "I1", lambda s: mut(s, "main", "app_second_begin", "  if (g_second_flags & SECOND_TORN) {", "  (void)sf_second_keep(path);\n  if (g_second_flags & SECOND_TORN) {")),
    ("MI2 shadow above repair", "I2", lambda s: mut(s, "main", "app_second_begin", "  if (g_second_flags & SECOND_TORN) {", "  (void)second_shadow(path, img, slot);\n  if (g_second_flags & SECOND_TORN) {")),
    ("MI3 copy above repair", "I3", lambda s: mut(s, "main", "app_second_begin", "  if (g_second_flags & SECOND_TORN) {", "  (void)sf_second_save(path, img, len, slot, false);\n  if (g_second_flags & SECOND_TORN) {")),
    ("MI4 failed repair goes on", "I4", lambda s: mut(s, "main", "app_second_begin", "*why = SF_ERR_TORN; return false; }", "*why = SF_ERR_TORN; }")),
    ("MJ1 gb fork leaves above the check", "J1", lambda s: mut(s, "main", "view_save", "step = second_open_check(path, sz, rd_failed);",
                                                             "if (pdna_gen12_size_is_gb(sz)) break;\n    step = second_open_check(path, sz, rd_failed);")),
    ("MJ2 a whole save reads the card", "J2", lambda s: mut(s, "main", "second_open_check", "state == SS_WHOLE || ", "")),
    ("MJ3 repair on any copy", "J3", lambda s: mut(s, "main", "second_open_check", "found == SF_SECOND_PROOF)", "found != SF_SECOND_NONE)")),
    ("MJ4 restore above the backup", "J4", lambda s: mut(s, "main", "second_open_question", "  if (!yes) return OPEN_ON;",
                                                         "  if (!yes) return OPEN_ON;\n  (void)sf_second_restore(path, g_save, G3_SAVE_FILE_SIZE);")),
    ("MJ5 failed backup goes on", "J5", lambda s: mut(s, "main", "second_open_question", "PDNA_COPYFAIL_L2);\n    return OPEN_LEAVE;",
                                                      "PDNA_COPYFAIL_L2);")),
    ("MJ6 copy folder editable", "J6", lambda s: mut(s, "main", "app_can_edit", " && !(g_second_flags & SECOND_RO)", "")),
    ("MJ7 delete-all drops every copy", "J7", lambda s: mut(s, "main", "pdna_settings",
                                                                  "if (g_second_flags & SECOND_WHOLE) sf_second_clear", "sf_second_clear")),
    ("MK1 gen3 save never marked whole", "K1", lambda s: mut(s, "main", F3, "second_saved();", "")),
    ("MK2 gb save never marked whole", "K2", lambda s: mut(s, "main", "app_gb_saved", "second_saved();", "")),
]


def main():
    src = {"main": (S / "pdna_main.c").read_text(), "gb": (S / "pdna_gen12.c").read_text()}
    bad = 0
    for name, ok in pins(src):
        print(("  ok   " if ok else "  FAIL ") + name)
        bad += not ok
    tags = {n.split()[0].rstrip(":") for n, _ in pins(src)}
    covered = set()
    for label, tag, build in MUTANTS:
        red = sorted(n.split()[0] for n, ok in pins(build(src)) if not ok)
        hit = tag in red
        covered.add(tag)
        print(("  ok   " if hit else "  FAIL ") + f"{label}: {'RED' if hit else 'SURVIVED'} (red: {red})")
        bad += not hit
    if tags - covered:
        print(f"  FAIL pins with no mutant: {sorted(tags - covered)}")
        bad += 1
    print("host_second_sites_test: all pins hold, every mutant red" if not bad else f"host_second_sites_test: {bad} FAILED")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

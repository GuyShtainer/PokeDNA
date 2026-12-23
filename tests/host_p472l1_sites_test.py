#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p472l1_sites_test.py -- P472 L1 site pins (Game Boy parity with Gen 3, rows AU1-03, 06, 07, 15, 16, 24).
Text-level (pdna_main.c / pdna_gen12.c do not build on the host). Optional argv[1] = a tree root to check (mutation runs)."""
import re, sys
from pathlib import Path
ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
R = ROOT / "source"
def code(p):
    s = (R / p).read_text()
    s = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)
def func(src, head):
    i = src.index(head); j = src.index("{", i); d = 0
    for k in range(j, len(src)):
        d += (src[k] == "{") - (src[k] == "}")
        if d == 0: return src[i:k + 1]
    raise SystemExit("unbalanced " + head)
fails = []
main, g12, nav, jk, lay, xg = (code(f) for f in ("pdna_main.c", "pdna_gen12.c", "nav_avail.c", "gb_jkey.c", "pdna_layout.h", "xfer_gate.c"))
# AU1-03: the party row is OK on both GB kinds and the START menu arm opens the grid on the party pseudo-box
if not re.search(r"\[NV_PARTY\]\s*=\s*\{\s*\{\s*NAV_OK,\s*\"OK\"\s*\},\s*\{\s*NAV_OK,\s*\"OK\"\s*\}\s*\}", nav):
    fails.append("nav_avail.c: NV_PARTY is not NAV_OK on both kinds")
nf = func(g12, "static void gb_nav_from_start(")
if not re.search(r"else if \(nv == NV_PARTY\) \{\s*m->ui_box = m->party_box;\s*\}", nf):
    fails.append("pdna_gen12.c: gb_nav_from_start has no NV_PARTY arm setting m->ui_box = m->party_box")
# the arm sits before the catch-all refusal, so it is reachable
if nf.find("nv == NV_PARTY") < 0 or nf.find("nv == NV_PARTY") > nf.find("app_nav_refuse(nv, kind)"):
    fails.append("pdna_gen12.c: NV_PARTY arm is not ahead of the refusal")
# AU1-06: the message follows the deny, only for a GB session; the gate stays
m = re.search(r"if \(n == 0\) \{\s*snd_deny\(\);\s*if \(app_save_kind\(\) >= SE_KIND_GEN1\) msg_wait\(PDNA_EMPTY_GBBANK_TITLE, UI_DIM, PDNA_EMPTY_GBBANK_L1, PDNA_EMPTY_GBBANK_L2\);\s*return false;\s*\}", main)
if not m: fails.append("pdna_main.c: empty-cell n == 0 block is not deny + GB-only msg_wait + return false")
if main.count("PDNA_EMPTY_GBBANK_TITLE") != 1: fails.append("pdna_main.c: PDNA_EMPTY_GBBANK_* used other than at the one site")
# the Gen-3 path never reaches n == 0 on an empty Bank/PC cell: CREATE is offered whenever !is_bank or the PC is live
if not re.search(r"bool xg_create_row\(bool is_bank, bool pc_live\)\s*\{\s*return !is_bank \|\| pc_live;\s*\}", xg):
    fails.append("xfer_gate.c: xg_create_row is not !is_bank || pc_live")
# AU1-07: app_nav_refuse has no string literal left; every literal is an S0 macro; one kind -> title table
af = func(main, "void app_nav_refuse(")
if re.search(r'"', af): fails.append("pdna_main.c: app_nav_refuse still holds a string literal")
for mac in ("PDNA_NAV_T_SOON", "PDNA_NAV_SOON_L1", "PDNA_NAV_T_BANK", "PDNA_NAV_BANK_L1", "PDNA_NAV_BANK_L2", "PDNA_NAV_T_UNAVAIL",
            "PDNA_NAV_T_G3ONLY", "PDNA_NAV_G3ONLY_L1"):
    if mac not in af: fails.append("app_nav_refuse does not use " + mac)
t = re.search(r"k_nav_title\[\]\s*=\s*\{([^}]*)\}", af)
want = ["PDNA_NAV_T_NOT_RS", "PDNA_NAV_T_NOT_EM", "PDNA_NAV_T_NOT_FRLG", "PDNA_NAV_T_NOT_G1", "PDNA_NAV_T_NOT_G2"]
if not t or [x.strip() for x in t.group(1).split(",") if x.strip()] != want:
    fails.append("app_nav_refuse: k_nav_title is not RS, EM, FRLG, GEN1, GEN2 in SeSaveKind order")
sk = (R / "sprite_era.h").read_text()
order = re.search(r"SE_KIND_RS = 0,\s*SE_KIND_EM,\s*SE_KIND_FRLG,\s*SE_KIND_GEN1,\s*SE_KIND_GEN2", sk)
if not order: fails.append("sprite_era.h: SeSaveKind order changed under the title table")
# the macros are the old literals verbatim (wording unchanged)
for k, v in (("PDNA_NAV_T_SOON", "COMING SOON"), ("PDNA_NAV_SOON_L1", "Not available here yet."), ("PDNA_NAV_T_BANK", "BANK ONLY"),
             ("PDNA_NAV_BANK_L1", "Open the GB save on its own,"), ("PDNA_NAV_BANK_L2", "send it to the Bank, come back."),
             ("PDNA_NAV_T_NOT_G1", "NOT IN GEN 1"), ("PDNA_NAV_T_NOT_G2", "NOT IN GEN 2"), ("PDNA_NAV_T_NOT_FRLG", "NOT IN FRLG"),
             ("PDNA_NAV_T_NOT_RS", "NOT IN RS"), ("PDNA_NAV_T_NOT_EM", "NOT IN EM"), ("PDNA_NAV_T_UNAVAIL", "UNAVAILABLE"),
             ("PDNA_NAV_T_G3ONLY", "GEN 3 SAVES ONLY"), ("PDNA_NAV_G3ONLY_L1", "Open a Gen 3 save to use this.")):
    if not re.search(r'#define %s\s+"%s"' % (k, re.escape(v)), (R / "pdna_layout.h").read_text()):
        fails.append("pdna_layout.h: %s is not %r" % (k, v))
# AU1-15: the GB release confirm carries the permanence; widths fit (measured with ui_font_w)
fw = [int(x) for x in re.findall(r"\d+", re.search(r"ui_font_w\[98\]\s*=\s*\{(.*?)\};", (R / "ui_font.c").read_text(), re.S).group(1))]
assert len(fw) == 98
def width(s): return sum(fw[ord(c) - 32] for c in s)
mp = re.search(r'static const char k_gb_release_perm\[\] = "([^"]*)";', g12)
if not mp or mp.group(1) != " - deleted permanently.": fails.append("pdna_gen12.c: k_gb_release_perm is not ' - deleted permanently.'")
else:
    perm = mp.group(1); widest = max(fw)
    # worst case: a 12-column name of the widest glyph is one wrapped line (<= 184 px) and the tail is the second (<= 184 px)
    if 12 * widest > 184: fails.append("a 12-column name of the widest glyph exceeds one 184 px line (%d)" % (12 * widest))
    if width(perm.strip()) > 184: fails.append("permanence tail exceeds one 184 px line (%d)" % width(perm))
    print("k_gb_release_perm: tail %d px, 12 widest glyphs %d px, limit 2 x 184" % (width(perm), 12 * widest))
rf = func(g12, "gb_release_confirm(")
if "strcat(l1, k_gb_release_perm);" not in rf or rf.index("strcat") > rf.index("app_confirm("):
    fails.append("pdna_gen12.c: gb_release_confirm does not append the permanence before app_confirm")
# release-all: Gen 3's box release-all (pdna_box.c) says the same "Deleted permanently!" -- SAME, left alone
bx = code("pdna_box.c")
if g12.count('app_confirm(q, "Deleted permanently!")') != 1 or bx.count('app_confirm(q, "Deleted permanently!")') != 1:
    fails.append("release-all lines no longer match between pdna_box.c and pdna_gen12.c")
# AU1-16: the read-only History notice reads like the Gen-3 screen's own second line
if '"(read-only card, or no journal.)"' not in func(g12, "void pdna_gen12_history(") or '"(read-only card, or no journal.)"' not in code("pdna_hist.c"):
    fails.append("pdna_gen12.c: the read-only History line differs from pdna_hist.c")
# AU1-24: display names; keys unchanged
for tag, name in (("edit", "Edit mon"), ("view", "Edit mon"), ("map flags", "Map flags")):
    if not re.search(r'\{ "%s", "%s" \}' % (re.escape(tag), re.escape(name)), jk): fails.append("gb_jkey.c: %s -> %s missing" % (tag, name))
if "Pokemon edit" in jk: fails.append("gb_jkey.c: the old 'Pokemon edit' name is still there")
if '"Edit mon"' not in main or 'app_hold_sb1("Map flags")' not in code("pdna_map.c"): fails.append("the Gen-3 twin names moved")
print("host_p472l1_sites: %d failed" % len(fails))
for f in fails: print("FAIL:", f)
sys.exit(1 if fails else 0)

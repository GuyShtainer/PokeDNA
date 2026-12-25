#!/usr/bin/env python3
"""B574: every raw create-and-overwrite in source/ is a named, reviewed one; the three .loc writers go through sf_cache_write."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
fails = []


def chk(cond, what):
    if not cond:
        fails.append(what)


def code(p):
    s = p.read_text(errors="replace")
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    s = re.sub(r"__attribute__\(\([^()]*(\([^()]*\))?\)\)", "", s)
    return re.sub(r"//[^\n]*", "", s)


HEAD = re.compile(r"^(?![ \t}#])[^;=\n]*?\b([A-Za-z_]\w*)\(", re.M)


def funcs(s):
    """name -> text of every column-0 function definition"""
    out = {}
    for m in HEAD.finditer(s):
        brace = s.find("{", m.end())
        semi = s.find(";", m.end())
        if brace < 0 or (0 <= semi < brace):
            continue
        end = s.find("\n}", brace)
        line_end = s.find("\n", brace)
        if s[brace:line_end].rstrip().endswith("}"):
            end = line_end
        out[m.group(1)] = out.get(m.group(1), "") + s[m.start():end]   # a fused/SD pair: both
    return out


# (file, function): uses. Each writes through .tmp/.wip with a verify, or is the one cache writer.
ALLOWED = {
    ("savefile.c", "cache_put"): 1,          # the one cache writer (sf_cache_write recovers the card)
    ("savefile.c", "copy_file"): 1,          # verified-write machinery for the user's files
    ("savefile.c", "write_all"): 1,
    ("savefile.c", "stream_write_all"): 1,
    ("savefile.c", "ex_prealloc"): 1,
    ("savefile.c", "ex_write_all"): 1,
    ("save_place.c", "copy_create"): 1,
}
found = {}
for p in sorted(SRC.glob("*.c")):
    s = code(p)
    for name, body in funcs(s).items():
        n = body.count("FA_CREATE_ALWAYS")
        if n:
            found[(p.name, name)] = n
    chk(s.count("FA_CREATE_ALWAYS") == sum(v for (f, _), v in found.items() if f == p.name),
        f"{p.name}: an FA_CREATE_ALWAYS outside any function this test can name")
if "--list" in sys.argv:
    print(found)
chk(found == ALLOWED, f"raw FA_CREATE_ALWAYS sites changed: new {sorted(set(found.items()) - set(ALLOWED.items()))}, "
                      f"gone {sorted(set(ALLOWED.items()) - set(found.items()))}")

gbs = funcs(code(SRC / "pdna_gbscreen.c"))
art = code(SRC / "gb_art_source.c")
fa = funcs(art)
for fn, f in (("gbscr_save_loc", gbs), ("gb_art_save_loc", fa), ("gb_icon_save_loc", fa)):
    body = f.get(fn, "")
    chk(re.search(r"if \(!sf_cache_write\([^;]*, rom, rom_path\)\) pdna_gen12_ro_revive\(\);", body),
        f"{fn}: sf_cache_write with the ROM file and path, the save file revived on failure")
chk("gbscr_save_loc(gen, &fresh, &fil, path);" in gbs.get("gbscr_open_inner", ""), "gbscr_open_inner passes its open ROM")
chk("gb_art_save_loc(gen, &fresh, &fil, path);" in art or re.search(r"gb_art_save_loc\([^;]*&fil, path\);", fa.get("gb_art_fetch", "")),
    "gb_art_fetch passes its open ROM")
chk(re.search(r"gb_icon_save_loc\([^;]*&fil, path\);", fa.get("gb_art_fetch_icon", "")), "gb_art_fetch_icon passes its open ROM")

# the box pass: nothing written while its ROM file is open
chk(not re.search(r"gb_(art|icon)_save_loc|sf_cache_write", fa.get("gb_batch_open", "?gb_art_save_loc")),
    "gb_batch_open writes no cache")
close = fa.get("gb_batch_close", "")
i_close, i_gs, i_gi = close.find("f_close("), close.find("gb_batch_flush_gs("), close.find("gb_batch_flush_gi(")
chk(0 <= i_close < i_gs and i_close < i_gi, "gb_batch_close closes the ROM first, then writes")
for fn in ("gb_art_batch_pic", "gb_art_batch_icon"):
    body = fa.get(fn, "")
    i, j = body.find("gb_batch_switch("), body.find("gb_batch_open(")
    chk(0 <= i < j, f"{fn}: the other generation is closed (and its cache written) before the next open")

# the settings write: refused = the same look for the bytes (it re-mounts the card), and the last re-mount stays for a SAVE
cfg = funcs(code(SRC / "pdna_main.c")).get("cfg_write_file", "")
i_cap, i_wr, i_look = cfg.find("if (sf_remount_count() >= 2u)"), cfg.find("sf_write_verified(CFG_PATH"), \
    cfg.find("(void)sf_where_are_the_bytes(CFG_PATH")
chk(0 <= i_cap < i_wr < i_look, "cfg_write_file: re-mount count checked, written, then recovered when refused")
i_bad, i_rev = cfg.find("if (cst != SF_OK) {"), cfg.find("pdna_gen12_ro_revive()")
chk(i_wr < i_bad < i_look < i_rev, "cfg_write_file: a refused write looks, then revives the read-only session's file")

g12 = funcs(code(SRC / "pdna_gen12.c")).get("pdna_gen12_ro_revive", "")
chk("g_ro_path && !g_ed && g_m && g_m->rd == gb_read" in g12 and "sf_fil_revive(g_m->ctx, g_ro_path)" in g12,
    "pdna_gen12_ro_revive: the read-only session's own file, only while it is the reader")

for f in fails:
    print("FAIL " + f)
print(f"host_cachewrite_sites_test: {len(fails)} failed")
sys.exit(1 if fails else 0)

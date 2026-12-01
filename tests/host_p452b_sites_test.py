#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p452b_sites_test.py -- P452 lane B structural pins on source/pdna_main.c (it cannot compile on the host).

The behaviour is proven in the emulator by tools/p452b_vsd.py (b2 skip not taken after a register, D1 prompt/decline);
this file pins the guards that carry it, and the one thing the emulator cannot reach (EverDrive), with a mutation
harness: every check must FAIL when its guard line is removed.

  c1 icons_reoffer returns before prompting unless Omega + app_can_edit(), is once per boot, and honours a stored decline
     (D1 is never offered on EverDrive)
  c2 app_register_rom's FIRST statement is icon_open_key_drop() (the skip key can never survive a registration)
  c3 app_rom_path_set clears the key (any path change, incl. pdna_map.c's)
  c4 app_icon_rom_open: g_rom_epoch++ first, the skip test second
  c5 art_extract_run claims the shared buffer before hashing the ROM (B5: art_rom_fnv fills mon_decomp)
  c6 art_extract_screen stores the decline, and app_register_rom clears it
"""
import re, sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "source" / "pdna_main.c"


def body(src, sig_re):
    m = re.search(sig_re, src)
    if not m:
        return None
    i = src.index("{", m.end() - 1 if src[m.end() - 1] == "{" else m.end())
    d = 0
    for j in range(i, len(src)):
        d += (src[j] == "{") - (src[j] == "}")
        if d == 0:
            return src[i + 1:j]
    return None


def stmts(b):
    out = []
    for ln in b.splitlines():
        t = ln.strip()
        if not t or t.startswith(("/*", "*", "//")):
            continue
        out.append(re.sub(r"\s*/\*.*$", "", t))
    return out


def checks(src):
    r = []
    def ok(name, cond): r.append((name, bool(cond)))
    b = body(src, r"static void __attribute__\(\(noinline\)\) icons_reoffer\(void\) \{")
    ok("c1 icons_reoffer exists", b)
    b = b or ""
    for needle in ("active_flashcart != EZ_FLASH_OMEGA", "!app_can_edit()", "icons_declined()", "s_iokey.offered"):
        ok(f"c1 icons_reoffer guards on {needle}", needle in b)
    b = body(src, r"\nstatic void app_register_rom\(void\) \{") or body(src, r"\nvoid app_register_rom\(void\) \{") or ""
    s = stmts(b)
    ok("c2 app_register_rom first statement is icon_open_key_drop()", s[:1] == ["icon_open_key_drop();"] or (s[:2] and s[0].startswith("#if") and s[1] == "icon_open_key_drop();"))
    ok("c6 app_register_rom clears the decline", 'cfg_save_ex("icdecl", "0", NULL)' in b)
    b = body(src, r"bool app_rom_path_set\([^)]*\)\s*\{") or ""
    ok("c3 app_rom_path_set clears s_iokey.valid", "s_iokey.valid = 0" in b)
    b = body(src, r"static void app_icon_rom_open\(void\) \{") or ""
    s = [x for x in stmts(b) if not x.startswith("#")]
    ok("c4 app_icon_rom_open: g_rom_epoch++ first", s[:1] == ["g_rom_epoch++;"])
    ok("c4 app_icon_rom_open: skip test second", s[1:2] == ["if (icon_open_skip()) {"])
    b = body(src, r"\nstatic bool art_extract_run\([^)]*\)\s*\{") or ""
    ok("c5 artbuf_claim precedes art_rom_fnv", re.search(r"artbuf_claim\(\);[^\n]*\n\s*if \(!art_rom_fnv\(", b))
    b = body(src, r"\nstatic bool art_extract_screen\(void\) \{") or ""
    ok("c6 art_extract_screen stores the decline", 'cfg_save_ex("icdecl", "1", NULL)' in b)
    return r


def mutate(src, needle, repl=""):
    assert needle in src, needle
    return src.replace(needle, repl, 1)


def main():
    src = SRC.read_text()
    base = checks(src)
    bad = [n for n, c in base if not c]
    for n, c in base:
        print(("ok   " if c else "FAIL ") + n)
    if bad:
        print("RESULT FAIL"); return 1
    muts = [
        ("EverDrive guard", "active_flashcart != EZ_FLASH_OMEGA || ", "", "c1 icons_reoffer guards on active_flashcart != EZ_FLASH_OMEGA"),
        ("decline read", "  if (icons_declined()) return;\n", "", "c1 icons_reoffer guards on icons_declined()"),
        ("register drop", "icon_open_key_drop();   /* P452-B2: FIRST statement", "(void)0;   /* P452-B2: FIRST statement", "c2 app_register_rom first statement is icon_open_key_drop()"),
        ("path_set clear", "s_iokey.valid = 0;               /* P452-B2", "(void)0;               /* P452-B2", "c3 app_rom_path_set clears s_iokey.valid"),
        ("skip second", "  if (icon_open_skip()) {", "  if (0) {", "c4 app_icon_rom_open: skip test second"),
        ("claim before hash", "    artbuf_claim();   /* P452-B5: art_rom_fnv fills", "    /* P452-B5: art_rom_fnv fills", "c5 artbuf_claim precedes art_rom_fnv"),
        ("decline store", 'cfg_save_ex("icdecl", "1", NULL);', "(void)0;", "c6 art_extract_screen stores the decline"),
    ]
    fails = 0
    for label, a, b_, expect in muts:
        res = dict(checks(mutate(src, a, b_)))
        red = res.get(expect) is False
        print(("ok   " if red else "FAIL ") + f"MUT {label}: '{expect}' goes RED")
        fails += 0 if red else 1
    print("RESULT", "FAIL" if fails else "OK")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

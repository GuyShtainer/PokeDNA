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
  c6 app_register_rom clears the decline; art_extract_screen NEVER writes icdecl (P452-C D-1), icons_reoffer stores it
     only on AX_DECLINED, and app_register_rom sets s_iokey.offered before its extract offer
  c7 icons_reoffer bails when the icon ROM is not the SD handle (fused image, P452-C D-2)
  c11 icon_open_key_arm never arms on a fallback slot while want / g_game is registered (P452-D F1)
  c9 art_extract_screen ends `return ok ? AX_OK : AX_FAILED;`; c10 icon_open_skip compares want, slot, size, fdate, ftime
  c12 app_register_rom's extract offer requires s_iconrom_fil_open (P452-D F3)
  c8 icon_open_key_arm runs only inside the SD loop's rom_mon_open() success block (P452-C D-3)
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
    b = re.sub(r"/\*.*?\*/", "", b, flags=re.S)   # P452-D F2: whole comments go first (a mutant can hide code in one)
    for ln in b.splitlines():
        t = ln.strip()
        if not t or t.startswith(("/*", "*", "//")):
            continue
        out.append(re.sub(r"\s*//.*$", "", t).strip())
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
    ok("c6 app_register_rom clears the decline", 'cfg_save_ex("icdecl", "0", NULL);' in s or 'if (icons_declined()) cfg_save_ex("icdecl", "0", NULL);' in s)
    ok("c6 app_register_rom sets offered immediately before the extract offer",
       any(s[i] == "s_iokey.offered = 1;" and s[i + 1] == "(void)art_extract_screen();" for i in range(len(s) - 1)))
    ok("c12 app_register_rom offers only on the SD handle (fused image never offers, P452-D F3)",
       "if (s_iconrom.ok && s_iconrom_fil_open && active_flashcart == EZ_FLASH_OMEGA &&" in s)
    b = body(src, r"bool app_rom_path_set\([^)]*\)\s*\{") or ""
    ok("c3 app_rom_path_set clears s_iokey.valid", "s_iokey.valid = 0" in b)
    b = body(src, r"static void app_icon_rom_open\(void\) \{") or ""
    s = [x for x in stmts(b) if not x.startswith("#")]
    ok("c4 app_icon_rom_open: g_rom_epoch++ first", s[:1] == ["g_rom_epoch++;"])
    ok("c4 app_icon_rom_open: skip test second", s[1:2] == ["if (icon_open_skip()) {"])
    b = body(src, r"\nstatic bool art_extract_run\([^)]*\)\s*\{") or ""
    ok("c5 artbuf_claim precedes art_rom_fnv", re.search(r"artbuf_claim\(\);[^\n]*\n\s*if \(!art_rom_fnv\(", b))
    b = body(src, r"\nstatic int art_extract_screen\(void\) \{") or ""
    ok("c6 art_extract_screen exists", b)
    s = stmts(b)
    ok("c6 art_extract_screen never writes icdecl", b and not any("icdecl" in x for x in s))
    ok("c6 art_extract_screen returns AX_DECLINED on exactly the confirm's no",
       'if (!app_confirm("Extract art from ROM?", l1)) return AX_DECLINED;' in s)
    ok("c9 art_extract_screen's last statement is `return ok ? AX_OK : AX_FAILED;`", s[-1:] == ["return ok ? AX_OK : AX_FAILED;"])
    b = body(src, r"static void __attribute__\(\(noinline\)\) icons_reoffer\(void\) \{") or ""
    s = stmts(b)
    ok("c6 icons_reoffer stores icdecl only on AX_DECLINED",
       'if (art_extract_screen() == AX_DECLINED) cfg_save_ex("icdecl", "1", NULL);' in s
       and sum("icdecl" in x for x in s) == 1)
    st = 'if (art_extract_screen() == AX_DECLINED) cfg_save_ex("icdecl", "1", NULL);'
    ok("c6 icons_reoffer sets offered before the extract offer",
       "s_iokey.offered = 1;" in s and st in s and s.index("s_iokey.offered = 1;") < s.index(st))
    ok("c7 icons_reoffer requires s_iconrom_fil_open (exact first guard)",
       "if (s_iokey.offered || !s_iconrom.ok || !s_iconrom_fil_open || g_rom_art_off || "
       "active_flashcart != EZ_FLASH_OMEGA || !app_can_edit()) return;" in s)
    b = re.sub(r"/\*.*?\*/", "", body(src, r"static void app_icon_rom_open\(void\) \{") or "", flags=re.S)
    ok("c8 icon_open_key_arm only inside the rom_mon_open success block of the SD loop",
       re.search(r"bool sd_ok = rom_open\(&s_iconrom_ctx, iconrom_fatfs_read[^\n]*\n[^}]*?"
                 r"if \(rom_mon_open\(&s_iconrom, &s_iconrom_ctx\)\) \{[^{}]*icon_open_key_arm\(", b))
    ok("c8 icon_open_key_arm appears exactly once", b.count("icon_open_key_arm(") == 1)
    b = body(src, r"static bool __attribute__\(\(noinline\)\) icon_open_skip\(void\) \{") or ""
    s = stmts(b)
    ok("c10 icon_open_skip compares want and slot",
       "if (s_iokey.want != (uint8_t)icon_want_game() || s_iokey.slot > (uint8_t)PK_FRLG) return false;" in s)
    ok("c10 icon_open_skip has no early exit other than `return false;` before the comparison",
       all(x.endswith("return false;") for x in s[:-1] if x.startswith("return") or " return " in x))
    ok("c10 icon_open_skip's final comparison checks size, fdate and ftime",
       s[-1:] == ["return cur.size == s_iokey.size && cur.fdate == s_iokey.fdate && cur.ftime == s_iokey.ftime;"])
    b = body(src, r"static void __attribute__\(\(noinline\)\) icon_open_key_arm\(PkGame slot, PkGame want\) \{") or ""
    s = stmts(b)
    ok("c11 icon_open_key_arm refuses a fallback slot while 'want' is registered (P452-D F1)",
       "if (slot != want && app_rom_path(want)[0]) return;" in s)
    ok("c11 icon_open_key_arm refuses a fallback slot while g_game is registered (P452-D F1)",
       "if (slot != want && slot != (PkGame)g_game && app_rom_path((PkGame)g_game)[0]) return;" in s)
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
        ("decline store re-added", "if (!app_confirm(\"Extract art from ROM?\", l1)) return AX_DECLINED;",
         "if (!app_confirm(\"Extract art from ROM?\", l1)) { cfg_save_ex(\"icdecl\", \"1\", NULL); return AX_DECLINED; }",
         "c6 art_extract_screen never writes icdecl"),
        ("reoffer store dropped", 'if (art_extract_screen() == AX_DECLINED) cfg_save_ex("icdecl", "1", NULL);', "(void)art_extract_screen();",
         "c6 icons_reoffer stores icdecl only on AX_DECLINED"),
        ("register offered dropped", "    s_iokey.offered = 1;   /* P452-C D-1", "    /* P452-C D-1",
         "c6 app_register_rom sets offered immediately before the extract offer"),
        ("fused gate dropped", "!s_iconrom.ok || !s_iconrom_fil_open || g_rom_art_off", "!s_iconrom.ok || g_rom_art_off",
         "c7 icons_reoffer requires s_iconrom_fil_open (exact first guard)"),
        ("arm without icon tables", "      if (rom_mon_open(&s_iconrom, &s_iconrom_ctx)) {\n        boxoam_rom_icons(&s_iconrom, 0);",
         "      if (1) {\n        boxoam_rom_icons(&s_iconrom, 0);",
         "c8 icon_open_key_arm only inside the rom_mon_open success block of the SD loop"),
        ("F1 want guard dropped", "  if (slot != want && app_rom_path(want)[0]) return;\n", "",
         "c11 icon_open_key_arm refuses a fallback slot while 'want' is registered (P452-D F1)"),
        ("F1 g_game guard dropped", "  if (slot != want && slot != (PkGame)g_game && app_rom_path((PkGame)g_game)[0]) return;\n", "",
         "c11 icon_open_key_arm refuses a fallback slot while g_game is registered (P452-D F1)"),
        ("F3 fused gate in register dropped", "if (s_iconrom.ok && s_iconrom_fil_open && active_flashcart == EZ_FLASH_OMEGA &&",
         "if (s_iconrom.ok && active_flashcart == EZ_FLASH_OMEGA &&",
         "c12 app_register_rom offers only on the SD handle (fused image never offers, P452-D F3)"),
        ("F3 gate neutered && 0", "if (s_iconrom.ok && s_iconrom_fil_open && active_flashcart == EZ_FLASH_OMEGA &&",
         "if (s_iconrom.ok && (s_iconrom_fil_open && 0) && active_flashcart == EZ_FLASH_OMEGA &&",
         "c12 app_register_rom offers only on the SD handle (fused image never offers, P452-D F3)"),
        ("reoffer fused gate && 0", "!s_iconrom_fil_open || g_rom_art_off", "(!s_iconrom_fil_open && 0) || g_rom_art_off",
         "c7 icons_reoffer requires s_iconrom_fil_open (exact first guard)"),
        ("register offered hidden in comment", "    s_iokey.offered = 1;   /* P452-C D-1", "    s_iokey.offered = 0; /*s_iokey.offered = 1;*/   /* P452-C D-1",
         "c6 app_register_rom sets offered immediately before the extract offer"),
        ("extract returns DECLINED on fail", "return ok ? AX_OK : AX_FAILED;", "return ok ? AX_OK : AX_DECLINED;",
         "c9 art_extract_screen's last statement is `return ok ? AX_OK : AX_FAILED;`"),
        ("skip always", "  return cur.size == s_iokey.size && cur.fdate == s_iokey.fdate && cur.ftime == s_iokey.ftime;",
         "  return true;", "c10 icon_open_skip's final comparison checks size, fdate and ftime"),
        ("skip drops ftime", "cur.fdate == s_iokey.fdate && cur.ftime == s_iokey.ftime;", "cur.fdate == s_iokey.fdate;",
         "c10 icon_open_skip's final comparison checks size, fdate and ftime"),
        ("skip ignores want", "if (s_iokey.want != (uint8_t)icon_want_game() || s_iokey.slot", "if (s_iokey.slot",
         "c10 icon_open_skip compares want and slot"),
        ("skip early return true", "  if (!s_iokey.valid || !s_iconrom_fil_open || !s_iconrom.ok) return false;\n  if (s_iokey.art_off",
         "  if (!s_iokey.valid || !s_iconrom_fil_open || !s_iconrom.ok) return false;\n  return true;\n  if (s_iokey.art_off",
         "c10 icon_open_skip has no early exit other than `return false;` before the comparison"),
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

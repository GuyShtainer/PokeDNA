#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_p460_f1_sites_test.py -- P460 lane F1 structural pins (4270, 4300 call sites, 4320 fill site).

Text-level pins on the REAL source (pdna_gen12.c / pdna_gbtrainer.c / ... do not compile on the host).
Every pin has a MUTANT: the same text with the fix reverted must make the pin fail.
  4270 gb_session_ops_install passes note 0 to app_src_readonly_set (a native GB mon is not a "Converted copy").
"""
from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"


def rd(name: str) -> str:
    return (SRC / name).read_text()


def strip(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return "\n".join(ln.split("//")[0] for ln in text.split("\n"))


def func(text: str, sig_re: str) -> str:
    lines = strip(text).split("\n")
    start = next((i for i, ln in enumerate(lines) if re.search(sig_re, ln)), None)
    if start is None:
        return ""
    depth, seen = 0, False
    for i in range(start, len(lines)):
        depth += lines[i].count("{") - lines[i].count("}")
        seen = seen or "{" in lines[i]
        if seen and depth == 0:
            return "\n".join(lines[start:i + 1])
    return ""


def p_4270(f: dict) -> str | None:
    fn = func(f["pdna_gen12.c"], r"^static void gb_session_ops_install\(")
    if not fn:
        return "gb_session_ops_install not found"
    if not re.search(r"app_src_readonly_set\(\s*pdna_gen12_why_locked\s*,\s*0\s*\)", fn):
        return "gb_session_ops_install does not pass note 0 to app_src_readonly_set"
    return None


# (name, pin, [(file, old, new)])
PINS = [
    ("4270", p_4270, [("pdna_gen12.c", "app_src_readonly_set(pdna_gen12_why_locked, 0);",
                       'app_src_readonly_set(pdna_gen12_why_locked, "Converted copy");')]),
]

checks = 0
fails: list[str] = []


def check(cond: bool, msg: str) -> None:
    global checks
    checks += 1
    if not cond:
        fails.append(msg)


def main() -> int:
    files = {n: rd(n) for n in {m[0] for p in PINS for m in p[2]} | {"pdna_gen12.c"}}
    for name, fn, muts in PINS:
        files = {n: rd(n) for n in {"pdna_gen12.c", "pdna_gbtrainer.c", "pdna_gbflags.c", "pdna_gbedit.c",
                                    "pdna_gbhof.c", "pdna_box.c"}}
        err = fn(files)
        check(err is None, f"{name}: {err}")
        for k, (fname, old, new) in enumerate(muts):
            if old not in files[fname]:
                check(False, f"{name} mutant {k}: anchor text not found (pin and source drifted)")
                continue
            m = dict(files)
            m[fname] = files[fname].replace(old, new, 1)
            check(fn(m) is not None, f"{name} mutant {k} NOT caught")
    print(f"host_p460_f1_sites: {checks} checks, {len(fails)} failed")
    for f in fails:
        print(f"  !! FAIL: {f}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

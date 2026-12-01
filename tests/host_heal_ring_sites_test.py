#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Guy Shtainer
"""host_heal_ring_sites_test.py -- P8-S step 1 driver for tests/host_heal_ring_test.c (the shared D7 lockout ring).
The C test itself runs the SHIPPED ring (4 slots) from run_host_tests.py. This driver (a) rebuilds it against scratch copies of
source/savefile.c whose SF_HEAL_SEEN is 8 and 16 (same logic, larger ring: the test is written against RING_CAP) and requires
every one to pass, and (b) builds it against mutants of the real savefile.c and requires each to FAIL."""
import pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = (ROOT / "source" / "savefile.c").read_text()
BASE = ["cc", "-std=c11", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf",
        "-w", "-I", "tests/hostfat", "-I", "lib/fatfs", "-I", "source"]
FILES = ["tests/host_heal_ring_test.c", "tests/hostfat/xcheck.c", "lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c"]


CAPTEST = "s_heal_runs >= 2u * SF_HEAL_MAX"


def run(savefile_text, cap, tag, tmp):
    c = tmp / f"savefile_{tag}.c"
    c.write_text(savefile_text)
    exe = tmp / f"hhr_{tag}"
    cmd = BASE + [f"-DRING_CAP={cap}"] + FILES + [str(c), "-o", str(exe)]
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        print("BUILD FAIL", tag, r.stderr[-400:])
        return None
    p = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True)
    return p.returncode, p.stdout


def main():
    bad = []
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="hhr_p8s_"))
    # savefile.c is compiled from a scratch path: it includes "savefile.h"/"log.h"/"sys.h" from -I source
    anchor = "#define SF_HEAL_SEEN 4"
    if anchor not in SRC:
        print("FAIL anchor SF_HEAL_SEEN missing"); return 1
    for cap in (4, 8, 16):
        text = SRC.replace(anchor, f"#define SF_HEAL_SEEN {cap}")
        if cap != 4:
            # P8 B461: the session cap (2*SF_HEAL_MAX = 16 completed heals) is a separate guard; these larger-ring variants heal
            # more than 16 pairs on purpose, so the cap is switched off in the scratch copy to keep testing the RING only.
            if CAPTEST not in text:
                print("FAIL anchor session cap missing"); return 1
            text = text.replace(CAPTEST, "0", 1)
        r = run(text, cap, f"cap{cap}", tmp)
        ok = r is not None and r[0] == 0 and "all passed" in r[1]
        n = sum(1 for l in (r[1] if r else "").splitlines() if l.startswith("  ring cap"))
        print(("ok   " if ok else "FAIL ") + f"ring cap {cap}: {n} sweep rows, all pass")
        if not ok:
            bad.append(f"cap{cap}"); print((r[1] if r else "")[-1500:])
    muts = {
        "m1 heal_note arms nothing": ("static void heal_note(uint32_t k) { int i;", "static void heal_note(uint32_t k) { return; int i;"),
        "m2 ring never shifts (newest overwrites slot 0)": ("for (i = SF_HEAL_SEEN - 1; i > 0; i--) s_heal_seen[i] = s_heal_seen[i - 1]; s_heal_seen[0] = k;", "s_heal_seen[0] = k;"),
        "m3 heal_seen never true (no lockout)": ("static bool heal_seen(uint32_t k) { int i;", "static bool heal_seen(uint32_t k) { return false; int i;"),
        "m4 oldest not evicted (new key dropped when full)": ("for (i = SF_HEAL_SEEN - 1; i > 0; i--) s_heal_seen[i] = s_heal_seen[i - 1]; s_heal_seen[0] = k;", "if (s_heal_seen[SF_HEAL_SEEN - 1]) return; for (i = SF_HEAL_SEEN - 1; i > 0; i--) s_heal_seen[i] = s_heal_seen[i - 1]; s_heal_seen[0] = k;"),
    }
    for name, (a, b) in muts.items():
        if a not in SRC:
            print("FAIL mutation anchor missing:", name); bad.append(name); continue
        r = run(SRC.replace(a, b, 1), 4, "mut", tmp)
        red = r is not None and (r[0] != 0 or "FAILED" in r[1])
        print(("ok   " if red else "FAIL ") + f"mutant {name} -> {'RED' if red else 'still GREEN'}")
        if not red:
            bad.append(name)
    print("host_heal_ring_sites_test:", "FAILED" if bad else "ring caps 4/8/16 pass and every mutant is caught")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

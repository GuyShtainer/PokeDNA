#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b547_parcel_mutant_test.py -- B547 L2p PARCEL-H mutant: a scratch copy of source/pdna_parcel.c with
`p.count < IP_MAX` changed to `p.count <= IP_MAX` must turn tests/host_parcel_fs_test.c RED on the 16-entry case
(pcl_room true at 16). The clean build must pass first; an anchor that does not apply is an error."""
import pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
FILES = ["source/pdna_parcel.c", "source/pdna_scratch.c", "source/item_parcel.c", "source/savefile.c", "source/log.c",
         "lib/fatfs/ff.c", "lib/fatfs/ffunicode.c", "tests/hostfat/ramdisk.c"]
BASE = ["cc", "-std=c11", "-w", "-DFF_USE_MKFS=1", "-Dsiprintf=sprintf", "-Dsniprintf=snprintf", "-Dvsniprintf=vsnprintf",
        "-I", "tests/hostparcel", "-I", "tests/hostfat", "-I", "lib/fatfs", "-I", "source"]
ANCHOR = "return pcl_read(&p, &bad) >= 0 && p.count < IP_MAX;"
MUTANT = "return pcl_read(&p, &bad) >= 0 && p.count <= IP_MAX;"


def build_run(tmp, tag, mutate):
    srcs = []
    for f in FILES:
        text = (ROOT / f).read_text()
        if mutate and f == "source/pdna_parcel.c":
            if ANCHOR not in text:
                return None, "ANCHOR MISSING"
            p = tmp / f"{tag}_pdna_parcel.c"
            p.write_text(text.replace(ANCHOR, MUTANT, 1))
            srcs.append(str(p))
        else:
            srcs.append(f)
    exe = tmp / f"hpf_{tag}"
    r = subprocess.run(BASE + ["tests/host_parcel_fs_test.c"] + srcs + ["-o", str(exe)], cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        return None, "BUILD FAIL " + r.stderr[-300:]
    p = subprocess.run([str(exe)], cwd=ROOT, capture_output=True, text=True)
    return p, None


def main():
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="b547_pm_"))
    p, err = build_run(tmp, "clean", False)
    ok = err is None and p.returncode == 0
    print(("ok   " if ok else "FAIL ") + "clean build: host_parcel_fs_test passes")
    if not ok:
        print(err or p.stdout[-1500:]); return 1
    p, err = build_run(tmp, "mut", True)
    if err:
        print("FAIL mutant: " + err); return 1
    red = p.returncode != 0 and re.search(r"FAIL: .*16 entries -> no room", p.stdout) is not None
    print(("ok   " if red else "FAIL ") + "mutant `<= IP_MAX` -> " + ("RED (16-entry case)" if red else "SURVIVED"))
    print("host_b547_parcel_mutant_test:", "the 16 case turns RED" if red else "FAILED")
    return 0 if red else 1


if __name__ == "__main__":
    sys.exit(main())

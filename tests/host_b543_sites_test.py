#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b543_sites_test.py -- B543: the Gen-2 map HUD's trainer state word, source pins, each shown RED on a mutant every run.

  S1 gbmk2_objects stores the header's beat flag f2 into GBMK2_C_BEATEN (through gbmk2_flag_set), next to GBMK2_C_LOC.
  S2 gbmk2_hud_sync line c: "Gone" first, then ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, <beaten bit>) for a located TRAINER.
  S3 no new HUD word static: the file spells neither "beaten" nor "ready" and has no k_gm2_hud_beaten/ready.
  S4 the c readers: a trainer's c is read only as GBMK2_C_* bits (hud_sync, objects); the door readers keep c as a warp number.
  S5 GbMk2 is size-asserted (it feeds GBMAP2_LEND_OFF and the B533 C1 panel floor).
Not pinned (step 3 of the brief, gym leaders as script trainers, was not built): the script-trainer call, kind PERSON, '!' prefix.
usage: host_b543_sites_test.py [--mutants]   (the mutants always run; the flag is accepted for the brief's wording)"""
from __future__ import annotations

import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parent.parent / "source" / "pdna_gbmap2.c"
fails: list[str] = []


def strip(t: str) -> str:
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def body(t: str, fn: str) -> str:
    t = strip(t)
    m = re.search(r"(?m)^[A-Za-z_][^;{}\n]*\b" + re.escape(fn) + r"\s*\([^;{]*\)\s*\{", t)
    if not m:
        return ""
    i, d = m.end(), 1
    while i < len(t) and d:
        d += (t[i] == "{") - (t[i] == "}")
        i += 1
    return t[m.start():i]


def s1(t):
    b = body(t, "gbmk2_objects")
    return (bool(re.search(r"m\.c\s*=\s*GBMK2_C_LOC\s*;", b))
            and bool(re.search(r"if\s*\(\s*gbmk2_flag_set\(\s*s\s*,\s*game\s*,\s*f2\s*\)\s*\)\s*m\.c\s*\|=\s*GBMK2_C_BEATEN\s*;", b))
            and "GBMK2_C_STORY" not in b)


def s2(t):
    b = body(t, "gbmk2_hud_sync")
    gone = b.find("else if (m->gone) gbmk2_cpy(c, k_gm2_hud_gonep);")
    word = re.search(r"else if\s*\(\s*m->kind\s*==\s*GBMK2_TRAINER\s*&&\s*\(m->c\s*&\s*GBMK2_C_LOC\)\s*\)\s*"
                     r"gbmk2_cpy\(\s*c\s*,\s*ml_state_word\(\s*ML_LIST_TRAINERS\s*,\s*ML_C_PLAIN\s*,\s*\(m->c\s*&\s*GBMK2_C_BEATEN\)\s*!=\s*0u\s*\)\s*\)\s*;", b)
    return gone >= 0 and word is not None and word.start() > gone


def s3(t):
    c = strip(t)
    return not re.search(r'"!?(beaten|ready)"|k_gm2_hud_(beaten|ready)', c)


def s4(t):
    c = strip(t)
    objs, hud = body(t, "gbmk2_objects"), body(t, "gbmk2_hud_sync")
    # every read of m->c in the HUD is a masked bit test; none is a bare truth test
    hud_ok = hud.count("m->c") == 3 and len(re.findall(r"m->c\s*&\s*GBMK2_C_(LOC|BEATEN)", hud)) == 3
    obj_ok = objs.count("m.c") == 2
    door_ok = ("m.c = wr[2]" in c and "m->c >= 1u && m->c <= dev.n_warps" in c and "(uint8_t)(m->c - 1u)" in c)
    return hud_ok and obj_ok and door_ok


def s5(t):
    return bool(re.search(r"_Static_assert\(\s*sizeof\(GbMk2\)\s*==\s*10u", strip(t))) and "GBMK2_C_BEATEN" in t


def run(t):
    return s1(t), s2(t), s3(t), s4(t), s5(t)


def check(name, ok):
    print(f"  {'ok  ' if ok else 'FAIL'} {name}")
    if not ok:
        fails.append(name)


t = SRC.read_text()
r = run(t)
for n, v in zip(("S1 f2 stored as C_BEATEN", "S2 line c: Gone, then ml_state_word", "S3 no new HUD word static",
                 "S4 c readers: bits for trainers, warp for doors", "S5 size assert"), r):
    check(n, v)


def mut(name, a, b, idx):
    m = t.replace(a, b, 1)
    check(f"{name} goes RED", m != t and run(m)[idx] is False)


mut("M1 f2 not stored", "if (gbmk2_flag_set(s, game, f2)) m.c |= GBMK2_C_BEATEN;", "", 0)
mut("M2 the word on line c dropped", "gbmk2_cpy(c, ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, (m->c & GBMK2_C_BEATEN) != 0u));", "(void)0;", 1)
mut("M3 beaten bit inverted (ready/beaten swapped)", "(m->c & GBMK2_C_BEATEN) != 0u)", "(m->c & GBMK2_C_BEATEN) == 0u)", 1)
mut("M4 a literal HUD word added", "static const char k_gm2_hud_trainer0[]", 'static const char k_gm2_hud_beaten[] = "beaten";\nstatic const char k_gm2_hud_trainer0[]', 2)
mut("M5 trainer c read as a plain flag again", "if (m->c & GBMK2_C_LOC) { siprintf", "if (m->c) { siprintf", 3)
mut("M6 size assert dropped", "_Static_assert(sizeof(GbMk2) == 10u", "_Static_assert(1 == 1", 4)

print("FAILED" if fails else "all ok")
sys.exit(1 if fails else 0)

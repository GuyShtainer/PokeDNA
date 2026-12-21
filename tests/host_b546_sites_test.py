#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B546 sites pin: the Gen-1 map HUD shows a trainer's state ("beaten"/"ready", "!" before a story trainer), gym leaders included.

Pins:
  * GBMK_FL_NUM / _STORY / _BEATEN, the two static asserts (event bits <= 0x1000, sizeof(GbMk) == 10);
  * gbmk_objects: rgm1x_trainer_flag, then the rgm1x_script_trainer fallback with a NULL `at`; the beaten bit comes from
    gbfl_get_in(GBF_G_RED, GBF_EVENT_FLAGS_BASE, f) and is not inverted;
  * gbmk_hud_sync: the word is ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, beaten) with the "!" story prefix, goes to line c when
    the trainer has no toggle, joins line a only when it fits GBMK_HUD_W; it adds no static buffer;
  * the only non-trainer reader of GbMk.flag is the want_flag line of the view.
Usage: host_b546_sites_test.py [gbmap.c]   |   --mutants   runs every mutant on a scratch copy (each must go RED)."""
import re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "source"
args = [a for a in sys.argv[1:] if not a.startswith("--")]
PM = Path(args[0]) if args else SRC / "pdna_gbmap.c"
fails = 0


def check(ok, msg):
    global fails
    print(f"  {msg} {'ok' if ok else 'FAIL'}")
    fails += 0 if ok else 1


def strip(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)


def body(name, text):
    m = re.search(r"^[^\n]*\b" + re.escape(name) + r"\([^;{]*\{\n.*?^}\n", text, re.S | re.M)
    return strip(m.group(0)) if m else ""


def squash(s):
    return re.sub(r"\s+", " ", s)


MUT = {
    "no-script-fallback": ("|| rgm1x_script_trainer(&b->x, &st->hdr, tx, &f, &story, NULL)", ""),
    "no-word-line-c": ("} else if (w[0]) gbmk_cpy(c, w);", "}"),
    "beaten-inverted": ("(gbfl_get_in(s, GBF_G_RED, GBF_EVENT_FLAGS_BASE, f) ? GBMK_FL_BEATEN : 0u)", "(gbfl_get_in(s, GBF_G_RED, GBF_EVENT_FLAGS_BASE, f) ? 0u : GBMK_FL_BEATEN)"),
    "no-story-bang": ('(m->flag & GBMK_FL_STORY) ? "!" : ""', '""'),
    "new-hud-static": ("static bool __attribute__((noinline)) gbmk_hud_sync(", "static char b546_w[12];\nstatic bool __attribute__((noinline)) gbmk_hud_sync("),
    "gbmk-grows": ("  uint8_t  tid;        /* the toggle id", "  uint8_t  pad546, tid;        /* the toggle id"),
    "text-id-mask-1f": ("(uint8_t)(r[5] & 0x3Fu)", "(uint8_t)(r[5] & 0x1Fu)"),
    "word-buf-6": ("char w[12]; w[0] = 0;", "char w[6]; w[0] = 0;"),
    "fit-unchecked": ("strlen(a) + 1u + strlen(w) > GBMK_HUD_W", "0"),
    "other-flag-reader": ("want_flag = (m->kind == GBMK_HIDDEN || m->kind == GBMK_COIN) ? m->flag : m->tid;", "want_flag = (m->kind == GBMK_HIDDEN || m->kind == GBMK_COIN || m->kind == GBMK_TRAINER) ? m->flag : m->tid;"),
}


def run():
    t = PM.read_text()
    code = strip(t)
    check("#define GBMK_FL_NUM    0x0FFFu" in code and "#define GBMK_FL_STORY  0x4000u" in code and "#define GBMK_FL_BEATEN 0x8000u" in code,
          "the three flag-bit masks")
    check("_Static_assert(ROM_GBMAP1_EVENT_BITS <= 0x1000u" in code, "static assert: event numbers fit 12 bits")
    check("_Static_assert(sizeof(GbMk) == 10u" in code, "static assert: GbMk stays 10 bytes")
    # the struct really is the measured size: fields of GbMk
    st = re.search(r"typedef struct \{(.*?)\} GbMk;", code, re.S)
    n8 = len(re.findall(r"\b(?:uint8_t)\b[^;]*;", st.group(1))) if st else -1
    check(st is not None and "uint16_t flag;" in st.group(1) and sum(len(x.split(",")) for x in re.findall(r"uint8_t\s+([^;]*);", st.group(1))) == 7,
          "GbMk = one u16 + seven u8 fields")
    o = squash(body("gbmk_objects", t))
    check("rgm1x_trainer_flag(&b->x, &st->hdr, tx, &f) || rgm1x_script_trainer(&b->x, &st->hdr, tx, &f, &story, NULL)" in o,
          "gbmk_objects: header trainer, then the script-trainer fallback (at = NULL)")
    check("gbfl_get_in(s, GBF_G_RED, GBF_EVENT_FLAGS_BASE, f) ? GBMK_FL_BEATEN : 0u" in o, "beaten bit = the event flag, set when SET")
    check("story ? GBMK_FL_STORY : 0u" in o, "story bit from the script trainer")
    h = squash(body("gbmk_hud_sync", t))
    check("ml_state_word(ML_LIST_TRAINERS, ML_C_PLAIN, (m->flag & GBMK_FL_BEATEN) != 0u)" in h, "the word is the Gen-3 HUD's ml_state_word")
    check('(m->flag & GBMK_FL_STORY) ? "!" : ""' in h, "the story '!' prefix")
    check("m->kind == GBMK_TRAINER && m->flag != 0xFFFFu" in h, "only a located trainer gets a word (0xFFFF tested first)")
    check("} else if (w[0]) gbmk_cpy(c, w);" in h, "no toggle: the word is line c")
    check("strlen(a) + 1u + strlen(w) > GBMK_HUD_W" in h and 'siprintf(t, "%u-%u", (unsigned)m->arg, (unsigned)m->aux)' in h and 'strcat(a, " ")' in h, "toggle: the word always joins line a; a line too long shortens to n-m first (D2)")
    check("char w[12]" in h and "r[5] & 0x3Fu" in o, "R8/R1 pins: word buffer w[12] and the 0x3F text-id mask")
    hs = re.search(r"^[^\n]*gbmk_hud_sync\(", code, re.M)
    pre = code[max(0, hs.start() - 200):hs.start()] if hs else ""
    check(not re.search(r"^static (?!bool|const|void|int|uint)[^(\n]*;", pre, re.M) and "b546" not in code, "no new HUD static")
    readers = [l.strip() for l in code.splitlines() if re.search(r"(?:->|\.)flag\b", l) and "m->flag" in l and "GbMk" not in l]
    other = [l for l in readers if "want_flag" in l]
    check(len(other) == 1 and "GBMK_TRAINER" not in other[0], "want_flag stays the one non-trainer reader of GbMk.flag")


if __name__ == "__main__":
    run()
    if "--mutants" in sys.argv:
        print("mutants:")
        (ROOT / "tmp").mkdir(exist_ok=True)
        raw = (SRC / "pdna_gbmap.c").read_text()
        with tempfile.TemporaryDirectory(dir=str(ROOT / "tmp")) as td:
            for name, (old, new) in MUT.items():
                if raw.count(old) != 1:
                    check(False, f"mutant {name}: the target text occurs {raw.count(old)} times")
                    continue
                f = Path(td) / (name + ".c")
                f.write_text(raw.replace(old, new))
                rc = subprocess.run([sys.executable, str(Path(__file__)), str(f)], capture_output=True, text=True).returncode
                check(rc == 1, f"mutant {name} -> RED (rc={rc})")
    print(f"host_b546_sites_test: {'FAIL' if fails else 'ok'} ({fails} failed)")
    sys.exit(1 if fails else 0)

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b567_f3_sites_test.py -- B567 lane f3 (screens and words): what has no other test.

1. A Secret Base Pokemon opened and left unchanged: the shipped sb_mon_edit is cut out of
   source/pdna_main.c and run against the real pure cores. The summary must get an empty nickname and
   OT (0xFF, not zero bytes), and writing it back must leave the base record byte-equal.
2. Pins on the shape of the other changes. Each pin has a mutant of the shipped text that it must reject.
3. The "Bank not updated" message: the save-settle host test must fail when the message is taken out.
"""
from __future__ import annotations

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from cut_c_fns import cut

ROOT = Path(__file__).resolve().parent.parent
SRC = {n: (ROOT / "source" / n).read_text(errors="replace")
       for n in ("pdna_main.c", "pdna_trainer.c", "pdna_bag.c", "card_bg.h", "pdna_contest.c")}
PURE = ("gen3_secretbase", "gen3_save", "gen3_mon", "gen3_edit", "gen3_box", "gen3_daycare", "gen3_clip",
        "data_tables", "gen3_warp", "gen3_sbmap")

HARNESS = r"""
#include <stdio.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_edit.h"
#include "gen3_box.h"
#include "gen3_secretbase.h"
#include "pdna_layout.h"
#include "data_tables.h"
#define UI_WARN 1
static uint8_t g_sb1[G3_SAVEBLOCK1_BYTES], g_seen[80];
static int g_inspects, g_said;
static bool app_can_edit(void) { return true; }
static void snd_deny(void) {}
static void msg_wait(const char* t, int c, const char* a, const char* b) { (void)t; (void)c; (void)a; (void)b; g_said++; }
/* the summary: nothing is changed, and it says "saved" so that the write-back runs */
static int pdna_inspect(uint8_t* rec, bool is_party, bool can, uint8_t* out, bool* saved, int* card) {
  (void)is_party; (void)can; (void)card;
  g_inspects++;
  memcpy(g_seen, rec, 80);
  memset(out, 0, 100);
  memcpy(out, rec, 80);
  *saved = true;
  return 0;
}
"""

MAIN = r"""
int main(void) {
  uint32_t off = gen3_secret_base_offset(G3_VER_EMERALD);
  uint8_t* r = g_sb1 + off + SB_RECORD;          /* a friend's base, record 1 */
  int bad = 0;
  r[0] = 12; r[2] = 0xBB; r[3] = 0xFF;
  for (int i = 0; i < 2; i++) {
    uint32_t pid = 0x9E3779B9u * (uint32_t)(i + 1);
    memcpy(r + 0x34 + 4 * i, &pid, 4);
    uint16_t mv = (uint16_t)(33 + i), sp = (uint16_t)(25 + i), item = (uint16_t)(13 + i);
    memcpy(r + 0x4C + 8 * i, &mv, 2);
    memcpy(r + 0x7C + 2 * i, &sp, 2);
    memcpy(r + 0x88 + 2 * i, &item, 2);
    r[0x94 + i] = (uint8_t)(37 + i);
    r[0x9A + i] = 84;
  }
  uint8_t before[SB_RECORD];
  memcpy(before, r, SB_RECORD);
  SbRecord b;
  if (!sb_parse(g_sb1, off, 1, &b)) { printf("FAIL the record does not parse\n"); return 1; }
  bool dirty = false, told = false;
  sb_mon_edit(&b, off, 1, &dirty, &told);
  if (g_inspects != 1) { printf("FAIL the summary opened %d times\n", g_inspects); bad++; }
  if (g_said) { printf("FAIL the unchanged Pokemon was refused\n"); bad++; }
  for (int i = 0x08; i < 0x12; i++) if (g_seen[i] != 0xFF) { printf("FAIL nickname byte %d is %02X\n", i, g_seen[i]); bad++; break; }
  for (int i = 0x14; i < 0x1B; i++) if (g_seen[i] != 0xFF) { printf("FAIL OT byte %d is %02X\n", i, g_seen[i]); bad++; break; }
  if (memcmp(before, r, SB_RECORD)) { printf("FAIL the base record changed\n"); bad++; }
  if (bad == 0) printf("open and close leaves the base byte-equal\n");
  return bad ? 1 : 0;
}
"""


def run_mon(tmp: Path, objs: list[str], main_src: str, tag: str) -> tuple[int, str]:
    body = "\n".join(cut(main_src, n) for n in ("sb_mon_from_rec", "sb_own_warn", "sb_mon_edit"))
    c_file = tmp / f"{tag}.c"
    c_file.write_text(HARNESS + body + MAIN)
    exe = tmp / tag
    c = subprocess.run(["cc", "-std=c11", "-w", "-I", str(ROOT / "source"), str(c_file), *objs, "-o", str(exe)],
                       capture_output=True, text=True)
    if c.returncode:
        return 99, c.stderr[:2000]
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    return r.returncode, r.stdout


# ---- source pins ------------------------------------------------------------
def fn(src: str, name: str) -> str:
    return cut(src, name)


def case_blocks(src: str) -> list[str]:
    """The text from each `case CARDF_x/TF_x:` label to the next case label."""
    parts = re.split(r"(?=\bcase (?:CARDF|TF)_[A-Z]+:)", src)
    return [p for p in parts if re.match(r"case (?:CARDF|TF)_[A-Z]+:", p)]


def pin_identity(s: str) -> bool:
    """Every name, sex, ID and SID edit passes the check, before the change; only sex says `true`."""
    n = 0
    for block in case_blocks(s):
        m = re.search(r"\bpk_set_(trainer_name|trainer_id|gender)\(", block)
        if not m:
            continue
        g = re.search(r"\bid_edit_ok\([^)]*?, (true|false)\)", block[:m.start()])
        if not g or (g.group(1) == "true") != (m.group(1) == "gender"):
            return False
        n += 1
    return n == 7


def ordered(text: str, *needles: str) -> bool:
    at = 0
    for n in needles:
        at = text.find(n, at)
        if at < 0:
            return False
        at += len(n)
    return True


def pin_step_names(s: str) -> bool:
    ok = ordered(fn(s, "app_release"), 'app_step_begin("Release");', "commit()", "app_step_end();")
    ok = ok and ordered(fn(s, "app_commit_named"), "app_step_begin(name);", "commit()", "app_step_end();")
    ok = ok and 'app_commit_named("Change item", commit)' in s
    ok = ok and "*ok = app_commit_named(name, commit);" in fn(s, "app_item_commit")    # f8: take and give share one writer
    ok = ok and 'app_item_commit(rec, out, is_party, is_bank, "Take item", commit, &ok)' in s
    ok = ok and 'app_item_commit(rec, out, is_party, is_bank, dst_old ? "Swap item" : "Give item", commit, &ok)' in s   # f7: the run's two give names
    ok = ok and s.count('app_step_begin("Paste");') == 2
    ok = ok and len(re.findall(r'app_step_begin\("(?:Paste|Duplicate)"\);\n[^\n]*app_commit_with_dex\([^\n]*\n\s*app_step_end\(\);', s)) == 3
    return ok


def pin_bag_list(s: str) -> bool:
    body = fn(s, "draw_list")
    return ("L->list_y1 - L->list_y0" not in body
            and "pane_restore(bg, L, g, y - BAG_ROW_TEXT, BAG_ROW_H);" in fn(s, "draw_row")
            and ordered(body, "draw_row(", "int below =", "draw_box(L, sel - top);"))


def pin_bag_anim(s: str) -> bool:
    body = fn(s, "pocket_anim")
    art = body[:body.index("#else")]
    return ordered(art, "rom_bag_sprite_stage(", "bg_restore(", "rom_bag_sprite_blit(")


def pin_summary_lines(s: str) -> bool:
    """f3-15: every help line of the record summary ends above the footer row."""
    ys = [int(y) for y in re.findall(r"ui_ptext(?:_fit)?\(4, (\d+),", fn(s, "render_record_summary"))]
    return bool(ys) and max(ys) + 8 <= 152


def pin_footers(s: str) -> bool:
    return all(m in s for m in ("PDNA_FOOT_COUNT_LOCK", "PDNA_FOOT_COUNT)", "PDNA_FOOT_NFLAGS", "PDNA_FOOT_PBCASE",
                                "PDNA_FOOT_TICKETS", "PDNA_FOOT_BASES_EDIT", "PDNA_FOOT_MIRAGE_NONE"))


def pin_note_on_yard(s: str) -> bool:
    return "if (sel == S_YARD) ui_ptext(PDNA_SET_HELP_X, PDNA_SET_NOTE_Y, UI_DIM, PDNA_SET_NOTE);" in s and \
        s.count("PDNA_SET_NOTE)") == 1


def pin_gb_refusal(s: str) -> bool:
    return ordered(s, "save_kind >= SE_KIND_GEN1 && (av == NAV_BANK_ONLY || av == NAV_COMING_SOON)",
                   "msg_wait(PDNA_NAV_T_G3ONLY,", "return;")


def pin_second_copy_word(s: str) -> bool:
    return ordered(s, "const char* cq = PDNA_SET_CLEAR_Q;", "if (g_second_flags & SECOND_WHOLE) cq = PDNA_SET_CLEAR_Q2;",
                   'app_confirm("Delete ALL backups?", cq)')


def pin_export_name(s: str) -> bool:
    return 'msg_wait("EXPORTED", UI_OK, nm ? nm + 1 : path,' in s


def pin_steps_heading(s: str) -> bool:
    m = re.search(r'"GAME RECORDS"\);(.*?)siprintf\(line, "Battles', s, re.S)
    return bool(m) and m.group(1).count("y += 9;") == 1 and "234 - 8 * (int)strlen(line)" in m.group(1)


def pin_ruby_rects(s: str) -> bool:
    rs = s[s.index("/* PK_RS */ { 0,"):s.index("/* PK_EMERALD */ { 1,")]
    return bool(re.search(r"\[CARDF_MONEY\]\s*=\s*\{\s*13,\s*64,\s*121,\s*16 \}", rs)
                and re.search(r"\[CARDF_TIME\]\s*=\s*\{\s*13,\s*97,\s*121,\s*16 \}", rs))


def pin_bag_count(s: str) -> bool:
    return "right -= ui_ptext_w(q) + 4;" in fn(s, "draw_row")


# (name, file, pin, text to replace, replacement)
PINS = [
    ("identity check on every edit (name)", "pdna_trainer.c", pin_identity,
     "if (id_edit_ok(sb1, game, name, gender, tid, sid, false) && osk_input", "if (osk_input"),
    ("identity check on the card's sex", "pdna_trainer.c", pin_identity,
     "if (!id_edit_ok(sb1, game, name, *gender, *tid, *sid, true)) break;", ""),
    ("identity: sex is not warned as a new ID", "pdna_trainer.c", pin_identity,
     "if (id_edit_ok(sb1, game, name, gender, tid, sid, true) &&", "if (id_edit_ok(sb1, game, name, gender, tid, sid, false) &&"),
    ("History names a release", "pdna_main.c", pin_step_names,
     'app_step_begin("Release");', ""),
    ("History names an item change", "pdna_main.c", pin_step_names,
     'return app_commit_named("Change item", commit);', "return commit ? commit() : false;"),
    ("History names a duplicate", "pdna_main.c", pin_step_names,
     'app_step_begin("Duplicate");', ""),
    ("bag list keeps its pane", "pdna_bag.c", pin_bag_list,
     "  int i;\n", "  int i;\n  bg_restore(bg, L->list_x0, L->list_y0, 9, L->list_y1 - L->list_y0);\n"),
    ("bag picture decoded before the clear", "pdna_bag.c", pin_bag_anim,
     "bool staged = rom_bag_sprite_stage(g, female, pocket);", "bool staged = true;"),
    ("bag count column", "pdna_bag.c", pin_bag_count,
     "right -= ui_ptext_w(q) + 4;", "right -= 4;"),
    ("record summary lines above the footer", "pdna_main.c", pin_summary_lines,
     "ui_ptext(4, 142, UI_DIM,", "ui_ptext(4, 145, UI_DIM,"),
    ("footers come from the layout words", "pdna_main.c", pin_footers,
     "PDNA_FOOT_TICKETS", '"A grant"'),
    ("yard note only on its row", "pdna_main.c", pin_note_on_yard,
     "if (sel == S_YARD) ui_ptext(PDNA_SET_HELP_X", "ui_ptext(PDNA_SET_HELP_X"),
    ("Game Boy save refusal", "pdna_main.c", pin_gb_refusal,
     "msg_wait(PDNA_NAV_T_G3ONLY,", "msg_wait(PDNA_NAV_T_SOON,"),
    ("delete backups names the second copy", "pdna_main.c", pin_second_copy_word,
     "cq = PDNA_SET_CLEAR_Q2;", "cq = PDNA_SET_CLEAR_Q;"),
    ("export shows the file name", "pdna_main.c", pin_export_name,
     "nm ? nm + 1 : path,", "path,"),
    ("Steps on the heading line", "pdna_trainer.c", pin_steps_heading,
     "ui_text(234 - 8 * (int)strlen(line), y, UI_TEXT, line); y += 9;",
     "ui_text(10, y += 9, UI_TEXT, line); y += 9;"),
    ("Ruby cursor boxes", "card_bg.h", pin_ruby_rects, "13,  97, 121, 16", "13,  99, 121, 17"),
]


def main() -> int:
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        objs = []
        for name in PURE:
            o = tmp / f"{name}.o"
            subprocess.run(["cc", "-std=c11", "-I", str(ROOT / "source"), "-c", str(ROOT / "source" / f"{name}.c"),
                            "-o", str(o)], check=True)
            objs.append(str(o))

        src = SRC["pdna_main.c"]
        rc, out = run_mon(tmp, objs, src, "mon")
        print(("  ok   " if rc == 0 else "  FAIL ") + "base Pokemon open/close: " + out.strip())
        bad += rc != 0
        for tag, old in (("nonick", "memset(e.raw + 0x08, 0xFF, 10);"), ("noot", "memset(e.raw + 0x14, 0xFF, 7);")):
            assert src.count(old) == 1, old
            rc, out = run_mon(tmp, objs, src.replace(old, ""), tag)
            print(("  ok   " if rc == 1 else "  FAIL ") + f"mutant {tag} is RED (rc={rc})")
            bad += rc != 1

        for name, file, pin, old, new in PINS:
            s = SRC[file]
            if old not in s:
                print(f"  FAIL {name}: the mutant's text is not in {file}")
                bad += 1
                continue
            good = pin(s)
            red = not pin(s.replace(old, new, 1))
            print(("  ok   " if good and red else "  FAIL ") + f"{name}: pin {'holds' if good else 'BROKEN'}, "
                  f"mutant {'RED' if red else 'SURVIVED'}")
            bad += not (good and red)

        call = "if (left) app_bankcopy_msg(left);"
        assert src.count(call) == 1
        mutated = tmp / "pdna_main_mutant.c"
        mutated.write_text(src.replace(call, "(void)left;"))
        r = subprocess.run([sys.executable, str(ROOT / "tests" / "host_save_settle_test.py")],
                           env={**os.environ, "PDNA_MAIN_C": str(mutated)}, capture_output=True, text=True, timeout=600)
        red = r.returncode != 0 and "app_bankcopy_msg" not in r.stderr
        print(("  ok   " if red else "  FAIL ") + f"mutant without the Bank message is RED (rc={r.returncode})")
        bad += not red

    print("host_b567_f3_sites_test: " + ("all checks hold" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

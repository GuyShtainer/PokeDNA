#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""B559: the second-copy DECISIONS, run. The writer has its own host suites and host_second_sites_test pins the call order; this
one cuts the real functions out of pdna_main.c (the open check and its two helpers, app_second_begin / _heal, the exit prompt
with its discard, the clear row's condition), compiles them over a small model of the card and runs a
table. Then every fix is undone in the text, and its row must fail."""
import sys as _sys, pathlib as _pl
_sys.path.insert(0, str(_pl.Path(__file__).resolve().parent.parent / "tools"))
import pdna_paths  # noqa: E402,F401
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from host_second_sites_test import DEF, TAIL, strip_comments  # noqa: E402

R = Path(__file__).resolve().parent.parent
FUNCS = ["second_sav_whole", "app_second_begin", "second_saved", "app_second_heal", "app_discard_staged",
         "app_item_close_ok", "flush_on_exit", "second_sav_size", "second_notice", "second_nofix_notice", "second_open_proof", "second_open_question",
         "second_open_check"]

HEAD = r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "save_place.h"
#include "save_second.h"
#define G3_SAVE_FILE_SIZE 131072
#define LOG_PATH "log"
#define UI_WARN 0
#define PDNA_TORN_TITLE "TORN"
#define PDNA_TORN_L1 ""
#define PDNA_TORN_L2 ""
#define PDNA_FIXED_TITLE "FIXED"
#define PDNA_FIXED_L1 ""
#define PDNA_FIXED_L2 ""
#define PDNA_NOFIX_TITLE "NOFIX"
#define PDNA_NOFIX_L1 ""
#define PDNA_NOFIX_L2 ""
#define PDNA_COPYFAIL_TITLE "COPYFAIL"
#define PDNA_COPYFAIL_L2 ""
#define PDNA_USECOPY_TITLE "USECOPY"
#define PDNA_USECOPY_L1 ""
#define PDNA_CARRY_CLOSE_T "CARRY"
#define PDNA_CARRY_CLOSE_L1 ""
@FLAGS@
typedef enum { OPEN_ON = 0, OPEN_AGAIN, OPEN_LEAVE } OpenStep;
typedef uint32_t FSIZE_t;
typedef struct { FSIZE_t fsize; } FILINFO;
enum { FR_OK = 0 };
static uint8_t g_second_flags, g_save[4], g_pc[4];
static uint32_t g_save_size;
static char g_path[64];
static struct { bool damaged_fallback; int slot; } g_vinfo;
static int g_img, g_rec;

/* the card: which save each file holds (0 = no file, BROKEN = does not load) */
enum { BROKEN = 99 };
static int c_sav, c_copy, c_kept, c_bak, c_size, n_card, motor, n_unpaused, n_undo, n_drop, n_cleardel, n_afterdisc;
static bool c_proof, c_ro, c_statfail, f_repair, f_alias, f_restore, f_backup, f_keep, f_save, f_read, a_yes;
static SsState c_state;
static char said[128];

static void card(void) { n_card++; if (!motor) n_unpaused++; }
static void rmbl_pause(void) { motor++; }
static void rmbl_resume(void) { motor--; }
static void say(const char* t) { if (motor) n_unpaused += 100; strcat(said, t); strcat(said, " "); }
static void msg_wait(const char* t, int c, const char* a, const char* b) { (void)c; (void)a; (void)b; say(t); }
static bool app_confirm(const char* t, const char* l) { (void)l; say(t); return a_yes; }
static void hb_pause(void) {} static void hb_resume(void) {} static void perf_span_pause(void) {} static void perf_span_resume(void) {}
static void snd_error(void) {} static void app_log_flush(void) {} static void log_flush_to_sd(const char* p) { (void)p; }
#define log_line(...) ((void)0)
const char* sf_status_str(SfStatus s) { (void)s; return "?"; }
static bool cart_writable(void) { return !c_ro; }
static bool pdna_gen12_size_is_gb(uint32_t sz) { return sz >= 32768u && sz <= 32816u; }
static int f_stat(const char* p, FILINFO* fi) { (void)p; fi->fsize = (FSIZE_t)c_size; return c_statfail ? 1 : FR_OK; }
SsState ss_state(const uint8_t* b, uint32_t n) { (void)b; (void)n; return c_sav == BROKEN ? c_state : SS_WHOLE; }
SfSecond sf_second_check(const char* p, uint32_t n) { (void)p; (void)n; card(); return !c_copy ? SF_SECOND_NONE : c_proof ? SF_SECOND_PROOF : SF_SECOND_COPY; }
SfStatus sf_second_repair(const char* p) { (void)p; card(); if (f_alias) return SF_ERR_ALIAS; if (f_repair || !c_copy) return SF_ERR_WRITE; c_sav = c_copy; return SF_OK; }
SfStatus sf_second_restore(const char* p, uint8_t* b, uint32_t n) { (void)p; (void)b; (void)n; card(); if (f_restore) { c_sav = BROKEN; return SF_ERR_WRITE; } c_sav = c_copy; return SF_OK; }
SfStatus sf_second_keep(const char* p) { (void)p; card(); if (f_keep) return SF_ERR_WRITE; if (c_copy) { c_kept = c_copy; c_copy = 0; } return SF_OK; }
void sf_second_clear(const char* p) { (void)p; c_copy = c_kept = 0; }
SfStatus sf_second_save(const char* p, const uint8_t* i, uint32_t n, int s, bool sh) { (void)p; (void)n; (void)s; (void)sh; card(); if (f_save) return SF_ERR_WRITE; c_copy = i[0]; return SF_OK; }
SfStatus sf_backup(const char* p, char* o, uint32_t n) { (void)p; (void)o; (void)n; card(); if (f_backup) return SF_ERR_WRITE; c_bak = c_sav; return SF_OK; }
SfStatus sf_read_full(const char* p, uint8_t* b, uint32_t cap, uint32_t* got) { (void)p; (void)cap; card(); if (f_read) return SF_ERR_READ; b[0] = (uint8_t)c_sav; *got = g_save_size; return SF_OK; }
static int second_shadow(const char* p, uint8_t* i, int s) { (void)p; (void)i; (void)s; return 1; }
static int gen3_read_pc_storage(const uint8_t* s, int slot, uint8_t* pc) { (void)s; (void)slot; (void)pc; return 0; }
static void imgf_clear(int* g) { (void)g; } static void imgf_partial_clear(int* g) { (void)g; }
static bool imgf_exit_prompt(int* g) { (void)g; return true; } static const char* imgf_exit_line(int* g) { (void)g; return ""; }
static void jrnapp_after_discard(int* r) { (void)r; n_afterdisc++; }
static void app_journal_rest(void) {}
static bool app_xfer_pending(void) { return true; } static bool app_xfer_promote(void) { return true; } static bool app_xfer_save_now(void) { return true; }
static void app_xfer_pending_undo(void) { n_undo++; } static void app_xfer_pending_drop(void) { n_drop++; }
static int pdna_bank_flush_deletions(void) { return 0; } static void app_bankcopy_msg(int kept) { (void)kept; say("Bank not updated"); } static void pdna_bank_cancel_deletions(void) { n_cleardel++; }
static bool s_xd_landed;
static bool g_item_held;   /* an item taken off a Pokemon and not given yet */
static void app_flushfail_msg(int k) { (void)k; }
'''

TAIL_C = r'''
static void clear_row(void) { @CLEAR@ }
static void after_parse(void) { @PARSED@ }

static int bad;
#define CK(tag, c) do { if (!(c)) { bad++; printf("RED %s: %s [said %s flags %d sav %d copy %d kept %d]\n", tag, #c, said, g_second_flags, c_sav, c_copy, c_kept); } } while (0)
static void fresh(int sav, int copy, SsState st, uint32_t size) {
  c_sav = sav; c_copy = copy; c_state = st; c_size = (int)size; c_kept = c_bak = n_card = motor = n_unpaused = 0;
  n_undo = n_drop = n_cleardel = n_afterdisc = 0;
  c_proof = c_ro = c_statfail = f_repair = f_alias = f_restore = f_backup = f_keep = f_save = f_read = a_yes = false;
  g_second_flags = 0; g_save[0] = (uint8_t)sav; g_save_size = size; said[0] = 0;
  memset(&g_vinfo, 0, sizeof g_vinfo); strcpy(g_path, "/a.sav");
}
/* view_save's loop: at most two passes */
static OpenStep open_it(bool rd_failed) {
  OpenStep s = OPEN_LEAVE;
  for (int i = 0; i < 2; i++) { s = second_open_check(g_path, rd_failed ? 0 : g_save_size, rd_failed && i == 0); if (s != OPEN_AGAIN) break; }
  return s;
}
/* a save as the two save functions do it: put: 0 = done, 1 = torn, 2 = refused after the copy */
static bool save_it(int id, int put) {
  SfStatus why = SF_OK;
  g_save[0] = (uint8_t)id;
  rmbl_pause(); const bool ready = app_second_begin(g_path, g_save, g_save_size, 0, &why); rmbl_resume();
  if (!ready) { if (why == SF_ERR_TORN) g_second_flags |= SECOND_TORN; return false; }
  if (put == 1) { c_sav = BROKEN; g_second_flags |= SECOND_TORN; return false; }
  if (put == 2) return false;
  c_sav = id; second_saved(); return true;
}
#define G3 131072u
#define GB 32768u

static void t_open(void) {
  fresh(1, 2, SS_WHOLE, G3);
  CK("O1 whole", open_it(false) == OPEN_ON && !n_card && !said[0]);
  fresh(BROKEN, 2, SS_UNKNOWN, 5000);
  CK("O2 unknown", open_it(false) == OPEN_ON && !n_card && !said[0]);
  for (int gb = 0; gb < 2; gb++) {
    const uint32_t sz = gb ? GB : G3;
    fresh(BROKEN, 2, SS_DEAD, sz); a_yes = true;
    CK("O3 read error never asks", open_it(true) == OPEN_ON && !said[0] && c_sav == BROKEN);
    fresh(BROKEN, 2, SS_DEAD, sz); c_proof = true;
    CK("O4 read error with proof repairs", open_it(true) == OPEN_ON && c_sav == 2 && !strcmp(said, "FIXED "));
    fresh(BROKEN, 0, SS_DEAD, sz);
    CK("O5 no copy", open_it(false) == OPEN_ON && !said[0]);
    fresh(BROKEN, 2, SS_LOADS, sz); a_yes = true;
    CK("O6 an older slot loads: no question", open_it(false) == OPEN_ON && !said[0] && c_sav == BROKEN);
    CK("O6 the Gen 3 text only", !!(g_second_flags & SECOND_COPY) == !gb);
    fresh(BROKEN, 2, SS_LOADS, sz); c_proof = true;
    CK("O7 proof repairs without a question", open_it(false) == OPEN_ON && c_sav == 2 && !strcmp(said, "FIXED ") && !n_unpaused);
    fresh(BROKEN, 2, SS_DEAD, sz); c_proof = c_ro = true;
    CK("O8 proof, card not writable", open_it(false) == OPEN_ON && c_sav == BROKEN && !strcmp(said, "NOFIX "));
    fresh(BROKEN, 2, SS_DEAD, sz); c_proof = f_repair = true;
    CK("O9 repair fails", open_it(false) == OPEN_LEAVE && c_copy == 2 && !strcmp(said, "NOFIX "));
    fresh(BROKEN, 2, SS_DEAD, sz); c_proof = f_alias = true;
    CK("O10 second name: written whole", open_it(false) == OPEN_ON && c_sav == 2 && !strcmp(said, "FIXED "));
    fresh(BROKEN, 2, SS_DEAD, sz); a_yes = true;
    CK("O11 yes", open_it(false) == OPEN_ON && c_sav == 2 && c_bak == BROKEN && !strcmp(said, "USECOPY ") && !n_unpaused);
    CK("O11 the copy is the save now: nothing to keep", !(g_second_flags & SECOND_KEEP));
    fresh(BROKEN, 2, SS_DEAD, sz);
    CK("O12 no", open_it(false) == OPEN_ON && c_sav == BROKEN && c_copy == 2 && !c_bak);
    fresh(BROKEN, 2, SS_DEAD, sz); c_ro = a_yes = true;
    CK("O13 not writable: not asked", open_it(false) == OPEN_ON && !said[0]);
    fresh(BROKEN, 2, SS_DEAD, sz); a_yes = f_backup = true;
    CK("O14 backup fails: nothing written", open_it(false) == OPEN_LEAVE && c_sav == BROKEN && c_copy == 2 && !strcmp(said, "USECOPY COPYFAIL "));
    fresh(BROKEN, 2, SS_DEAD, sz); a_yes = f_restore = true;
    CK("O15 restore fails: the copy stays", open_it(false) == OPEN_LEAVE && c_copy == 2 && !strcmp(said, "USECOPY NOFIX "));
  }
  fresh(BROKEN, 2, SS_DEAD, G3); c_statfail = true;
  CK("O16 no answer from the card", open_it(true) == OPEN_ON && !n_card && !said[0]);
  fresh(BROKEN, 2, SS_DEAD, G3); strcpy(g_path, "/pokedna/SECOND/a.sav"); c_proof = a_yes = true;
  CK("O17 copy folder, any case", open_it(false) == OPEN_ON && (g_second_flags & SECOND_RO) && !n_card && !said[0]);
}

/* "Delete ALL backups" may only take the copy when the .sav itself is whole */
static void t_clear(void) {
  for (int gb = 0; gb < 2; gb++) {
    const uint32_t sz = gb ? GB : G3;
    fresh(1, 2, SS_WHOLE, sz); (void)open_it(false); clear_row();
    CK("C1 a whole save: the copy goes", !c_copy);
    fresh(BROKEN, 2, SS_LOADS, sz); g_vinfo.damaged_fallback = true; (void)open_it(false); after_parse(); clear_row();
    CK("C2 an older slot open: the copy stays", c_copy == 2);
    fresh(BROKEN, 2, SS_DEAD, sz); (void)open_it(false); after_parse(); clear_row();
    CK("C3 answered no: the copy stays", c_copy == 2);
    fresh(BROKEN, 2, SS_DEAD, sz); c_proof = c_ro = true; (void)open_it(false); clear_row();
    CK("C4 not repaired: the copy stays", c_copy == 2);
    fresh(1, 0, SS_WHOLE, sz); (void)open_it(false); (void)save_it(3, 1); clear_row();
    CK("C5 torn: the copy stays", c_copy == 3);
    fresh(1, 0, SS_WHOLE, sz); (void)open_it(false); (void)save_it(3, 2); c_sav = 0; clear_row();
    CK("C6 the whole-file way lost the .sav: the copy stays", c_copy == 3);
    (void)save_it(4, 0); clear_row();
    CK("C7 saved: the copy goes", c_sav == 4 && !c_copy);
  }
}

/* the next save must set an unproven copy aside, not write over it */
static void t_keep(void) {
  for (int gb = 0; gb < 2; gb++) {
    const uint32_t sz = gb ? GB : G3;
    fresh(BROKEN, 2, SS_LOADS, sz); g_vinfo.damaged_fallback = true; (void)open_it(false); after_parse(); (void)save_it(3, 0);
    CK("K1 an older slot loads", c_kept == 2 && c_copy == 3);
    fresh(BROKEN, 2, SS_DEAD, sz); (void)open_it(false); after_parse(); (void)save_it(3, 0);
    CK("K2 answered no", c_kept == 2 && c_copy == 3);
    fresh(BROKEN, 2, SS_LOADS, sz); g_vinfo.damaged_fallback = true; (void)open_it(false); after_parse(); f_keep = true;
    CK("K3 it cannot be set aside: no save", !save_it(3, 0) && c_copy == 2);
  }
  fresh(BROKEN, 2, SS_LOADS, G3); (void)open_it(false); after_parse(); (void)save_it(3, 0);
  CK("K4 only the older slot is damaged: not kept", !c_kept);
}

/* the exit prompt, answer B */
static void t_exit(void) {
  fresh(1, 0, SS_WHOLE, G3); (void)open_it(false); flush_on_exit();
  CK("X1 plain discard: the transfer never happened", n_undo == 1 && !n_drop && n_cleardel == 1 && n_afterdisc == 1 && !said[strlen("Save changes? ")]);
  fresh(1, 0, SS_WHOLE, G3); (void)open_it(false); (void)save_it(3, 1); flush_on_exit();
  CK("X2 torn, repaired: the card has the edit, the ledger entry stays", c_sav == 3 && n_drop == 1 && !n_undo);
  CK("X2 the bank originals stay", n_cleardel == 1);
  CK("X2 said", strstr(said, "FIXED") != 0 && g_save[0] == 3);
  fresh(1, 0, SS_WHOLE, G3); (void)open_it(false); (void)save_it(3, 1); f_repair = true; flush_on_exit();
  CK("X3 still torn: the entry stays, nothing is read", n_drop == 1 && !n_undo && !n_afterdisc && c_copy == 3 && strstr(said, "TORN") != 0);
  fresh(1, 0, SS_WHOLE, G3); (void)open_it(false); (void)save_it(3, 1); f_save = true; (void)save_it(4, 0); flush_on_exit();
  CK("X4 repaired by a save that failed: the entry stays", c_sav == 3 && n_drop == 1 && !n_undo);
  CK("X4 the repair is said", strstr(said, "FIXED") != 0);
  said[0] = 0;
  CK("X4 once", app_second_heal(g_path) && !said[0]);
  fresh(1, 0, SS_WHOLE, G3); (void)open_it(false); (void)save_it(3, 1); (void)save_it(4, 0); flush_on_exit();
  CK("X5 repaired and saved: a later discard is a plain one", c_sav == 4 && n_undo == 1 && !n_drop && !strstr(said, "FIXED"));
  fresh(1, 0, SS_WHOLE, G3); (void)open_it(false); g_item_held = true;
  CK("X6 a carried item, no: the save stays open, nothing is asked or thrown away",
     !flush_on_exit() && !strcmp(said, "CARRY ") && !n_undo && !n_drop && !n_cleardel && !n_afterdisc);
  g_item_held = false;
}

int main(void) {
  t_open(); t_clear(); t_keep(); t_exit();
  printf("%d red\n", bad);
  return bad ? 1 : 0;
}
'''


def cut(text, name):
    """The DEFINITION of `name`, head and body; text is comment-free."""
    for m in re.finditer(DEF + name + TAIL, text, re.M):
        i, depth = m.end() - 1, 0
        for j in range(i, len(text)):
            depth += (text[j] == "{") - (text[j] == "}")
            if depth == 0:
                return text[m.start():j + 1]
    raise SystemExit(f"host_second_open_test: {name} not found in pdna_main.c")


def one(rx, text, what):
    m = re.findall(rx, text)
    assert len(m) == 1, f"{what}: {len(m)} matches"
    return m[0]


def run(main_c, app_h, tmp):
    main_c = strip_comments(main_c)
    flags = one(r"enum \{ SECOND_TORN[^}]*\};", strip_comments(app_h), "the flags")
    clear = one(r"if \([^;\n]*\) sf_second_clear\(g_path\);", main_c, "the clear row")
    parsed = one(r"if \(!g_vinfo\.damaged_fallback[^;{]*g_second_flags &= [^;]*;", main_c, "the parsed line")
    code = HEAD.replace("@FLAGS@", flags) + "\n".join(cut(main_c, f) for f in FUNCS)
    code += TAIL_C.replace("@CLEAR@", clear).replace("@PARSED@", parsed)
    c, exe = Path(tmp) / "t.c", Path(tmp) / "t"
    c.write_text(code)
    r = subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Werror", "-I", str(R / "source"),
                        "-o", str(exe), str(c)], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("host_second_open_test: does not compile\n" + r.stderr[:3000])
    return subprocess.run([str(exe)], capture_output=True, text=True, timeout=30).stdout


# (label, the row that must go red, the text of the fix, the text without it)
MUTANTS = [
    ("the clear row asks only about TORN", "C2", "if (g_second_flags & SECOND_WHOLE) sf_second_clear", "if (!(g_second_flags & SECOND_TORN)) sf_second_clear"),
    ("a begin leaves WHOLE set", "C6", "~(SECOND_SHADOW | SECOND_WHOLE);", "~SECOND_SHADOW;"),
    ("a whole open is not noted", "C1", "if (state == SS_WHOLE) g_second_flags |= SECOND_WHOLE;", ""),
    ("KEEP for the Gen 3 text only", "K1", "  g_second_flags |= SECOND_KEEP; ", "  if (state == SS_LOADS && !pdna_gen12_size_is_gb(sz)) g_second_flags |= SECOND_KEEP; "),
    ("KEEP dropped with no slot damaged", "K2", "if (!g_vinfo.damaged_fallback && (g_second_flags & SECOND_COPY))", "if (!g_vinfo.damaged_fallback)"),
    ("KEEP stays after the restore", "O11", "  g_second_flags &= (uint8_t)~SECOND_KEEP;         /*", "  /*"),
    ("the exit always undoes the transfer", "X2", "if (may_hold) app_xfer_pending_drop();", "if (0 && may_hold) app_xfer_pending_drop();"),
    ("HEALED never set", "X4", "((g_second_flags & ~SECOND_TORN) | SECOND_HEALED)", "(g_second_flags & ~SECOND_TORN)"),
    ("HEALED outlives a good save", "X5", "((g_second_flags & ~SECOND_HEALED) | SECOND_WHOLE)", "(g_second_flags | SECOND_WHOLE)"),
    ("a carried item is not asked about", "X6", "if (g_item_held && !app_confirm(", "if (0 && !app_confirm("),
    ("a read error asks", "O3", "SsState state = SS_UNKNOWN;", "SsState state = SS_DEAD;"),
    ("repair without proof", "O6", "if (found == SF_SECOND_PROOF) return", "if (found != SF_SECOND_NONE) return"),
    ("asked on a card that cannot be written", "O13", "state == SS_DEAD && cart_writable()", "state == SS_DEAD"),
    ("the copy folder compared by case", "O17", "strncasecmp(path, SS_DIR", "strncmp(path, SS_DIR"),
]


def main():
    main_c, app_h = (R / "source/pdna_main.c").read_text(), (R / "source/pdna_app.h").read_text()
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        out = run(main_c, app_h, tmp)
        print(out.strip())
        bad += out.strip() != "0 red"
        for label, row, new, old in MUTANTS:
            assert main_c.count(new) == 1, f"mutant anchor: {label}: {main_c.count(new)}"
            red = sorted({ln.split()[1].rstrip(":") for ln in run(main_c.replace(new, old), app_h, tmp).splitlines() if ln.startswith("RED ")})
            hit = row in red
            bad += not hit
            print(("  ok   " if hit else "  FAIL ") + f"{label}: {'RED' if hit else 'SURVIVED'} (red: {red})")
    # the one line outside the cut functions: the lock ends when the save is left
    leave = re.search(r"view_save\(path\);\s*g_second_flags &= \(uint8_t\)~SECOND_RO;", strip_comments(main_c)) is not None
    print(("  ok   " if leave else "  FAIL ") + "leaving a save ends the copy folder's lock")
    bad += not leave
    print("host_second_open_test: " + (f"{bad} FAILED" if bad else "all rows hold, every mutant red"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

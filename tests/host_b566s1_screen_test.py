#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""host_b566s1_screen_test.py -- B566 slice 1: the Secret Base screen, run.

The shipped screen functions are cut out of source/pdna_main.c (tests/cut_c_fns.py), compiled with the real
pure cores and driven with scripted keys. Drawing is stubbed; a held change is written into a synthetic
128 KiB save image with the real section writer. Every run also builds mutants of the shipped text and
expects each one to fail.
"""
from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

from cut_c_fns import cut

ROOT = Path(__file__).resolve().parent.parent
SRC = (ROOT / "source" / "pdna_main.c").read_text()
PURE = ("gen3_secretbase", "gen3_save", "gen3_warp", "gen3_sbmap", "gen3_mon", "gen3_clip", "gen3_edit",
        "gen3_box", "gen3_daycare", "data_tables")
CUT = ("sb_party_maxlevel", "sb_owner_row_paint", "sb_owner_pick", "sb_mon_from_rec", "sb_own_warn",
       "app_pick_party_slot", "sb_menu", "sb_add_mon", "sb_select_menu", "sb_door_line", "sb_detail",
       "sb_list_row_paint", "sb_hold", "pdna_secretbase")

PRELUDE = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_mon.h"
#include "gen3_clip.h"
#include "gen3_edit.h"
#include "gen3_gen.h"
#include "gen3_warp.h"
#include "gen3_secretbase.h"
#include "pdna_layout.h"
#include "data_tables.h"
#include "gen2_save.h"
#include "gen3_box.h"
#include "gen3_sbmap.h"

typedef uint16_t u16;
typedef uint32_t u32;
#define siprintf sprintf
enum { KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128 };
enum { UI_BG, UI_SEL, UI_TITLE, UI_SELTEXT, UI_TEXT, UI_DIM, UI_BORDER, UI_PANEL, UI_WARN, UI_OK, UI_DIRCLR };
#define UI_SCR_W 240
#define UI_FOOTER_RULE_Y 151
#define UI_FOOTER_Y 152

static uint8_t g_save[G3_SAVE_FILE_SIZE], g_sb1[G3_SAVEBLOCK1_BYTES], g_sb2[G3_SECTOR_DATA_SIZE];
static struct { int slot; uint16_t tid_public, tid_secret; char trainer_name[8]; bool valid; } g_vinfo;
static PkGame g_game = PK_EMERALD;
static bool g_frlg = false;
static ClipMon g_clip;
static SbRecord g_sb_rec;
static uint8_t g_sb_slots[SB_COUNT];
static const char* const SB_CLASS_NAME[10] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };

/* what the screen did */
static int g_holds, g_refuse, g_confirm = 1;
static char g_said[4096], g_drawn[8192], g_titles[4096];
static const u16* g_keys;
static int g_nkeys, g_at;
static uint32_t g_gen;

static void note(char* to, size_t cap, const char* s) {
  if (strlen(to) + strlen(s) + 2 < cap) { strcat(to, s); strcat(to, "|"); }
}
static u16 wait_keys(u16 mask) {
  if (g_at >= g_nkeys) { printf("FAIL the key script ran out\n"); exit(1); }
  u16 k = g_keys[g_at++];
  if (!(k & mask)) { printf("FAIL key %d of the script (%u) is not read here\n", g_at - 1, k); exit(1); }
  return k;
}
static void ui_clear(void) { g_gen++; g_drawn[0] = 0; }
static uint32_t ui_clear_gen(void) { return g_gen; }
static void ui_text(int x, int y, int c, const char* s) {
  (void)x; (void)c;
  note(g_drawn, sizeof g_drawn, s);
  if (y == 3) note(g_titles, sizeof g_titles, s);
}
static void ui_ptext_fit(int x, int y, int w, int c, const char* s) { (void)w; ui_text(x, y, c, s); }
static void ui_ptext(int x, int y, int c, const char* s) { ui_text(x, y, c, s); }
static void ui_hline(int x, int y, int w, int c) { (void)x; (void)y; (void)w; (void)c; }
static void ui_fill_rect(int x, int y, int w, int h, int c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void ui_panel(int x, int y, int w, int h, int c, int b) { (void)x; (void)y; (void)w; (void)h; (void)c; (void)b; }
static void ui_popup_vfit(int n, int a, int b, int c, int* my, int* mh) { (void)a; (void)b; (void)c; *my = 20; *mh = 20 + 14 * n; }
static void ui_truncate(char* out, const char* s, int cols) { snprintf(out, (size_t)cols + 1, "%s", s); }
static void msg_wait(const char* t, int c, const char* a, const char* b) {
  (void)c; ui_clear();                                 /* the real box paints over the screen */
  note(g_said, sizeof g_said, t); note(g_said, sizeof g_said, a); if (b) note(g_said, sizeof g_said, b);
}
static int app_confirm(const char* a, const char* b) { (void)a; (void)b; return g_confirm; }
static bool app_can_edit(void) { return true; }
static const char* app_readonly_why(void) { return "no"; }
static void snd_ok(void) {}
static void snd_deny(void) {}
static uint32_t app_session_seed(void) { return 1; }
static uint16_t pick_species(int a) { (void)a; return 0xFFFF; }
static int pick_unown_form(int a) { (void)a; return -1; }
/* "New species" is not driven here: the generator is left out of the link. */
void pk_spread_want_init(PkSpreadWant* w) { memset(w, 0, sizeof *w); }
bool gen3_build_mon_spread(uint16_t species, uint8_t lvl, uint32_t seed, uint32_t otId,
                           const char* otName, uint8_t metgame,
                           const PkSpreadWant* want, uint8_t out[80], Gen3BuildInfo* info) {
  (void)species; (void)lvl; (void)seed; (void)otId; (void)otName; (void)metgame; (void)want; (void)out; (void)info;
  return false;
}

static void stage(int first, int last) {
  for (int id = first; id <= last; id++)
    gen3_write_full_section(g_save, 0, id, g_sb1 + (id - G3_SID_SAVEBLOCK1_START) * G3_SECTOR_DATA_SIZE);
}
static bool app_hold_sb1(const char* name) { (void)name; if (g_refuse) return false; g_holds++; stage(1, 4); return true; }
static bool app_hold_sb12(const char* name) { return app_hold_sb1(name); }

static void sb_mon_edit(SbRecord* b, uint32_t off, int start, bool* dirty, bool* told) {
  (void)b; (void)off; (void)start; (void)dirty; (void)told;
}
static void sb_card_erase(int i) { (void)i; }
static void sb_card_draw(const SbRecord* b, int i, bool sel) {
  (void)sel;
  char l[32]; snprintf(l, sizeof l, "card%d=%u", i, b->party.species[i]);
  note(g_drawn, sizeof g_drawn, l);
}
"""

SCENARIOS = r"""
#define OFF   (gen3_secret_base_offset(g_game == PK_RS ? G3_VER_RS : G3_VER_EMERALD))
#define REC   (g_sb1 + OFF + SB_RECORD)            /* record slot 1 */
#define VAR89 (g_game == PK_RS ? 0x1452 : 0x14AE)

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void w16(uint8_t* p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static unsigned r16(const uint8_t* p) { return p[0] | (p[1] << 8); }

/* A 100-byte party record with PID 0 and OT 0: the data is in the clear, order G A E M. */
static void mon(int i, unsigned species, const uint8_t ev[6], bool egg) {
  uint8_t* m = g_sb1 + 0x238 + 100 * i;
  memset(m, 0, 100);
  m[0x13] = 0x02;
  w16(m + 32, species);
  memcpy(m + 32 + 24, ev, 6);
  if (egg) m[32 + 36 + 7] = 0x40;                    /* IV word bit 30 */
  unsigned sum = 0;
  for (int k = 0; k < 24; k++) sum += r16(m + 32 + 2 * k);
  w16(m + 0x1C, sum);
  m[84] = (uint8_t)(20 + i);
}

/* A friend's base in slot 1 with Pokemon at indexes 0 and 2 (a gap at 1), two party mons, the image in step. */
static void reset(PkGame game) {
  static const uint8_t ev0[6] = { 0 }, ev1[6] = { 252, 252, 4, 0, 0, 0 };
  g_game = game;
  memset(g_save, 0, sizeof g_save);
  memset(g_sb1, 0, sizeof g_sb1);
  memset(g_sb2, 0, sizeof g_sb2);
  for (int s = 0; s < 14; s++) {
    uint8_t* sec = g_save + s * G3_SECTOR_SIZE;
    w16(sec + G3_OFF_ID, (unsigned)s);
    w16(sec + G3_OFF_SIGNATURE, G3_SIGNATURE & 0xFFFF);
    w16(sec + G3_OFF_SIGNATURE + 2, G3_SIGNATURE >> 16);
  }
  memset(&g_vinfo, 0, sizeof g_vinfo);
  g_sb1[0x234] = 3;                                   /* party count */
  mon(0, 25, ev0, false);
  mon(1, 6, ev1, false);
  mon(2, 1, ev0, true);                               /* an egg */
  REC[0] = 12;
  REC[2] = 0xBB; REC[3] = 0xFF;                       /* owner name */
  w16(REC + 0x7C, 10); w16(REC + 0x7C + 4, 11);
  REC[0x94] = 5; REC[0x96] = 6;
  stage(1, 4);
  g_holds = 0; g_refuse = 0; g_confirm = 1; g_said[0] = 0; g_drawn[0] = 0; g_titles[0] = 0;
}

static void run(const u16* keys, int n) {
  g_keys = keys; g_nkeys = n; g_at = 0;
  pdna_secretbase();
  CHECK(g_at == g_nkeys, "%d of %d keys read", g_at, g_nkeys);
}
#define RUN(...) do { static const u16 k_[] = { __VA_ARGS__ }; run(k_, (int)(sizeof k_ / sizeof k_[0])); } while (0)

/* list A, detail A on the empty card (index 1), add menu "From party" */
#define ADD_FROM_PARTY KEY_A, KEY_RIGHT, KEY_A, KEY_DOWN, KEY_A

static void add_from_party(void) {
  reset(PK_EMERALD);
  RUN(ADD_FROM_PARTY, KEY_DOWN, KEY_A, KEY_B, KEY_B);          /* party mon 1 */
  CHECK(r16(REC + 0x7C + 2) == 6, "index 1 holds party mon 1 (species %u)", r16(REC + 0x7C + 2));
  CHECK(r16(REC + 0x7C) == 10 && r16(REC + 0x7C + 4) == 11, "the other two entries stay");
  CHECK(REC[0x9A + 1] == 84, "EVs averaged over six: %u", REC[0x9A + 1]);
  CHECK(REC[0x94 + 1] == 21, "its level %u", REC[0x94 + 1]);
  CHECK(g_holds == 1, "one step: %d", g_holds);
}

static void add_twice(void) {
  reset(PK_EMERALD);
  /* index 1, then the next empty card (index 3) */
  RUN(ADD_FROM_PARTY, KEY_A, KEY_DOWN, KEY_LEFT, KEY_A, KEY_DOWN, KEY_A, KEY_DOWN, KEY_A, KEY_B, KEY_B);
  CHECK(r16(REC + 0x7C + 2) == 25 && r16(REC + 0x7C + 6) == 6, "two adds fill index 1 then 3 (%u, %u)",
        r16(REC + 0x7C + 2), r16(REC + 0x7C + 6));
}

static void egg_refused(void) {
  reset(PK_EMERALD);
  RUN(ADD_FROM_PARTY, KEY_DOWN, KEY_DOWN, KEY_A, KEY_B, KEY_B);
  CHECK(r16(REC + 0x7C + 2) == 0 && g_holds == 0, "an egg is not added");
  CHECK(strstr(g_said, PDNA_SB_NOEGG) != NULL, "said: %s", g_said);
}

/* A broken checksum (bad egg) and a species outside 1..411 are refused, with a true line. */
static void damaged_refused(void) {
  static const unsigned bad_species[3] = { 25, 0, 500 };    /* 25: the checksum is broken instead */
  for (int c = 0; c < 3; c++) {
    static const uint8_t ev0[6] = { 0 };
    reset(PK_EMERALD);
    mon(0, bad_species[c], ev0, false);
    if (c == 0) g_sb1[0x238 + 0x1C] ^= 1;
    stage(1, 4);
    RUN(ADD_FROM_PARTY, KEY_A, KEY_B, KEY_B);
    CHECK(r16(REC + 0x7C + 2) == 0 && g_holds == 0, "case %d is not added (%u)", c, r16(REC + 0x7C + 2));
    CHECK(strstr(g_said, PDNA_SB_BADMON) != NULL, "case %d said: %s", c, g_said);
  }
}

static void removed_is_a_change(void) {
  reset(PK_EMERALD);
  RUN(KEY_A, KEY_SELECT, KEY_DOWN, KEY_A, KEY_B, KEY_B);       /* menu: look, remove, keep */
  CHECK(r16(REC + 0x7C) == 0 && r16(REC + 0x7C + 2) == 11, "species 10 gone, 11 moved down (%u, %u)", r16(REC + 0x7C), r16(REC + 0x7C + 2));
  CHECK(g_holds == 1, "a removal is staged: %d", g_holds);
}

static void edit_inside(PkGame game) {
  reset(game);
  int room = sbmap_interior(12);
  uint32_t var = game == PK_EMERALD ? 0x1444 : 0x13E8;
  g_sb1[4] = 25; g_sb1[5] = (uint8_t)room;                     /* the save stands in this base */
  w16(g_sb1 + var, 1);
  w16(g_sb1 + VAR89, 1);
  stage(1, 4);
  RUN(ADD_FROM_PARTY, KEY_A, KEY_B, KEY_B);
  G3Warp w = { 0 };
  CHECK(g3warp_get_pending(g_sb1, g_sb2, g_game, &w) && w.group == 25 && w.num == room, "the continue warp is armed");
  CHECK(r16(g_sb1 + VAR89) == 0, "the room draws again: var 0x4089 = %u", r16(g_sb1 + VAR89));
  CHECK(g_holds == 1, "one step: %d", g_holds);
  /* the image the exit save writes holds the same */
  static uint8_t img[G3_SAVEBLOCK1_BYTES];
  gen3_read_saveblock1(g_save, 0, img);
  CHECK(r16(img + VAR89) == 0 && r16(img + OFF + SB_RECORD + 0x7C + 2) == 25, "staged");
}

static void edit_inside_refused(void) {
  reset(PK_EMERALD);
  g_sb1[4] = 25; g_sb1[5] = (uint8_t)sbmap_interior(12);
  w16(g_sb1 + 0x1444, 1); w16(g_sb1 + VAR89, 1);
  stage(1, 4);
  g_refuse = 1;
  RUN(ADD_FROM_PARTY, KEY_A, KEY_B, KEY_B);
  CHECK(r16(g_sb1 + VAR89) == 1 && r16(REC + 0x7C + 2) == 0, "a refused stage takes every byte back");
}

/* A warp into this base is already armed: no new landing, but the room must still draw again. */
static void edit_inside_armed(void) {
  reset(PK_EMERALD);
  G3Warp w = { 0 };
  w.group = 25; w.num = (uint8_t)sbmap_interior(12); w.x = 3; w.y = 4;
  w16(g_sb1 + 0x1444, 1); w16(g_sb1 + VAR89, 1);
  CHECK(g3warp_apply(g_sb1, g_sb2, g_game, &w), "armed");
  stage(1, 4);
  RUN(ADD_FROM_PARTY, KEY_A, KEY_B, KEY_B);
  CHECK(r16(g_sb1 + VAR89) == 0 && g_holds == 1, "armed warp: the room draws again: var %u, holds %d", r16(g_sb1 + VAR89), g_holds);
}

static void edit_outside(void) {
  reset(PK_EMERALD);
  w16(g_sb1 + VAR89, 1);
  stage(1, 4);
  RUN(ADD_FROM_PARTY, KEY_A, KEY_B, KEY_B);
  G3Warp w = { 0 };
  CHECK(!g3warp_get_pending(g_sb1, g_sb2, g_game, &w) && r16(g_sb1 + VAR89) == 1, "outside: no warp, var kept");
}

/* Clear record slot 1 of two: the list is read again. */
static void clear_relists(void) {
  reset(PK_EMERALD);
  uint8_t* two = REC + SB_RECORD;
  two[0] = 13; two[2] = 0xBC; two[3] = 0xFF; w16(two + 0x7C, 7); two[0x94] = 9;
  stage(1, 4);
  RUN(KEY_SELECT, KEY_B);
  CHECK(strstr(g_drawn, "1/20") != NULL, "one base left in the header: %s", g_drawn);
}

/* SELECT menu of a friend's base on a filled card: Owner look, Remove, Keep. */
#define LOOK_SAME KEY_SELECT, KEY_A, KEY_A
#define TOGGLE_KEEP KEY_SELECT, KEY_DOWN, KEY_DOWN, KEY_A

static void same_look_is_no_step(void) {
  reset(PK_EMERALD);
  RUN(KEY_A, LOOK_SAME, KEY_B, KEY_B);
  CHECK(g_holds == 0, "the same look stages nothing: %d", g_holds);
  reset(PK_EMERALD);
  RUN(KEY_A, KEY_SELECT, KEY_A, KEY_DOWN, KEY_A, KEY_B, KEY_B);
  CHECK(g_holds == 1, "another look is one step: %d", g_holds);
}

static void keep_and_back_is_no_step(PkGame game) {
  reset(game);
  uint32_t flag = game == PK_EMERALD ? 0x1291 : 0x1241;
  static uint8_t was[G3_SAVEBLOCK1_BYTES];
  memcpy(was, g_sb1, sizeof was);
  RUN(KEY_A, TOGGLE_KEEP, TOGGLE_KEEP, KEY_B, KEY_B);
  CHECK(g_holds == 0 && memcmp(was, g_sb1, sizeof was) == 0, "g%d keep on, off: no step (%d), flag %02X", game, g_holds, g_sb1[flag]);
  reset(game);
  RUN(KEY_A, TOGGLE_KEEP, KEY_B, KEY_B);
  CHECK(g_holds == 1 && (g_sb1[flag] & 0x10) && (REC[1] & 0x40), "g%d keep on is one step", game);
}

static void empty_party_says_so(void) {
  reset(PK_EMERALD);
  g_sb1[0x234] = 0;
  stage(1, 4);
  RUN(ADD_FROM_PARTY, KEY_B, KEY_B);
  CHECK(strstr(g_said, PDNA_SB_NOPARTY) != NULL && g_holds == 0, "said: %s", g_said);
}

static void party_list_title(void) {
  reset(PK_EMERALD);
  RUN(ADD_FROM_PARTY, KEY_B, KEY_B, KEY_B);
  CHECK(strstr(g_titles, PDNA_SB_PARTY_TITLE) != NULL, "titles: %s", g_titles);
  CHECK(strstr(g_titles, PDNA_GBEDIT_PICKPARTY_TITLE) == NULL, "not the send title");
}

int main(void) {
  same_look_is_no_step();
  keep_and_back_is_no_step(PK_EMERALD);
  keep_and_back_is_no_step(PK_RS);
  empty_party_says_so();
  party_list_title();
  add_from_party();
  add_twice();
  egg_refused();
  damaged_refused();
  removed_is_a_change();
  edit_inside(PK_EMERALD);
  edit_inside(PK_RS);
  edit_inside_refused();
  edit_inside_armed();
  edit_outside();
  clear_relists();
  return fails ? 1 : 0;
}
"""


def sub(old: str, new: str):
    def f(text: str) -> str:
        if text.count(old) != 1:
            raise SystemExit("mutant anchor not unique/gone: " + old)
        return text.replace(old, new)
    return f


MUTANTS = [
    ("party stride", sub("g_sb1 + 0x238 + 100 * i;", "g_sb1 + 0x238 + 80 * i;")),
    ("first empty card", sub("while (idx < SB_PARTY && b->party.species[idx]) idx++;", "idx = b->partyCount;")),
    ("EV average", sub("m->ev = (uint8_t)(evt / 6);", "m->ev = (uint8_t)p.evs[0];")),
    ("egg refusal", sub("if (p.isEgg) return PDNA_SB_NOEGG;", "")),
    ("bad egg accepted", sub("|| p.isBadEgg || p.species < 1", "|| p.species < 1")),
    ("species range open", sub("|| p.species > 411) return", ") return")),
    ("edit landing", sub("g_sb_rec.slot, SB_EDITED, &w);", "g_sb_rec.slot, SB_GONE, &w);")),
    ("removal not reported as a change", sub("  sb_parse(g_sb1, off, b->slot, b);\n  return true;\n}",
                                             "  sb_parse(g_sb1, off, b->slot, b);\n  return act[c] != 1;\n}")),
    ("team not read again after an add", sub("  sb_write_mon(g_sb1, off, b->slot, idx, &m);\n  sb_parse(g_sb1, off, b->slot, b);\n  snd_ok();",
                                             "  sb_write_mon(g_sb1, off, b->slot, idx, &m);\n  snd_ok();")),
    ("list not read again after a clear",
     sub("          n = sb_list(g_sb1, off, g_sb_slots);          /* re-scan after the write */\n", "")),
    ("an unchanged base staged", sub("if (sb_unchanged(g_save, g_vinfo.slot, g_sb1, g_game)) {", "if (0) {")),
    ("empty party silent", sub("if (party_count(g_sb1, g_frlg) <= 0) {", "if (0) {")),
    ("send title in a base", sub("app_pick_party_slot(PDNA_SB_PARTY_TITLE);", "app_pick_party_slot(PDNA_GBEDIT_PICKPARTY_TITLE);")),
    ("no redraw variable", sub("sb_redraw_on_load(g_sb1, g_game);", ";")),
    ("redraw only on SB_LAND_SAME", sub("sb_me_in(g_sb1, g_sb2, g_game, slot, &mx, &my)", "land == SB_LAND_SAME")),
]


def build_and_run(tmp: Path, objs: list[str], text: str, tag: str) -> tuple[int, str]:
    body = "\n\n".join(cut(text, n) for n in CUT)
    src = tmp / f"{tag}.c"
    src.write_text(PRELUDE + "\n" + body + "\n" + SCENARIOS)
    exe = tmp / tag
    c = subprocess.run(["cc", "-std=c11", "-w", "-I", str(ROOT / "source"), str(src), *objs, "-o", str(exe)],
                       capture_output=True, text=True)
    if c.returncode:
        return 2, "BUILD: " + c.stderr[:2000]
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    return r.returncode, r.stdout


def main() -> int:
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        objs = []
        for name in PURE:
            obj = tmp / f"{name}.o"
            subprocess.run(["cc", "-std=c11", "-I", str(ROOT / "source"), "-c", str(ROOT / "source" / f"{name}.c"),
                            "-o", str(obj)], check=True, capture_output=True, text=True)
            objs.append(str(obj))
        code, out = build_and_run(tmp, objs, SRC, "real")
        if code:
            print(out)
            print("host_b566s1_screen_test: FAILED on the shipped source")
            return 1
        bad = 0
        for i, (what, mutate) in enumerate(MUTANTS):
            code, out = build_and_run(tmp, objs, mutate(SRC), f"m{i}")
            red = code == 1
            bad += not red
            why = next((ln for ln in out.splitlines() if ln.startswith(("FAIL", "BUILD"))), "")
            print(f"  {'ok  ' if red else 'FAIL'} mutant '{what}' {'RED' if red else 'SURVIVED (exit %d)' % code} {why}")
    print("host_b566s1_screen_test: " + ("the screen holds, every mutant red" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

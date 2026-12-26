/* Host test: every fixed on-screen string must FIT the 240 px screen.
 *
 * PokeDNA draws names and prose with its own proportional 5x7 face (ui_ptext*), and
 * fixed-width hints with tonc's sys8 (ui_text, 8 px/glyph). Both clip SILENTLY — a
 * string that is one pixel too wide simply loses its tail on hardware, which is how
 * "JIGGLYPU~" and "L/R box  A edit  DN" shipped. Emulator screenshots catch that only
 * if someone happens to open the screen; this catches it at build time.
 *
 * ui_ptext_w (source/ui.c) is exactly sum(ui_font_w[c - 32]) over the string, so the
 * measurement below is the real one, not an approximation. ui_font.c is pure data with
 * no GBA headers, so it dual-compiles on the host.
 *
 *   cc -std=c11 -I source -I lib/fatfs tests/host_textfit_test.c source/ui_font.c \
 *      source/status_cond.c source/gb_editor.c source/gb_item_names.c source/gb_edit.c source/gen1_save.c source/gen2_save.c \
 *      source/data_tables.c source/sprite_era.c source/origin_pick.c source/gb_legal_gen.c -o /tmp/htf && /tmp/htf
 *
 * (run_host_tests.py reads that line out of the FIRST 24 lines of this comment — keep
 * it up here, above the long note below, or the whole test is silently skipped. The
 * gb_editor.c/gb_edit.c/gen1_save.c/gen2_save.c/data_tables.c tail is BACKLOG #41
 * review item 11: gbe_label() (gb_editor.h) is a real function, not a re-typed copy,
 * so its own LABEL[] strings can be measured directly instead of mirrored.)
 *
 * WHERE THE NUMBERS COME FROM — read this before adding a check.
 * A check that RE-TYPES a geometry constant or an on-screen string as its own literal
 * measures its own copy: change the real one in source/pdna_main.c and the test stays
 * green. That is worse than no test, because it makes the next person confident. So
 * anything asserted on here must come from a header the SHIPPED CODE also reads:
 *   source/ui_layout.h  — screen size, UI_FOOTER_Y, ui_popup_fit() (the real function
 *                         ui.c's ui_popup_vfit wraps)
 *   source/pdna_layout.h— per-screen geometry and the fixed strings the screens draw
 *   source/rmbl.h       — RCUE_COUNT, the rumble page's cue-row count
 * Strings that are built inside a function from data the host cannot see (a species
 * name, a path) stay out; a worst-case shape is fine as long as the FORMAT and the
 * fixed parts come from the header. Where a value genuinely cannot be shared it is
 * called out in a comment as a gap rather than mirrored silently.
 */
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "ui_font.h"
#include "status_cond.h"
#include "savefile.h"      /* SF_ALIAS_STR (P8 4330) */
#include "jrn_app.h"       /* B578: JA_HIST_CUT_TEXT, the text the History lists draw */
#include "ui_layout.h"     /* UI_SCR_W, UI_FOOTER_Y, ui_popup_fit — as shipped */
#include "card_bg.h"       /* B567-F6: the card back's own rows (static const table) */
#include "bag_bg.h"        /* B567-F6: the bag's own pane columns */
#include "bag_tm.h"
#include "umode.h"         /* B540: the undo mode's own strings (macros only) */
#include "rom_maplist.h"    /* B548f4: ml_people_line (static inline, no link) */
#include "pdna_layout.h"   /* the screens' own geometry + fixed strings           */
#include "pdna_romver.h"   /* the ROM verifier's own clamps: MAX_REGIONS, MAX_IMAGE,
                            * TAIL_GUARD — i.e. the WORST CASE the verdict band's
                            * numbers can reach, taken from the shipped header rather
                            * than guessed at here */
#include "rmbl.h"          /* RCUE_COUNT: how many cue rows the Rumble page draws */
#include "mon_icons.h"     /* MON_ICON_W — pure C (stdint.h only, no tonc), declares
                            * mon_icon_for* but never calls them, so it links clean
                            * without mon_icons.c. The party icon-clearance checks
                            * below need the icon's real pixel width, not a re-typed
                            * literal — the whole point of every other check here. */
#include "gb_editor.h"     /* gbe_label/GBE_NUM — real function + real enum, not a
                            * mirrored copy of gb_editor.c's own LABEL[] table */
#include "sprite_era.h"    /* se_era_name/se_kind_name — the Sprites grid's real
                            * strings (E4), not a re-typed copy */
#include "pdna_gbscreen.h" /* GBSCR_ORIGIN_X/GBSCR_COLS — D1 fix (U2c 2nd re-verify):
                            * the two-column side-bar legend's real budget, not a
                            * re-typed "36" */
#include "pdna_gbfly.h"    /* BACKLOG #90 D3: the Fly screen's own badge/spn strings,
                            * not a re-typed copy */
#include "gb_edit.h"       /* BACKLOG #150 S150-8: gb_max_move/gb_max_species -- the
                            * time-capsule message's real worst-case bound */
#include "gb_legal_tbl.h"
#include "origin_pick.h"   /* B560 A2: the pick words and check lines are the real ones */
#include "data_tables.h"   /* BACKLOG #150 S150-8: pk_move_name/pk_species_name -- the
                            * REAL move table, not a guessed-at worst-case literal */

#define SCR_W   UI_SCR_W
#define SYS8_W  UI_SYS8_W   /* tonc sys8 advance: fixed 8 px per glyph */

static int fails = 0, checks = 0;

/* Mirrors ui_ptext_w()/pnext(): ASCII 32..127 map straight through; a UTF-8 two-byte
 * sequence for e-acute (C3 A9) maps to code 127; anything else becomes '?'. */
static int pwidth(const char* s) {
  int w = 0;
  const unsigned char* p = (const unsigned char*)s;
  while (*p) {
    unsigned c;
    if (*p == 0xC3u && p[1] == 0xA9u) { c = 127; p += 2; }
    else if (*p == 0xE2u && p[1] == 0x99u && (p[2] == 0x82u || p[2] == 0x80u)) { c = (p[2] == 0x82u) ? 128 : 129; p += 3; }
    else if (*p < 0x80u) { c = *p++; }
    else { p++; while ((*p & 0xC0u) == 0x80u) p++; c = '?'; }
    if (c < 32u || c > 129u) c = '?';
    w += ui_font_w[c - 32];
  }
  return w;
}

/* Mirrors ui.c's padv_tight()/ui_ptext_w_tight() exactly, using the SAME
 * UI_PTEXT_TIGHT_DELTA the shipped renderer reads (ui_font.h) rather than a re-typed
 * constant — the party-name tight face used by party_draw_name_level (source/pdna_main.c). */
static int pwidth_tight(const char* s) {
  int w = 0;
  const unsigned char* p = (const unsigned char*)s;
  while (*p) {
    unsigned c;
    if (*p == 0xC3u && p[1] == 0xA9u) { c = 127; p += 2; }
    else if (*p == 0xE2u && p[1] == 0x99u && (p[2] == 0x82u || p[2] == 0x80u)) { c = (p[2] == 0x82u) ? 128 : 129; p += 3; }
    else if (*p < 0x80u) { c = *p++; }
    else { p++; while ((*p & 0xC0u) == 0x80u) p++; c = '?'; }
    if (c < 32u || c > 129u) c = '?';
    int a = (int)ui_font_w[c - 32] - UI_PTEXT_TIGHT_DELTA;
    w += a < 1 ? 1 : a;
  }
  return w;
}

static void chk(const char* what, int x, int budget, int w, const char* s) {
  checks++;
  int end = x + w;
  int ok = (w <= budget);
  if (!ok) fails++;
  printf("  %-4s %-46.46s x=%-4d w=%-4d end=%-4d budget=%-4d %s\n",
         ok ? "ok" : "FAIL", s, x, w, end, budget, what);
}

/* proportional string drawn at x, must end before SCR_W */
static void P(const char* s, int x) { chk("ptext", x, SCR_W - x, pwidth(s), s); }
/* proportional string inside an explicit clamp (e.g. msg_wait's ui_ptext_fit) */
static void PF(const char* s, int x, int maxw) { chk("ptext_fit", x, maxw, pwidth(s), s); }
/* fixed-width sys8 string drawn at x */
static void T(const char* s, int x) { chk("text", x, SCR_W - x, (int)strlen(s) * SYS8_W, s); }

/* ---- ADDED for the legality report screen (source/pdna_legality.c) --------
 * Its help pages are the first fixed text in PokeDNA that is WRAPPED rather than
 * clamped: ui_ptext_wrap guarantees the width but nothing guarantees the page still
 * ends above the footer rule. So mirror ui_ptext_break (source/ui.c:324) to count
 * lines, and check the resulting page HEIGHT. */
static int wrap_lines(const char* s, int maxw) {
  int n = 0;
  while (*s) {
    const char* p = s;
    int w = 0, last_space = -1;
    while (*p) {
      if (*p == ' ') last_space = (int)(p - s);
      /* Mirror pwidth's UTF-8 handling: e-acute / ASCII / other multi-byte */
      unsigned c;
      const unsigned char* up = (const unsigned char*)p;
      if (up[0] == 0xC3u && up[1] == 0xA9u) {
        c = 127; p += 2;
      } else if (up[0] < 0x80u) {
        c = (unsigned char)*p++;
      } else {
        p++; up = (const unsigned char*)p;
        while ((up[0] & 0xC0u) == 0x80u) { p++; up++; }
        c = '?';
      }
      if (c < 32u || c > 127u) c = '?';
      int a = ui_font_w[c - 32];
      if (w + a > maxw) break;
      w += a;
    }
    int i = (int)(p - s), skip;
    if (!s[i]) skip = i;                       /* the rest fits */
    else if (last_space > 0) skip = last_space + 1;
    else skip = i ? i : 1;
    s += skip; n++;
  }
  return n;
}
/* Pixels one help_para() consumes: wrapped lines at 9 px pitch, then 5 px of gap. */
static int WRAPH(const char* s) { return wrap_lines(s, 228) * 9 + 5; }
/* Non-string check: a laid-out value must stay within a limit. */
static void chkv(const char* what, int value, int limit) {
  checks++;
  int ok = (value <= limit);
  if (!ok) fails++;
  printf("  %-4s %-46.46s          y=%-4d limit=%-4d %s\n",
         ok ? "ok" : "FAIL", "(laid-out height)", value, limit, what);
}
/* ...and the other direction: a value that must REACH a floor (a highlight bar that has
 * to cover the whole glyph box, say). */
static void chkv_min(const char* what, int value, int floor_) {
  checks++;
  int ok = (value >= floor_);
  if (!ok) fails++;
  printf("  %-4s %-46.46s          v=%-4d min=%-4d %s\n",
         ok ? "ok" : "FAIL", "(laid-out value)", value, floor_, what);
}
/* Thousands separators, mirroring pdna_romfull.c's commas(): 33554432 -> "33,554,432".
 * The VALUE comes from PDNA_RV_MAX_IMAGE (the shipped clamp) — only the grouping is
 * duplicated, because commas() is a static in the .c. Stated as a gap rather than hidden:
 * if someone changes the separator style the screen and this test drift apart, but the
 * WIDTH this test measures cannot drift from the real bound. */
static void commas(char* out, unsigned long v) {
  char raw[16];
  int n, i, j = 0, k;
  sprintf(raw, "%lu", v);
  n = (int)strlen(raw);
  for (i = 0; i < n; i++) {
    out[j++] = raw[i];
    k = n - 1 - i;
    if (k > 0 && (k % 3) == 0) out[j++] = ',';
  }
  out[j] = 0;
}
/* ---- B562: the string literals of a source file ----------------------------
 * Adjacent literals are joined, comments and # lines skipped. The legality strings are measured
 * from these, so a test row cannot drift from the shipped text. */
#define LIT_MAX 256
#define LIT_LEN 240
typedef struct { int n; char s[LIT_MAX][LIT_LEN]; } Lits;
static void lits_load(const char* path, Lits* L) {
  static char src[96 * 1024];
  L->n = 0;
  FILE* f = fopen(path, "rb");
  size_t len = f ? fread(src, 1, sizeof src - 1, f) : 0;
  if (f) fclose(f);
  checks++;
  if (!len || len >= sizeof src - 1) { fails++; printf("  FAIL cannot read %s\n", path); return; }
  src[len] = 0;
  int open = 0, bol = 1;                      /* open: the next literal joins the last one */
  for (const char* p = src; *p; ) {
    if (p[0] == '/' && p[1] == '*') { const char* q = strstr(p + 2, "*/"); p = q ? q + 2 : p + strlen(p); continue; }
    if (p[0] == '/' && p[1] == '/') { while (*p && *p != '\n') p++; continue; }
    if (bol && *p == '#') { while (*p && *p != '\n') p++; continue; }
    if (*p == '\n') { bol = 1; p++; continue; }
    if (*p == ' ' || *p == '\t' || *p == '\r') { p++; continue; }
    bol = 0;
    if (*p == '\'') { p++; while (*p && *p != '\'') p += (*p == '\\' && p[1]) ? 2 : 1; if (*p) p++; open = 0; continue; }
    if (*p != '"') { open = 0; p++; continue; }
    if (!open && L->n < LIT_MAX) L->s[L->n++][0] = 0;
    size_t k = strlen(L->s[L->n - 1]);
    for (p++; *p && *p != '"'; p++) {
      if (*p == '\\' && p[1]) p++;
      if (k < LIT_LEN - 1) { L->s[L->n - 1][k++] = *p; L->s[L->n - 1][k] = 0; }
    }
    if (*p) p++;
    open = 1;
  }
}
/* One line the listed-event check can show: 218 px and none of the banned words. A report row and the
 * origin line hold 39 characters (PK2_TEXT_LEN 40, cut silently past that); the one longer string is
 * a pick line, which may have 47. */
static void gift_text(const char* t, const char* const* banned, size_t n) {
  PF(t, 14, 218);
  const size_t most = strcmp(t, "Hatched, so it can fit. Eggs are not listed.") ? 39 : 47;
  checks++;
  if (strlen(t) > most) { fails++; printf("  FAIL over %u characters: %s\n", (unsigned)most, t); }
  char low[LIT_LEN];
  size_t k = 0;
  for (; t[k] && k < sizeof low - 1; k++) low[k] = (char)tolower((unsigned char)t[k]);
  low[k] = 0;
  for (size_t b = 0; b < n; b++) {
    const char* h = strstr(low, banned[b]);
    const size_t len = strlen(banned[b]);
    if (!h || (h > low && isalpha((unsigned char)h[-1])) || isalpha((unsigned char)h[len])) continue;
    checks++; fails++; printf("  FAIL banned word '%s': %s\n", banned[b], t);
  }
}
/* `s` must be one of the file's literals; returns it so it can be measured. */
static const char* pinned(const Lits* L, const char* s) {
  checks++;
  for (int i = 0; i < L->n; i++) if (!strcmp(L->s[i], s)) return s;
  fails++; printf("  FAIL not in the source: \"%s\"\n", s);
  return s;
}
/* ---- end of the added helpers -------------------------------------------- */

int main(void) {
  printf("== Battle Record screen (#20) ==\n");
  /* pdna_main.c — populated screen, the free band under the team columns */
  P("A exports a .rec + .txt to /PokeDNA/battles/.", 4);
  P("This file is in /PokeDNA/battles/.", 4);
  P("On a PC, rec2mp4 replays it into a video.", 4);
  /* pdna_main.c — empty screen */
  P("A .rec is a battle exported here or by a", 4);
  P("friend; rec2mp4 (PC) turns one into video.", 4);
  /* pdna_main.c — post-export toast: msg_wait draws l2 via ui_ptext_fit(28, 92, 184, ..) */
  PF("rec2mp4 (PC) renders it to MP4.", 28, 184);
  /* B567-F3 f3-6 / f3-21: the Secret Base team card. */
  chk("Lv100 beside the icon stays in the card", 4 + PDNA_SBC_LV_DX, PDNA_SBC_NAME_W - PDNA_SBC_LV_DX, pwidth("Lv100"), "Lv100");
  for (unsigned sp = 1; sp <= 411; sp++) {
    const char* nm = pk_species_name((uint16_t)sp);
    if (pwidth(nm) > PDNA_SBC_NAME_W) chk("species name fits the card", 4, PDNA_SBC_NAME_W, pwidth(nm), nm);
  }
  chk("widest species name fits the card", 4, PDNA_SBC_NAME_W, pwidth("CHARMANDER"), "CHARMANDER");
  /* B567-F3 f3-3 footers (proportional, x=4) and the text bag's two columns. */
  P(PDNA_FOOT_COUNT_LOCK, 4);  P(PDNA_FOOT_COUNT, 4);  P(PDNA_FOOT_NFLAGS, 4);  P(PDNA_FOOT_PBCASE, 4);
  P(PDNA_FOOT_TICKETS, 4);     P(PDNA_FOOT_MIRAGE, 4); P(PDNA_FOOT_MIRAGE_NONE, 4);
  P(PDNA_FOOT_MUSEUM, 4);      P(PDNA_FOOT_HALL, 4);
  chk("bag name column ends before the widest count", 4, PDNA_BAGROW_QTY_END - 4 - 8 * 4, 8 * PDNA_BAGROW_NAME_COLS, "16 columns vs x999");
  /* B567-F3 words (f3-1, f3-9, f3-12). */
  PF("No folders or .sav files.", 6, PDNA_BROWSE_EMPTY_W);      PF("No folders or .gba files.", 6, PDNA_BROWSE_EMPTY_W);
  PF("No folders or .sav/.srm files.", 6, PDNA_BROWSE_EMPTY_W); PF("No folders or .gb/.gbc files.", 6, PDNA_BROWSE_EMPTY_W);
  PF("99 steps are back in the save.", 28, 184);
  PF(PDNA_SET_CLEAR_Q, 28, 184);   PF(PDNA_SET_CLEAR_Q2, 28, 184);
  PF(PDNA_NAV_T_G3ONLY, 28, 184);  PF(PDNA_NAV_G3ONLY_L1, 28, 184);
  PF(PDNA_LEAVE_L2, 28, 184);
  PF(PDNA_SIDECAR_READFAIL_TITLE, 28, 184);   PF(PDNA_SIDECAR_NONE_TITLE, 28, 184);  PF(PDNA_SIDECAR_NONE_L1, 28, 184);
  PF(PDNA_SIDECAR_MERGEFAIL_L1, 28, 184);     PF(PDNA_SIDECAR_NOTUPDATED_TITLE, 28, 184);
  PF(PDNA_SIDECAR_NOTUPDATED_L2, 28, 184);    PF(PDNA_SIDECAR_CORRUPT_TITLE, 28, 184);
  PF(PDNA_SIDECAR_CONFIRM_TITLE, 28, 184);    PF(PDNA_SIDECAR_L_EVS, 28, 184);
  PF(PDNA_SIDECAR_MKDIR_TITLE, 28, 184);      PF(PDNA_SIDECAR_FULL_TITLE, 28, 184);
  PF(PDNA_SIDECAR_NOTWRITTEN_TITLE, 28, 184); PF(PDNA_SIDECAR_DV_TITLE, 28, 184);    PF(PDNA_SIDECAR_DV_L1, 28, 184);
  PF(PDNA_XFER_REKEY_TITLE, 28, 184);         PF(PDNA_XFER_REKEY_DUP_L1, 28, 184);
  PF(PDNA_SIDECAR_RECON_NOTUPD_TITLE, 28, 184); PF(PDNA_SIDECAR_RECON_NOTUPD_L1, 28, 184);
  PF(SF_ALIAS_STR, 28, 184);   /* msg_wait line 2: a refused write names the failing card (P8 4330, D7) */
  /* p6-ui B504: the re-apply panels (app_journal_offer msg_wait) */
  PF(PDNA_REAPPLY_IO_L1, 28, 184);  PF(PDNA_REAPPLY_IO_L2, 28, 184);
  PF(PDNA_REAPPLY_NOFIT_L1, 28, 184);  PF(PDNA_REAPPLY_NOFIT_L2, 28, 184);
  PF(PDNA_HALF_T, 28, 184);  PF(PDNA_HALF_L1, 28, 184);  PF(PDNA_HALF_L2, 28, 184);  PF(PDNA_PART_L1, 28, 184);
  /* p6-ui B500: History no-rows lines (pdna_hist.c, x=8) */
  PF(PDNA_HIST_GAP_L1, 8, 232);  PF(PDNA_HIST_GAP_L2, 8, 232);
  /* pdna_pk.c msg(): line 2 must be drawn proportionally fitted (184 px). The same 28 chars in sys8 are 252 px (P8-AN D1). */
  chkv_min("D1 sys8 draw of SF_ALIAS_STR would overflow (so the fit call is load-bearing)", 28 + (int)strlen(SF_ALIAS_STR) * SYS8_W, SCR_W + 1);
  { char src[16384]; size_t n = 0; FILE* pf = fopen("source/pdna_pk.c", "rb");
    if (pf) { n = fread(src, 1, sizeof src - 1, pf); fclose(pf); }
    src[n] = 0;
    chkv_min("D1 pdna_pk.c msg() draws l2 with ui_ptext_fit(28, 80, 184", strstr(src, "if (l2) ui_ptext_fit(28, 80, 184, UI_TEXT, l2);") != NULL, 1);
    chkv("D1 pdna_pk.c msg() has no sys8 ui_text(28, 80, ..l2)", strstr(src, "ui_text(28, 80, UI_TEXT, l2)") != NULL, 0); }
  /* the existing footers on that screen must still fit */
  T("A export  SEL import  B back", 4);
  T("SEL import  B back", 4);

  printf("\n== PC box footers (#23/#27 neighbourhood) ==\n");
  /* pdna_box.c draw_footer(): ui_ptext_fit at x = WP_X + 2 = 80, 160 px (B567 f1-13) */
  PF(PDNA_BOX_EGG_NAME, 4, PDNA_BOX_PANEL_LABEL_W);  /* the left pane's name line */
  PF(PDNA_TAB_FOCUS_FOOTER, 80, 160);                 /* tab_focus_footer.c */
  PF(PDNA_TAB_FOCUS_CARRY_FOOTER, 80, 160);
  PF("L/R box  A edit  DN", 80, 160);
  PF(PDNA_BOX_FOOT_DROP, 80, 160);  PF(PDNA_BOX_FOOT_PUTBACK, 80, 160);  PF(PDNA_BOX_FOOT_MOVE, 80, 160);
  PF(PDNA_BOX_FOOT_ITEM, 80, 160);  PF(PDNA_BOX_FOOT_UNDO, 80, 160);
  PF(PDNA_BOX_FOOT_BANK, 80, 160);  PF(PDNA_BOX_FOOT_PC, 80, 160);
  /* P470 B472: the title-row legend variants */
  PF(PDNA_TITLE_LEGEND_FULL, 80, 160);  PF(PDNA_TITLE_LEGEND_NO_A, 80, 160);
  PF(PDNA_TITLE_LEGEND_NO_SEL, 80, 160);  PF(PDNA_TITLE_LEGEND_NONE, 80, 160);
  /* P470 B476: view_save's load-failure screen, ui_text at x=6 (lines y=60 / y=76) */
  T(PDNA_LOADFAIL_READ_L1, 6);  T(PDNA_LOADFAIL_WRITE_L1, 6);  T(PDNA_LOADFAIL_WRITE_L2, 6);

  printf("\n== history screen (#234 s3): pdna_hist.c footer, drawn at x=4 ==\n");
  T("A jump  START newest  B back", 4);
  T("B back", 4);
  /* #397: the discarded-branch rows (h_row): the fork summary is ui_ptext_fit'd into 150 px at x=13; the sibling's right label must not be wider than
   * the "other branch" it replaces (it shares the row with the name clip (22..130) and FLOOR (134..)). */
  PF(PDNA_HIST_DISC_FORK_WORST, 13, 150);
  chk("history sibling label", 0, pwidth("other branch"), pwidth(PDNA_HIST_DISC), PDNA_HIST_DISC);
  /* B578: the opened branch, its footers, the full-history question and the jump's footer notes. */
  PF(PDNA_HIST_ASK_T, 28, 184);
  chkv("B578 the full-history line fits ui_ptext_wrap's first line (184 px)", pwidth(PDNA_HIST_ASK_L), 184);
  PF(PDNA_HIST_GONE, 28, 184);
  T(PDNA_HIST_MOVED_KEPT, 4);  T(PDNA_HIST_MOVED, 4);
  { char l[40]; sprintf(l, PDNA_HIST_MOVING_FMT, 9999); T(l, 4); }
  PF(PDNA_HIST_OTHER, 4, 150);
  PF(PDNA_HIST_PART, 13, 220);
  PF(JA_HIST_CUT_TEXT, 13, 220);
  chk("B578 right label (name clip ends at 131, FLOOR at 134..)", 0, 69, pwidth(PDNA_HIST_SPLITS), PDNA_HIST_SPLITS);
  chk("B578 right label", 0, 69, pwidth(PDNA_HIST_CUTOFF), PDNA_HIST_CUTOFF);
  T(PDNA_HIST_FOOT_LOOK, 4);  T(PDNA_HIST_FOOT_JUMP, 4);  T(PDNA_HIST_FOOT_DENY, 4);

  printf("\n== B540 undo mode (umode.h; pdna_hist.c um_paint / um_row) ==\n");
  P(UM_FOOTER, 4);                                   /* ui_ptext at (4,152): must end inside the 240 px */
  PF(UM_FOOTER, 4, 232);
  { char hd[32];
    sprintf(hd, UM_HD_UNDO, 48); chk("undo mode header (right-aligned at 234)", 0, 120, pwidth(hd), hd);
    sprintf(hd, UM_HD_REDO, 48); chk("undo mode header (right-aligned at 234)", 0, 120, pwidth(hd), hd);
    chk("undo mode header (right-aligned at 234)", 0, 120, pwidth(UM_HD_NONE), UM_HD_NONE);
    /* the right-hand words share the row with the name clip (13..131) and FLOOR (134..): <= 68 px, "just undone" the widest */
    { const char* w[] = { UM_WORD_UNDO, UM_WORD_REDO, UM_WORD_JUST_U, UM_WORD_JUST_R, UM_WORD_SAVED, UM_WORD_STAYS };
      int widest = 0;
      for (unsigned i = 0; i < sizeof w / sizeof w[0]; i++) { chk("undo mode right word <= 68 px", 0, 68, pwidth(w[i]), w[i]); if (pwidth(w[i]) > widest) widest = pwidth(w[i]); }
      chk("undo mode: just undone is the widest right word", 0, pwidth(UM_WORD_JUST_U), widest, UM_WORD_JUST_U); }
    /* the deny note, ui_ptext_fit(4, 152, 232): a 24-character name must be fitted, so measure the unclipped worst case against the clamp */
    { char note[64]; sprintf(note, UM_NOTE_FLOOR, "WWWWWWWWWWWWWWWWWWWWWWWW");
      chk("undo mode floor note (24-char name) is clipped by ui_ptext_fit, buffer holds it", 0, 47, (int)strlen(note), note);
      sprintf(note, UM_NOTE_FLOOR, ""); PF(note, 4, 232); }   /* the fixed part leaves room; the name itself is what ui_ptext_fit clips */
    PF(UM_NOTE_END, 4, 232); PF(UM_NOTE_NEWEST, 4, 232); PF(UM_NOTE_DEEP, 4, 232);
    sprintf(hd, UM_APPLYN, 48); PF(hd, 4, 232); PF(UM_APPLY1, 4, 232);
    sprintf(hd, UM_TOAST_UNDIDN, 48); PF(hd, 4, 232); sprintf(hd, UM_TOAST_REDIDN, 48); PF(hd, 4, 232);
    PF(UM_TOAST_UNDID1, 4, 232); PF(UM_TOAST_REDID1, 4, 232); }

  printf("\n== summary screen (#25) ==\n");
  /* pdna_summary.c footers, drawn at x=4 — the MACROS the screen draws, not copies of
   * them, so adding a word to a hint is what fails here rather than in someone's photo. */
#define SUMFOOT(s) PF(s, 4, 232);      /* B567 f2-14: drawn proportional */
  PDNA_SUM_FOOTS(SUMFOOT)
#undef SUMFOOT
  /* confirm_q panel: ui_panel(16, 44, 208, 60) so the ink must stop by x=224, and the
   * lines are drawn at x=28. This is where "A = write  (backup made first)" ran 44 px
   * past the panel and 28 px off the screen before it was shortened. */
#define PANEL_R 224
  chk("confirm panel", 28, PANEL_R - 28, (int)strlen("Save changes?") * SYS8_W, "Save changes?");
  chk("confirm panel", 28, PANEL_R - 28, (int)strlen("Keep this Pokemon?") * SYS8_W, "Keep this Pokemon?");
  chk("confirm panel", 28, PANEL_R - 28, (int)strlen("A = write (backup first)") * SYS8_W, "A = write (backup first)");
  chk("confirm panel", 28, PANEL_R - 28, (int)strlen("B = discard") * SYS8_W, "B = discard");
  chk("confirm panel", 28, PANEL_R - 28, (int)strlen("B = discard it") * SYS8_W, "B = discard it");

  printf("\n== summary screen: the IV reroll row (#25) ==\n");
  /* The button and its two history arrows share ONE 138 px card row: the label is centred
   * and the arrows sit hard against each end, so the label must not reach either of them. */
  T(PDNA_SUM_ROLL_LBL, PDNA_SUM_CARD_X + (PDNA_SUM_CARD_W
      - (int)strlen(PDNA_SUM_ROLL_LBL) * SYS8_W) / 2);
  chkv("reroll label clear of both arrows",
       (int)strlen(PDNA_SUM_ROLL_LBL) * SYS8_W, PDNA_SUM_CARD_W - 2 * SYS8_W - 2);
  T(PDNA_SUM_ARROW_L, PDNA_SUM_CARD_X);
  T(PDNA_SUM_ARROW_R, PDNA_SUM_CARD_X + PDNA_SUM_CARD_W - SYS8_W);
  T(PDNA_SUM_ROLLING, PDNA_SUM_CARD_X);
  /* The note row is ui_ptext_fit'd into the card width, so it can only clip itself —
   * measure every string it can hold, including the widest possible counter. */
  PF(PDNA_SUM_NOTE_IDLE,   PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
  PF(PDNA_SUM_NOTE_VIEW,   PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
  PF(PDNA_SUM_NOTE_BADEGG, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
  { char b[48];
    /* the widest counter the ring can ever print: two 2-digit numbers at capacity, and
     * the longest of the three tails */
    sprintf(b, PDNA_SUM_NOTE_FMT, IVH_CAP, IVH_CAP, PDNA_SUM_TAIL_ORIG);
    PF(b, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
    sprintf(b, PDNA_SUM_NOTE_FMT, IVH_CAP, IVH_CAP, PDNA_SUM_TAIL_IVONLY);
    PF(b, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
    sprintf(b, PDNA_SUM_NOTE_FMT, IVH_CAP, IVH_CAP, PDNA_SUM_TAIL_PIDIV);
    PF(b, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W); }

  printf("\n== summary screen: the \"PID moves\" confirm panel (#25) ==\n");
  /* Title and hint are sys8; the five variable lines are proportional (ui_ptext_fit),
   * because "Nat ADAMANT>ADAMANT" is 19 glyphs = 152 px at sys8's fixed cell against a
   * 120 px column. All of them are measured at the widest value they can hold. */
#define RC_TX (PDNA_SUM_RC_X + PDNA_SUM_RC_PAD)
  chk("confirm PID panel", RC_TX, PDNA_SUM_RC_TEXT_W,
      (int)strlen(PDNA_SUM_RC_TITLE) * SYS8_W, PDNA_SUM_RC_TITLE);
  chk("confirm PID panel", RC_TX, PDNA_SUM_RC_TEXT_W,
      (int)strlen(PDNA_SUM_RC_HINT) * SYS8_W, PDNA_SUM_RC_HINT);
  PF(PDNA_SUM_RC_TRADE,     RC_TX, PDNA_SUM_RC_TEXT_W);
  PF(PDNA_SUM_RC_SHINY_ON,  RC_TX, PDNA_SUM_RC_TEXT_W);
  PF(PDNA_SUM_RC_SHINY_OFF, RC_TX, PDNA_SUM_RC_TEXT_W);
  { char b[48];
    sprintf(b, PDNA_SUM_RC_NAT_FMT, PDNA_SUM_RC_NAT_LONGEST, PDNA_SUM_RC_NAT_LONGEST);
    PF(b, RC_TX, PDNA_SUM_RC_TEXT_W);
    sprintf(b, PDNA_SUM_RC_SEX_FMT, "M", "F");      PF(b, RC_TX, PDNA_SUM_RC_TEXT_W);
    sprintf(b, PDNA_SUM_RC_ABI_FMT, 2u, 1u);        PF(b, RC_TX, PDNA_SUM_RC_TEXT_W);
    sprintf(b, PDNA_SUM_RC_UNO_FMT, 'W', '?');      PF(b, RC_TX, PDNA_SUM_RC_TEXT_W); }
  /* ...and the three vertical facts the row depends on: the note must finish above the
   * screen's footer rule, the panel must clear the footer, and the button must not sit on
   * top of its own note. */
  chkv("reroll note above the footer rule",
       PDNA_SUM_NOTE_Y + UI_ROW_H, UI_FOOTER_RULE_Y - 1);
  chkv("PID-moves panel above the footer",
       PDNA_SUM_RC_Y + PDNA_SUM_RC_H, UI_FOOTER_Y - 1);
  chkv("reroll button clear of its note row",
       PDNA_SUM_ROLL_Y + UI_ROW_H, PDNA_SUM_NOTE_Y - 1);
  /* the framed button box must not reach into the note row either */
  chkv("reroll box clear of its note row",
       PDNA_SUM_ROLL_Y + PDNA_SUM_ROLL_BOX_DY + PDNA_SUM_ROLL_BOX_H, PDNA_SUM_NOTE_Y - 1);

  printf("\n== day-care yard (#21) ==\n");
  /* The three-row status panel. Geometry from pdna_layout.h (PDNA_DCY_*), which is what
   * source/pdna_main.c draws it with: text starts at PDNA_DCY_TEXT_X and may ink up to
   * the panel's right border column, i.e. PDNA_DCY_TEXT_W pixels. There is no vertical
   * slack at all (see the descender check at the end of this file), so anything added
   * here has to fit the WIDTH exactly. */
#define DC_PANEL_W PDNA_DCY_TEXT_W
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("They get along very well!"), "They get along very well!");
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("They'd rather be elsewhere."), "They'd rather be elsewhere.");
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("(no Egg: incompatible pair)"), "(no Egg: incompatible pair)");
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("An EGG is ready to collect!"), "An EGG is ready to collect!");
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("Egg check ~9999 steps (70%)"), "Egg check ~9999 steps (70%)");
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("One Pokemon is boarding."), "One Pokemon is boarding.");
  chk("daycare panel", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("No Pokemon are boarding."), "No Pokemon are boarding.");
  /* pk_daycare_yard_note's three returns — the lines that say what is actually yours */
  chk("yard note", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("Others are just visiting."), "Others are just visiting.");
  chk("yard note", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("Both Day-Care slots are full."), "Both Day-Care slots are full.");
  chk("yard note", PDNA_DCY_TEXT_X, DC_PANEL_W, pwidth("The Day-Care holds 2 Pokemon."), "The Day-Care holds 2 Pokemon.");
  P(PDNA_DCY_HINT_PAIR, 4);
  P("Lady (empty)  " PDNA_DCY_HINT_PAIR, 4);          /* F5: the empty-slot footer, worst slot name */
  P("Boarder (empty)  A menu  B back", 4);
  P(PDNA_DCY_HINT_PUT, 4);
  /* B567 f4-16: two boarders' names on one row, without levels (the fallback) */
  chk("daycare pair", PDNA_DCY_TEXT_X, PDNA_DCY_TEXT_W, pwidth("BELLSPROUT & VICTREEBEL"), "BELLSPROUT & VICTREEBEL");
  /* the Settings screen's own one-liner about them (drawn there, checked here with
   * its neighbours) */
  P(PDNA_SET_NOTE, PDNA_SET_HELP_X);
  /* the title-bar slot counter is right-aligned to x=236, so it must not reach the
   * "DAY CARE" title, which ends at 4 + 8*8 = 68 px */
  chk("daycare title bar", 236 - pwidth("Boarding 2/2"), 236 - 68,
      pwidth("Boarding 2/2"), "Boarding 2/2");

  /* ======================================================================== */
  /* ==== BEGIN: legality report screen (source/pdna_legality.c) ============ */
  /* ======================================================================== */
  printf("\n== legality report: banner ==\n");
  /* The banner word is fixed-width at x=4; the mon's NAME is drawn from x=104, so
   * the widest verdict must stop before that or the two collide. */
  chk("banner word", 4, 100, (int)strlen("QUESTIONABLE") * SYS8_W, "QUESTIONABLE");
  chk("banner word", 4, 100, (int)strlen("ILLEGAL") * SYS8_W, "ILLEGAL");
  chk("banner word", 4, 100, (int)strlen("CANNOT TELL") * SYS8_W, "CANNOT TELL");
  chk("banner word", 4, 100, (int)strlen("LEGAL") * SYS8_W, "LEGAL");
  /* subtitles: ui_ptext_fit(4, 12, 232, ...) */
  PF("Values the games cannot produce.", 4, 232);
  PF("Worth a look, not an accusation.", 4, 232);
  /* the two origin_sub_text() lines that are not an origin line (the origin lines themselves
   * are bounded by want_origin_fits in host_legality_hooks_test.c: 40 bytes, 232 px) */
  PF("Some checks are missing in this build", 4, 232);
  PF("PokeDNA does not know this origin", 4, 232);
  PF("Has an XD tutor move: not checked", 4, 232);

  printf("\n== legality report: category headers + rows ==\n");
  /* pk2_cat_name() drawn with ui_text at x=4; the divider rule starts after it. */
  T("STRUCTURE", 4); T("MOVES", 4); T("PID/RNG", 4);
  T("MET", 4); T("EGG", 4); T("FLAGS", 4);
  /* every row and note: ui_ptext_fit(14, y, 218, ...) */
  PF("No impossible or odd values found.", 14, 218);
  PF("More findings than fit; list cut off.", 14, 218);
  PF("Move-source checks: not in this build.", 14, 218);
  PF("Encounter checks: not in this build.", 14, 218);
  /* the two rows a pick adds at the top (origin_pick.h), widest "You say:" row, then every check
   * line, taken from the real functions */
  PF("You say: GameCube bonus disc (not proven)", 14, 218);
  /* the PIDIV-fallback rows this screen appends itself (worst case of each shape) */
  PF("RNG: no method makes this PID+IVs", 14, 218);
  PF("SELFDESTRUCT: only taught in XD", 14, 218);
  PF("RNG: Method 4 (Unown), seed 89ABCDEF", 14, 218);
  /* widest of pk_pidiv_exempt_name()'s eight strings; the "seed" line above is the
   * widest of pk_pidiv_method_name()'s seven */
  PF("RNG check skipped: unknown origin", 14, 218);
  /* the longest strings gen3_legality2.c can hand this screen — a Pk2Row is 39
   * chars and they render HERE, so their fit is this screen's problem */
  PF("Ability slot does not match the PID", 14, 218);
  PF("Name too long for a JP-language mon", 14, 218);
  PF("Mew/Deoxys lacks the event flag", 14, 218);
  /* E6 met-place wording (F5): the legality row budget and the 184 px message budget */
  PF("Its game has no such place.", 14, 218);  PF("Its game has no such place.", 14, 184);
  PF("Hatched where no game can.", 14, 218);  PF("Hatched where no game can.", 14, 184);
  /* create-a-mon "not found in this game" dialog (pdna_main.c create_warn_not_in_game): msg_wait lines */
  PF("Not found in this game.", 28, 184);  PF("May be flagged.", 28, 184);

  printf("\n== legality report: footers + busy panels ==\n");
  P("PokeDNA only reads here. Nothing is changed.", 4);
  P(PDNA_FOOT_LEG_FULL, 4);
  P(PDNA_FOOT_LEG_ORIGIN, 4);
  P(PDNA_FOOT_LEG_SWEEP, 4);
  P(PDNA_FOOT_LEG_HELP, 4);
  /* RNG busy panel: ui_panel(40, 62, 160, 38) -> ink must stop by x=198 */
  chk("rng panel", 48, 198 - 48, (int)strlen("RNG CHECK") * SYS8_W, "RNG CHECK");
  PF("Searching 65,536 seeds...", 48, 150);

  printf("\n== legality report: box sweep ==\n");
  /* sweep progress panel: ui_panel(24, 58, 192, 46) -> ink must stop by x=214 */
  chk("sweep panel", 32, 214 - 32, (int)strlen("BOX SWEEP") * SYS8_W, "BOX SWEEP");
  PF("Fast checks, no RNG search.", 32, 182);
  PF("Checking 30 of 30...", 32, 176);   /* erased/redrawn in a 176 px band */
  /* list header: "BOX SWEEP" (sys8, ends at 76) plus a right-aligned counter */
  chk("sweep counter", 236 - pwidth("30 of 30 flagged"), 236 - 76,
      pwidth("30 of 30 flagged"), "30 of 30 flagged");
  /* one row = marker | slot no. | name (32..132) | verdict (138..216) | count.
   * The verdict column is the tight one: QUESTIONABLE has to fit 78 px. */
  PF("QUESTIONABLE", 138, 78);
  PF("ILLEGAL", 138, 78);
  PF("x30", 234 - 18, 18);
  /* empty-box state, drawn at x=8 */
  P("Nothing questionable in this box.", 8);
  P("30 checked, all passed the fast checks.", 8);
  P("No Gen 3 Pokemon in this box.", 8);
  P("30 cannot tell. Open one to see why.", 8);
  P("The RNG check runs when you open one.", 8);
  P("Worst first. Only flagged cells listed.", 4);
  P("Worst first. 29 more cannot tell. RNG not run.", 4);
  P(PDNA_FOOT_SWEEP, 4);
  P("B back", 4);

  printf("\n== legality report: help pages ==\n");
  T("WHAT THE VERDICTS MEAN", 4);
  T("WHAT THIS SCREEN DOES", 4);
  T("QUESTIONABLE", 6);
  P("A more   B back", 4);
  /* The help prose is ui_ptext_wrap'd, so WIDTH is guaranteed — HEIGHT is not.
   * Each page lays paragraphs out top-down and must finish above the footer rule
   * at y=148, so count the wrapped lines the same way ui_ptext_break does. */
  {
    /* page 0: y=18, a 10 px heading before each of four paragraphs */
    int y = 18;
    y += 10; y += WRAPH("PokeDNA found its origin and nothing looks wrong. A careful fake can "
                        "still pass.");
    y += 10; y += WRAPH("Nothing wrong found, but its origin cannot be checked. Press A if "
                        "you know it.");
    y += 10; y += WRAPH("Something does not match the games. Worth a look, not an accusation.");
    y += 10; y += WRAPH("A value the games cannot make.");
    chkv("help page 1 height", y, 148);
    /* each entry is at most two lines (the plan's promise): 4 x (10 + 2 x 9 + 5) = 132 */
    chkv("help page 1 CANNOT TELL entry lines",
         wrap_lines("Nothing wrong found, but its origin cannot be checked. Press A if you "
                    "know it.", 228), 2);
    /* page 1: y=18, three paragraphs, no headings */
    y = 18;
    y += WRAPH("This screen only READS. PokeDNA never edits, fixes or releases "
               "anything because of these checks.");
    y += WRAPH("Opening a Pokemon also searches 65,536 seeds for one that makes its PID and IVs. "
               "Known event and GameCube Pokemon are compared with a list. A match shows the data "
               "fits. It is not proof. Eggs and trades are exempt.");
    y += WRAPH("R sweeps all 30 cells of this box with the fast checks only. The RNG "
               "check runs when you open one.");
    chkv("help page 2 height", y, 148);
  }
  /* ---- B560 A2: the "Where is it from?" list, from the real words (origin_pick.c) ---- */
  printf("\n== legality report: where is it from ==\n");
  T("WHERE IS IT FROM?", 4);
  PF("Pick what you know. Nothing is saved.", 8, 224);
  P(PDNA_FOOT_WHERE, 4);
  for (int id = 1; id < OP_GB_FIRST; id++) {
    const char* w = origin_pick_word((uint8_t)id);
    if (w) PF(w, 12, 216);                       /* row text: ui_ptext_fit(12, y, 216, ...) */
  }
  {
    static const uint8_t k_org[] = { PK2_ORG_UNKNOWN, PK2_ORG_MARKED_TRADE,
                                     PK2_ORG_EVENT_EGG, PK2_ORG_EVENT, PK2_ORG_GC };
    /* two records reach every branch of the check lines: a Game Boy species that has met level 5,
     * and a Hoenn species that is an egg (national 25 / 252) */
    for (unsigned o = 0; o < sizeof k_org; o++)
      for (int v = 0; v < 2; v++)
        for (int id = 1; id < OP_GB_FIRST; id++) {
            PkMon m; Pk2Report R;
            memset(&m, 0, sizeof m); memset(&R, 0, sizeof R);
            m.species = v ? 277 : 25;       /* internal 277 = national 252; 25 = Pikachu */
            m.isEgg = v; m.metLevel = v ? 0 : 5;
            R.origin = k_org[o]; R.grade = PK2_CANNOT_TELL;
            OriginPick pk;
            if (!origin_pick_check(&m, &R, (uint8_t)id, &pk)) continue;
            PF(pk.say, 14, 218);                 /* the two rows a pick adds: ui_ptext_fit(14, y, 218) */
            PF(pk.line, 14, 218);
        }
  }
  /* ---- B577: the listed event and GameCube lines, from gift_check.c ----------
   * Report rows and pick lines are 218 px. The literals are read from the source;
   * the composed lines are built here with the widest name, id, seed and move. */
  printf("\n== listed event and GameCube lines (B577), from gift_check.c ==\n");
  {
    static Lits L;
    lits_load("source/gift_check.c", &L);
    static const char* const k_banned[] = { "official", "genuine", "authentic", "real", "verified",
                                            "certified", "approved", "guaranteed", "licensed" };
    for (int i = 0; i < L.n; i++) gift_text(L.s[i], k_banned, sizeof k_banned / sizeof *k_banned);
    static const char* const k_field[] = { "Trainer id", "Trainer name", "Level", "Language", "Game",
                                           "Event mark", "Ball", "Trainer gender" };
    for (unsigned f = 0; f < sizeof k_field / sizeof *k_field; f++) {
      int in_source = 0;
      for (int i = 0; i < L.n; i++) if (!strcmp(L.s[i], k_field[f])) in_source = 1;
      chkv_min("a field name is gift_check.c's own", in_source, 1);
      char w[64];
      snprintf(w, sizeof w, "%s does not fit that event.", k_field[f]); gift_text(w, k_banned, 0);
      snprintf(w, sizeof w, "%s does not fit that gift.", k_field[f]);  gift_text(w, k_banned, 0);
    }
    const char* wide = "";
    for (int m = 1; m <= 354; m++) if (pwidth(pk_move_name((uint16_t)m)) > pwidth(wide)) wide = pk_move_name((uint16_t)m);
    char w[80];
    gift_text("Fits event: WWWWWWW, id 65535", k_banned, 0);
    gift_text("Fits a GameCube gift, id 65535", k_banned, 0);
    gift_text("GameCube RNG fits, seed DDDDDDDD", k_banned, 0);
    gift_text("Event RNG fits, seed DDDDDDDD", k_banned, 0);
    snprintf(w, sizeof w, "Move not checked: %s", wide); gift_text(w, k_banned, 0);
  }

  /* ---- B562: Game Boy Pokemon ---------------------------------------------- */
  printf("\n== legality report: Game Boy rows (S2), from gb_legality.c ==\n");
  {
    static Lits L;
    lits_load("source/gb_legality.c", &L);
    const char* wide = "";
    for (int m = 1; m <= 251; m++) if (pwidth(pk_move_name((uint16_t)m)) > pwidth(wide)) wide = pk_move_name((uint16_t)m);
    int floor_max = 0;
    for (int d = 1; d <= 251; d++) if (gbl_floor((uint16_t)d) > floor_max) floor_max = gbl_floor((uint16_t)d);
    char below_lv[4], below_fl[4];                        /* R8: level < floor, so both are bounded by it */
    snprintf(below_lv, sizeof below_lv, "%d", floor_max - 1);
    snprintf(below_fl, sizeof below_fl, "%d", floor_max);
    chkv_min("a level table is linked", floor_max, 40);
    int rows = 0;
    for (int i = 0; i < L.n; i++) {
      char t[LIT_LEN]; size_t k = 0; int num = 0;
      const int below = strstr(L.s[i], "is below") != NULL;
      for (const char* f = L.s[i]; *f; f++) {
        const char* put = NULL;
        if (f[0] == '%' && f[1] == 's') put = wide;
        if (f[0] == '%' && f[1] == 'd') { put = below ? (num ? below_fl : below_lv) : "255"; num++; }
        if (put) { k += (size_t)snprintf(t + k, sizeof t - k, "%s", put); f++; }
        else if (k < sizeof t - 1) t[k++] = *f;
        t[k] = 0;
      }
      rows++;
      PF(t, 14, 218);
      chkv("row fits PK2_TEXT_LEN", (int)strlen(t), PK2_TEXT_LEN - 1);
    }
    chkv_min("gb_legality.c rows found", rows, 25);
    chkv_min("widest move name found", pwidth(wide), pwidth("THUNDERPUNCH"));
  }
  printf("\n== legality report: Game Boy screen and help (S3) ==\n");
  {
    static Lits L;
    lits_load("source/pdna_legality.c", &L);
    PF(pinned(&L, "This Pokemon could not be read"), 4, 232);
    P(pinned(&L, "Worst first. %d more cannot tell."), 4);
    P("Worst first. 29 more cannot tell.", 4);
    pinned(&L, "%d cannot tell. Open one to see why.");
    const char* legal = pinned(&L, "It fits the games and nothing looks wrong. A careful fake can still pass.");
    const char* grey  = pinned(&L, "Nothing wrong found, but its origin cannot be checked. Press A if you know it.");
    const char* quest = pinned(&L, "Something does not match the games. Worth a look, not an accusation.");
    const char* ill   = pinned(&L, "A value the games cannot make.");
    const char* reads = pinned(&L, "This screen only READS. PokeDNA never edits, fixes or releases anything because of these checks.");
    const char* store = pinned(&L, "Only Crystal saves store where a Pokemon was met. PokeDNA checks its level, moves and EXP against all six games.");
    pinned(&L, "R sweeps all %d cells of this box with the same checks.");
    int y = 18;
    y += 10; y += WRAPH(legal); y += 10; y += WRAPH(grey); y += 10; y += WRAPH(quest); y += 10; y += WRAPH(ill);
    chkv("GB help page 1 height", y, 148);
    chkv("GB help LEGAL lines", wrap_lines(legal, 228), 2);
    y = 18;
    y += WRAPH(reads); y += WRAPH(store); y += WRAPH("R sweeps all 30 cells of this box with the same checks.");
    chkv("GB help page 2 height", y, 148);
    chkv("GB help 'only Crystal saves store' lines", wrap_lines(store, 228), 3);
  }
  printf("\n== legality report: Game Boy where is it from (S4) ==\n");
  {
    for (int id = OP_GB_FIRST; id < 256; id++) {
      const char* w = origin_pick_word((uint8_t)id);
      if (w) PF(w, 12, 216);
    }
    /* every branch of the Game Boy check lines: bare Gen-2 records and a grey report of each kind */
    static const struct { uint8_t dex, level; uint16_t otid; uint8_t origin; } k[] = {
      { 151, 5, 22796, PK2_ORG_EVENT }, { 151, 5, 1, PK2_ORG_EVENT }, { 251, 29, 1, PK2_ORG_EVENT },
      { 251, 30, 1, PK2_ORG_EVENT }, { 152, 10, 2000, PK2_ORG_UNKNOWN }, { 152, 10, 1, PK2_ORG_UNKNOWN } };
    int lines = 0;
    for (unsigned o = 0; o < sizeof k / sizeof k[0]; o++)
      for (int id = 1; id < 256; id++) {
        GbEditMon e; Pk2Report R; OriginPick pk;
        memset(&e, 0, sizeof e); memset(&R, 0, sizeof R);
        e.gen = GB_GEN2; e.rec[0] = k[o].dex; e.rec[0x1F] = k[o].level;
        gb_set_otid(&e, k[o].otid);
        R.grade = PK2_CANNOT_TELL; R.origin = k[o].origin;
        if (!origin_pick_check_gb(&e, &R, (uint8_t)id, &pk)) continue;
        lines++;
        PF(pk.say, 14, 218);
        PF(pk.line, 14, 218);
      }
    chkv_min("Game Boy check lines reached", lines, 14);
  }
  /* ==== END: legality report screen ====================================== */

  /* ======================================================================== */
  /* ==== BEGIN: Game Boy import (source/pdna_gen12.c + the read-only mon  == */
  /* ====        menu in source/pdna_main.c)                              === */
  /* ======================================================================== */
  printf("\n== GB import: info page ==\n");
  /* Header line: ui_ptext_fit(4, 18, 232, ...). Worst case is the longest version
   * name + a 7-glyph player + a 5-digit id. */
  PF("Red/Blue/Yellow  -  MMMMMMM  ID 65535", 4, 232);
  /* The honest line is WRAPPED at 232 px into at most 2 lines starting at y=30; the
   * divider under it is at y=50, so 2 lines at 9 px pitch is the whole budget. */
  chkv("honest line fits 2 wrapped lines",
       wrap_lines("Converted copy - not a native Gen 3 Pokemon.", 232), 2);
  PF("Pokemon in this save: 999", 4, 232);
  PF("Ready to copy: 999", 4, 232);
  PF("Shown but locked: 999", 4, 232);
  PF("Slots we cannot read: 999", 4, 232);
  /* The closing paragraph is wrapped at 232 px from y=105 with a 9 px pitch, capped at
   * 3 lines (S5-B Part E, pdna_gen12.c gb_info_page: dropped from 4 -- see that call
   * site's own comment for why). The footer rule is at y=147, so 3 lines PLUS the
   * sidecar count line's own row must both clear it. */
  {
    int para_lines = wrap_lines(
        "Copy a Pokemon here, then paste it into your Gen 3 boxes or the Bank. "
        "This Game Boy save is only ever read.", 232);
    chkv("info paragraph actually wraps to <= 3 lines (the cap)", para_lines, 3);
    chkv("info paragraph fits above the footer", 105 + para_lines * 9, 147);
    /* S5-B Part E: the "N here came from Gen 3" line lands exactly one 9px row below
     * the (now capped-at-3) paragraph -- deterministic, not a padded worst case. A
     * 2-digit count ("30" -- a box tops out well under 100) is the widest plausible
     * prefix. */
    PF("30" PDNA_SIDECAR_INFO_SUFFIX, 4, 232);
    chkv("sidecar count line clears the footer", 105 + para_lines * 9 + 9, 147);
  }
  T("A browse  SEL list  B back", 4);

  printf("\n== GB import: not-transferable list ==\n");
  T("NOT TRANSFERABLE", 4);
  PF("Where they are, and why they stay:", 4, 232);
  PF("Every Pokemon here can be copied.", 4, 232);
  PF("More than fit; the rest are in the boxes.", 4, 232);
  /* Three columns per row: where (x=4, 60 px), species (x=66, 74 px), reason
   * (x=142, 94 px). The widest of each. */
  PF("BOX 14 #20", 4, 60);
  PF("PARTY #6", 4, 60);
  PF("BELLSPROUT", 66, 74);          /* a 10-glyph Gen-1/2 species name */
  PF("NIDORAN?", 66, 74);
  PF("NIDORAN\xE2\x99\x80", 66, 74);   /* B561-L4: the real signs, 46 px like the "?" above */
  PF("NIDORAN\xE2\x99\x82", 66, 74);
  T("B back", 4);

  printf("\n== GB import: read-only mon menu (pdna_main.c) ==\n");
  /* The panel and its insets are PDNA_MONMENU_* (pdna_layout.h) — the same numbers
   * app_mon_menu_readonly draws with. The prose below is pdna_gen12.c's "why this one
   * is locked" set, which is why it is measured here and not with the popup geometry. */
#define RO_PROSE_X (PDNA_MONMENU_X + PDNA_MONMENU_PAD)
#define RO_PROSE_W PDNA_MONMENU_PROSE_W
#define RO_ROW_X   (PDNA_MONMENU_X + PDNA_MONMENU_ROW_DX)
  PF("Converted copy", RO_PROSE_X, RO_PROSE_W);
  PF("Egg: can't move", RO_PROSE_X, RO_PROSE_W);
  PF("Holding an item", RO_PROSE_X, RO_PROSE_W);
  PF("Glitch Pokemon", RO_PROSE_X, RO_PROSE_W);
  PF("Bad move data", RO_PROSE_X, RO_PROSE_W);
  PF("Bad level data", RO_PROSE_X, RO_PROSE_W);
  PF("No ID could fit", RO_PROSE_X, RO_PROSE_W);
  PF("Can't convert", RO_PROSE_X, RO_PROSE_W);
  /* BACKLOG #54 T1: PDNA_ROMHACK_NOTE is the g_src_note this menu draws when a
   * Gen-3 save is opened against a hack-flagged ROM (app_src_readonly_set(0,
   * PDNA_ROMHACK_NOTE), pdna_main.c view_save()) — same prose geometry as the
   * GB-import "why locked" strings above. */
  PF(PDNA_ROMHACK_NOTE, RO_PROSE_X, RO_PROSE_W);
  /* BACKLOG #166 review F1: AppSrcOps.lift_why's grey line (RO_MOVE's own refusal
   * reason) draws at this SAME prose geometry -- gb_lift_why_bs's coarse buckets
   * (source/pdna_gen12.c), not gbs_status_text()'s verbatim wording (sized for
   * msg_wait's 184 px, not this 88 px panel). */
  PF(PDNA_GB_LIFT_WHY_FLOOR, RO_PROSE_X, RO_PROSE_W);
  PF(PDNA_GB_LIFT_WHY_MAIL,  RO_PROSE_X, RO_PROSE_W);
  PF(PDNA_GB_LIFT_WHY_BOX,   RO_PROSE_X, RO_PROSE_W);
  PF(PDNA_GB_LIFT_WHY_OTHER, RO_PROSE_X, RO_PROSE_W);
  PF(PDNA_GB_LIFT_WHY_VIEW,  RO_PROSE_X, RO_PROSE_W);
  PF(PDNA_GB_LIFT_WHY_OMEGA, RO_PROSE_X, RO_PROSE_W);
  PF(PDNA_GB_LIFT_WHY_SAVE,  RO_PROSE_X, RO_PROSE_W);
  chk("ro menu row", RO_ROW_X, PDNA_MONMENU_ROW_W,
      (int)strlen(PDNA_LBL_LEGALITY) * SYS8_W, PDNA_LBL_LEGALITY);
  chk("ro menu row", RO_ROW_X, PDNA_MONMENU_ROW_W,
      (int)strlen(PDNA_LBL_CANCEL) * SYS8_W, PDNA_LBL_CANCEL);
  chk("ro menu foot", RO_PROSE_X, PDNA_MONMENU_W - 2 * PDNA_MONMENU_PAD,
      (int)strlen(PDNA_MONMENU_FOOT_TXT) * SYS8_W, PDNA_MONMENU_FOOT_TXT);

  printf("\n== GB import: message panels ==\n");
  /* s_msg: ui_text title at x=20, body via ui_ptext_fit(20, .., 200, ..); the panel
   * is ui_panel(12, 50, 216, ..) so ink must stop by x=228. */
  chk("gb msg title", 20, 228 - 20, (int)strlen("NOT A GB SAVE") * SYS8_W, "NOT A GB SAVE");
  chk("gb msg title", 20, 228 - 20, (int)strlen("CANNOT OPEN") * SYS8_W, "CANNOT OPEN");
  chk("gb msg title", 20, 228 - 20, (int)strlen("NOT NOW") * SYS8_W, "NOT NOW");
  PF("Save the Pokemon you moved,", 20, 200);
  PF("then open the GB save.", 20, 200);
  PF("The file could not be read.", 20, 200);
  /* every refusal reason pdna_gen12_mount can hand s_msg */
  PF("Not a Game Boy save file.", 20, 200);
  PF("Wrong size for a GB save.", 20, 200);
  PF("Japanese saves not supported yet.", 20, 200);
  PF("GB save checksum failed (corrupt?).", 20, 200);
  PF("Could not read the GB header.", 20, 200);
  PF("Unrecognised file.", 20, 200);
  /* ==== END: Game Boy import ============================================== */

  /* ==== ADDED for the GB mon editor screen (source/pdna_gbedit.c) + its persist-path
   * popups (source/pdna_gen12.c gb_edit_hook/gb_edit_persist) — every fixed string
   * both draw now lives in pdna_layout.h as a PDNA_GBEDIT_* macro so this test reads
   * the SAME literal the screen does, not a re-typed copy (this file's own rule). */
  /* B559 C1: the second-copy notices, all in msg_wait (x=28, 184 px). */
  PF(PDNA_TORN_TITLE, 28, 184);
  PF(PDNA_TORN_L1, 28, 184);
  PF(PDNA_TORN_L2, 28, 184);
  PF(PDNA_TORN_XS_L1, 28, 184);
  PF(PDNA_TORN_XS_L2, 28, 184);
  PF(PDNA_FIXED_TITLE, 28, 184);
  PF(PDNA_FIXED_L1, 28, 184);
  PF(PDNA_FIXED_L2, 28, 184);
  PF(PDNA_COPYFAIL_TITLE, 28, 184);
  PF(PDNA_COPYFAIL_L2, 28, 184);
  /* B559 C2: the open path. USECOPY_L1 is app_confirm's (wrapped to 2 lines at 184 px); SECOND_WHY / SECOND_FOOT are the
   * read-only why line (x=20, 208 px) and footer (x=4), 8 px a letter. */
  PF(PDNA_NOFIX_TITLE, 28, 184);
  PF(PDNA_NOFIX_L1, 28, 184);
  PF(PDNA_NOFIX_L2, 28, 184);
  PF(PDNA_OLDSLOT_L1, 28, 184);
  PF(PDNA_OLDSLOT_L2, 28, 184);
  PF(PDNA_CLEARED_COPY, 28, 184);
  PF(PDNA_USECOPY_TITLE, 28, 184);
  chkv("PDNA_USECOPY_L1 wraps to <= 2 lines (app_confirm's own cap)", wrap_lines(PDNA_USECOPY_L1, 184), 2);
  chk("text", 20, 208, (int)strlen(PDNA_SECOND_WHY) * SYS8_W, PDNA_SECOND_WHY);
  T(PDNA_SECOND_FOOT, 4);
  printf("\n== GB mon editor ==\n");
  T(PDNA_GBEDIT_TITLE, 4);
  T(PDNA_GBEDIT_CONFIRM_TITLE, 20);
  PF(PDNA_GBEDIT_WRITE_ANYWAY, 20, PDNA_GBEDIT_CONFIRM_W);
  T(PDNA_GBEDIT_A_WRITE, 20);
  T(PDNA_GBEDIT_B_CANCEL, 20);
  T(PDNA_GBEDIT_BAK_L1, 20);
  T(PDNA_GBEDIT_BAK_L2, 20);
  T(PDNA_GBEDIT_KEEP_TITLE, 20);   /* G1 review LOW-6 */
  T(PDNA_GBHOF_DISCARD_TITLE, 20); /* b194 re-verify: the HoF discard confirm */
  T(PDNA_GBEDIT_KEEP_A, 20);
  T(PDNA_GBEDIT_KEEP_B, 20);
  {
    /* confirm()'s dynamic prose block draws, worst case: an issue sentence wrapped to
     * PDNA_GBEDIT_CONFIRM_MAXLN lines, the "write anyway?" line + its gap, then a
     * stale-stats sentence also wrapped to PDNA_GBEDIT_CONFIRM_MAXLN lines — the exact
     * arithmetic confirm() itself does. Assert "B = cancel", the LOWER of the two
     * fixed lines below that block, still ends above the backup footer (moved to
     * PDNA_GBEDIT_BAK_Y1 for exactly this reason — see that macro's own comment). */
    int y = PDNA_GBEDIT_CONFIRM_Y0;
    y += PDNA_GBEDIT_CONFIRM_MAXLN * PDNA_GBEDIT_CONFIRM_LINE_H;
    y += PDNA_GBEDIT_CONFIRM_GAP;
    y += PDNA_GBEDIT_CONFIRM_MAXLN * PDNA_GBEDIT_CONFIRM_LINE_H;
    chkv("gbedit confirm: worst-case B=cancel line ends above the backup footer",
         y + PDNA_GBEDIT_AB_DY2 + UI_ROW_H - 1, PDNA_GBEDIT_BAK_Y1 - 1);
  }
  chkv("gbedit confirm: second backup footer line stays on-screen",
       PDNA_GBEDIT_BAK_Y2 + UI_ROW_H - 1, UI_SCR_H - 1);

  /* press()'s msg_wait popups — all through the (28, .., 184) clamp msg_wait itself
   * draws with (source/pdna_main.c msg_wait). */
  PF(PDNA_GBEDIT_BADCHARSET_TITLE, 28, 184);
  PF(PDNA_GBEDIT_BADCHARSET_L1,    28, 184);
  PF(PDNA_GBEDIT_BADNAME_L1,       28, 184);
  PF(PDNA_GBEDIT_MOVE_LATE_TITLE,  28, 184);
  PF(PDNA_GBEDIT_MOVE_LATE_L1,     28, 184);
  PF(PDNA_GBEDIT_MOVE_LATE_L2,     28, 184);
  PF(PDNA_GBEDIT_MOVE_DUP_TITLE,   28, 184);
  PF(PDNA_GBEDIT_MOVE_DUP_L1,      28, 184);
  PF(PDNA_GBEDIT_MOVE_DUP_L2,      28, 184);
  PF(PDNA_GBEDIT_GENDER_LOCKED_TITLE, 28, 184);   /* G1 review LOW-1 */
  PF(PDNA_GBEDIT_GENDER_LOCKED_L1,    28, 184);
  PF(PDNA_GBEDIT_DAYCARE_PARTY_TITLE, 28, 184);   /* D5, review-opus, BACKLOG #93 */
  PF(PDNA_GBEDIT_DAYCARE_PARTY_L1,    28, 184);
  PF(PDNA_GBEDIT_DAYCARE_PARTY_L2,    28, 184);   /* #368: the BODY line was clipped "...Day-Care tha~" */
  PF(PDNA_GBEDIT_DUP_PARTY_L1,        28, 184);

  PF(PDNA_GBCREATE_FULL_TITLE, 28, 184);   /* #398: the defensive full-box refusal gb_create_hook keeps */
  PF(PDNA_GBCREATE_FULL_L1,    28, 184);
  PF(PDNA_GB_GLITCH_PANEL_L1,  4, PDNA_BOX_PANEL_LABEL_W);
  PF(PDNA_GB_GLITCH_PANEL_L2,  4, PDNA_BOX_PANEL_LABEL_W);
  PF(PDNA_GB_GLITCH_DROP_L1,   28, 184);   /* B562: the refused drop onto a glitch record */
  PF(PDNA_GB_GLITCH_DROP_L2,   28, 184);

  /* BACKLOG #95 review C2: msg_wait's (28, .., 184) clamp again -- these are pre-
   * split across l1/l2 rather than wrapped (msg_wait's l1/l2 are each a single
   * ui_ptext_fit, not a wrap), exactly the failure mode this whole file exists to
   * catch if they had been handed over as one long sentence instead. */
  PF(PDNA_GBEDIT_SHINY_FORCED_TITLE,     28, 184);
  PF(PDNA_GBEDIT_SHINY_FORCED_MALE_L1,   28, 184);
  PF(PDNA_GBEDIT_SHINY_FORCED_MALE_L2,   28, 184);
  PF(PDNA_GBEDIT_SHINY_FORCED_FEMALE_L1, 28, 184);
  PF(PDNA_GBEDIT_SHINY_FORCED_FEMALE_L2, 28, 184);

  /* BACKLOG #95 review C4: app_confirm's own (28, 54, 184) title clamp / (28, 74, 184)
   * wrap -- same shape as every other app_confirm caller this file already measures
   * (e.g. the sidecar-corruption confirms below), so the same (28, 184) numbers. */
  PF(PDNA_GBEDIT_MAIL_TITLE, 28, 184);
  PF(PDNA_GBEDIT_MAIL_L1,    28, 184);

  /* BACKLOG #95 review C5: msg_wait's (28, .., 184) clamp, shared by both the Egg and
   * the Egg-holding-an-item refusals (gb_item_hook, pdna_gbedit.c). */
  PF(PDNA_GBEDIT_EGG_ITEM_TITLE, 28, 184);
  PF(PDNA_GBEDIT_EGG_ITEM_L1,    28, 184);

  /* pdna_gbtrainer.c's gbtr_id_edit_ok() -- same app_confirm (28, .., 184) clamp
   * (P1b review D6). */
  PF(PDNA_GBTRAINER_ID_WARN_TITLE, 28, 184);
  PF(PDNA_GBTRAINER_ID_WARN_L1,    28, 184);

  /* D1 fix (U2c 2nd re-verify): pdna_gbscreen.c's 1:1-mode side-bar legend, split
   * into a LEFT column (the fixed key name, kGbscrLegendKeys) and a RIGHT column
   * (the action word -- the base's kGbscrBaseActions, or a screen's own
   * gbscr_set_legend() override, e.g. pdna_gbtrainer.c's kLegendEdit/kLegendView).
   * Both bars share the SAME 36-px budget (GBSCR_ORIGIN_X - 4 on the left; on the
   * right, 240 - (GBSCR_ORIGIN_X + GBSCR_COLS*8) - 2 - 2, which is also 36 with
   * this shell's own constants) -- checked here at x=0 against that budget rather
   * than the real x, since only the WIDTH matters for either bar. Every string
   * that ever reaches gbscr_paint_legend_1to1() must be one of these macros
   * (pdna_layout.h) -- that is the whole point: a screen cannot invent a new key
   * or action word that isn't measured here. */
  {
    const int left_budget  = GBSCR_ORIGIN_X - 4;
    const int right_budget = 240 - (GBSCR_ORIGIN_X + GBSCR_COLS * 8) - 2 - 2;
    PF(PDNA_GBSCR_KEY_A,     0, left_budget);
    PF(PDNA_GBSCR_KEY_B,     0, left_budget);
    PF(PDNA_GBSCR_KEY_SEL,   0, left_budget);
    PF(PDNA_GBSCR_KEY_START, 0, left_budget);
    PF(PDNA_GBSCR_ACT_OK,    0, right_budget);
    PF(PDNA_GBSCR_ACT_BACK,  0, right_budget);
    PF(PDNA_GBSCR_ACT_SIZE,  0, right_budget);
    PF(PDNA_GBTR_ACT_EDIT,   0, right_budget);
    PF(PDNA_GBTR_ACT_SAVE,   0, right_budget);
    PF(PDNA_GBTR_ACT_MORE,   0, right_budget);
    PF(PDNA_GBSCR_ACT_JUMP,  0, right_budget);
    PF(PDNA_GBSCR_ACT_LISTS, 0, right_budget);
  }

  /* D2 fix (U2c 2nd re-verify): the plain trainer page's fallback header
   * ("GB ART: OFF") stays on line 1 (ui_text, fixed-width sys8 -- T()
   * below); every refusal reason is its OWN line 2 (ui_ptext_fit,
   * proportional face) at x=4 against GBTR_HEADER2_MAXW. */
  T(PDNA_GBTR_FALLBACK_TITLE, 4);
  /* P472 FX-S: plain bag/pack footer and right-aligned pocket title
   * (ui_ptext_right at 236; must start clear of the left title, ~x=108). */
  T("A edit  L/R pocket  B save", 4);
  PF("PC ITEM STORE (999)", 108, 236 - 108);
  PF("KEY ITEMS (999)", 108, 236 - 108);
  PF("TM/HM (999)", 108, 236 - 108);
  PF("ITEMS (999)", 108, 236 - 108);
  PF(PDNA_GBSCR_REASON_NO_ROM,      4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_NO_STACK,    4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_OPEN,        4, GBTR_HEADER2_MAXW);
  /* BACKLOG #79: split into two lines for msg_wait (184px each) */
  PF(PDNA_GBSCR_REASON_OPEN,        4, 184);  /* line 1 */
  PF(PDNA_GBSCR_REASON_OPEN_DETAIL, 4, 184);  /* line 2 detail */
  PF(PDNA_GBSCR_REASON_BAD_GEN,     4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_NO_TAIL,     4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_UNAVAILABLE, 4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_FORCED_TEST, 4, GBTR_HEADER2_MAXW);
  /* BACKLOG #98 D2: the two new fused-ROM-specific reasons (source/fused_gb.c's
   * FusedGbFailReason mapped in pdna_gbscreen.c's gbscr_open_inner()). */
  PF(PDNA_GBSCR_REASON_AMBIGUOUS_ROM, 4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_ORPHANED_ROM,  4, GBTR_HEADER2_MAXW);
  /* BACKLOG #148: the three gb_scan_guard stop reasons gbscr_open_inner()'s
   * widened scan can now report. */
  PF(PDNA_GBSCR_REASON_CANCELLED, 4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_TIMED_OUT, 4, GBTR_HEADER2_MAXW);
  PF(PDNA_GBSCR_REASON_READ_ERR,  4, GBTR_HEADER2_MAXW);

  /* BACKLOG #99 (b99 review P2): pdna_gbbag.c's plain-page fallback appends
   * " (key ids: list)" to whichever reason macro is live (siprintf("%.40s
   * (key ids: list)", reason), source/pdna_gbbag.c) -- that COMPOSED string
   * is what actually paints on line 2, not the bare macro measured above, so
   * it must be measured too, against the same GBTR_HEADER2_MAXW budget, for
   * every PDNA_GBSCR_REASON_* macro that can reach it. */
  {
    static const char* const reasons[] = {
      PDNA_GBSCR_REASON_NO_ROM,      PDNA_GBSCR_REASON_NO_STACK,
      PDNA_GBSCR_REASON_OPEN,        PDNA_GBSCR_REASON_BAD_GEN,
      PDNA_GBSCR_REASON_NO_TAIL,     PDNA_GBSCR_REASON_UNAVAILABLE,
      PDNA_GBSCR_REASON_FORCED_TEST,
      /* BACKLOG #148 */
      PDNA_GBSCR_REASON_CANCELLED,   PDNA_GBSCR_REASON_TIMED_OUT,
      PDNA_GBSCR_REASON_READ_ERR,
    };
    for (unsigned i = 0; i < sizeof reasons / sizeof reasons[0]; i++) {
      char reason2[80];
      snprintf(reason2, sizeof reason2, "%.40s (key ids: list)", reasons[i]);
      PF(reason2, 4, GBTR_HEADER2_MAXW);
    }
  }

  /* gb_edit_persist's SF_ERR_RENAME switch + gb_edit_hook's SF_ERR_UNWRITABLE hint —
   * same (28, .., 184) msg_wait clamp. PDNA_GBEDIT_UNCONFIRMED_L2 is deliberately
   * SHORTER than pdna_main.c's own wording for the same case ("Could not re-check the
   * card. Verify it." measures 191px, over budget there too — this file must not
   * copy that clip; see the macro's own comment in pdna_layout.h). */
  PF(PDNA_GBEDIT_UNCONFIRMED_TITLE, 28, 184);
  PF(PDNA_GBEDIT_UNCONFIRMED_L2,    28, 184);
  PF(PDNA_GBEDIT_TMPONLY_TITLE,     28, 184);
  PF(PDNA_GBEDIT_TMPONLY_L2,        28, 184);
  PF(PDNA_GBEDIT_TMPANDOLD_TITLE,   28, 184);
  PF(PDNA_GBEDIT_TMPANDOLD_L2,      28, 184);
  PF(PDNA_GBEDIT_XS_TMPANDOLD_L1,   28, 184);   /* B479: line 1 of a transfer's NOT SAVED panel */
  PF(PDNA_GBEDIT_SAVELOST_TITLE,    28, 184);
  PF(PDNA_GBEDIT_SAVELOST_L1,       28, 184);
  PF(PDNA_GBEDIT_SAVELOST_BAK,      28, 184);
  PF(PDNA_GBEDIT_SAVELOST_NOBAK,    28, 184);
  PF(PDNA_GBEDIT_UNWRITABLE_HINT,   28, 184);
  /* P8 4460: SF_WHERE_UNKNOWN, shared by all three save paths */
  PF(PDNA_SAVE_UNKNOWN_TITLE,       28, 184);
  PF(PDNA_SAVE_UNKNOWN_L1,          28, 184);
  PF(PDNA_SAVE_UNKNOWN_L2,          28, 184);

  /* box_save's own SF_ERR_RENAME switch (source/pdna_bank.c, BACKLOG #150 S150-0
   * review F4/XFER-C1) -- same (28, .., 184) msg_wait clamp. The TMP_ONLY case's l1 is
   * built at runtime (siprintf "Box is in %.28s.tmp", the box's own filename); the
   * worst case is box15.box (BANK_BOXES=16, pdna_bank.c box_path "box%02d.box"), typed
   * out literally here since PF takes the rendered string, not the format. */
  PF(PDNA_BANKSAVE_TMPONLY_TITLE,     28, 184);
  PF("Box is in box15.box.tmp",       28, 184);
  PF(PDNA_BANKSAVE_TMPONLY_L2,        28, 184);
  PF(PDNA_BANKSAVE_TMPANDOLD_TITLE,   28, 184);
  PF(PDNA_BANKSAVE_TMPANDOLD_L1,      28, 184);
  PF(PDNA_BANKSAVE_TMPANDOLD_L2,      28, 184);
  PF(PDNA_BANKSAVE_LOST_TITLE,        28, 184);
  PF(PDNA_BANKSAVE_LOST_L1,           28, 184);
  PF(PDNA_BANKSAVE_LOST_L2,           28, 184);
  PF(PDNA_BANKSAVE_UNCONFIRMED_TITLE, 28, 184);
  PF(PDNA_BANKSAVE_UNCONFIRMED_L1,    28, 184);
  PF(PDNA_BANKSAVE_UNCONFIRMED_L2,    28, 184);

  /* BACKLOG #163: the Bank screen's persistent per-box "BOX NOT SAVED" banner
   * (pdna_box.c's draw_box_banner, drawn through the SAME draw_banner() call as the
   * normal box-name/occupancy row it replaces while the box is unsaved). GAP (per this
   * file's own convention above): WP_X=78/WP_W=162 are private #defines inside
   * pdna_box.c, not a shared header, so the (80, 158) budget below is typed out by hand
   * rather than read from source -- draw_banner's own inner frame starts at
   * WP_X+2..WP_X+WP_W-2, i.e. 80..238. */
  PF(PDNA_BANK_UNSAVED_BANNER, 80, 158);

  /* review F5: box_save_or_keep_dirty's retry confirm (app_confirm, same 28/184 clamp
   * as its own ui_ptext_wrap call, source/pdna_main.c) and pdna_bank_show's exit-prompt
   * follow-up messages (msg_wait, the (28, .., 184) clamp every other message on this
   * screen uses) -- named PDNA_BANK_* in pdna_layout.h instead of the inline literals
   * they used to be. */
  PF(PDNA_BANK_RETRY_L1,    28, 184);
  PF(PDNA_BANK_LOST_L1,     28, 184);
  PF(PDNA_BANK_LOST_L2,     28, 184);
  PF(PDNA_BANK_DISCARD_L1,  28, 184);
  PF(PDNA_BANK_DISCARD_L2,  28, 184);
  PF(PDNA_BANK_META_TITLE,  28, 184);
  PF(PDNA_BANK_META_L1,     28, 184);
  PF(PDNA_BANK_META_L2,     28, 184);
  /* BACKLOG #382: the unread / heal-failed box notices (msg_wait, 28/184). */
  PF(PDNA_BANK_UNREAD_TITLE,   28, 184);
  PF(PDNA_BANK_UNREAD_L1,      28, 184);
  PF(PDNA_BANK_UNREAD_L2,      28, 184);
  PF(PDNA_BANK_HEALFAIL_TITLE, 28, 184);
  PF(PDNA_BANK_HEALFAIL_L1,    28, 184);
  PF(PDNA_BANK_HEALFAIL_L2,    28, 184);

  /* gb_edit_hook / gb_edit_persist's own gate + verdict popups — everything else the
   * S2 edit path draws. s_busy's own line ("Saving - do not power off") and the
   * caller-supplied line draw via ui_text at x=28 (T(), fixed sys8); every msg_wait
   * title/line is PF() at the same (28, .., 184) clamp as the rest of this screen. */
  T(PDNA_GBEDIT_BUSY_SAVING,  PDNA_BUSY_TEXT_X);
  /* BACKLOG #331: the shared busy panel's ink must clear its right border by >= 2 px. */
  {
    static const char* const busy[] = { PDNA_GBEDIT_BUSY_SAVING, PDNA_GBEDIT_BUSY_BACKUP,
        PDNA_GBEDIT_BUSY_WRITING, PDNA_GBCREATE_BUSY_TITLE, PDNA_GBCREATE_BUSY_LINE,
        /* hand-copied literals (drift guard): pdna_main.c busy_panel callers */
        "Preparing undo history...", "Writing flash save...", "Duplicating..." };
    for (unsigned i = 0; i < sizeof busy / sizeof busy[0]; i++)
      chkv(busy[i], PDNA_BUSY_TEXT_X + (int)strlen(busy[i]) * SYS8_W + 2,
           PDNA_BUSY_PANEL_X + PDNA_BUSY_PANEL_W - 1 - 1);
    chkv("busy panel left clearance >= 2", PDNA_BUSY_PANEL_X + 1 + 2, PDNA_BUSY_TEXT_X);
  }
  /* BACKLOG #348: every sys8 footer / hint row that was wider than the screen. The strings come from
   * pdna_layout.h (the shipped call sites draw those same macros); the x is the call site's (drift guard
   * -- change an x there, change it here):
   *   PDNA_FOOT_BASES_EDIT/_VIEW  pdna_main.c  ui_text(4, 152)  Secret Bases footer
   *   PDNA_FOOT_BROWSE            pdna_main.c  ui_text(2, UI_FOOTER_Y)  folder browser
   *   PDNA_FOOT_FLAGS_EDIT        pdna_main.c + pdna_gbflags.c  ui_text(4, 152)
   *   PDNA_FOOT_PBLOCK            pdna_main.c  ui_text(4, 152)  POKEBLOCK editor
   *   PDNA_FOOT_CLOCK_SYNC        pdna_main.c  ui_text(4, 152)  clock sync
   *   PDNA_FOOT_HOF_LEVEL/_PICK   pdna_gbhof.c  ui_text(4, 152)  (the gbhof trio = ONE screen family: level stepper,
   *                                member list and species list share the Hall-of-Fame editor chrome)
   *   PDNA_HINT_ABILITY           pdna_pick.c  ui_text(4, 140)
   *   PDNA_HINT_STARS_ON/_NA   pdna_trainer.c  ui_text(4, 62) / (4, 72)
   * Not table-driven by the sources: a ui_text literal is checked here only through its macro. */
  P(PDNA_FOOT_BASES_EDIT, 4);  P(PDNA_FOOT_BASES_VIEW, 4);
  /* B566 Secret Base detail: footer and the Visits / door lines are sys8; the rest are 184 px panel
   * lines at x=28 (msg_wait, app_confirm title) or sys8 popup rows at x=26. */
  P(PDNA_SB_FOOT_DETAIL, 4);
  T("Visits 9999  Deco 16/16" PDNA_SB_KEPT, 6);
  T("Door opens WWWWWWW's base", 6);        /* PDNA_SB_DOOR_FMT with a 7-letter name */
  T(PDNA_SB_ADD_TITLE, 22); T(PDNA_SB_ADD_PASTE, 26); T(PDNA_SB_ADD_PARTY, 26); T(PDNA_SB_ADD_NEW, 26);
  T(PDNA_SB_MENU_TITLE, 22); T(PDNA_SB_LOOK, 26); T(PDNA_SB_REMOVE, 26); T(PDNA_SB_KEEP, 26); T(PDNA_SB_UNKEEP, 26);
  PF(PDNA_SB_NOCOPY, 28, 184);    PF(PDNA_SB_NOEGG, 28, 184);     PF(PDNA_SB_ONEMON, 28, 184);
  PF(PDNA_SB_BADMON, 28, 184);
  PF(PDNA_SB_NOPARTY, 28, 184);
  T(PDNA_SB_PARTY_TITLE, 4);
  PF(PDNA_SB_FULL, 28, 184);      PF(PDNA_SB_KEPT_TITLE, 28, 184);
  PF(PDNA_SB_KEPT_L1, 28, 184);   PF(PDNA_SB_KEPT_L2, 28, 184);
  PF(PDNA_SB_LOOK_TITLE, 28, 184);
  PF("A new look changes the ID. The", 28, 184);   PF("next mix may add this base twice.", 28, 184);
  PF(PDNA_SB_OWN_TITLE, 28, 184); PF(PDNA_SB_OWN_L1, 28, 184);    PF(PDNA_SB_OWN_L2, 28, 184);
  PF(PDNA_SB_STUCK, 28, 184);     PF(PDNA_SB_INSIDE_L1, 28, 184); PF(PDNA_SB_INSIDE_L2, 28, 184);
  T(PDNA_FOOT_BROWSE, 2);
  T(PDNA_FOOT_FLAGS_EDIT, 4);
  PF(PDNA_GBFLAGS_CTR_FOOT_EDIT, 4, 232);  PF(PDNA_GBFLAGS_CTR_FOOT_VIEW, 4, 232);  PF(PDNA_GBFLAGS_NF_FOOT_EDIT, 4, 232);
  PF(PDNA_GBFLAGS_NF_FOOT_VIEW, 4, 232);  PF(PDNA_GBFLAGS_RAW_FOOT_EDIT, 4, 232);  PF(PDNA_GBFLAGS_RAW_FOOT_VIEW, 4, 232);
  PF(PDNA_GBHOF_LIST_FOOT_EDIT, 4, 232);  PF(PDNA_GBHOF_LIST_FOOT_VIEW, 4, 232);  PF(PDNA_GBHOF_DETAIL_FOOT, 4, 232);
  PF(PDNA_GBTR_BADGE_FOOT, 4, 232);  PF(PDNA_GBBAG_MENU_FOOT, 4, 232);
  T(PDNA_FOOT_PBLOCK, 4);
  T(PDNA_FOOT_CLOCK_SYNC, 4);
  T(PDNA_FOOT_HOF_LEVEL, 4);   T(PDNA_FOOT_HOF_PICK, 4);
  T(PDNA_HINT_ABILITY, 4);
  T(PDNA_HINT_STARS_ON, 4);    T(PDNA_HINT_STARS_NA, 4);
  T(PDNA_FOOT_TOGGLE, 4);
  P(PDNA_FOOT_CARD_FRONT, 4);  P(PDNA_FOOT_CARD_BACK, 4);
  T(PDNA_HINT_STARS_FIX, 4);   /* #422 pdna_trainer.c ui_text(4, 82) */
  /* BACKLOG #345: the "Press A" notice dialogs, panel-relative. Each literal is hand-copied from
   * its call site (drift guard -- change a string there, change it here):
   *   pdna_box.c  drop_chunk_pc_to_bank   "BANK WRITE FAILED" / "Kept in the save. Press A"
   *   pdna_box.c  box_drop_chunk          "CELLS NOT FREE YET" / "They hold mons you moved" / "out. Save first. Press A"
   *   pdna_box.c  box_drop_chunk          "TOO MANY MOVES" / "Save first, then continue."
   *   pdna_box.c  export_box_all          "NOTHING TO EXPORT" / "%d native skipped. Press A" / "Nothing to export. Press A"
   *   pdna_box.c  release_box_all         "BOX IS EMPTY" / "Nothing to release. Press A"
   *   pdna_gen12.c gb export / release    "Nothing to export. Press A" / "Nothing to release. Press A" (twins) */
  {
    static const char* const notice[] = { "BANK WRITE FAILED", "Kept in the save. Press A",
        "CELLS NOT FREE YET", "They hold mons you moved", "out. Save first. Press A",
        "TOO MANY MOVES", "Save first, then continue.", "NOTHING TO EXPORT", "30 native skipped. Press A",
        "Nothing to export. Press A", "BOX IS EMPTY", "Nothing to release. Press A" };
    for (unsigned i = 0; i < sizeof notice / sizeof notice[0]; i++) {
      chkv(notice[i], PDNA_NOTICE_TEXT_X + (int)strlen(notice[i]) * SYS8_W + 2,
           PDNA_NOTICE_PANEL_X + PDNA_NOTICE_PANEL_W - 1 - 1);
      chkv(notice[i], PDNA_NOTICE_TEXT_X + (int)strlen(notice[i]) * SYS8_W, SCR_W);
    }
    chkv("notice panel inside the screen", PDNA_NOTICE_PANEL_X + PDNA_NOTICE_PANEL_W, SCR_W);
    chkv("notice panel left clearance >= 2", PDNA_NOTICE_PANEL_X + 1 + 2, PDNA_NOTICE_TEXT_X);
  }
  T(PDNA_GBEDIT_BUSY_BACKUP,  PDNA_BUSY_TEXT_X);
  T(PDNA_GBEDIT_BUSY_WRITING, PDNA_BUSY_TEXT_X);
  /* B567 f4-1 */
  chkv("loading line", PDNA_BUSY_TEXT_X + (int)strlen(PDNA_GB_LOADING) * SYS8_W + 2, PDNA_BUSY_PANEL_X + PDNA_BUSY_PANEL_W - 1 - 1);
  /* B567 f4-21 / f4-6 */
  chkv("safety-copy busy line", PDNA_BUSY_TEXT_X + (int)strlen(PDNA_GBEDIT_BUSY_SAFETY) * SYS8_W + 2,
       PDNA_BUSY_PANEL_X + PDNA_BUSY_PANEL_W - 1 - 1);
  PF(PDNA_GB_SAVED_TITLE, 28, 184); PF(PDNA_GB_SAVED_L1, 28, 184); PF(PDNA_GB_SAVED_BAK, 28, 184); PF(PDNA_GB_TORN_EXIT_L1, 28, 184); PF(PDNA_GB_REOPEN_L2, 28, 184);
  T(PDNA_GBREP_TITLE " 2/2", 4); PF(PDNA_GBREP_MORE, 4, 232); T(PDNA_GBREP_FOOT_PAGES, 4); T(PDNA_GBREP_FOOT_ONE, 4);
  T(PDNA_BUSY_SAFETY,         PDNA_BUSY_TEXT_X);
  PF(PDNA_GBEDIT_READONLY_TITLE,    28, 184);
  /* b153 review F5: PDNA_GBEDIT_NEEDS_OMEGA was deleted (dead -- the GB refusal
   * sites now call app_gb_readonly_why(), never that literal). Its replacements,
   * the GB view-only wording (F2), are PF-checked here instead. */
  PF(PDNA_GB_VIEWONLY_WHY,          28, 184);
  PF(PDNA_GB_VIEWONLY_FOOT,         28, 184);
  PF(PDNA_GBEDIT_BOXWR_TITLE,       28, 184);
  PF(PDNA_GBEDIT_BOXRD_TITLE,       28, 184);
  PF(PDNA_GBEDIT_EMPTYSLOT_TITLE,   28, 184);
  PF(PDNA_GBEDIT_EMPTYSLOT_L1,      28, 184);
  PF(PDNA_GBEDIT_REFUSED_TITLE,     28, 184);
  PF(PDNA_GBEDIT_NOVERIFY_L1,       28, 184);
  PF(PDNA_GBEDIT_NOTHING_L2,        28, 184);
  PF(PDNA_GBEDIT_UNCHANGED_L2,      28, 184);
  PF(PDNA_GBEDIT_XS_UNKNOWN_L2,     28, 184);   /* P8-AN N5: msg_wait line 2 of the transfer UNKNOWN panel */
  PF(PDNA_GBEDIT_BACKUPFAIL_TITLE,  28, 184);
  PF(PDNA_GBEDIT_WRITEFAIL_TITLE,   28, 184);
  PF(PDNA_GBEDIT_DISCARDED_L2,      28, 184);

  /* S3: MOVE TO / RELEASE (source/pdna_gen12.c). RELEASE's title goes through the
   * shared app_confirm(), which draws at the same (28, .., 184) clamp as msg_wait; the
   * move-refusal hints are msg_wait's own second line, same clamp. */
  /* Review fix: gb_move_hook's own refusals used to reuse PDNA_GBEDIT_REFUSED_TITLE
   * ("EDIT REFUSED") — same mismatch #40(c) fixed for PASTE. */
  PF(PDNA_GBEDIT_MOVE_REFUSED_TITLE, 28, 184);
  PF(PDNA_GBEDIT_RELEASE_TITLE,     28, 184);
  PF(PDNA_GBEDIT_RELEASE_FALLBACK,  28, 184);
  PF(PDNA_GBEDIT_MOVE_NEEDSBASE_L2, 28, 184);
  PF(PDNA_GBEDIT_MOVE_FLOOR_L2,     28, 184);
  PF(PDNA_GBEDIT_MOVE_MAIL_L2,      28, 184);
  PF(PDNA_GBEDIT_MOVE_FULL_L2,      28, 184);
  /* BACKLOG #40(d): the party-specific "that box is full" rewording. */
  PF(PDNA_GBEDIT_MOVE_PARTYFULL_L1, 28, 184);

  /* gb_pick_box's full-screen list: fixed sys8 title/footer at x=4, same as
   * gb_report_page/gb_info_page's own "NOT TRANSFERABLE" / "A browse..." checks above. */
  T(PDNA_GBEDIT_PICKBOX_TITLE, 4);
  T(PDNA_GBEDIT_PICKBOX_FOOT,  4);
  /* Its last visible row's ink must clear the y=147 footer rule. */
  chk("pickbox last row", 0,
      147 - 1,
      PDNA_GBEDIT_PICKBOX_Y0 + (PDNA_GBEDIT_PICKBOX_ROWS - 1) * PDNA_GBEDIT_PICKBOX_ROW_H + UI_ROW_H - 1,
      "pickbox rows clear the footer rule");
  /* Shown via msg_wait when every box is unwritable -- same (28, .., 184) clamp. */
  PF(PDNA_GBEDIT_PICKBOX_NONE_TITLE, 28, 184);
  PF(PDNA_GBEDIT_PICKBOX_NONE_L1,    28, 184);
  /* ==== END: GB mon editor ================================================= */

  /* ==== BACKLOG #41 slice E1: source/pdna_gbsummary.c restyled to the Gen-3
   * CARD chrome (docs/SPRITE-ERA-DESIGN.md sec 3). Card bodies live in the SAME
   * 138 px column pdna_summary.c's own cards do (PDNA_SUM_CARD_X/W), so labels
   * are checked against PDNA_GBSUM_VAL_DX (the value column's own start, NOT the
   * screen edge — a label reaching the value column would crowd or overlap the
   * value it labels, which T()'s screen-edge budget would miss) and sentence-
   * shaped strings against the CARD's width, matching what render()/card_*()
   * actually draw them with. */

  /* Review item 11 (kept from the retail-page version): gbe_label(f)
   * (gb_editor.c's own LABEL[] table) was never measured even for pdna_gbedit.c's
   * own screen (a pre-existing gap); pdna_gbsummary.c's field_row() reuses the
   * exact same PDNA_EDIT_LBL_X column pdna_gbedit.c's row_paint does — a
   * DIFFERENT, wider column than the card labels below — so one loop over the
   * real function still covers both screens. */
  for (int f = 0; f < GBE_NUM; f++) T(gbe_label(f), PDNA_EDIT_LBL_X);

  /* B541: the box panel's status tag sits on the Lv line, in the proportional face, PDNA_BOX_ST_GAP px after the level
   * text ("Lv100 M" at its widest) and must end at or before PDNA_BOX_ST_EDGE. Every sc_tag output (all three gens,
   * every state incl. FNT) is measured against both genders; the gap must stay >= 2 px. */
  {
    int worst = 0;
    static const char* const GEN[] = { " M", " F" };
    for (int g = 0; g < 2; g++) {
      char lv[16]; snprintf(lv, sizeof lv, "Lv100%s", GEN[g]);
      for (int gen = 1; gen <= 3; gen++)
        for (int st = 0; st < 256; st++)
          for (int hp = 0; hp < 2; hp++) {
            char tag[SC_TAG_MAX + 4];
            if (!sc_tag(gen, (uint8_t)st, (uint16_t)hp, tag, (int)sizeof tag)) continue;
            int end = PDNA_BOX_LV_X + pwidth(lv) + PDNA_BOX_ST_GAP + pwidth(tag);
            if (end > worst) worst = end;
          }
    }
    chkv("box panel status tag (Lv100 + gender + widest tag) ends inside the panel edge", worst, PDNA_BOX_ST_EDGE);
    chkv_min("box panel status tag keeps a >= 2 px gap after the level text", PDNA_BOX_ST_GAP, 2);
  }

  T(PDNA_GBSUM_VIEW_CHIP, 4);
  T(PDNA_GBSUM_EDIT_CHIP, 8);
  T(PDNA_GBSUM_NEW_CHIP,  12);   /* BACKLOG #50 UX-parity: x=12, same as pdna_summary.c's own Gen-3 "NEW" chip */
  /* Card titles: fixed sys8 at PDNA_SUM_CARD_X, must fit the 138 px card itself
   * (not just before the screen edge — checked directly, not via T(), since T()
   * always budgets to the screen edge). */
  chk("card title", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen(PDNA_GBSUM_CARD_INFO) * SYS8_W, PDNA_GBSUM_CARD_INFO);
  chk("card title", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen(PDNA_GBSUM_CARD_SKILLS) * SYS8_W, PDNA_GBSUM_CARD_SKILLS);
  chk("card title", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen(PDNA_GBSUM_CARD_MOVES) * SYS8_W, PDNA_GBSUM_CARD_MOVES);
  chk("card title", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen(PDNA_GBSUM_CARD_ORIGIN) * SYS8_W, PDNA_GBSUM_CARD_ORIGIN);
  PF(PDNA_GBSUM_FOOT_VIEW, 4, 232);
  PF(PDNA_GBSUM_FOOT_VIEW_RO, 4, 232);
  PF(PDNA_GBSUM_FOOT_EDIT, 4, 232);
  PF(PDNA_GBSUM_FOOT_CREATE_EDIT, 4, 232);   /* BACKLOG #50 UX-parity */
  PF(PDNA_GBSUM_FOOT_CREATE, 4, 232);

  /* Card 0 (INFO): field_row()'s labels at PDNA_SUM_CARD_X, budgeted to
   * PDNA_GBSUM_VAL_DX (the value column's own start) rather than the screen
   * edge — this is exactly the check that would have caught the old design's
   * "Friend"/"Status" landing flush against the value column with the old
   * VAL_DX (48 px, since fixed): both are 6 cols / 48 px, so VAL_DX was widened
   * to 52 for a 4 px gap and this check is what proves it. */
#define GBSUM_LBL(s) \
  chk("card 0 label", PDNA_SUM_CARD_X, PDNA_GBSUM_VAL_DX, (int)strlen(s) * SYS8_W, s)
  GBSUM_LBL(PDNA_GBSUM_LBL_NAME);
  GBSUM_LBL(PDNA_GBSUM_LBL_OT);
  GBSUM_LBL(PDNA_GBSUM_LBL_ID);
  GBSUM_LBL(PDNA_GBSUM_LBL_LV);
  GBSUM_LBL(PDNA_GBSUM_LBL_ITEM);
  GBSUM_LBL(PDNA_GBSUM_LBL_FRIEND);
  GBSUM_LBL(PDNA_GBSUM_LBL_EGGC);   /* the Egg-hatch relabel of the same GBE_FRIEND row */
  GBSUM_LBL(PDNA_GBSUM_LBL_STATUS);
  GBSUM_LBL(PDNA_GBSUM_LBL_PKRS);
#undef GBSUM_LBL
  /* ID's own value ("%05u", always exactly 5 digits) and the Gen-1 status text
   * (fixed sys8, UNtruncated — unlike every other value on this card, which
   * goes through field_row()'s own ui_truncate) both need checking against the
   * value column's real width (PDNA_SUM_CARD_W - VAL_DX). */
  { char b[8]; sprintf(b, PDNA_GBSUM_ID_FMT, 65535u);
    chk("card 0 ID value", PDNA_SUM_CARD_X + PDNA_GBSUM_VAL_DX,
        PDNA_SUM_CARD_W - PDNA_GBSUM_VAL_DX, (int)strlen(b) * SYS8_W, b); }
#define GBSUM_STV(s) \
  chk("card 0 status value", PDNA_SUM_CARD_X + PDNA_GBSUM_VAL_DX, \
      PDNA_SUM_CARD_W - PDNA_GBSUM_VAL_DX, (int)strlen(s) * SYS8_W, s)
  GBSUM_STV(PDNA_GBSUM_ST_OK);
  GBSUM_STV(PDNA_GBSUM_ST_SLP);
  GBSUM_STV(PDNA_GBSUM_ST_PSN);
  GBSUM_STV(PDNA_GBSUM_ST_BRN);
  GBSUM_STV(PDNA_GBSUM_ST_FRZ);
  GBSUM_STV(PDNA_GBSUM_ST_PAR);
#undef GBSUM_STV
  {
    /* Pokerus detail row: proportional (ui_ptext_fit), so it can only clip
     * itself, but the worst case — both nibbles at their two-digit maximum —
     * is exactly what would have overflowed the old fixed-sys8 rendering
     * (13 cols / 104 px against an 86 px value column) had it shipped that way. */
    char b[24];
    sprintf(b, PDNA_GBSUM_PKRS_DAYS_FMT, 15u, 15u);
    PF(b, PDNA_SUM_CARD_X + PDNA_GBSUM_VAL_DX, PDNA_SUM_CARD_W - PDNA_GBSUM_VAL_DX);
    sprintf(b, PDNA_GBSUM_PKRS_IMMUNE_FMT, 15u);
    PF(b, PDNA_SUM_CARD_X + PDNA_GBSUM_VAL_DX, PDNA_SUM_CARD_W - PDNA_GBSUM_VAL_DX);
  }
  {
    /* EXP line: proportional, fit to the whole card width (card_info draws it
     * full-width below the other rows, not split into a label/value pair). */
    char b[32];
    sprintf(b, PDNA_GBSUM_EXP_FMT, 1640000ul, 999999ul);
    PF(b, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
    sprintf(b, PDNA_GBSUM_EXP_MAX_FMT, 1640000ul);
    PF(b, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
  }
  /* The `note` string every pdna_gbsummary() caller passes ("Gen 1 record" /
   * "Gen 2 record", pdna_gen12.c's own two call sites) is not a macro — it is
   * caller-supplied — but both of its real values are fully known, so they are
   * checked here rather than skipped as "data the host cannot see". Drawn fixed
   * sys8, UNtruncated, at the top of the ORIGIN card. */
  T("Gen 1 record", PDNA_SUM_CARD_X);
  T("Gen 2 record", PDNA_SUM_CARD_X);

  /* BACKLOG #150 S150-15 decision 8: the GB ORIGINAL card's caller-composed note
   * line reuses this SAME "note" slot, so it is bound by the SAME PDNA_SUM_CARD_W
   * (138 px) the card itself draws in -- not the whole-screen T() helper's looser
   * SCR_W - x bound. Four composed worst cases: known game + date, known game no
   * date (widest: 17 chars), unknown game + date, unknown game no date. */
  chk("gbsum origin note", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen("CRYSTAL 26-09-16") * SYS8_W, "CRYSTAL 26-09-16");
  chk("gbsum origin note", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen("CRYSTAL (no date)") * SYS8_W, "CRYSTAL (no date)");
  chk("gbsum origin note", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen("GEN 2 26-09-16") * SYS8_W, "GEN 2 26-09-16");
  chk("gbsum origin note", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen("GEN 2 (no date)") * SYS8_W, "GEN 2 (no date)");

  /* Card 1 (SKILLS): two rows per stat. Row 1 labels + the widest computed
   * value; row 2's DV/stat-exp cells at their own PDNA_GBSUM_STAT_*_DX offsets
   * from PDNA_SUM_CARD_X (NOT screen-absolute x positions like the old 4-column
   * grid used — this design has no single-row-spans-everything layout left to
   * re-derive absolute x from, so each cell's own real budget is used instead). */
#define GBSUM_STATLBL(s) \
  chk("card 1 stat label", PDNA_SUM_CARD_X, PDNA_GBSUM_STAT_VAL_DX, (int)strlen(s) * SYS8_W, s)
  GBSUM_STATLBL(PDNA_GBSUM_STAT_HP);
  GBSUM_STATLBL(PDNA_GBSUM_STAT_ATK);
  GBSUM_STATLBL(PDNA_GBSUM_STAT_DEF);
  GBSUM_STATLBL(PDNA_GBSUM_STAT_SPE);
  GBSUM_STATLBL(PDNA_GBSUM_STAT_SPA);
  GBSUM_STATLBL(PDNA_GBSUM_STAT_SPD);
  GBSUM_STATLBL(PDNA_GBSUM_STAT_SPC);
#undef GBSUM_STATLBL
  {
    char b[16];
    /* Row 1 value, at PDNA_SUM_CARD_X + STAT_VAL_DX, budgeted to the rest of the card. */
    sprintf(b, PDNA_GBSUM_STAT_CURMAX_FMT, 999u, 999u);
    chk("card 1 stat value", PDNA_SUM_CARD_X + PDNA_GBSUM_STAT_VAL_DX,
        PDNA_SUM_CARD_W - PDNA_GBSUM_STAT_VAL_DX, (int)strlen(b) * SYS8_W, b);
    /* Row 2: DV cell must clear the SE cell that starts right after it. */
    sprintf(b, PDNA_GBSUM_STAT_DV_FMT, 15u);
    chk("card 1 DV cell", PDNA_SUM_CARD_X + PDNA_GBSUM_STAT_DV_DX,
        PDNA_GBSUM_STAT_SE_DX - PDNA_GBSUM_STAT_DV_DX, (int)strlen(b) * SYS8_W, b);
    /* Row 2: SE cell, budgeted to the rest of the card. */
    sprintf(b, PDNA_GBSUM_STAT_SE_FMT, 65535u);
    chk("card 1 SE cell", PDNA_SUM_CARD_X + PDNA_GBSUM_STAT_SE_DX,
        PDNA_SUM_CARD_W - PDNA_GBSUM_STAT_SE_DX, (int)strlen(b) * SYS8_W, b);
  }
  PF(PDNA_GBSUM_BOX_STAT_NOTE, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);

  /* Card 2 (MOVES) reuses pdna_summary.c's own PDNA_SUM_PP_X_DX/PP_W and
   * PDNA_SUM_PP_FMT/PP_UPS_FMT VERBATIM (already checked above, in the summary
   * screen's own section, at the same worst-case PP/Ups values) — no new
   * geometry, so no new check. The move-name column (PDNA_SUM_PP_X_DX - 4 =
   * 74 px) is likewise pdna_summary.c's own already-shipped BATTLE MOVES width.
   *
   * Card 3 (ORIGIN): the two prose lines (proportional, fit to the card) and
   * the fixed-sys8 sidecar line (fits trivially, checked for completeness). */
  PF(PDNA_GBSUM_ORIGIN_ART_L1, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
  PF(PDNA_GBSUM_ORIGIN_ART_L2, PDNA_SUM_CARD_X, PDNA_SUM_CARD_W);
  T(PDNA_GBSUM_ORIGIN_TYPE_LBL, PDNA_SUM_CARD_X);
  chk("origin sidecar line", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen(PDNA_GBSUM_ORIGIN_SIDECAR_YES) * SYS8_W, PDNA_GBSUM_ORIGIN_SIDECAR_YES);
  chk("origin sidecar line", PDNA_SUM_CARD_X, PDNA_SUM_CARD_W,
      (int)strlen(PDNA_GBSUM_ORIGIN_SIDECAR_NO) * SYS8_W, PDNA_GBSUM_ORIGIN_SIDECAR_NO);
  /* ==== END BACKLOG #41 slice E1 ============================================= */

  /* ==== S5-B: the Gen-3 <-> Game Boy sidecar (source/pdna_main.c app_paste_gb_merge /
   * app_sidecar_confirm). msg_wait strings share its (28, .., 184) clamp; the confirm
   * screen's own lines use PDNA_SIDECAR_TEXT_X/TEXT_MAXW directly, which today equal
   * the same (28, 184) -- checked from the macros, not retyped, so a future geometry
   * change here is caught rather than silently drifting from what this test measures. */
  /* PDNA_SIDECAR_BUSY_* removed (S5-B review fix BLOCKING #2): app_paste_gb_merge no
   * longer borrows app_box_swap, so that refusal path no longer exists. */
  PF(PDNA_SIDECAR_READFAIL_TITLE,  28, 184);
  PF(PDNA_SIDECAR_STUCK_L2,        28, 184);   /* #416(b): the stuck-file refusal's second line */
  for (int d = 0; d < 16; d++) {              /* ... and its first line: the ledger name + ".tmp.bad", every hex digit worst-cased */
    char nm[32]; const char* hx = "0123456789ABCDEF";
    for (int i = 0; i < 16; i++) nm[i] = hx[d];
    memcpy(nm + 16, ".pds.tmp.bad", 13);
    PF(nm, 28, 184);
  }
  PF(PDNA_SIDECAR_NONE_TITLE,      28, 184);
  PF(PDNA_SIDECAR_NONE_L1,         28, 184);
  PF(PDNA_SIDECAR_MERGEFAIL_TITLE, 28, 184);
  PF(PDNA_SIDECAR_MERGEFAIL_L1,    28, 184);
  PF(PDNA_SIDECAR_NOTUPDATED_TITLE,28, 184);
  PF(PDNA_SIDECAR_NOTUPDATED_L1,   28, 184);
  PF(PDNA_SIDECAR_NOTUPDATED_L2,   28, 184);
  /* BACKLOG #120 S2: the cross-generation drop deny in pdna_box.c's drop_held(). */
  PF(PDNA_XFER_NOGEN_TITLE, 28, 184);
  PF(PDNA_XFER_NOGEN_L1,    28, 184);
  PF(PDNA_XFER_NOGEN_L2,    28, 184);
  /* BACKLOG #246 review F6(a): the D1 Bank-duplicate-onto-GB refusal's own text,
   * split out from PDNA_XFER_NOGEN (a generation rule, not a copy rule). */
  PF(PDNA_XFER_COPYNOXFER_TITLE, 28, 184);
  PF(PDNA_XFER_COPYNOXFER_L1,    28, 184);
  PF(PDNA_XFER_COPYNOXFER_L2,    28, 184);
  /* BACKLOG #150 S150-3 decision 10: drop_held's native-escape deny (pdna_box.c). */
  PF(PDNA_XFER_NATIVE_TITLE, 28, 184);
  PF(PDNA_XFER_NATIVE_L1,    28, 184);
  PF(PDNA_XFER_NATIVE_L2,    28, 184);
  /* BACKLOG #150 S150-9 decision 6/13: app_xferrestore_confirm is DELETED this
   * commit (its only call site, gbpc_restore_up, now calls the shared
   * app_xfer_merge_screen) -- PDNA_XFERRESTORE_L_LOSS/L_EVOLVED/A_OK were its own
   * (never reused) and are deleted with it. PDNA_XFERRESTORE_TITLE STAYS: it is
   * reused verbatim as PDNA_XFERMERGE_TITLE_DOWN (already measured above, decision
   * 13's own "reuse" note), so a bare PF() here would double-measure it -- covered
   * by the PDNA_XFERMERGE_TITLE_DOWN row instead. */
  /* BACKLOG #150 S150-8b review F5: the "unreadable record" refusal message. */
  PF(PDNA_XFERREC_TITLE,      28, 184);
  PF(PDNA_XFERREC_L1,         28, 184);
  PF(PDNA_XFERREC_L2,         28, 184);
  /* BACKLOG #150 S150-4 decision 11: the UP drop's own strings (pdna_box.c/pdna_gen12.c). */
  PF(PDNA_XFER_PREP_TITLE,   28, 184);
  PF(PDNA_XFER_PREP_L1,      28, 184);
  PF(PDNA_XFER_PREP_L2,      28, 184);
  PF(PDNA_XFER_KEPT_TITLE,   28, 184);
  PF(PDNA_XFER_KEPT_L1,      28, 184);
  PF(PDNA_XFER_KEPT_L2,      28, 184);
  /* BACKLOG #219b: the UP drop's ident32 collision refusal (pdna_box.c decision 10) --
   * l2 is NULL at the call site, so only the title + l1 rows are measured. */
  PF(PDNA_BANK_COLL_TITLE,   28, 184);
  PF(PDNA_BANK_COLL_L1,      28, 184);
  PF(PDNA_BANK_COLL_L2,      28, 184);   /* BACKLOG #372c */
  /* BACKLOG #372b: the card-write-failure lift dialog (same x/clamp as the generic REFUSED pair). */
  PF(PDNA_XFER_LIFT_REFUSED_TITLE, 28, 184);
  PF(PDNA_XFER_LIFT_CARD_L1, 28, 184);
  PF(PDNA_XFER_LIFT_CARD_L2, 28, 184);
  PF(PDNA_XFER_LIFT_CTR_L1, 28, 184);   /* P8 B459: the counter-full refusal */
  PF(PDNA_XFER_LIFT_CTR_L2, 28, 184);
  /* BACKLOG #372a: the MOVE-mode grab-refusal toast is drawn with ui_ptext_fit(WP_X + 2 = 80, .., WP_W - 4 = 158). */
  PF(PDNA_GB_LIFT_WHY_FLOOR, 80, 158);
  PF(PDNA_GB_LIFT_WHY_MAIL,  80, 158);
  PF(PDNA_GB_LIFT_WHY_BOX,   80, 158);
  PF(PDNA_GB_LIFT_WHY_OTHER, 80, 158);
  PF(PDNA_GB_LIFT_WHY_VIEW,  80, 158);
  PF(PDNA_GB_LIFT_WHY_OMEGA, 80, 158);
  PF(PDNA_GB_LIFT_WHY_SAVE,  80, 158);
  /* BACKLOG #150 S150-12 decision 16: drop_held's UP branch, read-only-mount COPY
   * shape -- msg_wait's own (28, .., 184) clamp. */
  PF(PDNA_XFER_COPIED_TITLE, 28, 184);
  PF(PDNA_XFER_COPIED_L1,    28, 184);
  PF(PDNA_XFER_COPIED_L2,    28, 184);
  /* BACKLOG #150 S150-12 decision 16: the mount-exit offer -- app_confirm's own
   * (28, 54, 184) title clamp / (28, 74, 184, 2-line) WRAP for l1. Measured at the
   * COMPOSED worst case (255, the g_pcq_count saturation ceiling), not the bare
   * format string -- the b178 pattern (a %d format alone tells you nothing about
   * whether the widest real substitution still fits). */
  PF(PDNA_XFER_PCQ_TITLE, 28, 184);
  { char b[40]; snprintf(b, sizeof b, PDNA_XFER_PCQ_L1_FMT, 255);
    int lines = wrap_lines(b, 184);
    chkv("PDNA_XFER_PCQ_L1_FMT composed at n=255 wraps to <= 2 lines (app_confirm's own cap)",
         lines, 2); }
  { char b[160]; snprintf(b, sizeof b, PDNA_XFER_PCQ_L1_ONE_FMT, 1);                 /* #392c singular; b > l1 so growth is SEEN */
    chkv("#392c PDNA_XFER_PCQ_L1_ONE_FMT composed at n=1 wraps to <= 2 lines (app_confirm's own cap)", wrap_lines(b, 184), 2);
    chkv("#392c PDNA_XFER_PCQ_L1_ONE_FMT at n=1 fits pdna_gen12.c's siprintf target l1[40]", (int)strlen(b), 39);
    snprintf(b, sizeof b, PDNA_XFER_PCQ_L1_FMT, 255);
    chkv("PDNA_XFER_PCQ_L1_FMT at n=255 fits pdna_gen12.c's siprintf target l1[40]", (int)strlen(b), 39); }
  { char b[96]; snprintf(b, sizeof b, PDNA_JRN_CROSSED_L1_FMT, "WWWWWWWWWWWWWWWW");   /* %.10s: the widest 10 glyphs */
    chkv("#407 PDNA_JRN_CROSSED_L1_FMT composed with a 10-glyph W step name wraps to <= 2 lines (app_confirm's own cap)", wrap_lines(b, 184), 2);
    snprintf(b, sizeof b, PDNA_JRN_CROSSED_L1_FMT, "Bank move");
    chkv("#407 ... and with 'Bank move'", wrap_lines(b, 184), 2); }
  { char b[128];   /* B570-D: the held-back texts at their widest (4-digit counts; %.10s of the widest glyph). l1[96] is app_journal_offer's buffer. */
    snprintf(b, sizeof b, PDNA_JRN_HELD_Q_FMT, 9999ul, "s", 9999ul);
    chkv("B570-D PDNA_JRN_HELD_Q_FMT wraps to <= 2 lines", wrap_lines(b, 184), 2);
    chkv("B570-D PDNA_JRN_HELD_Q_FMT fits l1[96]", (int)strlen(b), 95);
    snprintf(b, sizeof b, PDNA_JRN_HELD_X_FMT, "WWWWWWWWWWWWWWWW");
    chkv("B570-D PDNA_JRN_HELD_X_FMT wraps to <= 2 lines", wrap_lines(b, 184), 2);
    chkv("B570-D PDNA_JRN_HELD_X_FMT fits l1[96]", (int)strlen(b), 95); }
  PF(PDNA_XFER_REC_TITLE,    28, 184);
  PF(PDNA_XFER_REC_L1,       28, 184);
  PF(PDNA_XFER_REC_L2,       28, 184);
  PF(PDNA_XFER_ORIGIN_TITLE, 28, 184);
  PF(PDNA_XFER_ORIGIN_FOOT,  28, 184);
  /* BACKLOG #150 S150-7: the DOWN edge (pdna_box.c/pdna_gen12.c). */
  PF(PDNA_XFER_DOWN_CONFIRM_TITLE, 28, 184);
  PF(PDNA_XFER_DOWN_DUP_TITLE, 28, 184);
  PF(PDNA_XFER_DOWN_DUP_L1,    28, 184);
  PF(PDNA_XFER_DOWN_DUP_L2,    28, 184);
  PF(PDNA_XFER_DOWN_NOROOM_L1, 28, 184);
  PF(PDNA_XFER_PARTYFULL_TITLE, 28, 184);
  PF(PDNA_XFER_PARTYFULL_L1,    28, 184);
  PF(PDNA_XFER_PARTYFULL_L2,    28, 184);
  PF(PDNA_XFER_DOWN_PARTYFOOT_G1, 28, 184);
  PF(PDNA_XFER_DOWN_PARTYFOOT_G2, 28, 184);
  T(PDNA_GBEDIT_PICKPARTY_TITLE, 4);
  T(PDNA_GBEDIT_PICKPARTY_FOOT,  4);
  PF(PDNA_XFER_GAME_RED,     28, 184);
  PF(PDNA_XFER_GAME_BLUE,    28, 184);
  PF(PDNA_XFER_GAME_YELLOW,  28, 184);
  PF(PDNA_XFER_GAME_GOLD,    28, 184);
  PF(PDNA_XFER_GAME_SILVER,  28, 184);
  PF(PDNA_XFER_GAME_CRYSTAL, 28, 184);
  /* BACKLOG #150 S150-15 decision 11: the "no original" plaque. */
  PF(PDNA_XFER_ORIG_NONE_TITLE, 28, 184);
  PF(PDNA_XFER_ORIG_NONE_L1,    28, 184);
  PF(PDNA_XFER_ORIG_NONE_L2,    28, 184);
  /* BACKLOG #150 S150-8 decision 13: the DOWN-converting edge's own strings. The
   * old "PC BOX FIRST" refusal macros were here -- DEAD, deleted by BACKLOG #174
   * (S150-8c): the party is now a real native landing, not a refusal. */
  PF(PDNA_XFER_SAVEFIRST_TITLE, 28, 184);
  PF(PDNA_XFER_SAVEFIRST_L1,    28, 184);
  PF(PDNA_XFER_SAVEFIRST_L2,    28, 184);
  /* BACKLOG #174 (S150-8c) D12: the party site's own pre-flight refusals. */
  PF(PDNA_XFER_PARTYSWAP_TITLE,  28, 184);
  PF(PDNA_XFER_PARTYSWAP_L1,     28, 184);
  PF(PDNA_XFER_PARTYSWAP_L2,     28, 184);
  PF(PDNA_XFER_PARTYFULL3_TITLE, 28, 184);
  PF(PDNA_XFER_PARTYFULL3_L1,    28, 184);
  PF(PDNA_XFER_PARTYFULL3_L2,    28, 184);
  /* BACKLOG #174 (S150-8c) D7: the loss screen's own always-drawn party row -- it is
   * drawn via loss_row() (source/pdna_gen12.c), not msg_wait/app_confirm's clamp, but
   * the SAME <=28-column / 184px discipline applies (loss_row's own callers all pass
   * plain literals, no siprintf join, so no separate composed-worst-case row is needed
   * for this one -- unlike D16's SAVE NOW? confirm, below). */
  PF(PDNA_XFER_PARTYLAND_L1, 28, 184);
  /* BACKLOG #175 (S150-8d) D16/D10(4): the SAVE NOW? confirm's own composed string
   * -- source/pdna_gen12.c's `siprintf(l1, "%s %s", PDNA_XFER_SAVENOW_L1,
   * PDNA_XFER_SAVENOW_L2)` idiom (the same join app_confirm's own PCQ offer above
   * uses), measured at the ACTUAL composed worst case, not the bare parts
   * (BACKLOG #178's own lesson) -- and against `l1[64]`'s real size, not eyeballed. */
  PF(PDNA_XFER_SAVENOW_TITLE, 28, 184);
  { char l1[64];
    snprintf(l1, sizeof l1, "%s %s", PDNA_XFER_SAVENOW_L1, PDNA_XFER_SAVENOW_L2);
    chkv("PDNA_XFER_SAVENOW_L1+L2 composed length fits l1[64] with room to spare",
         (int)strlen(l1), (int)sizeof(l1) - 1);
    int lines = wrap_lines(l1, 184);
    chkv("PDNA_XFER_SAVENOW_L1+L2 composed wraps to <= 2 lines (app_confirm's own cap)",
         lines, 2); }
  PF(PDNA_XFER_TOOMANY_TITLE,   28, 184);
  PF(PDNA_XFER_TOOMANY_L1,      28, 184);
  PF(PDNA_XFER_TOOMANY_L2,      28, 184);
  PF(PDNA_XFER_TC_TITLE,        28, 184);
  { /* PDNA_XFER_TC_SPECIES_FMT/MOVE_FMT are siprintf'd with a species/move name.
     * SPECIES_FMT: xr_time_capsule_block() can only ever name a species >
     * gb_max_species(GB_GEN1) (151), so the REAL worst case is the widest name in
     * exactly that range, not the widest name in the whole table (a species this
     * refusal can never actually name would overstate the budget it needs).
     *
     * MOVE_FMT (BACKLOG #212 review D6): the move range 166..251 is NO LONGER
     * reachable through xr_time_capsule_block at all -- bdc_convert_gb_core now
     * passes NULL moves into it and clips the move bound per slot instead
     * (g3gb_moves_ok, pdna_gen12.c's gb_bank_down_bridge). PDNA_XFER_TC_MOVE_FMT
     * has no production reader any more; this pin stays only because the format
     * string still ships in the binary (kept for a possible future caller) and a
     * width regression there would still be worth catching before one exists.
     * Scan the real tables (data_tables.c) rather than guessing a literal, same
     * convention as PDNA_SIDECAR_LEGAL_WHY_FMT above. */
    char row[64];
    int worst_sp = 0, worst_mv = 0;
    for (int dex = gb_max_species(GB_GEN1) + 1; dex <= 251; dex++) {
      snprintf(row, sizeof row, PDNA_XFER_TC_SPECIES_FMT, pk_species_name((uint16_t)dex));
      int w = pwidth(row);
      if (w > worst_sp) worst_sp = w;
    }
    for (int mv = gb_max_move(GB_GEN1) + 1; mv <= 251; mv++) {
      snprintf(row, sizeof row, PDNA_XFER_TC_MOVE_FMT, pk_move_name((uint16_t)mv));
      int w = pwidth(row);
      if (w > worst_mv) worst_mv = w;
    }
    chk("ptext_fit", 28, 184, worst_sp, "TC species refusal, worst real dex 152..251");
    chk("ptext_fit", 28, 184, worst_mv, "TC move refusal, worst real move 166..251");
  }
  PF(PDNA_XFER_FLUSHFAIL_TITLE, 28, 184);
  { char row[48]; snprintf(row, sizeof row, PDNA_XFER_FLUSHFAIL_L1, 64);
    chk("ptext_fit", 28, 184, pwidth(row), row); }
  PF(PDNA_XFER_FLUSHFAIL_L2,    28, 184);
  { char row[48]; snprintf(row, sizeof row, PDNA_XFER_FLUSHFAIL_L1_ONE, 1);
    chk("ptext_fit", 28, 184, pwidth(row), row); }
  PF(PDNA_XFER_FLUSHFAIL_L2_ONE, 28, 184);
  /* B567-F3: the identity warning. Own-base panel: ui_ptext_fit 220 px; no-base: app_confirm. */
  PF(PDNA_IDW_TITLE, 10, 220);
  PF(PDNA_IDW_L1, 10, 220);
  PF(PDNA_IDW_L2, 10, 220);
  PF(PDNA_IDW_ASK, 10, 220);
  { char b[48]; snprintf(b, sizeof b, PDNA_IDW_WHO_FMT, "WWWWWWW", "female"); PF(b, 10, 220); }
  PF(PDNA_EXPORT_WHERE, 28, 184);
  { char b[32]; snprintf(b, sizeof b, PDNA_IDW_ID_FMT, 65535u, 65535u); PF(b, 10, 220); }
  { char b[32]; snprintf(b, sizeof b, PDNA_IDW_ID_FMT, 44444u, 44444u); PF(b, 10, 220); }
  PF(PDNA_IDW_NOBASE_TITLE, 28, 184);
  chkv("identity warning without a base fits app_confirm's 2 lines", wrap_lines(PDNA_IDW_NOBASE, 184), 2);
  PF(PDNA_BANKCOPY_TITLE, 28, 184);                 /* B567-F3: "no" at exit, the owed Bank deletion failed again */
  { char row[48]; snprintf(row, sizeof row, PDNA_BANKCOPY_L1, 64);
    chk("ptext_fit", 28, 184, pwidth(row), row);
    snprintf(row, sizeof row, PDNA_BANKCOPY_L1_ONE, 1);
    chk("ptext_fit", 28, 184, pwidth(row), row); }
  PF(PDNA_BANKCOPY_L2_ONE, 28, 184);
  PF(PDNA_BANKCOPY_L2, 28, 184);
  /* B567-F3 f3-18: a bag row's name stops 4 px short of its count (RS/Emerald list: x 112..232, name at +9, count ending at
   * x1-3). The longest TM/HM label does not fit untightened there, so the row draws it one pixel tighter per glyph. */
  /* B567-F6 rows 1-2: the card back, 8 px face. A counter row's label ends before its widest value, and the
   * Ruby/Sapphire name line (8 px ink from name_y) ends at least 1 px above the rule baked at y 30. */
  for (int g = 0; g < 3; g++)
    for (int r = 0; r < CARD_BACK_LAYOUTS[g].nrows; r++) {
      const CardBackLayout* B = &CARD_BACK_LAYOUTS[g];
      if (B->rows[r].kind != CBK_STAT) continue;
      char v[8]; snprintf(v, sizeof v, "%u", (unsigned)B->rows[r].cap);
      chk("card back stat label", B->lbl_x, B->val_xr - 8 * (int)strlen(v) - 8 - B->lbl_x,
          8 * (int)strlen(B->rows[r].label), B->rows[r].label);
    }
  chkv("RS card back name ink ends above the baked rule", CARD_BACK_LAYOUTS[0].name_y + 7, 29);
  /* B567-F6 row 10: every TM/HM row of the bag, normal letters, on the three panes (nx = the name column, counts
   * ending inside the box). The name starts after the number and stops at the count: never tight, never cut. */
  for (int g = 0; g < 3; g++) {
    const int nx = BAG_LAYOUTS[g].list_x0 + BAG_NAME_DX, x1 = BAG_LAYOUTS[g].list_x1 - BAG_COUNT_DX;
    for (int q = 0; q < 2; q++) {
      int count_x = x1 - pwidth(q ? "x99" : "x1"), n = 0;
      for (int id = 1; id < 377; id++) {
        if (!pk_tmhm_move(id)) continue;
        const char* nm = pk_move_name(pk_tmhm_move(id));
        int x = bag_tm_name_x(nx, pwidth(nm), count_x);
        n++;
        chk("bag TM name before its count", x, count_x - BAG_TM_COUNT_GAP - x, pwidth(nm), nm);
        chkv("bag TM name in its column", x, nx + BAG_TM_NAME_DX);
        chkv_min("bag TM name after its number", x, nx + BAG_TM_NUM_END + 1);
      }
      chkv("the TM/HM loop saw all 58 machines", n == 58 ? 0 : 1, 0);
    }
    { /* the box: its lines miss the letters, the last one is inside the pane */
      const int h = BAG_LAYOUTS[g].list_y1 - BAG_LAYOUTS[g].list_y0, rows = BAG_ROWS(h);
      chkv("bag last box line inside the pane", rows * BAG_ROW_H, h - 1);
      chkv("bag letters end before the box's lower line", BAG_ROW_TEXT + 8, BAG_ROW_H);
      chkv_min("bag rows on a page", rows, g == 2 ? 9 : 12);
    }
    chkv("bag TM number ends inside its column", BAG_TM_SIGN_ADV + pwidth("00"), BAG_TM_NUM_END);
    chkv("bag HM digit ends with the TM number", BAG_TM_HM_DIGIT + pwidth("8"), BAG_TM_NUM_END);
    chkv("bag HM letters end before its digit", pwidth("HM"), BAG_TM_HM_DIGIT);
    PF(PDNA_BAG_BALLS_BANNER, BAG_LAYOUTS[g].pkt_tx, BAG_LAYOUTS[g].pkt_rx + BAG_LAYOUTS[g].pkt_rw - BAG_LAYOUTS[g].pkt_tx);
    /* every other item name fits whole beside the widest count (x999, the PC items view) */
    for (int id = 1; id < 377; id++) {
      if (pk_tmhm_move(id)) continue;
      const char* nm = pk_item_name(id);
      chk("bag item name beside x999", nx, x1 - pwidth("x999") - 4 - nx, pwidth(nm), nm);
    }
  }
  PF(PDNA_GBMAP_PLACED_L1,      28, 184);
  PF(PDNA_GBMAP_PLACED_L2,      28, 184);
  /* P472-S0: every new Game Boy parity string, pinned before any lane uses it. */
  {
    const char* risk[] = { PDNA_GBRISK_SPAWN, PDNA_GBRISK_SURF, PDNA_GBRISK_CONTEST, PDNA_GBRISK_SAFARI };
    for (int i = 0; i < 4; i++)
      chkv("P472 PDNA_GBRISK_* body wraps to <= 2 lines of 184", wrap_lines(risk[i], 184), 2);
    PF(PDNA_GBRISK_TITLE, 28, 184);
    PF(PDNA_GBMAP_PLACED_SPAWN_L1, 28, 184);
    PF(PDNA_GBMAP_PLACED_SPAWN_L2, 28, 184);
    PF(PDNA_GBMAP_XCONFIRM_TITLE, 28, 184);
    PF(PDNA_GBMAP_NOROAD_L1, 28, 184);  PF(PDNA_GBMAP_NOROAD_L2, 28, 184);
    PF(PDNA_GBMAP_NOROOM_L1, 28, 184);  PF(PDNA_GBMAP_NOROOM_L2, 28, 184);
    PF(PDNA_GBMAP_SEAM_L1, 28, 184);    PF(PDNA_GBMAP_SEAM_L2, 28, 184);
    char xl[160];
    snprintf(xl, sizeof xl, PDNA_GBMAP_XLINE_FMT, 255u, 255u, 127, 127);
    strcat(xl, PDNA_GBMAP_WARN_STORY); strcat(xl, PDNA_GBMAP_WARN_BIKE); strcat(xl, PDNA_GBMAP_NOT_WALKABLE);
    chkv("P472 worst cross-map confirm line wraps to <= 2 lines of 184", wrap_lines(xl, 184), 2);
    PF(PDNA_GBINFO_TITLE, 4, 232);
    { char r[96];
      snprintf(r, sizeof r, PDNA_GBINFO_ROM_FMT, "POKEMON CRYSTAL XXXX"); PF(r, 4, 232);
      snprintf(r, sizeof r, PDNA_GBINFO_COUNT1_FMT, 255u); PF(r, 4, 232);
      snprintf(r, sizeof r, PDNA_GBINFO_COUNT2_FMT, 255u, 255u); PF(r, 4, 232);
      snprintf(r, sizeof r, PDNA_GBINFO_SIZE_FMT, 255u, 255u); PF(r, 4, 232);
      snprintf(r, sizeof r, PDNA_GBINFO_EVENTS_FMT, 255u, 255u, 255u); PF(r, 4, 232); }
    PF(PDNA_GBINFO_HERE, 4, 232);
    PF(PDNA_GBINFO_FOOT, 4, 232);
    PF(PDNA_GBFLIP_CAUTION_T, 28, 184);   PF(PDNA_GBFLIP_CAUTION_L1, 28, 184);
    PF(PDNA_GBFLIP_CAUTION_L2, 28, 184);  PF(PDNA_GBFLIP_NOSAVE_L1, 28, 184);
    PF(PDNA_GBFLIP_NOCHANGE_L2, 28, 184);
    PF(PDNA_GBML_STATE_UNKNOWN, 4, 232);
    PF(PDNA_NAV_T_SOON, 28, 184);     PF(PDNA_NAV_SOON_L1, 28, 184);
    PF(PDNA_NAV_T_BANK, 28, 184);     PF(PDNA_NAV_BANK_L1, 28, 184);  PF(PDNA_NAV_BANK_L2, 28, 184);
    PF(PDNA_NAV_T_NOT_G1, 28, 184);   PF(PDNA_NAV_T_NOT_G2, 28, 184);
    PF(PDNA_NAV_T_NOT_FRLG, 28, 184); PF(PDNA_NAV_T_NOT_RS, 28, 184);
    PF(PDNA_NAV_T_NOT_EM, 28, 184);   PF(PDNA_NAV_T_UNAVAIL, 28, 184);
    PF(PDNA_EMPTY_GBBANK_TITLE, 28, 184);
    PF(PDNA_EMPTY_GBBANK_L1, 28, 184); PF(PDNA_EMPTY_GBBANK_L2, 28, 184);
    chkv("P472 PDNA_GBMAP_HINT_ZOOM fits GBSCR_COLS", (int)strlen(PDNA_GBMAP_HINT_ZOOM), GBSCR_COLS);
  }
  /* BACKLOG #120 S2: app_inject_to_game()/_deferred()'s "no live Gen-3 PC" refusal
   * (pdna_main.c). Literal, like the msg_wait call sites that pass it directly. */
  PF("NO GEN-3 SAVE",              28, 184);
  PF("Open a Gen-3 save first,",   28, 184);
  PF("then use the Bank.",         28, 184);
  /* S5-B review fix #3: a corrupt (CRC-failed) sidecar file is refused loudly, never
   * silently reinitialised over other mons' original records. */
  PF(PDNA_SIDECAR_CORRUPT_TITLE,     28, 184);
  PF(PDNA_SIDECAR_CORRUPT_KEPT_L1,   28, 184);
  PF(PDNA_SIDECAR_CORRUPT_MERGE_L1,  28, 184);

  /* BACKLOG #150 S150-9 decision 6: app_sidecar_confirm is DELETED, replaced by the
   * shared app_xfer_merge_screen -- PDNA_SIDECAR_L_EVOLVED/A_PASTE (that screen's own
   * dead strings) are gone with it (decision 13); every string below still lives,
   * either reused directly by the new screen or still used by app_xferrestore_confirm
   * (deleted in a later commit). */
  PF(PDNA_SIDECAR_CONFIRM_TITLE,   PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_SIDECAR_L_LEVEL,         PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_SIDECAR_L_MOVES,         PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_SIDECAR_L_RENAMED,       PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_SIDECAR_L_RENAME_REFUSED,PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_SIDECAR_L_ITEM_IGNORED,  PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_SIDECAR_L_EVS,           PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  T(PDNA_SIDECAR_B_CANCEL, PDNA_SIDECAR_TEXT_X);
  /* ==== END S5-B sidecar (Part C) ============================================ */

  /* ==== BACKLOG #150 S150-9 decision 13: the shared per-field MERGE screen ====== */
  PF(PDNA_XFERMERGE_TITLE_UP,      PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_TITLE_DOWN,    PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  /* Label rows draw in TEXT_MAXW - 40 (room for the cursor glyph + right-aligned
   * KEEP/TAKE, decision 6's own geometry). */
  PF(PDNA_XFERMERGE_ROW_SPECIES,   PDNA_SIDECAR_TEXT_X + 8, PDNA_SIDECAR_TEXT_MAXW - 40);
  { char row[48]; snprintf(row, sizeof row, PDNA_XFERMERGE_ROW_LEVEL_FMT, 100u, 100u);
    chk("ptext_fit", PDNA_SIDECAR_TEXT_X + 8, PDNA_SIDECAR_TEXT_MAXW - 40, pwidth(row), row); }
  PF(PDNA_XFERMERGE_ROW_MOVES,     PDNA_SIDECAR_TEXT_X + 8, PDNA_SIDECAR_TEXT_MAXW - 40);
  PF(PDNA_XFERMERGE_ROW_NICK,      PDNA_SIDECAR_TEXT_X + 8, PDNA_SIDECAR_TEXT_MAXW - 40);
  PF(PDNA_XFERMERGE_KEEP,          PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_TAKE,          PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_RO_EVOLVED,    PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_RO_ITEM_DROP,  PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_RO_ITEM_BACK,  PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_RO_RENAME,     PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_RO_MOVE,       PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_HINT_TOGGLE,   PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  PF(PDNA_XFERMERGE_HINT_RO,       PDNA_SIDECAR_TEXT_X, PDNA_SIDECAR_TEXT_MAXW);
  /* Worst-case row count (7, app_xfer_merge_screen's own XFERMERGE_MAX_ROWS/
   * _Static_assert) clears the panel's own fixed footer -- a host-side pin
   * alongside the compile-time _Static_assert in pdna_main.c (defense in depth). */
  chk("merge screen worst-case row block", 0,
      PDNA_SIDECAR_PANEL_Y + PDNA_SIDECAR_PANEL_H - 24,
      PDNA_SIDECAR_LINE_Y0 + 7 * PDNA_SIDECAR_LINE_H + PDNA_SIDECAR_EVS_GAP,
      "merge screen: 7 rows clear the fixed footer at PANEL_Y+PANEL_H-24");
  PF(PDNA_XFERDUP_TITLE, 28, 184);
  PF(PDNA_XFERDUP_L1,    28, 184);
  PF(PDNA_XFERDUP_L2,    28, 184);
  /* ==== END S150-9 merge screen ================================================ */

  /* ==== BACKLOG #150 S150-11 decision 18 -- the TRANSFERS screen's own strings === */
  PF(PDNA_XFER_NOTSAVED_TITLE, 28, 184);
  PF(PDNA_XFER_NOTSAVED_L1,    28, 184);
  PF(PDNA_XFER_NOTSAVED_L2,    28, 184);
  PF(PDNA_XFER_LEDGER_TITLE,   28, 184);   /* BACKLOG #374 */
  PF(PDNA_XFER_LEDGER_L1,      28, 184);
  PF(PDNA_XFER_LEDGER_L2,      28, 184);
  /* review D3b: PDNA_XRC_FOOT/_TITLE/_MORE/_EMPTY_L1-3 are all drawn with
   * ui_text() (source/pdna_main.c ~10346-10371), the FIXED sys8 8px/glyph font --
   * NOT ui_ptext's proportional metric PF() checks. T() is the right pin. */
  T(PDNA_XRC_FOOT, 4);
  T(PDNA_XRC_TITLE, 4);
  T(PDNA_XRC_MORE, 4);
  T(PDNA_XRC_EMPTY_L1, 20);
  T(PDNA_XRC_EMPTY_L2, 20);
  T(PDNA_XRC_EMPTY_L3, 20);
  { char b[40]; sprintf(b, "%d %s", 64, PDNA_XRC_DUP_TITLE_SUFFIX); PF(b, 28, 184); }
  PF(PDNA_XRC_DUP_L1,    28, 184);
  PF(PDNA_XRC_DUP_L1_ONE, 28, 184);
  { char b[40]; sprintf(b, "%d %s", 1, PDNA_XRC_DUP_TITLE_SUFFIX); PF(b, 28, 184); }
  PF(PDNA_XRC_ACT_REMOVE,  28, 184);
  PF(PDNA_XRC_ACT_RELEASE, 28, 184);
  PF(PDNA_XRC_ACT_RESTORE, 28, 184);
  PF(PDNA_XRC_ACT_DELETE,  28, 184);
  PF(PDNA_XRC_ACT_REKEY,   28, 184);
  PF(PDNA_XRC_ACT_PROMOTE, 28, 184);
  PF(PDNA_XRC_LOSS_TITLE, 28, 184);
  PF(PDNA_XRC_LOSS_L1,    28, 184);
  PF(PDNA_XRC_NOBANK_L1, 28, 184);
  PF(PDNA_XRC_NOROOM_L1, 28, 184);
  PF(PDNA_XRC_APPLY_TITLE,   28, 184);
  PF(PDNA_XRC_DISCARD_TITLE, 28, 184);
  { char b[40]; sprintf(b, "%d changes, %d deletes", 64, 64); PF(b, 28, 184); }
  PF("1 change, 1 delete", 28, 184);
  PF("1 choice lost", 28, 184);   /* B555-UI: the singular line */
  { char b[40]; sprintf(b, "%d choices lost", 64); PF(b, 28, 184); }
  PF(PDNA_XRC_REKEY_DUP_TITLE,  28, 184);
  PF(PDNA_XRC_REKEY_DUP_L1,     28, 184);
  PF(PDNA_XRC_REKEY_DUP_L2,     28, 184);
  PF(PDNA_XRC_D_PENDING_BOTH,   28, 184);
  PF(PDNA_XRC_D_PENDING_ORPHAN, 28, 184);
  PF(PDNA_XRC_D_PENDING_NOBANK, 28, 184);
  PF(PDNA_XRC_D_LOST,           28, 184);
  PF(PDNA_XRC_D_DUP_BANK,       28, 184);
  PF(PDNA_XRC_D_DEFERRED,       28, 184);
  PF(PDNA_XRC_D_ABROAD,         28, 184);
  PF(PDNA_XRC_D_ABROAD_BANK,    28, 184);
  PF(PDNA_XRC_D_UNREAD,         28, 184);
  PF(PDNA_XRC_D_ABROAD_GB,      28, 184);
  PF(PDNA_XRC_D_DUP_G3,         28, 184);
  PF(PDNA_XRC_D_STALE,          28, 184);
  PF(PDNA_XRC_D_RESTORED_MOVED, 28, 184);
  PF(PDNA_XRC_D_DAYCARE,        28, 184);
  PF(PDNA_XRC_D_STALE_KEY,      28, 184);
  PF(PDNA_XRC_D_AMBIGUOUS,      28, 184);
  PF(PDNA_XRC_D_G3HOME,         28, 184);
  PF(PDNA_XRC_D_IN_BANK,        28, 184);
  /* ==== END BACKLOG #150 S150-11 decision 18 ==================================== */

  /* ==== S5-B Part D: PASTE, source/pdna_gen12.c gb_paste_hook/gb_paste_write ===
   * The empty-cell PASTE row now reuses PDNA_LBL_PASTE_HERE (G1 review BLOCKING-1,
   * 2026-09-08 -- PDNA_LBL_PASTE_GB is gone), measured through PDNA_MONMENU_LABELS
   * below, not here. */
  PF(PDNA_SIDECAR_GEN1_TITLE,       28, 184);
  PF(PDNA_SIDECAR_GEN1_L1,          28, 184);
  PF(PDNA_SIDECAR_GEN2_TITLE,       28, 184);   /* s150-10b review A9: pinned like GEN1_TITLE */
  /* BACKLOG #212 re-verify R2: gb_gen12_nomoves_msg's own strings (source/pdna_gen12.c
   * :3733-3734), reached from gb_bank_down_bridge's D9 zero-move refusal. */
  PF(PDNA_SIDECAR_NOMOVES_TITLE1,   28, 184);
  PF(PDNA_SIDECAR_NOMOVES_TITLE2,   28, 184);
  PF(PDNA_SIDECAR_NOMOVES_L1,       28, 184);
  /* S5-C Part B1: the STATIC tail of the "no ROM beside the save" message; the
   * dynamic "Put NAME.gb here" line is built at runtime (gb_gen1_norom_msg) and is
   * exempt from static measurement per this file's own header note -- it goes
   * through msg_wait's own ui_ptext_fit, which clips instead of overflowing. */
  PF(PDNA_SIDECAR_GEN1_BADROM_L1,   28, 184);
  PF(PDNA_SIDECAR_XFER_TITLE,       28, 184);
  /* BACKLOG #40(c): the paste-side STRUCTURAL refusals (gbs_insert failed after the
   * conversion + loss screen already succeeded) get their own title. */
  PF(PDNA_SIDECAR_XFER_REFUSED_TITLE, 28, 184);
  /* S5-B re-verification NEW-1: gbs_insert() refuses the party pseudo-box outright. */
  PF(PDNA_SIDECAR_PARTY_L1,         28, 184);
  /* S5-B review fix #10: PDNA_SIDECAR_MKDIR_TITLE is now actually wired up (f_mkdir's
   * result is checked). */
  PF(PDNA_SIDECAR_MKDIR_TITLE,      28, 184);
  PF(PDNA_SIDECAR_FULL_TITLE,       28, 184);
  PF(PDNA_SIDECAR_FULL_L1,          28, 184);
  PF(PDNA_SIDECAR_NOTWRITTEN_TITLE, 28, 184);
  PF(PDNA_SIDECAR_NOTWRITTEN_L2,    28, 184);
  /* BACKLOG #246 review F4: gb_paste_write's pre-gbsc_add ambiguous-entry guard. */
  PF(PDNA_SIDECAR_AMBIG_TITLE,      28, 184);
  PF(PDNA_SIDECAR_AMBIG_L1,         28, 184);
  PF(PDNA_SIDECAR_AMBIG_L2,         28, 184);
  PF(PDNA_SIDECAR_ITEMSTAY_TITLE,   28, 184);
  PF(PDNA_SIDECAR_ITEMSTAY_L1,      28, 184);
  PF(PDNA_SIDECAR_ITEMSTAY_L2,      28, 184);
  PF(PDNA_SIDECAR_PENDING_TITLE,    28, 184);
  PF(PDNA_SIDECAR_PENDING_L1,       28, 184);
  PF(PDNA_SIDECAR_PENDING_L2,       28, 184);
  PF(PDNA_SIDECAR_HERE_TITLE, 28, 184);
  PF(PDNA_SIDECAR_HERE_CONFIRM, 28, 184);
  PF(PDNA_SIDECAR_NOTDONE_TITLE, 28, 184);
  PF(PDNA_SIDECAR_NOTDONE_L1, 28, 184);
  PF(PDNA_SIDECAR_NOTDONE_L2, 28, 184);
  PF(PDNA_SIDECAR_NOTDONE_CONFIRM, 28, 184);
  /* P470-ENDFIX-A: the not-in-history line at both of its budgets: History's msg_wait (28, 184) and the Box footer toast (ui_ptext_fit WP_X+2=80, WP_W-4=158) */
  PF(PDNA_UNDO_OUTSIDE,             28, 184);
  PF(PDNA_UNDO_OUTSIDE,             80, 158);
  PF(PDNA_UNDO_ITEM_L2,             28, 184);   /* B570: msg_wait line 2, Box undo/redo of an item step refused */
  PF(PDNA_HIST_UNMOVED,             28, 184);   /* B570: msg_wait line 2, History jump refused */
  PF(PDNA_CARRY_L1,                 28, 184);   /* B567 f7: msg_wait, undo while an item is carried */
  PF(PDNA_CARRY_L2,                 28, 184);
  PF(PDNA_CARRY_SAVE_L1,            28, 184);   /* GIVE ITEM refused across save and Bank */
  PF(PDNA_CARRY_BANK_L1,            28, 184);
  PF(PDNA_CARRY_SIDE_L2,            28, 184);
  PF(PDNA_CARRY_FAIL_T,             28, 184);
  PF(PDNA_CARRY_FAIL_L1,            28, 184);
  PF(PDNA_CARRY_FAIL_L2,            28, 184);
  PF(PDNA_CARRY_CLOSE_T,            28, 184);
  PF(PDNA_CARRY_CLOSE_L1,           28, 184);
  chk("wp_caption", PDNA_WPCAP_X, PDNA_WPCAP_W - 4, (int)strlen(PDNA_WPCAP_WORST) * SYS8_W, PDNA_WPCAP_WORST);
  /* P470-STRETCH B474: the history-could-not-start toast, Box footer budget */
  PF(PDNA_HIST_FAILED,              80, 158);

  /* The loss screen: fixed sys8 title/footer at x=4 (gb_pick_box's own convention),
   * proportional rows fit to UI_SCR_W - 8 at x=4. */
  T(PDNA_SIDECAR_LOSS_TITLE, 4);
  PF(PDNA_SIDECAR_LOSS_NATURE,      4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_RIBBONS,     4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_METDATA,     4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_IVS,         4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_EVS,         4, UI_SCR_W - 8);
  /* BACKLOG #247: loss_evs_text()'s two more-specific texts (pdna_gen12.c). */
  PF(PDNA_SIDECAR_LOSS_EXP_FLOORED, 4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_EVS_EXP,     4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_ITEMSECRET,  4, UI_SCR_W - 8);
  /* BACKLOG #376: the Game Boy-source item row (Gen-2 -> Gen-1 bridge): the fixed fallback and the named form. */
  PF(PDNA_SIDECAR_LOSS_ITEMBEHIND,  4, UI_SCR_W - 8);
  PF("Item: {POKEBLOCK} CASE stays behind", 4, UI_SCR_W - 8);
  /* F3 (xfer-items fix pass): loss_item_text() (pdna_gen12.c) now suffixes every
   * outcome with "+ Secret ID" when loss->secret_id is also true -- worst case over
   * every pk_item_name() entry and every G3GbItemOutcome format, brute-force checked
   * (tools scratch, not committed): {POKEBLOCK} CASE -> item PC + Secret ID, 202 px
   * of a 232 px budget, 39 bytes of item_row[48]. */
  PF("{POKEBLOCK} CASE -> item PC + Secret ID", 4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_POKERUS,     4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_SHINY,       4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_GENDER,      4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_NAME,        4, UI_SCR_W - 8);
  /* BACKLOG #177: the two more-specific row texts loss_name_text() picks between. */
  PF(PDNA_SIDECAR_LOSS_OTNAME,      4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_NICKNAME,    4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_KEPT_L1,     4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_KEPT_L2,     4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LOSS_STAYS,       4, UI_SCR_W - 8);
  T(PDNA_SIDECAR_LOSS_A_TRANSFER, 4);
  T(PDNA_SIDECAR_LOSS_B_CANCEL,   4);
  /* BACKLOG #150 S150-12 decisions 9/10: gb_paste_loss_screen's own footer rows,
   * same x=4/UI_SCR_W-8 convention -- COPY replaces KEPT_L1/KEPT_L2/STAYS with these
   * two (there is no ledger entry to keep); BRIDGE replaces STAYS alone with the
   * honest "the slot empties" wording (folds BACKLOG #180). */
  PF(PDNA_XFER_COPY_NOBACK_L1, 4, UI_SCR_W - 8);
  PF(PDNA_XFER_COPY_NOBACK_L2, 4, UI_SCR_W - 8);
  PF(PDNA_XFER_BRIDGE_STAYS,   4, UI_SCR_W - 8);
  /* Worst case for the DOWN loss screen (gb_down_loss_screen, decision 10): the Item
   * row + all four conditional rows + these two NOBACK rows + the two hint rows --
   * checked here by string width only (the per-screen row-count/height budget is the
   * source's own responsibility, decision 10's header comment measures it at
   * y=16 -> 106 px, inside 160). */
  /* Worst case: all 10 conditional rows + the 3 fixed lines + the 2 A/B lines (14 total)
   * at ROW_H apart, plus the two ROW_H/2 gaps, then the last line's own ink (UI_ROW_H
   * tall) -- mirrors gb_paste_loss_screen's exact sequence of y increments. */
  chk("loss screen worst-case height", 0,
      UI_SCR_H - 1,
      PDNA_SIDECAR_LOSS_ROW_Y0 + 14 * PDNA_SIDECAR_LOSS_ROW_H +
        2 * (PDNA_SIDECAR_LOSS_ROW_H / 2) + UI_ROW_H - 1,
      "loss screen: worst case (all 10 loss flags) clears the screen");

  /* BACKLOG #174 (S150-8c) D7/D10(5): gb_down_loss_screen's OWN row budget (a
   * SEPARATE screen from the paste/BRIDGE screen above -- same Y0/ROW_H geometry,
   * different row set). Mirrors gb_down_loss_screen's (source/pdna_gen12.c) exact
   * y-increment sequence for the worst case: Item + exp_clamped + PID-relaxed (all
   * three conditional, all true) + the two always-true rows (IVs/nature, Met) + the
   * to_party/is_copy branch's WORST case (is_copy's 2 rows -- strictly >= to_party's
   * 1, so this bound already covers BACKLOG #174's new row without raising it, D7's
   * own claim) + the ROW_H/2 gap + the two hint rows (A_TRANSFER, B_CANCEL). */
  {
    int y = PDNA_SIDECAR_LOSS_ROW_Y0;
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* Item (g2_item != 0) */
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* exp_clamped */
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* gender_relaxed || letter_relaxed */
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* #365: nick_lossy || otname_lossy */
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* "IVs come from DVs, nature from EXP" (always) */
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* "Met: this game, traded" (always) */
    y += 2 * PDNA_SIDECAR_LOSS_ROW_H;  /* is_copy's two NOBACK rows -- the worst of the
                                       * to_party(1)/is_copy(2) mutually-exclusive pair */
    y += PDNA_SIDECAR_LOSS_ROW_H / 2;  /* the gap before the hint rows */
    y += PDNA_SIDECAR_LOSS_ROW_H;   /* A_TRANSFER hint line */
    /* B_CANCEL is drawn at this same y with no further advance; its own ink is
     * UI_ROW_H tall, matching the paste screen's own worst-case chk idiom above. */
    chk("gb_down_loss_screen worst-case height", 0, UI_SCR_H - 1,
        y + UI_ROW_H - 1,
        "gb_down_loss_screen: worst case (Item+exp+PID-relaxed+2 fixed+copy's 2+2 hints, "
        "D7's to_party row never exceeds this) clears the screen");
  }

  /* BACKLOG #104 R1: gb_paste_legal_screen, a SEPARATE full-screen dialog (own
   * ui_clear budget, unrelated to the loss screen's own tight fit above) --
   * KEEP AS IS / MAKE LEGAL, shown only when a correction is offered. Same
   * x=4/UI_SCR_W-8 proportional-row convention as the loss screen. */
  T(PDNA_SIDECAR_LEGAL_TITLE, 4);
  { /* D3: the WHY row, siprintf'd at runtime with pk_species_name(dex) and the two
     * level numbers (1..100). Worst-case species name among the 251 species this
     * screen can ever name is 10 chars (CHARMANDER/CHARMELEON/... -- s_species,
     * data_tables.c) at L100/L100; measure BOTH wordings the screen can pick
     * between (gb_paste_legal_screen compares pk_evo_floor to pk_evo_min_level),
     * not just the one that happens to run first. */
    char row[64];
    snprintf(row, sizeof row, PDNA_SIDECAR_LEGAL_WHY_FMT, "CHARMANDER", 100u, 100u);
    chk("ptext_fit", 4, UI_SCR_W - 8, pwidth(row), row);
    snprintf(row, sizeof row, PDNA_SIDECAR_LEGAL_WHY_FLOOR_FMT, "CHARMANDER", 100u, 100u);
    chk("ptext_fit", 4, UI_SCR_W - 8, pwidth(row), row);
  }
  PF(PDNA_SIDECAR_LEGAL_KEEP_ROW, 4, UI_SCR_W - 8);
  { /* PDNA_SIDECAR_LEGAL_FIX_FMT is siprintf'd at runtime with the two level
     * numbers (1..100); "100 -> 100" is the true worst-case width -- format the
     * SAME string the screen would and measure that, not the bare template. */
    char row[48];
    snprintf(row, sizeof row, PDNA_SIDECAR_LEGAL_FIX_FMT, 100u, 100u);
    chk("ptext_fit", 4, UI_SCR_W - 8, pwidth(row), row);
  }
  PF(PDNA_SIDECAR_LEGAL_BACK, 4, UI_SCR_W - 8);  /* D3: same promise the loss screen makes */
  T(PDNA_SIDECAR_LOSS_B_CANCEL, 4);   /* reused verbatim on this screen too */
  /* Worst case: title + WHY row + 2 choice rows + one ROW_H/2 gap + the BACK line +
   * the B line, then the last line's own ink -- mirrors gb_paste_legal_screen's
   * exact y sequence (D3 added the WHY row before KEEP and the BACK row before B).
   * Nowhere near the loss screen's own budget (this screen gets a fresh
   * ui_clear()), but proven rather than assumed. */
  chk("legal screen worst-case height", 0,
      UI_SCR_H - 1,
      PDNA_SIDECAR_LOSS_ROW_Y0 + 4 * PDNA_SIDECAR_LOSS_ROW_H +
        2 * (PDNA_SIDECAR_LOSS_ROW_H / 2) + UI_ROW_H - 1,   /* + the WHY-row gap */
      "legal screen: worst case (WHY + BACK rows) clears the screen");

  /* BACKLOG #150 S150-10 decision 7: gb_paste_legal_screen_ex's extra rows -- one
   * swap row per bad slot (PDNA_XFER_SWAP_FMT), KEEP AS IS greyed
   * (PDNA_SIDECAR_LEGAL_KEEP_OFF) and the moves-only FIX row
   * (PDNA_SIDECAR_LEGAL_FIX_MOVES). The widest pk_move_name() pair the tables can
   * produce, measured by iterating every id 1..354 (data_tables.c's own s_move[]
   * bound) rather than guessed -- "SMELLINGSALT" is not necessarily the widest under
   * the proportional font. */
  {
    int widest_w = 0; const char* widest_s = "-";
    for (int i = 1; i <= 354; i++) {
      const char* nm = pk_move_name((uint16_t)i);
      int w = pwidth(nm);
      if (w > widest_w) { widest_w = w; widest_s = nm; }
    }
    char row[80];
    snprintf(row, sizeof row, PDNA_XFER_SWAP_FMT, widest_s, widest_s);
    chk("ptext_fit", 4, UI_SCR_W - 8, pwidth(row), row);
    snprintf(row, sizeof row, PDNA_XFER_SWAP_FMT, widest_s, PDNA_XFER_SWAP_NONE);
    chk("ptext_fit", 4, UI_SCR_W - 8, pwidth(row), row);
  }
  PF(PDNA_SIDECAR_LEGAL_KEEP_OFF,  4, UI_SCR_W - 8);
  PF(PDNA_SIDECAR_LEGAL_FIX_MOVES, 4, UI_SCR_W - 8);
  /* Worst case (decision 7): to_lvl != 0 AND all 4 slots bad -- WHY(1) + 4 swap rows +
   * KEEP(1) + FIX(1) + BACK(1) + B(1) = 9 rows at ROW_H, 2 ROW_H/2 gaps (before KEEP,
   * before BACK), then the last line's own ink. Mirrors
   * gb_paste_legal_screen_ex's exact y sequence. */
  chk("legal screen (swap rows) worst-case height", 0,
      UI_SCR_H - 1,
      PDNA_SIDECAR_LOSS_ROW_Y0 + 9 * PDNA_SIDECAR_LOSS_ROW_H +
        2 * (PDNA_SIDECAR_LOSS_ROW_H / 2) + UI_ROW_H - 1,
      "legal screen: worst case (WHY + 4 swap rows + KEEP-off + FIX + BACK) clears the screen");
  /* ==== END S5-B sidecar (Part D) ============================================ */

  /* ==== S5-B Part E: the DV-orphan warning (source/pdna_gbedit.c dv_orphan_warn) ==== */
  PF(PDNA_SIDECAR_DV_TITLE, 28, 184);
  PF(PDNA_SIDECAR_DV_L1,    28, 184);
  PF(PDNA_SIDECAR_DV_L2,    28, 184);
  /* ==== END S5-B sidecar (Part E) ============================================= */

  /* ==== BACKLOG #150 S150-6, decision 8: the reroll re-key guard (source/pdna_main.c
   * app_xfer_pid_guard) ========================================================== */
  PF(PDNA_XFER_REKEY_TITLE,        28, 184);
  PF(PDNA_XFER_REKEY_L1,           28, 184);
  PF(PDNA_XFER_REKEY_FAILED_TITLE, 28, 184);
  PF(PDNA_XFER_REKEY_FAILED_L1,    28, 184);
  PF(PDNA_XFER_REKEY_FAILED_XL1,   28, 184);
  PF(PDNA_XFER_REKEY_DUP_TITLE,    28, 184);
  PF(PDNA_XFER_REKEY_DUP_L1,       28, 184);
  /* ==== END BACKLOG #150 S150-6 decision 8 ===================================== */

  /* ==== S5-B review fix #5: app_copy()'s honest toast (source/pdna_main.c) ========= */
  PF(PDNA_SIDECAR_COPY_HAS,  28, 184);
  PF(PDNA_SIDECAR_COPY_NONE, 28, 184);
  /* ==== END S5-B review fix #5 ================================================= */

  /* ==== S5-C Part B2: gb_reconcile_on_load's confirm screen (source/pdna_main.c) ====
   * The title is "N " + this suffix (siprintf); "426 " is the true worst-case prefix
   * (party 6 + G3_TOTAL_BOXES*G3_IN_BOX == 420 == 426 total slots a save can hold),
   * checked here the same way PDNA_SIDECAR_INFO_SUFFIX is above. app_confirm() draws
   * the title with ui_ptext_fit(28, 54, 184, ...) -- same geometry as every other
   * PF(..., 28, 184) check in this file. */
  PF("426 " PDNA_SIDECAR_RECON_TITLE_SUFFIX, 28, 184);
  /* S5-C review #4: RECON_L1 now names the permanent deletion explicitly and is
   * WRAPPED (app_confirm's own ui_ptext_wrap(28, 74, 184, ROW_H+2, 2, ...)), not
   * clamped to one line -- a PF (single-line) check would fail this string by
   * design. wrap_lines() (this file's own helper, added for the legality help
   * pages) mirrors ui_ptext_break exactly, so this checks the real budget: 2 lines
   * at 184 px, the same the single-mon confirm's own two-string call gets for free
   * from app_confirm's fixed layout. */
  checks++;
  { int ln = wrap_lines(PDNA_SIDECAR_RECON_L1, 184);
    int ok = (ln <= 2);
    if (!ok) fails++;
    printf("  %-4s %-46.46s          lines=%-4d limit=%-4d %s\n",
           ok ? "ok" : "FAIL", PDNA_SIDECAR_RECON_L1, ln, 2, "ptext_wrap"); }
  PF(PDNA_SIDECAR_RECON_NOTUPD_TITLE, 28, 184);
  PF(PDNA_SIDECAR_RECON_NOTUPD_L1,    28, 184);
  /* S5-C review #4: the "K of N released" shortfall message (gb_reconcile_
   * shortfall_msg) -- title + the STATIC tail (K/N themselves are siprintf'd, safe
   * by construction like every other dynamic message in this tree). */
  PF(PDNA_SIDECAR_RECON_PARTIAL_TITLE, 28, 184);
  PF(PDNA_SIDECAR_RECON_PARTIAL_L2,    28, 184);
  /* S5-C 2nd review #2: the "commit failed, nothing claimed" message. */
  PF(PDNA_SIDECAR_RECON_NOSAVE_TITLE,  28, 184);
  PF(PDNA_SIDECAR_RECON_NOSAVE_L1,     28, 184);
  /* S5-C review #5: view_save()'s new load_phase_n(11, ...) label. load_phase_n
   * draws "%d/%d %s" with plain ui_ptext (NOT _fit -- it does not clip) inside a
   * 192 px panel at x=32 (source/pdna_main.c load_phase_n: ui_panel(24,62,192,36),
   * ui_ptext(32,84,...)), i.e. the same 184 px budget at x=28..32 convention used
   * everywhere else -- so an un-clipped overflow here is a real, visible cut, not
   * just an ellipsis. "11/13 " is PDNA_LOAD_STEPS-coupled (pdna_main.c) and
   * therefore a literal, not a shared constant -- see PDNA_LOAD_PHASE_SIDECARS's
   * own header comment. */
  PF("11/13 " PDNA_LOAD_PHASE_SIDECARS, 32, 184);
  /* ==== END S5-C Part B2 ======================================================== */

  /* ==== ADDED for the native-generation art router (source/pdna_origin_art.c) ====
   * Guy: "if a pokemon is from gen 1, use a gen 1 sprite ... The bank should show all
   * in parallel." These are the fixed strings that feature puts on screen.
   *
   * (a) The provenance stamp on the summary portrait is
   *         ui_name_chip(13, 15, 30, 11, era colour, white, pdna_origin_tag(o))
   *     and ui_name_chip (source/ui.c:374-379) draws its label with ui_ptext at x+2
   *     after clipping it to w - 4 == 26 px. A tag wider than that loses its tail
   *     SILENTLY, and "GB1?" losing its '?' would turn "we are not sure which Game Boy
   *     generation this is" into a confident claim -- the exact lie this feature must
   *     not tell. So the budget here is 26, not the screen.
   *
   * (b) pdna_origin_text() is the one-line honest description, sized for a full-width
   *     row of the ORIGIN / MET card (ui_text/ui_ptext at x = 98, ink must stop by
   *     238 -- source/pdna_summary.c:315-338). */
  printf("\n== native-generation art: provenance strings ==\n");
#define CHIP_W 26                       /* ui_name_chip(.., w=30, ..) -> w - 4 */
  PF("GB1",  15, CHIP_W);
  PF("GB2",  15, CHIP_W);
  PF("GB1?", 15, CHIP_W);
#define ORIGIN_ROW_W (238 - 98)
  PF("Gen 3 native",             98, ORIGIN_ROW_W);
  PF("Gen 1 import (converted)", 98, ORIGIN_ROW_W);
  PF("Gen 2 import (converted)", 98, ORIGIN_ROW_W);
  PF("GB import: Gen 1 or 2",    98, ORIGIN_ROW_W);
  /* ==== END: native-generation art ======================================== */

  /* ======================================================================== */
  /* ==== BEGIN: popups vs the footer row, + the 2026-08 text-fit sweep ===== */
  /* ====        (source/ui_layout.h, source/pdna_layout.h,                  */
  /* ====         source/pdna_main.c, source/pdna_pick.c)                 === */
  /* ========================================================================
   * A popup is drawn OVER a screen that has already printed its own control
   * hints on the bottom row, and it carries a hint line of its own. Anything it
   * paints from y=150 down therefore lands on the screen's footer: the nav menu
   * (19 entries -> a 164 px panel on a 160 px screen) put "A pick B back" on top
   * of the box screen's "A menu UP SEL B" and, because that panel is translucent,
   * the two showed THROUGH each other as "A pick ABmback UP SEL B". The per-mon
   * menu and the party popup sheared the top rows off the same footer.
   *
   * ui_layout.h names that row (UI_FOOTER_Y) and ui_popup_fit() lays a popup out
   * above it, windowing the list rather than overflowing.
   *
   * EVERY constant and string below is #included from the header the SHIPPED CODE
   * reads — ui_popup_fit() here IS the function ui.c's ui_popup_vfit calls, and the
   * strings are the ones pdna_main.c passes to ui_text. An earlier version of this
   * block re-typed all of them (#define NAV_ROW_H 11, "Yard visitors:  ...", the
   * day-care 122/30/142) and therefore could not fail when a screen changed: it was
   * measuring its own copy. If you change a number in pdna_layout.h and nothing here
   * goes red, the check for it is missing, not satisfied. */
  printf("\n== popups must end above the footer row ==\n");
  /* Worst case over every row count each call site can produce, run through the REAL
   * layout function rather than a mirror of its arithmetic. */
  { int worst = 0, y, h;
    for (int n = 1; n <= PDNA_MONMENU_MAX; n++) {                 /* app_mon_menu */
      ui_popup_fit(n, PDNA_MONMENU_ROW_H, PDNA_MONMENU_HEAD, PDNA_MONMENU_FOOT, &y, &h);
      if (y + h > worst) worst = y + h; }
    chkv("app_mon_menu panel bottom (every action count)", worst, UI_FOOTER_Y); }
  { /* SHOULD-FIX 6 (2026-08-19): app_mon_menu now takes a caller-supplied footer_y —
     * the party overlay passes PDNA_PTY_FOOTER_Y (133), well above the global
     * UI_FOOTER_Y (150) the check right above this one already covers for box/bank/
     * party_list. Every party mon has 9+ actions (occupied: VIEW/EDIT, ITEM, LEGALITY,
     * MOVE TO BOX, COPY, DUPLICATE, TO DAY-CARE, EXPORT, RELEASE, CANCEL = 10), which
     * is exactly the row count that used to seat a 146px panel at y=2..148 — squarely
     * on top of the message box that starts at y=133. This is the check that would
     * have caught it: laid out against ui_popup_fit's OLD global-only contract (before
     * ui_popup_fit_at existed) there was no way to even express "against 133", so the
     * gap was structural, not just an untested case. */
    int worst = 0, y, h;
    for (int n = 1; n <= PDNA_MONMENU_MAX; n++) {
      ui_popup_fit_at(n, PDNA_MONMENU_ROW_H, PDNA_MONMENU_HEAD, PDNA_MONMENU_FOOT,
                      PDNA_PTY_FOOTER_Y, &y, &h);
      if (y + h > worst) worst = y + h; }
    chkv("app_mon_menu panel bottom, called from the party overlay (every action count)",
         worst, PDNA_PTY_FOOTER_Y); }
  { /* app_mon_menu_readonly: header grows a line per prose line (source note / why
     * this record is locked), so try every combination. */
    int worst = 0, y, h;
    for (int extra = 0; extra <= 2; extra++)
      for (int n = 2; n <= PDNA_ROMENU_MAX; n++) {
        ui_popup_fit(n, PDNA_MONMENU_ROW_H,
                     PDNA_ROMENU_HDR + extra * PDNA_ROMENU_LINE + PDNA_ROMENU_HEAD_PAD,
                     PDNA_MONMENU_FOOT, &y, &h);
        if (y + h > worst) worst = y + h; }
    chkv("app_mon_menu_readonly panel bottom", worst, UI_FOOTER_Y); }
  { /* dex_bulk (pdna_pick.c). Six options used to give a fixed my=42 panel ending at
     * y=154, on top of the dex screen's own footer. */
    int worst = 0, y, h;
    for (int n = 4; n <= PDNA_DEXBULK_MAX; n++) {
      ui_popup_fit(n, PDNA_DEXBULK_ROW_H, PDNA_DEXBULK_HEAD, PDNA_DEXBULK_FOOT, &y, &h);
      if (y + h > worst) worst = y + h; }
    chkv("dex_bulk panel bottom", worst, UI_FOOTER_Y); }
  { /* dc_menu / dc_withdraw (no hint line of their own) */
    int worst = 0, y, h;
    for (int n = 2; n <= PDNA_DCPOP_MAX; n++) {
      ui_popup_fit(n, PDNA_DCPOP_ROW_H, PDNA_DCPOP_HEAD, PDNA_DCPOP_FOOT, &y, &h);
      if (y + h > worst) worst = y + h; }
    chkv("day-care popups panel bottom", worst, UI_FOOTER_Y); }
  /* A popup's own hint sits at my + mh + PDNA_POPUP_HINT_DY and inks UI_ROW_H rows;
   * ui_panel's bottom rule is at my + mh - 2, so the hint must finish above it. */
  chkv("popup hint clear of the panel's bottom rule",
       PDNA_POPUP_HINT_DY + UI_ROW_H - 1, -2);
  { /* ...and clear of the LAST list row's ink, which ends at head + (vis-1)*row_h + 7
     * while the hint starts at head + vis*row_h + foot + HINT_DY. */
    int y, h;
    int vis = ui_popup_fit(PDNA_MONMENU_MAX, PDNA_MONMENU_ROW_H, PDNA_MONMENU_HEAD,
                           PDNA_MONMENU_FOOT, &y, &h);
    chkv("mon-menu hint clear of the last row's ink",
         PDNA_MONMENU_HEAD + (vis - 1) * PDNA_MONMENU_ROW_H + UI_ROW_H - 1,
         h + PDNA_POPUP_HINT_DY - 1);
    vis = ui_popup_fit(PDNA_DEXBULK_MAX, PDNA_DEXBULK_ROW_H, PDNA_DEXBULK_HEAD,
                       PDNA_DEXBULK_FOOT, &y, &h);
    chkv("dex_bulk hint clear of the last row's ink",
         PDNA_DEXBULK_HEAD + (vis - 1) * PDNA_DEXBULK_ROW_H + UI_ROW_H - 1,
         h + PDNA_POPUP_HINT_DY - 1); }

  printf("\n== the footer row itself ==\n");
  /* UI_FOOTER_Y is the y the screens PASS to ui_text — pdna_main.c's box footer, the
   * party footer, "B=back", the build stamp — not merely the limit the popup arithmetic
   * derives from. That matters for what CAN be tested: while the footers were literal
   * 150s, every "does the popup clear the footer?" check compared a value ui_popup_fit
   * had derived FROM UI_FOOTER_Y against UI_FOOTER_Y itself and so could never fail,
   * while the real footers were free to drift away from it. With one symbol the drift is
   * impossible, and what is left to test is that the symbol is a legal place to draw:
   * sys8 inks UI_ROW_H rows from it, and the last of them must be on the screen. */
  chkv("footer text's last ink row is on screen",
       UI_FOOTER_Y + UI_ROW_H - 1, UI_SCR_H - 1);
  /* Screens whose hint row sits LOWER carry their own constant. Each must be at or below
   * UI_FOOTER_Y — a footer ABOVE the row popups are laid out to clear is exactly how
   * "A pick ABmback UP SEL B" happened — and each must still fit on the screen. */
  chkv_min("settings/rumble footer is inside the footer band",
           PDNA_SET_FOOTER_Y, UI_FOOTER_Y);
  chkv("settings/rumble footer last ink row is on screen",
       PDNA_SET_FOOTER_Y + UI_ROW_H - 1, UI_SCR_H - 1);
  chkv_min("day-care yard footer is inside the footer band",
           PDNA_DCY_FOOTER_Y, UI_FOOTER_Y);
  chkv("day-care yard footer last ink row is on screen",
       PDNA_DCY_FOOTER_Y + UI_FONT_CELL_H - 1, UI_SCR_H - 1);
  chkv_min("filter-list footer is inside the footer band",
           PDNA_FILT_FOOTER_Y, UI_FOOTER_Y);
  chkv("filter-list footer last ink row is on screen",
       PDNA_FILT_FOOTER_Y + UI_ROW_H - 1, UI_SCR_H - 1);

  printf("\n== ui_popup_fit: the layout function's own contract ==\n");
  /* The per-screen sweeps above only ever reach ONE branch of ui_popup_fit. At every
   * geometry PokeDNA ships, (UI_FOOTER_Y - head - foot) / row_h lands in 7..9, so the
   * "vis > nrows" clamp does the work and the "vis < 1" clamp is unreachable — asserting
   * that clamp from those call sites was theatre: deleting `if (vis < 1) vis = 1;` from
   * ui_layout.h left every one of them green. So drive the function directly over
   * geometries a caller can reach by accident (a header that eats the screen, a pitch
   * taller than the panel, row_h == 0 hitting the divide-by-zero guard).
   *
   * Contract at ANY input: 1 <= vis <= nrows, and y >= 0. A caller draws `vis` of its
   * `n` labels, so vis > n walks off the end of the label array and vis < 1 gives a menu
   * with nothing in it — neither shows up in the panel's height. The panel BOTTOM is NOT
   * part of the contract at absurd head/foot: ui_popup_fit deliberately prefers one
   * usable row to a zero-height panel, so that half is asserted only where a head + one
   * row + foot demonstrably fits above the footer. */
  { int over = 0, under = 0, high = 0, bottom_ok = 1;
    static const int RH[]   = { 0, 1, 8, 13, 14, 60, 149, 150, 151, 400 };
    static const int HEAD[] = { 0, 15, 18, 100, 140, 149, 150, 200 };
    static const int FOOT[] = { 0, 8, 11, 14, 60, 149, 150 };
    for (unsigned a = 0; a < sizeof RH / sizeof RH[0]; a++)
      for (unsigned b = 0; b < sizeof HEAD / sizeof HEAD[0]; b++)
        for (unsigned c = 0; c < sizeof FOOT / sizeof FOOT[0]; c++)
          for (int n = 1; n <= 20; n++) {
            int y, h, vis = ui_popup_fit(n, RH[a], HEAD[b], FOOT[c], &y, &h);
            if (vis > n) over  = 1;
            if (vis < 1) under = 1;
            if (y < 0)   high  = 1;
            if (HEAD[b] + RH[a] + FOOT[c] <= UI_FOOTER_Y && y + h > UI_FOOTER_Y)
              bottom_ok = 0;
          }
    chkv("ui_popup_fit never returns more rows than it was given (0=ok)", over, 0);
    chkv("ui_popup_fit always leaves at least one row (0=ok)", under, 0);
    chkv("ui_popup_fit never places a panel off the top of the screen (0=ok)", high, 0);
    chkv_min("ui_popup_fit keeps the panel above the footer whenever a row fits (1=ok)",
             bottom_ok, 1); }

  printf("\n== nav menu (START over the box) ==\n");
  /* FIXED height and drawn exactly once, so it cannot window: pdna_main.c guards it
   * with a _Static_assert on the same PDNA_NAV_MH, and this re-checks it on the host
   * (a build failure is the real gate; this one names the culprit in one line). */
  chkv("nav panel height", PDNA_NAV_MH, UI_FOOTER_Y);
  { const int my = (UI_FOOTER_Y - PDNA_NAV_MH) / 2;
    chkv("nav panel bottom", my + PDNA_NAV_MH, UI_FOOTER_Y);
    /* its own hint line sits at my + mh + HINT_DY and inks UI_ROW_H rows */
    chkv("nav hint last ink row",
         my + PDNA_NAV_MH + PDNA_NAV_HINT_DY + UI_ROW_H - 1, UI_FOOTER_Y - 1); }
  /* INSIDE the panel. nav_menu now places its rows at my + PDNA_NAV_HEAD + i * ROW_H and
   * its selection bar PDNA_NAV_BAND_DY above that — until 2026-08 those three sites said
   * "my + 20" and PDNA_NAV_HEAD fed only PDNA_NAV_MH, so shrinking the constant moved the
   * PANEL and left the rows behind, silently. These are the checks that constant now
   * answers to; every one of them is a collision the fixed-height menu cannot survive,
   * because it has no scroll and is composited exactly once. */
  chkv("nav title clear of the divider under it",
       PDNA_NAV_TITLE_DY + UI_ROW_H - 1, PDNA_NAV_DIV_DY - 1);
  chkv("nav divider clear of the first row's selection bar",
       PDNA_NAV_DIV_DY, PDNA_NAV_HEAD + PDNA_NAV_BAND_DY - 1);
  chkv_min("nav selection bar covers the label's glyph box",
           PDNA_NAV_BAND_DY + PDNA_NAV_BAND_H - 1, UI_FONT_CELL_H - 1);
  chkv("nav selection bar top is not below the label", PDNA_NAV_BAND_DY, 0);
  chkv("nav selection bar clear of the next row's ink",
       PDNA_NAV_BAND_DY + PDNA_NAV_BAND_H - 1, PDNA_NAV_ROW_H - 1);
  chkv("nav selection bar clear of the previous row's ink",
       UI_FONT_CELL_H - 1 - PDNA_NAV_ROW_H, PDNA_NAV_BAND_DY - 1);
  /* the hint line has to clear the LAST row of the taller column, not just the panel */
  chkv("nav hint clear of the last row's ink",
       PDNA_NAV_HEAD + (PDNA_NAV_ROWS - 1) * PDNA_NAV_ROW_H + UI_FONT_CELL_H - 1,
       PDNA_NAV_MH + PDNA_NAV_HINT_DY - 1);
  /* and the SECOND column's selection bar must stay inside the panel's right border */
  chkv("nav second column inside the panel",
       PDNA_NAV_PAD - PDNA_NAV_LABEL_DX + PDNA_NAV_COL_W + PDNA_NAV_BAND_W,
       PDNA_NAV_MW - 2);
  /* Labels are proportional and live inside the selection band, inset by LABEL_DX from
   * its left edge — so PDNA_NAV_LABEL_W, not the screen. The list is the SAME X-macro
   * pdna_main.c builds both the enum and the drawn label array from. */
#define NAV_LABEL_ONE(id, label) label,
  { static const char* const NAVL[] = { PDNA_NAV_ITEMS(NAV_LABEL_ONE) };
    for (int i = 0; i < PDNA_NAV_COUNT; i++)
      chk("nav label", 0, PDNA_NAV_LABEL_W, pwidth(NAVL[i]), NAVL[i]); }
  /* the menu's own hint, drawn at mx + PDNA_NAV_PAD inside a PDNA_NAV_MW-wide panel
   * whose right border column is mx + MW - 2 */
  chk("nav hint", PDNA_NAV_PAD, PDNA_NAV_MW - PDNA_NAV_PAD - 2,
      (int)strlen(PDNA_NAV_HINT) * SYS8_W, PDNA_NAV_HINT);

  printf("\n== per-mon action menu rows ==\n");
  /* sys8 rows at PDNA_MONMENU_X + ROW_DX inside a PDNA_MONMENU_W-wide panel. Both
   * action popups draw from this one list of labels. */
#define MON_LABEL_ONE(s) s,
  { static const char* const ML[] = { PDNA_MONMENU_LABELS(MON_LABEL_ONE) };
    for (unsigned i = 0; i < sizeof ML / sizeof ML[0]; i++) {
      chk("mon menu row", PDNA_MONMENU_X + PDNA_MONMENU_ROW_DX, PDNA_MONMENU_ROW_W,
          (int)strlen(ML[i]) * SYS8_W, ML[i]);
      /* #337a's actual promise: the longest row keeps a real gap to the panel's right
       * border column (X + W - 2). ROW_W alone cannot see a ROW_DX/RGAP revert (the
       * budget moves with them and stays satisfied — review-zl E4). */
      chkv_min("mon menu row right gap", (PDNA_MONMENU_X + PDNA_MONMENU_W - 2) -
               (PDNA_MONMENU_X + PDNA_MONMENU_ROW_DX + (int)strlen(ML[i]) * SYS8_W), 4);
    } }
  chk("mon menu hint", PDNA_MONMENU_X + PDNA_MONMENU_PAD,
      PDNA_MONMENU_W - 2 * PDNA_MONMENU_PAD,
      (int)strlen(PDNA_MONMENU_FOOT_TXT) * SYS8_W, PDNA_MONMENU_FOOT_TXT);
  /* (the read-only popup's two prose lines are ui_ptext_fit'd to PDNA_MONMENU_PROSE_W;
   * the strings are pdna_gen12.c's and are measured in the GB-import block above,
   * against that same shared constant) */

  printf("\n== FILTER / SORT row pitch (source/pdna_pick.c) ==\n");
  /* The two dex/species lists: PDNA_FILT_ROW_H pitch with a BORDERLESS bar drawn by
   * filt_bar() as ui_fill_rect(BAR_X, y + BAR_DY, BAR_W, BAR_H). Two invariants, both
   * expressed in the shared constants:
   *   (1) the bar must CONTAIN the 8-row glyph box, or its edge strikes through the
   *       text — that is what ui_panel's frame at y+7 used to do to "Sort: No. (dex)";
   *   (2) it must stop before the next row's ink, or "Status: All" looks clipped by
   *       the box above it. */
  chkv_min("filter bar covers the glyph box",
           PDNA_FILT_BAR_DY + PDNA_FILT_BAR_H - 1, UI_ROW_H - 1);
  chkv("filter bar top is not below the glyph box", PDNA_FILT_BAR_DY, 0);
  chkv("filter bar clear of the next row's ink",
       PDNA_FILT_BAR_DY + PDNA_FILT_BAR_H - 1, PDNA_FILT_ROW_H - 2);
  chkv("filter list last row ink",
       PDNA_FILT_Y0 + (PDNA_FILT_VIS - 1) * PDNA_FILT_ROW_H + UI_ROW_H - 1,
       UI_FOOTER_Y - 1);
  /* ROW TEXT. All three lists (filter_menu, dex_menu, item_filter_menu) draw their rows
   * at PDNA_FILT_TEXT_X inside the PDNA_FILT_BAR_W-wide highlight, so the ink budget is
   * the bar's right border column — PDNA_FILT_ROW_W. Until 2026-08 those eight call
   * sites spelled the x as a literal 8 and PDNA_FILT_TEXT_X was read by NOBODY: a
   * constant sitting in a shared header guarding nothing, which reads as coverage. The
   * species / type / item names come out of tables in pdna_pick.c the host cannot see,
   * so what is pinned here is the Sort row — the widest FIXED string on the list, and
   * the same format + values the screens siprintf — plus dex_menu's bulk-edit row. */
  chkv_min("filter row text starts inside the highlight bar",
           PDNA_FILT_TEXT_X, PDNA_FILT_BAR_X + 1);
  { char row[48];
#define FILT_SORT_ONE(s) s,
    static const char* const SORTV[] = { PDNA_FILT_SORT_VALUES(FILT_SORT_ONE) };
    for (unsigned i = 0; i < sizeof SORTV / sizeof SORTV[0]; i++) {
      snprintf(row, sizeof row, PDNA_FILT_SORT_FMT, SORTV[i]);
      chk("filter sort row", PDNA_FILT_TEXT_X, PDNA_FILT_ROW_W,
          (int)strlen(row) * SYS8_W, row); } }
  chk("filter row", PDNA_FILT_TEXT_X, PDNA_FILT_ROW_W,
      (int)strlen(PDNA_FILT_MARKALL) * SYS8_W, PDNA_FILT_MARKALL);
  /* A type row paints type_chip() at PDNA_FILT_TEXT_X and the filter name a fixed
   * PDNA_FILT_CHIP_DX along, so the chip has to stop before the name starts. */
  chkv("type chip stops before the filter name", PDNA_FILT_CHIP_W, PDNA_FILT_CHIP_DX);
  /* ...and the VERTICAL half, which was missing and is what let a real defect ship: only
   * the chip's WIDTH was ever pinned, so a chip drawn 9 px from `y` (rows -1..7 of the
   * NEXT row's slot) against a bar of -1..7 read as covered. Under partial repaint every
   * row wipes its own rect, so the row below deleted the chip's last scanline and chips
   * came out 8 px tall everywhere but the bottom of the window. The chip must live
   * entirely inside the rect its own row's background wipe covers -- invariant (1) of
   * pdna_pick.c's ROW REPAINT RULE. */
  chkv_min("type chip top is not above the row bar", PDNA_FILT_CHIP_DY, PDNA_FILT_BAR_DY);
  chkv("type chip bottom is not below the row bar",
       PDNA_FILT_CHIP_DY + PDNA_FILT_CHIP_H, PDNA_FILT_BAR_DY + PDNA_FILT_BAR_H);
  /* The FILT_* bar against the next row's BAR (not its ink, which the check above
   * covers): 9 on a 9 px pitch, so the rects are disjoint and this geometry needs no
   * paint-order arbitration at all. It is the only list geometry in pdna_pick.c that
   * can say that. */
  chkv("filter bar clear of the next row's BAR",
       PDNA_FILT_BAR_DY + PDNA_FILT_BAR_H - 1, PDNA_FILT_ROW_H + PDNA_FILT_BAR_DY - 1);
  /* both lists' footers, drawn at x=4 on PDNA_FILT_FOOTER_Y */
  T(PDNA_FILT_FOOT, 4);
  T(PDNA_IFILT_FOOT, 4);

  printf("\n== pick_rows PR_ROWH26 icon row (BACKLOG #107, pdna_contest.c mon_row) ==\n");
  /* The 24x24 icon sits at PDNA_PR_ICON_X, the text starts PDNA_PR_ICON_TEXT_X along --
   * the text must clear the icon, not overlap it. */
  chkv_min("icon row: text clears the 24px icon",
           PDNA_PR_ICON_TEXT_X, PDNA_PR_ICON_X + PDNA_PR_ICON_W);
  /* The panel (25) must be shorter than the pitch (26), or neighbouring rows' rects
   * would overlap and the ROW REPAINT RULE's paint-order arbitration would apply here
   * too (it doesn't -- 25 < 26 is exact, same as list_pick's old icon geometry was). */
  chkv("icon row: panel shorter than its own pitch (no shared scanline)",
       PDNA_PR_ICON_PANEL, PDNA_PR_ICON_ROWH - 1);
  /* Row text (species name + level, ui_truncate'd to PDNA_PR_ICON_MAXCOLS columns on
   * the fixed sys8 grid) must fit from PDNA_PR_ICON_TEXT_X to the screen edge. */
  chkv("icon row: truncated text budget fits the screen",
       PDNA_PR_ICON_TEXT_X + PDNA_PR_ICON_MAXCOLS * SYS8_W, UI_SCR_W);
  /* PDNA_ITEM_NO_DESC_YET is drawn only through proportional ui_ptext_fit/ui_ptext_wrap
   * (clips safely), so it is not pinned here the way a fixed-width string would be;
   * the restricted-mode footer is fixed sys8 at x=4: */
  PF(PDNA_ITEM_GB2_FOOT, 4, 232);

  printf("\n== move picker window (source/pdna_pick.c pick_move/mv_row) ==\n");
  /* mv_row (BACKLOG #36 item 7) now paints on the SAME PDNA_FILT_Y0/ROW_H/BAR_* geometry
   * as fm_row/dxm_row above, so the bar-covers-glyph-box / chip-vs-bar checks already
   * above (they are generic over PDNA_FILT_BAR_ and PDNA_FILT_CHIP_, not tied to a
   * specific caller) now cover mv_row too -- that IS the assertion tying mv_row's pitch
   * to the chip geometry: mv_row referencing the shared names by construction (not a
   * coincidentally-equal literal) is what makes them apply, so no separate numeric check
   * was added here.
   *
   * BACKLOG #329 (the earlier "residual, not a bug" note here was WRONG): with 9 rows,
   * row 8's ink sat at y=86..93, 2 px INTO PDNA_MV_DETAIL_Y=92's panel. The panel's opaque
   * fill does paint after the row, so those two scanlines were not "arbitrated" -- they
   * were CUT, and the selected row (always the one scrolled to the bottom) lost its
   * descenders and bar. The window is now PDNA_MV_VIS=8, and the geometry check below is
   * the real invariant: the last row's bar must end above the panel's top rule. */
  chkv("move picker last row's bar ends above the detail panel",
       PDNA_FILT_Y0 + (PDNA_MV_VIS - 1) * PDNA_FILT_ROW_H + PDNA_FILT_BAR_DY + PDNA_FILT_BAR_H - 1,
       PDNA_MV_DETAIL_Y - 1);

  /* GAP, stated rather than faked: that the bar is ui_fill_rect and NOT ui_panel is a
   * property of filt_bar()'s body, and no header can carry it. The two invariants above
   * are what a bordered bar would violate (a ui_panel of height 9 puts its rule at
   * y+7, failing check (2) by one pixel), so a regression to ui_panel with the same
   * height is caught indirectly, but a bordered bar of some other height is not. */

  /* The ITEM filter list keeps a BORDERED box, so the geometry is different: ui_panel's
   * bottom rule sits at y + BOX_DY + BOX_H - 2 and its fill ends one row lower. */
  chkv("item filter rule clear of the glyph box",
       UI_ROW_H - 1, PDNA_IFILT_BOX_DY + PDNA_IFILT_BOX_H - 2 - 1);
  chkv("item filter fill clear of the next row's ink",
       PDNA_IFILT_BOX_DY + PDNA_IFILT_BOX_H - 1, PDNA_IFILT_ROW_H - 1);
  /* The check above compares the box against the next row's INK and passes with room to
   * spare, which is why it never noticed that the box overlaps the next row's BOX. It
   * does, by exactly one scanline (rows -2..9 against a next-row top of ROW_H + BOX_DY =
   * 9), and under partial repaint that scanline belongs to whichever of the two rows
   * painted second -- pdna_pick.c's ROW REPAINT RULE makes it always the selected one.
   * Two things have to stay true for that rule to be enough, and neither was pinned:
   *   (a) the overlap is at most ONE scanline, so painting the selected row last is a
   *       complete fix rather than a partial one;
   *   (b) the shared scanline is at or below the glyph box, so arbitrating it costs no
   *       TEXT -- this is the property the met/nature list's 9-on-8 panel does NOT have
   *       (see the GAP note in the met-location section below). */
  chkv("item filter box overlaps the next row's BOX by at most one scanline",
       PDNA_IFILT_BOX_DY + PDNA_IFILT_BOX_H - 1, PDNA_IFILT_ROW_H + PDNA_IFILT_BOX_DY);
  chkv_min("item filter shared scanline is clear of the glyph box",
           PDNA_IFILT_ROW_H + PDNA_IFILT_BOX_DY, UI_ROW_H);
  chkv("item filter last row ink",
       PDNA_IFILT_Y0 + (PDNA_IFILT_ROWS - 1) * PDNA_IFILT_ROW_H + UI_ROW_H - 1,
       UI_FOOTER_Y - 1);

  printf("\n== rebalanced sys8 lines (settings + rumble) ==\n");
  /* TTE does NOT clip at the right margin, it WRAPS: "Yard visitors:  Needs your ROM"
   * is 30 columns at x=10, and the two that did not fit reappeared as "OM" at x=0 on
   * top of the row below. So these are checked with two pixels of slack — a line that
   * lands exactly on column 239 is one glyph from corrupting its neighbour. (sys8 ink
   * stops at column 6 of its 8 px cell, so a string that ends exactly at 240 is not
   * itself truncated — see the note at the end.)
   *
   * The rows are siprintf'd, so the test formats the SAME format string with the SAME
   * value strings the screen can put in it, and tries every one. */
#define MARGIN_R (SCR_W - 2)
  { char row[64];
#define SET_MODE_ONE(s) s,
    static const char* const MODES[] = { PDNA_SET_BACKUP_MODES(SET_MODE_ONE) };
    for (unsigned i = 0; i < sizeof MODES / sizeof MODES[0]; i++) {
      snprintf(row, sizeof row, PDNA_SET_BACKUP_FMT, MODES[i]);
      chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
          (int)strlen(row) * SYS8_W, row); }
#define SET_YARD_ONE(s) s,
    static const char* const YARD[] = { PDNA_SET_YARD_VALUES(SET_YARD_ONE) };
    for (unsigned i = 0; i < sizeof YARD / sizeof YARD[0]; i++) {
      snprintf(row, sizeof row, PDNA_SET_YARD_FMT, YARD[i]);
      chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
          (int)strlen(row) * SYS8_W, row); }
#define SET_ART_ONE(s) s,
    static const char* const ART[] = { PDNA_SET_ART_VALUES(SET_ART_ONE) };
    for (unsigned i = 0; i < sizeof ART / sizeof ART[0]; i++) {
      snprintf(row, sizeof row, PDNA_SET_ART_FMT, ART[i]);
      chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
          (int)strlen(row) * SYS8_W, row); }
#define SET_ROM_ONE(s) s,
    static const char* const ROMV[] = { PDNA_SET_ROM_VALUES(SET_ROM_ONE) };
    for (unsigned i = 0; i < sizeof ROMV / sizeof ROMV[0]; i++) {
      snprintf(row, sizeof row, PDNA_SET_ROM_FMT, ROMV[i]);
      chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
          (int)strlen(row) * SYS8_W, row); }
    chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
        (int)strlen(PDNA_SET_ART_GO) * SYS8_W, PDNA_SET_ART_GO);
    snprintf(row, sizeof row, PDNA_SET_ART_CACHED_FMT, (unsigned long)PDNA_SET_ART_CACHED_MAXKB);
    chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
        (int)strlen(row) * SYS8_W, row); }
  chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
      (int)strlen(PDNA_SET_ROW_CLEAR) * SYS8_W, PDNA_SET_ROW_CLEAR);
  /* #234 slice 4: the undo journal's two Settings rows (pdna_main.c builds them into 32-byte row buffers: 28 columns + NUL) */
#define SET_HIST_ONE(s) s,
  { static const char* const HISTV[] = { PDNA_SET_HIST_VALUES(SET_HIST_ONE) };
    char row[64];
    for (unsigned i = 0; i < sizeof HISTV / sizeof HISTV[0]; i++) {
      snprintf(row, sizeof row, PDNA_SET_HIST_FMT, HISTV[i]);
      chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X, (int)strlen(row) * SYS8_W, row);
      chkv("settings row buffer (32 B) holds it", (int)strlen(row) + 1, 32); } }
  chk("settings row", PDNA_SET_ROW_X, MARGIN_R - PDNA_SET_ROW_X,
      (int)strlen(PDNA_SET_ROW_HCLEAR) * SYS8_W, PDNA_SET_ROW_HCLEAR);
  chkv("settings row buffer (32 B) holds it", (int)strlen(PDNA_SET_ROW_HCLEAR) + 1, 32);
  chkv("settings row buffer (32 B) holds the cached-art row",
       (int)strlen("Extract art:  999 KB cached") + 1, 32);
  chkv("settings row buffer (32 B) holds the longest backup row",
       (int)strlen("Backups:  Single (rolling)") + 1, 32);
  /* msg_wait / app_confirm lines are proportional text fitted into the 184 px dialog (see the GB write-failure panels) */
  PF(PDNA_SET_HCLEAR_TITLE, 28, 184); PF(PDNA_SET_HCLEAR_L1, 28, 184);
  PF(PDNA_SET_HSIZE_TITLE, 28, 184); PF(PDNA_SET_HSIZE_L1, 28, 184); PF(PDNA_SET_HSIZE_L2, 28, 184);
  T(PDNA_SET_FOOT, PDNA_SET_FOOT_X);
  /* and the rows must not run into the help text or the footer */
  chkv("settings last row ink",
       PDNA_SET_ROW0_Y + (PDNA_SET_ROWS - 1) * PDNA_SET_ROW_PITCH + UI_ROW_H - 1,
       PDNA_SET_HELP_Y1 - 1);
  /* The SELECTION HIGHLIGHT PANEL is a separate rectangle from the text ink checked
   * just above -- ui_panel(2, y - PDNA_SET_ROW_PANEL_YOFF, 236, h, ...) expands (per
   * ui.c's ui_panel: fills y..y+h-1) to a taller band than the glyph row it frames.
   * The last row used the SAME height as every other row until this fix, whose panel
   * bottomed out at row 125 -- two rows INTO the help text at PDNA_SET_HELP_Y1 (124).
   * This is the check that would have caught it (a `PDNA_SET_ROW_PANEL_H` for the
   * last row's height, or a shrunk PDNA_SET_ROW_LASTPANEL_H that isn't short enough,
   * regresses this the same way). */
  chkv("settings last row panel clear of help",
       PDNA_SET_ROW0_Y + (PDNA_SET_ROWS - 1) * PDNA_SET_ROW_PITCH - PDNA_SET_ROW_PANEL_YOFF
         + PDNA_SET_ROW_LASTPANEL_H - 1,
       PDNA_SET_HELP_Y1 - 1);
  chkv("settings note last ink",
       PDNA_SET_NOTE_Y + UI_FONT_CELL_H - 1, PDNA_SET_FOOTER_Y - 1);
  /* Rumble page: the help sentence and the control hints used to share y=150 as
   * "GAME RTC on. <>adj A toggle B" — one full row, which is why the hint had to drop
   * its "back". Three separate rows now. */
  chk("rumble help", PDNA_RMB_HELP_X, MARGIN_R - PDNA_RMB_HELP_X,
      (int)strlen(PDNA_RMB_HELP1) * SYS8_W, PDNA_RMB_HELP1);
  chk("rumble help", PDNA_RMB_HELP_X, MARGIN_R - PDNA_RMB_HELP_X,
      (int)strlen(PDNA_RMB_HELP2) * SYS8_W, PDNA_RMB_HELP2);
  T(PDNA_RMB_FOOT, PDNA_SET_FOOT_X);
  /* and they must not collide vertically. The cue-row count is RCUE_COUNT (rmbl.h) —
   * adding a sixth haptic cue is exactly the change that would push the list into the
   * help text, so it is read from the enum rather than typed here. */
  chkv("rumble help row 2 last ink",
       PDNA_RMB_HELP_Y2 + UI_ROW_H - 1, PDNA_SET_FOOTER_Y - 1);
  chkv("rumble cue rows last ink",
       PDNA_RMB_ROW0_Y + (PDNA_RMB_STEPPERS + RCUE_COUNT - 1) * PDNA_RMB_ROW_PITCH
         + UI_ROW_H - 1,
       PDNA_RMB_HELP_Y1 - 1);

  printf("\n== Settings > Sprites grid (E4, source/pdna_main.c) ==\n");
  /* Era cell text is PROPORTIONAL (ui_ptext), not sys8 -- see pdna_layout.h's own
   * comment on why. Every one of sprite_era.h's real SE_ERA_N names (not a re-typed
   * guess) must fit ONE column at PDNA_SETSPR_COL_PITCH, with a few px to spare for
   * the cursor highlight's own inset. */
  for (int e = 0; e < SE_ERA_N; e++) {
    const char* nm = se_era_name((SeEra)e);
    chk("sprites era cell", 0, PDNA_SETSPR_COL_PITCH - 4, pwidth(nm), nm);
  }
  /* Kind labels (se_kind_name) are sys8 in the left gutter. */
  for (int k = 0; k < SE_KIND_N; k++) {
    const char* nm = se_kind_name((SeSaveKind)k);
    chk("sprites kind label", 0, PDNA_SETSPR_LABEL_W, (int)strlen(nm) * SYS8_W, nm);
  }
  /* Column headers are this file's own short abbreviations (NOT se_place_name() --
   * "SUMMARY" alone is 56 px sys8, wider than one 40 px column). */
#define SPR_HDR_ONE(s) s,
  { static const char* const HDRS[] = { PDNA_SETSPR_PLACE_HDRS(SPR_HDR_ONE) };
    for (unsigned i = 0; i < sizeof HDRS / sizeof HDRS[0]; i++)
      chk("sprites col header", 0, PDNA_SETSPR_COL_PITCH - 4,
          (int)strlen(HDRS[i]) * SYS8_W, HDRS[i]); }
  /* 5 columns must fit the screen at all (the coarse sanity check the design asked
   * for), on top of the per-string budget checks above. */
  chkv("sprites grid: 5 columns fit the screen",
       PDNA_SETSPR_COL0_X + SE_PLACE_N * PDNA_SETSPR_COL_PITCH, SCR_W);
  T(PDNA_SETSPR_HELP1, PDNA_SET_HELP_X);
  T(PDNA_SETSPR_HELP2, PDNA_SET_HELP_X);   /* D8: the honest BANK/GBG scope note */
  T(PDNA_SETSPR_FOOT, PDNA_SET_FOOT_X);
  chkv("sprites grid last row above help",
       PDNA_SETSPR_ROW0_Y + (SE_KIND_N - 1) * PDNA_SETSPR_ROW_PITCH + UI_ROW_H - 1,
       PDNA_SETSPR_HELP_Y1 - 1);
  /* D8: the two help lines must not collide with each other or with the footer,
   * same two-line layout the Rumble page's own check already proves for itself. */
  chkv("sprites help row 1 above row 2",
       PDNA_SETSPR_HELP_Y1 + UI_ROW_H - 1, PDNA_SETSPR_HELP_Y2 - 1);
  chkv("sprites help row 2 above footer",
       PDNA_SETSPR_HELP_Y2 + UI_ROW_H - 1, PDNA_SET_FOOTER_Y - 1);

  printf("\n== day-care panel: descenders clear of the bottom border ==\n");
  /* ui_panel(x, y, w, h) fills y .. y+h-1 and frames it with m3_frame(.., y+h-1), whose
   * bottom rule lands on row y+h-2. Three ui_ptext rows at ROW0 + i*PITCH ink
   * UI_FONT_CELL_H rows each, so the last one must finish ABOVE that rule — this is the
   * check that catches the "Others are just visiting." descender shear. */
  chkv("day-care row 3 last ink row",
       PDNA_DCY_ROW0_Y + 2 * PDNA_DCY_ROW_PITCH + UI_FONT_CELL_H - 1,
       PDNA_DCY_PANEL_Y + PDNA_DCY_PANEL_H - 2 - 1);
  chkv("day-care panel bottom vs footer",
       PDNA_DCY_PANEL_Y + PDNA_DCY_PANEL_H - 1, PDNA_DCY_FOOTER_Y - 1);
  /* the single-boarder name is ui_ptext_fit'd, so it can only clip itself — but the
   * clamp still has to fit the panel */
  chkv("day-care name clamp inside the panel", PDNA_DCY_NAME_W, PDNA_DCY_TEXT_W);
  /* NOT a defect, verified on hardware-accurate pixels rather than by eye: sys8
   * glyph ink never passes column 6 of its 8 px cell (checked against libtonc's
   * sys8Glyphs), so "MOVE A grab hold=set" at x=80 — 20 columns ending exactly at
   * 240 — draws in full, its final 't' inked at x=234..238. It is pinned above
   * with the other box footers and left alone deliberately. */
  /* ==== END: popups vs the footer row ===================================== */

  /* ======================================================================== */
  /* ==== BEGIN: ROM IMAGE CHECK, the verdict band (source/pdna_romfull.c) == */
  /* ========================================================================
   * This screen's output IS a phone photo — it is what gets sent when a 12.5 MB image
   * hangs — so a clipped line here is not cosmetic, it is a lost diagnosis. Six of its
   * strings were over the 232 px field at REALISTIC values and one was caught rendering
   * as "...B checked (99.4%) b~" in mGBA, which turns "99.4% of PokeDNA's own image" into
   * "99.4% of the cartridge" — an overstatement of more than half.
   *
   * WORST CASE, NOT THE LUCKY ONE. Every substitution below is the widest value the
   * shipped code can put in that field, and each bound comes from pdna_romver.h rather
   * than from a number typed here:
   *   counts / region indices  PDNA_RV_MAX_REGIONS      (3 digits)
   *   byte counts, KiB, offsets, MB   PDNA_RV_MAX_IMAGE (10-char comma'd, 32768 KiB,
   *                                   a 7-hex-digit offset, "33.55" MB)
   *   percentage               100.0
   * Two fields have no structural clamp and are bounded by argument instead, called out
   * where they are used: the elapsed times (a scan that takes 999.9 s, a 256 KiB CRC that
   * takes 9999 ms — both an order of magnitude past anything measured) and the bus rung
   * (FCIO_NRUNGS is a single digit). */
  printf("\n== ROM IMAGE CHECK: the verdict band ==\n");
#define RVF_X PDNA_RVF_TEXT_X
#define RVF_W PDNA_RVF_TEXT_W
  { char b[96], nA[16], nB[16];
    const unsigned long MAXREG = PDNA_RV_MAX_REGIONS;
    const unsigned long MAXIMG = PDNA_RV_MAX_IMAGE;
    /* the last offset a region can START at: the smallest region the stamper may pick */
    const unsigned long OFF    = PDNA_RV_MAX_IMAGE - (1ul << PDNA_RV_MIN_RSHIFT);
    commas(nA, MAXIMG);
    commas(nB, MAXIMG);

    /* --- before the scan --------------------------------------------------- */
    /* Two shapes reach the same digit count: 256 regions of 128 KiB, and the coarsest
     * grid the stamper may emit (PDNA_RV_MAX_RSHIFT) over the largest image. */
    sprintf(b, PDNA_RVF_GEOM_FMT, nA, (int)MAXREG,
            (unsigned long)(MAXIMG / MAXREG) >> 10, 0xffffu, 9);
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_GEOM_FMT, nA, 2, (1ul << PDNA_RV_MAX_RSHIFT) >> 10, 0xffffu, 9);
    PF(b, RVF_X, RVF_W);
    /* The long legend is chosen at RUNTIME by ui_ptext_w, so IT is allowed not to fit —
     * the SHORT one is the fallback and nothing measures it at runtime, so it is the one
     * that must fit here. (A fallback that also clips leaves no legend at all.) */
    PF(PDNA_RVF_LEGEND_ALT, RVF_X, RVF_W);

    /* --- the header, rewritten when the scan ends --------------------------- */
    /* THE ONE CONFIRMED BY A RENDER. The " base only" qualifier is fused onto this line
     * on purpose: separated from the number it qualifies, the number is simply wrong. */
    sprintf(b, PDNA_RVF_COVER_FMT, nA, nB, 100ul, 0ul, PDNA_RVF_COVER_BASE);
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_COVER_FMT, nA, nB, 100ul, 0ul, "");
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_SCAN_FMT, 999ul, 9ul, 256ul, 9999ul, 9999ul);
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_SCAN2_FMT, 999ul, 9ul, 0xffffu);
    PF(b, RVF_X, RVF_W);

    /* --- row 1: every verdict, at every count maxed ------------------------- */
    sprintf(b, PDNA_RVF_V_FAULT, (int)MAXREG, (int)MAXREG, (int)MAXREG);
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_V_DESC, (int)MAXREG);           PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_V_STOPPED, (int)MAXREG, (int)MAXREG);  PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_V_NOTHING, (int)MAXREG);        PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_V_SHORT, MAXIMG >> 10, MAXIMG >> 10);  PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_V_OK_PART, (int)MAXREG, (int)MAXREG, (int)MAXREG);
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_V_OK, (int)MAXREG, (int)MAXREG); PF(b, RVF_X, RVF_W);

    /* --- row 2: the evidence ----------------------------------------------- */
    /* BOTH endings, because the ending is the diagnosis: "unstable" is the longer one and
     * it is the one that says BUS fault (re-time) rather than IMAGE fault (re-copy). */
    sprintf(b, PDNA_RVF_BAD1_FMT, (int)MAXREG, OFF, OFF / 1000000ul,
            (OFF / 10000ul) % 100ul, PDNA_RVF_BAD1_UNSTABLE);
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_BAD1_FMT, (int)MAXREG, OFF, OFF / 1000000ul,
            (OFF / 10000ul) % 100ul, PDNA_RVF_BAD1_STABLE);
    PF(b, RVF_X, RVF_W);
    PF(PDNA_RVF_DESC_NOTE,    RVF_X, RVF_W);
    PF(PDNA_RVF_NOTHING_NOTE, RVF_X, RVF_W);
    PF(PDNA_RVF_SHORT_NOTE,   RVF_X, RVF_W);
    PF(PDNA_RVF_CLEAN_NOTE,   RVF_X, RVF_W);
    /* clipped at EVERY count, not just the big ones — so check the small one too */
    sprintf(b, PDNA_RVF_RETRY_FMT, (int)MAXREG);        PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_RETRY_FMT, 1);                  PF(b, RVF_X, RVF_W);

    /* --- row 3: the remedy -------------------------------------------------- */
    PF(PDNA_RVF_FIX_OMEGA, RVF_X, RVF_W);
    PF(PDNA_RVF_FIX_OTHER, RVF_X, RVF_W);
    PF(PDNA_RVF_BACK,      RVF_X, RVF_W);

    /* --- row 4: the blind range, on every verdict ---------------------------- */
    /* This branch only fires when the zone IS the tail guard, so its KiB field is
     * PDNA_RV_TAIL_GUARD and nothing wider. */
    sprintf(b, PDNA_RVF_BLIND_TAIL, OFF, (unsigned long)(PDNA_RV_TAIL_GUARD >> 10));
    PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_BLIND_MORE, OFF, MAXIMG >> 10); PF(b, RVF_X, RVF_W);
    sprintf(b, PDNA_RVF_BLIND_ZONES, MAXIMG >> 10);     PF(b, RVF_X, RVF_W); }

  /* ...and the band's geometry, so the field the strings are measured against is the one
   * the screen actually draws with. */
  chkv("verdict band ink stays on the screen",
       PDNA_RVF_TEXT_X + PDNA_RVF_TEXT_W, UI_SCR_W);
  chkv_min("verdict band starts below the grid's bottom rule",
           PDNA_RVF_ROW1_Y, PDNA_RVF_GRID_BOT + 2);
  chkv("verdict row 1 clear of row 2", PDNA_RVF_ROW1_Y + UI_FONT_CELL_H - 1,
       PDNA_RVF_ROW2_Y - 1);
  chkv("verdict row 2 clear of row 3", PDNA_RVF_ROW2_Y + UI_FONT_CELL_H - 1,
       PDNA_RVF_ROW3_Y - 1);
  chkv("verdict row 3 clear of row 4", PDNA_RVF_ROW3_Y + UI_FONT_CELL_H - 1,
       PDNA_RVF_ROW4_Y - 1);
  chkv("verdict row 4 last ink row is on screen",
       PDNA_RVF_ROW4_Y + UI_FONT_CELL_H - 1, UI_SCR_H - 1);
  chkv("header row 1 clear of header row 2",
       PDNA_RVF_HDR_Y1 + UI_FONT_CELL_H - 1, PDNA_RVF_HDR_Y2 - 1);
  /* ==== END: ROM IMAGE CHECK ============================================== */

  /* ==== BEGIN: BALL picker =====================================================
   * The ball field used to be a 12-press toggle; it is a list of 24 px item icons now.
   * The names inside a row are table data the host cannot see and are drawn through
   * ui_ptext_fit, which clips VISIBLY with a '~' — the chrome around them is what
   * silently overruns, so the chrome is what is checked. */
  printf("\n== ball picker ==\n");
  {
    /* --- ball picker ------------------------------------------------------- */
    { char b[48];
      snprintf(b, sizeof b, PDNA_BALL_TITLE_FMT, PDNA_BALL_TITLE, 12, 12);
      T(b, 4); }                                        /* header, sys8 at x=4 */
    T(PDNA_BALL_FOOT, 4);                               /* footer, sys8 at x=4 */
    P(PDNA_BALL_NOTE, 4);                               /* note, proportional  */
    /* the row has to clear a 24 px item icon, and the last row has to stop above the
     * note — the note used to sit at 140 and cut straight through row 6's blurb. */
    chkv_min("ball row pitch clears the 24 px item icon", PDNA_BALL_ROW_H - 2, 24);
    chkv_min("ball blurb sits below the ball name",
             PDNA_BALL_DESC_DY, PDNA_BALL_NAME_DY + UI_FONT_CELL_H);
    chkv("ball blurb stays inside its row",
         PDNA_BALL_DESC_DY + UI_FONT_CELL_H - 1, PDNA_BALL_ROW_H - 2);
    chkv("last ball row stops above the note",
         PDNA_BALL_Y0 + (PDNA_BALL_VIS - 1) * PDNA_BALL_ROW_H + PDNA_BALL_ROW_H - 2,
         PDNA_BALL_NOTE_Y - 1);
    chkv("ball note stops above its rule",
         PDNA_BALL_NOTE_Y + UI_FONT_CELL_H - 1, PDNA_BALL_RULE_Y - 1);
    chkv("ball rule stops above the footer", PDNA_BALL_RULE_Y, PDNA_FILT_FOOTER_Y - 1);
    chkv_min("ball name column starts clear of the icon",
             PDNA_BALL_TEXT_X, PDNA_BALL_ICON_X + 24);
  }
  /* ==== END: BALL picker ======================================================= */

  /* ==== BEGIN: item picker's non-split line (PDNA_DESC_PLACEHOLDER budget) =====
   * PDNA_DESC_PLACEHOLDER (BACKLOG #19 / desc_gate.h) is a FIXED string, unlike the
   * item names/descriptions this file otherwise excludes as table data it can't
   * see -- so it belongs here per this file's own rule (any number that could push
   * ink off a screen lives here). Earlier revisions measured it against the ball
   * row's tw (PDNA_BALL_TEXT_X..UI_SCR_W); a review (2026-09-05) found the REAL
   * tightest budget is pdna_pick.c:1478-1481's non-split, one-line-above-the-footer
   * view instead: it draws "label  desc" through ONE ui_ptext_fit(4, 139,
   * UI_SCR_W-8, ...) SHARED between pk_item_label()'s output and the description,
   * not the description's own column the way the split view/ball row/bag give it.
   * Measured against the real item table, the widest label is a TM ("No35
   * FLAMETHROWER", 99 px) + 2 literal space glyphs (6 px), leaving
   * PDNA_PICK_DESC_LINE_BUDGET_PX = 127 px for the description half of the line --
   * real descriptions already exceed that and clip with a visible '~' (accepted,
   * pre-existing), but the placeholder must actually FIT it: a fixed string
   * clipping would be a new, avoidable regression, not an existing one. */
  printf("\n== item picker (non-split line, PDNA_DESC_PLACEHOLDER) ==\n");
  /* romhint F2: the long placeholder (159 px) cannot fit the 127-px half of "NAME  text"; the picker shows it ALONE (232 px) and the
   * ball row gives it tw = 240-36-4 = 200 px. The short art-off/no-text forms still fit the 127-px half (so a registered-ROM user
   * keeps "NAME  text"). */
  PF(PDNA_DESC_PLACEHOLDER_L1, 4, 138 - 4);      /* romhint fix2 #4: summary ability row, two explicit lines (INFO_W 138 - 4) */
  PF(PDNA_DESC_PLACEHOLDER_L2, 4, 138 - 4);
  PF(PDNA_DESC_PLACEHOLDER_L1, 0, 108);          /* item picker split panel (ptext_wrap, 108 px) wraps on spaces; each half still fits */
  PF(PDNA_DESC_PLACEHOLDER_L2, 0, 108);
  _Static_assert(sizeof(PDNA_DESC_PLACEHOLDER_L1 " " PDNA_ROM_WHERE_A) - 1 <= 28, "28-col wrap: line 1 must end at '>'");
  _Static_assert(sizeof(PDNA_ROM_WHERE_B ")") - 1 <= 28, "28-col wrap: line 2");
  PF(PDNA_DESC_PLACEHOLDER, 4, UI_SCR_W - 8);
  PF(PDNA_DESC_PLACEHOLDER, 36, UI_SCR_W - 36 - 4);
  PF(PDNA_DESC_ROMOFF,      0, PDNA_PICK_DESC_LINE_BUDGET_PX);
  PF(PDNA_DESC_NOTEXT,      0, PDNA_PICK_DESC_LINE_BUDGET_PX);
  /* ==== END: item picker's non-split line ======================================= */

  /* ==== BEGIN: #437/#438 -- the "no ROM" pointers and the first-launch ROM welcome ============
   * Every string is the shipped macro (built from PDNA_ROM_WHERE), measured in the face and slot it is drawn in. */
  printf("\n== no-ROM pointers + first-launch ROM welcome (#437/#438) ==\n");
  {
    /* dex detail portrait frame x 12..79 (68 px), ui_text 8 px/glyph: the two pointer lines are centred, not clipped */
    PF(PDNA_DEX_NOART_L1, PDNA_DEX_NOART_FX, PDNA_DEX_NOART_FW);   /* noart_line: ui_ptext, centred by measuring */
    PF(PDNA_DEX_NOART_L2, PDNA_DEX_NOART_FX, PDNA_DEX_NOART_FW);
    PF(PDNA_DEX_NOART_L3, PDNA_DEX_NOART_FX, PDNA_DEX_NOART_FW);
    PF(PDNA_DEX_NOART_L4, PDNA_DEX_NOART_FX, PDNA_DEX_NOART_FW);
    /* romhint2 #448b: the GB-only owner's five lines in the same 68-px frame, and every pointer line in the box pane's 66-px checker (#448a) */
    PF(PDNA_DEX_NOART_G3_L2, PDNA_DEX_NOART_FX, PDNA_DEX_NOART_FW);
    PF(PDNA_DEX_NOART_G3_L3, PDNA_DEX_NOART_FX, PDNA_DEX_NOART_FW);
    PF(PDNA_DEX_NOART_L1,    PDNA_BOX_NOART_FX, PDNA_BOX_NOART_FW);
    PF(PDNA_DEX_NOART_L2,    PDNA_BOX_NOART_FX, PDNA_BOX_NOART_FW);
    PF(PDNA_DEX_NOART_L3,    PDNA_BOX_NOART_FX, PDNA_BOX_NOART_FW);
    PF(PDNA_DEX_NOART_L4,    PDNA_BOX_NOART_FX, PDNA_BOX_NOART_FW);
    PF(PDNA_DEX_NOART_G3_L2, PDNA_BOX_NOART_FX, PDNA_BOX_NOART_FW);
    PF(PDNA_DEX_NOART_G3_L3, PDNA_BOX_NOART_FX, PDNA_BOX_NOART_FW);
    PF(PDNA_GBSCR_REASON_NO_ROM, 28, 184);                         /* msg_wait's line (gbmap / gbmap2 / hof / bag dialogs) */
    PF(PDNA_ITEM_NO_DESC_YET,        0, 232);   /* restricted item picker's single line (ui_ptext_fit, 232 px) */
    PF(PDNA_ITEM_NO_DESC_NOROM_GEN1, 0, 232);
    PF(PDNA_ITEM_NO_DESC_UNREAD,     0, 232);
    PF("Add a Gen-3 ROM: " PDNA_ROM_WHERE, PDNA_DCY_TEXT_X, 232 - PDNA_DCY_TEXT_X);    /* gbd_visitors_note, ui_ptext (does not clip) */
    PF("Visitors need ROM art (turn it back on)", PDNA_DCY_TEXT_X, 232 - PDNA_DCY_TEXT_X);   /* gbd_visitors_note, art-off line (P472 FX-S) */
    PF("Turn on Yard visitors in Settings", PDNA_DCY_TEXT_X, 232 - PDNA_DCY_TEXT_X);         /* gbd_visitors_note, setting-off line */
    PF("Moves need a ROM: " PDNA_ROM_WHERE, 8 + 8, 224 - 16);                          /* pdna_dc_grow_panel's no_rom line */
    /* the welcome: notice-dialog standard (panel 4..235, text x=12) */
#define ROMWEL_ONE(s) PF(s, PDNA_NOTICE_TEXT_X, PDNA_ROMWEL_W);
    PF(PDNA_ROMWEL_TITLE, PDNA_NOTICE_TEXT_X, PDNA_ROMWEL_W);
    PDNA_ROMWEL_LINES(ROMWEL_ONE)
    chk("welcome keys", PDNA_NOTICE_TEXT_X, PDNA_ROMWEL_W, (int)strlen(PDNA_ROMWEL_KEYS) * SYS8_W, PDNA_ROMWEL_KEYS);
    chkv_min("welcome: the first line clears the title (8-px row + 1)", PDNA_ROMWEL_LINE_Y0 - PDNA_ROMWEL_TITLE_Y, 9);
    chkv_min("welcome: the key line clears the last text line", PDNA_ROMWEL_KEYS_Y - (PDNA_ROMWEL_LINE_Y0 + 4 * PDNA_ROMWEL_LINE_DY), 9);
    chkv_min("welcome: the key line's 8-px glyphs end inside the panel (>= 4 px)",
             PDNA_ROMWEL_PANEL_Y + PDNA_ROMWEL_PANEL_H - (PDNA_ROMWEL_KEYS_Y + 8), 4);
    chkv("welcome: the panel stays on the 160-px screen", PDNA_ROMWEL_PANEL_Y + PDNA_ROMWEL_PANEL_H, UI_SCR_H - 1);
  }
  /* ==== END: #437/#438 ======================================================================= */

  /* ==== BEGIN: MET-LOCATION list + REGION chooser ==============================
   * Both are lists over gen3_places.c now. Place names are table data the host cannot
   * see and are ui_truncate'd (which clips with a visible '~'); what is measured here is
   * the chrome, the column budgets those truncations are handed, and the row geometry. */
  printf("\n== met-location + region pickers ==\n");
  {
    /* --- met-location list -------------------------------------------------- */
    PF(PDNA_LOC_FOOT, 4, 232);
    PF(PDNA_SPEC_FOOT, 4, 232);
    P(PDNA_LOC_EMPTY, PDNA_LOC_TEXT_X);
    /* A row is ui_truncate'd to PDNA_LOC_ROW_COLS and the header to PDNA_LOC_HDR_COLS;
     * ui_truncate only guarantees the COLUMN count, so the columns must fit the screen. */
    chkv("location row's column budget fits the screen",
         PDNA_LOC_TEXT_X + PDNA_LOC_ROW_COLS * SYS8_W, SCR_W);
    chkv("location header's column budget fits the screen",
         4 + PDNA_LOC_HDR_COLS * SYS8_W, SCR_W);
    /* The header used to spell the region, game and sort out in full — 41 columns, which
     * ui_truncate cut to "MET All regions/Emerald No. ~", losing the count AND the sort.
     * It uses short tags now, and EVERY combination is formatted and measured here, so a
     * new region or a longer tag fails the build rather than eating the count. */
    { char b[64];
#define LOC_TAG_ONE(s) s,
      static const char* const RT[] = { PDNA_LOC_RGN_TAGS(LOC_TAG_ONE) };
      static const char* const GT[] = { PDNA_LOC_GAME_TAGS(LOC_TAG_ONE) };
      static const char* const ST[] = { PDNA_LOC_SORT_TAGS(LOC_TAG_ONE) };
      for (unsigned r = 0; r < sizeof RT / sizeof RT[0]; r++)
        for (unsigned g = 0; g < sizeof GT / sizeof GT[0]; g++)
          for (unsigned t = 0; t < sizeof ST / sizeof ST[0]; t++) {
            snprintf(b, sizeof b, PDNA_LOC_HDR_FMT, RT[r], GT[g], ST[t], 217);
            chk("met header", 4, PDNA_LOC_HDR_COLS * SYS8_W, (int)strlen(b) * SYS8_W, b);
          } }
    chkv("last location row stops above the rule",
         PDNA_LOC_Y0 + (PDNA_LOC_VIS - 1) * PDNA_LOC_ROW_H + UI_ROW_H - 1,
         PDNA_LOC_RULE_Y - 1);
    chkv("location rule stops above the footer", PDNA_LOC_RULE_Y, PDNA_FILT_FOOTER_Y - 1);
    chkv_min("location row pitch holds a glyph box", PDNA_LOC_ROW_H, UI_ROW_H);
    /* The selection panel, against the next row's PANEL. Same shape as the item filter's
     * box -- one scanline of overlap, arbitrated by pdna_pick.c's ROW REPAINT RULE
     * (selected row painted last on every path, so the panel is 9 rows tall whether you
     * opened the screen onto this row or walked the cursor to it). */
    chkv("location panel overlaps the next row's PANEL by at most one scanline",
         PDNA_LOC_SEL_DY + PDNA_LOC_SEL_H - 1, PDNA_LOC_ROW_H + PDNA_LOC_SEL_DY);
    /* GAP, stated rather than faked: the item filter's twin of this check
     * (chkv_min(shared scanline, UI_ROW_H)) CANNOT be asserted here. ROW_H + SEL_DY = 7
     * and the glyph box is 8 rows, so the shared scanline IS glyph row 7 -- which sys8
     * inks for , ; g j p q y. An unselected row's wipe therefore clips the descenders of
     * the row above it. Harmless for what these screens can display (s_location[] and
     * s_nature[] are upper-case) and cheap to keep true, but list_pick is generic on
     * name_fn: giving it a mixed-case list means widening the pitch to 9 the way the
     * FILT_* lists did (costing a visible row) or dropping the border for a borderless
     * bar. Asserting the invariant here would fail today and asserting the weaker one
     * would read as coverage it is not, so it is written down instead. */

    /* --- the met filter menu (item-filter geometry, one more row) ----------- */
    T(PDNA_LFILT_TITLE, 4);
    T(PDNA_LFILT_ALL, PDNA_FILT_TEXT_X);
    { char b[48];
      /* every value the Game row can hold, formatted the way the screen formats it */
      static const char* const GAMES[] = { "All", "Ruby/Sapph", "Emerald", "FireRed/LG" };
      for (unsigned i = 0; i < sizeof GAMES / sizeof GAMES[0]; i++) {
        snprintf(b, sizeof b, PDNA_LFILT_GAME_FMT, GAMES[i]);
        chk("met filter game row", PDNA_FILT_TEXT_X, PDNA_FILT_ROW_W,
            (int)strlen(b) * SYS8_W, b);
      }
      /* a region row with the "currently selected" marker the screen appends */
      static const char* const RGNS[] = { "Hoenn", "Kanto", "Sevii Isles", "Special" };
      for (unsigned i = 0; i < sizeof RGNS / sizeof RGNS[0]; i++) {
        snprintf(b, sizeof b, "%s  <", RGNS[i]);
        chk("met filter region row", PDNA_FILT_TEXT_X, PDNA_FILT_ROW_W,
            (int)strlen(b) * SYS8_W, b);
      } }
    chkv("met filter's extra row still lands above the footer",
         PDNA_IFILT_Y0 + (PDNA_LFILT_ROWS - 1) * PDNA_IFILT_ROW_H + UI_ROW_H - 1,
         UI_FOOTER_Y - 1);

    /* --- region chooser ----------------------------------------------------- */
    T(PDNA_RGN_TITLE, 4);
    T(PDNA_RGN_FOOT, 4);
    P(PDNA_RGN_NOTE, 4);
    { char b[48];
      static const char* const RGNS[] = { "Hoenn", "Kanto", "Sevii Isles", "Special" };
      for (unsigned i = 0; i < sizeof RGNS / sizeof RGNS[0]; i++) {
        snprintf(b, sizeof b, PDNA_RGN_ROW_FMT, RGNS[i], 104);
        T(b, PDNA_RGN_TEXT_X);
      } }
    chkv("last region row stops above the note",
         PDNA_RGN_Y0 + (4 - 1) * PDNA_RGN_ROW_H + UI_ROW_H - 1, PDNA_RGN_NOTE_Y - 1);
    chkv("region note stops above its rule",
         PDNA_RGN_NOTE_Y + UI_FONT_CELL_H - 1, PDNA_RGN_RULE_Y);
    chkv("region rule stops above the footer", PDNA_RGN_RULE_Y, PDNA_FILT_FOOTER_Y - 1);

  }
  /* ==== END: MET-LOCATION list + REGION chooser ================================ */

  /* ==== BEGIN: the edit field list's new MAX PP rows ==========================
   * A move's maximum PP is derived from its PP Ups, so the field list grew a "Max PP n"
   * row per move and the summary's PP cell grew the Up count. Both are fixed strings the
   * host can measure; the geometry they live in comes from pdna_layout.h. */
  printf("\n== max-PP rows ==\n");
  {
    PF(PDNA_EDIT_FOOT, 4, 232);
    /* Labels are NOT truncated: an over-long one paints into the value column. */
    { char b[32];
      for (int n = 1; n <= 4; n++) {
        /* the same macro the FLABEL table uses, so this cannot drift from it */
        const char* lbl = (n == 1) ? PDNA_EDIT_MAXPP_LBL(1) : (n == 2) ? PDNA_EDIT_MAXPP_LBL(2)
                        : (n == 3) ? PDNA_EDIT_MAXPP_LBL(3) : PDNA_EDIT_MAXPP_LBL(4);
        chk("edit label", PDNA_EDIT_LBL_X, PDNA_EDIT_LBL_W, (int)strlen(lbl) * SYS8_W, lbl);
      }
      chk("edit label", PDNA_EDIT_LBL_X, PDNA_EDIT_LBL_W,
          (int)strlen(PDNA_EDIT_REGION_LBL) * SYS8_W, PDNA_EDIT_REGION_LBL);
      /* the max-PP value at its widest reachable state: 40 base + 3 Ups = 64 */
      snprintf(b, sizeof b, PDNA_EDIT_MAXPP_FMT, 64u, 3u);
      chk("edit max-PP value", PDNA_EDIT_VAL_X, PDNA_EDIT_VAL_COLS * SYS8_W,
          (int)strlen(b) * SYS8_W, b);
      /* the Region row's value is a region name, and the longest is "Sevii Isles" */
      chk("edit region value", PDNA_EDIT_VAL_X, PDNA_EDIT_VAL_COLS * SYS8_W,
          (int)strlen("Sevii Isles") * SYS8_W, "Sevii Isles");
      /* Contest ribbon rank rows (BACKLOG #60) — the longest labels in the whole field list. */
      { const char* rlbl[5] = { PDNA_EDIT_RIB_COOL_LBL, PDNA_EDIT_RIB_BEAUTY_LBL,
                                 PDNA_EDIT_RIB_CUTE_LBL, PDNA_EDIT_RIB_SMART_LBL,
                                 PDNA_EDIT_RIB_TOUGH_LBL };
        for (int i = 0; i < 5; i++)
          chk("edit label", PDNA_EDIT_LBL_X, PDNA_EDIT_LBL_W,
              (int)strlen(rlbl[i]) * SYS8_W, rlbl[i]);
        chk("edit ribbon value", PDNA_EDIT_VAL_X, PDNA_EDIT_VAL_COLS * SYS8_W,
            (int)strlen("Master") * SYS8_W, "Master");   /* the longest rank name */
      }
    }
    chkv("edit value column's budget fits the screen",
         PDNA_EDIT_VAL_X + PDNA_EDIT_VAL_COLS * SYS8_W, SCR_W);

    /* --- the summary's PP cell, which now carries the PP-Up count ------------ */
    { char b[32];
      snprintf(b, sizeof b, PDNA_SUM_PP_UPS_FMT, 64u, 64u, 3u);
      PF(b, PDNA_SUM_CARD_X + PDNA_SUM_PP_X_DX, PDNA_SUM_PP_W);
      snprintf(b, sizeof b, PDNA_SUM_PP_FMT, 64u, 64u);
      PF(b, PDNA_SUM_CARD_X + PDNA_SUM_PP_X_DX, PDNA_SUM_PP_W); }
    chkv("summary PP cell ends inside the card",
         PDNA_SUM_PP_X_DX + PDNA_SUM_PP_W, PDNA_SUM_CARD_W);

    /* --- the ORIGIN / MET card's new Region row ------------------------------
     * The summary card IS the editor (pdna_edit's field list is not wired up), so this
     * row is the only place a Region is reachable. Adding it pushed the OT/TID/SID tail
     * down 11 px into territory nothing was watching. */
    chk("origin card key", PDNA_SUM_CARD_X, PDNA_SUM_ORG_VAL_DX,
        (int)strlen(PDNA_SUM_ORG_REGION_LBL) * SYS8_W, PDNA_SUM_ORG_REGION_LBL);
    PF("Sevii Isles", PDNA_SUM_CARD_X + PDNA_SUM_ORG_VAL_DX,
       PDNA_SUM_ORG_RIGHT - (PDNA_SUM_CARD_X + PDNA_SUM_ORG_VAL_DX));
    chkv("origin card's value column ends inside the right margin",
         PDNA_SUM_ORG_RIGHT, SCR_W);
    chkv("origin card's last row stays above the note row",
         PDNA_SUM_ORG_LAST_Y + UI_ROW_H - 1, PDNA_SUM_NOTE_Y - 1);
  }
    PF(PDNA_DEX_FOOT, 2, 236);                                   /* B567 f2-14 */
    PF(PDNA_DEX_ENTRY_FOOT, 4, 232);                             /* B567-F5: the drawn footers, proportional */
    PF(PDNA_DEX_ENTRY_FOOT_RO, 4, 232);
    PF(PDNA_REC_SUM_FOOT, 4, 232);
    PF(PDNA_MOVE_FOOT, 4, 232);
    PF(PDNA_ITEM_FOOT, 4, 232);
    PF(PDNA_OSK_FOOT, 2, 236);                                   /* B567 f2-13 */
    PF("Name cannot be empty", 2, 236);
    PF("Too many letters", 2, 236);
    /* B567 f2-11: every met place, in all three places that show it, with no "~". */
    { char b[96]; int bad = 0;
      for (int id = 0; id < 256; id++) {
        /* The four longest UNDERWATER names fit none of the three places and are cut with "~"
         * (no wild Pokemon is met there; named in the lane report). */
        if (id == 54 || id == 69 || id == 79 || id == 204) continue;
        const char* n = pk_location_name((uint16_t)id);
        snprintf(b, sizeof b, PDNA_SUM_MET_FMT, 100u, n);
        if (pwidth(b) > PDNA_SUM_INFO_W) snprintf(b, sizeof b, PDNA_SUM_MET_SHORT_FMT, 100u, n);
        if (pwidth(b) > PDNA_SUM_INFO_W) { printf("  info met line too wide: %d %s (%d)\n", id, b, pwidth(b)); bad++; }
        snprintf(b, sizeof b, PDNA_SUM_HATCH_FMT, n);
        if (pwidth(b) > PDNA_SUM_INFO_W) snprintf(b, sizeof b, PDNA_SUM_HATCH_SHORT_FMT, n);
        if (pwidth(b) > PDNA_SUM_INFO_W) { printf("  info hatched line too wide: %d %s (%d)\n", id, b, pwidth(b)); bad++; }
        if (pwidth(n) > PDNA_SUM_ORG_RIGHT - (PDNA_SUM_CARD_X + PDNA_SUM_ORG_NX_MIN)) {
          printf("  origin Loc too wide: %d %s (%d)\n", id, n, pwidth(n)); bad++; }
      }
      chkv("every met place fits its three places (failures)", bad, 0);
    }
  /* ==== END: the edit field list's new MAX PP rows ============================= */

  printf("\n== party screen: retail layout (app_party_overlay, #2026-08-19) ==\n");
  /* One big slot-1 box (name/level/gender/HP stacked one-per-line) plus five 142x24
   * list rows (name+HP bar on top, level+gender+HP numbers below) — see the block
   * comment above PDNA_PTY_BOX_X in pdna_layout.h for why the box is NOT the row
   * layout scaled down. Every check below reads the SAME constants party_draw_slot_fg
   * draws with (source/pdna_main.c). */
  {
    /* Every field this screen draws goes through ui_ptext_shadow/ui_ptext_fit_shadow
     * (source/ui.c) — the PROPORTIONAL 5x7 face, not sys8 — so every check below is
     * PF()/pwidth(), never T(). */
    PF(PDNA_PTY_MSG_CHOOSE, PDNA_PTY_MSG_X + PDNA_PTY_MSG_PAD, PDNA_PTY_MSG_W_BUDGET);
    PF(PDNA_PTY_MSG_PLACE,  PDNA_PTY_MSG_X + PDNA_PTY_MSG_PAD, PDNA_PTY_MSG_W_BUDGET);
    chkv("message box ends above the screen bottom",
         PDNA_PTY_MSG_Y + PDNA_PTY_MSG_H, UI_SCR_H);
    /* CANCEL button: reuses the shared PDNA_LBL_CANCEL, but against THIS screen's own
     * geometry — a new check even though the string itself is tested elsewhere. */
    PF(PDNA_LBL_CANCEL, PDNA_PTY_CANCEL_X + PDNA_PTY_MSG_PAD, PDNA_PTY_CANCEL_W_BUDGET);
    chkv("CANCEL button ends above the screen bottom",
         PDNA_PTY_CANCEL_Y + PDNA_PTY_CANCEL_H, UI_SCR_H);
    chkv("CANCEL button stays right of the message box",
         PDNA_PTY_MSG_X + PDNA_PTY_MSG_W, PDNA_PTY_CANCEL_X);
    chkv("CANCEL button ends on-screen",
         PDNA_PTY_CANCEL_X + PDNA_PTY_CANCEL_W, SCR_W);

    /* Row template (slots 2-6): name is fit-clamped to PDNA_PTY_NAME_W; level, the "HP"
     * label and the HP numbers are drawn UNCLAMPED (ui_ptext_shadow, not _fit_), so each
     * is measured at its worst case against the gap it actually has to clear.
     *
     * SALAMENCE/METAGROSS/etc used to clip here via ui_ptext_fit's own '~' marker
     * (2026-08-19 mechanical-fix pass), and that pass's "fix" (UI_PTEXT_TIGHT_DELTA=2,
     * tight kerning for the row name) was WORSE than the clip it replaced: it made
     * adjacent glyphs' ink genuinely overlap, turning "SALAMENCE"/"METAGROSS"/
     * "TYRANITAR" into unreadable smears — see
     * docs/analysis-2026-08-19-party/verify-2026-08-20-zoom.png, and
     * UI_PTEXT_TIGHT_DELTA's own comment in ui_font.h for exactly why delta=2 overlaps
     * and delta=1 does not (checked against all 96 glyphs' ink bitmaps, not just the
     * capitals). #2026-08-20 reverted party_draw_name_level's row branch to the DEFAULT
     * proportional face (no kerning at all) and widened PDNA_PTY_NAME_W to its true
     * measured maximum (49px) instead — safe, but it meant every real 9-glyph species
     * name (52-54px default) still clipped to e.g. "SALAMEN~", because 49px was never
     * wide enough for the default face's advance and there is no more room to widen it
     * (see PDNA_PTY_NAME_W's own comment in pdna_layout.h for why 51px is the true
     * geometric ceiling between the fixed name origin and the retail-measured HP label).
     *
     * #2026-08-21: now that delta=1 is proven to never overlap (the guard right below),
     * the row joins the box on the TIGHT face (ui_ptext_fit_shadow_tight,
     * source/pdna_main.c) instead of chasing a wider column that does not exist. A
     * complete name beats a clipped one, and every real 9-glyph species name fits at
     * delta=1 with real slack to spare — the checks below prove that with >=1px slack
     * required, then separately prove the residual: a genuine 10-glyph name still does
     * not fit even at delta=1 and is expected, by design, to clip by roughly a pixel —
     * that gap needs a narrower party typeface (a separate job), not more kerning
     * (delta stays capped at 1) or a moved column. */
    chkv("UI_PTEXT_TIGHT_DELTA never exceeds 1 (glyphs may touch, ink must never overlap)",
         UI_PTEXT_TIGHT_DELTA, 1);
#define PWT(s) pwidth_tight(s)
    /* The mathematical worst case for a 9-glyph name: nine of the font's widest letter
     * (6px default / 5px tight — every uppercase letter except 'I', which is narrower).
     * Synthetic on purpose, not a lucky real name — proves the >=1px-slack claim below
     * holds even at the font's own ceiling, not just for names that happen to contain a
     * narrow glyph. Non-vacuity: shrinking PDNA_PTY_NAME_W by 5px (to 44) turns this red
     * (45px tight name, 43px slack-adjusted limit) — checked by hand for this pass. */
    chkv("row name (synthetic 9-char all-widest-glyph, tight) clears its column with slack",
         PWT("AAAAAAAAA"), PDNA_PTY_NAME_W - 1);
    /* The real 9-glyph species names that motivated this whole investigation — including
     * the three that actually sit in this save's own party rows (SALAMENCE/METAGROSS/
     * DRAGONITE; see docs/analysis-2026-08-19-party/MEASUREMENTS.md). Every one now FITS
     * with real slack at delta=1 (43-45px tight against the 49px budget), rendering the
     * full name instead of "SALAMEN~"/"METAGRO~"/"DRAGONI~". */
    chkv("row name (SALAMENCE, tight) clears its column with slack",
         PWT("SALAMENCE"), PDNA_PTY_NAME_W - 1);
    chkv("row name (METAGROSS, tight) clears its column with slack",
         PWT("METAGROSS"), PDNA_PTY_NAME_W - 1);
    chkv("row name (NIDOQUEEN, tight) clears its column with slack",
         PWT("NIDOQUEEN"), PDNA_PTY_NAME_W - 1);
    chkv("row name (DRAGONITE, tight) clears its column with slack",
         PWT("DRAGONITE"), PDNA_PTY_NAME_W - 1);
    /* KNOWN LIMITATION, recorded on purpose rather than silently fixed or forgotten: a
     * genuine 10-glyph name does not fit this column even at delta=1. BELLSPROUT (no
     * narrow glyphs, the same 50px tight as the font's own worst-case 10-char string)
     * clips by 1px — chkv_min (must EXCEED, not fit) so that if PDNA_PTY_NAME_W or the
     * tight delta ever changes enough to fit it for real, this assertion goes red and
     * forces this comment to be revisited rather than quietly going stale. Retail fits a
     * true 10-character name here only because its own font is narrower per glyph than
     * PokeDNA's; closing this last ~1px needs a narrower party typeface, a separate job
     * from this pass — NOT a higher tight delta (capped at 1, see ui_font.h) or a moved
     * column (PDNA_PTY_NAME_DX/W are unchanged by this pass). */
    chkv_min("row name (BELLSPROUT, tight) exceeds its column and clips safely (no overlap)",
             PWT("BELLSPROUT"), PDNA_PTY_NAME_W + 1);
    chkv_min("row name (synthetic worst-case 10-char nickname, tight) exceeds its column",
             PWT("WWWWWWWWWW"), PDNA_PTY_NAME_W + 1);
    /* Not every 10-glyph string clips, though — worth recording honestly rather than
     * letting the BELLSPROUT case above read as "all 10-char names clip". WEEPINBELL
     * (also a real Gen-3 species name) contains a narrow 'I' that saves 2px versus an
     * all-wide-letter name of the same length, landing it at exactly 48px tight — 1px of
     * real slack inside the 49px budget, so it renders in full. */
    chkv("row name (WEEPINBELL, tight) — a 10-char name that happens to fit anyway",
         PWT("WEEPINBELL"), PDNA_PTY_NAME_W - 1);
#undef PWT
    { char b[16];
      sprintf(b, PDNA_PTY_LVL_FMT, 100u);                 /* "Lv100": worst-case level */
      PF(b, PDNA_PTY_ROW_X + PDNA_PTY_NAME_DX, PDNA_PTY_GEND_DX - PDNA_PTY_NAME_DX);
      sprintf(b, PDNA_PTY_HP_NUM_FMT, 714u, 714u);        /* worst REAL Gen-3 HP (Blissey,
                                                           * Lv100, max IV/EV) — "999/999"
                                                           * cannot occur but is the same
                                                           * digit count, so this is not a
                                                           * narrower case, just the honest one */
      PF(b, PDNA_PTY_ROW_X + PDNA_PTY_HP_NUM_DX, PDNA_PTY_HP_NUM_W); }
    PF("HP", PDNA_PTY_ROW_X + PDNA_PTY_HP_LBL_DX, PDNA_PTY_HP_BAR_DX - PDNA_PTY_HP_LBL_DX);
    chkv("row HP bar ends inside the row",
         PDNA_PTY_HP_BAR_DX + PDNA_PTY_HP_BAR_W, PDNA_PTY_ROW_W);
    chkv("row HP numbers end inside the row",
         PDNA_PTY_HP_NUM_DX + PDNA_PTY_HP_NUM_W, PDNA_PTY_ROW_W);
    /* >=2px of clear gap before the "HP" label's own ink (not just <=0, i.e. not just
     * "does not touch") — the margin PDNA_PTY_NAME_W's own comment in pdna_layout.h
     * derives its 49px value from. Mutation-checked by hand: bumping PDNA_PTY_NAME_W to
     * 50 (1px gap) turns this red. */
    chkv("row name column clears the HP label by >=2px",
         PDNA_PTY_NAME_DX + PDNA_PTY_NAME_W + 2, PDNA_PTY_HP_LBL_DX);
    chkv("row bottom stays on-screen (slot 6, the last row)",
         PDNA_PTY_ROW_Y0 + 5 * PDNA_PTY_ROW_H, PDNA_PTY_MSG_Y);

    /* TEST GAP CLOSED (2026-08-19 mechanical-fix pass): NOTHING here used to check a
     * text column against the ICON rect it sits beside — grep for MON_ICON_W or
     * *_ICON_DX over this file returned nothing before this block. That is exactly the
     * gap that let MUST-FIX 1 ship: PDNA_PTY_NAME_DX=3 put the row name column 18px on
     * top of its own icon, and nothing here would have gone red.
     *
     * VERIFIED this actually catches it: with PDNA_PTY_NAME_DX temporarily set back to
     * its old (wrong) value of 3, PDNA_PTY_ROW_ICON_DX + MON_ICON_W (22) is no longer
     * <= PDNA_PTY_NAME_DX (3) — the very check below — and turns red, mutated and
     * re-run by hand for this pass. Restored to 23 (the fix) before committing. */
    chkv("row name column clears the icon (MUST-FIX 1's own regression test)",
         PDNA_PTY_ROW_ICON_DX + MON_ICON_W, PDNA_PTY_NAME_DX);
    /* Box: NOT a zero-tolerance clearance like the row above. Retail's OWN box has this
     * same kind of small RECT overlap by MEASURED design (MEASUREMENTS.md's box
     * section: icon x≈5..35, name x≈32..83 — a 3px overlap that was never flagged as
     * wrong, unlike the row's name origin) — a real Gen-3 icon's opaque silhouette does
     * not fill its whole 32x32 bounding rect, so a few pixels of RECT overlap is not
     * necessarily a visible collision (confirmed directly: Tyranitar's own icon has no
     * opaque pixel in the overlapping columns at y=33, docs/analysis-2026-08-19-party/
     * new-party-idle-f00.png).
     *
     * #2026-08-20: CLOSED to retail's exact 3px. The 2026-08-19 pass left this at 5px
     * (2 more than retail) because tightening PDNA_PTY_BOX_NAME_DX to zero-overlap would
     * have shrunk the field below "TYRANITAR"'s own 52px width at the DEFAULT font
     * advance, where it fit with 0px of slack. Tight-spacing (see PWT() above) renders
     * the same string at 34px, so PDNA_PTY_BOX_NAME_DX moved 15->17 (pdna_layout.h) —
     * matching retail's 3px exactly — with 17px of slack to spare, not 0. Asserted exact,
     * not merely bounded, now that it is the measured value rather than a compromise. */
    chkv("box name column's icon-rect overlap matches retail's measured 3px (<=)",
         (PDNA_PTY_BOX_ICON_DX + MON_ICON_W) - PDNA_PTY_BOX_NAME_DX, 3);
    chkv_min("box name column's icon-rect overlap matches retail's measured 3px (>=)",
             (PDNA_PTY_BOX_ICON_DX + MON_ICON_W) - PDNA_PTY_BOX_NAME_DX, 3);
    /* "+ Add here" (the PLACE-mode empty-slot affordance, party_draw_slot_fg) is drawn
     * with plain ui_ptext — UNCLAMPED, unlike every other string on this screen — and
     * nothing measured it. It only ever lands on a ROW (a party carry can only ever
     * leave the box, slot 0, occupied — see app_party_overlay's addslot comment), and
     * an add-slot row draws NOTHING else (no icon, no HP fields), so the tighter
     * PDNA_PTY_NAME_W budget the occupied-row template above uses does not apply to it
     * — its real ceiling is the row's own right edge. */
    PF("+ Add here", PDNA_PTY_ROW_X + PDNA_PTY_NAME_DX, PDNA_PTY_ROW_W - PDNA_PTY_NAME_DX);

    /* Slot-1 box: same fields, but ONE per line (four stacked rows) — the box is only
     * 71 px wide, so its own HP bar is narrower than a row's (PDNA_PTY_BOX_HP_BAR_W).
     *
     * The box name is the ONE place left that draws through ui_ptext_fit_shadow_tight
     * (party_draw_name_level, source/pdna_main.c — the row branch reverted to the
     * default face above; only the box branch still uses tight). So it is measured with
     * pwidth_tight/PWT here, not the default-face PF/pwidth, using
     * UI_PTEXT_TIGHT_DELTA=1 (capped — see ui_font.h): "TYRANITAR" renders 43px at
     * delta=1 (was wrongly reported as 34px when this comment was written against the
     * illegible delta=2 build; 43 is the real, checked number), 9px of genuine slack
     * inside the 52px budget. Every glyph pair in the font is proven to touch-at-worst,
     * never overlap, at delta=1 (see ui_font.h's own 96-glyph check). */
#define PWT(s) pwidth_tight(s)
    chk("ptext_fit_tight", PDNA_PTY_BOX_X + PDNA_PTY_BOX_NAME_DX, PDNA_PTY_BOX_NAME_W,
        PWT("TYRANITAR"), "TYRANITAR");
    /* BELLSPROUT/the synthetic 10-char case below are the tightest fits in the box (2px
     * slack at delta=1) — mutation-checked by hand: setting UI_PTEXT_TIGHT_DELTA back to
     * 2 turns every chkv in this box block red (each PWT() value shrinks further below
     * budget, which chkv's <= comparison still passes... except that delta=2 is exactly
     * the illegible-overlap bug this file's own UI_PTEXT_TIGHT_DELTA<=1 check (above,
     * in the row block) catches first — that is the actual regression guard, not these
     * per-name slack numbers, which stay numerically "green" either way since a smaller
     * delta only ever shrinks PWT()'s output. */
    chkv("box name (BELLSPROUT, tight) clears its column with slack",
         PWT("BELLSPROUT"), PDNA_PTY_BOX_NAME_W - 1);
    chkv("box name (NIDOQUEEN, tight) clears its column with slack",
         PWT("NIDOQUEEN"), PDNA_PTY_BOX_NAME_W - 1);
    chkv("box name (SALAMENCE, tight) clears its column with slack",
         PWT("SALAMENCE"), PDNA_PTY_BOX_NAME_W - 1);
    chkv("box name (METAGROSS, tight) clears its column with slack",
         PWT("METAGROSS"), PDNA_PTY_BOX_NAME_W - 1);
    chkv("box name (synthetic worst-case 10-char nickname, tight) clears its column",
         PWT("WWWWWWWWWW"), PDNA_PTY_BOX_NAME_W - 1);
    { char b[16];
      sprintf(b, PDNA_PTY_LVL_FMT, 100u);
      PF(b, PDNA_PTY_BOX_X + PDNA_PTY_BOX_NAME_DX, PDNA_PTY_BOX_GEND_DX - PDNA_PTY_BOX_NAME_DX);
      sprintf(b, PDNA_PTY_HP_NUM_FMT, 714u, 714u);
      PF(b, PDNA_PTY_BOX_X + PDNA_PTY_BOX_HP_NUM_DX, PDNA_PTY_BOX_HP_NUM_W); }
    PF("HP", PDNA_PTY_BOX_X + PDNA_PTY_BOX_HP_LBL_DX,
       PDNA_PTY_BOX_HP_BAR_DX - PDNA_PTY_BOX_HP_LBL_DX);
    chkv("box HP bar ends inside the box",
         PDNA_PTY_BOX_HP_BAR_DX + PDNA_PTY_BOX_HP_BAR_W, PDNA_PTY_BOX_W);
    chkv("box HP numbers end inside the box",
         PDNA_PTY_BOX_HP_NUM_DX + PDNA_PTY_BOX_HP_NUM_W, PDNA_PTY_BOX_W);
    chkv("box gender glyph stays inside the box (9 px glyph)",
         PDNA_PTY_BOX_GEND_DX + 9, PDNA_PTY_BOX_W);
    chkv("box's last text line stays inside the box (7 px glyph row)",
         PDNA_PTY_BOX_HP_NUM_DY + 7, PDNA_PTY_BOX_H);
#undef PWT
  }

  printf("\n== PC-box party PANEL: retail-measured rebuild (#2026-08-20) ==\n");
  /* The only fixed string this panel draws is CANCEL (party_strip_overlay's
   * pcp_draw_cancel, source/pdna_box.c) -- reuses the shared PDNA_LBL_CANCEL, but at a
   * NEW geometry (the pill snug in the panel's own bottom-right corner), so per this
   * file's own convention this is a new check even though the string itself is tested
   * elsewhere (the standalone party-overlay's own CANCEL, above). Drawn with
   * ui_ptext_tight (delta=1) directly against the pill's 1px-bordered interior width,
   * with zero extra padding -- CANCEL must fit EXACTLY, not just under a budget with
   * slack, or the pill was sized wrong. */
  {
#define PWT(s) pwidth_tight(s)
    int interior = (PDNA_PCP_CANCEL_X1 - PDNA_PCP_CANCEL_X0 + 1) - 2;   /* 1px border/side */
    chkv("PDNA_PCP_CANCEL_W_BUDGET matches the pill's own 1px-bordered interior",
         PDNA_PCP_CANCEL_W_BUDGET, interior);
    chkv_min("PDNA_PCP_CANCEL_W_BUDGET matches the pill's own 1px-bordered interior",
             PDNA_PCP_CANCEL_W_BUDGET, interior);
    chkv("CANCEL (tight) fills the pill's interior exactly, no overflow",
         PWT(PDNA_LBL_CANCEL), PDNA_PCP_CANCEL_W_BUDGET);
#undef PWT
  }
  /* Geometry sanity: every element this rebuild introduced stays on the 240x160 native
   * screen and inside the panel's own outer bevel -- a wrong sign on any offset added
   * during the rebuild would silently draw off-screen or outside the panel, which no
   * build-time check previously existed to catch (this whole panel was un-pinned). */
  chkv("panel's own outer bbox stays on-screen (x)",
       PDNA_PCP_PANEL_X1 + 1, SCR_W);
  chkv("panel's own outer bbox stays on-screen (y)",
       PDNA_PCP_PANEL_Y1 + 1, UI_SCR_H);
  chkv("slot 1 (offset tile) stays inside the panel's left inner fill",
       PDNA_PCP_FILL_X0, PDNA_PCP_S1_X0);
  chkv("column's right edge stays inside the panel's right inner fill",
       PDNA_PCP_COL_X1, PDNA_PCP_FILL_X1);
  chkv("slot 1 is vertically centred on the column (matches tile #3, the middle one)",
       PDNA_PCP_S1_Y0, PDNA_PCP_COL_Y0 + 2 * PDNA_PCP_SLOT_H);
  chkv_min("slot 1 is vertically centred on the column (matches tile #3, the middle one)",
           PDNA_PCP_S1_Y0, PDNA_PCP_COL_Y0 + 2 * PDNA_PCP_SLOT_H);
  chkv("the 5th (last) column tile stays inside the panel's fill",
       PDNA_PCP_COL_Y0 + 4 * PDNA_PCP_SLOT_H + PDNA_PCP_SLOT_VISH - 1, PDNA_PCP_FILL_Y1);
  chkv("CANCEL pill stays inside the panel's outer bbox (x)",
       PDNA_PCP_CANCEL_X1, PDNA_PCP_PANEL_X1);
  chkv("CANCEL pill stays inside the panel's outer bbox (y)",
       PDNA_PCP_CANCEL_Y1, PDNA_PCP_PANEL_Y1);
  chkv("CANCEL pill sits below the column's last tile (no overlap)",
       PDNA_PCP_COL_Y0 + 4 * PDNA_PCP_SLOT_H + PDNA_PCP_SLOT_VISH - 1, PDNA_PCP_CANCEL_Y0);

  /* SHOULD-FIX 6 (2026-08-20 review): party_strip_overlay's own footer replaces the
   * box's own (partially-overpainted, garbled) footer string with this one, drawn at
   * PDNA_PCP_OCCLUDE_X1 + 2 — the ONLY screen space free of both the panel's own
   * bevel (which covers the footer row for PDNA_PCP_OCCLUDE_X0..X1) and the left PKMN
   * DATA panel. Budget is the real free width to the screen's right edge, not a
   * guess. */
  PF(PDNA_LBL_PCP_FOOTER, PDNA_PCP_OCCLUDE_X1 + 2, SCR_W - (PDNA_PCP_OCCLUDE_X1 + 2));
  /* B567 f1-8: the pane's word for the CANCEL stop, sys8 at x 16 over the 56 px that "(empty)" takes. */
  chkv("pane Cancel stays inside the cleared word box", (int)strlen(PDNA_PANE_CANCEL) * SYS8_W, 56);

  printf("\n== Type chip abbreviations (BACKLOG #80) ==\n");
  /* All 18 Pokémon types must fit in the 28px type chip (w-4) budget with the tight
   * face. The brief provides abbreviated names for the 7 types that overflow even
   * the tight face. This test verifies that ALL 18 names (original + abbreviated)
   * fit the 28px budget when measured with ui_ptext_w_tight. */
  {
#define PWT(s) pwidth_tight(s)
#define TYPE_CHIP_MAXW 28
    /* All 18 type names with their abbreviations (NULL = no abbreviation needed) */
    static const struct {
      const char* full;
      const char* abbrev;
    } types[18] = {
      {"NORMAL",    "NORML"},    /* 0 */
      {"FIGHTING",  "FIGHT"},    /* 1 */
      {"FLYING",    NULL},       /* 2 */
      {"POISON",    NULL},       /* 3 */
      {"GROUND",    "GRND"},     /* 4 */
      {"ROCK",      NULL},       /* 5 */
      {"BUG",       NULL},       /* 6 */
      {"GHOST",     NULL},       /* 7 */
      {"STEEL",     NULL},       /* 8 */
      {"MYSTERY",   "MYST"},     /* 9 */
      {"FIRE",      NULL},       /* 10 */
      {"WATER",     NULL},       /* 11 */
      {"GRASS",     NULL},       /* 12 */
      {"ELECTRIC",  "ELECT"},    /* 13 */
      {"PSYCHIC",   "PSYCH"},    /* 14 */
      {"ICE",       NULL},       /* 15 */
      {"DRAGON",    "DRAGN"},    /* 16 */
      {"DARK",      NULL}        /* 17 */
    };

    for (int i = 0; i < 18; i++) {
      int full_w = PWT(types[i].full);
      int abbrev_w = types[i].abbrev ? PWT(types[i].abbrev) : full_w;
      int used_w = abbrev_w < full_w ? abbrev_w : full_w;
      char msg[128];
      sprintf(msg, "type %2d %-9s", i, types[i].full);
      chkv(msg, used_w, TYPE_CHIP_MAXW);
      printf("  %s: full=%2dpx abbrev=%s (%2dpx) used=%2dpx\n",
             types[i].full,
             full_w,
             types[i].abbrev ? types[i].abbrev : "(none)",
             types[i].abbrev ? abbrev_w : 0,
             used_w);
    }
#undef TYPE_CHIP_MAXW
#undef PWT
  }

  printf("\n== Gen-1/2 Fly destinations (#90, source/pdna_gbfly.c) ==\n");
  /* Both footer lines + the spn legend + all three badge-line variants, all drawn at
   * x=4 with ui_text (sys8, 8 px/glyph) -- the SAME macros pdna_gbfly.c draws, from
   * pdna_gbfly.h, so a re-typed literal here can never drift from the real string. */
  T(PDNA_GBFLY_SPN_LEGEND, 4);
  T(PDNA_GBFLY_BADGE_OK, 4);
  T(PDNA_GBFLY_NO_THUNDER, 4);
  T(PDNA_GBFLY_NO_STORM, 4);
  T("read-only (Omega)  B back", 4);
  T("ROM hack: locked  B back", 4);
  T("view-only  B back", 4);  /* D4: START's mark-all footer hint. PDNA_GBFLY_HINT_EDIT is the compile-time pick
   * between the two forms below (its own sizeof check in pdna_gbfly.h) -- assert the
   * SHORT form is what actually gets drawn (32 > 29 cols, over budget) and that the
   * LONG form genuinely fails T()'s own check, so a future edit that shrinks it back
   * under budget is a visible test change, not a silent flip. */
  T(PDNA_GBFLY_HINT_EDIT, 4);
  T(PDNA_GBFLY_HINT_EDIT_SHORT, 4);
  checks++;
  { int w = (int)strlen(PDNA_GBFLY_HINT_EDIT_LONG) * SYS8_W;
    int ok = (w > SCR_W - 4);   /* expected to be OVER budget */
    if (!ok) fails++;
    printf("  %-4s %-46.46s          w=%-4d budget=%-4d %s\n",
           ok ? "ok" : "FAIL", PDNA_GBFLY_HINT_EDIT_LONG, w, SCR_W - 4,
           "(long form expected over-budget)"); }
  /* D4: the mark-all confirm + result panel text -- app_confirm's own fit rules
   * (same ptext_fit/ptext_wrap split documented below for the Gen-2 Clock screen). */
  T("Mark all towns visited?", 4);
  T("Skips story order.", 4);
  T("Spawn-only rows untouched.", 4);

  printf("\n== BACKLOG #86/#108: the Gen-2 Clock screen (source/pdna_gbclock.c) ==\n");
  /* Confirm titles go through app_confirm's own ui_ptext_fit(28, 54, 184, ...) (one
   * line, clipped); L1 bodies go through ui_ptext_wrap(28, 74, 184, ROW_H+2, 2, ...)
   * (wrapped, up to 2 lines) -- same split as the S5-C reconcile checks above. */
  PF(PDNA_GBCLOCK_SHIFT_KEYS, 4, 232);   /* the stepper legend of both clock screens */
  PF(PDNA_GBCLOCK_CONFIRM_RESET_TITLE, 28, 184);
  PF(PDNA_GBCLOCK_CONFIRM_CLEAR_TITLE, 28, 184);
  PF(PDNA_GBCLOCK_CONFIRM_SHIFT_TITLE, 28, 184);
  T(PDNA_GBCLOCK_NOCLOCK_L1, 6);   /* BACKLOG #348: drawn by ui_text (sys8) at x=6, not the proportional face -- was checked with PF and so passed at 30 glyphs / 246 px */
  checks++;
  { int ln = wrap_lines(PDNA_GBCLOCK_CONFIRM_RESET_L1, 184);
    int ok = (ln <= 2);
    if (!ok) fails++;
    printf("  %-4s %-46.46s          lines=%-4d limit=%-4d %s\n",
           ok ? "ok" : "FAIL", PDNA_GBCLOCK_CONFIRM_RESET_L1, ln, 2, "ptext_wrap"); }
  checks++;
  { int ln = wrap_lines(PDNA_GBCLOCK_CONFIRM_CLEAR_L1, 184);
    int ok = (ln <= 2);
    if (!ok) fails++;
    printf("  %-4s %-46.46s          lines=%-4d limit=%-4d %s\n",
           ok ? "ok" : "FAIL", PDNA_GBCLOCK_CONFIRM_CLEAR_L1, ln, 2, "ptext_wrap"); }
  checks++;
  { int ln = wrap_lines(PDNA_GBCLOCK_CONFIRM_CLEAR_SAVE_L1, 184);
    int ok = (ln <= 2);
    if (!ok) fails++;
    printf("  %-4s %-46.46s          lines=%-4d limit=%-4d %s\n",
           ok ? "ok" : "FAIL", PDNA_GBCLOCK_CONFIRM_CLEAR_SAVE_L1, ln, 2, "ptext_wrap"); }
  /* The three row labels are drawn with tonc's fixed sys8 face (ui_text), not the
   * proportional face -- T() (this file's own fixed-width checker) at x=6, the same
   * column pdna_mirage()'s own party rows use (source/pdna_main.c). */
  T(PDNA_GBCLOCK_ROW_RESET, 6);
  T(PDNA_GBCLOCK_ROW_SHIFT, 6);
  T(PDNA_GBCLOCK_ROW_CLEAR, 6);
  T(PDNA_GBCLOCK_TITLE, 4);
  /* b161: the read-only UI paths now draw app_readonly_why() / app_gb_readonly_why()
   * instead of hardcoded literals. Check every possible return value fits x=6 sys8
   * (Gen-3's two strings, plus GB view-only sessions). The Gen-3 "SAVE CLOCK / RTC"
   * clock screen (pdna_main.c ~7102) now uses app_readonly_why(); trainer card /
   * bag / pack / Hall of Fame each have snd_deny() + msg_wait() refusals; footer
   * legends use app_gb_readonly_footer(). */
  T("Needs EZ-Flash Omega.", 6);
  T(PDNA_ROMHACK_WHY, 6);
  T(PDNA_GB_VIEWONLY_WHY, 6);
  /* review-zs F1: the "game loads the damaged copy" read-only wording. pdna_fly.c's s_msg / map_dialog draw the why line with
   * sys8 at x=20 inside a panel that ends at x=228 (<= 25 columns: a 28-column wording lost its final '.' off the edge on
   * the first mGBA frame); the footer is drawn by pdna_fly.c at x=4. msg_wait's own proportional (28, 184) clamp holds the
   * open-time dialog lines. */
  { const char* w = "Game loads damaged copy.";            /* panel right edge x=228 -> 208 px from x=20 */
    chk("text", 20, 208, (int)strlen(w) * SYS8_W, w); }
  chk("text", 20, 208, (int)strlen(PDNA_GBMAP_VIEWONLY_WHY) * SYS8_W, PDNA_GBMAP_VIEWONLY_WHY);   /* P472-W5A F1 */
  T("damaged save: locked  B back", 4);
  /* #363: the OURS-rejected wording (this copy fails the game's test, the other passes) */
  { const char* w = "Game loads other copy.";
    chk("text", 20, 208, (int)strlen(w) * SYS8_W, w); }
  { const char* w = "Neither copy loads.";                /* P470 fix3: ours rejected and the other copy fails too (19 chars = 152 px of 208) */
    chk("text", 20, 208, (int)strlen(w) * SYS8_W, w); }
  T("mismatch: locked  B back", 4);
  PF("SAVE MISMATCH", 28, 184);
  PF("The game loads the other copy.", 28, 184);
  PF("Neither copy loads in game.", 20, 200);        /* the wider budget the other dialogs use (x=20) */
  PF("Neither copy loads in game.", 28, 184);        /* P470 fix2: ours rejected and the other copy fails too */
  PF("This copy shown, read-only.", 28, 184);
  PF("Game loads the damaged copy.", 28, 184);
  PF("Intact copy shown, read-only.", 28, 184);
  PF("Newer copy damaged (old bug?)", 28, 184);
  PF("Opened the intact copy.", 28, 184);
  /* P470 LOCK: the parity / tie reasons (why lines at x=20 inside the 208 px panel, footers at x=4, dialogs at (28, 184)),
   * the shared cart_writable() macro and the two-line Omega DE pair fuse_write_screen keeps. */
  { const char* const w[] = { PDNA_PARITY_WHY, PDNA_TIE_WHY };
    for (int i = 0; i < 2; i++) chk("text", 20, 208, (int)strlen(w[i]) * SYS8_W, w[i]); }
  T(PDNA_PARITY_FOOT, 4);
  T(PDNA_TIE_FOOT, 4);
  T(PDNA_OMEGA_NEEDS_WHY, 6);
  PF(PDNA_PARITY_TITLE, 28, 184); PF(PDNA_PARITY_L1, 28, 184); PF(PDNA_PARITY_L2, 28, 184);
  PF(PDNA_TIE_TITLE, 28, 184);    PF(PDNA_TIE_L1, 28, 184);    PF(PDNA_TIE_L2, 28, 184);
  PF(PDNA_OMEGA_NEEDS_DE, 28, 184); PF(PDNA_OMEGA_EVERDRIVE, 28, 184); PF(PDNA_SLOT_LOCKED_L2, 28, 184);
  /* M1 (BACKLOG #91) D6: the Gen-1 Map screen's own "D-PAD PAN" hint is
   * drawn with gbscr_text() (pdna_gbmap.c's gbmap_paint), the GB-screen
   * shell's own fixed one-glyph-per-cell font -- not ui_ptext/sys8 -- so the
   * budget is a CHARACTER count against GBSCR_COLS (20), the same cell grid
   * both gb_scale_mode=0 (1:1) and gb_scale_mode=1 (stretched) draw through
   * (gbscr_cell() takes cell coordinates, not pixels -- the scale mode only
   * changes how a cell is blitted, never how many fit per row). */
  chkv("PDNA_GBMAP_HINT fits GBSCR_COLS (1:1 and stretched)",
       (int)strlen(PDNA_GBMAP_HINT), GBSCR_COLS);

  printf("\n== boot: flashcart detection rows + the header-only dialog (pdna_main.c) ==\n");
  /* detect_line() -- sys8 rows at PDNA_DETECT_X, one per attempt. Assembled from
   * pdna_layout.h's own parts (the strings and formats the shipped code prints) with the
   * widest value every field can take: attempt 8, NOR page 0x1ff, 255 look-alikes
   * (s_lookalikes is a u8, capped) first at 0x1ff. A page form only ever follows an
   * EZ-Flash "found" verdict; every verdict can carry the look-alike suffix. The worst
   * reachable row is "8: EZ hdr! NOR#1ff la=255@1ff" -- 29 glyphs; one more and TTE
   * wraps it onto the next attempt's row (hw1 review #3). */
  {
    static const char* found[] = { PDNA_DET_EZ_OK, PDNA_DET_EZ_HDRONLY };
    static const char* all[]   = { PDNA_DET_ED_OK, PDNA_DET_ED_SDFAIL, PDNA_DET_EZ_OK,
                                   PDNA_DET_EZ_HDRONLY, PDNA_DET_NOCART, PDNA_DET_EZ_NOPAGE,
                                   PDNA_DET_UNKNOWN };
    char row[64];
    int n;
    for (size_t i = 0; i < sizeof found / sizeof found[0]; i++) {
      n = snprintf(row, sizeof row, PDNA_DET_FMT_NOR, 8, found[i], 0x1ffu);
      snprintf(row + n, sizeof row - (size_t)n, PDNA_DET_FMT_LA, 255u, 0x1ffu);
      T(row, PDNA_DETECT_X);
      n = snprintf(row, sizeof row, PDNA_DET_FMT_PSRAM, 8, found[i]);
      snprintf(row + n, sizeof row - (size_t)n, PDNA_DET_FMT_LA, 255u, 0x1ffu);
      T(row, PDNA_DETECT_X);
    }
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
      n = snprintf(row, sizeof row, PDNA_DET_FMT_PLAIN, 8, all[i]);
      snprintf(row + n, sizeof row - (size_t)n, PDNA_DET_FMT_LA, 255u, 0x1ffu);
      T(row, PDNA_DETECT_X);
    }
    /* eight rows from PDNA_DETECT_Y0, UI_ROW_H apart, must end at or above the footer */
    chkv("8 detect rows end at UI_FOOTER_Y", PDNA_DETECT_Y0 + 8 * UI_ROW_H, UI_FOOTER_Y);
  }
  /* The header-only dialog (hw1 review #2): msg_wait clamps title/l1/l2 through
   * ui_ptext_fit(28, .., 184), the same (28, 184) every other msg_wait check uses. */
  PF(PDNA_DET_HDRONLY_TITLE, 28, 184);
  PF(PDNA_DET_HDRONLY_L1,    28, 184);
  PF(PDNA_DET_HDRONLY_L2,    28, 184);

  /* ==== BACKLOG #54: the ROM-hack banner (source/pdna_main.c app_register_rom's
   * verdict-specific refusal + view_save's once-per-open notice). msg_wait's own
   * (28, 184) clamp, same as every other msg_wait check in this file. */
  PF(PDNA_ROMHACK_TITLE, 28, 184);
  PF(PDNA_ROMHACK_L1,    28, 184);
  PF(PDNA_ROMHACK_L2,    28, 184);
  /* Review fix F1: app_readonly_why()'s honest wording for the ~12 pdna_main.c
   * "READ-ONLY" refusal sites that used to always say "Needs EZ-Flash Omega." even
   * when the real reason is a hack-flagged ROM. Same msg_wait (28, 184) clamp. */
  PF(PDNA_ROMHACK_WHY, 28, 184);
  /* Review fix F3: the honest "can't say what this is" banner for a genuine non-US
   * retail cart rule 1d would otherwise mislabel HACK -- same msg_wait clamp. */
  PF(PDNA_ROMOTHER_TITLE, 28, 184);
  PF(PDNA_ROMOTHER_L1,    28, 184);
  PF(PDNA_ROMOTHER_L2,    28, 184);
  /* ==== END BACKLOG #54 ROM-hack banner ======================================== */

  /* ==== BACKLOG #178: party-landing confirm panel textfit ======================
   *
   * gb_accept_down_hook() composes cl1[PDNA_XFER_DOWN_CL1_SZ] as: name (up to 20 cols
   * truncated, up to 33 B with UTF-8 chars like ♀) + padding spaces (until
   * ui_ptext_w(cl1) >= PDNA_XFER_DOWN_PAD_PX force-break point) + stats line.
   * The confirm calls ui_ptext_wrap(28, 74, 184, UI_ROW_H + 2, 2, ..., cl1), which
   * wraps to at most 2 lines inside the 184 px panel width. The padding ensures the
   * name alone reaches >= PDNA_XFER_DOWN_PAD_PX, so wrapping at 184 px puts the stats
   * line on the second line.
   *
   * The test below mirrors the exact composition sequence, measuring worst cases:
   *   (a) 20-glyph narrow name (20 'i's = 40px); (b) 11 × ♀ (33 B, 66 px).
   * For each, simulates the padding loop (spaces until >= PDNA_XFER_DOWN_PAD_PX) and
   * all stats line variants, verifying:
   *   1. Total fits in PDNA_XFER_DOWN_CL1_SZ buffer
   *   2. No stat line truncation, room >= 24 bytes (11 × ♀ case is true worst)
   *   3. Wrapped to at most 2 lines at 184 px width
   */
  printf("\n== GB import: party landing confirm panel (#178) ==\n");
  {
    /* Test both name shapes: narrow ASCII glyphs and UTF-8 multi-byte (♀). */
    char worst_names[2][34];
    const char* worst_labels[2];
    worst_names[0][20] = 0; memset(worst_names[0], 'i', 20);
    worst_labels[0] = "20 narrow glyphs (i)";
    /* 11 × ♀ (0xE2 0x99 0x80 per female symbol, 3 bytes each = 33 bytes total) */
    const char* female_sym = "\xE2\x99\x80";
    strcpy(worst_names[1], "");
    for (int j = 0; j < 11; j++) strcat(worst_names[1], female_sym);
    worst_labels[1] = "11 × ♀ (UTF-8, worst)";

    for (int name_idx = 0; name_idx < 2; name_idx++) {
      const char* worst_name = worst_names[name_idx];
      const char* name_label = worst_labels[name_idx];
      int worst_name_w = pwidth(worst_name);
      if (name_idx == 1) {   /* B561-L4: the real sign glyph advances 6 px, the same as '?' -- no layout moves */
        checks++;
        if (worst_name_w != 66) { fails++; printf("  FAIL eleven signs = %d px, want 66\n", worst_name_w); }
        else printf("  ok   eleven signs = 66 px (same as eleven '?')\n");
      }
      checks++;
      { int ok = (worst_name_w > 0 && worst_name_w < PDNA_XFER_DOWN_PAD_PX);
        if (!ok) fails++;
        printf("  %-4s %-46.46s w=%-4d              %s\n",
               ok ? "ok" : "FAIL", name_label, worst_name_w, "name width baseline"); }

      /* Simulate padding loop: name + spaces until ui_ptext_w >= PDNA_XFER_DOWN_PAD_PX */
      char cl1[PDNA_XFER_DOWN_CL1_SZ];
      strcpy(cl1, worst_name);
      int n = (int)strlen(worst_name);
      int space_count = 0;
      while (n < (int)sizeof cl1 - 2 && pwidth(cl1) < PDNA_XFER_DOWN_PAD_PX) {
        cl1[n++] = ' ';
        cl1[n] = 0;
        space_count++;
      }
      int padded_w = pwidth(cl1);
      checks++;
      { int ok = (padded_w >= PDNA_XFER_DOWN_PAD_PX);
        if (!ok) fails++;
        printf("  %-4s %-46.46s spaces=%-2d w=%-4d    %s (%s)\n",
               ok ? "ok" : "FAIL", "", space_count, padded_w, "padding reaches break point",
               name_label); }

      /* Now test each stats line variant. */
      static const char* stats_lines[] = {
        PDNA_XFER_DOWN_PARTYFOOT_G1,         /* "Recomputes stats." */
        PDNA_XFER_DOWN_PARTYFOOT_G2,         /* "New stats, full HP, healthy." */
        "Lv 100 from EXP (box said 100)",    /* Gen-1 exp mismatch, 30 B */
      };
      static const char* stats_labels[] = {
        "Gen-1 default",
        "Gen-2 default",
        "Gen-1 exp mismatch",
      };

      for (unsigned i = 0; i < sizeof stats_lines / sizeof stats_lines[0]; i++) {
        const char* stat_line = stats_lines[i];
        const char* label = stats_labels[i];

        /* Simulate composition from gb_accept_down_hook */
        strcpy(cl1, worst_name);
        int n = (int)strlen(worst_name);
        while (n < (int)sizeof cl1 - 2 && pwidth(cl1) < PDNA_XFER_DOWN_PAD_PX) {
          cl1[n++] = ' ';
          cl1[n] = 0;
        }
        int room = (int)sizeof cl1 - n - 1;
        int k = 0;
        if (room > 0) {
          while (stat_line[k] && k < room) { cl1[n + k] = stat_line[k]; k++; }
          cl1[n + k] = 0;
        }

        int final_len = (int)strlen(cl1);
        int final_room = (int)sizeof cl1 - final_len - 1;
        int wrapped_lines = wrap_lines(cl1, 184);
        int truncated = (stat_line[k] != 0);  /* stat_line not fully copied */

        /* Check 1: fits in buffer */
        checks++;
        { int ok = (final_len < PDNA_XFER_DOWN_CL1_SZ);
          if (!ok) fails++;
          printf("  %-4s %-46.46s len=%-3d (%s) %s\n",
                 ok ? "ok" : "FAIL", label, final_len, name_label, "fits buffer"); }

        /* Check 2: no truncation, room >= 24 (worst case is 11×♀ with 26 room) */
        checks++;
        { int ok = (!truncated && final_room >= 24);
          if (!ok) fails++;
          printf("  %-4s %-46.46s room=%-3d truncated=%d %s\n",
                 ok ? "ok" : "FAIL", label, final_room, truncated, "no truncation, room >= 24"); }

        /* Check 3: wraps to <= 2 lines at 184px (as app_confirm renders) */
        checks++;
        { int ok = (wrapped_lines <= 2);
          if (!ok) fails++;
          printf("  %-4s %-46.46s lines=%-1d        %s\n",
                 ok ? "ok" : "FAIL", label, wrapped_lines, "wraps to <= 2 lines"); }
      }
    }
  }
  /* ==== END BACKLOG #178 party-landing confirm panel ============================ */

  /* ==== BACKLOG #409 pick_rows footer: search + sort at the largest page step (PDNA_FILT_VIS) ==== */
  {
    for (int srch = 0; srch < 2; srch++)
      for (int srt = 0; srt < 2; srt++) {
        char foot[64];
        snprintf(foot, sizeof foot, PDNA_PICKROWS_FOOT_FMT,
                 srch ? PDNA_PICKROWS_FOOT_FIND : "", srt ? PDNA_PICKROWS_FOOT_SORT : "");
        PF(foot, PDNA_PICKROWS_FOOT_X, PDNA_PICKROWS_FOOT_W);
      }
  }

  /* ==== P450-S5a map lists: worst-case counts (3-digit) in every row, the note, progress, HUD word, footer ==== */
  {
    char b[96];
    snprintf(b, sizeof b, PDNA_ML_ROW_ITEMS, 999, 999);    PF(b, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    snprintf(b, sizeof b, PDNA_ML_ROW_HIDDEN, 999, 999);   PF(b, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    snprintf(b, sizeof b, PDNA_ML_ROW_TRAINERS, 999, 999); PF(b, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    snprintf(b, sizeof b, PDNA_ML_ROW_PEOPLE, 999, 999);   PF(b, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    snprintf(b, sizeof b, PDNA_ML_PROGRESS_FMT, 999, 999); PF(b, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    PF(PDNA_ML_PEOPLE_NOTE, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    PF(PDNA_ML_FULL, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    T(PDNA_ML_TITLE, 4);
    T(PDNA_ML_HUD_START, 4);
    {   /* P450 S6 HUD words: the longest state word in each person/trainer line, 3-digit graphics id, 2-digit movement */
      const char* w[] = { PDNA_ML_S_HERE, PDNA_ML_S_TAKEN, PDNA_ML_S_READY, PDNA_ML_S_BEATEN, PDNA_ML_S_SHOWN, PDNA_ML_S_HIDDEN,
                          PDNA_ML_S_GATE, PDNA_ML_S_RESETS, PDNA_ML_S_TEMP };
      for (unsigned i = 0; i < sizeof w / sizeof w[0]; i++) {
        char hb[64];
        snprintf(hb, sizeof hb, PDNA_ML_HUD_NPC_FMT, 255u, 99u, w[i]);  T(hb, 4);
        snprintf(hb, sizeof hb, PDNA_ML_HUD_TRN_FMT, w[i], 255u, 99u);  T(hb, 4);
      }
    }
    T(PDNA_ML_INFO_FOOT, 4);
    T(PDNA_ML_PANEL_FOOT, 4);   /* S5c: the panel's bottom-bar footer is fixed 8-px glyphs on BG0 */
    T(PDNA_ML_CHOOSE_FOOT, 4);
    T(PDNA_ML_PANEL_FOOT_SW, 4);   /* S6: switch footer, fixed 8-px glyphs */
    PF(PDNA_ML_LIST_FOOT_SW, PDNA_PICKROWS_FOOT_X, PDNA_PICKROWS_FOOT_W);
    PF(PDNA_ML_DLG_RO_L, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_RO_L) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg RO_L > cols\n"); fails++; }
    PF(PDNA_ML_DLG_PEOPLE_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_PEOPLE_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg PEOPLE_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_PEOPLE_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_PEOPLE_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg PEOPLE_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_PEOPLE_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_PEOPLE_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg PEOPLE_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_PEOPLE_2H, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_PEOPLE_2H) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg PEOPLE_2H > cols\n"); fails++; }
    PF(PDNA_ML_DLG_PEOPLE_3H, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_PEOPLE_3H) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg PEOPLE_3H > cols\n"); fails++; }
    {   /* B548f4: the words follow the switch's direction (the dialog's own picker, rom_maplist.h; Gen 1, 2, 3 all pass done = the row reads hidden) */
      const bool ok = !strcmp(ml_people_line(false, 2), PDNA_ML_DLG_PEOPLE_2H) && !strcmp(ml_people_line(false, 3), PDNA_ML_DLG_PEOPLE_3H)   /* shown -> hidden: the warning */
                   && !strcmp(ml_people_line(true, 2), PDNA_ML_DLG_PEOPLE_2) && !strcmp(ml_people_line(true, 3), PDNA_ML_DLG_PEOPLE_3);      /* hidden -> shown: the old words */
      if (!ok) { printf("FAIL: people dialog words do not follow the direction\n"); fails++; }
      if (strstr(PDNA_ML_DLG_PEOPLE_2H, "Hiding") == NULL || strstr(PDNA_ML_DLG_PEOPLE_2, "Hiding") != NULL) { printf("FAIL: only the hide direction warns of hiding\n"); fails++; }
    }
    PF(PDNA_ML_DLG_OBJECT_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_OBJECT_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg OBJECT_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_OBJECT_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_OBJECT_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg OBJECT_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_OBJECT_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_OBJECT_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg OBJECT_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_READY_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_READY_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg READY_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_READY_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_READY_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg READY_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_READY_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_READY_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg READY_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_READY_3B, 16, 208); PF(PDNA_ML_DLG_READY_3G, 16, 208); PF(PDNA_ML_DLG_READY_2N, 16, 208); PF(PDNA_ML_DLG_BEATEN_2N, 16, 208);   /* B548f2-F4 */
    if ((int)strlen(PDNA_ML_DLG_READY_2N) > PDNA_ML_DLG_COLS || (int)strlen(PDNA_ML_DLG_BEATEN_2N) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg F4 words > cols\n"); fails++; }
    PF(PDNA_ML_DLG_BEATEN_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_BEATEN_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg BEATEN_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_BEATEN_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_BEATEN_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg BEATEN_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_BEATEN_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_BEATEN_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg BEATEN_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_TEMP_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_TEMP_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg TEMP_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_TEMP_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_TEMP_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg TEMP_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_TEMP_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_TEMP_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg TEMP_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_RESET_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_RESET_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg RESET_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_RESET_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_RESET_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg RESET_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_RESET_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_RESET_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg RESET_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_GATE_1, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_GATE_1) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg GATE_1 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_GATE_2, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_GATE_2) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg GATE_2 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_GATE_3, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_GATE_3) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg GATE_3 > cols\n"); fails++; }
    PF(PDNA_ML_DLG_YES, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_YES) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg YES > cols\n"); fails++; }
    PF(PDNA_ML_DLG_GIVE, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_GIVE) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg GIVE > cols\n"); fails++; }
    PF(PDNA_ML_DLG_DAILY_3, 16, 208);
    PF(PDNA_ML_DLG_DAILY_3M, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_DAILY_3M) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg DAILY_3M > cols\n"); fails++; }
    PF(PDNA_ML_DLG_TREE_1, 16, 184); PF(PDNA_ML_DLG_TREE_2, 16, 184); PF(PDNA_ML_DLG_TREE_3, 16, 184); PF(PDNA_ML_DLG_TREE_3M, 16, 184);
    if ((int)strlen(PDNA_ML_DLG_TREE_1) > PDNA_ML_DLG_COLS || (int)strlen(PDNA_ML_DLG_TREE_3) > PDNA_ML_DLG_COLS || (int)strlen(PDNA_ML_DLG_TREE_3M) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg TREE > cols\n"); fails++; }
    PF(PDNA_ML_DLG_OK, 16, 208);
    if ((int)strlen(PDNA_ML_DLG_OK) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg OK > cols\n"); fails++; }
    PF(PDNA_ML_DLG_SHARED_1, 16, 208);
    T(PDNA_ML_DLG_SHARED_T, 16);
    { char b[48]; snprintf(b, sizeof b, PDNA_ML_DLG_SHARE, 99); PF(b, 16, 208); if ((int)strlen(b) > PDNA_ML_DLG_COLS) { printf("FAIL: dlg share\n"); fails++; } }
  }

  /* ==== P450-S5b: the list footer, the chooser, the row columns, the state words ==== */
  {
    char b[96];
    PF(PDNA_ML_LIST_FOOT, PDNA_PICKROWS_FOOT_X, PDNA_PICKROWS_FOOT_W);
    PF(PDNA_ML_MENU_FOOT, PDNA_PICKROWS_FOOT_X, PDNA_PICKROWS_FOOT_W);
    PF(PDNA_ML_CHOOSE_FOOT, PDNA_PICKROWS_FOOT_X, PDNA_PICKROWS_FOOT_W);
    T(PDNA_ML_CHOOSE_TITLE, 4);
    PF(PDNA_ML_NO_ROWS, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    snprintf(b, sizeof b, PDNA_ML_SEARCHING_FMT, 999, 999); PF(b, PDNA_ML_TEXT_X, PDNA_ML_TEXT_W);
    { static const char* const lists[4] = { "Items", "Hidden items", "Trainers", "People" };
      for (int i = 0; i < 4; i++) { snprintf(b, sizeof b, PDNA_ML_F_LIST, lists[i]); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W); } }
    { static const char* const shows[6] = { PDNA_ML_V_ALL, PDNA_ML_V_GROUND, PDNA_ML_V_TAKEN, PDNA_ML_V_READY, PDNA_ML_V_BEATEN, PDNA_ML_V_SHOWN };
      for (int i = 0; i < 6; i++) { snprintf(b, sizeof b, PDNA_ML_F_SHOW, shows[i]); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W); }
      snprintf(b, sizeof b, PDNA_ML_F_SHOW, PDNA_ML_V_HIDDEN); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W); }
    { static const char* const types[7] = { PDNA_ML_V_ALL, PDNA_ML_V_T_ITEMS, PDNA_ML_V_T_BALLS, PDNA_ML_V_T_BERRIES,
                                           PDNA_ML_V_T_TMHM, PDNA_ML_V_T_KEY, PDNA_ML_V_T_OTHER };
      for (int i = 0; i < 7; i++) { snprintf(b, sizeof b, PDNA_ML_F_TYPE, types[i]); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W); } }
    { static const char* const cls[3] = { PDNA_ML_V_C_PLAIN, PDNA_ML_V_C_STORY, PDNA_ML_V_C_GATED };
      for (int i = 0; i < 3; i++) { snprintf(b, sizeof b, PDNA_ML_F_CLASS, cls[i]); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W); } }
    snprintf(b, sizeof b, PDNA_ML_F_SWITCH, PDNA_ML_V_S_SWITCH); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W);
    snprintf(b, sizeof b, PDNA_ML_F_SWITCH, PDNA_ML_V_S_FIXED);  PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W);
    snprintf(b, sizeof b, PDNA_ML_F_WHERE, PDNA_ML_V_W_GAME);    PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W);
    snprintf(b, sizeof b, PDNA_ML_F_WHERE, PDNA_ML_V_W_MAP);     PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W);
    snprintf(b, sizeof b, PDNA_ML_F_SEARCH, "WWWWWWWWWWWWWWW");  PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W);
    snprintf(b, sizeof b, PDNA_ML_F_SEARCH, PDNA_ML_F_SEARCH_NONE); PF(b, PDNA_ML_NAME_X, PDNA_ML_ROWS_W);
    /* a list title with the filtered suffix, at its widest list name (pick_rows adds the 3-digit count) */
    snprintf(b, sizeof b, "HIDDEN ITEMS%s  999", PDNA_ML_FILTERED_SUFFIX); T(b, 4);
    /* the state column: every word, and the worst with a "+N" share count */
    { static const char* const sw[9] = { PDNA_ML_S_HERE, PDNA_ML_S_TAKEN, PDNA_ML_S_READY, PDNA_ML_S_BEATEN, PDNA_ML_S_SHOWN,
                                        PDNA_ML_S_HIDDEN, PDNA_ML_S_GATE, PDNA_ML_S_RESETS, PDNA_ML_S_TEMP };
      for (int i = 0; i < 9; i++) PF(sw[i], PDNA_ML_STATE_X, PDNA_ML_STATE_W);
      for (int i = 0; i < 6; i++) { snprintf(b, sizeof b, "%s +%d", sw[i], 99); PF(b, PDNA_ML_STATE_X, PDNA_ML_STATE_W); } }   /* gate/resets/temp never carry +N */
    /* the three columns tile the 240 px row without overlapping */
    chkv("S5b name column ends before the place column", PDNA_ML_NAME_X + PDNA_ML_NAME_W, PDNA_ML_PLACE_X);
    chkv("S5b place column ends before the state column", PDNA_ML_PLACE_X + PDNA_ML_PLACE_W, PDNA_ML_STATE_X);
    chkv("S5b state column ends inside the screen", PDNA_ML_STATE_X + PDNA_ML_STATE_W, 240);
  }

  printf("\n== P471 L0: every new P471 string at its budget ==\n");
  {
    char b[64];
    const char* const M[] = {
      PDNA_P471_DMG_NOTE, PDNA_P471_BAD_DELQ, PDNA_P471_DMG_DELQ, PDNA_P471_BAD_INFO_L1, PDNA_P471_BAD_INFO_L2,
      PDNA_P471_BAD_DROP_L1, PDNA_P471_DMG_DROP_L1, PDNA_P471_DROP_L2,
      PDNA_XFER_SAVEFIRST_GB_L1, PDNA_XFER_SAVEFIRST_GB_L2,
      PDNA_P471_XRC_PARKED, PDNA_P471_G3ORIG_L1, PDNA_P471_G3ORIG_L2, PDNA_P471_G3ORIG_NONE,
      PDNA_P471_ITEM_RETURN, PDNA_P471_ITEM_TAKEOFF_T, PDNA_P471_ITEM_TAKEOFF_L1, PDNA_P471_ITEM_TAKEOFF_L2, PDNA_P471_IDST_TITLE, PDNA_P471_IDST_KEEP, PDNA_P471_IDST_BAG, PDNA_P471_IDST_BAG_FULL,
      PDNA_P471_IDST_PC, PDNA_P471_IDST_PC_FULL, PDNA_P471_IDST_BANKMON, PDNA_P471_IDST_G3PCMON, PDNA_P471_IDST_G3BAG,
      PDNA_P471_IDST_G3PC, PDNA_P471_IDST_NOTE_L1, PDNA_P471_IDST_NOTE_L2, PDNA_P471_IDST_BAGFULL, PDNA_P471_IDST_PCFULL,
      PDNA_P471_IDST_PICK, PDNA_P471_IDST_PFULL_L1, PDNA_P471_IDST_PFULL_L2, PDNA_P471_IDST_MAIL,
      PDNA_P471_IDST_TWICE_L1, PDNA_P471_IDST_TWICE_L2,
      PDNA_P471_GIVE_TITLE, PDNA_P471_GIVE_HELD, PDNA_P471_GIVE_PICK,
      PDNA_P471_PCL_TITLE1, PDNA_P471_PCL_TITLEN, PDNA_P471_PCL_WHERE, PDNA_P471_PCL_ITEMPC, PDNA_P471_PCL_PCMON,
      PDNA_P471_PCL_LATER, PDNA_P471_PCL_GIVE_L1, PDNA_P471_PCL_GIVE_L2, PDNA_P471_PCL_FAIL_L1, PDNA_P471_PCL_FAIL_L2, PDNA_P471_PCL_READ_L1, PDNA_P471_PCL_READ_L2,
      PDNA_P471_PCL_STEP, PDNA_P471_PCITEMS, PDNA_P471_PCITEMS_KEY,
      PDNA_P471_DECOR_NAV, PDNA_P471_DECOR_PUTAWAY, PDNA_P471_DECOR_ALLPLACED_L1, PDNA_P471_DECOR_ALLPLACED_L2 };
    static const char* const cats[] = PDNA_P471_DECOR_CATS;
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) PF(M[i], 28, 184);
    for (size_t i = 0; i < sizeof cats / sizeof cats[0]; i++) PF(cats[i], 28, 184);
    snprintf(b, sizeof b, PDNA_P471_PCL_FROM_FMT, "DeepSeaScale"); PF(b, 28, 184);
    snprintf(b, sizeof b, PDNA_P471_DECOR_USED_FMT, 40, 40);       PF(b, 28, 184);
    PF(PDNA_P471_BADEGG, 4, PDNA_BOX_PANEL_LABEL_W);  PF(PDNA_P471_DMGSLOT, 4, PDNA_BOX_PANEL_LABEL_W);
    PF(PDNA_P471_CHIP_BAD, 0, 18);  PF(PDNA_P471_CHIP_DMG, 0, 18);
    PF(PDNA_P471_MENU_G3ORIG, 0, 88);
    chkv("P471 G3ORIG menu label fits the real row (glyphs*8 <= PDNA_MONMENU_ROW_W)", (int)strlen(PDNA_P471_MENU_G3ORIG) * SYS8_W, PDNA_MONMENU_ROW_W);
    PF(PDNA_P471_GIVE_FOOT, 80, 160);  T(PDNA_P471_GIVE_FOOT, 80);
    chkv("P471 GIVE_FOOT is 20 glyphs = 160 px sys8", (int)strlen(PDNA_P471_GIVE_FOOT) * SYS8_W, 160);
  }

  /* B566 S2b: the map's placement words (8-px HUD font at x=4: 29 glyphs; dialog lines at x=8) and the picker. */
  {
    static const char* const H[] = { PDNA_SBD_HUD_ADD, PDNA_SBD_HUD_MOVE, PDNA_SBD_HUD_FITS, PDNA_SBD_HOLD_FOOT, PDNA_SBD_FOOT,
      PDNA_SBD_OFF_ROOM, PDNA_SBD_NOT_FLOOR, PDNA_SBD_NEED_WALL, PDNA_SBD_NEED_HOLDER, PDNA_SBD_TRAINER, PDNA_SBD_PC,
      PDNA_SBD_ME, PDNA_SBD_TAKEN, PDNA_SBD_DOLLS_FULL, PDNA_SBD_DOLLS_FIT, PDNA_SBD_FULL16 };
    static const char* const D[] = { PDNA_SBD_DLG_TITLE, PDNA_SBD_WHICH_L1, PDNA_SBD_WHICH_L2, PDNA_SBD_FULL16,
      PDNA_SBD_RO_TITLE, PDNA_SBD_RO_L2 };
    for (size_t i = 0; i < sizeof H / sizeof H[0]; i++) T(H[i], 4);
    for (size_t i = 0; i < sizeof D / sizeof D[0]; i++) T(D[i], 8);
    chkv("B566 S2b HUD words <= 28 glyphs (the hold footer too)", (int)strlen(PDNA_SBD_HOLD_FOOT) <= 28 &&
         (int)strlen(PDNA_SBD_NEED_HOLDER) <= 28 && (int)strlen(PDNA_SBD_DOLLS_FULL) <= 28, 1);
    PF(PDNA_SBD_PICK_TITLE, 28, 184);  PF(PDNA_SBD_PICK_CATFOOT, 28, 184);  PF(PDNA_SBD_PICK_FOOT, 28, 184);
    /* d_msg (pdna_decor.c) draws with ui_text, the fixed 8-px font: from x=28 inside a panel whose right edge is 224. */
    chk("text", 28, 192, (int)strlen(PDNA_SBD_NOFREE) * SYS8_W, PDNA_SBD_NOFREE);
    chk("text", 28, 192, (int)strlen(PDNA_SBD_AWAY_DOLLS) * SYS8_W, PDNA_SBD_AWAY_DOLLS);
  }

  /* B566 S3: moving the own base (the HUD line at x=4; dialog lines at x=8; all <= 28 glyphs) and the MOVED panel. */
  {
    static const char* const D[] = { PDNA_SBM_NOBASE, PDNA_SBM_NONE_L1, PDNA_SBM_NONE_L2, PDNA_SBM_IN_L1, PDNA_SBM_IN_L2,
      PDNA_SBM_IN_ASK, PDNA_SBM_ASK, PDNA_SBM_SAME, PDNA_SBM_BAG_L1, PDNA_SBM_BAG_L2, PDNA_SBM_GO };
    T(PDNA_SBM_HUD, 4);  chkv("B566 S3 HUD line <= 28 glyphs", (int)strlen(PDNA_SBM_HUD) <= 28, 1);
    for (size_t i = 0; i < sizeof D / sizeof D[0]; i++) { T(D[i], 8); chkv("B566 S3 dialog line <= 28 glyphs", (int)strlen(D[i]) <= 28, 1); }
    /* s_msg draws with ui_text (8 px) from x=20 in a panel whose right edge is 228. */
    chk("text", 20, 200, (int)strlen(PDNA_SBM_MOVED) * SYS8_W, PDNA_SBM_MOVED);
    chk("text", 20, 200, (int)strlen(PDNA_SBM_KEPT) * SYS8_W, PDNA_SBM_KEPT);
    chk("text", 20, 200, (int)strlen(PDNA_MAP_OLD_SPOT) * SYS8_W, PDNA_MAP_OLD_SPOT);
  }

  /* B542b: the Gen-1 map game prompt (msg_wait bodies 184 px; info page rows are sys8 ui_text at x 4 within 240 px) */
  PF(PDNA_GB1GAME_HOW1_L1, 28, 184);  PF(PDNA_GB1GAME_HOW1_L2, 28, 184);
  PF(PDNA_GB1GAME_HOW2_L1, 28, 184);  PF(PDNA_GB1GAME_HOW2_L2, 28, 184);
  PF(PDNA_GB1GAME_VIEW_L1, 28, 184);  PF(PDNA_GB1GAME_VIEW_L2, 28, 184);
  PF(PDNA_GBMAP1_RO_UNSET_WHY, 28, 184);
  T(PDNA_GBINFO_GAME_UNSET, 4);  T(PDNA_GBINFO_GAME_BUILTIN, 4);  T(PDNA_GBINFO_FOOT_GAME, 4);  T(PDNA_GBMAP1_RO_NOTE, 4);
  /* B567 step 6: the info page without a ROM, the bag menu's legend, the MOVE TO columns */
  PF(PDNA_GBINFO_NO_ROM, 4, PDNA_GBINFO_ERR_MAXW);  T(PDNA_GBINFO_FOOT_SEL, 4);  T(PDNA_GBBAG_MENU_FOOT, 4);
  chkv("B567 MOVE TO: an 11-glyph name clears a 5-glyph count", 4 + 8 * 11 < PDNA_GBEDIT_PICKBOX_CNT_X - 8 * 5, 1);
  chkv("B567 MOVE TO: the arrow is past the counts and inside the bar", PDNA_GBEDIT_PICKBOX_ARROW_X >= PDNA_GBEDIT_PICKBOX_CNT_X && PDNA_GBEDIT_PICKBOX_ARROW_X + 8 <= UI_SCR_W - 2, 1);
  chkv("B542b info rows <= 29 glyphs", (int)strlen(PDNA_GBINFO_GAME_UNSET) <= 29 && (int)strlen(PDNA_GBINFO_GAME_BUILTIN) <= 29 && (int)strlen(PDNA_GBMAP1_RO_NOTE) <= 29, 1);
  printf("\n== B548-C: RELATED FLAGS dialog words at 208 px, <= 28 glyphs ==\n");
  {
    char b[64];
    const char* const M[] = { PDNA_ML_DLG_REL_T, PDNA_ML_DLG_REL_T2, PDNA_ML_DLG_REL_ALL, PDNA_ML_DLG_REL_YES, PDNA_ML_DLG_REL_T3, PDNA_ML_DLG_REL_T3_1, PDNA_ML_DLG_REL_T3_2, PDNA_ML_DLG_REL_T3_YES, PDNA_ML_REL_TM_SET, PDNA_ML_REL_TM_CLEAR,
                              PDNA_ML_REL_ITEM_SET, PDNA_ML_REL_ITEM_CLEAR };
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
      PF(M[i], 16, 208);
      if ((int)strlen(M[i]) > PDNA_ML_DLG_COLS) { printf("FAIL: REL line > cols: %s\n", M[i]); fails++; }
    }
    snprintf(b, sizeof b, PDNA_ML_REL_HEAD, PDNA_ML_REL_CLEAR, 13u); PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_HEAD, PDNA_ML_REL_SET, 13u);   PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_HEAD_CHANGE, 64u); PF(b, 16, 208); if (strlen(b) > PDNA_ML_DLG_COLS) { printf("FAIL: REL_HEAD_CHANGE > cols\n"); fails++; }   /* B548f2-F4 */
    /* worst kinds line: every part at once, 3 digits each, wrapped over 2 lines by rel_add; the longest single part must fit */
    snprintf(b, sizeof b, PDNA_ML_REL_TRAINER_N, 99u); PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_OTHER_N, 99u);   PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_RES_BEAT, 99u);  PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_RES_UNDO, 99u);  PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_TOG_ON_N, 99u);  PF(b, 16, 208);   /* B548-D */
    PF(PDNA_ML_REL_TOG_ON_1, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_TOG_OFF, 99u);   PF(b, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_TOG_UON_N, 99u); PF(b, 16, 208);
    PF(PDNA_ML_REL_TOG_UON_1, 16, 208);
    snprintf(b, sizeof b, PDNA_ML_REL_TOG_UOFF, 99u);  PF(b, 16, 208);
    PF(PDNA_ML_REL_BADGE ", " PDNA_ML_REL_GYM ", 99 trainers,", 16, 208);   /* the widest first kinds line the wrapper can build */
  }

  printf("\n%d checks, %d FAILED\n", checks, fails);
  return fails ? 1 : 0;
}

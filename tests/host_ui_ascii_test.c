/* Host (PC) pin for source/ui_ascii.c -- the pure-C UTF-8 collapse the bounded ui_text()/
 * ui_text_sel() (source/ui.c, BACKLOG #222) run every draw through so libtonc's
 * unbounded tte_get_glyph_id (tonc_tte.h:611, no charCount check) never sees a raw byte
 * >= 0x80. Same walk backs source/ui.c's proportional-font pnext() too (ui.c's pnext()
 * is now a one-line call into ui_ascii_next()), so this test is the single place both
 * paths are pinned.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_ui_ascii_test.c \
 *      source/ui_ascii.c -o /tmp/huat && /tmp/huat
 */
#include <stdio.h>
#include <string.h>
#include "ui_ascii.h"

static int fail = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fail = 1; } } while (0)

/* 1) ASCII passes through untouched, byte for byte, NUL included. */
static void t_ascii_untouched(void) {
  char out[64];
  size_t n = ui_ascii_bound(out, sizeof out, "Hello, PokeDNA!");
  CHECK(n == strlen("Hello, PokeDNA!"), "ascii n=%zu", n);
  CHECK(strcmp(out, "Hello, PokeDNA!") == 0, "ascii mismatch: \"%s\"", out);
}

/* 2) every 2-byte UTF-8 e-acute sequence (C3 A9, "POKe" -> "POK\xC3\xA9") through
 * ui_ascii_bound() (the FIXED-font path, libtonc's sys8) collapses to EXACTLY one
 * output byte: 'e' (B567 f2-12) -- sys8's cell 127 is 8 bytes of 0x00 (blank), not a real
 * glyph, so the fixed font shows the plain letter (BACKLOG #222 review R1). The 127 cell is real only in the
 * PROPORTIONAL face (ui_font.c) via ui_ascii_next() directly -- see
 * t_next_eacute_127_on_proportional_path below. */
static void t_eacute_one_byte(void) {
  char out[64];
  size_t n = ui_ascii_bound(out, sizeof out, "POK\xC3\xA9MON");
  CHECK(n == 7, "e-acute output length: got %zu want 7 (\"POK\", 'e', \"MON\")", n);
  CHECK(out[0] == 'P' && out[1] == 'O' && out[2] == 'K', "prefix wrong: \"%.3s\"", out);
  CHECK(out[3] == 'e', "e-acute on fixed-font path: got 0x%02x want 'e'", (unsigned char)out[3]);
  CHECK(strcmp(out + 4, "MON") == 0, "suffix wrong: \"%s\"", out + 4);
}

/* 2b) ui_ascii_next() directly (the PROPORTIONAL-font path, ui.c's pnext()): the same
 * e-acute sequence collapses to code 127 -- ui_font.c's proportional face has a real
 * glyph there (the generated font's last entry, source/ui_font.c). This is the contract
 * ui_ascii_next_fixed() must NOT share (see t_eacute_one_byte above). */
static void t_next_eacute_127_on_proportional_path(void) {
  const char* s = "POK\xC3\xA9MON";
  const char* p = s;
  unsigned c;
  c = ui_ascii_next(&p); CHECK(c == (unsigned)'P', "P");
  c = ui_ascii_next(&p); CHECK(c == (unsigned)'O', "O");
  c = ui_ascii_next(&p); CHECK(c == (unsigned)'K', "K");
  c = ui_ascii_next(&p);
  CHECK(c == 127u, "ui_ascii_next e-acute: got %u want 127 (proportional font's real glyph)", c);
  c = ui_ascii_next(&p); CHECK(c == (unsigned)'M', "M");
}

/* 3) every OTHER non-ASCII lead byte collapses to exactly one '?', and every UTF-8
 * continuation byte after it is consumed (not walked past, not emitted). Covers the
 * actual #222 trigger: NIDORAN's 3-byte gender signs (E2 99 80 / E2 99 82). B561-L4: the bounded buffer now holds a SPACE for them (ui.c
 * plots our own glyph over it); '?' stays for everything else. */
static void t_gender_signs_one_qmark(void) {
  char out[64];
  /* "NIDORAN" + female sign (E2 99 80) */
  size_t n = ui_ascii_bound(out, sizeof out, "NIDORAN\xE2\x99\x80");
  CHECK(n == 8, "female sign output length: got %zu want 8", n);
  CHECK(strcmp(out, "NIDORAN ") == 0, "female sign: \"%s\"", out);

  /* "NIDORAN" + male sign (E2 99 82) */
  n = ui_ascii_bound(out, sizeof out, "NIDORAN\xE2\x99\x82");
  CHECK(n == 8, "male sign output length: got %zu want 8", n);
  CHECK(strcmp(out, "NIDORAN ") == 0, "male sign: \"%s\"", out);
}

/* 4) a lone/truncated lead byte at the very end of the string (no continuation bytes
 * at all, or fewer than the sequence needs) still collapses to one '?' and does not
 * read past the input's own NUL -- ui_ascii_bound must terminate, not hang or fault. */
static void t_truncated_sequence_safe(void) {
  char out[64];
  size_t n = ui_ascii_bound(out, sizeof out, "AB\xC3");           /* bare lead byte */
  CHECK(n == 3, "bare lead byte: got n=%zu want 3", n);
  CHECK(strcmp(out, "AB?") == 0, "bare lead byte: \"%s\"", out);

  n = ui_ascii_bound(out, sizeof out, "AB\xE2\x99");              /* 3-byte seq missing last byte */
  CHECK(n == 3, "short 3-byte seq: got n=%zu want 3", n);
  CHECK(strcmp(out, "AB?") == 0, "short 3-byte seq: \"%s\"", out);
}

/* 5) exhaustive sweep, every byte 0x00..0xFF as a single-byte "string" (paired with a
 * terminator so the walk always has a defined next byte): ASCII (0x00 as an empty
 * string is skipped since the loop never enters on NUL; 0x01..0x7F) must round-trip
 * unchanged, everything >= 0x80 that is not the exact "\xC3\xA9" pair must become '?'. */
static void t_sweep_0x00_0xff(void) {
  for (unsigned b = 1; b <= 0xFF; b++) {
    char in[2] = { (char)b, '\0' };
    char out[8];
    size_t n = ui_ascii_bound(out, sizeof out, in);
    CHECK(n == 1, "sweep byte 0x%02X: n=%zu want 1", b, n);
    if (b < 0x80u) {
      CHECK((unsigned char)out[0] == b, "sweep ASCII byte 0x%02X: got 0x%02X", b, (unsigned char)out[0]);
    } else {
      CHECK(out[0] == '?', "sweep non-ASCII byte 0x%02X: got 0x%02X want '?'", b, (unsigned char)out[0]);
    }
  }
}

/* 6) truncation at the bound: longer than outcap always leaves a NUL inside the
 * buffer, and the cut never splits a multi-byte source sequence (each output byte
 * corresponds to one whole consumed glyph). */
static void t_truncation_keeps_nul(void) {
  char out[5];  /* room for 4 glyphs + NUL */
  size_t n = ui_ascii_bound(out, sizeof out, "ABCDEFGH");
  CHECK(n == 4, "plain truncation length: got %zu want 4", n);
  CHECK(memcmp(out, "ABCD", 4) == 0 && out[4] == '\0', "plain truncation content: \"%s\"", out);

  /* the same 4-byte cap, but the 4th SOURCE glyph is the 2-byte e-acute pair -- must
   * still land as ONE output byte at out[3] (the fixed-font path's 'e', since sys8's
   * cell 127 is blank -- BACKLOG #222 review R1), not a half-consumed lead byte. */
  n = ui_ascii_bound(out, sizeof out, "AB\xC3\xA9""CDEF");
  CHECK(n == 4, "mid-sequence truncation length: got %zu want 4", n);
  CHECK(out[0] == 'A' && out[1] == 'B' && out[2] == 'e' && out[3] == 'C' && out[4] == '\0',
        "mid-sequence truncation content: %02x %02x %02x %02x nul=%d",
        (unsigned char)out[0], (unsigned char)out[1], (unsigned char)out[2], (unsigned char)out[3], out[4] == '\0');

  /* outcap == 1: only room for the NUL, zero glyphs. */
  char one[1];
  n = ui_ascii_bound(one, sizeof one, "XYZ");
  CHECK(n == 0 && one[0] == '\0', "outcap=1: n=%zu byte=0x%02x", n, (unsigned char)one[0]);
}

/* 7) NULL guards: out==NULL/outcap==0 is a safe no-op; in==NULL yields an empty
 * NUL-terminated out. */
static void t_null_guards(void) {
  char out[8] = { 'X', 'X', 'X', 'X', 'X', 'X', 'X', 'X' };
  size_t n = ui_ascii_bound(NULL, sizeof out, "abc");
  CHECK(n == 0, "out=NULL: n=%zu", n);
  n = ui_ascii_bound(out, 0, "abc");
  CHECK(n == 0, "outcap=0: n=%zu", n);

  n = ui_ascii_bound(out, sizeof out, NULL);
  CHECK(n == 0 && out[0] == '\0', "in=NULL: n=%zu out[0]=0x%02x", n, (unsigned char)out[0]);
}

/* 8) ui_ascii_next() directly, matching the old pnext() contract byte-for-byte (this is
 * what host_uifont_pin_test.c's pnext_host duplicate re-derives independently; here we
 * pin the shared function those two now both call through, via pnext() in source/ui.c). */
static void t_next_matches_old_pnext_contract(void) {
  const char* nf = "NIDORAN\xE2\x99\x80";
  const char* p = nf;
  unsigned last = 0;
  int glyphs = 0;
  while (*p) { last = ui_ascii_next(&p); glyphs++; }
  CHECK(glyphs == 8 && last == 129u, "NIDORAN female glyph walk: glyphs=%d last=%u", glyphs, last);
}

/* MUTATION: flip the e-acute lead-byte check from 0xC3 to 0xC2 (a real, easy-to-make
 * off-by-one on the UTF-8 lead byte, in the now-shared ascii_next_impl()) and show
 * t_next_eacute_127_on_proportional_path would then fail -- proves that test is
 * actually discriminating, not vacuously true. (t_eacute_one_byte does NOT catch this
 * mutation: under C3->C2, ui_ascii_next_fixed() then emits '?' instead of 'e' for the e-acute pair,
 * same as its correct output, because the mutated byte falls through to the generic
 * >=0x80 "unknown sequence -> '?'" branch either way -- only the proportional path's
 * 127 contract is sensitive to which lead byte gets recognised.) Run manually:
 *   sed -e 's/c == 0xC3u/c == 0xC2u/' source/ui_ascii.c > /tmp/ui_ascii_mut.c
 *   cc -std=c11 -Wall -Wextra -I source -I /tmp -o /tmp/huat_mut \
 *      tests/host_ui_ascii_test.c /tmp/ui_ascii_mut.c && /tmp/huat_mut
 * (documented here rather than driven from this binary so the real test object list
 * used by tests/run_host_tests.py stays exactly what's declared in the cc line above;
 * the mutation run itself is quoted in the lane report, not shipped as code). */

/* 9) B561-L4: each sign decodes to its own code on the proportional path, and to '?' on
 * the fixed path (whose result stays below 0x80). */
static void t_signs_own_codes(void) {
  const char* m = "NIDORAN\xE2\x99\x82";
  const char* f = "NIDORAN\xE2\x99\x80";
  unsigned last = 0;
  while (*m) last = ui_ascii_next(&m);
  CHECK(last == 128u, "male sign code: got %u want 128", last);
  last = 0;
  while (*f) last = ui_ascii_next(&f);
  CHECK(last == 129u, "female sign code: got %u want 129", last);
  m = "\xE2\x99\x82"; f = "\xE2\x99\x80";
  CHECK(ui_ascii_next_fixed(&m) == (unsigned)'?' && *m == '\0', "male sign fixed path");
  CHECK(ui_ascii_next_fixed(&f) == (unsigned)'?' && *f == '\0', "female sign fixed path");
  /* the other two U+26xx neighbours (E2 99 81, E2 99 83) are not signs */
  const char* o = "\xE2\x99\x81";
  CHECK(ui_ascii_next(&o) == (unsigned)'?' && *o == '\0', "E2 99 81 is one '?'");
}

/* 10) B561-L4: a cut sequence gives one '?' and the walk never reads past its NUL. The
 * strings sit in a buffer whose byte after the NUL is 0x82 / 0x99, a guard that would
 * turn an over-read into a sign. */
static void t_cut_sequence_guarded(void) {
  char a[4] = { (char)0xE2, '\0', (char)0x99, (char)0x82 };            /* E2 NUL guard */
  char b[5] = { (char)0xE2, (char)0x99, '\0', (char)0x82, (char)0x82 }; /* E2 99 NUL guard */
  const char* p = a;
  CHECK(ui_ascii_next(&p) == (unsigned)'?', "cut E2: want '?'");
  CHECK(p == a + 1, "cut E2: stopped at the NUL, off=%d", (int)(p - a));
  p = b;
  CHECK(ui_ascii_next(&p) == (unsigned)'?', "cut E2 99: want '?'");
  CHECK(p == b + 2, "cut E2 99: stopped at the NUL, off=%d", (int)(p - b));
  char out[8];
  size_t n = ui_ascii_bound(out, sizeof out, b);
  CHECK(n == 1 && out[0] == '?', "cut E2 99 bound: n=%zu", n);
}

/* 11) B561-L4: ui_ascii_bound maps sign -> space, e-acute -> 'e', other -> '?'. */
static void t_bound_sign_space(void) {
  char out[16];
  (void)ui_ascii_bound(out, sizeof out, "a\xE2\x99\x82" "b\xE2\x99\x80" "c\xC3\xA9" "d\xE2\x82\xAC" "e");
  CHECK(strcmp(out, "a b ced?e") == 0, "bound mix: \"%s\"", out);
}

/* 12) B567 f2-12: the ellipsis is ONE '.' on both paths, so a sex sign behind it keeps its
 * cell; a string cut after E2 or E2 80 gives one '?' and stops at its NUL. */
static void t_ellipsis_one_dot(void) {
  char out[16];
  size_t n = ui_ascii_bound(out, sizeof out, "A\xE2\x80\xA6\xE2\x99\x82" "B");
  CHECK(n == 4 && strcmp(out, "A. B") == 0, "ellipsis then male sign: n=%zu \"%s\"", n, out);
  const char* p = "\xE2\x80\xA6";
  CHECK(ui_ascii_next(&p) == (unsigned)'.' && *p == '\0', "ellipsis, proportional path");
  p = "\xE2\x80\xA6";
  CHECK(ui_ascii_next_fixed(&p) == (unsigned)'.' && *p == '\0', "ellipsis, fixed path");
  char a[4] = { (char)0xE2, '\0', (char)0x80, (char)0xA6 };              /* E2 NUL guard */
  char b[5] = { (char)0xE2, (char)0x80, '\0', (char)0xA6, (char)0xA6 };  /* E2 80 NUL guard */
  p = a;
  CHECK(ui_ascii_next(&p) == (unsigned)'?' && p == a + 1, "cut E2 before ellipsis");
  p = b;
  CHECK(ui_ascii_next(&p) == (unsigned)'?' && p == b + 2, "cut E2 80: off=%d", (int)(p - b));
}

int main(void) {
  t_ascii_untouched();
  t_eacute_one_byte();
  t_next_eacute_127_on_proportional_path();
  t_gender_signs_one_qmark();
  t_truncated_sequence_safe();
  t_sweep_0x00_0xff();
  t_truncation_keeps_nul();
  t_null_guards();
  t_next_matches_old_pnext_contract();
  t_signs_own_codes();
  t_cut_sequence_guarded();
  t_bound_sign_space();
  t_ellipsis_one_dot();

  if (fail) { printf("host_ui_ascii_test: FAILED\n"); return 1; }
  printf("host_ui_ascii_test: all checks passed\n");
  return 0;
}

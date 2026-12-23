/* See ui_ascii.h for the contract and why this exists (BACKLOG #222). */
#include "ui_ascii.h"

/* Shared walk: decode one glyph from *ps, advancing *ps past the bytes it consumed.
 * `eacute_glyph` is the code the C3 A9 (e-acute) pair collapses to -- callers pick it
 * per target font (see ui_ascii_next / ui_ascii_next_fixed below). */
static unsigned ascii_next_impl(const char** ps, unsigned eacute_glyph) {
  const unsigned char* p = (const unsigned char*)*ps;
  unsigned c = *p++;
  if (c == 0xC3u && *p == 0xA9u) { c = eacute_glyph; p++; }
  else if (c == 0xE2u && p[0] == 0x99u && (p[1] == 0x82u || p[1] == 0x80u)) {
    /* U+2642 male / U+2640 female. Tested byte by byte: p[1] is read only after p[0]
     * matched, so a string cut after E2 or E2 99 never reads past its NUL. */
    c = (p[1] == 0x82u) ? 128u : 129u;
    p += 2;
  }
  else if (c == 0xE2u && p[0] == 0x80u && p[1] == 0xA6u) {
    /* U+2026, the ellipsis: ONE '.', never two -- ui.c's ui_text_signs() places the sex
     * signs by counting glyphs. Byte by byte like the signs above. */
    c = (unsigned)'.';
    p += 2;
  }
  else if (c >= 0x80u) {
    while ((*p & 0xC0u) == 0x80u) p++;
    c = (unsigned)'?';
  }
  *ps = (const char*)p;
  return c;
}

unsigned ui_ascii_next(const char** ps) {
  return ascii_next_impl(ps, 127u);
}

unsigned ui_ascii_next_fixed(const char** ps) {
  unsigned c = ascii_next_impl(ps, (unsigned)'e');
  return (c >= 0x80u) ? (unsigned)'?' : c;
}

size_t ui_ascii_bound(char* out, size_t outcap, const char* in) {
  if (out == NULL || outcap == 0) return 0;
  if (in == NULL) { out[0] = '\0'; return 0; }
  size_t o = 0;
  const char* p = in;
  while (*p != '\0' && o + 1 < outcap) {
    /* The two signs become a SPACE (ui.c plots our own glyph over it); e-acute becomes
     * 'e' and every other code >= 0x80 '?' (ui_ascii_next_fixed). */
    const char* q = p;
    unsigned c = ui_ascii_next(&q);
    if (c == 128u || c == 129u) { c = (unsigned)' '; p = q; }
    else c = ui_ascii_next_fixed(&p);
    out[o++] = (char)c;
  }
  out[o] = '\0';
  return o;
}

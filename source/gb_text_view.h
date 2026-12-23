#pragma once
/* gb_text_view -- a decoded Game Boy name as it is DRAWN. gb_name_decode() spells
 * byte 0xF2 (the decimal-point tile) "{F2}" so that writing a name back stays
 * byte-exact; on screen it is a full stop.
 *
 * Only ever call this on a LOCAL copy that is about to be drawn (or a file-name
 * label) -- never on a field, record or buffer that can be encoded back into a
 * save: "." encodes to 0xE8, a different byte. Pure C, no dependencies. */
#include <string.h>

static inline void gb_text_view(char* s) {
  char* w = s;
  while (*s) {
    if (strncmp(s, "{F2}", 4) == 0) { *w++ = '.'; s += 4; }
    else *w++ = *s++;
  }
  *w = 0;
}

/* B567 f4-20: lay `s` out as two lines of at most `max` cells each (`cols` says how many cells a string takes on the
 * screen), a longer first line preferred. Breaks at a space or after a hyphen; only when that cannot hold the whole
 * text, inside a word with a hyphen, as the game's own two lines do. A text that still cannot fit keeps its whole
 * words. a and b hold `cap` bytes; `s` is shorter than `cap`. */
static inline int gb_text_wrap_letter(char c) {
  return ((unsigned char)c & 0x80) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static inline void gb_text_wrap2(const char* s, int max, int (*cols)(const char*), char* a, char* b, int cap) {
  const int len = (int)strlen(s);
  a[0] = 0; b[0] = 0;
  if (len >= cap) return;
  if (cols(s) <= max) { memcpy(a, s, (size_t)len + 1u); return; }
  for (int mid = 0; mid < 2; mid++)                     /* 0: clean breaks only; 1: inside a word too */
    for (int i = len - 1; i > 0; i--) {
      if (((unsigned char)s[i] & 0xC0) == 0x80) continue;                  /* never inside a UTF-8 character */
      const int space = s[i] == ' ', hyphen = s[i - 1] == '-';
      const int inner = !space && !hyphen && i >= 2 && i + 1 < len && gb_text_wrap_letter(s[i - 2]) &&
                        gb_text_wrap_letter(s[i - 1]) && gb_text_wrap_letter(s[i]) && gb_text_wrap_letter(s[i + 1]);
      if (!space && !hyphen && !(mid && inner)) continue;
      if (i + 2 > cap) continue;
      memcpy(a, s, (size_t)i);
      if (!space && !hyphen) a[i] = '-';
      a[i + (!space && !hyphen)] = 0;
      const char* rest = s + i + space;
      if (cols(a) <= max && cols(rest) <= max) { memcpy(b, rest, strlen(rest) + 1u); return; }
    }
  char* line = a;                                       /* too long for two lines: whole words, the tail dropped */
  int n = 0;
  a[0] = 0;
  while (*s) {
    while (*s == ' ') s++;
    int w = 0;
    while (s[w] && s[w] != ' ') w++;
    if (!w) break;
    const int at = n;
    if (n) line[n++] = ' ';
    memcpy(line + n, s, (size_t)w);
    n += w;
    line[n] = 0;
    if (cols(line) > max) {
      line[at] = 0;
      if (line == b || at == 0) return;                 /* at == 0: one word wider than a line */
      line = b; n = 0;
      continue;
    }
    s += w;
  }
}

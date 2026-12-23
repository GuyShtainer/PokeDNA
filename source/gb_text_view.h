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

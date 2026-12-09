#include <string.h>
#include "pdna_gbplace.h"
#include "pdna_gbregion.h"   /* gbrgn2_landmark_of_map */
#include "gb_edit.h"         /* gb_name_decode */

bool gbplace_name(const RomGbTown* t, const RomGbMap2* g2, uint8_t gen, uint8_t a, uint8_t b, uint8_t room, char* out) {
  uint16_t np = 0;
  if (!t || !out || t->gen != gen) return false;
  if (gen == 1u) {
    uint8_t x, y;
    if (!rgt1_entry(t, a, &x, &y, &np)) return false;
  } else {
    uint8_t lm; int16_t px, py;
    if (!g2 || !gbrgn2_landmark_of_map(g2, a, b, &lm) || !rgt2_landmark(t, lm, &px, &py, &np)) return false;
  }
  uint8_t raw[24];
  uint8_t n = rgt_name_raw(t, np, raw, (uint8_t)sizeof raw);
  if (n == 0u) return false;
  if (room > GBPLACE_GLYPHS) room = GBPLACE_GLYPHS;
  if (room < 2u) room = 2u;
  bool cut = n > room;
  if (cut) n = (uint8_t)(room - 1u);
  for (uint8_t i = 0; i < n; i++)
    if (raw[i] == 0x1Fu) raw[i] = 0x7Fu;   /* Gold/Silver's word gap, drawn as a space (as the Town Map view does) */
  int len = gb_name_decode(gen, out, GBPLACE_BUF - 1, raw, n);
  if (len <= 0) return false;
  if (cut) { out[len] = '~'; out[len + 1] = 0; }
  return true;
}

/* B568 oracle: rom_gbtown as it was at 4fe3d8b0 (frozen copy beside this file), public names prefixed old_. */
#include "rename.h"
#include "rom_gbtown.c"
#include "hits.h"

/* rom_gbtown's matchers returned bool at 4fe3d8b0 */
#define AS_INT(f) static int i_##f(const uint8_t* w) { return f(w); }
AS_INT(cb_g1_ext) AS_INT(cb_g1_rle) AS_INT(cb_g1_tiles) AS_INT(cb_g2_lm) AS_INT(cb_g2_maps) AS_INT(cb_g2_gfx)
unsigned old_hits_gbtown(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per) {
  static const HitRule R[] = {
    { i_cb_g1_ext, G1_INT_LOOK }, { i_cb_g1_rle, 9 }, { i_cb_g1_tiles, 11 }, { i_cb_g2_lm, G2_LM_LOOK },
    { i_cb_g2_maps, 2 * RGT2_MAP_CELLS + 2 }, { i_cb_g2_gfx, 10 },
  };
  return b568_hits(R, sizeof R / sizeof R[0], rom, n, out, max, per);
}

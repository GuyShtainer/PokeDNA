/* B568 oracle: rom_gbmap2 as it was at 4fe3d8b0 (frozen copy beside this file), public names prefixed old_. */
#include "rename.h"
#include "rom_gbmap2.c"
#include "hits.h"

unsigned old_hits_gbmap2(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per) {
  static const HitRule R[] = {
    { cb_a1, A1_LOOK }, { cb_a2, A2_LOOK }, { cb_a3, A3_LOOK }, { cb_scene, SCENE_LOOK }, { cb_spr_copy, SPR_COPY_LOOK },
    { cb_spr_fn, SPR_FN_LOOK }, { cb_palmap, CB_PALMAP_LOOK }, { cb_env1, CB_ENV1_LOOK }, { cb_env2, CB_ENV2_LOOK },
  };
  return b568_hits(R, sizeof R / sizeof R[0], rom, n, out, max, per);
}

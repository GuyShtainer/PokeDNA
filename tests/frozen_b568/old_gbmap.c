/* B568 oracle: rom_gbmap as it was at 4fe3d8b0 (frozen copy beside this file), public names prefixed old_. */
#include "rename.h"
#include "rom_gbmap.c"
#include "hits.h"

unsigned old_hits_gbmap(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per) {
  static const HitRule R[] = {
    { cb_banks, 14 }, { cb_hdr, 3 }, { cb_ts, 12 }, { cb_song, SONG_PRE + 14 }, { cb_wild, 28 }, { cb_togg, 15 },
    { cb_spr_r, 17 }, { cb_spr_y, 16 }, { cb_cnt_y, 10 }, { cb_set_r, 18 }, { cb_set_y, 19 },
    { cb_split, SPL_LOOK }, { cb_hid, HID_LOOK },
  };
  return b568_hits(R, sizeof R / sizeof R[0], rom, n, out, max, per);
}

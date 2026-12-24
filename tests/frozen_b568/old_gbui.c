/* B568 oracle: rom_gbui as it was at 4fe3d8b0 (frozen copy beside this file), public names prefixed old_. */
#include "rename.h"
#include "rom_gbui.c"
#include "hits.h"

unsigned old_hits_gbui(const uint8_t* rom, uint32_t n, Hit* out, unsigned max, unsigned per) {
  static const HitRule R[] = {
    { g1_font_cb, 18 }, { g1_textbox_cb, 18 }, { g1_cardframe_cb, 33 }, { g1_badges_cb, 8 }, { g1_playerpic_cb, 6 },
    { g1_keyitem_cb, 17 }, { g2_frame_cb, 22 }, { g2_badgeleader_cb, 22 }, { g2_cardpic_cm_cb, 33 },
    { g2_cardpic_gold_cb, 26 }, { g2_pack_cb, 8 },
  };
  return b568_hits(R, sizeof R / sizeof R[0], rom, n, out, max, per);
}

/* P471 B1: item destination rows + the give-target rule. Pure C (stdint/string only). */
#include <stddef.h>
#include "item_home.h"
#include "gen3_to_gb.h"
#include "gen3_clip.h"      /* g3_item_is_mail */
#include "item_map_g2g3.h"  /* item_g3_to_g2 */
#include "gb_edit.h"        /* GB_GEN1 / GB_GEN2 */

G3GbItemDests g3gb_item_dests(uint8_t dst_gen, uint16_t g3_item, bool bag_room, bool pc_room,
                              bool parcel_room, bool bank_has_target) {
  G3GbItemDests d = {0, 0, 0};
  uint8_t gb = 0;
  bool caseA = false;

  if (g3_item == 0) return d;
  if (dst_gen == GB_GEN2) {
    gb = item_g3_to_g2(g3_item);
    caseA = (gb != 0);
  } else if (dst_gen == GB_GEN1) {
    gb = g3gb_item_to_gb1(g3_item);
  } else {
    return d;                                   /* unknown generation: no rows */
  }

  if (gb != 0) {
    d.gb_item = gb;
    if (caseA) d.listed = (uint8_t)(d.listed | ITEMDST_KEEP);
    d.listed = (uint8_t)(d.listed | ITEMDST_BAG | ITEMDST_PC | ITEMDST_BANKMON | ITEMDST_G3PCMON);
    if (caseA) d.enabled = (uint8_t)(d.enabled | ITEMDST_KEEP);
    if (bag_room) d.enabled = (uint8_t)(d.enabled | ITEMDST_BAG);
    if (pc_room) d.enabled = (uint8_t)(d.enabled | ITEMDST_PC);
  } else {                                      /* no counterpart: Gen-1 E, Gen-2 E */
    d.listed = (uint8_t)(ITEMDST_G3BAG | ITEMDST_G3PC | ITEMDST_G3PCMON | ITEMDST_BANKMON);
    if (parcel_room) d.enabled = (uint8_t)(d.enabled | ITEMDST_G3BAG | ITEMDST_G3PC);
  }
  if (bank_has_target) d.enabled = (uint8_t)(d.enabled | ITEMDST_BANKMON);
  if (parcel_room) d.enabled = (uint8_t)(d.enabled | ITEMDST_G3PCMON);
  if (g3_item_is_mail(g3_item))
    d.enabled = (uint8_t)(d.enabled & ~(ITEMDST_BANKMON | ITEMDST_G3PCMON));
  d.enabled = (uint8_t)(d.enabled & d.listed);
  return d;
}

int g3gb_item_dest_rows(const G3GbItemDests* d, uint8_t rows[7]) {
  static const uint8_t k_gb[5] = { ITEMDST_KEEP, ITEMDST_BAG, ITEMDST_PC, ITEMDST_BANKMON, ITEMDST_G3PCMON };
  static const uint8_t k_e[4] = { ITEMDST_G3BAG, ITEMDST_G3PC, ITEMDST_G3PCMON, ITEMDST_BANKMON };
  int n = 0;
  if (d == NULL || rows == NULL) return 0;
  if (d->listed & ITEMDST_G3BAG) {
    for (int i = 0; i < 4; i++) if (d->listed & k_e[i]) rows[n++] = k_e[i];
  } else {
    for (int i = 0; i < 5; i++) if (d->listed & k_gb[i]) rows[n++] = k_gb[i];
  }
  return n;
}

bool item_give_target_ok(bool cell_is_gen3_mon, bool is_native, bool is_egg, uint16_t held_item,
                         bool pending_delete, bool is_source, uint16_t give_item) {
  if (!cell_is_gen3_mon || is_native || is_egg) return false;
  if (held_item != 0 || pending_delete || is_source) return false;
  if (g3_item_is_mail(give_item)) return false;
  return true;
}

/* P470-GBRET (B468/B485, review M2): xr_slot_is_entry's three answers.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_xrslot_test.c \
 *      source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gb_fields.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen12_convert.c \
 *      source/gen3_save.c source/gen3_mon.c source/gen3_box.c source/gen3_edit.c \
 *      source/gen3_daycare.c source/data_tables.c source/evolutions.c \
 *      source/gb_edit.c source/gen1_save.c source/gen2_save.c \
 *      source/gen1_write.c source/gen2_write.c source/gb_session.c \
 *      source/xfer_rec.c source/bank_restore.c source/item_map_g2g3.c \
 *      source/gb_moves_legal.c -o /tmp/hxrslot && /tmp/hxrslot
 *
 * The landed mon -> PRESENT. A slot whose key and resolver match but is NOT what PokeDNA wrote (another species / nickname, lower EXP
 * than written) -> UNSURE (the caller writes nothing). A slot another entry of the same file owns, or another key -> NOT. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "gen3_to_gb.h"
#include "gb_sidecar.h"
#include "xfer_rec.h"
#include "gen3_edit.h"
#include "gen3_mon.h"

static int g_check = 0, g_fail = 0;
#define CHECK(c, ...) do { g_check++; if (!(c)) { g_fail++; printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t key_of(const GbEditMon* m) {
  uint8_t dv4[4] = { gb_get_dv(m, GB_ATK), gb_get_dv(m, GB_DEF), gb_get_dv(m, GB_SPE), gb_get_dv(m, GB_SPC) };
  return gbsc_key(m->gen, gb_get_otid(m), dv4, m->otname);
}

int main(void) {
  uint8_t rec[80]; memset(rec, 0, sizeof rec);
  EditMon em; gen3_edit_load(rec, false, &em);
  em_set_species(&em, 25); em_set_level(&em, 20); gen3_edit_commit(&em, rec);
  GbGen1Base g1base; memset(g1base.base, 50, sizeof g1base.base); g1base.type1 = g1base.type2 = 0x14;
  GbEditMon down; Gen3ToGbLoss loss;
  CHECK(gen3_to_gb(rec, GB_GEN1, true, &g1base, &down, &loss) == G3GB_OK, "the mon converts down");
  uint64_t key = key_of(&down);
  GbscEntry e; gbsc_entry_from(&e, &down, rec, 0);
  uint8_t buf[GBSC_FILE_MAX]; uint32_t len = (uint32_t)gbsc_init(buf, key);
  CHECK(gbsc_add(buf, &len, sizeof buf, &e) == 0, "entry added");

  CHECK(xr_slot_is_entry(buf, len, 0, XR_KIND_G3_HOME, key, &down) == XR_SLOT_PRESENT, "the landed mon is PRESENT");
  CHECK(xr_slot_is_entry(buf, len, 0, XR_KIND_G3_HOME, key ^ 1u, &down) == XR_SLOT_NOT, "another file key is NOT");
  CHECK(xr_slot_is_entry(buf, len, 3, XR_KIND_G3_HOME, key, &down) == XR_SLOT_NOT, "a bad index is NOT");
  CHECK(xr_slot_is_entry(buf, len, 0, XR_KIND_NATIVE_HOME, key, &down) == XR_SLOT_NOT, "another kind is NOT");

  /* B9 / M2: key + resolver (first-match fallback) bind, but the slot is not what was written */
  GbEditMon other = down; other.nick[0] = (uint8_t)(other.nick[0] ^ 0x01u);
  CHECK(xr_slot_is_entry(buf, len, 0, XR_KIND_G3_HOME, key, &other) == XR_SLOT_UNSURE, "a renamed slot is UNSURE, never PRESENT");
  GbscEntry hi = e; hi.exp_written = gb_get_exp(&down) + 5u;
  uint8_t b2[GBSC_FILE_MAX]; uint32_t l2 = (uint32_t)gbsc_init(b2, key); gbsc_add(b2, &l2, sizeof b2, &hi);
  CHECK(xr_slot_is_entry(b2, l2, 0, XR_KIND_G3_HOME, key, &down) == XR_SLOT_UNSURE, "EXP lower than written is UNSURE");
  GbscEntry gr = e; gr.exp_written = (gb_get_exp(&down) > 0) ? gb_get_exp(&down) - 1u : 0u;
  l2 = (uint32_t)gbsc_init(b2, key); gbsc_add(b2, &l2, sizeof b2, &gr);
  CHECK(xr_slot_is_entry(b2, l2, 0, XR_KIND_G3_HOME, key, &down) == XR_SLOT_PRESENT, "EXP higher than written is still PRESENT");
  GbscEntry ev = e; ev.species_written = (uint16_t)(e.species_written + 1u);
  l2 = (uint32_t)gbsc_init(b2, key); gbsc_add(b2, &l2, sizeof b2, &ev);
  CHECK(xr_slot_is_entry(b2, l2, 0, XR_KIND_G3_HOME, key, &down) == XR_SLOT_UNSURE, "another species (an evolved / different mon) is UNSURE");

  /* two entries, same key: the slot whose species the resolver binds to entry 1 is NOT entry 0 */
  GbscEntry two = e; two.species_written = (uint16_t)(e.species_written + 1u);
  l2 = (uint32_t)gbsc_init(b2, key); gbsc_add(b2, &l2, sizeof b2, &e); gbsc_add(b2, &l2, sizeof b2, &two);
  CHECK(xr_slot_is_entry(b2, l2, 1, XR_KIND_G3_HOME, key, &down) == XR_SLOT_NOT, "the resolver binds the slot to entry 0, so entry 1 is NOT");
  CHECK(xr_slot_is_entry(b2, l2, 0, XR_KIND_G3_HOME, key, &down) == XR_SLOT_PRESENT, "entry 0 is PRESENT");
  /* B491: NATIVE_HOME binds by entry. Two entries, same fingerprint and species, the slot exactly entry 1 -> entry 1 PRESENT */
  GbscEntry n0 = e, n1 = e; n0.kind = n1.kind = XR_KIND_NATIVE_HOME;
  l2 = (uint32_t)gbsc_init(b2, key); gbsc_add(b2, &l2, sizeof b2, &n0); gbsc_add(b2, &l2, sizeof b2, &n1);
  CHECK(xr_slot_is_entry(b2, l2, 1, XR_KIND_NATIVE_HOME, key, &down) == XR_SLOT_PRESENT, "B491: a twin NATIVE entry 1 is PRESENT for its own slot");
  /* species A at entry 0, B at entry 1, same fingerprint, the slot exactly entry 1 -> idx 0 NOT (F6), idx 1 PRESENT */
  GbscEntry nb = n1; nb.species_written = (uint16_t)(e.species_written + 1u);
  l2 = (uint32_t)gbsc_init(b2, key); gbsc_add(b2, &l2, sizeof b2, &nb); gbsc_add(b2, &l2, sizeof b2, &n1);
  CHECK(xr_slot_is_entry(b2, l2, 0, XR_KIND_NATIVE_HOME, key, &down) == XR_SLOT_NOT, "B491/F6: species-B entry 0 is NOT for a species-A slot owned by entry 1");
  CHECK(xr_slot_is_entry(b2, l2, 1, XR_KIND_NATIVE_HOME, key, &down) == XR_SLOT_PRESENT, "B491: entry 1 is PRESENT");
  printf("host_xrslot_test: %d checks, %d failed\n", g_check, g_fail);
  return g_fail ? 1 : 0;
}

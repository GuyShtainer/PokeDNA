/* B509-L2: the Gen-2 list keys over the live session (see gb_mlkeys.h). Pure C. */
#include "gb_mlkeys.h"
#include "gb_flags_rw.h"
#include "gb_fields.h"

#define DAILY_FRUIT_BIT 4u   /* wDailyFlags1 bit 4: the fruit trees were reset today (the game's day marker) */

GbField gbml2_key_field(uint16_t key) {
  if (key < GBML2_FLAGS) return GBF_EVENT_FLAGS_BASE_G2;
  if (key < GBML2_FRUIT_BASE) return GBF_DAILY_FLAGS_G2;
  if (key < GBML2_KEYS) return GBF_FRUIT_TREES_G2;
  return GBF_FIELD_COUNT;
}

bool gbml2_key_get(const GbSession* s, GbGame g, uint16_t key) {
  if (key < GBML2_FLAGS) return gbfl_get(s, g, key);
  if (key < GBML2_FRUIT_BASE) return gbfl_get_in(s, g, GBF_DAILY_FLAGS_G2, (uint16_t)(key - GBML2_DAILY_BASE));
  if (key < GBML2_KEYS)
    return gbfl_get_in(s, g, GBF_DAILY_FLAGS_G2, DAILY_FRUIT_BIT) &&
           gbfl_get_in(s, g, GBF_FRUIT_TREES_G2, (uint16_t)(key - GBML2_FRUIT_BASE));
  return false;
}

bool gbml2_key_editable_m(GbGame g, uint16_t key, bool fruit_measured) {
  if (key < GBML2_FLAGS) return true;
  if (key >= GBML2_KEYS) return false;
  if (key >= GBML2_FRUIT_BASE && !fruit_measured) return false;
  return g == GBF_G_CRYSTAL || GBML2_GS_DAILY_MEASURED;
}

bool gbml2_key_editable(GbGame g, uint16_t key) {
  return gbml2_key_editable_m(g, key, GBML2_FRUIT_MEASURED != 0);
}

/* The game's morning reset of the fruit trees: zero the 4 tree bytes, then set the day marker. */
static GbsStatus fruit_reset(GbSession* s, GbGame g) {
  for (uint16_t b = 0; b < GBML2_FRUIT_BITS; b++) {
    GbsStatus st = gbfl_set_in(s, g, GBF_FRUIT_TREES_G2, b, false);
    if (st != GBS_OK) return st;
  }
  return gbfl_set_in(s, g, GBF_DAILY_FLAGS_G2, DAILY_FRUIT_BIT, true);
}

static GbsStatus fruit_set(GbSession* s, GbGame g, uint16_t bit, bool v) {
  if (!v) return gbfl_set_in(s, g, GBF_FRUIT_TREES_G2, bit, false);
  if (!gbfl_get_in(s, g, GBF_DAILY_FLAGS_G2, DAILY_FRUIT_BIT)) {
    GbsStatus st = fruit_reset(s, g);
    if (st != GBS_OK) return st;
  }
  return gbfl_set_in(s, g, GBF_FRUIT_TREES_G2, bit, true);
}

GbsStatus gbml2_key_set(GbSession* s, GbGame g, uint16_t key, bool v) {
  if (!gbml2_key_editable(g, key)) return GBS_ERR_ARG;
  if (key < GBML2_FLAGS) return gbfl_set(s, g, key, v);
  if (key < GBML2_FRUIT_BASE) return gbfl_set_in(s, g, GBF_DAILY_FLAGS_G2, (uint16_t)(key - GBML2_DAILY_BASE), v);
  return fruit_set(s, g, (uint16_t)(key - GBML2_FRUIT_BASE), v);
}

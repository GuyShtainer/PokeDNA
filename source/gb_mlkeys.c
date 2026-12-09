/* B509-L2: the Gen-2 list keys over the live session (see gb_mlkeys.h). Pure C. */
#include "gb_mlkeys.h"
#include "gb_flags_rw.h"
#include "gb_fields.h"

bool gbml2_key_get(const GbSession* s, GbGame g, uint16_t key) {
  if (key < GBML2_FLAGS) return gbfl_get(s, g, key);
  if (key < GBML2_KEYS) return gbfl_get_in(s, g, GBF_DAILY_FLAGS_G2, (uint16_t)(key - GBML2_DAILY_BASE));
  return false;
}

bool gbml2_key_editable(GbGame g, uint16_t key) {
  if (key < GBML2_FLAGS) return true;
  if (key >= GBML2_KEYS) return false;
  return g == GBF_G_CRYSTAL || GBML2_GS_DAILY_MEASURED;
}

GbsStatus gbml2_key_set(GbSession* s, GbGame g, uint16_t key, bool v) {
  if (!gbml2_key_editable(g, key)) return GBS_ERR_ARG;
  if (key < GBML2_FLAGS) return gbfl_set(s, g, key, v);
  return gbfl_set_in(s, g, GBF_DAILY_FLAGS_G2, (uint16_t)(key - GBML2_DAILY_BASE), v);
}

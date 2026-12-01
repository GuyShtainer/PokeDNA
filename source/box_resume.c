/* box_resume.c -- P452-A pure decisions; see box_resume.h. */
#include "box_resume.h"

uint32_t bres_sum(const uint32_t* p, uint32_t words) {
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < words; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

int bres_exit_valid(int frame, int pend, int chunk_on, int any_covered, int unverified_swap) {
  return frame == 0 && pend == 0 && !chunk_on && !any_covered && !unverified_swap;
}

int bres_enter_keep(const BoxResume* r, uint16_t epoch) {
  if (!r) return 0;
  return r->valid && r->epoch == epoch;
}

int bres_first_load_allow(const BoxResume* r, uint16_t epoch, uint32_t vram_sum) {
  return bres_enter_keep(r, epoch) && r->sum == vram_sum;
}

int bres_gen_ok(int known, uint16_t stored, uint16_t cur_after_acquire) {
  return known && (uint16_t)(stored + 1u) == cur_after_acquire;
}

int bres_slot_skip(int kept_occ, uint16_t kept_species, uint8_t kept_form, uint8_t kept_egg,
                   uint16_t new_species, uint8_t new_form, int new_egg) {
  if (!kept_occ) return 0;
  if (new_egg) return kept_egg != 0;
  if (!new_species) return 0;                       /* an empty slot is never a skip */
  return !kept_egg && kept_species == new_species && kept_form == new_form;
}

int bres_skip_cheap(int pose_ok, int cache_bit) {
  if (!pose_ok) return -1;
  return cache_bit ? 0 : 1;
}

int bres_wp_hit(const WpCacheHdr* h, uint16_t epoch, uint16_t wp, int trusted,
                uint32_t payload_fnv) {
  if (!h || !trusted) return 0;
  return h->magic == BRES_WP_MAGIC && h->epoch == epoch && h->wp == wp && h->fnv == payload_fnv;
}

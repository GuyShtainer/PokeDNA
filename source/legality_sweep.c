#include "legality_sweep.h"
#include "gen3_legality2.h"

int sweep_before(const SwHit* a, const SwHit* b) {
  uint8_t ra = pk2_grade_rank(a->grade), rb = pk2_grade_rank(b->grade);
  if (ra != rb)             return ra > rb;
  if (a->ninv != b->ninv)   return a->ninv > b->ninv;
  if (a->nsus != b->nsus)   return a->nsus > b->nsus;
  return a->slot < b->slot;
}

void sweep_sort(SwHit* h, int n) {
  for (int i = 1; i < n; i++) {
    SwHit k = h[i];
    int j = i - 1;
    while (j >= 0 && sweep_before(&k, &h[j])) { h[j + 1] = h[j]; j--; }
    h[j + 1] = k;
  }
}

int sweep_lists(uint8_t grade) { return pk2_grade_rank(grade) >= pk2_grade_rank(PK2_QUESTIONABLE); }

int sweep_skips_cell(const uint8_t rec80[BC_CELL_BYTES]) { return bc_is_native(rec80) ? 1 : 0; }

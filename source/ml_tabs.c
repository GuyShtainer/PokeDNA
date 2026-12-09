/* The People lists' eight tabs (B509). Pure C: no ROM, no GBA headers; see pdna_maplist.h. */
#include "pdna_maplist.h"

/* list, kind (kind 0 = the whole list; 1-5 = People group 0-4: people, pokemon, trees+rocks, dolls, other). */
static const struct { uint8_t list, kind; } k_tabs[PDNA_ML_TABS] = {
  {0, 0}, {1, 0}, {2, 0}, {3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 5},
};

int ml_tab_list(int tab) { return (tab >= 0 && tab < PDNA_ML_TABS) ? (int)k_tabs[tab].list : -1; }
int ml_tab_kind(int tab) { return (tab >= 0 && tab < PDNA_ML_TABS) ? (int)k_tabs[tab].kind : 0; }

int ml_tab_next(int cur, int dir, const uint16_t counts[PDNA_ML_TABS]) {
  if (!counts || cur < 0 || cur >= PDNA_ML_TABS || (dir != 1 && dir != -1)) return 0;
  for (int step = 1; step < PDNA_ML_TABS; step++) {
    int t = (cur + dir * step + PDNA_ML_TABS * PDNA_ML_TABS) % PDNA_ML_TABS;
    if (counts[t]) return t;
  }
  return cur;
}

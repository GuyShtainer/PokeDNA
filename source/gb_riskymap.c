/* Risky-map table + save-state reader -- see gb_riskymap.h. Pure C, no tonc, no GBA headers.
 * The rows are numbers only (map ids, class, reason, component), measured per the P472
 * cross-map trace (docs/P472-lanes/tr/reachable-maps.tsv); the four force-bike-road
 * REFUSE rows per game are WARN + GBRISK_R_BIKE_ROAD here. */
#include "gb_riskymap.h"
#include "gb_fields.h"
#include "gb_flags.h"
#include "gb_edit.h"

typedef struct { uint8_t group, number, cls, reason, comp; } RiskRow;

static const RiskRow k_red[36] = {
  {0, 0, 1, 1, 1},
  {0, 1, 1, 1, 1},
  {0, 2, 1, 1, 1},
  {0, 3, 1, 1, 1},
  {0, 4, 0, 0, 1},
  {0, 5, 1, 1, 1},
  {0, 6, 0, 0, 1},
  {0, 7, 0, 0, 1},
  {0, 8, 1, 1, 1},
  {0, 9, 0, 0, 1},
  {0, 10, 0, 0, 1},
  {0, 12, 0, 0, 1},
  {0, 13, 0, 0, 1},
  {0, 14, 0, 0, 1},
  {0, 15, 0, 0, 1},
  {0, 16, 0, 0, 1},
  {0, 17, 0, 0, 1},
  {0, 18, 1, 1, 1},
  {0, 19, 0, 0, 1},
  {0, 20, 0, 0, 1},
  {0, 21, 0, 0, 1},
  {0, 22, 0, 0, 1},
  {0, 23, 1, 1, 1},
  {0, 24, 0, 0, 1},
  {0, 25, 0, 0, 1},
  {0, 26, 0, 0, 1},
  {0, 27, 1, 2, 1},
  {0, 28, 0, 0, 1},
  {0, 29, 1, 2, 1},
  {0, 30, 0, 0, 1},
  {0, 31, 1, 1, 1},
  {0, 32, 0, 0, 1},
  {0, 33, 1, 1, 1},
  {0, 34, 1, 1, 1},
  {0, 35, 1, 1, 1},
  {0, 36, 0, 0, 1},
};
static const RiskRow k_yellow[36] = {
  {0, 0, 1, 1, 1},
  {0, 1, 1, 1, 1},
  {0, 2, 1, 1, 1},
  {0, 3, 1, 1, 1},
  {0, 4, 0, 0, 1},
  {0, 5, 1, 1, 1},
  {0, 6, 0, 0, 1},
  {0, 7, 0, 0, 1},
  {0, 8, 1, 1, 1},
  {0, 9, 0, 0, 1},
  {0, 10, 0, 0, 1},
  {0, 12, 0, 0, 1},
  {0, 13, 0, 0, 1},
  {0, 14, 0, 0, 1},
  {0, 15, 0, 0, 1},
  {0, 16, 0, 0, 1},
  {0, 17, 0, 0, 1},
  {0, 18, 1, 1, 1},
  {0, 19, 0, 0, 1},
  {0, 20, 0, 0, 1},
  {0, 21, 0, 0, 1},
  {0, 22, 0, 0, 1},
  {0, 23, 1, 1, 1},
  {0, 24, 0, 0, 1},
  {0, 25, 0, 0, 1},
  {0, 26, 0, 0, 1},
  {0, 27, 1, 2, 1},
  {0, 28, 0, 0, 1},
  {0, 29, 1, 2, 1},
  {0, 30, 0, 0, 1},
  {0, 31, 1, 1, 1},
  {0, 32, 0, 0, 1},
  {0, 33, 1, 1, 1},
  {0, 34, 1, 1, 1},
  {0, 35, 1, 1, 1},
  {0, 36, 0, 0, 1},
};
static const RiskRow k_gold[68] = {
  {1, 12, 0, 0, 1},
  {1, 13, 0, 0, 1},
  {1, 14, 1, 1, 1},
  {2, 5, 0, 0, 1},
  {2, 6, 0, 0, 1},
  {2, 7, 1, 1, 1},
  {4, 9, 0, 0, 1},
  {5, 8, 0, 0, 1},
  {5, 9, 0, 0, 1},
  {5, 10, 0, 0, 1},
  {6, 5, 0, 0, 2},
  {6, 6, 0, 0, 2},
  {6, 7, 0, 0, 2},
  {6, 8, 0, 0, 2},
  {7, 12, 0, 0, 2},
  {7, 13, 0, 0, 2},
  {7, 14, 0, 0, 2},
  {7, 15, 1, 1, 2},
  {7, 16, 1, 1, 2},
  {7, 17, 1, 1, 2},
  {8, 6, 0, 0, 1},
  {8, 7, 1, 1, 1},
  {9, 5, 1, 1, 1},
  {9, 6, 1, 1, 1},
  {10, 1, 1, 1, 1},
  {10, 2, 0, 0, 1},
  {10, 3, 1, 1, 1},
  {10, 4, 0, 0, 1},
  {10, 5, 0, 0, 1},
  {11, 1, 1, 1, 1},
  {11, 2, 1, 1, 1},
  {12, 1, 0, 0, 2},
  {12, 2, 0, 0, 2},
  {12, 3, 1, 1, 2},
  {13, 1, 0, 0, 2},
  {13, 2, 1, 1, 2},
  {14, 1, 0, 0, 2},
  {14, 2, 0, 0, 2},
  {17, 1, 0, 0, 2},
  {17, 2, 0, 0, 2},
  {17, 3, 0, 0, 2},
  {17, 4, 0, 0, 2},
  {17, 5, 1, 1, 2},
  {18, 1, 0, 0, 2},
  {18, 2, 0, 0, 2},
  {18, 3, 0, 0, 2},
  {18, 4, 1, 1, 2},
  {19, 1, 0, 0, 3},
  {19, 2, 0, 0, 3},
  {21, 1, 0, 0, 2},
  {21, 2, 1, 2, 2},
  {21, 3, 1, 2, 2},
  {21, 4, 1, 1, 2},
  {22, 1, 0, 0, 1},
  {22, 2, 0, 0, 1},
  {22, 3, 0, 0, 1},
  {23, 1, 0, 0, 2},
  {23, 2, 0, 0, 2},
  {23, 3, 0, 0, 2},
  {24, 1, 1, 1, 1},
  {24, 2, 1, 1, 1},
  {24, 3, 1, 1, 1},
  {24, 4, 1, 1, 1},
  {25, 1, 1, 1, 2},
  {25, 2, 0, 0, 2},
  {26, 1, 0, 0, 1},
  {26, 2, 0, 0, 1},
  {26, 3, 1, 1, 1},
};
static const RiskRow k_crystal[68] = {
  {1, 12, 0, 0, 1},
  {1, 13, 0, 0, 1},
  {1, 14, 1, 1, 1},
  {2, 5, 1, 1, 1},
  {2, 6, 0, 0, 1},
  {2, 7, 1, 1, 1},
  {4, 9, 0, 0, 1},
  {5, 8, 0, 0, 1},
  {5, 9, 0, 0, 1},
  {5, 10, 0, 0, 1},
  {6, 5, 0, 0, 2},
  {6, 6, 0, 0, 2},
  {6, 7, 0, 0, 2},
  {6, 8, 0, 0, 2},
  {7, 12, 0, 0, 2},
  {7, 13, 0, 0, 2},
  {7, 14, 0, 0, 2},
  {7, 15, 1, 1, 2},
  {7, 16, 1, 1, 2},
  {7, 17, 1, 1, 2},
  {8, 6, 0, 0, 1},
  {8, 7, 1, 1, 1},
  {9, 5, 1, 1, 1},
  {9, 6, 1, 1, 1},
  {10, 1, 1, 1, 1},
  {10, 2, 0, 0, 1},
  {10, 3, 1, 1, 1},
  {10, 4, 0, 0, 1},
  {10, 5, 0, 0, 1},
  {11, 1, 1, 1, 1},
  {11, 2, 1, 1, 1},
  {12, 1, 0, 0, 2},
  {12, 2, 0, 0, 2},
  {12, 3, 1, 1, 2},
  {13, 1, 0, 0, 2},
  {13, 2, 1, 1, 2},
  {14, 1, 0, 0, 2},
  {14, 2, 0, 0, 2},
  {17, 1, 0, 0, 2},
  {17, 2, 0, 0, 2},
  {17, 3, 0, 0, 2},
  {17, 4, 0, 0, 2},
  {17, 5, 1, 1, 2},
  {18, 1, 0, 0, 2},
  {18, 2, 0, 0, 2},
  {18, 3, 0, 0, 2},
  {18, 4, 1, 1, 2},
  {19, 1, 0, 0, 3},
  {19, 2, 0, 0, 3},
  {21, 1, 0, 0, 2},
  {21, 2, 1, 2, 2},
  {21, 3, 1, 2, 2},
  {21, 4, 1, 1, 2},
  {22, 1, 0, 0, 1},
  {22, 2, 0, 0, 1},
  {22, 3, 1, 1, 1},
  {23, 1, 0, 0, 2},
  {23, 2, 0, 0, 2},
  {23, 3, 0, 0, 2},
  {24, 1, 1, 1, 1},
  {24, 2, 1, 1, 1},
  {24, 3, 1, 1, 1},
  {24, 4, 1, 1, 1},
  {25, 1, 1, 1, 2},
  {25, 2, 0, 0, 2},
  {26, 1, 0, 0, 1},
  {26, 2, 0, 0, 1},
  {26, 3, 1, 1, 1},
};

typedef struct { const RiskRow* rows; uint8_t n; } RiskTable;

static const RiskTable k_tables[GBF_G_COUNT] = {
  [GBF_G_RED]     = { k_red,     (uint8_t)(sizeof k_red / sizeof k_red[0]) },
  [GBF_G_YELLOW]  = { k_yellow,  (uint8_t)(sizeof k_yellow / sizeof k_yellow[0]) },
  [GBF_G_GS]      = { k_gold,    (uint8_t)(sizeof k_gold / sizeof k_gold[0]) },
  [GBF_G_CRYSTAL] = { k_crystal, (uint8_t)(sizeof k_crystal / sizeof k_crystal[0]) },
};

static const RiskRow* find_row(uint8_t game, uint8_t group, uint8_t number) {
  if (game >= GBF_G_COUNT) return 0;
  const RiskTable* t = &k_tables[game];
  for (uint8_t i = 0; i < t->n; i++)   /* n <= 68 */
    if (t->rows[i].group == group && t->rows[i].number == number) return &t->rows[i];
  return 0;
}

bool gbrisky_map(uint8_t game, uint8_t group, uint8_t number, GbRiskMap* out) {
  const RiskRow* r = find_row(game, group, number);
  if (!r || !out) return false;
  out->cls = r->cls; out->reason = r->reason; out->comp = r->comp;
  return true;
}

bool gbrisky_joined(uint8_t game, uint8_t g1, uint8_t n1, uint8_t g2, uint8_t n2) {
  const RiskRow* a = find_row(game, g1, n1);
  const RiskRow* b = find_row(game, g2, n2);
  return a && b && a->comp == b->comp;
}

static int read_u8(GbSession* s, GbGame g, GbField f, uint8_t* v) {
  uint32_t off = gbf_off(g, f);
  if (off == 0) return GBS_ERR_ARG;
  return (int)gbs_read_field(s, off, v, 1);
}

static int state_gen1(GbSession* s, uint8_t* mask) {
  uint8_t v = 0;
  int st = read_u8(s, GBF_G_RED, GBF_G1_WALK_BIKE_SURF, &v);   /* Red/Yellow share every offset */
  if (st != GBS_OK) return st;
  if (v == 2) *mask |= GBRISK_ST_SURF;
  int bit = gbfl_safari_zone_flag(GBF_G_RED);
  uint32_t base = gbf_off(GBF_G_RED, GBF_EVENT_FLAGS_BASE);
  if (bit < 0 || base == 0) return GBS_ERR_ARG;
  st = (int)gbs_read_field(s, base + ((uint32_t)bit >> 3), &v, 1);
  if (st != GBS_OK) return st;
  if ((v >> (bit & 7)) & 1u) *mask |= GBRISK_ST_SAFARI;
  return GBS_OK;
}

static int state_gen2(GbSession* s, uint8_t* mask) {
  GbGame g = gb_session_is_crystal(s) ? GBF_G_CRYSTAL : GBF_G_GS;
  uint8_t v = 0;
  int st = read_u8(s, g, GBF_SPAWN_AFTER_CHAMPION, &v);
  if (st != GBS_OK) return st;
  if (v != 0) *mask |= GBRISK_ST_SPAWN;
  st = read_u8(s, g, GBF_G2_PLAYER_STATE, &v);
  if (st != GBS_OK) return st;
  if (v == 4 || v == 8) *mask |= GBRISK_ST_SURF;
  st = read_u8(s, g, GBF_G2_STATUS_FLAGS2, &v);
  if (st != GBS_OK) return st;
  if (v & 4u) *mask |= GBRISK_ST_CONTEST;
  if (v & 2u) *mask |= GBRISK_ST_SAFARI;
  return GBS_OK;
}

int gbrisky_state(GbSession* s, uint8_t* mask_out) {
  uint8_t mask = 0;
  if (!mask_out) return GBS_ERR_ARG;
  *mask_out = 0;
  if (!s || !s->open) return GBS_ERR_ARG;
  int st = (s->gen == GB_GEN1) ? state_gen1(s, &mask)
         : (s->gen == GB_GEN2) ? state_gen2(s, &mask) : GBS_ERR_ARG;
  if (st == GBS_OK) *mask_out = mask;
  return st;
}

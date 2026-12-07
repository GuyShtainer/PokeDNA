/* BACKLOG #266 -- see gb_origin.h. Pure C, const data only. */
#include "gb_origin.h"

typedef struct { uint16_t dex; uint8_t level; } GbOriginRow;

/* Gen 1 (national dex numbers). Levels from the games' own map object data. */
static const GbOriginRow k_gen1[] = {
  { 144, 50 },   /* Articuno  -- Seafoam Islands B4F */
  { 145, 50 },   /* Zapdos    -- Power Plant         */
  { 146, 50 },   /* Moltres   -- Victory Road 2F     */
  { 150, 70 },   /* Mewtwo    -- Cerulean Cave B1F   */
};
#define K_GEN1_N ((int)(sizeof k_gen1 / sizeof k_gen1[0]))

/* Gen 2 rows (national dex numbers). A Gen-2 save may hold a mon from Gold, Silver or
 * Crystal (or traded in from Gen 1), so each row is the MINIMUM over all of them and
 * k_gs and k_crystal carry the same rows.  Roamers: InitRoamMons sets level 40 (pokegold
 * engine/overworld/wildmons.asm:488-504).  Lugia/Ho-Oh: scripted L40 in Gold/Silver
 * (Crystal L60); Suicune: scripted L40 in Crystal's Tin Tower.  Articuno/Zapdos/Moltres
 * 50 and Mewtwo 70: no wild source in G/S/C, only a Gen-1 trade-in at the Gen-1 level.
 * tools/p471_gb_static_levels.py prints the scripted pairs; the Silver-only script
 * levels are not in the probed corpus (Gold.gbc carries both GS variants). */
static const GbOriginRow k_gs[] = {
  { 144, 50 },   /* Articuno (Gen-1 trade-in) */
  { 145, 50 },   /* Zapdos   (Gen-1 trade-in) */
  { 146, 50 },   /* Moltres  (Gen-1 trade-in) */
  { 150, 70 },   /* Mewtwo   (Gen-1 trade-in) */
  { 243, 40 },   /* Raikou  */
  { 244, 40 },   /* Entei   */
  { 245, 40 },   /* Suicune */
  { 249, 40 },   /* Lugia   (Crystal 60) */
  { 250, 40 },   /* Ho-Oh   (Crystal 60) */
};
static const GbOriginRow k_crystal[] = {
  { 144, 50 },
  { 145, 50 },
  { 146, 50 },
  { 150, 70 },
  { 243, 40 },
  { 244, 40 },
  { 245, 40 },   /* Tin Tower L40 */
  { 249, 40 },   /* GS L40 trades in */
  { 250, 40 },
};
#define K_GS_N ((int)(sizeof k_gs / sizeof k_gs[0]))
#define K_CRYSTAL_N ((int)(sizeof k_crystal / sizeof k_crystal[0]))

uint8_t gb_origin_static_level(uint8_t gen, bool crystal, uint16_t dex) {
  if (dex == 0u) return 0;
  if (gen == 1u) {
    for (int i = 0; i < K_GEN1_N; i++)
      if (k_gen1[i].dex == dex) return k_gen1[i].level;
  } else if (gen == 2u) {
    const GbOriginRow* t = crystal ? k_crystal : k_gs;
    int n = crystal ? K_CRYSTAL_N : K_GS_N;
    for (int i = 0; i < n; i++)
      if (t[i].dex == dex) return t[i].level;
  }
  return 0;
}

uint8_t gb_origin_level_floor(uint8_t gen, bool crystal, uint16_t dex, uint8_t floor) {
  uint8_t st = gb_origin_static_level(gen, crystal, dex);
  return (st > floor) ? st : floor;
}

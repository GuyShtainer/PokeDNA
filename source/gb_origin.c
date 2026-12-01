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

/* Gen 2 roamers (national dex numbers). InitRoamMons sets wRoamMon{1,2,3}Level to 40:
 * pokegold engine/overworld/wildmons.asm:488-504 (Raikou, Entei, Suicune), pokecrystal
 * same file :493-506 (Raikou, Entei only; Suicune is a fixed Tin Tower/Cerulean
 * encounter there, which this tree does not hold, so it has no row in Crystal). */
static const GbOriginRow k_gs[] = {
  { 243, 40 },   /* Raikou  */
  { 244, 40 },   /* Entei   */
  { 245, 40 },   /* Suicune */
};
static const GbOriginRow k_crystal[] = {
  { 243, 40 },   /* Raikou  */
  { 244, 40 },   /* Entei   */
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

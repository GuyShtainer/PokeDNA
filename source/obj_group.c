/* The People list's object groups (B509). Pure C; see obj_group.h. Ranges of ids per game family. */
#include "obj_group.h"

typedef struct { uint8_t lo, hi, grp; } OgRange;
#define P OG_POKEMON
#define T OG_TREES
#define D OG_DOLLS
#define O OG_OTHER

/* Emerald (239 ids). Pokemon: Rayquaza still, the two Vigoroth, Zigzagoon, Latias/Latios, the legendaries, Skitty,
 * Kecleon, Pikachu, Azumarill, Wingull, Azurill, Poochyena, Kirlia, Dusclops, Sudowoodo, Mew, Deoxys, Lugia, Ho-Oh.
 * Trees: the three berry-tree stages, the cuttable tree, the breakable rock, the pushable boulder. Dolls: the six
 * unused dolls and every doll/cushion/big doll. Other: item ball, boat, truck, Birch's bag, moving box, cable car,
 * SS Tidal, submarine shadow, fossil, Trick House statue. */
static const OgRange k_emerald[] = {
  {41, 41, P}, {59, 59, O}, {60, 62, T}, {76, 81, D}, {82, 82, T}, {86, 87, T}, {88, 88, O}, {94, 94, O},
  {95, 96, P}, {97, 97, O}, {98, 98, P}, {113, 114, O}, {140, 141, O}, {142, 186, D}, {187, 188, P},
  {197, 198, P}, {199, 199, O}, {200, 212, P}, {214, 214, P}, {220, 222, P}, {224, 224, O}, {225, 226, P},
  {228, 229, P}, {232, 233, P}, {237, 238, P},
};

/* Ruby / Sapphire (218 ids): the same ids as Emerald up to 217 except 41 (a woman), 224+ (not there) and the
 * Machoke/Poochyena/Zigzagoon names. */
static const OgRange k_ruby[] = {
  {59, 59, O}, {60, 62, T}, {76, 81, D}, {82, 82, T}, {86, 87, T}, {88, 88, O}, {94, 94, O},
  {95, 96, P}, {97, 97, O}, {98, 98, P}, {113, 114, O}, {140, 141, O}, {142, 186, D}, {187, 188, P},
  {197, 198, P}, {199, 199, O}, {200, 212, P}, {214, 214, P},
};

/* FireRed / LeafGreen (152 ids). Other: item ball, town map, pokedex, fossil, ruby, sapphire, old amber, the signs and
 * boards, meteorite, Seagallop, SS Anne. Dolls: Lapras doll. Pokemon: Snorlax .. Deoxys. */
static const OgRange k_frlg[] = {
  {92, 94, O}, {95, 97, T}, {98, 106, O}, {107, 107, D}, {108, 108, O}, {109, 150, P}, {151, 151, O},
};

/* Red / Blue (73 sprite ids): the monster, bird, fairy, seel and Snorlax are Pokemon; the boulder is a rock. */
static const OgRange k_rb[] = {
  {5, 5, P}, {9, 9, P}, {56, 56, P}, {60, 60, P}, {61, 62, O}, {63, 63, T}, {64, 66, O}, {67, 67, P}, {68, 69, O},
};

/* Yellow (83 ids): the Pokemon block 61..68 (Officer Jenny 62) and Snorlax 77; boulder 73. */
static const OgRange k_yellow[] = {
  {5, 5, P}, {9, 9, P}, {56, 56, P}, {60, 61, P}, {63, 68, P}, {71, 72, O}, {73, 73, T}, {74, 76, O},
  {77, 77, P}, {78, 79, O},
};

/* Gold / Silver (146 ids). */
static const OgRange k_gs[] = {
  {51, 52, P}, {69, 69, P}, {71, 71, P}, {76, 80, P}, {81, 81, O}, {82, 82, P}, {83, 87, O}, {89, 90, T},
  {91, 92, O}, {93, 93, T}, {94, 95, O}, {96, 132, P}, {133, 133, O}, {134, 136, D}, {137, 137, T},
};

/* Crystal (153 ids): the sprite list gains Kris, Kurt outside, the beasts and a standing youngster at 96..102. */
static const OgRange k_crystal[] = {
  {51, 52, P}, {69, 69, P}, {71, 71, P}, {76, 80, P}, {81, 81, O}, {82, 82, P}, {83, 87, O}, {89, 90, T},
  {91, 92, O}, {93, 93, T}, {94, 95, O}, {99, 101, P}, {103, 139, P}, {140, 140, O}, {141, 143, D}, {144, 144, T},
};
#undef P
#undef T
#undef D
#undef O

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

int og_group(int table, unsigned gfx, bool invisible) {
  const OgRange* t = 0; int n = 0;
  switch (table) {
    case OG_T_EMERALD: t = k_emerald; n = N(k_emerald); break;
    case OG_T_RUBY:    t = k_ruby;    n = N(k_ruby);    break;
    case OG_T_FRLG:    t = k_frlg;    n = N(k_frlg);    break;
    case OG_T_RB:      t = k_rb;      n = N(k_rb);      break;
    case OG_T_YELLOW:  t = k_yellow;  n = N(k_yellow);  break;
    case OG_T_GS:      t = k_gs;      n = N(k_gs);      break;
    case OG_T_CRYSTAL: t = k_crystal; n = N(k_crystal); break;
    default: return OG_PEOPLE;
  }
  if (invisible) return OG_OTHER;
  for (int i = 0; i < n; i++)
    if (gfx >= t[i].lo && gfx <= t[i].hi) return t[i].grp;
  return OG_PEOPLE;
}

unsigned og_gfx_count(int table) {
  static const uint16_t k_count[OG_TABLES] = { 239, 218, 152, 73, 83, 146, 153 };
  return (table >= 0 && table < OG_TABLES) ? k_count[table] : 0u;
}

int og_group_inanimate(bool inanimate) { return inanimate ? OG_OTHER : OG_PEOPLE; }

const char* og_group_name(int group) {
  static const char* const k_name[OG_GROUPS] = { "people", "pokemon", "trees", "dolls", "other" };
  return (group >= 0 && group < OG_GROUPS) ? k_name[group] : "?";
}

/* B513-N: role names for the People list's rows (pure C, see obj_role.h). Tables only: one role index per graphics /
 * sprite id, one NUL-separated word pool, a short override table. The words are ours; the id numbers and what each sprite
 * depicts come from the games' own constant lists (documented reverse engineering). Generated once from those lists, then kept by hand. */
#include <string.h>
#include "obj_role.h"
#include "obj_group.h"

/* The word pool: index n (1-based) is the n-th word; role 0 = no role. 179 words, NUL-separated, bounded walk. */
static const char k_words[] =
  "Player\0"
  "Plump man\0"
  "Ninja boy\0"
  "Twin\0"
  "Boy\0"
  "Girl\0"
  "Little boy\0"
  "Little girl\0"
  "Rich boy\0"
  "Woman\0"
  "Fat man\0"
  "Pokefan\0"
  "Man\0"
  "Expert\0"
  "Cook\0"
  "Old man\0"
  "Old woman\0"
  "Camper\0"
  "Picnicker\0"
  "Youngster\0"
  "Bug catcher\0"
  "Psychic\0"
  "School kid\0"
  "Maniac\0"
  "Hex maniac\0"
  "Rayquaza\0"
  "Swimmer\0"
  "Black belt\0"
  "Beauty\0"
  "Scientist\0"
  "Lass\0"
  "Gentleman\0"
  "Sailor\0"
  "Fisher\0"
  "Runner\0"
  "Tuber\0"
  "Hiker\0"
  "Cyclist\0"
  "Nurse\0"
  "Item ball\0"
  "Berry tree\0"
  "Professor\0"
  "Reporter\0"
  "Bard\0"
  "Brain\0"
  "Doll\0"
  "Cut tree\0"
  "Clerk\0"
  "Rock\0"
  "Boulder\0"
  "Boat\0"
  "Truck\0"
  "Vigoroth\0"
  "Bag\0"
  "Zigzagoon\0"
  "Artist\0"
  "Moving box\0"
  "Cable car\0"
  "Aqua member\0"
  "Magma member\0"
  "Elite Four\0"
  "Gym leader\0"
  "Champion\0"
  "Ship\0"
  "Cushion\0"
  "Latias\0"
  "Latios\0"
  "Game kid\0"
  "Judge\0"
  "Boss\0"
  "Kyogre\0"
  "Groudon\0"
  "Fossil\0"
  "Regirock\0"
  "Regice\0"
  "Registeel\0"
  "Skitty\0"
  "Kecleon\0"
  "Pikachu\0"
  "Azumarill\0"
  "Wingull\0"
  "Azurill\0"
  "Mom\0"
  "Scout\0"
  "Poochyena\0"
  "Gift man\0"
  "Statue\0"
  "Kirlia\0"
  "Dusclops\0"
  "Sudowoodo\0"
  "Mew\0"
  "Deoxys\0"
  "Lugia\0"
  "Ho-Oh\0"
  "Crush girl\0"
  "Rocker\0"
  "Balding man\0"
  "Cooltrainer\0"
  "Worker\0"
  "Rocket\0"
  "Biker\0"
  "Channeler\0"
  "Chef\0"
  "Policeman\0"
  "Captain\0"
  "Receptionist\0"
  "Rival\0"
  "Gym guide\0"
  "Sign\0"
  "Pokedex\0"
  "Snorlax\0"
  "Spearow\0"
  "Cubone\0"
  "Poliwrath\0"
  "Clefairy\0"
  "Pidgeot\0"
  "Jigglypuff\0"
  "Pidgey\0"
  "Chansey\0"
  "Omanyte\0"
  "Kangaskhan\0"
  "Psyduck\0"
  "Nidoran\0"
  "Nidorino\0"
  "Meowth\0"
  "Seel\0"
  "Voltorb\0"
  "Slowpoke\0"
  "Slowbro\0"
  "Machop\0"
  "Wigglytuff\0"
  "Doduo\0"
  "Fearow\0"
  "Machoke\0"
  "Lapras\0"
  "Zapdos\0"
  "Moltres\0"
  "Articuno\0"
  "Mewtwo\0"
  "Entei\0"
  "Suicune\0"
  "Raikou\0"
  "Celebi\0"
  "Kabuto\0"
  "Pokemon\0"
  "Gambler\0"
  "Super nerd\0"
  "Waiter\0"
  "Ranger\0"
  "President\0"
  "Warden\0"
  "Guard\0"
  "Officer\0"
  "Sandshrew\0"
  "Oddish\0"
  "Bulbasaur\0"
  "Trainer\0"
  "Elder\0"
  "Teacher\0"
  "Kimono girl\0"
  "Sage\0"
  "Onix\0"
  "Console\0"
  "Fruit tree\0"
  "Growlithe\0"
  "Poliwag\0"
  "Tauros\0"
  "Gyarados\0"
  "Impostor\0"
  "Copycat\0"
  "Berry man\0"
  "Berry girl\0"
  "Crush man\0"
  "Berry lady\0"
  "Flower girl\0"
  "Berry Master\0"
  "Berry wife\0"
  "Merchant\0"
  "Gate officer";

/* Emerald, 239 ids. */
static const uint8_t k_emerald[239] = {
  1, 1, 1, 1, 2, 3, 4, 5, 6, 5, 6, 7, 8, 5, 6, 9, 10, 11, 12, 13, 10, 14, 14, 13,
  10, 12, 10, 15, 1, 16, 17, 18, 19, 13, 10, 20, 21, 22, 23, 24, 25, 26, 27, 27, 28, 29, 30, 31,
  32, 33, 34, 35, 35, 36, 36, 37, 38, 38, 39, 40, 41, 41, 41, 1, 42, 13, 13, 43, 43, 44, 45, 45,
  45, 45, 45, 45, 46, 46, 46, 46, 46, 46, 47, 48, 48, 10, 49, 50, 51, 1, 1, 1, 1, 1, 52, 53,
  53, 54, 55, 56, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 43, 1, 1, 57, 58, 30, 48, 59, 59, 60,
  60, 61, 61, 61, 61, 62, 62, 62, 62, 62, 62, 62, 62, 63, 63, 5, 7, 1, 1, 17, 64, 64, 46, 46,
  46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 65,
  65, 65, 65, 65, 65, 65, 65, 65, 65, 46, 46, 46, 46, 46, 46, 46, 46, 46, 46, 66, 67, 68, 69, 1,
  1, 1, 1, 70, 70, 71, 72, 73, 74, 75, 76, 77, 78, 71, 72, 26, 55, 79, 80, 81, 78, 36, 82, 83,
  1, 1, 62, 84, 85, 71, 72, 86, 87, 88, 89, 39, 90, 91, 1, 1, 92, 92, 45, 1, 1, 93, 94
};

/* Ruby / Sapphire = Emerald except these ids, whose sprite differs (id, role). Renames (BOY_4 / RICH_BOY ...) are the same
 * sprite. 41: a woman, not Rayquaza; 70-75: the old-man sprites, not the Frontier Brains; 95, 96: Machoke; 98: Poochyena. */
static const uint8_t k_ruby_exc[][2] = {
  {41, 10}, {70, 16}, {71, 16}, {72, 16}, {73, 16}, {74, 16}, {75, 16}, {95, 134}, {96, 134}, {98, 85}
};

/* FireRed / LeafGreen, 152 ids. */
static const uint8_t k_frlg[152] = {
  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 7, 8, 20, 5, 21, 5, 31, 10,
  95, 13, 96, 11, 10, 29, 97, 10, 16, 16, 16, 17, 36, 36, 36, 18, 19, 98, 98, 27, 27, 27, 27, 99,
  99, 100, 100, 68, 24, 101, 28, 30, 37, 34, 102, 103, 104, 32, 33, 105, 39, 106, 106, 106, 48, 13, 13, 42,
  107, 30, 61, 61, 10, 61, 16, 61, 62, 62, 62, 62, 62, 62, 62, 62, 83, 30, 13, 108, 40, 109, 110, 47,
  49, 50, 73, 40, 40, 73, 109, 109, 109, 109, 49, 46, 64, 111, 112, 113, 114, 115, 116, 117, 118, 119, 120, 121,
  79, 122, 123, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 91, 140, 141, 142,
  93, 94, 143, 144, 92, 92, 92, 64
};

/* Red / Blue, 73 sprite ids. */
static const uint8_t k_rb[73] = {
  0, 1, 107, 42, 20, 145, 98, 98, 8, 145, 13, 146, 147, 6, 37, 29, 32, 10, 101, 33, 15, 48, 16, 62,
  100, 102, 148, 99, 10, 6, 61, 30, 30, 96, 27, 149, 108, 16, 48, 34, 17, 39, 106, 150, 99, 151, 105, 34,
  62, 152, 152, 83, 97, 7, 68, 68, 145, 61, 61, 61, 126, 40, 73, 50, 109, 110, 109, 111, 73, 73, 146, 146,
  146
};

/* Yellow, 83 sprite ids. */
static const uint8_t k_yellow[83] = {
  0, 1, 107, 42, 20, 145, 98, 98, 8, 145, 13, 146, 147, 6, 37, 29, 32, 10, 101, 33, 15, 48, 16, 62,
  100, 102, 148, 99, 10, 6, 61, 1, 30, 96, 27, 149, 108, 16, 48, 34, 17, 39, 106, 150, 99, 151, 105, 34,
  62, 152, 1, 83, 97, 7, 1, 68, 145, 61, 61, 61, 126, 79, 153, 154, 155, 156, 117, 115, 119, 100, 100, 40,
  73, 50, 109, 110, 109, 111, 73, 73, 146, 146, 146
};

/* Gold / Silver, 146 ids (the compact list: 0..95 as listed, 96..130 the Pokemon block, then the rest). */
static const uint8_t k_gs[146] = {
  0, 1, 1, 68, 107, 42, 157, 62, 30, 158, 62, 16, 83, 62, 83, 10, 42, 61, 62, 62, 62, 62, 62, 62,
  62, 62, 62, 61, 61, 62, 63, 62, 62, 62, 62, 98, 98, 21, 4, 20, 31, 159, 29, 147, 96, 12, 12, 16,
  17, 27, 27, 111, 79, 100, 100, 39, 106, 48, 34, 34, 30, 160, 161, 13, 32, 28, 106, 153, 5, 128, 105, 135,
  108, 33, 101, 48, 145, 145, 145, 145, 162, 163, 90, 0, 40, 110, 109, 163, 106, 49, 50, 163, 163, 164, 87, 87,
  145, 145, 165, 145, 145, 145, 145, 145, 145, 145, 145, 145, 145, 166, 145, 145, 145, 145, 145, 145, 145, 145, 145, 145,
  145, 167, 130, 145, 145, 145, 145, 145, 168, 145, 94, 145, 145, 163, 46, 46, 46, 47, 107, 100, 169, 169, 169, 169,
  170, 169
};

/* Crystal = Gold's list with seven ids inserted at 96..102 (Kris, Kris on the bike, Kurt outside, the three beasts, a
 * standing youngster); an id from 103 on is Gold's id + 7. */
static const uint8_t k_crystal_ins[7] = { 1, 1, 16, 141, 140, 142, 20 };

/* Overrides: a gift / daily giver on a plain sprite, keyed (table, group, number, object index) -> word. */
typedef struct { uint8_t tables, group, num, idx, word; } OrOver;   /* tables = a mask of 1 << OG_T_* */
static const OrOver k_over[] = {
  { 3, 0, 5, 15, 171 },
  { 3, 0, 26, 16, 172 },
  { 3, 0, 29, 13, 173 },
  { 3, 0, 35, 22, 174 },
  { 3, 17, 1, 2, 175 },
  { 3, 31, 0, 0, 176 },
  { 3, 31, 0, 1, 177 },
  { 32, 3, 45, 5, 178 },
  { 96, 10, 15, 2, 179 },
  { 96, 10, 17, 11, 179 },
  { 64, 3, 53, 5, 178 },
  /* B520: Emerald's rival (Brendan/May) on a plain sprite, word 107 "Rival"; Ruby is left to its own table (Route 111 idx 44 stays "person N") */
  { 1u << OG_T_EMERALD, 16, 4, 1, 107 },
  { 1u << OG_T_EMERALD, 0, 12, 6, 107 },
  { 1u << OG_T_EMERALD, 0, 12, 7, 107 },
  { 1u << OG_T_EMERALD, 0, 5, 16, 107 },
  { 1u << OG_T_EMERALD, 0, 9, 6, 107 },
  { 1u << OG_T_EMERALD, 1, 4, 2, 107 },
  { 1u << OG_T_EMERALD, 0, 10, 3, 107 },
  { 1u << OG_T_EMERALD, 0, 18, 1, 107 },
  { 1u << OG_T_EMERALD, 0, 19, 33, 107 },
  { 1u << OG_T_EMERALD, 0, 25, 27, 107 },
  { 1u << OG_T_EMERALD, 0, 25, 28, 107 },
  { 1u << OG_T_EMERALD, 0, 34, 15, 107 },
  { 1u << OG_T_EMERALD, 0, 34, 24, 107 },
  { 1u << OG_T_EMERALD, 0, 3, 13, 107 }
};
#define OR_NOVER ((int)(sizeof k_over / sizeof k_over[0]))

#define OR_CRYSTAL_INS 96u
#define OR_CRYSTAL_INS_N 7u

unsigned or_table_bytes(void) {
  return (unsigned)(sizeof k_words + sizeof k_emerald + sizeof k_ruby_exc + sizeof k_frlg + sizeof k_rb + sizeof k_yellow +
                    sizeof k_gs + sizeof k_crystal_ins + sizeof k_over);
}

unsigned or_over_count(void) { return (unsigned)OR_NOVER; }

unsigned or_word_count(void) {
  unsigned n = 0;
  for (unsigned i = 0; i < (unsigned)sizeof k_words; i++) if (k_words[i] == 0) n++;
  return n;   /* the literal's own final NUL ends the last word */
}

/* The n-th word (1-based); NULL for 0 or past the end. Bounded by sizeof k_words. */
const char* or_word(unsigned n) {
  if (n == 0) return 0;
  const char* p = k_words;
  const char* end = k_words + sizeof k_words;
  for (unsigned k = 1; k < n; k++) {
    while (p < end && *p) p++;
    if (p >= end) return 0;
    p++;
  }
  return p < end ? p : 0;
}

static unsigned role_index(int table, unsigned gfx) {
  if (gfx >= og_gfx_count(table)) return 0;
  switch (table) {
    case OG_T_EMERALD: return k_emerald[gfx];
    case OG_T_RUBY:
      for (unsigned i = 0; i < (unsigned)(sizeof k_ruby_exc / sizeof k_ruby_exc[0]); i++)
        if (k_ruby_exc[i][0] == gfx) return k_ruby_exc[i][1];
      return k_emerald[gfx];
    case OG_T_FRLG:    return k_frlg[gfx];
    case OG_T_RB:      return k_rb[gfx];
    case OG_T_YELLOW:  return k_yellow[gfx];
    case OG_T_GS:      return k_gs[gfx];
    case OG_T_CRYSTAL:
      if (gfx < OR_CRYSTAL_INS) return k_gs[gfx];
      if (gfx < OR_CRYSTAL_INS + OR_CRYSTAL_INS_N) return k_crystal_ins[gfx - OR_CRYSTAL_INS];
      return k_gs[gfx - OR_CRYSTAL_INS_N];
    default: return 0;
  }
}

const char* or_role(int table, unsigned gfx) { return or_word(role_index(table, gfx)); }

const char* or_named(int table, uint8_t group, uint8_t num, uint8_t idx) {
  for (int i = 0; i < OR_NOVER; i++)
    if (((k_over[i].tables >> table) & 1u) && k_over[i].group == group && k_over[i].num == num && k_over[i].idx == idx)
      return or_word(k_over[i].word);
  return 0;
}

/* The sprite byte a Gen 1/2 map object holds -> the compact id of the tables above. Gold / Crystal keep their Pokemon-block
 * sprites at $80.., the day-care mons at $E0, the variable sprites at $F0.. in the ROM; the tables list them back to back. */
static unsigned gb_compact(int table, unsigned raw) {
  if (table != OG_T_GS && table != OG_T_CRYSTAL) return raw;
  const unsigned lo = table == OG_T_CRYSTAL ? 103u : 96u;   /* the first compact id after the plain sprites */
  if (raw < 0x80u) return raw;
  if (raw <= 0xA2u) return lo + (raw - 0x80u);              /* 35 Pokemon-block sprites */
  if (raw == 0xE0u || raw == 0xE1u) return lo + 35u + (raw - 0xE0u);
  if (raw >= 0xF0u && raw <= 0xFCu) return lo + 37u + (raw - 0xF0u);
  return 0xFFFFu;
}

bool or_gb_person_name(int table, const MlMap* m, const MlRow* r, char* dst, int cap) {
  if (!r || !dst || cap < 2 || !(r->id & 0x100u)) return false;
  const char* w = m ? or_named(table, m->group, m->num, r->idx) : 0;
  if (!w) w = or_role(table, gb_compact(table, (unsigned)(r->id & 0xFFu)));
  if (!w) return false;
  int n = 0;
  while (w[n] && n + 1 < cap) { dst[n] = w[n]; n++; }
  dst[n] = 0;
  return true;
}

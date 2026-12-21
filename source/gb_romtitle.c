#include <string.h>
#include "gb_romtitle.h"

#define GBRT_TITLE_OFF 0x134u
#define GBRT_TITLE_LEN 14u

/* Titles are NUL padded (Red, Blue) or run into the header's next byte (Gold "POKEMON_GLDAAUE"), so each
 * is compared over its own length, with the byte after a short title required to be NUL. */
static bool gbrt_is(const uint8_t* t, const char* want, uint32_t n) {
  if (memcmp(t, want, n) != 0) return false;
  return n >= GBRT_TITLE_LEN || t[n] == 0u || t[n] == 0x80u;
}

bool gb_romtitle_matches(GbRomTitleRead read, void* ctx, GbRomTitleWant want) {
  uint8_t t[GBRT_TITLE_LEN + 1u];
  if (!read) return false;
  memset(t, 0, sizeof t);
  if (!read(ctx, GBRT_TITLE_OFF, t, GBRT_TITLE_LEN)) return false;
  switch (want) {
    case GBRT_RED_BLUE:    return gbrt_is(t, "POKEMON RED", 11u) || gbrt_is(t, "POKEMON BLUE", 12u);
    case GBRT_YELLOW:      return gbrt_is(t, "POKEMON YELLOW", 14u);
    case GBRT_GOLD_SILVER: return memcmp(t, "POKEMON_GLD", 11u) == 0 || memcmp(t, "POKEMON_SLV", 11u) == 0;
    case GBRT_CRYSTAL:     return memcmp(t, "PM_CRYSTAL", 10u) == 0;
    default:               return false;
  }
}

int gb_romtitle_gen1_class(GbRomTitleRead read, void* ctx, GbRomTitleWant want) {
  bool is_rb, is_y;
  if (want != GBRT_RED_BLUE && want != GBRT_YELLOW && want != GBRT_GEN1_ANY) return GB1RC_WRONG;
  is_rb = gb_romtitle_matches(read, ctx, GBRT_RED_BLUE);
  is_y  = gb_romtitle_matches(read, ctx, GBRT_YELLOW);
  if (!is_rb && !is_y) return GB1RC_WRONG;
  if (want == GBRT_GEN1_ANY) return GB1RC_RO;   /* not asked yet: every Gen-1 ROM is view-only */
  return ((want == GBRT_YELLOW) ? is_y : is_rb) ? GB1RC_OK : GB1RC_RO;   /* the one mismatch line */
}

int gb_romtitle_gen1_best(int fused_cls, int sd_cls, bool* use_fused) {
  int f = (fused_cls >= 0 && fused_cls <= GB1RC_OK) ? fused_cls : GB1RC_NONE;
  int d = (sd_cls >= 0 && sd_cls <= GB1RC_OK) ? sd_cls : GB1RC_NONE;
  bool fu = f >= d;   /* enum order NONE < WRONG < RO < OK is the rank */   /* a tie goes to the fused slice */
  if (use_fused) *use_fused = (f == GB1RC_NONE && d == GB1RC_NONE) ? false : fu;
  return fu ? f : d;
}

static bool gbrt_alpha(uint8_t c) { c |= 0x20u; return c >= 'a' && c <= 'z'; }

/* Whole-word, case-insensitive match of the lower-case `word`. A lower-to-upper step ("PokemonBlue") also counts as a lead
 * boundary, so "Restored", "Fred", "Altered" are not Red and "Bluetooth" is not Blue. */
static bool gbrt_has_word(const char* s, const char* word) {
  uint32_t n = (uint32_t)strlen(word);
  for (uint32_t k = 0; s[k]; k++) {
    uint32_t i = 0;
    while (i < n && s[k + i] && (uint8_t)((uint8_t)s[k + i] | 0x20u) == (uint8_t)word[i]) i++;
    if (i != n) continue;
    bool lead = k == 0 || !gbrt_alpha((uint8_t)s[k - 1]) || (s[k - 1] >= 'a' && s[k - 1] <= 'z' && s[k] >= 'A' && s[k] <= 'Z');
    if (lead && !gbrt_alpha((uint8_t)s[k + n])) return true;
  }
  return false;
}

int gb_game_from_name(const char* path) {
  const char* b = path;
  if (!path) return 0;
  for (const char* p = path; *p; p++) if (*p == '/') b = p + 1;
  if (gbrt_has_word(b, "yellow")) return 3;
  if (gbrt_has_word(b, "blue")) return 2;
  if (gbrt_has_word(b, "red")) return 1;
  return 0;
}

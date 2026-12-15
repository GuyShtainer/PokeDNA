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

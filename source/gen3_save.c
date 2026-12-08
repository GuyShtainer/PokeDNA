#include "gen3_save.h"
#include <string.h>

/* --- little-endian readers (saves are LE; GBA is LE too, but be explicit) --- */
static uint16_t rd16(const uint8_t* p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)(v >> 8);
}

/* Exactly mirrors pokeemerald CalculateChecksum:
 *   sum u32 words over (size/4), then return (u16)((sum >> 16) + sum). */
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
/* #300b: a sector's data is summed a native WORD at a time (one ldr per 4 bytes instead of four byte
 * loads + shifts, ~17 Thumb instructions/word before). The sum is order-free, so a 4-aligned buffer on a
 * little-endian target (the GBA, the Mac) reads exactly the words rd32 would; anything else falls back
 * to the byte-wise loop below. may_alias: the buffer is really bytes. */
typedef uint32_t __attribute__((may_alias)) g3_u32a;
#define G3_CSUM_WORDWISE 1
#endif

uint16_t gen3_checksum(const void* data, uint16_t size) {
  const uint8_t* p = (const uint8_t*)data;
  uint32_t checksum = 0;
  uint16_t words = (uint16_t)(size / 4);
#ifdef G3_CSUM_WORDWISE
  if ((((uintptr_t)p) & 3u) == 0) {
    const g3_u32a* w = (const g3_u32a*)p;
    for (uint16_t i = 0; i < words; i++) checksum += w[i];
    return (uint16_t)((checksum >> 16) + checksum);
  }
#endif
  for (uint16_t i = 0; i < words; i++) {
    checksum += rd32(p);
    p += 4;
  }
  return (uint16_t)((checksum >> 16) + checksum);
}

char gen3_decode_char(uint8_t c) {
  if (c == 0xFF) return 0;    /* terminator */
  if (c == 0x00) return ' ';
  if (c >= 0xA1 && c <= 0xAA) return (char)('0' + (c - 0xA1));
  if (c >= 0xBB && c <= 0xD4) return (char)('A' + (c - 0xBB));
  if (c >= 0xD5 && c <= 0xEE) return (char)('a' + (c - 0xD5));
  switch (c) {
    case 0xAB: return '!';
    case 0xAC: return '?';
    case 0xAD: return '.';
    case 0xAE: return '-';
    /* BACKLOG #183: & ; ( ) : were unmapped here (fell to the default '?'), even
     * though the real Gen-3 charset has real codes for all five (pokeemerald
     * charmap.txt: '&'=2D, ';'=36, '('=5C, ')'=5D, ':'=F0 -- cross-checked against
     * this file's own existing digit/letter ranges above, which match the same
     * charmap exactly). gen3_encode_char (source/gen3_edit.c) is this function's
     * exact inverse for these five. NOTE: '[' and ']' are NOT in this list --
     * verified against the real pokeemerald/pokeruby/pokefirered charmap.txt: Gen 3
     * has no code point for either bracket at all, so a nickname containing one
     * genuinely cannot cross into Gen 3 losslessly; it correctly falls to the
     * existing default (space) and gen12_convert.c's spelling-compare (BACKLOG
     * #177) flags that as a real loss instead of silently inventing a byte for it. */
    case 0x2D: return '&';
    case 0x36: return ';';
    case 0x5C: return '(';
    case 0x5D: return ')';
    case 0xF0: return ':';
    case 0xB3: return '\'';
    case 0xB4: return '\'';
    /* 0xB8 = ',' and 0xBA = '/' in the real Gen-3 charmap (pokeemerald charmap.txt;
     * also documented independently in source/rom_text.c's own charmap() table, which
     * flagged this exact swap in a comment without fixing it here). This table had it
     * backwards -- 0xBA decoded to ',' and 0xB8 had no case at all, so a genuine comma
     * (0xB8) silently became '?' while a genuine slash (0xBA) silently became ','.
     * Guy's own Lugia, nicknamed "28/01/2026", rendered as "28,01,2026" from exactly
     * this. See tests/host_charmap_test.c for the round-trip regression test. */
    case 0xB8: return ',';
    case 0xBA: return '/';
    /* BACKLOG #216: of the 64 English-keyboard-adjacent Gen-3 glyphs that fell to
     * the default '?' (the accented block 0x01-0x2B, + = ¿ ¡ Í % â í < > · … curly
     * quotes ¥ × ▶ and the umlauts F1-F6 -- pokeemerald/pokeruby/pokefirered
     * charmap.txt cross-checked against source/data_tables.c's own species-name
     * spellings, e.g. NIDORAN's gender sign), only these five are PLAIN ASCII
     * (32..127) -- PokeDNA's own font (source/ui_font.c) already has a glyph for
     * every one of them with no UTF-8 or multi-byte trick needed, unlike the
     * lowercase e-acute at 0x1B (source/gen3_mon.c's decode_name has that one, the
     * same 2-byte-UTF-8-insertion shape the gender sign already uses) or the other
     * 58 codes, which genuinely have no representation in this app's font and stay
     * '?' -- this app's font has no glyph for them, so they would render as '?'
     * anyway -- a DISPLAY limit, not a data one: the umlauts F1-F6 and 0xB9 '×' do
     * have UTF-8 spellings gb_edit.c's enc_one already round-trips, so decoding
     * them would preserve them across the GB bridge (BACKLOG #216b).
     * tests/host_gen3_codec_lossy_test.c's full sweep pins the exact
     * before/after unmapped count so a future glyph addition here is a deliberate,
     * counted change, not a silent drift. gen3_encode_char (source/gen3_edit.c) is
     * this function's exact inverse for all five. */
    case 0x2E: return '+';
    case 0x35: return '=';
    case 0x5B: return '%';
    case 0x85: return '<';
    case 0x86: return '>';
    default:   return '?';
  }
}

int gen3_find_section(const uint8_t* save, int slot, int section_id) {
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
    if (rd32(sec + G3_OFF_SIGNATURE) != G3_SIGNATURE) continue;
    if (rd16(sec + G3_OFF_ID) == (uint16_t)section_id) return s;
  }
  return -1;
}

uint32_t gen3_read_saveblock1(const uint8_t* save, int slot, uint8_t* dst) {
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  uint32_t written = 0;
  for (int id = G3_SID_SAVEBLOCK1_START; id <= G3_SID_SAVEBLOCK1_END; id++) {
    int s = gen3_find_section(save, slot, id);
    if (s < 0) return 0;
    const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
    memcpy(dst + written, sec, G3_SECTOR_DATA_SIZE);
    written += G3_SECTOR_DATA_SIZE;
  }
  return written; /* 15872 */
}

/* Substructure ordering for a Gen 3 Pokémon. index = personality % 24; the
 * three values are the slot (0..3) within the 48-byte secure block that holds
 * the Growth, Attacks, and EVs substructs respectively (each substruct is 12
 * bytes). Derived from the 24 GAEM permutations and validated bit-exact against
 * real Ruby + Emerald saves; a wrong row breaks the per-mon checksum we verify. */
static const uint8_t k_substruct_pos[24][3] = {
  /* GAEM */ {0, 1, 2}, /* GAME */ {0, 1, 3}, /* GEAM */ {0, 2, 1},
  /* GEMA */ {0, 3, 1}, /* GMAE */ {0, 2, 3}, /* GMEA */ {0, 3, 2},
  /* AGEM */ {1, 0, 2}, /* AGME */ {1, 0, 3}, /* AEGM */ {2, 0, 1},
  /* AEMG */ {3, 0, 1}, /* AMGE */ {2, 0, 3}, /* AMEG */ {3, 0, 2},
  /* EGAM */ {1, 2, 0}, /* EGMA */ {1, 3, 0}, /* EAGM */ {2, 1, 0},
  /* EAMG */ {3, 1, 0}, /* EMGA */ {2, 3, 0}, /* EMAG */ {3, 2, 0},
  /* MGAE */ {1, 2, 3}, /* MGEA */ {1, 3, 2}, /* MAGE */ {2, 1, 3},
  /* MAEG */ {3, 1, 2}, /* MEGA */ {2, 3, 1}, /* MEAG */ {3, 2, 1},
};

/* Decode one 100-byte party mon. Returns true if it should be KEPT (non-egg,
 * non-bad-egg, species != 0, substruct checksum OK). Decoded fields are written
 * only when kept; any out-pointer may be NULL. `nickname` (>=11 bytes) receives
 * the decoded name. */
static bool decode_party_mon(const uint8_t* mon,
                             uint16_t* species, uint16_t* heldItem, uint16_t moves[4],
                             uint8_t* level, uint8_t* avgEV, uint32_t* personality,
                             uint16_t* maxHP, uint16_t* attack, uint16_t* speed,
                             char* nickname) {
  uint8_t flags = mon[0x13];                  /* BoxPokemon flags byte */
  bool is_bad_egg = (flags & 0x01) != 0;
  bool is_egg     = (flags & 0x04) != 0;

  uint32_t pers = rd32(mon + 0x00);
  uint32_t otid = rd32(mon + 0x04);
  uint32_t key  = pers ^ otid;

  uint8_t dec[48];                            /* decrypted secure block */
  for (int w = 0; w < 12; w++) {
    uint32_t word = rd32(mon + 0x20 + (uint32_t)w * 4) ^ key;
    dec[w * 4 + 0] = (uint8_t)(word);
    dec[w * 4 + 1] = (uint8_t)(word >> 8);
    dec[w * 4 + 2] = (uint8_t)(word >> 16);
    dec[w * 4 + 3] = (uint8_t)(word >> 24);
  }

  uint16_t sum = 0;
  for (int h = 0; h < 24; h++) sum = (uint16_t)(sum + rd16(dec + h * 2));
  uint16_t stored = rd16(mon + 0x1C);

  const uint8_t* pos = k_substruct_pos[pers % 24];
  const uint8_t* g = dec + (uint32_t)pos[0] * 12;   /* Growth  */
  const uint8_t* a = dec + (uint32_t)pos[1] * 12;   /* Attacks */
  const uint8_t* e = dec + (uint32_t)pos[2] * 12;   /* EVs     */
  uint16_t sp = rd16(g + 0);

  if (is_bad_egg || is_egg) return false;
  if (sp == 0) return false;
  if (stored != sum) return false;

  if (species)     *species  = sp;
  if (heldItem)    *heldItem = rd16(g + 2);
  if (moves) { moves[0] = rd16(a + 0); moves[1] = rd16(a + 2);
               moves[2] = rd16(a + 4); moves[3] = rd16(a + 6); }
  if (level)       *level = mon[0x54];
  if (avgEV)       *avgEV = (uint8_t)((uint16_t)(e[0]+e[1]+e[2]+e[3]+e[4]+e[5]) / 6);
  if (personality) *personality = pers;
  if (maxHP)       *maxHP  = rd16(mon + 0x58);   /* plaintext battle stats */
  if (attack)      *attack = rd16(mon + 0x5A);
  if (speed)       *speed  = rd16(mon + 0x5E);
  if (nickname) {
    int k = 0;
    for (; k < 10; k++) { char ch = gen3_decode_char(mon[0x08 + k]); if (ch == 0) break; nickname[k] = ch; }
    nickname[k] = 0;
  }
  return true;
}

int gen3_read_live_party_display(const uint8_t* sb1, Gen3DisplayParty* out) {
  memset(out, 0, sizeof(*out));
  uint8_t count = sb1[SB1_OFF_PARTY_COUNT];
  if (count > G3_PARTY_SIZE) count = G3_PARTY_SIZE;

  int kept = 0;
  for (int i = 0; i < count; i++) {
    const uint8_t* mon = sb1 + SB1_OFF_PARTY + (uint32_t)i * G3_MON_SIZE;
    Gen3DisplayMon* d = &out->mon[kept];
    if (!decode_party_mon(mon, &d->species, NULL, NULL, &d->level, NULL, NULL,
                          &d->maxHP, &d->attack, &d->speed, d->nickname))
      continue;
    d->original_slot = (uint8_t)i;
    kept++;
  }
  out->count = kept;
  return kept;
}

static bool is_leap(int y) { return (y % 4 == 0) && (y % 100 != 0 || y % 400 == 0); }

int gen3_rtc_days(int year, int month, int day) {
  static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1) month = 1;
  if (month > 12) month = 12;
  int days = 0;
  for (int y = 2000; y < year; y++) days += is_leap(y) ? 366 : 365;
  for (int m = 1; m < month; m++) { days += mdays[m - 1]; if (m == 2 && is_leap(year)) days++; }
  return days + (day - 1);
}

bool gen3_day_passed(const uint8_t* sb2, int rtc_now_days) {
  int offset_days = (int16_t)rd16(sb2 + SB2_OFF_LOCAL_TIME_OFFSET);
  int last_berry  = (int16_t)rd16(sb2 + SB2_OFF_LAST_BERRY_UPDATE);
  int current_local = rtc_now_days - offset_days;
  return current_local > last_berry;
}

/* ---- RTC clock check & fix ---------------------------------------------- */

static int days_in_month(int year, int month) {
  static const int md[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) return 30;
  return md[month - 1] + ((month == 2 && is_leap(year)) ? 1 : 0);
}

void gen3_days_to_date(int days, int* year, int* month, int* day) {
  int y = 2000, m = 1;
  if (days < 0) days = 0;                         /* clamp; corrupt input only */
  for (;;) { int yd = is_leap(y) ? 366 : 365; if (days < yd) break; days -= yd; y++; if (y > 2099) break; }
  for (m = 1; m <= 12; m++) { int dm = days_in_month(y, m); if (days < dm) break; days -= dm; }
  if (m > 12) m = 12;
  if (year)  *year  = y;
  if (month) *month = m;
  if (day)   *day   = days + 1;
}

void gen3_clock_read(const uint8_t* sb2, int rtc_now_days, int rtc_now_sec, int has_rtc, Gen3ClockInfo* out) {
  out->has_rtc    = has_rtc;
  out->off_days   = (int16_t)rd16(sb2 + SB2_OFF_LOCAL_TIME_OFFSET);
  out->off_h      = (int8_t)sb2[SB2_OFF_LOCAL_TIME_OFFSET + 2];
  out->off_m      = (int8_t)sb2[SB2_OFF_LOCAL_TIME_OFFSET + 3];
  out->off_s      = (int8_t)sb2[SB2_OFF_LOCAL_TIME_OFFSET + 4];
  out->berry_days = (int16_t)rd16(sb2 + SB2_OFF_LAST_BERRY_UPDATE);
  /* In-game day = liveRTC - localTimeOffset with the game's borrow: if the live
   * time-of-day is earlier than the offset's, one day is borrowed (matches
   * RtcCalcTimeDifference). Without this the derived date is off by a day. */
  out->local_days = rtc_now_days - out->off_days;            /* epoch-0 in-game day */
  { int off_sec = out->off_h * 3600 + out->off_m * 60 + out->off_s;
    int local_sec = rtc_now_sec - off_sec;
    if (local_sec < 0)       out->local_days -= 1;
    else if (local_sec >= 86400) out->local_days += 1; }
  gen3_days_to_date(out->local_days, &out->ly, &out->lm, &out->ld);
  /* berry_days is stored in the game's day convention (epoch-0 + 1); compare in epoch-0. */
  out->delta = out->local_days - (out->berry_days - 1);
  if (!has_rtc) { out->verdict = 4; return; }
  if (out->local_days < 0 || out->ly < 2000 || out->ly > 2099 ||
      out->delta > 36500 || out->delta < -36500) out->verdict = 3;   /* corrupt   */
  else if (out->delta < 0)   out->verdict = 2;                       /* backwards */
  else if (out->delta > 365) out->verdict = 1;                       /* big jump  */
  else                       out->verdict = 0;                       /* ok        */
}

int gen3_clock_game_day(const uint8_t* sb2, int rtc_now_days, int rtc_now_sec) {
  Gen3ClockInfo ci;
  gen3_clock_read(sb2, rtc_now_days, rtc_now_sec, 1, &ci);
  return ci.local_days + 1;   /* epoch-0 -> the game's ConvertDateToDayCount convention */
}

/* Write localTimeOffset + lastBerryTreeUpdate (plaintext, little-endian). Padding
 * bytes +0x05..+0x07 of each struct Time are left untouched. */
static void clock_set(uint8_t* sb2, int off_days, int off_h, int off_m, int off_s,
                      int berry_days, int berry_h, int berry_m, int berry_s) {
  wr16(sb2 + SB2_OFF_LOCAL_TIME_OFFSET, (uint16_t)(int16_t)off_days);
  sb2[SB2_OFF_LOCAL_TIME_OFFSET + 2] = (uint8_t)(int8_t)off_h;
  sb2[SB2_OFF_LOCAL_TIME_OFFSET + 3] = (uint8_t)(int8_t)off_m;
  sb2[SB2_OFF_LOCAL_TIME_OFFSET + 4] = (uint8_t)(int8_t)off_s;
  wr16(sb2 + SB2_OFF_LAST_BERRY_UPDATE, (uint16_t)(int16_t)berry_days);
  sb2[SB2_OFF_LAST_BERRY_UPDATE + 2] = (uint8_t)(int8_t)berry_h;
  sb2[SB2_OFF_LAST_BERRY_UPDATE + 3] = (uint8_t)(int8_t)berry_m;
  sb2[SB2_OFF_LAST_BERRY_UPDATE + 4] = (uint8_t)(int8_t)berry_s;
}

bool gen3_clock_manual(uint8_t* sb2,
                       int ly, int lmo, int ld, int lh, int lmi, int ls,
                       int dy, int dmo, int dd, int dh, int dmi, int ds) {
  int live_days = gen3_rtc_days(ly, lmo, ld);
  int des_days  = gen3_rtc_days(dy, dmo, dd);
  /* localTimeOffset = liveRTC - desired, as a signed total split into days + h/m/s.
   * Day counts stay small (<2^16) so day*86400 would overflow int32 — keep days and
   * seconds separate to avoid that, and floor toward -inf so h/m/s land in range. */
  int off_days = live_days - des_days;
  int off_secs = (lh * 3600 + lmi * 60 + ls) - (dh * 3600 + dmi * 60 + ds);
  if (off_secs < 0) { off_secs += 86400; off_days -= 1; }
  int off_h = off_secs / 3600, off_m = (off_secs % 3600) / 60, off_s = off_secs % 60;
  int berry_days = des_days + 1;   /* game day convention = epoch-0 + 1 */
  /* The game stores Time.days as s16. Refuse rather than silently wrap if a date
   * (or a battery-dead cart's implausible year) pushes a count out of range. */
  if (off_days < -32000 || off_days > 32000 || berry_days < 0 || berry_days > 32000)
    return false;
  /* re-anchor lastBerryTreeUpdate = desired local so the next per-minute update sees
   * zero elapsed (no berry over-advance / freeze). */
  clock_set(sb2, off_days, off_h, off_m, off_s, berry_days, dh, dmi, ds);
  return true;
}

bool gen3_clock_autosync(uint8_t* sb2, int y, int mo, int d, int h, int mi, int s) {
  return gen3_clock_manual(sb2, y, mo, d, h, mi, s, y, mo, d, h, mi, s);  /* desired == live -> offset 0 */
}

uint32_t gen3_secret_base_offset(Gen3Version version) {
  switch (version) {
    case G3_VER_EMERALD: return SB1_OFF_SECRET_BASES_EMERALD;
    case G3_VER_RS:      return SB1_OFF_SECRET_BASES_RS;
    default:             return 0;
  }
}

/* A record "looks sane": either empty (id 0 and no species), or has plausible
 * species (1..MAX) and levels (1..100) for at least the first party slot. */
static bool record_sane(const uint8_t* rec) {
  /* party @ +0x34: species @ +0x7C (offset within record), levels @ +0x94 */
  uint16_t sp0 = rd16(rec + 0x7C);
  uint8_t  lv0 = rec[0x94];
  uint8_t  id  = rec[0x00];
  bool empty = (id == 0 && sp0 == 0);
  if (empty) return true;
  if (sp0 == 0 || sp0 > G3_MAX_SPECIES) return false;
  if (lv0 == 0 || lv0 > 100) return false;
  return true;
}

int gen3_count_secret_bases(const uint8_t* sb1, Gen3Version version) {
  uint32_t off = gen3_secret_base_offset(version);
  if (off == 0) return -1;
  if (off + (uint32_t)G3_SECRET_BASES_COUNT * G3_SECRET_BASE_SIZE > G3_SAVEBLOCK1_BYTES)
    return -1;
  int nonempty = 0, sane = 0;
  for (int i = 0; i < G3_SECRET_BASES_COUNT; i++) {
    const uint8_t* rec = sb1 + off + (uint32_t)i * G3_SECRET_BASE_SIZE;
    uint16_t sp0 = rd16(rec + 0x7C);
    uint8_t  id  = rec[0x00];
    bool empty = (id == 0 && sp0 == 0);
    if (record_sane(rec)) sane++;
    if (!empty) nonempty++;
  }
  /* If any record is insane, treat as "wrong offset" by returning a low score. */
  if (sane < G3_SECRET_BASES_COUNT) return 0;
  return nonempty;
}

bool gen3_section_checksum_ok(const uint8_t* save, int slot, int section_id,
                              uint16_t data_size) {
  int s = gen3_find_section(save, slot, section_id);
  if (s < 0) return false;
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
  uint16_t stored = rd16(sec + G3_OFF_CHECKSUM);
  uint16_t calc = gen3_checksum(sec, data_size);
  return stored == calc;
}

bool gen3_verify_full_checksums(const uint8_t* save, int slot, int* fail_id) {
  if (fail_id) *fail_id = -1;
  static const int full_ids[] = {1, 2, 3, 5, 6, 7, 8, 9, 10, 11, 12};
  for (unsigned i = 0; i < sizeof(full_ids) / sizeof(full_ids[0]); i++) {
    int id = full_ids[i];
    int s = gen3_find_section(save, slot, id);
    if (s < 0) continue; /* section absent: not a checksum failure here */
    if (!gen3_section_checksum_ok(save, slot, id, G3_SECTOR_DATA_SIZE)) {
      if (fail_id) *fail_id = id;
      return false;
    }
  }
  return true;
}

void gen3_sb1_touch_sections(Gen3Version version, int* first_id, int* last_id) {
  uint32_t off = gen3_secret_base_offset(version);
  uint32_t last = off + (uint32_t)G3_SECRET_BASES_COUNT * G3_SECRET_BASE_SIZE - 1;
  *first_id = G3_SID_SAVEBLOCK1_START + (int)(off / G3_SECTOR_DATA_SIZE);
  *last_id  = G3_SID_SAVEBLOCK1_START + (int)(last / G3_SECTOR_DATA_SIZE);
}

/* NOTE: this checksums the whole 3968-byte data region. For partial sections (e.g.
 * SaveBlock2 = id 0, whose struct is < 3968) that equals the game's per-size checksum
 * ONLY because the unused tail bytes are zero — true for real saves, and proven by the
 * HW-validated trainer-card editor which writes id 0 through this same path. */
uint32_t gen3_write_full_section(uint8_t* save, int slot, int section_id,
                                 const uint8_t* data) {
  int s = gen3_find_section(save, slot, section_id);
  if (s < 0) return 0xFFFFFFFFu;
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  uint32_t secoff = base + (uint32_t)s * G3_SECTOR_SIZE;
  uint8_t* sec = save + secoff;

  /* Overwrite only the 3968-byte data region; padding/footer preserved. */
  memcpy(sec, data, G3_SECTOR_DATA_SIZE);
  /* Recompute checksum over the data region (full section -> size 3968). */
  uint16_t cs = gen3_checksum(sec, G3_SECTOR_DATA_SIZE);
  wr16(sec + G3_OFF_CHECKSUM, cs);
  return secoff;
}

bool gen3_slot_consistent(const uint8_t* save, uint32_t size, int slot) {
  if (!save || slot < 0 || slot >= G3_NUM_SLOTS) return false;
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  if (base + (uint32_t)G3_SLOT_BYTES > size) return false;
  uint32_t seen = 0, counter = 0;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
    if (rd32(sec + G3_OFF_SIGNATURE) != G3_SIGNATURE) return false;
    uint16_t id = rd16(sec + G3_OFF_ID);
    if (id >= G3_SECTORS_PER_SLOT || (seen & (1u << id))) return false;
    seen |= 1u << id;
    uint32_t c = rd32(sec + G3_OFF_COUNTER);
    if (s == 0) counter = c;
    else if (c != counter) return false;
  }
  return seen == (1u << G3_SECTORS_PER_SLOT) - 1u;
}

/* #354 review F1: the retail loader's own slot test -- 14 signed sectors, ids 0..13 once each,
 * counters NOT compared. *last = the counter of the slot's LAST sector read (physical sector 13),
 * which is the counter the game takes for that slot (pret save.c GetSaveValidStatus assigns the
 * slot counter on every sector pass, so the last one wins; confirmed in pokeemerald, reference only).
 * Checksums of ids 1-3, 5-12 (full 3968-byte sections) are verified; ids 0/4/13 are exempt (per-game sizes). */
static bool slot_game_ok(const uint8_t* save, uint32_t size, int slot, uint32_t* last, bool strict) {
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES, seen = 0;
  if (base + (uint32_t)G3_SLOT_BYTES > size) return false;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
    if (rd32(sec + G3_OFF_SIGNATURE) != G3_SIGNATURE) return false;
    uint16_t id = rd16(sec + G3_OFF_ID);
    if (id >= G3_SECTORS_PER_SLOT || (seen & (1u << id))) return false;
    seen |= 1u << id;
    /* #361: the game also rejects a bad sector checksum. Ids 0/4/13 have PER-GAME data sizes the parser
     * does not know yet (version_guess comes later), so they stay exempt -- never guess a size: a wrong
     * one would unlock edits while the game loads the damaged copy. #363: `strict` (used ONLY for the slot we
     * show) also checks 0/4/13 over the full 3968 bytes -- equal to the game's per-size sum because genuine saves
     * have zero tails (pinned over all corpus sectors); a mismatch there only means "may be rejected", which
     * resolves toward READ-ONLY. The lenient call (the OTHER slot) stays exempt so it never claims a rejection. */
    if ((strict || (id != 0 && id != 4 && id != 13)) &&
        gen3_checksum(sec, G3_SECTOR_DATA_SIZE) != rd16(sec + G3_OFF_CHECKSUM)) return false;
    /* P470 LOCK F7 (3640): the game sums only the per-id size (3884 / 3848 / 2000 for ids 0 / 4 / 13, the largest
     * per-game sizes), so a sector relabelled id 0/4/13 that really holds a longer block (an id-swapped SB1 sector)
     * passes the 3968-byte sum above yet fails the game's. Genuine sectors have zero bytes past those sizes, so
     * in strict mode demand them: a nonzero tail only ever resolves toward READ-ONLY. */
    if (strict && (id == 0 || id == 4 || id == 13)) {
      uint32_t from = (id == 0) ? 3884u : (id == 4) ? 3848u : 2000u;
      for (uint32_t t = from; t < (uint32_t)G3_SECTOR_DATA_SIZE; t++)
        if (sec[t] != 0) return false;
    }
    *last = rd32(sec + G3_OFF_COUNTER);
  }
  return true;
}

/* P470 LOCK D-1: exact per-game sizes for ids 0/4 (id 13 is 2000 everywhere). The game sums only n bytes, so
 * the checksum is taken over n AND every byte past n must be zero (genuine writers zero the whole sector first). */
bool gen3_slot_exact_ok(const uint8_t* save, uint32_t size, int slot, uint16_t sz0, uint16_t sz4) {
  if (save == NULL || slot < 0 || slot >= G3_NUM_SLOTS) return false;
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  if (base + (uint32_t)G3_SLOT_BYTES > size) return false;
  for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
    const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
    uint16_t id = rd16(sec + G3_OFF_ID);
    if (id != 0 && id != 4 && id != 13) continue;
    uint16_t n = (id == 0) ? sz0 : (id == 4) ? sz4 : 2000u;
    if (gen3_checksum(sec, n) != rd16(sec + G3_OFF_CHECKSUM)) return false;
    for (uint32_t t = n; t < (uint32_t)G3_SECTOR_DATA_SIZE; t++)
      if (sec[t] != 0) return false;
  }
  return true;
}

/* P470 LOCK FIX 2 (finding 1): version_guess falls back to "key != 0 -> Emerald" on tied secret-base counts, which a Ruby/
 * Sapphire save with Battle Tower data at SB2 0xAC (or an FRLG save with an empty party) trips. So Emerald's sizes
 * (3884/3848) are used for the lock only on a POSITIVE Emerald marker: Emerald XORs money (SB1 0x490, u32) and coins
 * (0x494, u16) with the SB2 key, so a raw value past its game cap that decodes in range is Emerald. Otherwise demand RS
 * sizes, or FRLG sizes when FRLG's own marker holds (key word 1 at 0xAC, money at SB1 0x290 XOR the key at SB2 0xF20).
 * Numbers from the pret/PKHeX layouts; no code taken. */
bool gen3_weak_em_exact_ok(const uint8_t* save, uint32_t size, int slot, const uint8_t* sb1, const uint8_t* sb2) {
  if (save == NULL || sb1 == NULL || sb2 == NULL) return false;
  uint32_t key = rd32(sb2 + SB2_OFF_ENCRYPT_KEY), money = rd32(sb1 + 0x490);
  uint16_t coins = rd16(sb1 + 0x494);
  /* Both decodes must be in range (a genuine Emerald always decodes both), and at least one RAW value must be out of
   * range (else a plain RS save with a tiny key word would pass). The report's either-marker form let a stray 0xAC
   * word plus an FRLG coins field of 0xFFFF fake a marker (random-image harness, 1 wrong unlock in 160k). */
  bool em_sure = (money ^ key) <= 999999u && (uint16_t)(coins ^ (uint16_t)key) <= 9999u &&
                 (money > 999999u || coins > 9999u);
  if (em_sure) return gen3_slot_exact_ok(save, size, slot, 3884u, 3848u);
  /* INFO (defect 6): this weak rule reads FRLG's key at SB2 0xF20, not the 0xAC marker gen3_frlg_marker uses; left as is. */
  uint32_t fkey = rd32(sb2 + 0xF20), fmoney = rd32(sb1 + 0x290);
  bool fr_sure = key == 1u && (fmoney ^ fkey) <= 999999u && fmoney > 999999u;
  return gen3_slot_exact_ok(save, size, slot, 2192u, 3136u) ||
         (fr_sure && gen3_slot_exact_ok(save, size, slot, 3876u, 3816u));
}

/* FRLG's own marker: SB2 0xAC == 1 as a 32-bit little-endian word (the new-game value). The one definition (B470). */
bool gen3_frlg_marker(const uint8_t* sb2) { return sb2 != NULL && rd32(sb2 + SB2_OFF_ENCRYPT_KEY) == 1u; }

/* The one place the game is mapped to the exact sizes (pdna_main calls it; zs354 pins it through real detection).
 * frlg = pk_party_is_frlg's verdict, version_guess = Gen3SaveInfo's; bases_tie = bases_em == bases_rs. */
bool gen3_exact_ok_for(const uint8_t* save, uint32_t size, int slot, bool frlg, int version_guess, bool bases_tie,
                       const uint8_t* sb1, const uint8_t* sb2) {
  /* FRLG sizes only on FRLG's own marker (SB2 0xAC = 1 at new game): a bare layout probe could once read an RSE save with an
   * empty party as FRLG (it sees mapView bytes at 0x38); pk_party_is_frlg (B470) no longer does, and the marker stays the
   * second guard so FRLG sizes never unlock a slot the game rejects.
   * Without the marker the verdict falls through to the version guess. The NULL test is a precondition (R5/R7). */
  if (frlg && gen3_frlg_marker(sb2)) return gen3_slot_exact_ok(save, size, slot, 3876u, 3816u);
  if (version_guess == (int)G3_VER_RS) return gen3_slot_exact_ok(save, size, slot, 2192u, 3136u);
  if (bases_tie) return gen3_weak_em_exact_ok(save, size, slot, sb1, sb2);
  return gen3_slot_exact_ok(save, size, slot, 3884u, 3848u);
}

bool gen3_parse_into(const uint8_t* save, uint32_t size, Gen3SaveInfo* out,
                     uint8_t* sb1_scratch) {
  memset(out, 0, sizeof(*out));
  out->version_guess = G3_VER_UNKNOWN;
  if (size < (uint32_t)G3_SLOT_BYTES) return false;

  /* Per-slot counter from the first sector with a valid signature. */
  for (int slot = 0; slot < G3_NUM_SLOTS; slot++) {
    uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
    if (base + (uint32_t)G3_SLOT_BYTES > size) continue;
    for (int s = 0; s < G3_SECTORS_PER_SLOT; s++) {
      const uint8_t* sec = save + base + (uint32_t)s * G3_SECTOR_SIZE;
      if (rd32(sec + G3_OFF_SIGNATURE) == G3_SIGNATURE) {
        out->counter[slot] = rd32(sec + G3_OFF_COUNTER);
        out->slot_valid[slot] = true;
        break;
      }
    }
  }

  int slot = -1;
  if (out->slot_valid[0] && out->slot_valid[1])
    slot = (out->counter[1] > out->counter[0]) ? 1 : 0;
  else if (out->slot_valid[0]) slot = 0;
  else if (out->slot_valid[1]) slot = 1;
  if (slot < 0) return false;

  /* BACKLOG #354: a signed slot that is not one coherent write (a section id missing or
   * doubled, or counters that differ) is damaged -- the game's own loader rejects it too.
   * When BOTH slots are signed and EXACTLY one is coherent, that one wins even with the
   * lower counter; the counter rule is kept for "both" and "neither". */
  for (int sl = 0; sl < G3_NUM_SLOTS; sl++)
    out->slot_damaged[sl] = out->slot_valid[sl] && !gen3_slot_consistent(save, size, sl);
  if (out->slot_valid[0] && out->slot_valid[1] &&
      out->slot_damaged[0] != out->slot_damaged[1]) {
    int intact = out->slot_damaged[0] ? 1 : 0;
    out->damaged_fallback = (intact != slot);
    slot = intact;
  }
  out->slot = slot;
  /* #363: ask whether the GAME would load the other slot. other_ok = signed and passes the game's own (lenient)
   * test; ours_ok = the slot we show passes the STRICT test. The game loads the other slot when it passes and
   * ours does not, or when both pass and its last-sector counter is higher. Uncertainty -> READ-ONLY. */
  { uint32_t lo = 0, ls = 0; int o = 1 - slot;
    bool other_ok = out->slot_valid[o] && slot_game_ok(save, size, o, &lo, false);
    bool ours_ok  = slot_game_ok(save, size, slot, &ls, true);
    /* D-2: the game's own 0 / 0xFFFFFFFF rule (a counter of -1 is OLDER than 0, wrapped); a plain tie stays a lock. */
    bool wrap_other_newer = (lo == 0u && ls == 0xFFFFFFFFu), wrap_ours_newer = (ls == 0u && lo == 0xFFFFFFFFu);
    out->other_ok         = other_ok;
    out->game_loads_other = other_ok && (!ours_ok || wrap_other_newer || (!wrap_ours_newer && lo >= ls));
    out->ours_rejected    = other_ok && !ours_ok;
    /* P470 LOCK F5 (3640): the game reads the slot gSaveCounter % 2 (pret CopySaveSlotData), the counter being the
     * last-sector counter of the slot it picked. A slot whose counter parity differs from its position is read from
     * the OTHER slot, so editing this one edits a copy the game does not load. PokeDNA writes slots in place and
     * never touches G3_OFF_COUNTER, so this cannot lock a genuine (or PokeDNA-written) save.
     * The term uses the LENIENT pass (ours_len, a superset of ours_ok): the brief's `ours_ok &&` left 4 fuzz residuals
     * where only the strict tail test failed; a lenient pass is exactly "the game probably accepts it". */
    uint32_t ll = 0;
    bool ours_len = ours_ok || slot_game_ok(save, size, slot, &ll, false);
    if (ours_ok) ll = ls;
    out->counter_parity = ours_len && ((ll & 1u) != (uint32_t)slot);
    if (out->counter_parity) out->game_loads_other = true;
    /* P470 LOCK F6 (3640): both slots pass and share the last-sector counter -> the game's pick is uncertain. */
    out->counter_tie = other_ok && ours_ok && lo == ls; }

  /* Count distinct valid sections in the chosen slot. */
  for (int id = 0; id < G3_SECTORS_PER_SLOT; id++)
    if (gen3_find_section(save, slot, id) >= 0) out->sections_found++;

  /* SaveBlock2 (id 0) -> trainer info. */
  int sb2_sec = gen3_find_section(save, slot, G3_SID_SAVEBLOCK2);
  if (sb2_sec < 0) return false;
  uint32_t base = (uint32_t)slot * G3_SLOT_BYTES;
  const uint8_t* sb2 = save + base + (uint32_t)sb2_sec * G3_SECTOR_SIZE;

  int i;
  for (i = 0; i < G3_PLAYER_NAME_LEN; i++) {
    char ch = gen3_decode_char(sb2[SB2_OFF_PLAYER_NAME + i]);
    if (ch == 0) break;
    out->trainer_name[i] = ch;
  }
  out->trainer_name[i] = 0;
  out->gender     = sb2[SB2_OFF_GENDER];
  out->tid_public = rd16(sb2 + SB2_OFF_TRAINER_ID);
  out->tid_secret = rd16(sb2 + SB2_OFF_TRAINER_ID + 2);
  out->play_h     = rd16(sb2 + SB2_OFF_PLAYTIME_H);
  out->play_m     = sb2[SB2_OFF_PLAYTIME_M];
  out->play_s     = sb2[SB2_OFF_PLAYTIME_S];

  /* Version detection via secret-base sanity at each candidate offset.
   *
   * sb1 is the CALLER'S buffer, not a local — see gen3_parse_into's contract in
   * gen3_save.h. A local `uint8_t sb1[G3_SAVEBLOCK1_BYTES]` here is a 15,876-byte
   * stack frame, which is larger than the GBA's entire IWRAM stack. */
  uint8_t* sb1 = sb1_scratch;
  if (sb1 && gen3_read_saveblock1(save, slot, sb1) == G3_SAVEBLOCK1_BYTES) {
    out->sb1_ok   = true;
    out->bases_em = gen3_count_secret_bases(sb1, G3_VER_EMERALD);
    out->bases_rs = gen3_count_secret_bases(sb1, G3_VER_RS);

    uint32_t key = rd32(sb2 + SB2_OFF_ENCRYPT_KEY); /* Emerald only */
    if (out->bases_em > out->bases_rs)
      out->version_guess = G3_VER_EMERALD;
    else if (out->bases_rs > out->bases_em)
      out->version_guess = G3_VER_RS;
    else if (key != 0)
      out->version_guess = G3_VER_EMERALD;
    else
      /* Tie AND no encryption key => Ruby/Sapphire, not "unknown".
       *
       * Emerald generates encryptionKey at new-game and never clears it, so ANY real
       * Emerald save has a nonzero word here; Ruby/Sapphire have no key field at this
       * offset at all. Returning UNKNOWN made pdna_main.c:3496 fall back to PK_EMERALD,
       * which broke every RS save with no secret bases: MEASURED on Guy's own cartridges,
       * his Sapphire save has 0 bases and key 0x00000000 and was mis-detected as Emerald,
       * so the map screen refused his own Sapphire ROM with "WRONG GAME". (His Ruby save
       * survived only because it HAS secret bases — its 0xAC happens to hold 0xFFD3CFC1,
       * which would have mis-detected it too on a tie.)
       *
       * Residual risk unchanged: an RS save with tied base counts AND nonzero junk at
       * 0xAC still reads as Emerald. Distinguishing those needs a stronger discriminator
       * than this function has. */
      out->version_guess = G3_VER_RS;
  }

  out->valid = true;
  return true;
}

#ifndef __arm__
/* Host-test convenience wrapper; see gen3_save.h for why the cartridge build has no
 * such thing. A PC has megabytes of stack and .bss, so the scratch is a static here. */
bool gen3_parse(const uint8_t* save, uint32_t size, Gen3SaveInfo* out) {
  static uint8_t s_sb1[G3_SAVEBLOCK1_BYTES];
  return gen3_parse_into(save, size, out, s_sb1);
}
#endif

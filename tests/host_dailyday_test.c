/* B510: the Clock fix's third day record, VAR_DAYS (once-a-day events). Pure C, synthetic blocks.
 *   cc -std=c11 -I source tests/host_dailyday_test.c source/gen3_mirage.c source/gen3_save.c -o /tmp/hdd && /tmp/hdd
 * Replays the game's UpdatePerDay guard (`VAR_DAYS != today && VAR_DAYS <= today`) to prove a repaired save
 * runs exactly one day of daily events on its next load, and that a healthy VAR_DAYS is never touched. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_trainer.h"
#include "gen3_mirage.h"
#include "gen3_save.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

static uint8_t sb1[G3_SAVEBLOCK1_BYTES], sb2[0x1000], ref[G3_SAVEBLOCK1_BYTES];

static void put16(uint32_t off, int v) { sb1[off] = (uint8_t)v; sb1[off + 1] = (uint8_t)(v >> 8); }
static int  fires(int vdays, int today) { return vdays != today && vdays <= today; }   /* the game's guard */

static void game(PkGame g, uint32_t off, uint32_t mir, uint32_t flag_byte, int flag_bit, const char* label) {
  memset(sb1, 0xA5, sizeof sb1);
  /* Guy's Emerald, measured 2026-12-08: VAR_DAYS 10145 (~2027-10-10), in-game today 2026-12-08. */
  int today = gen3_rtc_days(2026, 12, 8) + 1;
  put16(off, 10145);
  CHECK(gen3_daily_day_get(sb1, g) == 10145, "get reads VAR_DAYS at the game's offset");
  CHECK(!fires(10145, today), "precondition: the stuck value really blocks UpdatePerDay");
  sb1[flag_byte] |= (uint8_t)(1u << flag_bit);   /* FLAG_SYS_CLOCK_SET on: UpdatePerDay runs */
  uint16_t h0, l0; mirage_get(sb1, g, &h0, &l0);
  memcpy(ref, sb1, sizeof sb1);
  CHECK(gen3_daily_day_repair(sb1, g, today), "a future VAR_DAYS is repaired");
  CHECK(gen3_daily_day_get(sb1, g) == today - 1, "repaired to today - 1");
  CHECK(fires(gen3_daily_day_get(sb1, g), today), "next load runs the daily events");
  CHECK(today - gen3_daily_day_get(sb1, g) == 1, "...for exactly one day");
  int diff = 0;
  for (uint32_t i = 0; i < sizeof sb1; i++)
    if (sb1[i] != ref[i] && !(i >= off && i < off + 2) && !(i >= mir && i < mir + 4)) diff++;
  CHECK(diff == 0, "only VAR_DAYS and the Mirage dice change");
  /* Review D2: the game's one forced rollover runs UpdateMirageRnd(1); it must land on the dice as it was. */
  { uint16_t h1, l1, h2, l2; mirage_get(sb1, g, &h1, &l1); mirage_advance(h1, l1, 1, &h2, &l2);
    CHECK(h2 == h0 && l2 == l0, "dice after the game's one-day roll == dice before the repair");
    CHECK(h1 != h0 || l1 != l0, "the dice really were pre-stepped"); }
  /* Clock-set flag off: the game never runs UpdatePerDay, so the dice must stay as they are. */
  put16(off, 10145); sb1[flag_byte] &= (uint8_t)~(1u << flag_bit);
  mirage_get(sb1, g, &h0, &l0);
  CHECK(gen3_daily_day_repair(sb1, g, today), "repaired with the clock flag off too");
  { uint16_t h1, l1; mirage_get(sb1, g, &h1, &l1);
    CHECK(h1 == h0 && l1 == l0, "clock flag off: dice untouched"); }
  sb1[flag_byte] |= (uint8_t)(1u << flag_bit);

  /* Healthy values are never touched: equal to today, behind today, and the never-set 0. */
  int keep[] = { today, today - 1, today - 400, 0 };
  for (unsigned k = 0; k < sizeof keep / sizeof keep[0]; k++) {
    put16(off, keep[k]); memcpy(ref, sb1, sizeof sb1);
    CHECK(!gen3_daily_day_repair(sb1, g, today), "a VAR_DAYS at/before today is left alone");
    CHECK(memcmp(ref, sb1, sizeof sb1) == 0, "...and no byte changes");
  }
  put16(off, today + 1);
  CHECK(gen3_daily_day_repair(sb1, g, today) && gen3_daily_day_get(sb1, g) == today - 1, "one day ahead is repaired");
  put16(off, 0xFFFF);
  CHECK(gen3_daily_day_repair(sb1, g, today) && gen3_daily_day_get(sb1, g) == today - 1, "0xFFFF is repaired");
  CHECK(!gen3_daily_day_repair(sb1, g, 0), "a nonsense today (0) writes nothing");

  /* End to end as the screen does it: autosync SaveBlock2, re-read the in-game day, repair SaveBlock1. */
  memset(sb2, 0, sizeof sb2); put16(off, 10145);
  CHECK(gen3_clock_autosync(sb2, 2026, 12, 8, 14, 30, 0), "autosync succeeds");
  Gen3ClockInfo ci; gen3_clock_read(sb2, gen3_rtc_days(2026, 12, 8), 14 * 3600 + 30 * 60, 1, &ci);
  CHECK(ci.local_days + 1 == today, "in-game day after the sync is today");
  CHECK(gen3_clock_game_day(sb2, gen3_rtc_days(2026, 12, 8), 14 * 3600 + 30 * 60) == 9839,
        "review D3: 2026-12-08 with a zero offset is game day 9839 (the emulator's own VAR_DAYS)");
  CHECK(gen3_daily_day_repair(sb1, g, ci.local_days + 1) && fires(gen3_daily_day_get(sb1, g), today),
        "sync + repair unfreezes the daily events");
  /* Manual set to an EARLIER date: VAR_DAYS of today becomes future and must follow it back. */
  put16(off, today);
  CHECK(gen3_clock_manual(sb2, 2026, 12, 8, 14, 30, 0, 2026, 11, 1, 9, 0, 0), "manual set succeeds");
  gen3_clock_read(sb2, gen3_rtc_days(2026, 12, 8), 14 * 3600 + 30 * 60, 1, &ci);
  CHECK(ci.local_days == gen3_rtc_days(2026, 11, 1), "manual in-game day is the set date");
  CHECK(gen3_daily_day_repair(sb1, g, ci.local_days + 1) &&
        gen3_daily_day_get(sb1, g) == gen3_rtc_days(2026, 11, 1), "manual back-set pulls VAR_DAYS back too");
  printf("%-8s VAR_DAYS @0x%04X ok\n", label, (unsigned)off);
}

int main(void) {
  game(PK_EMERALD, 0x141C, 0x13E4, 0x1270 + 0x895 / 8, 0x895 & 7, "Emerald");
  game(PK_RS,      0x13C0, 0x1388, 0x1220 + 0x835 / 8, 0x835 & 7, "RS");
  memset(sb1, 0, sizeof sb1);
  CHECK(gen3_daily_day_get(sb1, PK_FRLG) == -1, "FRLG has no VAR_DAYS here");
  CHECK(!gen3_daily_day_repair(sb1, PK_FRLG, 9000), "FRLG is never written");
  printf(fails ? "\n%d FAILURES\n" : "\nOK: host_dailyday_test (0 failures)\n", fails);
  return fails ? 1 : 0;
}

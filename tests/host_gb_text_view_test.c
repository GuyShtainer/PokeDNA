/* source/gb_text_view.h, and the promise behind it: the screen draws a full stop for
 * byte 0xF2 while the save keeps the byte. Trainer name, Hall of Fame nickname and box
 * name each get a 0xF2; an unchanged write and a write of another field must leave the
 * bytes alone, and the editors' start text must still say "{F2}".
 *
 *   cc -std=c11 -Wall -Wextra -I source -I tests tests/host_gb_text_view_test.c \
 *      source/gb_trainer.c source/gb_hof.c source/gb_boxnames.c source/gb_fields.c source/gb_session.c source/gb_edit.c \
 *      source/gen1_save.c source/gen1_write.c source/gen2_save.c source/gen2_write.c \
 *      source/data_tables.c source/item_map_g2g3.c source/item_map_g1g2.c source/gb_item_names.c source/gb_bag.c source/gen3_to_gb.c source/gb_sidecar.c source/bank_cell.c source/gen3_edit.c \
 *      source/gen3_mon.c source/gen3_box.c source/gen3_save.c source/gen3_daycare.c source/rom_gbitem.c \
 *      -o /tmp/hgbtv && /tmp/hgbtv
 *
 * Corpus: Guy's own cartridge dumps (gitignored, read into memory only). Missing = SKIP.
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#include "gb_text_view.h"
#include "gb_trainer.h"
#include "gb_hof.h"
#include "gb_boxnames.h"
#include "rom_gbitem.h"

static int g_fail = 0, g_check = 0, g_ran = 0;
#define CHECKF(c, ...) do { g_check++; if (!(c)) { printf("  !! FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static uint8_t g_img[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_keep[G2_SAVE_SIZE + G2_MAX_RTC_TAIL];
static uint8_t g_scratch[GBS_SCRATCH_BYTES];

static bool open_save(const char* file, GbSession* s, uint32_t* len) {
  char p[512];
  snprintf(p, sizeof p, "%s/gb/%s", PDNA_ROMS, file);
  FILE* f = fopen(p, "rb");
  if (!f) { printf("  SKIP %s (not present)\n", file); return false; }
  *len = (uint32_t)fread(g_img, 1, sizeof g_img, f);
  fclose(f);
  if (gbs_open(s, g_img, *len, g_scratch, sizeof g_scratch) != GBS_OK) {
    CHECKF(0, "%s: open", file); return false;
  }
  g_ran++;
  return true;
}

static void view_cases(void) {
  char a[32] = "{F2}AB{F2}{F2}C{F2}";
  gb_text_view(a);
  CHECKF(strcmp(a, ".AB..C.") == 0, "view: '%s'", a);
  char b[32] = "{F1} {F2 F2} {";
  gb_text_view(b);
  CHECKF(strcmp(b, "{F1} {F2 F2} {") == 0, "view must leave other braces: '%s'", b);
}

static void trainer(const char* file) {
  GbSession s; uint32_t len;
  if (!open_save(file, &s, &len)) return;
  GbTrainer t;
  CHECKF(gbt_read(&s, &t), "%s: read", file);
  strcpy(t.name, "AB{F2}");
  CHECKF(gbt_write(&s, &t) == GBS_OK, "%s: plant 0xF2", file);
  CHECKF(gbt_read(&s, &t), "%s: reread", file);
  CHECKF(t.name_raw[2] == 0xF2, "%s: planted byte 0x%02X", file, t.name_raw[2]);
  CHECKF(strcmp(t.name, "AB{F2}") == 0, "%s: editor start text '%s'", file, t.name);
  memcpy(g_keep, g_img, len);
  CHECKF(gbt_write(&s, &t) == GBS_OK, "%s: unchanged write", file);
  CHECKF(memcmp(g_keep, g_img, len) == 0, "%s: an unchanged trainer write moved bytes", file);
  uint8_t raw[GB_NAME_BYTES]; memcpy(raw, t.name_raw, sizeof raw);
  t.money = t.money == 1234 ? 1235 : 1234;
  CHECKF(gbt_write(&s, &t) == GBS_OK, "%s: money write", file);
  CHECKF(gbt_read(&s, &t), "%s: reread 2", file);
  CHECKF(memcmp(raw, t.name_raw, sizeof raw) == 0, "%s: a money edit moved the trainer name", file);
}

static void hof(const char* file) {
  GbSession s; uint32_t len;
  if (!open_save(file, &s, &len)) return;
  GbHofTeam t;
  if (gbh_team_count_present(&s) < 1) {
    memset(&t, 0, sizeof t);
    t.n = 1; t.mon[0].present = true; t.mon[0].dex = 25; t.mon[0].level = 50;
    strcpy(t.mon[0].nick, "PIKA");
    CHECKF(gbh_append_team(&s, &t) == GBS_OK, "%s: append", file);
  }
  CHECKF(gbh_team(&s, 0, &t), "%s: team", file);
  strcpy(t.mon[0].nick, "AB{F2}");
  CHECKF(gbh_set_mon(&s, 0, 0, &t.mon[0]) == GBS_OK, "%s: plant 0xF2", file);
  CHECKF(gbh_team(&s, 0, &t), "%s: reread", file);
  CHECKF(strcmp(t.mon[0].nick, "AB{F2}") == 0, "%s: editor start text '%s'", file, t.mon[0].nick);
  memcpy(g_keep, g_img, len);
  CHECKF(gbh_set_mon(&s, 0, 0, &t.mon[0]) == GBS_OK, "%s: unchanged write", file);
  CHECKF(memcmp(g_keep, g_img, len) == 0, "%s: an unchanged Hall of Fame write moved bytes", file);
  t.mon[0].level = (uint8_t)(t.mon[0].level % 100 + 1);
  CHECKF(gbh_set_mon(&s, 0, 0, &t.mon[0]) == GBS_OK, "%s: level write", file);
  CHECKF(gbh_team(&s, 0, &t), "%s: reread 2", file);
  CHECKF(strcmp(t.mon[0].nick, "AB{F2}") == 0, "%s: a level edit moved the nickname: '%s'", file, t.mon[0].nick);
}

static void box(const char* file) {
  GbSession s; uint32_t len;
  if (!open_save(file, &s, &len)) return;
  char cur[GB_TEXT_MAX], other[GB_TEXT_MAX];
  CHECKF(gbbn_rename(&s, 0, "AB{F2}") == GBS_OK, "%s: plant 0xF2", file);
  CHECKF(gbbn_read(&s, 0, cur, sizeof cur), "%s: read", file);
  CHECKF(strcmp(cur, "AB{F2}") == 0, "%s: editor start text '%s'", file, cur);
  memcpy(g_keep, g_img, len);
  CHECKF(gbbn_rename(&s, 0, cur) == GBS_OK, "%s: unchanged write", file);
  CHECKF(memcmp(g_keep, g_img, len) == 0, "%s: an unchanged box rename moved bytes", file);
  CHECKF(gbbn_rename(&s, 1, "OTHER") == GBS_OK, "%s: rename box 2", file);
  CHECKF(gbbn_read(&s, 0, other, sizeof other) && strcmp(other, cur) == 0, "%s: renaming box 2 moved box 1: '%s'", file, other);
}

static int glyph_cols(const char* s) {
  int n = 0;
  for (; *s; s++) if ((*s & 0xC0) != 0x80) n++;
  return n;
}

static int letters(const char* s) {
  int n = 0;
  for (; *s; s++) if (*s != ' ' && *s != '-') n++;
  return n;
}

static void wrap_cases(void) {
  char a[64], b[64];
  gb_text_wrap2("Opens the garden gate now.", 18, glyph_cols, a, b, 64);
  CHECKF(strcmp(a, "Opens the garden") == 0 && strcmp(b, "gate now.") == 0, "wrap: '%s' / '%s'", a, b);
  gb_text_wrap2("short", 18, glyph_cols, a, b, 64);
  CHECKF(strcmp(a, "short") == 0 && !b[0], "wrap one line: '%s' / '%s'", a, b);
  gb_text_wrap2("123456789012345678 abc", 18, glyph_cols, a, b, 64);
  CHECKF(strcmp(a, "123456789012345678") == 0 && strcmp(b, "abc") == 0, "wrap exact fit: '%s' / '%s'", a, b);
  gb_text_wrap2("Paints my blue-grey fence. (WET)", 18, glyph_cols, a, b, 64);
  CHECKF(strcmp(a, "Paints my blue-") == 0 && strcmp(b, "grey fence. (WET)") == 0, "wrap after a hyphen: '%s' / '%s'", a, b);
  gb_text_wrap2("A lamp with a yellow paper shade.", 18, glyph_cols, a, b, 64);
  CHECKF(strcmp(a, "A lamp with a yel-") == 0 && strcmp(b, "low paper shade.") == 0, "wrap inside a word: '%s' / '%s'", a, b);
  gb_text_wrap2("POK\xC3\xA9MON POK\xC3\xA9MON", 7, glyph_cols, a, b, 64);
  CHECKF(glyph_cols(a) <= 7 && glyph_cols(b) <= 7 && b[0], "wrap counts cells, not bytes: '%s' / '%s'", a, b);
  gb_text_wrap2("aaaa bbbb cccc dddd", 4, glyph_cols, a, b, 64);
  CHECKF(strcmp(a, "aaaa") == 0 && strcmp(b, "bbbb") == 0, "wrap drops the rest whole: '%s' / '%s'", a, b);
  gb_text_wrap2("", 4, glyph_cols, a, b, 64);
  CHECKF(!a[0] && !b[0], "wrap empty");
}

/* Every item description of the user's own Gold ROM lands whole in the pack's two 18-cell lines. */
typedef struct { FILE* f; } RomFile;
static bool rom_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  FILE* f = ((RomFile*)ctx)->f;
  return fseek(f, (long)off, SEEK_SET) == 0 && fread(dst, 1, len, f) == len;
}

static void wrap_rom(const char* file) {
  char p[512];
  snprintf(p, sizeof p, "%s/gb/%s", PDNA_ROMS, file);
  RomFile r = { fopen(p, "rb") };
  if (!r.f) { printf("  SKIP %s (not present)\n", file); return; }
  fseek(r.f, 0, SEEK_END);
  uint32_t size = (uint32_t)ftell(r.f);
  RomGbItem gi;
  CHECKF(rom_gbitem_open(&gi, rom_read, &r, size), "%s: item table", file);
  int got = 0, lost = 0;
  for (int id = 1; id <= (int)ROM_GBITEM_MAX_ID; id++) {
    char d[ROM_GBITEM_DESC_MAX], a[64], b[64], j[130];
    if (rom_gbitem_desc(&gi, (uint8_t)id, d, (int)sizeof d) <= 0) continue;
    got++;
    gb_text_wrap2(d, 18, glyph_cols, a, b, 64);
    snprintf(j, sizeof j, "%s%s", a, b);                 /* every letter, whatever the break did with ' ' and '-' */
    if (letters(j) != letters(d) || glyph_cols(a) > 18 || glyph_cols(b) > 18) {
      lost++; printf("  .. %s id %d does not fit: '%s'\n", file, id, d);
    }
  }
  g_ran++;
  CHECKF(got > 50 && lost == 0, "%s: %d descriptions, %d cut", file, got, lost);
  fclose(r.f);
}

int main(void) {
  view_cases();
  wrap_cases();
  wrap_rom("Gold.gbc");
  trainer("Red.sav");
  trainer("Gold.sav");
  trainer("Crystal.sav");
  hof("Red.sav");
  hof("Gold.sav");
  box("Gold.sav");
  box("Crystal.sav");
  printf("host_gb_text_view_test: %d checks, %d FAILED, %d corpus cases%s\n", g_check, g_fail, g_ran,
         g_ran ? "" : " (SKIP: no corpus)");
  return g_fail ? 1 : 0;
}

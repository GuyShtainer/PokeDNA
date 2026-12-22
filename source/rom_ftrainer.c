/* Battle Frontier trainer-name reader. Pure C: no tonc, no FatFs, no GBA headers. See rom_ftrainer.h. */
#include <string.h>
#include "rom_ftrainer.h"

static uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Table base when this build is pinned and the whole table lies inside the image; else 0. */
static uint32_t table_base(const RomCtx* c) {
  uint32_t tab = rom_ftrainers_addr(c);
  if (!tab || !rom_ptr_ok(c, tab) || !rom_ptr_ok(c, tab + (uint32_t)ROM_FTRAINER_COUNT * ROM_FTRAINER_ROW - 1u)) return 0;
  return tab;
}

static bool row_ok(const RomCtx* c, uint32_t tab, int id) {
  uint8_t r[ROM_FTRAINER_ROW];
  if (!rom_read_at(c, tab + (uint32_t)id * ROM_FTRAINER_ROW, r, sizeof r)) return false;
  if (r[0] > 71 || r[1] || r[2] || r[3]) return false;
  bool term = false;
  for (int k = 4; k < 12; k++) if (r[k] == 0xFF) { term = true; break; }
  return term && rom_ptr_ok(c, le32(r + 48));
}

bool rom_ftrainer_table_ok(const RomCtx* c) {
  uint32_t tab = table_base(c);
  if (!tab) return false;
  for (int id = 0; id < 16; id++) if (!row_ok(c, tab, id)) return false;
  return row_ok(c, tab, ROM_FTRAINER_COUNT - 1);
}

bool rom_ftrainer_name(const RomCtx* c, RomScriptWin* w, int id, char name[ROM_FTRAINER_NAME]) {
  uint32_t tab = table_base(c);
  if (!w || !name || !tab || id < 0 || id >= ROM_FTRAINER_COUNT) return false;
  return rom_text_decode_line(c, w, tab + (uint32_t)id * ROM_FTRAINER_ROW + 4u, name, ROM_FTRAINER_NAME) >= 0;
}

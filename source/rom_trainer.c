/* Trainer table reader. Pure C: no tonc, no FatFs, no GBA headers. See rom_trainer.h. */
#include <string.h>
#include "rom_trainer.h"

#define CLASS_ENTRY 13u
#define CHUNK       200u    /* stack buffer for the shape check: 5 records or 15 class names */

static uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Per-game constants: record count, class count, class-table distance below gTrainers. */
static bool game_consts(const RomCtx* c, int* ntr, int* ncls, uint32_t* back) {
  if (!c) return false;
  switch (c->kind) {
    case ROM_EMERALD:   *ntr = 855; *ncls = 66;  *back = 0x35C; return true;
    case ROM_RUBY:
    case ROM_SAPPHIRE:  *ntr = 694; *ncls = 58;  *back = 0x2F4; return true;
    case ROM_FIRERED:
    case ROM_LEAFGREEN: *ntr = 743; *ncls = 107; *back = 0x570; return true;
    default:            return false;
  }
}

int rom_trainer_count(const RomCtx* c) {
  int n, k; uint32_t b;
  return game_consts(c, &n, &k, &b) ? n : 0;
}

int rom_trainer_class_count(const RomCtx* c) {
  int n, k; uint32_t b;
  return game_consts(c, &n, &k, &b) ? k : 0;
}

/* Table base, class-table base and counts in one place; false if the build is not pinned. */
static bool table_info(const RomCtx* c, uint32_t* tab, uint32_t* cls_tab, int* ntr, int* ncls) {
  uint32_t back;
  if (!game_consts(c, ntr, ncls, &back)) return false;
  *tab = rom_trainers_addr(c);
  if (!*tab || *tab < ROM_BASE + back) return false;
  *cls_tab = *tab - back;
  return rom_ptr_ok(c, *cls_tab) && rom_ptr_ok(c, *tab + (uint32_t)*ntr * ROM_TRAINER_REC - 1u);
}

static bool check_records(const RomCtx* c, uint32_t tab, int ncls) {
  uint8_t b[CHUNK];
  for (int first = 0; first <= 16; first += 5) {
    int cnt = (first + 5 <= 17) ? 5 : 17 - first;
    if (!rom_read_at(c, tab + (uint32_t)first * ROM_TRAINER_REC, b, (uint32_t)cnt * ROM_TRAINER_REC)) return false;
    for (int i = 0; i < cnt; i++) {
      const uint8_t* r = b + i * ROM_TRAINER_REC;
      int id = first + i;
      uint8_t party = r[0x20];
      uint32_t pp = le32(r + 0x24);
      if (id == 0) { if (party != 0 || pp != 0) return false; continue; }
      if (party < 1 || party > 6 || !rom_ptr_ok(c, pp) || r[1] >= ncls) return false;
    }
  }
  return true;
}

static bool check_class_names(const RomCtx* c, uint32_t cls_tab, int ncls) {
  uint8_t b[CHUNK];
  const int per = (int)(CHUNK / CLASS_ENTRY);          /* 15 entries per read */
  for (int first = 0; first < ncls; first += per) {
    int cnt = (first + per <= ncls) ? per : ncls - first;
    if (!rom_read_at(c, cls_tab + (uint32_t)first * CLASS_ENTRY, b, (uint32_t)cnt * CLASS_ENTRY)) return false;
    for (int i = 0; i < cnt; i++) {
      bool term = false;
      for (uint32_t k = 0; k < CLASS_ENTRY; k++) if (b[(uint32_t)i * CLASS_ENTRY + k] == 0xFF) { term = true; break; }
      if (!term) return false;
    }
  }
  return true;
}

bool rom_trainer_table_ok(const RomCtx* c) {
  uint32_t tab, cls_tab; int ntr, ncls;
  if (!table_info(c, &tab, &cls_tab, &ntr, &ncls)) return false;
  return check_records(c, tab, ncls) && check_class_names(c, cls_tab, ncls);
}

bool rom_trainer_read(const RomCtx* c, RomScriptWin* w, int id, uint8_t* cls, char name[ROM_TRAINER_NAME]) {
  uint32_t tab, cls_tab; int ntr, ncls;
  if (!w || !cls || !name || !table_info(c, &tab, &cls_tab, &ntr, &ncls)) return false;
  if (id < 0 || id >= ntr) return false;
  uint32_t rec = tab + (uint32_t)id * ROM_TRAINER_REC;
  uint8_t cb;
  if (!rom_script_win_read(c, w, rec + 1, &cb, 1)) return false;
  if (rom_text_decode_line(c, w, rec + 4, name, ROM_TRAINER_NAME) < 0) return false;
  *cls = cb;
  return true;
}

bool rom_trainer_class_name(const RomCtx* c, RomScriptWin* w, int cls, char out[ROM_TRAINER_CLASS]) {
  uint32_t tab, cls_tab; int ntr, ncls;
  if (!w || !out || !table_info(c, &tab, &cls_tab, &ntr, &ncls)) return false;
  if (cls < 0 || cls >= ncls) return false;
  return rom_text_decode_line(c, w, cls_tab + (uint32_t)cls * CLASS_ENTRY, out, ROM_TRAINER_CLASS) >= 0;
}

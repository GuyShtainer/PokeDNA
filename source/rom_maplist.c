/* Whole-game map-list scanner (MAP-LISTS-DESIGN 2.1-2.5). Pure C; see rom_maplist.h. */
#include <string.h>
#include "rom_maplist.h"
#include "obj_role.h"
#include "rom_gift.h"
#include "rom_trainer.h"
#include "data_tables.h"
#include "gen3_items.h"
#include "pdna_layout.h"

#define HDR_BYTES    24u
#define FS_BYTES     520u      /* DWORD[130] = (2 + 2 * 64) * 4                         */
#define WIN_BYTES    ((uint32_t)sizeof(RomScriptWin))
#define TOUCH_BYTES  ML_MASK_BYTES      /* one bit per save flag (2,400)                          */
#define HPOOL_BYTES  96u       /* 16 x (x, y, flag) for the map overlay (S8)             */
#define FLAG_BYTES   300u
#define MAX_MAPS     600
#define SECRET_BASE_SECTION 0x56
#define BG_HIDDEN_ITEM 7
#define MAX_REFS     16
#define SCRIPT_ENTRIES_CHUNK 6   /* 6 x 5 B = 30 B per windowed read */

_Static_assert(sizeof(MlHeader) == 24, "header is 24 bytes");
_Static_assert(sizeof(MlRow) == 10, "row is 10 bytes");
_Static_assert(sizeof(MlMap) == 3, "map entry is 3 bytes");
_Static_assert(sizeof(RomScriptWin) == 520, "window part is 520 bytes");

static uint32_t up4(uint32_t v) { return (v + 3u) & ~3u; }

static uint32_t layout_rows(const RomCtx* c, uint16_t rowcap, MlLayout* L);

/* Row capacity = whatever the 19,440-byte borrow has left after the fixed parts and the map table,
 * in 10-byte rows, clamped to what the list-time overlay can index (Emerald 1,336 against the 1,212 retail rows).
 * 0 for an unknown ROM. */
static uint16_t row_cap(const RomCtx* c) {
  MlLayout L;
  if (!layout_rows(c, 1, &L)) return 0;
  uint32_t fixed = L.off_rows + up4((uint32_t)L.nmaps * (uint32_t)sizeof(MlMap));
  if (fixed >= ML_BORROW_BYTES) return 0;
  uint32_t avail = ML_BORROW_BYTES - fixed, rc = avail / (uint32_t)sizeof(MlRow);
  if (rc > 0xFFFFu) rc = 0xFFFFu;
  if (rc && up4(rc * (uint32_t)sizeof(MlRow)) > avail) rc--;          /* up4 pads at most 2 bytes */
  /* The list-time overlay (S5b: a u16 filtered index per row + the trainer match bitmap) reuses the scan overlay's
   * bytes, so it must hold one index entry per row: clamp to that (P450 MINOR-5). */
  uint32_t ov = L.off_rows - L.off_overlay, bm = up4(((uint32_t)rom_trainer_count(c) + 7u) / 8u);
  uint32_t ix = ov > bm ? (ov - bm) / 2u : 0u;
  if (rc > ix) rc = ix;
  return (uint16_t)rc;
}

static bool is_frlg(const RomCtx* c) { return c->kind == ROM_FIRERED || c->kind == ROM_LEAFGREEN; }

/* Save flag count: Emerald 2,400, the rest 2,304 (gen3_flags.c). */
static int flag_limit(const RomCtx* c) { return c->kind == ROM_EMERALD ? 2400 : 2304; }

static uint32_t layout_rows(const RomCtx* c, uint16_t rowcap, MlLayout* L) {
  int ntr = rom_trainer_count(c);
  if (!c || !rowcap || ntr <= 0 || c->total_maps == 0 || c->total_maps > MAX_MAPS) return 0;
  memset(L, 0, sizeof *L);
  L->nmaps = c->total_maps;
  L->rowcap = rowcap;
  uint32_t o = HDR_BYTES;
  L->off_fastseek = o;     o += FS_BYTES;
  L->off_window = o;       o += WIN_BYTES;
  L->off_touched = o;      o += TOUCH_BYTES;
  L->off_hidden_pool = o;  o += HPOOL_BYTES;
  L->off_overlay = o;
  L->off_events = o;       o += up4((uint32_t)L->nmaps * 4u);
  L->off_reset = o;        o += up4(FLAG_BYTES);
  L->off_fseen = o;        o += up4(FLAG_BYTES);
  L->off_tseen = o;        o += up4(((uint32_t)ntr + 7u) / 8u);
  L->off_rows = o;         o += up4((uint32_t)rowcap * (uint32_t)sizeof(MlRow));
  L->off_maps = o;         o += up4((uint32_t)L->nmaps * (uint32_t)sizeof(MlMap));
  L->total = o;
  return o;
}

uint32_t ml_layout(const RomCtx* c, MlLayout* out) {
  if (!c || !out) return 0;
  return layout_rows(c, row_cap(c), out);
}

/* ------------------------------------------------------------------ bit helpers */
static bool bit_get(const uint8_t* b, int i) { return (b[i >> 3] >> (i & 7)) & 1; }
static void bit_set(uint8_t* b, int i) { b[i >> 3] = (uint8_t)(b[i >> 3] | (1u << (i & 7))); }

/* ------------------------------------------------------------------ scan state */
typedef struct {
  const RomCtx* c;
  RomScriptWin* w;
  MlRow*        rows;
  MlMap*        maps;
  uint32_t*     evp;
  uint8_t      *reset, *fseen, *tseen;
  MlStats*      st;
  uint16_t      nrows, rowcap;
  uint16_t      flag_lim;
  uint8_t       frlg, full;
  uint8_t       daily;         /* the game has a daily-flag range (Emerald, Ruby, Sapphire) */
  uint8_t       hack;          /* the ROM is not a retail build: People groups come from the inanimate bit */
  int8_t        gtab;          /* obj_group table (OG_T_*) */
} Scan;

/* Sets list and class and KEEPS the People group in bits 5-7 (B509 M1: a collapse and a RESET reclass must not lose it). */
static void set_pack(MlRow* r, int list, int cls) {
  r->pack = (uint8_t)((r->pack & 0xE0u) | (uint32_t)(list & 3) | (uint32_t)((cls & 7) << 2));
}

static void set_group(MlRow* r, int group) {
  r->pack = (uint8_t)((r->pack & 0x1Fu) | ((uint32_t)(group & 7) << 5));
}

/* Adds a row or collapses it into the existing one (same list + flag; People temp flags are
 * also keyed by map). A collapsed row keeps the first object, counts +1 shared and keeps the
 * strongest class (numeric max: gated > story > plain, object > plain). */
static void add_row(Scan* s, int list, int cls, int flag, int id, int map, int idx, uint32_t spare, int group) {
  if (flag < 0 || flag >= (int)s->flag_lim) { s->st->flag_oob++; return; }
  uint8_t* seen = (list == ML_LIST_TRAINERS) ? s->tseen : s->fseen;
  int key = (list == ML_LIST_TRAINERS) ? id : flag;
  bool by_map = (list == ML_LIST_PEOPLE && flag < 0x20);
  if (bit_get(seen, key)) {
    for (int i = 0; i < s->nrows; i++) {
      MlRow* r = &s->rows[i];
      if (ML_ROW_LIST(r) != list || r->flag != (uint16_t)flag || (by_map && r->map != (uint16_t)map)) continue;
      if (r->shared < 255) r->shared++;
      if (cls > ML_ROW_CLASS(r)) set_pack(r, list, cls);
      return;
    }
  }
  if (s->nrows >= s->rowcap) { s->full = 1; return; }
  MlRow* r = &s->rows[s->nrows++];
  r->map = (uint16_t)map; r->flag = (uint16_t)flag; r->idx = (uint8_t)idx; r->shared = 0;
  r->pack = 0;
  set_pack(r, list, cls);
  set_group(r, group);
  if (list == ML_LIST_PEOPLE) { r->id = (uint16_t)spare; r->spare = (uint8_t)(spare >> 16); }
  else                        { r->id = (uint16_t)id;    r->spare = (uint8_t)spare; }
  bit_set(seen, key);
}

/* ---------------------------------------------------------------- classification */
static bool decor_flag(const RomCtx* c, uint16_t f) {
  if (c->kind == ROM_EMERALD) return f >= 0xAE && f <= 0xBB;
  if (c->kind == ROM_RUBY || c->kind == ROM_SAPPHIRE) return f >= 0xAD && f <= 0xBA;
  return false;
}

/* The trainer class of one ref (single-id objects): gated / story / plain (2.2 + Guy 2026-11-30). */
static int classify_ref(Scan* s, const RomTrainerRef* r) {
  if (!r->on_entry || r->type == 3 || (s->frlg && r->type == 9)) return ML_C_GATED;
  uint8_t end = 0;
  uint8_t m = rom_script_trainer_after(s->c, s->w, r->pc, (uint16_t)(0x500u + r->id), ML_AFTER_THROUGH_COND != 0, &end);
  if (m & ROM_STORY_UNKNOWN) { s->st->story_unknown++; return ML_C_GATED; }
  if (m) return ML_C_STORY;
  if (end == ROM_STORY_END_COND) s->st->story_cond++;
  return ML_C_PLAIN;
}

/* Walks the object's script for trainers; adds their rows. */
static void object_trainers(Scan* s, int mi, int oi, const RomObjectEvent* o) {
  RomTrainerRef refs[MAX_REFS];
  int n = rom_script_trainer_refs(s->c, s->w, o->script, refs, MAX_REFS);
  int ntr = rom_trainer_count(s->c), k = 0;
  s->st->raw_refs = (uint16_t)(s->st->raw_refs + n);
  for (int i = 0; i < n; i++) {
    if (!s->frlg && refs[i].type >= 9 && refs[i].type <= 12) { s->st->dropped_types++; continue; }
    if (refs[i].id >= ntr) { s->st->dropped_ids++; continue; }
    refs[k++] = refs[i];
  }
  s->st->trainer_refs = (uint16_t)(s->st->trainer_refs + k);
  for (int i = 0; i < k; i++) {
    int cls = (k >= 2) ? ML_C_GATED : classify_ref(s, &refs[i]);
    add_row(s, ML_LIST_TRAINERS, cls, 0x500 + refs[i].id, refs[i].id, mi, oi, 0, OG_PEOPLE);
  }
}

static uint32_t dialog_off(const RomCtx* c, RomScriptWin* w, uint32_t script, bool* found) {
  RomDialogRef d;
  *found = false;
  if (!script || !rom_script_find_dialog_w(c, w, script, &d)) return 0;
  *found = true;
  return (d.text_addr - ROM_BASE) & 0xFFFFFFu;
}

static uint32_t people_text(Scan* s, uint32_t script) {
  bool found;
  uint32_t t = dialog_off(s->c, s->w, script, &found);
  if (found) s->st->people_text++;
  return t;
}

/* The People group of one object. A retail ROM: the id tables (obj_group.c). A hack ROM: the graphics info's
 * "inanimate" bit alone (inanimate -> Other, else People); an invisible object is Other either way. */
#define OEGI_FLAGS_OFF 0x0C
#define OEGI_INANIMATE 0x40u
static int object_group(const RomCtx* c, RomScriptWin* w, int gtab, bool hack, const RomObjectEvent* o) {
  bool inv = o->movement_type == OG_MOVE_INVISIBLE;
  if (!hack) return og_group(gtab, o->graphics_id, inv);
  if (inv) return OG_OTHER;
  uint32_t pa = c->gfx_info_ptrs + (uint32_t)o->graphics_id * 4u;
  uint8_t t[4]; uint8_t fl;
  if (!c->gfx_info_ptrs || !rom_script_win_read(c, w, pa, t, 4)) return OG_PEOPLE;
  uint32_t info = (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
  if (!rom_ptr_ok(c, info + OEGI_FLAGS_OFF) || !rom_script_win_read(c, w, info + OEGI_FLAGS_OFF, &fl, 1)) return OG_PEOPLE;
  return og_group_inanimate((fl & OEGI_INANIMATE) != 0);
}

static bool is_ball(const RomCtx* c, const RomObjectEvent* o) {
  return o->graphics_id == (is_frlg(c) ? 92u : 59u);
}

static void object_visit(Scan* s, int mi, int oi, const RomObjectEvent* o) {
  if (o->kind != 0) { s->st->clones++; return; }
  if (o->flag_id && decor_flag(s->c, o->flag_id)) { s->st->decor++; return; }
  int grp = object_group(s->c, s->w, s->gtab, s->hack, o);
  if (is_ball(s->c, o)) {                                  /* item ball */
    if (!o->flag_id) { s->st->ball_noflag++; return; }
    if (!o->script)  { s->st->ball_script0++; return; }
    uint16_t item = rom_script_item_ball(s->c, o->script);
    if (item) add_row(s, ML_LIST_ITEMS, ML_C_PLAIN, o->flag_id, item, mi, oi, 0, OG_PEOPLE);
    else      add_row(s, ML_LIST_PEOPLE, ML_C_OBJECT, o->flag_id, 0, mi, oi, 0, grp);
    return;
  }
  if (o->script) object_trainers(s, mi, oi, o);
  if (o->flag_id) {
    s->st->people_objs++;
    add_row(s, ML_LIST_PEOPLE, o->flag_id < 0x20 ? ML_C_TEMP : ML_C_PLAIN, o->flag_id, 0, mi, oi,
            people_text(s, o->script), grp);
  } else if (o->script && s->daily) {
    uint16_t df;                                           /* B509: a person with no hide flag whose gift is locked daily */
    if (rom_script_daily_gate(s->c, s->w, o->script, &df) && ml_is_daily(s->c->kind, df)) {
      s->st->daily_objs++;
      add_row(s, ML_LIST_PEOPLE, ML_C_GIFT, df, 0, mi, oi, people_text(s, o->script), grp);
    }
  }
}

static void hidden_visit(Scan* s, int mi, int bi, const RomBgEvent* b) {
  uint32_t p = b->param;
  int flag, qty = 1;
  if (s->frlg) { flag = (int)((p >> 16) & 0xFFu) + 0x3E8; qty = (int)((p >> 24) & 0x7Fu); }
  else         { flag = (int)(p >> 16) + (s->c->kind == ROM_EMERALD ? 0x1F4 : 0x258); }
  add_row(s, ML_LIST_HIDDEN, ML_C_PLAIN, flag, (int)(p & 0xFFFFu), mi, bi, (uint32_t)(qty > 255 ? 255 : qty), OG_PEOPLE);
}

/* ------------------------------------------------------------ map-script reset bitmap */
/* MapScripts entries are 5 bytes (u8 type, u32 ptr), ended by type 0. Types 1, 3, 5, 6, 7
 * run scripts; 2 and 4 are var-keyed tables and are not walked (2.2). */
static void reset_scan(Scan* s, uint32_t table) {
  if (!table || !rom_ptr_ok(s->c, table)) return;
  uint16_t fl[32];
  for (int chunk = 0; chunk < 4; chunk++) {
    uint8_t b[SCRIPT_ENTRIES_CHUNK * 5];
    if (!rom_script_win_read(s->c, s->w, table + (uint32_t)chunk * sizeof b, b, sizeof b)) return;
    for (int e = 0; e < SCRIPT_ENTRIES_CHUNK; e++) {
      const uint8_t* p = b + e * 5;
      uint8_t ty = p[0];
      if (ty == 0) return;
      if (ty != 1 && ty != 3 && ty != 5 && ty != 6 && ty != 7) continue;
      uint32_t sp = (uint32_t)p[1] | ((uint32_t)p[2] << 8) | ((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 24);
      int k = rom_script_flag_writes(s->c, s->w, sp, fl, 32);
      for (int j = 0; j < k; j++) if (fl[j] < s->flag_lim) bit_set(s->reset, fl[j]);
    }
  }
}

/* ------------------------------------------------------------------- one map */
static void map_events_walk(Scan* s, int mi, const RomMapHeader* h) {
  RomMapEvents ev;
  if (!h->events || !rom_map_events(s->c, h->events, &ev)) return;
  for (int i = 0; i < ev.object_count && !s->full; i++) {
    RomObjectEvent o;
    if (rom_object_event(s->c, &ev, i, &o)) object_visit(s, mi, i, &o);
  }
  for (int i = 0; i < ev.bg_count && !s->full; i++) {
    RomBgEvent b;
    if (rom_bg_event(s->c, &ev, i, &b) && b.kind == BG_HIDDEN_ITEM) hidden_visit(s, mi, i, &b);
  }
}

static int object_count_of(const Scan* s, const RomMapHeader* h) {
  RomMapEvents ev;
  return (h->events && rom_map_events(s->c, h->events, &ev)) ? ev.object_count : 0;
}

static void map_visit(Scan* s, int mi, int g, int n) {
  RomMapHeader h;
  MlMap* m = &s->maps[mi];
  m->group = (uint8_t)g; m->num = (uint8_t)n; m->section = 0xFF;
  s->evp[mi] = 0;
  if (!rom_map_header(s->c, g, n, &h)) return;
  m->section = h.mapsec;
  reset_scan(s, h.scripts);                              /* every map, duplicates and secret bases too */
  if (!h.events) return;
  for (int i = 0; i < mi; i++) if (s->evp[i] == h.events) { s->st->dup_maps++; return; }
  s->evp[mi] = h.events;
  if (!s->frlg && h.mapsec == SECRET_BASE_SECTION) {
    s->st->secret_maps++;
    s->st->secret_objs = (uint16_t)(s->st->secret_objs + object_count_of(s, &h));
    return;
  }
  map_events_walk(s, mi, &h);
}

/* Second pass: a People row whose flag a map load script rewrites is RESET. */
static void reset_pass(Scan* s) {
  for (int i = 0; i < s->nrows; i++) {
    MlRow* r = &s->rows[i];
    if (ML_ROW_LIST(r) == ML_LIST_PEOPLE && ML_ROW_CLASS(r) == ML_C_PLAIN && bit_get(s->reset, r->flag))
      set_pack(r, ML_LIST_PEOPLE, ML_C_RESET);
    if (r->shared) s->st->shared_rows[ML_ROW_LIST(r)]++;
  }
}

static void write_header(const RomCtx* c, uint8_t* buf, uint16_t nrows, uint32_t used, bool trainers_ok) {
  MlHeader* h = (MlHeader*)(void*)buf;
  memset(h, 0, sizeof *h);
  h->magic = ML_MAGIC;
  memcpy(h->code, c->code, 4);
  h->rom_size = c->size; h->rev = c->version;
  h->scans = 1; h->nrows = nrows; h->used = used;
  h->pad = trainers_ok ? ML_HDR_TRAINERS_OK : 0;
}

int ml_scan_stats(const RomCtx* c, uint8_t* buf, uint32_t cap, MlStats* st,
                  void (*progress)(int, int, void*), void* pctx) {
  MlLayout L; MlStats local;
  uint16_t rc = c ? row_cap(c) : 0;
  if (!c || !buf || ((uintptr_t)buf & 3u) || !rc) return -1;
  if (!st) st = &local;
  memset(st, 0, sizeof *st);
  if (!layout_rows(c, rc, &L)) return -1;
  if (cap < L.total) return -1;           /* never shrink: the accessors assume the full layout */
  /* The fastseek part (off_fastseek..off_window) belongs to the caller: it zeroes it and arms the
   * ROM handle on it (fastseek.h rule 3) before or after the scan, and an armed table must survive. */
  memset(buf, 0, L.off_fastseek);                                          /* header */
  /* Only the window is cleared. The touched mask and the hidden pool belong to the borrow owner (it
   * zeroes them once on borrow; an edit staged before a lazy first scan must survive it). */
  memset(buf + L.off_window, 0, WIN_BYTES);
  memset(buf + L.off_events, 0, L.off_rows - L.off_events);                 /* scan overlay */
  bool trainers_ok = rom_trainer_table_ok(c);                              /* once per scan */
  Scan s;
  memset(&s, 0, sizeof s);
  s.c = c; s.w = (RomScriptWin*)(void*)(buf + L.off_window);
  s.rows = (MlRow*)(void*)(buf + L.off_rows); s.maps = (MlMap*)(void*)(buf + L.off_maps);
  s.evp = (uint32_t*)(void*)(buf + L.off_events);
  s.reset = buf + L.off_reset; s.fseen = buf + L.off_fseen; s.tseen = buf + L.off_tseen;
  s.st = st; s.rowcap = rc; s.flag_lim = (uint16_t)flag_limit(c); s.frlg = is_frlg(c);
  s.daily = ml_is_daily(c->kind, 0x920) || ml_is_daily(c->kind, 0x8C0); s.hack = c->ident != ROM_ID_RETAIL; s.gtab = (int8_t)ml_group_table(c->kind);
  int mi = 0;
  for (int g = 0; g < c->group_count && !s.full; g++)
    for (int n = 0, nm = rom_maps_in_group(c, g); n < nm && mi < L.nmaps && !s.full; n++, mi++) {
      map_visit(&s, mi, g, n);
      if (progress) progress(mi + 1, L.nmaps, pctx);
    }
  if (s.full) return -1;
  st->maps = (uint16_t)mi;
  reset_pass(&s);
  write_header(c, buf, s.nrows, L.total, trainers_ok);
  return (int)s.nrows;
}

int ml_scan(const RomCtx* c, uint8_t* buf, uint32_t cap, void (*progress)(int, int, void*), void* pctx) {
  return ml_scan_stats(c, buf, cap, 0, progress, pctx);
}

/* ------------------------------------------------------------------ accessors */
const MlHeader* ml_header(const uint8_t* buf) { return buf ? (const MlHeader*)(const void*)buf : 0; }

bool ml_trainers_ok(const uint8_t* buf) { return buf && (ml_header(buf)->pad & ML_HDR_TRAINERS_OK) != 0; }

const MlRow* ml_rows(const RomCtx* c, const uint8_t* buf, int* n) {
  MlLayout L;
  if (!c || !buf || !ml_layout(c, &L)) { if (n) *n = 0; return 0; }
  if (n) *n = ml_header(buf)->nrows;
  return (const MlRow*)(const void*)(buf + L.off_rows);
}

const MlMap* ml_maps(const RomCtx* c, const uint8_t* buf, int* n) {
  MlLayout L;
  if (!c || !buf || !ml_layout(c, &L)) { if (n) *n = 0; return 0; }
  if (n) *n = L.nmaps;
  return (const MlMap*)(const void*)(buf + L.off_maps);
}

int ml_counts(const RomCtx* c, const uint8_t* buf, int list, int cls) {
  int n = 0, k = 0;
  const MlRow* r = ml_rows(c, buf, &n);
  for (int i = 0; i < n; i++) if (ML_ROW_LIST(&r[i]) == list && (cls < 0 || ML_ROW_CLASS(&r[i]) == cls)) k++;
  return k;
}

RomScriptWin* ml_window(const RomCtx* c, uint8_t* buf) {
  MlLayout L;
  if (!c || !buf || !ml_layout(c, &L)) return 0;
  return (RomScriptWin*)(void*)(buf + L.off_window);
}

/* ------------------------------------------------------------------ search + names */
static char lower_ch(char ch) { return (ch >= 'A' && ch <= 'Z') ? (char)(ch + 32) : ch; }

bool ml_ci_contains(const char* hay, const char* needle) {
  int nl = (int)strlen(needle);
  if (nl == 0) return true;
  for (int i = 0; hay[i]; i++) {
    int k = 0;
    while (k < nl && hay[i + k] && lower_ch(hay[i + k]) == lower_ch(needle[k])) k++;
    if (k == nl) return true;
  }
  return false;
}

/* Copies `nb` into the caller's name[ncap], with a leading "!" for a marked row; always bounded, always terminated. */
void ml_fit_name(char* name, int ncap, const char* nb, bool mark) {
  if (!name || !nb || ncap < 1) return;
  if (ncap == 1) { name[0] = 0; return; }
  int o = 0;
  if (mark && ncap > 2) name[o++] = '!';
  strncpy(name + o, nb, (size_t)(ncap - 1 - o));
  name[ncap - 1] = 0;
}

int ml_search_trainers(const RomCtx* c, RomScriptWin* w, const char* text, uint8_t* bitmap, bool trainers_ok) {
  int ntr = rom_trainer_count(c), ncls = rom_trainer_class_count(c);
  if (!c || !w || !text || !bitmap || !trainers_ok || ntr <= 0 || ncls <= 0 || ncls > 128) return -1;
  uint8_t cbits[16];
  char cn[ROM_TRAINER_CLASS], nm[ROM_TRAINER_NAME];
  memset(cbits, 0, sizeof cbits);
  memset(bitmap, 0, ((size_t)ntr + 7u) / 8u);
  for (int k = 0; k < ncls; k++)
    if (rom_trainer_class_name(c, w, k, cn) && ml_ci_contains(cn, text)) bit_set(cbits, k);
  int hits = 0;
  for (int id = 1; id < ntr; id++) {
    uint8_t cls;
    if (!rom_trainer_read(c, w, id, &cls, nm)) continue;
    if (ml_ci_contains(nm, text) || (cls < ncls && bit_get(cbits, cls))) { bit_set(bitmap, id); hits++; }
  }
  return hits;
}

static int put_str(char* d, int cap, int n, const char* s) {
  while (*s && n + 1 < cap) d[n++] = *s++;
  d[n] = 0;
  return n;
}

static int put_num(char* d, int cap, int n, unsigned v) {
  char t[6]; int k = 0;
  do { t[k++] = (char)('0' + v % 10u); v /= 10u; } while (v && k < 6);
  while (k && n + 1 < cap) d[n++] = t[--k];
  d[n] = 0;
  return n;
}

static bool name_item(const MlRow* r, char* dst, int cap) {
  int n = 0;
  if (ML_ROW_LIST(r) == ML_LIST_HIDDEN && r->id == 0) n = put_str(dst, cap, 0, "COINS");
  else n = put_str(dst, cap, 0, pk_item_name(r->id));
  if (ML_ROW_LIST(r) == ML_LIST_HIDDEN && r->spare > 1) { n = put_str(dst, cap, n, " x"); put_num(dst, cap, n, r->spare); }
  return true;
}

static bool name_trainer(const RomCtx* c, RomScriptWin* w, const MlRow* r, bool trainers_ok, char* dst, int cap) {
  uint8_t cls; char nm[ROM_TRAINER_NAME], cn[ROM_TRAINER_CLASS];
  if (trainers_ok && rom_trainer_read(c, w, r->id, &cls, nm) && rom_trainer_class_name(c, w, cls, cn)) {
    int n = put_str(dst, cap, 0, cn);
    n = put_str(dst, cap, n, " ");
    put_str(dst, cap, n, nm);
    return true;
  }
  int n = put_str(dst, cap, 0, "Trainer ");
  put_num(dst, cap, n, r->id);
  return true;
}

static bool name_person(const RomCtx* c, RomScriptWin* w, const MlRow* r, const char* place, char* dst, int cap) {
  uint32_t t = ML_ROW_TEXT(r);
  if (t && rom_text_decode_line(c, w, ROM_BASE + t, dst, cap) > 0) return true;
  int n = put_str(dst, cap, 0, place ? place : "");
  if (n) n = put_str(dst, cap, n, " ");
  if (ML_ROW_CLASS(r) == ML_C_OBJECT) { put_str(dst, cap, n, "story ball"); return true; }
  n = put_str(dst, cap, n, "person ");
  put_num(dst, cap, n, (unsigned)r->idx + 1u);
  return true;
}

/* B513-N: the object's graphics id and invisibility, read from its event (the object branch of ml_row_xy, kept apart so the
 * name path does not carry a RomBgEvent). Out of line: its frame is the whole cost of the role lookup. */
__attribute__((noinline))
bool ml_row_gfx(const RomCtx* c, const MlMap* m, const MlRow* r, uint8_t* gfx, bool* invisible) {
  RomMapEvents ev; uint32_t eptr;
  if (!c || !m || !r || !gfx || !invisible) return false;
  { RomMapHeader h;                       /* scoped: its slot is reused by `o` below (the frame cap) */
    if (!rom_map_header(c, m->group, m->num, &h) || !h.events) return false;
    eptr = h.events; }
  if (!rom_map_events(c, eptr, &ev) || r->idx >= ev.object_count) return false;
  { RomObjectEvent o;
    if (!rom_object_event(c, &ev, r->idx, &o)) return false;
    *gfx = o.graphics_id;
    *invisible = o.movement_type == OG_MOVE_INVISIBLE; }
  return true;
}

/* B513-N: a People row on a retail ROM names its role ("Teacher", "Kecleon", "Berry Master"): the override for a gift giver,
 * else the role of the object's graphics id. false = no role (the caller falls back to the object's own first text line). */
static bool name_role(const RomCtx* c, const MlMap* m, const MlRow* r, char* dst, int cap) {
  const int tab = ml_group_table(c->kind);
  uint8_t gfx; bool inv;
  if (c->ident != ROM_ID_RETAIL || tab < 0 || ML_ROW_CLASS(r) == ML_C_OBJECT) return false;
  const char* w = or_named(tab, m->group, m->num, (uint8_t)r->idx);
  if (!w && ml_row_gfx(c, m, r, &gfx, &inv) && !inv) w = or_role(tab, gfx);
  if (!w) return false;
  put_str(dst, cap, 0, w);
  return true;
}

bool ml_row_name(const RomCtx* c, RomScriptWin* w, const MlMap* m, const MlRow* r, const char* place, bool trainers_ok, char* dst, int cap) {
  if (!c || !w || !r || !dst || cap < 2) return false;
  dst[0] = 0;
  switch (ML_ROW_LIST(r)) {
    case ML_LIST_ITEMS:
    case ML_LIST_HIDDEN:   return name_item(r, dst, cap);
    case ML_LIST_TRAINERS: return name_trainer(c, w, r, trainers_ok, dst, cap);
    default:               return (m && name_role(c, m, r, dst, cap)) || name_person(c, w, r, place, dst, cap);
  }
}

/* ------------------------------------------------------------------ filter + state words (S5b) */
static int item_type(const MlRow* r) {
  if (ML_ROW_LIST(r) == ML_LIST_HIDDEN && r->id == 0) return ML_TYPE_OTHER;          /* COINS */
  switch (pk_item_pocket(r->id)) {
    case POCKET_BALLS:   return ML_TYPE_BALLS;
    case POCKET_BERRIES: return ML_TYPE_BERRIES;
    case POCKET_TMHM:    return ML_TYPE_TMHM;
    case POCKET_KEY:     return ML_TYPE_KEY;
    default:             return ML_TYPE_ITEMS;
  }
}

static bool row_passes(const MlRow* r, int list, const MlFilter* f, int this_map, const MlFilterEnv* env) {
  if (f->where == ML_WHERE_MAP && (int)r->map != this_map) return false;
  int cls = ML_ROW_CLASS(r);
  if (list == ML_LIST_PEOPLE && f->kind && ML_ROW_GROUP(r) != (int)f->kind - 1) return false;
  if (f->show != ML_SHOW_ALL) {
    /* A FIXED row has no flag: it is always here, so it is never "done" (B509 M5). A GIFT row's flag set = given today. */
    bool set = cls != ML_C_FIXED && env && env->flag && env->flag(env->ctx, r->flag);
    if ((f->show == ML_SHOW_DONE) != set) return false;
  }
  switch (list) {
    case ML_LIST_ITEMS:
    case ML_LIST_HIDDEN:
      return f->type == ML_TYPE_ALL || item_type(r) == f->type;
    case ML_LIST_TRAINERS:
      if (f->opt == 1) return cls == ML_C_PLAIN;
      if (f->opt == 2) return cls == ML_C_STORY;
      if (f->opt == 3) return cls == ML_C_GATED;
      return true;
    default: {
      bool fixed = cls == ML_C_TEMP || cls == ML_C_RESET || cls == ML_C_FIXED;
      if (f->opt == 1) return !fixed;
      if (f->opt == 2) return fixed;
      return true;
    }
  }
}

int ml_filter(const MlRow* rows, int nrows, int list, const MlFilter* f, int this_map,
              const MlFilterEnv* env, uint16_t* out, int cap) {
  if (!rows || !f || !out || cap <= 0 || nrows < 0 || list < 0 || list >= ML_LISTS) return 0;
  int n = 0;
  for (int i = 0; i < nrows && n < cap; i++)
    if (ML_ROW_LIST(&rows[i]) == list && row_passes(&rows[i], list, f, this_map, env)) out[n++] = (uint16_t)i;
  return n;
}

int ml_count_kind(const MlRow* rows, int nrows, int list, int kind) {
  if (!rows || nrows < 0 || kind < 0 || kind >= ML_KINDS) return 0;
  int n = 0;
  for (int i = 0; i < nrows; i++)
    if (ML_ROW_LIST(&rows[i]) == list && (kind == 0 || list != ML_LIST_PEOPLE || ML_ROW_GROUP(&rows[i]) == kind - 1)) n++;
  return n;
}

const char* ml_state_word(int list, int cls, bool flag_set) {
  switch (list) {
    case ML_LIST_ITEMS:
    case ML_LIST_HIDDEN:   return flag_set ? PDNA_ML_S_TAKEN : PDNA_ML_S_HERE;
    case ML_LIST_TRAINERS: return cls == ML_C_GATED ? PDNA_ML_S_GATE : (flag_set ? PDNA_ML_S_BEATEN : PDNA_ML_S_READY);
    default:
      if (cls == ML_C_TEMP)  return PDNA_ML_S_TEMP;
      if (cls == ML_C_RESET) return PDNA_ML_S_RESETS;
      if (cls == ML_C_FIXED) return PDNA_ML_S_SHOWN;                       /* always here */
      if (cls == ML_C_GIFT)  return flag_set ? PDNA_ML_S_TAKEN : PDNA_ML_S_READY;   /* given today / can give */
      return flag_set ? PDNA_ML_S_HIDDEN : PDNA_ML_S_SHOWN;
  }
}

/* ---- P450-S6: the touched mask and the switch kinds ---- */
bool ml_mask_flip(uint8_t* mask, int flag) {
  if (!mask || flag < 0 || flag >= ML_MASK_BITS) return false;
  mask[flag >> 3] = (uint8_t)(mask[flag >> 3] ^ (1u << (flag & 7)));
  return true;
}

bool ml_mask_any(const uint8_t* mask) {
  if (!mask) return false;
  for (uint32_t i = 0; i < ML_MASK_BYTES; i++) if (mask[i]) return true;
  return false;
}

int ml_mask_rollback(const uint8_t* mask, uint8_t* sb1, PkGame game) {
  if (!mask || !sb1) return 0;
  int n = 0;
  for (int f = 0; f < ML_MASK_BITS; f++) {
    if (!((mask[f >> 3] >> (f & 7)) & 1)) continue;
    pk_flag_set(sb1, game, f, !pk_flag_get(sb1, game, f));
    n++;
  }
  return n;
}

void ml_mask_clear(uint8_t* mask) {
  if (mask) memset(mask, 0, ML_MASK_BYTES);
}

int ml_sw_kind(int list, int cls, bool flag_set) {
  switch (list) {
    case ML_LIST_ITEMS:
    case ML_LIST_HIDDEN:   return cls == ML_C_PLAIN ? ML_SW_FREE : ML_SW_NO_GATE;
    case ML_LIST_TRAINERS:
      if (cls == ML_C_PLAIN) return ML_SW_FREE;
      if (cls == ML_C_STORY) return flag_set ? ML_SW_WARN_TRAINER_READY : ML_SW_WARN_TRAINER_BEATEN;
      return ML_SW_NO_GATE;                       /* gated, or a class a trainer never has */
    case ML_LIST_PEOPLE:
      if (cls == ML_C_PLAIN)  return ML_SW_WARN_PEOPLE;
      if (cls == ML_C_OBJECT) return ML_SW_WARN_OBJECT;
      if (cls == ML_C_TEMP)   return ML_SW_NO_TEMP;
      if (cls == ML_C_RESET)  return ML_SW_NO_RESET;
      if (cls == ML_C_GIFT)   return ML_SW_GIFT_DAILY;
      if (cls == ML_C_FIXED)  return ML_SW_FIXED;
      return ML_SW_NO_GATE;
    default:               return ML_SW_NO_GATE;
  }
}

/* ---- the see-through panel's text (P450-S5c) ---- */
static int pn_itoa(char* d, int v) {          /* non-negative, at most 5 digits; returns the length */
  char t[8]; int n = 0, o = 0;
  if (v < 0) v = 0;
  if (v > 99999) v = 99999;
  do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 7);
  while (n) d[o++] = t[--n];
  return o;
}

static void pn_pad(char* out, int len) {      /* pad out[len..COLS) with spaces and terminate */
  for (; len < ML_PANEL_COLS; len++) out[len] = ' ';
  out[ML_PANEL_COLS] = 0;
}

/* Copies s into out[0..w): when s is longer than w, w-1 characters and '~'. Returns the number written. */
static int pn_cut(char* out, int w, const char* s) {
  int n = 0, len = (int)strlen(s);
  if (len <= w) { for (; n < len; n++) out[n] = s[n]; return n; }
  for (; n < w - 1; n++) out[n] = s[n];
  out[n++] = '~';
  return n;
}

bool ml_state_marked(const char* state) {
  if (!state) return false;
  return strncmp(state, PDNA_ML_S_TAKEN, strlen(PDNA_ML_S_TAKEN)) == 0 ||
         strncmp(state, PDNA_ML_S_BEATEN, strlen(PDNA_ML_S_BEATEN)) == 0 ||
         strncmp(state, PDNA_ML_S_HIDDEN, strlen(PDNA_ML_S_HIDDEN)) == 0;
}

/* sys8Font has no accents: fold UTF-8 to ASCII in place (e-acute -> e, any other multi-byte letter -> one '?'), so the
 * helpers below (which count bytes) and the glyphs agree on every column. */
void ml_ascii_fold(char* s) {
  if (!s) return;
  char* w = s;
  for (const char* r = s; *r; r++) {
    unsigned char c = (unsigned char)*r;
    if (c < 0x80) { *w++ = (char)c; continue; }
    if (c == 0xC3 && (unsigned char)r[1] == 0xA9) { *w++ = 'e'; r++; continue; }
    *w++ = '?';
    while (((unsigned char)r[1] & 0xC0) == 0x80) r++;
  }
  *w = 0;
}

void ml_panel_line(char* out, int cap, const char* name, const char* state, char cursor) {
  if (!out || cap < 1) return;
  if (cap < ML_PANEL_COLS + 1 || !name) { out[0] = 0; return; }
  int n = pn_cut(out, ML_PANEL_NAME, name);
  for (; n < ML_PANEL_NAME; n++) out[n] = ' ';
  out[ML_PANEL_NAME] = cursor ? cursor : ' ';
  out[ML_PANEL_NAME + 1] = ml_state_marked(state) ? '*' : ' ';
  out[ML_PANEL_COLS] = 0;
}

void ml_panel_head(char* out, int cap, const char* place, int x, int y) {
  if (!out || cap < 1) return;
  if (cap < ML_PANEL_COLS + 1) { out[0] = 0; return; }
  char co[16]; int cl = 0;
  co[cl++] = ' ';
  cl += pn_itoa(co + cl, x); co[cl++] = ','; cl += pn_itoa(co + cl, y);
  /* pn_itoa caps at 5 digits, so cl <= 12 and the name keeps at least two cells */
  int n = pn_cut(out, ML_PANEL_COLS - cl, place ? place : "");
  for (int i = 0; i < cl; i++) out[n + i] = co[i];
  n += cl;
  pn_pad(out, n);
}

void ml_panel_title(char* out, int cap, const char* title, int shown, int total) {
  if (!out || cap < 1) return;
  if (cap < ML_PANEL_COLS + 1) { out[0] = 0; return; }
  char co[16]; int cl = 0;
  co[cl++] = ' ';
  cl += pn_itoa(co + cl, shown); co[cl++] = '/'; cl += pn_itoa(co + cl, total);
  /* cl <= 12, see ml_panel_head */
  int n = pn_cut(out, ML_PANEL_COLS - cl, title ? title : "");
  for (int i = 0; i < cl; i++) out[n + i] = co[i];
  n += cl;
  pn_pad(out, n);
}

int ml_list_cap(const MlLayout* L) {
  if (!L || L->off_tseen <= L->off_events) return 0;
  return (int)((L->off_tseen - L->off_events) / 4u);
}

bool ml_row_xy(const RomCtx* c, const MlMap* m, const MlRow* r, int* x, int* y) {
  RomMapHeader h; RomMapEvents ev;
  if (!c || !m || !r || !x || !y) return false;
  if (!rom_map_header(c, m->group, m->num, &h) || !h.events || !rom_map_events(c, h.events, &ev)) return false;
  if (ML_ROW_LIST(r) == ML_LIST_HIDDEN) {
    RomBgEvent b;
    if (r->idx >= ev.bg_count || !rom_bg_event(c, &ev, r->idx, &b)) return false;
    *x = b.x; *y = b.y;
  } else {
    RomObjectEvent o;
    if (r->idx >= ev.object_count || !rom_object_event(c, &ev, r->idx, &o)) return false;
    *x = o.x; *y = o.y;
  }
  return true;
}

/* ---- B509: daily gifts, groups and this map's extras ---- */
bool ml_is_daily(RomKind kind, unsigned flag) {
  if (kind == ROM_EMERALD) return flag >= 0x920u && flag <= 0x95Fu;
  if (kind == ROM_RUBY || kind == ROM_SAPPHIRE) return flag >= 0x8C0u && flag <= 0x8FFu;
  return false;
}

int ml_group_table(RomKind kind) {
  switch (kind) {
    case ROM_EMERALD:                     return OG_T_EMERALD;
    case ROM_RUBY: case ROM_SAPPHIRE:     return OG_T_RUBY;
    case ROM_FIRERED: case ROM_LEAFGREEN: return OG_T_FRLG;
    default:                              return -1;
  }
}

/* One extras row (the object's group, text and, for a daily gift, its lock). */
static void extras_row(MlRow* r, int map, int idx, int flag, int cls, uint32_t text, int group) {
  r->map = (uint16_t)map; r->flag = (uint16_t)flag; r->idx = (uint8_t)idx; r->shared = 0;
  r->id = (uint16_t)text; r->spare = (uint8_t)(text >> 16);
  r->pack = (uint8_t)(ML_LIST_PEOPLE | (cls << 2));
  set_group(r, group);
}

/* One object's extras. Writes up to `room` rows into out[] and returns how many; *left += the ones that did not fit.
 * A flag-0 object gives its daily GIFT row (the first conditional is a daily checkflag), else one GIFT row per one-time gift the
 * walk finds (rom_gift_find; the row's flag is the gift's flag F, never the hide flag), else a FIXED row. An object WITH a hide flag
 * gives only its one-time GIFT rows. Item balls and trainers give nothing. */
static int __attribute__((noinline)) extras_object(const RomCtx* c, RomScriptWin* w, int gtab, bool hack, int map_index, int i, const RomObjectEvent* o,
                         MlRow* out, int room, int* left) {
  RomTrainerRef refs[1]; RomGift g[ROM_GIFT_MAX];
  bool ball = is_ball(c, o);
  if (o->kind != 0 || o->trainer_type || (ball && !o->script) || (o->flag_id && decor_flag(c, o->flag_id))) return 0;
  if (o->script && rom_script_trainer_refs(c, w, o->script, refs, 1) > 0) return 0;
  uint16_t df; bool found;
  uint32_t text = dialog_off(c, w, o->script, &found);
  int grp = object_group(c, w, gtab, hack, o);
  bool daily = !o->flag_id && !ball && o->script && rom_script_daily_gate(c, w, o->script, &df) && ml_is_daily(c->kind, df);
  int ng = 0, n = 0;
  if (!daily && o->script) {
    int nf = rom_gift_find(c, w, o->script, g, ROM_GIFT_MAX);
    for (int k = 0; k < nf; k++) if (rom_gift_flag_ok(c->kind, g[k].flag, o->flag_id)) g[ng++] = g[k];
  }
  if (daily) ng = 1;
  else if (ng == 0 && (o->flag_id || ball)) return 0;
  else if (ng == 0) ng = -1;                                  /* the FIXED row */
  for (int k = 0; k < (ng < 0 ? 1 : ng); k++) {
    if (n >= room) { (*left)++; continue; }
    if (daily)        extras_row(&out[n], map_index, i, df, ML_C_GIFT, text, grp);
    else if (ng < 0)  extras_row(&out[n], map_index, i, ML_FIXED_FLAG, ML_C_FIXED, text, grp);
    else              extras_row(&out[n], map_index, i, g[k].flag, ML_C_GIFT, text, grp);
    n++;
  }
  return n;
}

/* B509-R1 (frame cap 160 B): the per-map walk is its own frame, so the header, the events and the object (about 80 B) never sit under the
 * layout (52 B) that ml_map_extras holds while it validates the buffer. */
static int __attribute__((noinline)) extras_map(const RomCtx* c, uint8_t* buf, const MlLayout* L, int map_index, int* more) {
  RomMapHeader h; RomMapEvents ev;
  const MlHeader* hd = ml_header(buf);
  MlRow* rows = (MlRow*)(void*)(buf + L->off_rows);
  const MlMap* mp = (const MlMap*)(const void*)(buf + L->off_maps);
  RomScriptWin* w = (RomScriptWin*)(void*)(buf + L->off_window);
  int room = (int)L->rowcap - (int)hd->nrows;
  if (room > ML_EXTRAS_MAX) room = ML_EXTRAS_MAX;
  if (!rom_map_header(c, mp[map_index].group, mp[map_index].num, &h) || !h.events || !rom_map_events(c, h.events, &ev)) return 0;
  int gtab = ml_group_table(c->kind), n = 0, left = 0;
  bool hack = c->ident != ROM_ID_RETAIL;
  for (int i = 0; i < ev.object_count; i++) {
    RomObjectEvent o;
    if (!rom_object_event(c, &ev, i, &o)) continue;
    n += extras_object(c, w, gtab, hack, map_index, i, &o, &rows[hd->nrows + n], room - n, &left);
  }
  if (more) *more = left;
  return n;
}

int ml_map_extras(const RomCtx* c, uint8_t* buf, int map_index, int* more) {
  MlLayout L;
  if (more) *more = 0;
  if (!c || !buf || ((uintptr_t)buf & 3u) || !ml_layout(c, &L) || map_index < 0 || map_index >= L.nmaps) return 0;
  const MlHeader* hd = ml_header(buf);
  if (hd->magic != ML_MAGIC || hd->nrows > L.rowcap) return 0;
  return extras_map(c, buf, &L, map_index, more);
}

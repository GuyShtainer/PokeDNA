#include "rom_gift.h"
#include "rom_maplist.h"     /* ml_is_daily, ML_SW_*, ML_MASK_BITS */
#include "gen3_items.h"     /* pk_item_pocket */
#include <string.h>

/* Opcode operand lengths: the same table rom_script.c uses for its walkers (script_cmd_table order; 0xFF = trainerbattle,
 * 0xFE = not a command). A copy, because that table is private to rom_script.c; rom_gift_test pins the two agree on
 * every script it walks (no unreadable opcode on a path the story walker reads). */
#define V 0xFF
#define X 0xFE
static const uint8_t k_len[256] = {
/*00*/ 0,0,0,0,4,4,5,5,1,1,2,2,0,0,1,5,
/*10*/ 2,5,5,5,2,8,4,4,4,4,4,2,2,5,5,5,
/*20*/ 8,4,4,4,4,2,4,0,2,2,2,2,4,0,0,2,
/*30*/ 0,2,0,3,2,0,2,1,1,7,7,7,2,7,7,7,
/*40*/ 7,7,4,0,4,4,4,4,2,4,4,2,2,2,2,6,
/*50*/ 8,2,4,2,4,2,4,6,4,4,0,3,V,0,0,0,
/*60*/ 2,2,2,6,2,3,0,4,0,0,0,0,0,0,2,4,
/*70*/ 5,5,0,4,4,4,0,1,4,14,2,4,2,3,1,2,
/*80*/ 3,3,3,3,3,5,4,4,4,2,3,0,0,0,0,2,
/*90*/ 5,5,5,3,2,3,2,1,2,2,1,4,2,3,2,2,
/*A0*/ 0,4,8,0,2,0,1,2,5,4,8,2,4,4,0,4,
/*B0*/ 4,7,0,2,2,2,5,0,4,4,4,5,5,4,4,5,
/*C0*/ 2,2,2,1,7,0,3,1,4,0,0,0,5,2,2,0,
/*D0*/ 2,7,3,2,0,2,0,7,0,0,0,4,1,3,3,4,
/*E0*/ 7,3,5,X,X,X,X,X,X,X,X,X,X,X,X,X,
/*F0*/ X,X,X,X,X,X,X,X,X,X,X,X,X,X,X,X,
};
static const uint8_t k_tb[16] = { 8,12,12,4,12,8,16,12,16,8,8,8,8,X,X,X };   /* trainerbattle tail by type */

#define OP_GOTO 0x05
#define OP_CALL 0x04
#define GIFT_CMDS  128
#define GIFT_ALTS  4
#define GIFT_DEPTH 4
#define NOGATE     0xFFFFu

typedef struct {           /* one path's state (an alt carries a copy; the return stack restarts empty) */
  uint32_t pc;
  uint16_t g0, g1;         /* the last two checkflag operands before the give (NOGATE = none) */
  uint16_t item, v0;       /* the give's item / species; the constant last written to VAR_0x8000 (0 = unknown) */
  uint16_t f;              /* the flag set after the give that matched a gate */
  uint8_t  kind, taint;    /* RG_GIVE_*, RG_T_* */
  uint8_t  gave, setf;     /* a give was met; F was set after it */
} GPath;

static int cmd_len(const RomCtx* c, RomScriptWin* w, uint32_t pc, uint8_t op) {
  if (op == 0x5C) {
    uint8_t t;
    if (!rom_script_win_read(c, w, pc + 1, &t, 1) || t >= 16 || k_tb[t] == X) return -1;
    return 1 + 1 + 2 + 2 + k_tb[t];
  }
  return k_len[op] == X ? -1 : 1 + k_len[op];
}

static uint16_t rd16(const RomCtx* c, RomScriptWin* w, uint32_t a, bool* ok) {
  uint8_t t[2];
  if (!rom_script_win_read(c, w, a, t, 2)) { *ok = false; return 0; }
  return (uint16_t)(t[0] | ((uint16_t)t[1] << 8));
}
static uint32_t rd32(const RomCtx* c, RomScriptWin* w, uint32_t a, bool* ok) {
  uint8_t t[4];
  if (!rom_script_win_read(c, w, a, t, 4)) { *ok = false; return 0; }
  return (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
}

/* Records a finished path as a gift (merging a second path for the same flag). */
static int emit(const GPath* p, RomGift* out, int n, int max) {
  if (!p->gave || !p->setf) return n;
  for (int i = 0; i < n; i++) {
    if (out[i].flag != p->f) continue;
    out[i].taint |= p->taint;
    if (out[i].kind != p->kind || out[i].item != p->item) out[i].taint |= RG_T_MULTI;
    return n;
  }
  if (n >= max) return n;
  out[n].flag = p->f; out[n].item = p->item; out[n].kind = p->kind; out[n].taint = p->taint;
  return n + 1;
}

/* The give ops: additem (item, qty), givemon / giveegg (species first), callstd 0 / 1 (the giveitem macro: the item is VAR_0x8000). */
static void on_give(GPath* p, uint8_t kind, uint16_t item) {
  if (p->gave) { p->taint |= RG_T_MULTI; return; }
  p->gave = 1; p->kind = kind; p->item = item;
}

/* One non-control command: tracks the gates, the give and the writes. */
static void on_cmd(const RomCtx* c, RomScriptWin* w, GPath* p, uint8_t op) {
  bool ok = true;
  uint32_t pc = p->pc;
  if (op == 0x2B) {                                          /* checkflag */
    uint16_t f = rd16(c, w, pc + 1, &ok);
    if (ok && !p->gave && f != p->g0) { p->g1 = p->g0; p->g0 = f; }
  } else if (op == 0x29 || op == 0x2A) {                     /* setflag / clearflag */
    uint16_t f = rd16(c, w, pc + 1, &ok);
    if (!ok) return;
    if (op == 0x29 && p->gave && !p->setf && f >= 0x20u && (f == p->g0 || f == p->g1)) { p->setf = 1; p->f = f; }
    else if (op == 0x29 && p->setf && f == p->f) { /* the same flag set again */ }
    else if (f >= 0x20u && !ml_is_daily(c->kind, f)) p->taint |= RG_T_FLAG;   /* temp flags 0x00-0x1F reset on map load, daily flags every day */
  } else if (op >= 0x16 && op <= 0x1A) {                     /* setvar addvar subvar copyvar setorcopyvar */
    uint16_t v = rd16(c, w, pc + 1, &ok);
    if (!ok) return;
    if (v == 0x8000u) {
      uint16_t s = (op == 0x16 || op == 0x1A) ? rd16(c, w, pc + 3, &ok) : 0;
      p->v0 = (ok && s < 0x4000u) ? s : 0;
    } else if ((v < 0x8000u || v > 0x80FFu) && !(v >= 0x4000u && v <= 0x400Fu)) p->taint |= RG_T_VAR;   /* 0x4000-0x400F: the temp vars, cleared on map load */
  } else if (op == 0x44) {                                   /* additem */
    uint16_t it = rd16(c, w, pc + 1, &ok);
    if (ok) on_give(p, RG_GIVE_ITEM, it);
  } else if (op == 0x79 || op == 0x7A) {                     /* givemon / giveegg */
    uint16_t sp = rd16(c, w, pc + 1, &ok);
    if (ok) on_give(p, RG_GIVE_MON, sp);
  } else if (op == 0x09) {                                   /* callstd: 0 / 1 = giveitem */
    uint8_t n = 0xFF;
    if (rom_script_win_read(c, w, pc + 1, &n, 1) && n <= 1) on_give(p, RG_GIVE_ITEM, p->v0);
  }
}

/* Walks one path to a terminator or the budget; pushes taken goto_if / call_if targets onto alts. */
static void walk_path(const RomCtx* c, RomScriptWin* w, GPath* p, GPath* alts, int* pna) {
  uint32_t ret[GIFT_DEPTH];
  int depth = 0, na = *pna;
  for (int step = 0; step < GIFT_CMDS; step++) {
    bool ok = true;
    uint8_t op;
    if (!rom_ptr_ok(c, p->pc) || !rom_script_win_read(c, w, p->pc, &op, 1)) { p->taint |= RG_T_OPEN; break; }
    int ln = cmd_len(c, w, p->pc, op);
    if (ln < 0) { p->taint |= RG_T_OPEN; break; }
    if (op == OP_GOTO || op == OP_CALL) {
      uint32_t d = rd32(c, w, p->pc + 1, &ok);
      if (!ok || !rom_ptr_ok(c, d) || (op == OP_CALL && depth >= GIFT_DEPTH)) { p->taint |= RG_T_OPEN; break; }
      if (op == OP_CALL) ret[depth++] = p->pc + (uint32_t)ln;
      p->pc = d; continue;
    }
    if (op == 0x06 || op == 0x07) {                          /* goto_if / call_if: walk the taken target later, fall through now */
      uint32_t d = rd32(c, w, p->pc + 2, &ok);
      if (ok && rom_ptr_ok(c, d) && na < GIFT_ALTS) { alts[na] = *p; alts[na].pc = d; na++; }
    } else if (op == 0x08) {                                 /* gotostd: ends the path; std 0 / 1 is the giveitem tail-call */
      on_cmd(c, w, p, 0x09);
      break;
    } else if (op == 0x02 || op == 0x0C || op == 0x0D) break;   /* end, killscript, ... */
    else if (op == 0x03) {                                   /* return */
      if (!depth) break;
      p->pc = ret[--depth]; continue;
    } else on_cmd(c, w, p, op);
    p->pc += (uint32_t)ln;
    if (step == GIFT_CMDS - 1) p->taint |= RG_T_OPEN;        /* the budget ended the path */
  }
  *pna = na;
}

int rom_gift_find(const RomCtx* c, RomScriptWin* w, uint32_t script, RomGift* out, int max) {
  GPath cur, alts[GIFT_ALTS];
  int n = 0, na = 0, paths = 0;
  if (!c || !w || !out || max <= 0 || !rom_ptr_ok(c, script)) return 0;
  memset(&cur, 0, sizeof cur);
  cur.pc = script; cur.g0 = cur.g1 = NOGATE;
  for (;;) {
    walk_path(c, w, &cur, alts, &na);
    n = emit(&cur, out, n, max);
    if (na == 0 || ++paths > 2 * GIFT_ALTS) break;
    cur = alts[--na];
  }
  return n;
}

bool rom_gift_flag_ok(RomKind kind, uint16_t flag, uint16_t hide) {
  return flag >= 0x20u && flag < (uint16_t)ML_MASK_BITS && !ml_is_daily(kind, flag) && (hide == 0 || flag != hide);
}

int rom_gift_class(const RomCtx* c, RomScriptWin* w, uint32_t script, uint16_t hide, uint16_t flag, uint8_t* why) {
  RomGift g[ROM_GIFT_MAX];
  int n = 0, i = 0;
  uint8_t wy = RG_W_NONE;
  int k = ML_SW_NO_GIFT;
  if (c && w && rom_gift_flag_ok(c->kind, flag, hide)) n = rom_gift_find(c, w, script, g, ROM_GIFT_MAX);
  while (i < n && g[i].flag != flag) i++;
  if (i < n) {
    wy = g[i].taint;                                         /* any other write on the path: a replay would replay or rewind the story */
    if (wy) k = ML_SW_NO_GIFT;
    else if (g[i].kind == RG_GIVE_MON) { if (g[i].item == 0 || g[i].item >= 0x4000u) wy |= RG_W_ITEM; else k = ML_SW_GIFT_MON; }   /* a species read from a var cannot be named */
    else if (g[i].item == 0 || g[i].item > 376u) wy |= RG_W_ITEM;
    else if (pk_item_pocket(g[i].item) == POCKET_KEY) wy |= RG_W_KEY;
    else if (g[i].item >= 339u && g[i].item <= 346u) wy |= RG_W_HM;
    else k = ML_SW_GIFT_ONCE;
  }
  if (why) *why = wy;
  return k;
}

int rom_gift_row_kind(const RomCtx* c, RomScriptWin* w, uint8_t group, uint8_t num, int idx, uint16_t flag) {
  RomMapHeader h; RomMapEvents ev; RomObjectEvent o;
  if (!c || !w || idx < 0) return ML_SW_NO_GIFT;
  if (!rom_map_header(c, group, num, &h) || !h.events || !rom_map_events(c, h.events, &ev)) return ML_SW_NO_GIFT;
  if (idx >= ev.object_count || !rom_object_event(c, &ev, idx, &o) || !o.script) return ML_SW_NO_GIFT;
  return rom_gift_class(c, w, o.script, o.flag_id, flag, 0);
}

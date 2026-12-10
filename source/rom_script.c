#include "rom_script.h"
#include <string.h>

/* ---------------------------------------------------------------- read window
 * The walker touches 1-8 bytes at a time at scattered addresses. On hardware each
 * of those would be an f_lseek+f_read (a whole SD sector) if done naively.
 * MEASURED over every NPC in Emerald + FireRed, one resolve touches a median of 2
 * and at most 6 distinct 512-byte regions, in <=4 contiguous runs — so two 512-byte
 * windows (one for the script, one for the text) turn ~40 reads into ~2-4. */

static bool win_get(const RomCtx* c, RomScriptWin* w, uint32_t addr, uint32_t n, const uint8_t** p) {
  if (n > 32) return false;
  if (!(w->len && addr >= w->base && addr + n <= w->base + w->len)) {
    uint32_t base = addr & ~0x1FFu;
    uint32_t len  = 512;
    if (!rom_ptr_ok(c, base) || !rom_ptr_ok(c, base + len - 1)) {
      /* near the end of the file: shrink */
      len = 0;
      while (len < 512 && rom_ptr_ok(c, base + len)) len++;
      if (addr + n > base + len) return false;
    }
    if (!rom_read_at(c, base, w->buf, len)) return false;
    w->base = base; w->len = len;
    if (addr + n > base + len) return false;           /* straddles the window end */
  }
  *p = w->buf + (addr - w->base);
  return true;
}

/* Straddling reads (an instruction crossing a 512-byte boundary) fall back to a
 * direct read into a scratch of at most 32 bytes. */
static bool rd(const RomCtx* c, RomScriptWin* w, uint32_t a, uint32_t n, uint8_t* tmp) {
  const uint8_t* p;
  if (win_get(c, w, a, n, &p)) { memcpy(tmp, p, n); return true; }
  return rom_read_at(c, a, tmp, n);
}
static uint8_t  rd8 (const RomCtx* c, RomScriptWin* w, uint32_t a, bool* ok) {
  uint8_t t[1]; if (!rd(c, w, a, 1, t)) { *ok = false; return 0; } return t[0];
}
static uint16_t rd16(const RomCtx* c, RomScriptWin* w, uint32_t a, bool* ok) {
  uint8_t t[2]; if (!rd(c, w, a, 2, t)) { *ok = false; return 0; }
  return (uint16_t)(t[0] | ((uint16_t)t[1] << 8));
}
static uint32_t rd32(const RomCtx* c, RomScriptWin* w, uint32_t a, bool* ok) {
  uint8_t t[4]; if (!rd(c, w, a, 4, t)) { *ok = false; return 0; }
  return (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
}

/* ------------------------------------------------------------- opcode lengths
 * OPERAND bytes per opcode (the opcode byte itself is not counted). Mechanically
 * derived from pret/pokeemerald asm/macros/event.inc + data/script_cmd_table.inc,
 * where `map` = 2 bytes (group,num), `stringvar` = 1 byte, and
 * `formatwarp` = map(2) + warpId(1) + x(2) + y(2) = 7.
 * 0xFF = variable (trainerbattle), 0xFE = unknown/not a command.
 *
 * VERIFIED: handler names at 0x00..0xC6 are identical in pokeemerald, pokefirered
 * and pokeruby (only some renames), so ONE table covers all five games up to 0xC6;
 * only 0xC7.. diverges, and 0xC7.. never appears before a msgbox in practice. */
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
/* trainerbattle: bytes AFTER type(1)+trainerId(2)+localId(2), indexed by type.
 * pokeemerald include/constants/battle_setup.h:4-16 + the trainerbattle macro. */
static const uint8_t k_tb[16] = { 8,12,12,4,12,8,16,12,16,8,8,8,8,X,X,X };

#define OP_END 0x02
#define OP_RET 0x03

int rom_script_cmd_len(const RomCtx* c, RomScriptWin* w, uint32_t pc, uint8_t op) {
  if (op == 0x5C) {                       /* trainerbattle */
    bool ok = true;
    uint8_t t = rd8(c, w, pc + 1, &ok);
    if (!ok || t >= 16 || k_tb[t] == X) return -1;
    return 1 + 1 + 2 + 2 + k_tb[t];
  }
  if (k_len[op] == X) return -1;
  return 1 + k_len[op];
}

/* gStdScripts indices that end in a message box (asm/macros/event.inc MSGBOX_*):
 * 2 NPC, 3 SIGN, 4 DEFAULT, 5 YESNO, 6 AUTOCLOSE, 9 GETPOINTS, 10 POKENAV.
 * 0/1/7/8 also print, but from a *buffered* string, not the loadword pointer. */
static bool is_msgbox_std(uint8_t n) {
  return n == 2 || n == 3 || n == 4 || n == 5 || n == 6 || n == 9 || n == 10;
}

#define MAX_CMDS   24
#define MAX_ALTS   16
#define MAX_DEPTH   4

uint16_t rom_script_item_ball(const RomCtx* c, uint32_t s) {
  RomScriptWin w = {0}; bool ok = true;
  if (rd8(c, &w, s, &ok) != 0x1A || !ok) return 0;
  if (rd16(c, &w, s + 1, &ok) != 0x8000 || !ok) return 0;
  uint16_t item = rd16(c, &w, s + 3, &ok);
  uint32_t p = s + 5;
  if (rd8(c, &w, p, &ok) == 0x1A && rd16(c, &w, p + 1, &ok) == 0x8001) p += 5;
  uint8_t op = rd8(c, &w, p, &ok);
  uint8_t n  = rd8(c, &w, p + 1, &ok);
  if (!ok || op != 0x09 || n > 1) return 0;
  return item;
}

bool rom_script_find_dialog_w(const RomCtx* c, RomScriptWin* wp, uint32_t script, RomDialogRef* out) {
  if (!c || !wp || !out || !rom_ptr_ok(c, script)) return false;

  uint32_t alts[MAX_ALTS];
  uint8_t  nalts = 0, ai = 0;
  uint32_t seen[MAX_ALTS + 1];
  uint8_t  nseen = 0;
  bool     cond_seen = false;
  uint32_t entry = script;
  bool     is_alt = false;
  for (;;) {
    /* de-dup entry points */
    bool dup = false;
    for (uint8_t i = 0; i < nseen; i++) if (seen[i] == entry) dup = true;
    if (!dup && nseen < MAX_ALTS + 1) seen[nseen++] = entry;
    if (!dup) {
      uint32_t pc = entry, ret[MAX_DEPTH];
      uint8_t  depth = 0;
      uint32_t word0 = 0;                 /* last `loadword 0, X`                  */
      bool     path_cond = false;

      for (int step = 0; step < MAX_CMDS; step++) {
        bool ok = true;
        if (!rom_ptr_ok(c, pc)) break;
        uint8_t op = rd8(c, wp, pc, &ok);
        if (!ok) break;
        int ln = rom_script_cmd_len(c, wp, pc, op);
        if (ln < 0) break;                /* unknown opcode: this path is not code */

        if (op == 0x0F) {                 /* loadword destIndex, value             */
          if (rd8(c, wp, pc + 1, &ok) == 0) word0 = rd32(c, wp, pc + 2, &ok);
        } else if (op == 0x09 || op == 0x08) {   /* callstd / gotostd              */
          uint8_t n = rd8(c, wp, pc + 1, &ok);
          if (ok && is_msgbox_std(n) && word0 && rom_ptr_ok(c, word0)) {
            out->text_addr = word0;
            out->via       = ROM_DLG_VIA_MSGBOX;
            out->certainty = is_alt ? ROM_DLG_BRANCH
                           : ((cond_seen || path_cond) ? ROM_DLG_FIRST_OF_N : ROM_DLG_CERTAIN);
            return true;
          }
          if (op == 0x08) break;          /* gotostd never comes back              */
        } else if (op == 0x67 || op == 0x9B || op == 0xDB || op == 0xBD || op == 0x78) {
          uint32_t t = rd32(c, wp, pc + 1, &ok);   /* message / autoscroll / instant
                                                    / vmessage / braillemessage    */
          if (ok && t && rom_ptr_ok(c, t)) {
            out->text_addr = t;
            out->via       = ROM_DLG_VIA_MESSAGE;
            out->certainty = is_alt ? ROM_DLG_BRANCH
                           : ((cond_seen || path_cond) ? ROM_DLG_FIRST_OF_N : ROM_DLG_CERTAIN);
            return true;
          }
        } else if (op == 0x5C) {          /* trainerbattle: pointer1 = intro text   */
          uint32_t t = rd32(c, wp, pc + 6, &ok);
          if (ok && t && rom_ptr_ok(c, t)) {
            out->text_addr = t;
            out->via       = ROM_DLG_VIA_TRAINER;
            out->certainty = is_alt ? ROM_DLG_BRANCH
                           : ((cond_seen || path_cond) ? ROM_DLG_FIRST_OF_N : ROM_DLG_CERTAIN);
            return true;
          }
        } else if (op == 0x05) {          /* goto                                   */
          uint32_t d = rd32(c, wp, pc + 1, &ok);
          if (!ok || !rom_ptr_ok(c, d)) break;
          pc = d;  continue;
        } else if (op == 0x04) {          /* call                                   */
          uint32_t d = rd32(c, wp, pc + 1, &ok);
          if (!ok || !rom_ptr_ok(c, d) || depth >= MAX_DEPTH) break;
          ret[depth++] = pc + (uint32_t)ln;
          pc = d;  continue;
        } else if (op == 0x06 || op == 0x07) {   /* goto_if / call_if              */
          uint32_t d = rd32(c, wp, pc + 2, &ok);
          path_cond = true;
          if (!is_alt) cond_seen = true;
          if (ok && rom_ptr_ok(c, d) && nalts < MAX_ALTS) alts[nalts++] = d;
        } else if (op == OP_END || op == 0x0C || op == 0x0D) {
          break;
        } else if (op == OP_RET) {
          if (depth) { pc = ret[--depth]; continue; }
          break;
        }
        pc += (uint32_t)ln;
      }
    }

    if (ai >= nalts) return false;
    entry  = alts[ai++];
    is_alt = true;
  }
}

bool rom_script_find_dialog(const RomCtx* c, uint32_t script, RomDialogRef* out) {
  RomScriptWin w = {0};
  return rom_script_find_dialog_w(c, &w, script, out);
}

/* ------------------------------------------------------------ trainer walker
 * MAP-LISTS-DESIGN 2.3. The find_dialog traversal without the early return: every
 * trainerbattle met inside the budgets is reported once per trainer id. */
static bool ref_known(const RomTrainerRef* out, int n, uint16_t id) {
  for (int i = 0; i < n; i++) if (out[i].id == id) return true;
  return false;
}

/* One entry point. Returns the new ref count. `on_start` = this is the script-start entry. */
static int __attribute__((noinline)) trainer_entry(const RomCtx* c, RomScriptWin* w, uint32_t entry, bool on_start,
                         uint32_t* alts, uint8_t* nalts, RomTrainerRef* out, int nout, int max) {
  uint32_t pc = entry, ret[MAX_DEPTH];
  uint8_t  depth = 0;
  bool     cond = false;                 /* a goto_if/call_if has passed on this path */
  for (int step = 0; step < MAX_CMDS; step++) {
    bool ok = true;
    if (!rom_ptr_ok(c, pc)) break;
    uint8_t op = rd8(c, w, pc, &ok);
    if (!ok) break;
    int ln = rom_script_cmd_len(c, w, pc, op);
    if (ln < 0) break;
    if (op == 0x5C) {                    /* trainerbattle: type +1, id +2 */
      uint8_t  ty = rd8(c, w, pc + 1, &ok);
      uint16_t id = rd16(c, w, pc + 2, &ok);
      if (ok && nout < max && !ref_known(out, nout, id)) {
        out[nout].id = id; out[nout].type = ty;
        out[nout].on_entry = (on_start && !cond) ? 1 : 0;
        out[nout].pc = pc;
        nout++;
      }
    } else if (op == 0x05 || op == 0x04) {   /* goto / call */
      uint32_t d = rd32(c, w, pc + 1, &ok);
      if (!ok || !rom_ptr_ok(c, d)) break;
      if (op == 0x04) {
        if (depth >= MAX_DEPTH) break;
        ret[depth++] = pc + (uint32_t)ln;
      }
      pc = d; continue;
    } else if (op == 0x06 || op == 0x07) {   /* goto_if / call_if: queue, fall through */
      uint32_t d = rd32(c, w, pc + 2, &ok);
      cond = true;
      if (ok && rom_ptr_ok(c, d) && *nalts < MAX_ALTS) alts[(*nalts)++] = d;
    } else if (op == OP_END || op == 0x08 || op == 0x0C || op == 0x0D) {
      break;
    } else if (op == OP_RET) {
      if (!depth) break;
      pc = ret[--depth]; continue;
    }
    pc += (uint32_t)ln;
  }
  return nout;
}

int rom_script_trainer_refs(const RomCtx* c, RomScriptWin* w, uint32_t script,
                            RomTrainerRef* out, int max) {
  if (!c || !w || !out || max <= 0 || !rom_ptr_ok(c, script)) return 0;
  uint32_t alts[MAX_ALTS];
  uint8_t  nalts = 0, ai = 0;
  int      n = 0;
  uint32_t entry = script;
  bool     start = true;
  for (;;) {
    /* an entry already walked is the script itself or an earlier alt (the old seen[] held exactly those) */
    bool dup = !start && entry == script;
    for (uint8_t i = 0; !dup && i + 1 < ai; i++) if (alts[i] == entry) dup = true;
    if (!dup) n = trainer_entry(c, w, entry, start, alts, &nalts, out, n, max);
    if (ai >= nalts) return n;
    entry = alts[ai++];
    start = false;
  }
}

/* ------------------------------------------------------- flag-write walker
 * One straight path from the script start, 128 commands; follows goto/call/return and
 * stops at the first goto_if/call_if or any terminator. Reports setflag/clearflag. */
#define FLAGW_CMDS 128

int rom_script_flag_writes(const RomCtx* c, RomScriptWin* w, uint32_t script,
                           uint16_t* out, int max) {
  if (!c || !w || !out || max <= 0 || !rom_ptr_ok(c, script)) return 0;
  uint32_t pc = script, ret[MAX_DEPTH];
  uint8_t  depth = 0;
  int      n = 0;
  for (int step = 0; step < FLAGW_CMDS; step++) {
    bool ok = true;
    if (!rom_ptr_ok(c, pc)) break;
    uint8_t op = rd8(c, w, pc, &ok);
    if (!ok) break;
    int ln = rom_script_cmd_len(c, w, pc, op);
    if (ln < 0) break;
    if (op == 0x29 || op == 0x2A) {      /* setflag / clearflag */
      uint16_t f = rd16(c, w, pc + 1, &ok);
      if (ok && n < max) out[n++] = f;
    } else if (op == 0x05 || op == 0x04) {
      uint32_t d = rd32(c, w, pc + 1, &ok);
      if (!ok || !rom_ptr_ok(c, d)) break;
      if (op == 0x04) {
        if (depth >= MAX_DEPTH) break;
        ret[depth++] = pc + (uint32_t)ln;
      }
      pc = d; continue;
    } else if (op == 0x06 || op == 0x07 || op == OP_END || op == 0x08 || op == 0x0C || op == 0x0D) {
      break;
    } else if (op == OP_RET) {
      if (!depth) break;
      pc = ret[--depth]; continue;
    }
    pc += (uint32_t)ln;
  }
  return n;
}

/* ------------------------------------------------------------ the first conditional
 * Opcodes that test something: the compares 0x1B-0x22, checkflag 0x2B, checkitemspace 0x46, checkitem 0x47,
 * checkitemtype 0x48, checkpcitem 0x4A, checktrainerflag 0x60, checkpartymove 0x7C (script_cmd_table order). */
static bool op_is_cond(uint8_t op) {
  return (op >= 0x1B && op <= 0x22) || op == 0x2B || (op >= 0x46 && op <= 0x48) || op == 0x4A || op == 0x60 || op == 0x7C;
}

bool rom_script_daily_gate(const RomCtx* c, RomScriptWin* w, uint32_t script, uint16_t* flag) {
  if (!c || !w || !flag || !rom_ptr_ok(c, script)) return false;
  uint32_t pc = script, ret[MAX_DEPTH];
  uint8_t  depth = 0;
  for (int step = 0; step < MAX_CMDS; step++) {
    bool ok = true;
    if (!rom_ptr_ok(c, pc)) return false;
    uint8_t op = rd8(c, w, pc, &ok);
    if (!ok) return false;
    int ln = rom_script_cmd_len(c, w, pc, op);
    if (ln < 0) return false;
    if (op_is_cond(op)) {
      if (op != 0x2B) return false;
      uint16_t f = rd16(c, w, pc + 1, &ok);
      if (!ok) return false;
      *flag = f;
      return true;
    }
    if (op == 0x05 || op == 0x04) {                       /* goto / call */
      uint32_t d = rd32(c, w, pc + 1, &ok);
      if (!ok || !rom_ptr_ok(c, d)) return false;
      if (op == 0x04) {
        if (depth >= MAX_DEPTH) return false;
        ret[depth++] = pc + (uint32_t)ln;
      }
      pc = d; continue;
    }
    if (op == 0x06 || op == 0x07 || op == OP_END || op == 0x08 || op == 0x0C || op == 0x0D) return false;
    if (op == OP_RET) {
      if (!depth) return false;
      pc = ret[--depth]; continue;
    }
    pc += (uint32_t)ln;
  }
  return false;
}

/* ------------------------------------------------------- after-battle walker
 * Same straight path as the flag-write walker, but it reports WHAT the path does instead of
 * which flags it writes. */
static bool var_is_story(uint16_t v) { return v < 0x8000u || v > 0x80FFu; }

static uint8_t finish_story(uint8_t* end, uint8_t why, uint8_t m) {
  if (end) *end = why;
  return m;
}

#define AFTER_ALTS 8
static uint8_t story_walk(const RomCtx* c, RomScriptWin* w, uint32_t start, uint16_t own, bool through, uint8_t* end) {
  uint32_t alts[AFTER_ALTS], ret[MAX_DEPTH];
  uint8_t  nalts = 0, ai = 0, m = 0, why = ROM_STORY_END_TERM;
  uint32_t pc = start;
  for (;;) {                                   /* at most 1 + AFTER_ALTS branches of FLAGW_CMDS each */
    uint8_t depth = 0, bwhy = ROM_STORY_END_BUDGET;
    for (int step = 0; step < FLAGW_CMDS; step++) {
      bool ok = true;
      if (!rom_ptr_ok(c, pc)) { bwhy = ROM_STORY_END_TERM; break; }
      uint8_t op = rd8(c, w, pc, &ok);
      int ln = ok ? rom_script_cmd_len(c, w, pc, op) : -1;
      if (ln < 0) { bwhy = ROM_STORY_END_TERM; break; }
      if (op == 0x29 || op == 0x2A) {                     /* setflag / clearflag */
        uint16_t f = rd16(c, w, pc + 1, &ok);
        if (ok && f != own && f >= 0x20u) m |= ROM_STORY_FLAG;   /* temp flags 0x00-0x1F reset on map load */
      } else if (op >= 0x16 && op <= 0x19) {              /* setvar addvar subvar copyvar */
        uint16_t v = rd16(c, w, pc + 1, &ok);
        if (ok && var_is_story(v)) m |= ROM_STORY_VAR;
      } else if (op == 0x44 || op == 0x79 || op == 0x7A) {  /* additem givemon giveegg */
        m |= ROM_STORY_GIVE;
      } else if (op == 0x09 || op == 0x08) {              /* callstd / gotostd: giveitem = std 0|1 */
        uint8_t n = rd8(c, w, pc + 1, &ok);
        if (ok && n <= 1) m |= ROM_STORY_GIVE;
        if (op == 0x08) { bwhy = ROM_STORY_END_TERM; break; }
      } else if (op == 0x05 || op == 0x04) {
        uint32_t d = rd32(c, w, pc + 1, &ok);
        if (!ok || !rom_ptr_ok(c, d) || (op == 0x04 && depth >= MAX_DEPTH)) { bwhy = ROM_STORY_END_TERM; break; }
        if (op == 0x04) ret[depth++] = pc + (uint32_t)ln;
        pc = d; continue;
      } else if (op == 0x06 || op == 0x07) {              /* goto_if / call_if */
        if (!through) { why = ROM_STORY_END_COND; return finish_story(end, why, m); }
        uint32_t d = rd32(c, w, pc + 2, &ok);             /* taken target: walked after this branch */
        if (ok && rom_ptr_ok(c, d) && nalts < AFTER_ALTS) alts[nalts++] = d;
      } else if (op == OP_END || op == 0x0C || op == 0x0D) {
        bwhy = ROM_STORY_END_TERM; break;
      } else if (op == OP_RET) {
        if (!depth) { bwhy = ROM_STORY_END_TERM; break; }
        pc = ret[--depth]; continue;
      }
      pc += (uint32_t)ln;
    }
    if (bwhy == ROM_STORY_END_BUDGET) why = ROM_STORY_END_BUDGET;
    if (ai >= nalts) break;
    pc = alts[ai++];
  }
  return finish_story(end, why, m);
}

uint8_t rom_script_trainer_after(const RomCtx* c, RomScriptWin* w, uint32_t tb_pc, uint16_t own_flag,
                                 bool through_cond, uint8_t* end) {
  bool ok = true;
  if (end) *end = ROM_STORY_END_TERM;
  if (!c || !w || !rom_ptr_ok(c, tb_pc) || rd8(c, w, tb_pc, &ok) != 0x5C || !ok) return ROM_STORY_UNKNOWN;
  uint8_t ty = rd8(c, w, tb_pc + 1, &ok);
  if (!ok) return ROM_STORY_UNKNOWN;
  uint32_t start;
  if (ty == 1 || ty == 2 || ty == 6 || ty == 8) {
    start = rd32(c, w, tb_pc + (ty == 1 || ty == 2 ? 14u : 18u), &ok);
    if (!ok || !rom_ptr_ok(c, start)) return ROM_STORY_UNKNOWN;
  } else if (ty == 0 || ty == 4 || ty == 5 || ty == 7) {
    int ln = rom_script_cmd_len(c, w, tb_pc, 0x5C);
    if (ln < 0) return ROM_STORY_UNKNOWN;
    start = tb_pc + (uint32_t)ln;
  } else {
    return ROM_STORY_UNKNOWN;
  }
  return story_walk(c, w, start, own_flag, through_cond, end);
}

/* ----------------------------------------------------------------- text decode
 * English charmap only (pret charmap.txt lines 1..157). Past that the same byte
 * values are re-mapped to kana for the Japanese builds; using those silently turns
 * "POKeBLOCK" (55 56 57 58 59) into katakana.  Anything not listed -> invalid. */
static const char* k_glyph[256] = {
  [0x00] = " ",
  [0x01] = "A", [0x02] = "A", [0x03] = "A", [0x04] = "C", [0x05] = "E", [0x06] = "E",
  [0x07] = "E", [0x08] = "E", [0x09] = "I", [0x0B] = "I", [0x0C] = "I", [0x0D] = "O",
  [0x0E] = "O", [0x0F] = "O", [0x10] = "OE", [0x11] = "U", [0x12] = "U", [0x13] = "U",
  [0x14] = "N", [0x15] = "ss", [0x16] = "a", [0x17] = "a", [0x19] = "c", [0x1A] = "e",
  [0x1B] = "e", [0x1C] = "e", [0x1D] = "e", [0x1E] = "i", [0x20] = "i", [0x21] = "i",
  [0x22] = "o", [0x23] = "o", [0x24] = "o", [0x25] = "oe", [0x26] = "u", [0x27] = "u",
  [0x28] = "u", [0x29] = "n", [0x2A] = "o", [0x2B] = "a", [0x2C] = "er", [0x2D] = "&",
  [0x2E] = "+", [0x34] = "Lv", [0x35] = "=", [0x36] = ";",
  [0x51] = "?", [0x52] = "!", [0x53] = "PK",
  [0x5A] = "I", [0x5B] = "%", [0x5C] = "(", [0x5D] = ")",
  [0x68] = "a", [0x6F] = "i", [0x77] = " ", [0x79] = "^", [0x7A] = "v", [0x7B] = "<",
  [0x7C] = ">", [0x84] = "e", [0x85] = "<", [0x86] = ">", [0xA0] = "re",
  [0xA1] = "0", [0xA2] = "1", [0xA3] = "2", [0xA4] = "3", [0xA5] = "4", [0xA6] = "5",
  [0xA7] = "6", [0xA8] = "7", [0xA9] = "8", [0xAA] = "9",
  [0xAB] = "!", [0xAC] = "?", [0xAD] = ".", [0xAE] = "-", [0xAF] = "*", [0xB0] = "...",
  [0xB1] = "\"", [0xB2] = "\"", [0xB3] = "'", [0xB4] = "'", [0xB5] = "(M)", [0xB6] = "(F)",
  [0xB7] = "$", [0xB8] = ",", [0xB9] = "x", [0xBA] = "/",
  [0xEF] = "->", [0xF0] = ":", [0xF1] = "A", [0xF2] = "O", [0xF3] = "U",
  [0xF4] = "a", [0xF5] = "o", [0xF6] = "u",
};
/* 0xBB..0xD4 = 'A'..'Z', 0xD5..0xEE = 'a'..'z' handled arithmetically. */

/* 0xFC ext-control-code OPERAND lengths — pokeemerald src/text.c GetStringWidth(),
 * the EXT_CTRL_CODE_BEGIN switch. */
static const int8_t k_ext[0x19] = { -1,1,1,1,3,1,1,0,1,0,0,2,1,1,1,0,2,1,1,1,1,0,0,0,0 };

static const char* k_place(uint8_t v) {
  switch (v) {
    case 0x01: return "<PLAYER>";
    case 0x02: return "<VAR1>";
    case 0x03: return "<VAR2>";
    case 0x04: return "<VAR3>";
    case 0x06: return "<RIVAL>";
    case 0x07: return "<VERSION>";
    default:   return "<?>";
  }
}

/* Appends `s`. Returns the new length; on a full buffer it keeps what fitted and sets
 * *over, so the strict decoder can fail and the line decoder can truncate. */
static int put(char* dst, int cap, int n, const char* s, bool* over) {
  while (*s) { if (n + 1 >= cap) { *over = true; return n; } dst[n++] = *s++; }
  return n;
}

static int put_ch(char* dst, int cap, int n, char ch, bool* over) {
  if (n + 1 >= cap) { *over = true; return n; }
  dst[n++] = ch;
  return n;
}

/* Shared decoder. line_mode: stop at the first line break (0xFE/0xFA/0xFB) or 0xFF and
 * truncate at cap-1 instead of failing; otherwise decode the whole string, line breaks
 * written as '\\n', and fail on overflow. Returns the length or -1. */
static int text_core(const RomCtx* c, RomScriptWin* w, uint32_t addr, char* dst, int cap,
                     int* out_lines, bool line_mode) {
  int n = 0, lines = 1;
  bool over = false;
  for (int i = 0; i < 1024; ) {
    bool ok = true;
    uint8_t b = rd8(c, w, addr + (uint32_t)i, &ok);
    if (!ok) return -1;
    i++;
    if (b == 0xFF || (line_mode && (b == 0xFE || b == 0xFA || b == 0xFB))) {
      dst[n] = 0; if (out_lines) *out_lines = lines; return n;
    }
    if (b == 0xFE || b == 0xFA || b == 0xFB) {          /* newline / page breaks    */
      if (n + 1 >= cap) return -1;
      dst[n++] = '\n'; lines++; continue;
    }
    if (b == 0xFC) {                                    /* ext control code         */
      uint8_t e = rd8(c, w, addr + (uint32_t)i, &ok); i++;
      if (!ok || e >= 0x19 || k_ext[e] < 0) return -1;
      i += k_ext[e];
      continue;
    }
    if (b == 0xFD) {                                    /* placeholder              */
      uint8_t v = rd8(c, w, addr + (uint32_t)i, &ok); i++;
      if (!ok) return -1;
      n = put(dst, cap, n, k_place(v), &over);
    } else if (b == 0xF7 || b == 0xF9) {                /* dynamic / extra symbol   */
      i++;
    } else if (b == 0xF8) {                             /* keypad icon              */
      uint8_t k = rd8(c, w, addr + (uint32_t)i, &ok); i++;
      if (!ok) return -1;
      n = put(dst, cap, n, k == 0 ? "A" : k == 1 ? "B" : k == 2 ? "L" : k == 3 ? "R" : "#", &over);
    } else if (b == 0x53) {                             /* PK / PKMN ligature       */
      uint8_t nx = rd8(c, w, addr + (uint32_t)i, &ok);
      if (ok && nx == 0x54) { i++; n = put(dst, cap, n, "POKeMON", &over); }
      else                    n = put(dst, cap, n, "PK", &over);
    } else if (b == 0x55) {                             /* POKEBLOCK ligature       */
      uint8_t t[4];
      if (!(rd(c, w, addr + (uint32_t)i, 4, t) && t[0] == 0x56 && t[1] == 0x57 && t[2] == 0x58 && t[3] == 0x59))
        return -1;
      i += 4;
      n = put(dst, cap, n, "POKeBLOCK", &over);
    } else if (b >= 0xBB && b <= 0xD4) { n = put_ch(dst, cap, n, (char)('A' + b - 0xBB), &over);
    } else if (b >= 0xD5 && b <= 0xEE) { n = put_ch(dst, cap, n, (char)('a' + b - 0xD5), &over);
    } else if (!k_glyph[b]) {
      return -1;                                        /* not a string             */
    } else {
      n = put(dst, cap, n, k_glyph[b], &over);
    }
    if (over) {
      if (!line_mode) return -1;
      dst[n] = 0; if (out_lines) *out_lines = lines; return n;   /* truncated, not failed */
    }
  }
  return -1;                                            /* no terminator in 1 KiB   */
}

int rom_text_decode(const RomCtx* c, uint32_t addr, char* dst, int cap, int* out_lines) {
  if (!c || !dst || cap < 2 || !rom_ptr_ok(c, addr)) return -1;
  RomScriptWin w = {0};
  return text_core(c, &w, addr, dst, cap, out_lines, false);
}

int rom_text_decode_line(const RomCtx* c, RomScriptWin* w, uint32_t addr, char* dst, int cap) {
  if (!c || !w || !dst || cap < 2 || !rom_ptr_ok(c, addr)) return -1;
  return text_core(c, w, addr, dst, cap, 0, true);
}

bool rom_script_win_read(const RomCtx* c, RomScriptWin* w, uint32_t addr, void* dst, uint32_t n) {
  uint8_t tmp[32];
  if (!c || !w || !dst || !n || !rom_ptr_ok(c, addr)) return false;
  if (n > sizeof tmp) return rom_read_at(c, addr, dst, n);
  if (!rd(c, w, addr, n, tmp)) return false;
  memcpy(dst, tmp, n);
  return true;
}

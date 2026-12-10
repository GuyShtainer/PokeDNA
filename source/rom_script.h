#ifndef ROM_SCRIPT_H
#define ROM_SCRIPT_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"

/*
 * Gen-3 event-script walker + dialog-text decoder, read live out of the user's own ROM.
 *
 * Pure C: only <stdint.h>/<string.h> and rom_map.h's RomReadFn. Host-testable.
 *
 * ---- what this does ---------------------------------------------------------
 * RomObjectEvent.script points at bytecode for the Gen-3 script VM. This walks a
 * BOUNDED slice of that bytecode and returns the ROM address of the first dialog
 * string the NPC would show, then decodes it out of the game's own character set.
 *
 * ---- what it deliberately does NOT do ---------------------------------------
 * It is not an interpreter. It never evaluates a flag or a var, because those live
 * in the player's RAM/save and the answer is "it depends on where you are in the
 * story". When a script branches, this reports WHICH KIND of answer it found:
 *
 *   ROM_DLG_CERTAIN     no conditional was passed on the way to the text.
 *                       The NPC always says this. (MEASURED: 68% of Emerald NPCs,
 *                       63% of FireRed, and 1278/1278 of them agree with an
 *                       independent walker run over pret's source.)
 *   ROM_DLG_FIRST_OF_N  reached by falling through >=1 conditional. This is the
 *                       "default"/else line; the NPC may say something else first.
 *   ROM_DLG_BRANCH      only reachable by taking a conditional branch.
 *
 * The UI must surface that: label the box "says" vs "may say".
 */

/* Read window for the walkers and decoders: they touch 1-8 bytes at scattered addresses,
 * so one 512-byte sector window turns ~40 reads into ~2-4. Zero-initialise it
 * (`RomScriptWin w = {0};`) once per ROM; reuse it across calls to share the loaded sector. */
typedef struct { uint32_t base, len; uint8_t buf[512]; } RomScriptWin;

#define ROM_DLG_CERTAIN     0
#define ROM_DLG_FIRST_OF_N  1
#define ROM_DLG_BRANCH      2

typedef struct {
  uint32_t text_addr;     /* ROM address of the Gen-3 string                       */
  uint8_t  certainty;     /* ROM_DLG_*                                             */
  uint8_t  via;           /* ROM_DLG_VIA_*, for the log only                       */
} RomDialogRef;

#define ROM_DLG_VIA_MSGBOX        0   /* loadword 0,X + callstd <msgbox std>        */
#define ROM_DLG_VIA_MESSAGE       1   /* message X / messageautoscroll / instant    */
#define ROM_DLG_VIA_TRAINER       2   /* trainerbattle intro text                   */
#define ROM_DLG_VIA_ITEM          3   /* ground item ball (no dialog; item id only) */

/* Walk from `script`. Returns false when nothing resolves inside the budget
 * (a ground item, a special-driven script, a runtime-built string in EWRAM).
 * Budgets: <=24 commands per straight-line path, <=16 alternate entry points,
 * call depth <=4. MEASURED: that already resolves 99.5% of talkable NPCs. */
bool rom_script_find_dialog(const RomCtx* c, uint32_t script, RomDialogRef* out);

/* Same walk, caller-supplied window (the scanner shares one across a whole map). */
bool rom_script_find_dialog_w(const RomCtx* c, RomScriptWin* w, uint32_t script, RomDialogRef* out);

/* ---- trainer references (MAP-LISTS-DESIGN 2.3) -----------------------------
 * Every trainerbattle the find_dialog traversal can meet (budgets 24 cmds per entry, 16
 * queued alternates, depth 4), without the early return. One ref per trainer id (the first
 * one met). on_entry = 1 iff it was met on the script-start entry with no goto_if/call_if
 * passed on that path. type = the trainerbattle type byte. Returns the count (<= max). */
typedef struct { uint16_t id; uint8_t type; uint8_t on_entry; uint32_t pc; } RomTrainerRef;   /* pc = ROM address of the trainerbattle command */
int rom_script_trainer_refs(const RomCtx* c, RomScriptWin* w, uint32_t script,
                            RomTrainerRef* out, int max);

/* Straight-line flag writes: one path from `script`, 128 commands, follows goto/call/return,
 * stops at the first goto_if/call_if or terminator. Reports the u16 operand of every
 * setflag/clearflag. Returns the count (<= max). */
int rom_script_flag_writes(const RomCtx* c, RomScriptWin* w, uint32_t script,
                           uint16_t* out, int max);

/* ---- after-battle effects (MAP-LISTS-DESIGN 2.2, Guy's story-trainer rule 2026-11-30) ----
 * What winning the trainerbattle at `tb_pc` does to the story. The after-battle path is the
 * continue script of types 1/2 (pointer at +14) and 6/8 (+18); for types 0/4/5/7 it is the
 * commands that follow the trainerbattle in the same script. Walked as one straight path
 * (128 commands, follows goto/call/return, stops at the first goto_if/call_if or terminator).
 * Returns a mask of ROM_STORY_*: FLAG = setflag/clearflag of a flag other than `own_flag`;
 * VAR = setvar/addvar/subvar/copyvar into a var outside 0x8000-0x80FF; GIVE = additem,
 * callstd/gotostd 0|1 (the giveitem macro), givemon, giveegg. `special` alone and the PokeNav
 * registration (setvar VAR_0x8004 + special) set nothing. Returns ROM_STORY_UNKNOWN when the
 * path cannot be read (types 3/9+, bad pointer). through_cond = false stops at the first
 * goto_if/call_if (the spec); true also walks every taken goto_if/call_if target (up to 8; temp flags < 0x20 never count). *end (may be NULL) = how the walk stopped. */
#define ROM_STORY_FLAG    1
#define ROM_STORY_VAR     2
#define ROM_STORY_GIVE    4
#define ROM_STORY_UNKNOWN 0x80
#define ROM_STORY_END_TERM   0   /* end / return / gotostd / unreadable opcode  */
#define ROM_STORY_END_COND   1   /* first goto_if / call_if                     */
#define ROM_STORY_END_BUDGET 2   /* 128 commands                                */
uint8_t rom_script_trainer_after(const RomCtx* c, RomScriptWin* w, uint32_t tb_pc, uint16_t own_flag,
                                 bool through_cond, uint8_t* end);

/* ---- the first conditional (B509: daily gifts) ----------------------------
 * Walks the entry path from `script` (follows goto/call/return, at most 24 commands; stops at a terminator, goto_if/
 * call_if, goto_std or an unreadable opcode) up to the FIRST conditional command: a compare (0x1B-0x22), checkflag,
 * checkitemspace/checkitem/checkitemtype/checkpcitem, checktrainerflag or checkpartymove. true iff that command is a
 * checkflag; *flag = its operand. Reads no flag value (the caller decides what the flag means, e.g. a daily flag). */
bool rom_script_daily_gate(const RomCtx* c, RomScriptWin* w, uint32_t script, uint16_t* flag);

/* B509-R1: the length in bytes of the command at `pc` (opcode `op` already read), operands included; -1 for an opcode no
 * walker can step over (0xE3.. and an unknown trainerbattle type). The one table every walker shares (rom_gift.c's copy is gone). */
int rom_script_cmd_len(const RomCtx* c, RomScriptWin* w, uint32_t pc, uint8_t op);

/* Window-routed ROM read of n bytes at addr (any n; n > 32 bypasses the window). */
bool rom_script_win_read(const RomCtx* c, RomScriptWin* w, uint32_t addr, void* dst, uint32_t n);

/* Ground-item balls carry no dialog at all; they are
 *     setorcopyvar VAR_0x8000, <item> ; setorcopyvar VAR_0x8001, <qty> ; callstd 0|1
 * Returns the item id, or 0 if `script` is not that shape. */
uint16_t rom_script_item_ball(const RomCtx* c, uint32_t script);

/* Decode a Gen-3 string at `addr` into ASCII-safe text.
 *
 * Output is folded to what the GBA HUD font (libtonc sys8, ASCII 32..127) can draw:
 *   e-acute -> 'e'  (so "POKeMON"), curly quotes -> ' and ", ellipsis -> "...",
 *   male/female -> "(M)"/"(F)", Pokedollar -> '$'.
 * Control bytes:
 *   0xFE newline, 0xFA/0xFB prompt-scroll / prompt-clear -> newline (page break),
 *   0xFC ext-control + its operand bytes -> dropped,
 *   0xFD placeholder -> "<PLAYER>" / "<VAR1>" ... (the game substitutes at runtime),
 *   0xF7/0xF8/0xF9 -> 1 operand byte each, 0xFF terminates.
 * Multi-byte ligatures 53 54 -> "POKeMON" and 55 56 57 58 59 -> "POKeBLOCK".
 *
 * Returns the number of characters written (excluding NUL), or -1 if the bytes are
 * not a valid string (unknown byte / unknown ext code / no terminator in `cap`).
 * `*out_lines` (may be NULL) receives the line count. */
int rom_text_decode(const RomCtx* c, uint32_t addr, char* dst, int cap, int* out_lines);

/* First line of the string at addr: stops at the first line break (0xFE/0xFA/0xFB) or 0xFF,
 * truncates at cap-1 without failing. Same folding as rom_text_decode. Returns the length,
 * or -1 on a bad byte / no terminator within 1 KiB. */
int rom_text_decode_line(const RomCtx* c, RomScriptWin* w, uint32_t addr, char* dst, int cap);

#endif /* ROM_SCRIPT_H */

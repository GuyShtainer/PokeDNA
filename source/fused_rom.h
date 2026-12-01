#ifndef FUSED_ROM_H
#define FUSED_ROM_H

#include <stdint.h>
#include <stdbool.h>
#include "fuse_core.h"
#include "rom_map.h"

/*
 * "Fused" Pokemon ROM — the emulator path for the map viewer.
 *
 * The map screen works by opening the user's own Pokemon .gba as a FILE on the flashcart
 * microSD. An emulated GBA (Delta on a phone, mGBA on a PC) has no flashcart and no
 * filesystem, so that path simply cannot run there — which is why the emulator build used
 * to compile the map menu entry out entirely.
 *
 * The way round it: append the Pokemon ROM to PokeDNA's own image so both live in one
 * cartridge, and read it straight out of cartridge address space with a memcpy. The GBA
 * cart window is 32 MiB (0x08000000..0x09FFFFFF); the artless PokeDNA is under 1 MiB and a Gen-3 ROM is
 * exactly 16 MiB, so a fused image stays under the 20 MiB format limit. Verified
 * loading and reading its own tail correctly under mGBA.
 *
 * tools/fuse_rom.py does the appending and patches the locator record below.
 *
 * ---- what this path does NOT test -------------------------------------------
 * Reading from cartridge space bypasses FatFs and the flashcart driver COMPLETELY. Every
 * SD-only defect is therefore invisible here — including the disk_read DMA32 alignment bug
 * that corrupted Emerald's metatile tables. A map that renders perfectly in an emulator
 * proves the parser, the renderer and the UI; it proves nothing about the card. Hardware
 * sign-off is still required for anything touching the SD.
 *
 * ---- legality ---------------------------------------------------------------
 * A fused image contains a complete commercial game ROM. It is a local build artifact for
 * the machine that made it: never commit it, never publish it, never transmit it.
 */

/* The locator record the fuse tool finds and patches.
 *
 * `magic` is a char[8] with NO terminator, initialised element-by-element on purpose: a
 * string literal would be placed in the constant pool and could be merged or duplicated,
 * and the fuse tool requires the magic to appear EXACTLY ONCE in the image.
 *
 * The whole record is `const volatile`. `const` puts it in ROM so it is part of the image
 * the tool patches; `volatile` stops the compiler constant-folding the 0/0 it was compiled
 * with, which would optimise the entire fused path away. */
typedef struct {
  char     magic[8];
  uint32_t offset;      /* byte offset of the appended ROM from the start of the file */
  uint32_t size;        /* its length in bytes; 0 => not fused                        */
} PdnaFuseRec;

#ifdef FUSED_ROM_TEST
/* Host test only (never defined outside tests/host_fused_rom_test.c's own cc line): the
 * record is a plain writable global, the "cartridge" is a host buffer, and the retail-kind
 * check is a hook, because a synthetic ROM cannot pass rom_open(). */
extern PdnaFuseRec g_pdna_fuse;
extern const uint8_t* g_fused_rom_test_base;
extern uint32_t g_fused_rom_test_min_off;
extern bool (*g_fused_rom_test_kind)(RomReadFn read, void* ctx, uint32_t size, RomKind* kind);
void fused_rom_test_reset(void);   /* forget the cached verdict */
#else
extern const volatile PdnaFuseRec g_pdna_fuse;
#endif

/* The boot verdict (source/fuse_core.h): computed ONCE on first call, cached in EWRAM, and
 * FUSE_CHECKING while the check itself runs. Call it early in boot, at a shallow stack:
 * the retail-kind check puts a RomCtx (~350 B) on the stack. */
FuseVerdict fused_rom_verdict(void);

/* Is a validated Pokemon ROM appended to this image? True ONLY for FUSE_OK, so every
 * existing caller is gated by the verdict without learning anything new. Always false
 * while the verdict is FUSE_CHECKING (the check's own reads must not recurse into it).
 * Fills *size with the game's length when so. */
bool fused_rom_present(uint32_t* size);

/* The fused game's kind (ROM_NONE unless the verdict is FUSE_OK). */
RomKind fused_rom_kind(void);

/* The code and revision in the fused game's own header, for the log line. False when the
 * record is unfused or out of range. */
bool fused_rom_ident(char code[5], uint8_t* rev);

/* A RomReadFn (see rom_map.h) over the appended ROM. `ctx` is ignored; `off` is a file
 * offset within the appended ROM, exactly as the FatFs reader receives it, so the two are
 * drop-in interchangeable. Bounds-checked against the recorded size. Fails unless the
 * verdict is FUSE_OK. */
bool fused_rom_read(void* ctx, uint32_t off, void* dst, uint32_t len);

/* The map screen's decision, pure so a host test can pin each branch (pdna_map.c cannot be
 * compiled on the host). `fused_ok`: the verdict is FUSE_OK; `fused_matches`: the fused
 * game is the save's game; `sd_path`: an SD ROM path is registered for the save's game. A
 * fused game that is the WRONG one no longer ends the screen: it falls through to the SD
 * loop, and WRONG GAME shows only when there is no SD path to fall back to. */
typedef enum { FUSED_MAP_USE = 0, FUSED_MAP_SD, FUSED_MAP_WRONG } FusedMapPlan;
FusedMapPlan fused_map_plan(bool fused_ok, bool fused_matches, bool sd_path);

/* The image check's "Check fused game data": the FULL canonical CRC32 of the 16 MiB game
 * against the trailer (boot only samples 64 KiB). Stepwise, not a callback, so the caller
 * owns the loop (it can paint, poll B and stop) and the stack walker sees no indirect call:
 *     FusedChkState st; FusedChk r = fused_rom_check_begin(&st);
 *     while (r == FUSED_CHK_RUNNING) { r = fused_rom_check_step(&st); ...progress st.pos... }
 * One step hashes 64 KiB. */
typedef enum {
  FUSED_CHK_RUNNING = 0,
  FUSED_CHK_OK,
  FUSED_CHK_MISMATCH,   /* the game bytes differ from what was fused               */
  FUSED_CHK_NONE        /* nothing fused, or no readable trailer                   */
} FusedChk;

typedef struct {
  FuseGameHash h;       /* h.pos = bytes hashed so far */
  uint32_t     base;    /* the game's file offset      */
  uint32_t     want_crc, want_fnv;
} FusedChkState;

FusedChk fused_rom_check_begin(FusedChkState* st);
FusedChk fused_rom_check_step(FusedChkState* st);

#endif /* FUSED_ROM_H */

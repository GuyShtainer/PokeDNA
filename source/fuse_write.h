#ifndef FUSE_WRITE_H
#define FUSE_WRITE_H

/*
 * fuse_write -- the on-cart "Make fast copy (fuse)" engine (P451 lane B, Omega only).
 *
 * Builds /PokeDNA/fused/PokeDNA-<CODE>-r<rev>-<base crc>.gba from a PokeDNA .gba picked on
 * the SD card plus a Gen-3 game ROM picked on the SD card, byte-identical to what
 * tools/fuse_rom.py makes from the same two files (docs/FUSE-DESIGN.md sections 2, 5, 6).
 *
 * No tonc and no GBA headers: FatFs + savefile + fuse_core + rom_map only, so
 * tests/host_fuse_writer_test.c runs the SAME code over the tests/hostfat RAM disk. The
 * screens (picker, notice, progress, done) live in source/pdna_main.c and drive this.
 *
 * OS-mode rule: every input is read from SD into EWRAM (never from ROM space), and the
 * caller draws nothing while a transfer runs (the progress callback redraws between chunks).
 */

#include <stdint.h>
#include <stdbool.h>
#include "ff.h"
#include "fuse_core.h"
#include "rom_map.h"
#include "savefile.h"

#define FW_DIR          "/PokeDNA/fused"          /* PDNA_DIR "/fused" */
#define FW_TMP          FW_DIR "/fusing.tmp"      /* the ONE fixed temp name (never anything else) */
#define FW_CHUNK        8192u
#define FW_RUNS_MAX     56u                       /* the kernel's run list overflows near 61 */
#define FW_CLMT_ITEMS   (2u * FW_RUNS_MAX + 4u)   /* link-map DWORDs: 2 per run + head/end */
#define FW_DIR_CAP      64u                       /* files in /PokeDNA/fused the cleanup can compare */
#define FW_PATH_MAX     96u
#define FW_IN_PATH      256u                      /* the app's PATH_MAX */

typedef enum {
  FW_OK = 0,
  FW_ALREADY,          /* the file exists and re-verified byte for byte: nothing written */
  FW_DIFFERS,          /* a file of that name exists but is not what we would write      */
  FW_CANCELLED,
  FW_TORN,             /* torn-rename twin found: NOTHING was deleted                    */
  FW_ERR_ORDER,        /* fw_cleanup() was not run first                                  */
  FW_ERR_BASE,         /* the base cannot be opened / is not a PokeDNA build              */
  FW_ERR_REC,          /* the locator record is missing, doubled, unaligned or insane     */
  FW_ERR_GAME,         /* the game cannot be opened / wrong size                          */
  FW_ERR_KIND,         /* the game is not a retail Gen-3 kind rom_open accepts            */
  FW_ERR_MAGIC,        /* the game contains "PDNAFUSE"                                    */
  FW_ERR_TOOBIG,       /* the file would not end below 20 MiB                             */
  FW_ERR_SPACE,        /* not enough free space (need/have in the job)                    */
  FW_ERR_FRAG,         /* more than FW_RUNS_MAX runs                                      */
  FW_ERR_IO,           /* a read/write/verify error (see the log)                         */
  FW_ERR_UNVERIFIED,   /* swapped, but the final re-read could not vouch                  */
  FW_ERR_DIR           /* /PokeDNA/fused cannot be created / listed / has too many files  */
} FwStatus;

typedef struct { uint32_t sclust; uint8_t tmp; } FwEnt;

typedef struct FuseJob {
  /* buffers (inside the same arena block) */
  uint8_t*  scratch;       /* FW_CHUNK, 4-aligned */
  uint8_t*  cmp;           /* FW_CHUNK, 4-aligned */
  /* inputs */
  FIL       base, game;
  uint32_t  game_bytes;    /* 16 MiB on the cart; a test may use less */
  FuseKindFn kind;         /* NULL = rom_open() */
  RomCtx    rc;
  /* derived by fw_prepare */
  uint32_t  rec_off, base_len, base_crc;
  FuseLayout lay;
  char      code[4]; uint8_t rev;
  char      name[FUSE_NAME_BYTES];
  char      path[FW_PATH_MAX];
  char      in_base[FW_IN_PATH], in_game[FW_IN_PATH];   /* the two picks (the screen's, kept off its stack) */
  /* generator state */
  FuseGameHash gh;
  uint32_t  next_off, game_pass, game_pos;
  bool      have_tr, failed, magic_bad;
  uint8_t   carry[8];
  uint32_t  carry_n_;
  bool      fin_;
  uint8_t   trailer[FUSE_TRAILER_BYTES];
  FuseTrailer tr;
  /* final-pass bookkeeping (the seen hook) */
  FuseCrc   crc_w, crc_f;
  FuseGameHash gh_f;
  uint8_t   tr_f[FUSE_TRAILER_BYTES];
  uint32_t  tr_f_got;
  bool      seen_ok;
  /* run results */
  uint32_t  need_kb, have_kb, runs;
  bool      contiguous, cleaned;
  SfProgressFn progress; void* uctx;
  /* cleanup */
  DIR       dir;
  FILINFO   fno;
  uint32_t  clmt[FW_CLMT_ITEMS];
  FwEnt     ents[FW_DIR_CAP];
} FuseJob;

/* Bytes of arena the job + both buffers need (alignment slack included). */
#define FW_ARENA_BYTES ((uint32_t)sizeof(FuseJob) + 2u * FW_CHUNK + 8u)

/* The arena is the 35,712-byte PC-storage block (G3_PC_BYTES): the whole job must fit. */
_Static_assert(FW_ARENA_BYTES <= 35712u, "FuseJob + buffers exceed the PC arena");

/* Carve a job out of `mem` (>= FW_ARENA_BYTES). NULL when too small. */
FuseJob* fw_job_init(void* mem, uint32_t mem_bytes, uint32_t game_bytes, FuseKindFn kind);

/* Make sure /PokeDNA/fused exists, then run the leftover-.tmp cleanup (design 5.7): every
 * *.tmp (any case, which catches a FAT32 short-name-only orphan) is opened read-only and its
 * start cluster compared with EVERY other file in the folder; a match means a torn rename
 * (the .tmp and the real file share one chain) and NOTHING is deleted (FW_TORN). Otherwise
 * the .tmp is unlinked. Must run before any f_open(FA_CREATE_ALWAYS) of the tmp. */
FwStatus fw_cleanup(FuseJob* j);

/* Open + validate base and game, find the record, compute the layout, the base CRC and the
 * name. Opens j->base / j->game (left open; fw_close() releases them). */
FwStatus fw_prepare(FuseJob* j, const char* base_path, const char* game_path);
void     fw_close(FuseJob* j);

/* Free space check for the whole file + 64 KiB (fills need_kb / have_kb). */
FwStatus fw_space(FuseJob* j);

/* Build the file. replace=false: if the final name exists, only verify it (FW_ALREADY /
 * FW_DIFFERS, nothing written); replace=true: write fusing.tmp, verify, then swap over it.
 * `progress(uctx, pass, done, total)`: pass 0 Writing, 1 Checking, 2 Final check; false cancels. */
FwStatus fw_make(FuseJob* j, bool replace, SfProgressFn progress, void* uctx);

const char* fw_status_str(FwStatus s);

#endif /* FUSE_WRITE_H */

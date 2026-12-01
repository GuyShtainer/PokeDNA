#ifndef FUSE_CORE_H
#define FUSE_CORE_H

/*
 * fuse_core -- the pure-C format core of the fused PokeDNA image (P451).
 *
 * PURE C (stdint, stdbool, string only): no tonc, no FatFs, no GBA headers. The cart
 * (source/fused_rom.c), tests/host_fuse_core_test.c and, in lane B, the on-cart writer
 * all compile this same file; tools/fuse_rom.py is its Python twin and the host test
 * pins the two to the same bytes. Change a constant here and you MUST change it there.
 *
 * File layout (docs/FUSE-DESIGN.md section 2):
 *     [0, B)          the PokeDNA image, byte-exact except the 16-byte locator record
 *     [B, O)          0xFF to a 256-byte boundary (O is the game offset)
 *     [O, O+G)        the game ROM, unchanged (G = 16 MiB on the cart; any size here)
 *     [O+G, +64)      the trailer
 *     [.., +16 KiB)   0xFF tail pad (keeps the flashcart kernel's tail patch off game data)
 *
 * The game region is hashed CANONICALLY: every 4-aligned word equal to 0x03007FFC or
 * 0x03FFFFFC counts as 0x03007FF4 (the kernel rewrites those IRQ words), and word 0
 * counts as zero (the kernel rewrites it too).
 */

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"          /* RomReadFn only */

#define FUSE_REC_BYTES      16u
#define FUSE_TRAILER_BYTES  64u
#define FUSE_TAIL_PAD       16384u
#define FUSE_ALIGN          256u
#define FUSE_GAME_BYTES     0x01000000u     /* the cart and the PC script accept exactly this */
#define FUSE_LIMIT          0x01400000u     /* the whole file must end below 20 MiB           */
#define FUSE_MIN_GAME       0x00020000u     /* the 16 FNV windows must not overlap           */
#define FUSE_NAME_BYTES     32u             /* "PokeDNA-BPEE-r255-1A2B3C4D.gba" + NUL fits   */

#define FUSE_FMT            1u
#define FUSE_FNV_WINDOWS    16u
#define FUSE_FNV_WIN_BYTES  4096u

/* ---- layout ------------------------------------------------------------------ */
typedef struct {
  uint32_t offset;       /* O: where the game starts (256-aligned)            */
  uint32_t pad;          /* O - B, 0..255                                     */
  uint32_t trailer_off;  /* O + G                                             */
  uint32_t tail_off;     /* trailer_off + 64                                  */
  uint32_t total;        /* tail_off + FUSE_TAIL_PAD                          */
} FuseLayout;

/* base_len = B (or O for an already-fused base). False when game_len is below
 * FUSE_MIN_GAME / not a multiple of 4, or the total would not end below FUSE_LIMIT. */
bool fuse_layout(uint32_t base_len, uint32_t game_len, FuseLayout* out);

/* ---- locator record (16 bytes: "PDNAFUSE", u32 offset, u32 size) -------------- */
void fuse_rec_pack(uint8_t out[FUSE_REC_BYTES], uint32_t offset, uint32_t size);

/* ---- CRC32 (zlib flavour), streaming ------------------------------------------ */
typedef struct { uint32_t tab[16]; uint32_t crc; } FuseCrc;
void     fuse_crc_begin(FuseCrc* c);
void     fuse_crc_feed(FuseCrc* c, const void* data, uint32_t len);
uint32_t fuse_crc_end(const FuseCrc* c);

/* ---- the canonical game hash (CRC32 of everything + sampled FNV), streaming ---- */
typedef struct {
  FuseCrc  c;
  uint32_t size;     /* game length */
  uint32_t pos;      /* bytes fed so far */
  uint32_t fnv;
} FuseGameHash;

void fuse_game_begin(FuseGameHash* h, uint32_t game_size);
/* Sequential chunks; every len a multiple of 4 and the stream a whole game. False on a
 * misuse (size below FUSE_MIN_GAME, len ragged, feed past the end). */
bool fuse_game_feed(FuseGameHash* h, const void* data, uint32_t len);
/* False unless exactly game_size bytes were fed. */
bool fuse_game_end(const FuseGameHash* h, uint32_t* crc, uint32_t* fnv);

/* The sampled FNV alone, read window by window through `read` (what the boot check does:
 * 16 x 4 KiB). Equals the fnv fuse_game_end() produces for the same game. */
bool fuse_game_fnv_read(RomReadFn read, void* ctx, uint32_t game_size, uint32_t* out);

/* The full canonical CRC32 through `read`, in `scratch`-sized pieces (scratch 4-aligned
 * address, len a non-zero multiple of 4). */
bool fuse_game_crc_read(RomReadFn read, void* ctx, uint32_t game_size,
                        void* scratch, uint32_t scratch_len, uint32_t* out);

/* ---- trailer ------------------------------------------------------------------- */
typedef struct {
  char     code[4];     /* game header 0xAC */
  uint8_t  rev;         /* game header 0xBC */
  uint32_t rom_size;
  uint32_t game_crc;    /* canonical CRC32 of the game */
  uint32_t game_fnv;    /* canonical sampled FNV */
  uint32_t base_crc;    /* CRC32 of [0,O) with the record zeroed */
  uint32_t tail_pad;
  uint32_t total;
} FuseTrailer;

void     fuse_trailer_pack(const FuseTrailer* t, uint8_t out[FUSE_TRAILER_BYTES]);
/* False on a wrong magic, fmt, len, a non-zero reserved byte or a bad self-CRC. */
bool     fuse_trailer_unpack(const uint8_t in[FUSE_TRAILER_BYTES], FuseTrailer* out);
/* The +60 self-CRC of the trailer. */
uint32_t fuse_trailer_name_crc(const uint8_t in[FUSE_TRAILER_BYTES]);
/* "PokeDNA-<code>-r<rev decimal>-<8 upper hex of the BASE CRC>.gba". The name never
 * depends on the game's own hash (that could identify a known-good dump); code + revision
 * already keep retail revisions apart for the kernel's /PATCH cache. False when `cap` is
 * below FUSE_NAME_BYTES or the code has a byte outside A-Z / 0-9. */
bool     fuse_name(const char code[4], uint8_t rev, uint32_t base_crc, char* out, uint32_t cap);

/* ---- boot validation ----------------------------------------------------------- */
typedef enum {
  FUSE_OK = 0,
  FUSE_NONE,          /* record zero: a plain artless image, silent */
  FUSE_BAD_RECORD,
  FUSE_BAD_TRAILER,
  FUSE_WRONG_HEADER,
  FUSE_BAD_HASH,
  FUSE_CHECKING       /* validate is running (fused_rom.c only) */
} FuseVerdict;

typedef struct { uint32_t offset, size; } FuseRec;

/* "Is this game a retail kind?" -- dispatch hook so the host can stub rom_open():
 * `read`/`ctx` read the GAME (offset 0 = its first byte). */
typedef bool (*FuseKindFn)(RomReadFn read, void* ctx, uint32_t game_size);

/* `read` reads the WHOLE fused file from file offset 0. `min_off` is the lowest legal
 * game offset (the end of the locator record on the cart). Never reads more than the
 * trailer, the 0xC0 header, whatever `kind` reads, and the 16 FNV windows. */
FuseVerdict fuse_validate(RomReadFn read, void* ctx, uint32_t min_off,
                          const FuseRec* rec, FuseKindFn kind);

const char* fuse_verdict_name(FuseVerdict v);

#endif /* FUSE_CORE_H */

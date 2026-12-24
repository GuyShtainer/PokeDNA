#ifndef GEN3_SBPLACE_H
#define GEN3_SBPLACE_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Secret-base decoration PLACEMENT (B566 S2a): may decoration `id` stand at (x, y), and the
 * slot edits that go with it. Pure C over the two 16-byte arrays of a base record
 * (ids at +0x12, positions at +0x22); the caller supplies the room's cell behaviours.
 * Numbers only (measured on the retail ROMs and read from the decomps:
 * placement rule and permission values per pret pokeemerald src/decoration.c, reference only); no code copied.
 *
 * A position byte is x<<4 | y of the item's BOTTOM-LEFT cell, so an item covers
 * x..x+w-1 and y-h+1..y. A permission-4 item (doll, cushion) is a "sprite item".
 */

#define SBP_SLOTS        16    /* decoration slots per base record   */
#define SBP_MAX_SPRITES  14    /* dolls and cushions at most         */
#define SBP_MAX_ID      120

#define SBP_PERM_SOLID    0
#define SBP_PERM_PASS     1
#define SBP_PERM_AT_WALL  2
#define SBP_PERM_WALL     3
#define SBP_PERM_SPRITE   4

/* Behaviour of the metatile at room cell (x, y), | SBP_CELL_BROKEN_SAND if it is 0x28C. */
#define SBP_CELL_BROKEN_SAND 0x100
typedef uint16_t (*SbpCell)(void* ctx, int x, int y);

typedef struct {
  SbpCell cell;
  void*   ctx;
  int     w, h;            /* room size in cells                                  */
  int     pc_x, pc_y;      /* the PC's own cell, -1 = none                        */
  int     me_x, me_y;      /* landing tile of the saved player, -1 = not in base  */
} SbpRoom;

typedef enum {
  SBP_OK, SBP_OFF_ROOM, SBP_NOT_FLOOR, SBP_NEED_WALL, SBP_NEED_HOLDER, SBP_TRAINER,
  SBP_PC, SBP_ME, SBP_TAKEN, SBP_FULL, SBP_DOLLS_FULL, SBP_BAD_ID
} SbpWhy;

/* Width and height in cells; 0 x 0 for a bad id. */
void     sbp_dims(uint8_t id, int* w, int* h);
/* The game's permission 0..4; -1 for a bad id. */
int      sbp_perm(uint8_t id);
/* Bit k = tile k (row-major from the top-left) whose OWN layer is not normal. 0 for sprites. */
uint16_t sbp_own_mask(uint8_t id);

/* The item being moved must already be lifted OUT of ids/pos by the caller. */
SbpWhy   sbp_can_place(const SbpRoom* r, const uint8_t ids[SBP_SLOTS], const uint8_t pos[SBP_SLOTS],
                       uint8_t id, int x, int y);
/* The slot a cell picks: a sprite item there first, else the lowest covering slot; or -1. */
int      sbp_at(const uint8_t ids[SBP_SLOTS], const uint8_t pos[SBP_SLOTS], int x, int y);
/* Slot mask of the sprite items standing inside slot's footprint (0 for a sprite slot). */
uint16_t sbp_dolls_on(const uint8_t ids[SBP_SLOTS], const uint8_t pos[SBP_SLOTS], int slot);
/* Writes into the first empty slot and returns it; -1 when full or the arguments are bad. */
int      sbp_insert(uint8_t ids[SBP_SLOTS], uint8_t pos[SBP_SLOTS], uint8_t id, int x, int y);
/* Id and position to 0 for every slot in mask. */
void     sbp_remove(uint8_t ids[SBP_SLOTS], uint8_t pos[SBP_SLOTS], uint16_t mask);
/* Moves the masked positions by (dx, dy), all or nothing: false if one would leave 0..15. */
bool     sbp_shift(uint8_t pos[SBP_SLOTS], uint16_t mask, int dx, int dy);

#endif /* GEN3_SBPLACE_H */

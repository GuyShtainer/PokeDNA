#ifndef GEN3_SECRETBASE_H
#define GEN3_SECRETBASE_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_warp.h"      /* PkGame, G3Warp: the landing rule */

/* Gen-3 Secret Bases (Ruby/Sapphire/Emerald only; FireRed/LeafGreen have none).
 * SaveBlock1 holds an array of 20 fixed 160-byte records: slot 0 is the player's
 * own base, slots 1..19 are friends' bases registered via record-mixing. The
 * within-record field offsets are identical across RS and Emerald (Emerald adds a
 * `language` byte where RS keeps padding, but every following field stays put):
 *
 *   0x00 secretBaseId (u8)
 *   0x01 flags: toRegister:4, gender:1, battledOwnerToday:1, registryStatus:2
 *   0x02 trainerName[7]   (Gen-3 encoded)
 *   0x09 trainerId[4]
 *   0x0E numSecretBasesReceived (u16)
 *   0x10 numTimesEntered (u8)
 *   0x12 decorations[16]   0x22 decorationPositions[16]
 *   0x34 party: personality[6] u32, moves[24] u16, species[6] u16,
 *               heldItems[6] u16, levels[6] u8, EVs[6] u8   (total 0x6C)
 *
 * Pure C (no tonc) so it dual-compiles in tests/host_*. */

#define SB_COUNT      20
#define SB_RECORD     160
#define SB_PARTY      6
#define SB_DECOR      16

typedef struct {
  uint16_t species[SB_PARTY];        /* internal Gen-3 species id (0 = empty)  */
  uint8_t  level[SB_PARTY];
  uint16_t heldItem[SB_PARTY];
  uint16_t moves[SB_PARTY * 4];
  uint32_t personality[SB_PARTY];
  uint8_t  ev[SB_PARTY];
} SbParty;

typedef struct {
  int      slot;                     /* array index 0..19 (0 = own base)        */
  bool     own;                      /* slot == 0                               */
  uint8_t  id;                       /* secretBaseId                            */
  uint8_t  gender;                   /* 0 male, 1 female                        */
  uint8_t  registryStatus;
  bool     battledToday;
  char     trainerName[8];           /* decoded ASCII (<=7 + NUL)               */
  uint16_t trainerId;                /* low 16 bits of trainerId[]              */
  uint16_t numReceived;
  uint8_t  numEntered;
  int      decorCount;               /* non-zero decoration slots               */
  int      partyCount;               /* non-empty party species                 */
  SbParty  party;
} SbRecord;

/* A record is EMPTY when its id is 0 (the game's own test); the species do not count.
 * sb_list writes the slot numbers of the non-empty records into slots[] and returns
 * how many; 0 when base_off is 0 (FR/LG). sb_parse decodes one record; false (and
 * *out untouched) on an empty or impossible slot. */
int  sb_list(const uint8_t* sb1, uint32_t base_off, uint8_t slots[SB_COUNT]);
bool sb_parse(const uint8_t* sb1, uint32_t base_off, int slot, SbRecord* out);

/* The lowest slot holding the same id as `slot`: the record the door opens. Equal to
 * `slot` for the first one, and for an empty or impossible slot. */
int  sb_first_slot(const uint8_t* sb1, uint32_t base_off, int slot);

/* True if the 160-byte record at sb1+base_off+slot*160 is empty (no base). */
bool sb_slot_empty(const uint8_t* sb1, uint32_t base_off, int slot);

/* Remove team member `idx` and close the gap (entries idx+1..5 move down, entry 5 is
 * zeroed). False, with no byte changed, for an empty entry or when only one species is
 * left (the owner of a base with no team fights with a nameless "?"). */
bool sb_remove_mon(uint8_t* sb1, uint32_t base_off, int slot, int idx);

/* "Registered" = other people's bases cannot push this one out at a record mix. Slots
 * 1..19 only, at most SB_REG_MAX of them. Turning it on also sets the game's registry
 * flag; turning it off leaves the flag. */
#define SB_REG_MAX 10
enum { SB_REG_OK, SB_REG_FULL, SB_REG_NO };
int  sb_set_registered(uint8_t* sb1, uint32_t base_off, int slot, bool on);

/* Clear one base the way the game does: zero the record, name = 7 x 0xFF. Slot 0 keeps
 * its times-received count. The caller commits SB1. */
void sb_clear(uint8_t* sb1, uint32_t base_off, int slot);

/* Move your own base (slot 0) to the entrance `id`, whose map has region section `mapsec`.
 * Writes record 0's id, game variable 0x4026 (that section) and, unless both entrances open
 * the same room, zeroes the 32 decoration bytes (they are back in the bag). Nothing else.
 * False, with no byte changed, when slot 0 is empty, the id is 0 or opens no room, or any
 * record already has that id. The caller arms the landing (sb_landing, SB_GONE, BEFORE
 * this call) and commits SB1. */
bool sb_move_own(uint8_t* sb1, uint32_t base_off, uint8_t id, uint8_t mapsec);

/* Repair what PokeDNA 3.2.0 left after a Clear: every record with id 0 and a name of
 * seven 0x00 gets 0xFF. Returns how many records were repaired. */
int  sb_fix_names(uint8_t* sb1, uint32_t base_off);

/* ---- where Continue must put the player after an edit ----------------------------------
 * The game's Continue lays the saved window back over the map, so an edit around the
 * player stays hidden unless the continue warp forces a clean load. L = the pending warp
 * when one is armed, else the current location; "inside" = L is this base's room and the
 * game's current-base variable names this slot. Call BEFORE the edit.
 *   SB_EDITED: inside and nothing armed -> SB_LAND_SAME (*out = L), else NONE.
 *   SB_GONE (cleared or moved away): inside -> the save's own way out when it is one of
 *     the 13 entrance maps (SB_LAND_DOOR), else SB_LAND_STUCK; not inside, nothing armed,
 *     standing on an entrance map -> SB_LAND_SAME; else NONE.
 * An empty or impossible slot, or a game without bases, gives NONE. *out is written only
 * for SAME and DOOR. */
typedef enum { SB_GONE, SB_EDITED } SbWhat;
typedef enum { SB_LAND_NONE, SB_LAND_SAME, SB_LAND_DOOR, SB_LAND_STUCK } SbLand;
SbLand sb_landing(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int slot, SbWhat what, G3Warp* out);

/* The same "inside" test on its own; gives L's tile when true. */
bool sb_me_in(const uint8_t* sb1, const uint8_t* sb2, PkGame g, int slot, int* x, int* y);

/* A base draws its dolls and cushions (your own: also the PC) on load only while game variable
 * 0x4089 is 0; a save made inside a base holds 1. Zeroes it. For a stage that reloads the room
 * the player stands in (SB_LAND_SAME with SB_EDITED); RS/Emerald only. */
void sb_redraw_on_load(uint8_t* sb1, PkGame g);

/* True when sb1 holds what the image's slot already holds, so staging it would be an empty step (the
 * same owner look, keep turned on and off again). The registry flag counts as no change: keep sets it,
 * turning keep off leaves it. The caller then re-reads SaveBlock1. RS/Emerald only. */
bool sb_unchanged(const uint8_t* save, int slot, const uint8_t* sb1, PkGame g);

/* One secret-base party mon — the REDUCED format the record actually stores. A secret
 * base does NOT keep IVs, nickname, OT, friendship, met data, or per-stat EVs: the game
 * rebuilds the enemy mon from exactly these fields (nature/gender/ability all derive from
 * `personality`; the single `ev` byte is applied to every stat). Edit only what's here. */
typedef struct {
  uint16_t species;
  uint8_t  level;
  uint16_t heldItem;
  uint16_t moves[4];
  uint32_t personality;
  uint8_t  ev;
} SbPartyMon;

/* Write one party mon (idx 0..5) back into the 160-byte record for `slot`. The caller
 * commits SaveBlock1 (sections 1..4) via the verified-write path. */
void sb_write_mon(uint8_t* sb1, uint32_t base_off, int slot, int idx, const SbPartyMon* m);

/* Secret-base OWNER overworld sprite + battle trainer CLASS are DERIVED, not stored:
 *   class index 0..9 = gender*5 + (trainerId[0] % 5)   (5 male presets, then 5 female)
 * sb_owner_class returns that index for a record (-1 if the slot is empty/invalid).
 * sb_set_owner_class writes the gender bit (flags @0x01 bit4) and trainerId[0] (@0x09)
 * so the derived class becomes `cls` (0..9), changing trainerId[0] as little as possible.
 * NEVER call on slot 0 (your own base is regenerated from the trainer card). Caller
 * commits SB1. There are only these 10 presets — not a free choice of any NPC. */
int  sb_owner_class(const uint8_t* sb1, uint32_t base_off, int slot);
void sb_set_owner_class(uint8_t* sb1, uint32_t base_off, int slot, int cls);

#endif /* GEN3_SECRETBASE_H */

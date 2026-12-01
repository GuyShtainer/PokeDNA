#ifndef BANK_GBDROP_H
#define BANK_GBDROP_H
/* P8 4450 (D4=b): the Bank copy of a mon just dropped into a Game Boy save, when the Bank-side clear could not be
 * saved. The Game Boy copy is already committed, so finishing the move is the right end state: the entry hides the
 * slot (it reads empty and counts as occupied) and is retried silently, in RAM and as /PokeDNA/bank/gbdrop.pnd.
 * Host-linkable like bank_layout.c: <stdint.h>/<string.h> plus FatFs/savefile for the one card file; no tonc. */
#include <stdbool.h>
#include <stdint.h>

#define BGD_MAX       8
#define BGD_IDLEN     8                      /* PID + OTID, the same identity pdna_bank's deletion queue uses */
#define BGD_BOXES     16
#define BGD_SLOTS     30
#define BGD_REC_BYTES 80
#define BGD_FILE_MAX  (8 + BGD_MAX * 10 + 4)  /* magic, count, pad, entries, crc32 */
#define BGD_F_LOADED  1u                     /* gbdrop.pnd merged into the queue this session */
#define BGD_F_BUSY    2u                     /* the Bank-open sweep is running (no re-entry) */
#define BGD_F_PANELED 4u                     /* the one DUP panel was already shown */

typedef struct { uint8_t box, slot; uint8_t id[BGD_IDLEN]; } BgdEntry;
typedef struct { uint8_t n, flags, pad[2]; BgdEntry e[BGD_MAX]; } BgdQueue;   /* 84 B */
_Static_assert(sizeof(BgdEntry) == 10 && sizeof(BgdQueue) == 84, "the file body is the packed entries");

/* Queue an entry (a second entry for the same slot replaces the first). false: bad arguments or the queue is full. */
bool bgd_add(BgdQueue* q, int box, int slot, const uint8_t id[BGD_IDLEN]);
bool bgd_pending(const BgdQueue* q, int box, int slot);
/* Clear (memset 80 B) every slot of `box` whose first 8 bytes still equal the entry's id. Returns the count cleared. */
int  bgd_reclear(const BgdQueue* q, int box, uint8_t* recs);
/* Remove every entry of `box`; returns how many were removed. */
int  bgd_drop_box(BgdQueue* q, int box);

/* Codec: 'PGBD', count u8, 3 zero bytes, count x {box, slot, id[8]}, crc32 (LE) over everything before it. */
uint32_t bgd_encode(const BgdQueue* q, uint8_t out[BGD_FILE_MAX]);
/* A torn / foreign / wrong-size file reads as empty (returns 0 and adds nothing); else the number of entries added. */
int  bgd_decode(BgdQueue* q, const uint8_t* buf, uint32_t len);

/* Card side. persist: an empty queue unlinks the file (a missing file is fine), else a verified write. true = the card
 * now agrees with the queue. load: merge the file's entries into q; returns how many were added. */
bool bgd_persist(const BgdQueue* q, const char* path);
int  bgd_load(BgdQueue* q, const char* path);

#endif

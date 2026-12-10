/* B512-L2: read another Gen-3 save's records straight from its 4 KB sectors (pure C, no storage, no callbacks).
 * The caller owns every buffer. No validity logic here: records are RAW; the screen applies pk_record_key later.
 * Device order: footers (12 B at +0xFF4 of all 28 sectors) -> ss_footer -> ss_pick_slot -> read ids 1,2,3,5..13 of
 * that slot through ss_phys_of -> ss_section_ok each -> ss_party (id 1) / ss_pc_section + ss_pc_next (ids 5..13). */
#ifndef GEN3_SAVSCAN_H
#define GEN3_SAVSCAN_H
#include <stdint.h>
#include <stdbool.h>

typedef struct { uint16_t id; uint16_t sum; uint32_t counter; bool sig_ok; } SsFoot;

/* foot12 = the 12 bytes at sector offset 0xFF4. */
void ss_footer(const uint8_t foot12[12], SsFoot* out);

/* The slot gen3_parse would pick (0/1) from the 28 footers, or -1 (no signed slot). Same rule as gen3_parse_into:
 * counter of the first signed sector, newer wins (ties -> slot 0), then exactly-one-coherent wins. */
int ss_pick_slot(const SsFoot f[2][14]);

/* Physical index 0..13 of section id in one slot, -1 if absent. */
int ss_phys_of(const SsFoot f[14], int id);

/* Signature ok and checksum ok for ids 1-3, 5-12 (3968 B) and 13 (2000 B); ids 0, 4 and others: false (never read). */
bool ss_section_ok(const uint8_t* sector4096);

/* Fills rec[0..count-1] with pointers INTO sec1 (first 80 B = BoxPokemon, 100 B each); returns count, 0 if empty/bad. */
int ss_party(const uint8_t* sec1, const uint8_t* rec[6]);

/* PC cursor: sections 5..13 fed in order. */
typedef struct {
  uint8_t carry[80];     /* a record stitched across a section join, or the partial tail waiting for it */
  const uint8_t* data;   /* current 3968-byte section data (caller keeps it alive until the next ss_pc_section) */
  uint32_t pos;          /* next unread byte in data */
  uint16_t have;         /* bytes of a split record already in carry */
  uint16_t idx;          /* next record index, box*30 + slot, 0..420 */
  int16_t  sid;          /* last section accepted (4 = none yet) */
} SsPcCursor;

void ss_pc_begin(SsPcCursor* c);
/* False unless sid is the next expected (5, 6, ... 13). Invalidates a record previously returned from carry. */
bool ss_pc_section(SsPcCursor* c, int sid, const uint8_t* data3968);
/* Next whole 80-byte record (in data, or stitched in carry); *idx = its index. NULL when this section is used up
 * (the tail is saved for the next ss_pc_section) or after index 419. A carry record stays valid until the next
 * ss_pc_section call. */
const uint8_t* ss_pc_next(SsPcCursor* c, int* idx);

#endif

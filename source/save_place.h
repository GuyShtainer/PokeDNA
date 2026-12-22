/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SAVE_PLACE_H
#define SAVE_PLACE_H

/*
 * save_place -- the writer of the "second copy" save (B559). The rules are in save_second.h; this file does the card.
 * Order of a save (the caller): [build the Gen 3 shadow into img] -> sf_second_save -> backup -> sf_put_in_place
 * (SF_ERR_SIZE: use sf_write_verified instead). After a power cut: sf_second_check, then sf_second_repair only on
 * SF_SECOND_PROOF (or after a torn write); sf_second_restore only after the user said yes.
 */
#include <stdbool.h>
#include <stdint.h>

#include "savefile.h"

typedef enum { SF_SECOND_NONE = 0, SF_SECOND_COPY, SF_SECOND_PROOF } SfSecond;

/* Exactly len bytes at off; short = SF_ERR_READ. */
SfStatus sf_read_at(const char* path, uint32_t off, void* buf, uint32_t len);

/* Write the second copy of img and its record, read both back. .sav is only read. A copy of another trainer is kept
 * aside first. slot/shadow: the edited Gen 3 slot and whether img carries the shadow (ignored for Game Boy). */
SfStatus sf_second_save(const char* path, const uint8_t* img, uint32_t len, int slot, bool shadow);

/* Put img into .sav in place, in the recorded order, and read it all back. Needs the record sf_second_save wrote for
 * this very image, and a .sav of its own (no second name on its chain) at least len long: else SF_ERR_SIZE and nothing is written (the caller then
 * uses sf_write_verified). SF_ERR_TORN: a write was made and the card does not hold img. */
SfStatus sf_put_in_place(const char* path, const uint8_t* img, uint32_t len);

/* What the card offers for `path` (len = the .sav's size): no usable copy, a whole copy, or a whole copy AND proof
 * that the cut write was this one. A .sav that already equals the copy: SF_SECOND_NONE. */
SfSecond sf_second_check(const char* path, uint32_t len);

/* Only after SF_SECOND_PROOF or a torn write: finish the recorded order from the copy. Never writes copy or record.
 * SF_ERR_ALIAS: another name shares the .sav's chain, nothing was written; sf_second_restore can still write it. */
SfStatus sf_second_repair(const char* path);

/* Only after the user said yes: the copy into buf (<= cap), then into .sav. Cut short, .sav does not load (or loads
 * a whole older or the new save), never a mix; the copy and the record are not touched. */
SfStatus sf_second_restore(const char* path, uint8_t* buf, uint32_t cap);

/* Rename the copy to <..>.kept.sav (replacing an older one) and drop the record. No copy: SF_OK. */
SfStatus sf_second_keep(const char* path);
/* Remove the copy, the record and the kept copy. */
void sf_second_clear(const char* path);
/* Is a second copy on the card? Only "no such file" counts as no: after a card error it may still be there. */
bool sf_second_there(const char* path);

#endif /* SAVE_PLACE_H */

#ifndef ROM_TRAINER_H
#define ROM_TRAINER_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"
#include "rom_script.h"

/*
 * Trainer table + class names, read live out of the user's own ROM (MAP-LISTS-DESIGN 2.4).
 * Pure C: <stdint.h>/<string.h>, rom_map.h and rom_script.h only.
 *
 * gTrainers is 40-byte records (class at +1, name 12 bytes at +4, party size at +0x20,
 * party pointer at +0x24); the class names are 13-byte entries just before it.
 * The per-build address is RomVersion.trainers (rom_trainers_addr).
 */

#define ROM_TRAINER_REC   40
#define ROM_TRAINER_NAME  13   /* name[13]: up to 12 chars + NUL      */
#define ROM_TRAINER_CLASS 14   /* class out[14]: 13-byte entry + NUL  */

/* Shape check. Not cached: every call re-reads the table, so a caller that needs the verdict
 * more than once keeps it itself. True iff record 0 is the
 * empty trainer (party size 0, party pointer 0), records 1-16 have party size 1-6, a party
 * pointer inside the ROM and class < class count, and every class-name entry holds an
 * 0xFF within its 13 bytes. A false verdict means: show "Trainer 123", no class. */
bool rom_trainer_table_ok(const RomCtx* c);

/* Number of trainer records for this game (855 Emerald, 694 Ruby/Sapphire, 743 FRLG); 0 if unknown. */
int rom_trainer_count(const RomCtx* c);

/* Number of trainer classes (66 / 58 / 107); 0 if unknown. */
int rom_trainer_class_count(const RomCtx* c);

/* Reads trainer `id`: class byte and decoded name (first line, folded to ASCII). */
bool rom_trainer_read(const RomCtx* c, RomScriptWin* w, int id, uint8_t* cls, char name[ROM_TRAINER_NAME]);

/* Decoded class name for `cls`. */
bool rom_trainer_class_name(const RomCtx* c, RomScriptWin* w, int cls, char out[ROM_TRAINER_CLASS]);

#endif /* ROM_TRAINER_H */

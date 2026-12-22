#ifndef ROM_FTRAINER_H
#define ROM_FTRAINER_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_map.h"
#include "rom_script.h"

/*
 * Battle Frontier trainer names (Facility trainers 0-299), read out of the user's own Emerald ROM
 * (B561). Pure C: <stdint.h>/<string.h>, rom_map.h and rom_script.h only. 300 rows of 52 bytes:
 * class byte at +0, bytes 1-3 zero, the 8-byte name at +4, a pointer at +48. The address is
 * RomVersion.ftrainers (rom_ftrainers_addr); only Emerald revision 0 is pinned, there is no run-time search.
 */
#define ROM_FTRAINER_ROW    52
#define ROM_FTRAINER_COUNT  300
#define ROM_FTRAINER_NAME   8    /* name[8]: up to 7 chars + NUL */

/* Shape check of rows 0-15 and 299 (class <= 71, bytes 1-3 zero, an 0xFF inside the name,
 * the pointer at +48 inside the ROM). Not cached. False = show "Trainer #n". */
bool rom_ftrainer_table_ok(const RomCtx* c);

/* Name of row `id` (0-299), decoded to ASCII. */
bool rom_ftrainer_name(const RomCtx* c, RomScriptWin* w, int id, char name[ROM_FTRAINER_NAME]);

#endif /* ROM_FTRAINER_H */

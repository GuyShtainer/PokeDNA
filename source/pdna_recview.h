#ifndef PDNA_RECVIEW_H
#define PDNA_RECVIEW_H

#include <stdint.h>
#include <stdbool.h>
#include "gen3_mon.h"

/* Battle record "teams" page (B561): both teams of a recorded battle, one cursor over the
 * six lanes of either side, and the picked Pokemon's details below. Works on the 4 KiB
 * sector-31 blob (the live save's, or a loaded .rec file). No static data, no input loop:
 * the caller draws its own title/footer and feeds keys. */
typedef struct { uint8_t side, row; } RecTeamsCur;   /* side 0 = yours, 1 = opponent; row = index among the filled lanes */

/* "CHARMANDER 100", "EGG" or "BAD EGG": one team row's text. */
void recview_mon_label(const PkMon* m, uint8_t lvl, char out[24]);

/* Full page body (everything below the title line, above the footer). */
void recview_teams_draw(const uint8_t* sec4k, RecTeamsCur* cur);

/* One key (tonc KEY_* bits). D-pad moves the cursor and repaints only the old row, the new row
 * and the detail part. Returns true when the cursor moved. Other keys do nothing. */
bool recview_teams_key(const uint8_t* sec4k, RecTeamsCur* cur, uint16_t k);

#endif /* PDNA_RECVIEW_H */

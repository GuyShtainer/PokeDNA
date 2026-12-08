#ifndef PDNA_SCRATCH_H
#define PDNA_SCRATCH_H
/* P471 BFIX-B (F3): one 512-byte EWRAM scratch shared by two call-local users that are never live together:
 *   - pdna_parcel.c  pcl_read/pcl_write: the 137-byte file image (IP_FILE_MAX + 1), filled and consumed inside ONE call;
 *   - pdna_map.c     show_npc_dialog: the decoded NPC line, filled and consumed inside ONE call.
 * Neither keeps anything in it between calls, neither calls the other's module (pdna_map.c has no pcl_* / parcel
 * include; pdna_parcel.c has no map call), and the GBA is single-threaded with no IRQ user of it. Pinned by
 * tests/host_p471bfixb_sites_test.py. A third user must prove the same or take its own buffer. */
#include <stdint.h>
#define PDNA_SCRATCH_SZ 512
extern uint8_t g_pdna_scratch[PDNA_SCRATCH_SZ];
#endif

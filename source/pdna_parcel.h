#ifndef PDNA_PARCEL_H
#define PDNA_PARCEL_H
/* P471 H1: the item parcel file (/PokeDNA/xfer/items.pdp) read/write/append, shared by the Game Boy session (puts an entry)
 * and the Gen-3 session (H2 delivers it). Own 137-byte buffer: a Gen-3 session has no g_ed->sidecar. */
#include <stdint.h>
#include <stdbool.h>
#include "item_parcel.h"

/* 1 = *p filled (an absent file is an empty parcel); 0 = the file exists but is bad (parse/crc/insane entry): *bad set,
 * *p empty, the file kept; -1 = the read itself failed (nothing is known). */
int pcl_read(ItemParcel* p, bool* bad);
/* Verified write. bad_aside: rename the bad file to items.pdp.bad first (never deleted). An emptied parcel is a 0-entry file. */
bool pcl_write(const ItemParcel* p, bool bad_aside);
/* Is there room for one more entry? Unreadable = no. */
bool pcl_room(void);
/* Append *e (must pass ip_entry_ok) and write. */
bool pcl_append(const IpEntry* e);
/* Remove the LAST entry matching {item, dest} and write (the revert of an append). True when nothing of ours is in the file. */
bool pcl_remove_last(uint16_t item, uint8_t dest);
#endif

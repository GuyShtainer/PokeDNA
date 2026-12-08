#ifndef ITEM_PARCEL_H
#define ITEM_PARCEL_H
/* P471 B1: the item parcel file image (plan 4.H). Pure C, explicit little-endian.
 *   header (8): magic "PDIP" u32 (bytes 50 44 49 50), version u8 = 1, count u8,
 *               crc16 u16 = CRC-16/CCITT-FALSE over the count*8 entry bytes
 *   entry  (8): item u16, dest u8, game u8, epoch u32
 * At most IP_MAX entries; a full file is 136 bytes. */
#include <stdint.h>
#include <stdbool.h>

#define IP_MAX 16
#define IP_HEADER_BYTES 8
#define IP_ENTRY_BYTES 8
#define IP_FILE_MAX (IP_HEADER_BYTES + IP_MAX * IP_ENTRY_BYTES)
#define IP_MAGIC 0x50494450u   /* "PDIP" little-endian */
#define IP_VERSION 1

typedef struct { uint16_t item; uint8_t dest, game; uint32_t epoch; } IpEntry;
typedef struct { uint8_t count; IpEntry e[IP_MAX]; } ItemParcel;

/* false on bad magic / version / count / crc / length; *out is untouched on false. */
bool ip_parse(const uint8_t* buf, uint32_t len, ItemParcel* out);
bool ip_append(ItemParcel* p, const IpEntry* e);        /* false when already IP_MAX entries */
bool ip_remove(ItemParcel* p, int idx);                 /* keeps order; false when idx is out of range */
uint32_t ip_serialize(const ItemParcel* p, uint8_t out[IP_FILE_MAX]);   /* returns the byte length */
/* P471 H1: an entry is sane when it names an item (!= 0) and EXACTLY ONE of ITEMDST_G3BAG | ITEMDST_G3PC | ITEMDST_G3PCMON.
 * ip_parse does not validate fields; the parcel reader runs this on every entry (any miss = a bad file). */
bool ip_entry_ok(const IpEntry* e);
#endif

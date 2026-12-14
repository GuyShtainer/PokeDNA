#ifndef OBJ_ROLE_H
#define OBJ_ROLE_H

#include <stdint.h>
#include <stdbool.h>
#include "rom_maplist.h"

/*
 * B513-N: a short role name for a map-list person ("Teacher", "Fisher", "Kecleon", "Item ball").
 * Pure C: <stdint.h>/<stdbool.h>/<string.h> plus rom_maplist.h's MlMap/MlRow types. Tables only, no ROM access.
 * `table` is an OG_T_* of obj_group.h. All returned strings are static, title case, <= 12 chars; NULL = no role known.
 */

/* The role of one graphics id (Gen 3) or sprite id in the compact id space of obj_group.c (Gen 1/2). NULL when the id is
 * past the table or has no role. */
const char* or_role(int table, unsigned gfx);

/* The story name of one object (a gift / daily giver), keyed (table, map group, map number, object index); NULL if none. */
const char* or_named(int table, uint8_t group, uint8_t num, uint8_t idx);

/* Gen 1/2 People row: bit 8 of r->id set = the row keeps its sprite (id = 0x100 | sprite byte). Tries the override for
 * (m, r->idx), then the role of the sprite. false = the caller prints "Person N". m may be NULL. */
bool or_gb_person_name(int table, const MlMap* m, const MlRow* r, char* dst, int cap);

/* Test hooks: sizeof of every const table here, and the word count of the pool. */
unsigned or_table_bytes(void);
unsigned or_over_count(void);   /* the override rows (host pin) */
unsigned or_word_count(void);
/* The n-th pool word (1-based); NULL past the end. */
const char* or_word(unsigned n);

#endif /* OBJ_ROLE_H */

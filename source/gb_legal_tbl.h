#ifndef GB_LEGAL_TBL_INCLUDED
#define GB_LEGAL_TBL_INCLUDED

#include <stdint.h>
#include <stdbool.h>

/*
 * Fact tables for the Game Boy legitimacy check (B562, S1): what a species can learn,
 * its lowest level, its earlier stage, whether it can breed, which catch-rate bytes are
 * fine, and the in-game trades. The DATA is not in the tree: tools/gen_gb_legal.py emits
 * it (numbers only, all four games merged) into the GIT-IGNORED source/gb_legal_gen.c.
 * source/gb_legal_fallback.c is the COMMITTED weak default, so a clone that never ran the
 * generator still links and gbl_have() says false (the checker then reports "cannot
 * tell", never LEGAL).
 *
 * PURE C: <stdint.h>/<stdbool.h> only. dex 0 or > 251 is a normal input: every function
 * answers like the fallback and reads nothing out of bounds.
 */

/* Is the generated table linked at all? fallback: false */
bool     gbl_have(void);
/* Can the species, or an earlier stage of its line, learn `move` in any of the games?
 * fallback: true */
bool     gbl_can_learn(uint16_t dex, uint8_t move);
/* Lowest level the species was found at, 0 = not checked. fallback: 0 */
uint8_t  gbl_floor(uint16_t dex);
/* Species it evolves from, 0 = none. fallback: 0 */
uint16_t gbl_prevo(uint16_t dex);
/* Can the line breed? fallback: true */
bool     gbl_can_breed(uint16_t dex);
/* Rule R9 whole: is the Gen-1 catch-rate byte 0, a rate of the line, or a real item id?
 * fallback: true */
bool     gbl_catch_ok(uint16_t dex, uint8_t byte);
/* Rule T whole: first OT byte 0x5D and the line holds a Gen-1 trade species, or
 * (line, DVs, OT id) equals a Gen-2 in-game trade. fallback: false */
bool     gbl_is_trade(uint16_t dex, uint8_t ot0, uint16_t dvs, uint16_t otid);

#endif

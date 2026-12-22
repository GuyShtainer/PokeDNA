/* gb_legal_fallback.c -- weak defaults so a clone that never ran tools/gen_gb_legal.py
 * still LINKS (B562). Same mechanism as gb1_base_fallback.c: the generated, git-ignored
 * source/gb_legal_gen.c's strong definitions win when present. Without them the checker
 * has no facts: gbl_have() is false and every answer is the one that accuses nobody.
 * Committed (tracked): this is the fallback itself, not the generator's output. */
#include "gb_legal_tbl.h"

__attribute__((weak)) bool gbl_have(void) { return false; }
__attribute__((weak)) bool gbl_can_learn(uint16_t dex, uint8_t move) { (void)dex; (void)move; return true; }
__attribute__((weak)) uint8_t gbl_floor(uint16_t dex) { (void)dex; return 0; }
__attribute__((weak)) uint16_t gbl_prevo(uint16_t dex) { (void)dex; return 0; }
__attribute__((weak)) bool gbl_can_breed(uint16_t dex) { (void)dex; return true; }
__attribute__((weak)) bool gbl_catch_ok(uint16_t dex, uint8_t byte) { (void)dex; (void)byte; return true; }
__attribute__((weak)) bool gbl_is_trade(uint16_t dex, uint8_t ot0, uint16_t dvs, uint16_t otid) {
  (void)dex; (void)ot0; (void)dvs; (void)otid; return false;
}

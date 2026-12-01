/* source/box_resume.c -- P452-A "the box hub keeps its state": every keep/skip decision, pinned.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_p452a_test.c source/box_resume.c -o /tmp/hp452a && /tmp/hp452a
 *
 * Each invalidation path is one named pin. tools/p452a_mutants.sh removes the guard of ONE path at a
 * time (sed on a scratch copy of box_resume.c) and shows the matching pin go RED; with the guard in
 * place every pin is GREEN. */
#include <stdio.h>
#include <string.h>
#include "box_resume.h"

static int fails = 0, checks = 0;
#define PIN(name, cond) do { checks++; if (!(cond)) { fails++; printf("FAIL pin %s (line %d)\n", name, __LINE__); } } while (0)

static BoxResume good(void) {
  BoxResume r; memset(&r, 0, sizeof r);
  r.valid = 1; r.epoch = 7; r.gen = 40; r.gen_known = 1; r.sum = 0xABCD1234u; r.cmask = 0x0000000Au;
  return r;
}

int main(void) {
  BoxResume r = good();
  PIN("sizeof BoxResume <= 24", sizeof(BoxResume) <= 24);

  /* exit: a settled frame-0 snapshot is valid ... */
  PIN("exit valid when settled", bres_exit_valid(0, 0, 0, 0, 0) == 1);
  /* ... and each way of not being settled voids it */
  PIN("exit frame==1 (uncached slot left on frame 1)", bres_exit_valid(1, 0, 0, 0, 0) == 0);
  PIN("exit s_pend==1 (odd half owed)", bres_exit_valid(0, 1, 0, 0, 0) == 0);
  PIN("exit slot covered (strip/chunk borrowed tiles)", bres_exit_valid(0, 0, 0, 1, 0) == 0);
  PIN("exit chunk on", bres_exit_valid(0, 0, 1, 0, 0) == 0);
  PIN("exit unverified tick swap wrote VRAM", bres_exit_valid(0, 0, 0, 0, 1) == 0);

  /* enter: keep only if valid and the ROM-art epoch is unmoved */
  PIN("enter keeps a valid same-epoch snapshot", bres_enter_keep(&r, 7) == 1);
  PIN("enter drops on g_rom_epoch bump (era / register / ROM-art-off / R-S chrome-only reopen)", bres_enter_keep(&r, 8) == 0);
  r.valid = 0;
  PIN("enter drops an invalid snapshot", bres_enter_keep(&r, 7) == 0);
  PIN("enter NULL", bres_enter_keep(0, 7) == 0);
  r = good();

  /* first load: the VRAM must still hash to the exit value */
  PIN("first load allowed on matching VRAM", bres_first_load_allow(&r, 7, 0xABCD1234u) == 1);
  PIN("first load refused on a flipped VRAM byte", bres_first_load_allow(&r, 7, 0xABCD1235u) == 0);
  PIN("first load refused after epoch bump", bres_first_load_allow(&r, 8, 0xABCD1234u) == 0);
  { uint32_t v[8] = {1,2,3,4,5,6,7,8}; uint32_t a = bres_sum(v, 8); v[3] ^= 0x100; PIN("sum sees one flipped bit", bres_sum(v, 8) != a); }

  /* gen rule: ours iff stored + 1 == gen after our own acquire */
  PIN("gen ok: only our own acquire in between", bres_gen_ok(1, 40, 41) == 1);
  PIN("gen bumped by a foreign borrower -> not ours", bres_gen_ok(1, 40, 42) == 0);
  PIN("gen unknown (no borrow last visit)", bres_gen_ok(0, 40, 41) == 0);
  PIN("gen wraps", bres_gen_ok(1, 65535, 0) == 1);

  /* per-slot skip: species / form / egg identity */
  PIN("slot skip: same species+form", bres_slot_skip(1, 25, 0, 0, 25, 0, 0) == 1);
  PIN("slot changed species -> upload", bres_slot_skip(1, 25, 0, 0, 26, 0, 0) == 0);
  PIN("slot changed form -> upload", bres_slot_skip(1, 201, 3, 0, 201, 4, 0) == 0);
  PIN("slot mon->egg -> upload", bres_slot_skip(1, 25, 0, 0, 25, 0, 1) == 0);
  PIN("slot egg->mon -> upload", bres_slot_skip(1, 25, 0, 1, 25, 0, 0) == 0);
  PIN("slot egg->egg keeps (same icon)", bres_slot_skip(1, 25, 0, 1, 99, 0, 1) == 1);
  PIN("slot was empty -> upload", bres_slot_skip(0, 0, 0, 0, 25, 0, 0) == 0);
  PIN("slot now empty -> never a skip (empty path hides it)", bres_slot_skip(1, 25, 0, 0, 0, 0, 0) == 0);

  /* a skipped slot whose pose cache was lost */
  PIN("lost cache, cheap source", bres_skip_cheap(1, 0) == 1);
    PIN("pose_ok 0 (no cheap pose) -> cheap 0, icon still kept", bres_skip_cheap(0, 0) == 0 && bres_skip_cheap(0, 1) == 0);
  PIN("cached source + lost cache -> full planned path (-1)", bres_skip_cheap(1, 1) == -1);

  /* A2 wallpaper cache key */
  { WpCacheHdr h; memset(&h, 0, sizeof h); h.magic = BRES_WP_MAGIC; h.epoch = 7; h.wp = 5; h.fnv = 99;
    PIN("wp hit", bres_wp_hit(&h, 7, 5, 1, 99) == 1);
    PIN("wp miss: wallpaper changed in-box", bres_wp_hit(&h, 7, 6, 1, 99) == 0);
    PIN("wp miss: epoch bumped", bres_wp_hit(&h, 8, 5, 1, 99) == 0);
    PIN("wp miss: borrow not trusted (foreign borrower)", bres_wp_hit(&h, 7, 5, 0, 99) == 0);
    PIN("wp miss: payload corrupted", bres_wp_hit(&h, 7, 5, 1, 100) == 0);
    h.magic = 0;
    PIN("wp miss: never written", bres_wp_hit(&h, 7, 5, 1, 99) == 0); }

  printf("p452a: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}

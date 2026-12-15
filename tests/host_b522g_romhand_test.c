/* B522-G host test: the glove pin table (Emerald/FireRed/LeafGreen unchanged + the two
 * Ruby/Sapphire rows), the per-pin anchor API, and the revision gate -- all on a
 * SYNTHETIC ROM image (no retail bytes anywhere), so it runs on any machine.
 *
 *   cc -std=c11 -O2 -I source -DPDNA_HAND_ART_COMPILED=0 \
 *      tests/host_b522g_romhand_test.c source/rom_hand.c source/rom_map.c -o /tmp/b522g && /tmp/b522g
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "rom_map.h"
#include "rom_hand.h"

static int fails = 0, checks = 0;
static void chk(const char* what, int cond) {
  checks++;
  if (!cond) { printf("FAIL %s\n", what); fails++; }
}

#define IMG_SIZE 0x01000000u
static uint8_t* g_img;

static bool img_read(void* ctx, uint32_t off, void* dst, uint32_t len) {
  (void)ctx;
  if (off > IMG_SIZE || len > IMG_SIZE - off) return false;
  memcpy(dst, g_img + off, len);
  return true;
}

typedef struct { const char* code; uint8_t rev; uint32_t sheet, pal; } Pin;
static const Pin k_expect[] = {
  { "BPEE", 0, 0x0857B118, 0x085724D4 },
  { "BPRE", 1, 0x083D2C5C, 0x083CE860 },
  { "BPGE", 0, 0x083D2A28, 0x083CE62C },
  { "AXVE", 2, 0x083BB364, 0x083BB324 },
  { "AXPE", 1, 0x083BB3C0, 0x083BB380 },
};
#define NEXP ((int)(sizeof k_expect / sizeof k_expect[0]))

/* Lay a glove-shaped synthetic sheet (centre pixel set, corners clear) + a palette
 * with bit 15 clear at the pin's addresses. */
static void lay(const Pin* p) {
  memset(g_img, 0, IMG_SIZE);
  uint8_t* s = g_img + (p->sheet - ROM_BASE);
  /* pixel (16,16): tile (2,2) = tile 10, row 0, x=16&7=0 -> low nibble of byte 0 */
  s[(2 * 4 + 2) * 32 + 0] = 0x03;
  uint8_t* q = g_img + (p->pal - ROM_BASE);
  for (int i = 0; i < 16; i++) { q[i * 2] = (uint8_t)(i * 3); q[i * 2 + 1] = 0x10; }
}

static void ctx_for(RomCtx* rc, const char* code, uint8_t rev) {
  memset(rc, 0, sizeof *rc);
  rc->read = img_read; rc->size = IMG_SIZE;
  memcpy(rc->code, code, 4); rc->code[4] = 0; rc->version = rev;
}

int main(void) {
  g_img = (uint8_t*)calloc(1, IMG_SIZE);
  if (!g_img) { puts("no memory"); return 1; }
  static const int want[4][2] = { {7,4}, {8,5}, {4,6}, {7,7} };

  for (int i = 0; i < NEXP; i++) {
    const Pin* p = &k_expect[i];
    char w[96];
    lay(p);
    RomCtx rc; RomHand rh;
    ctx_for(&rc, p->code, p->rev);
    snprintf(w, sizeof w, "%s rev%u opens on its pinned layout", p->code, p->rev);
    chk(w, rom_hand_open(&rh, &rc) == 1);
    snprintf(w, sizeof w, "%s sheet address", p->code);
    chk(w, rh.sheet == p->sheet);
    snprintf(w, sizeof w, "%s palette address", p->code);
    chk(w, rh.pal == p->pal);
    for (int f = 0; f < 4; f++) {
      int dx = -1, dy = -1;
      rom_hand_anchor(&rh, f, &dx, &dy);
      snprintf(w, sizeof w, "%s anchor frame %d == (%d,%d)", p->code, f, want[f][0], want[f][1]);
      chk(w, dx == want[f][0] && dy == want[f][1]);
    }
    /* the revision gate: same layout, wrong revision (and wrong code) must reject */
    for (int rev = 0; rev < 4; rev++) {
      if (rev == p->rev) continue;
      /* another pin may legitimately own this (code, rev): skip those */
      int owned = 0;
      for (int j = 0; j < NEXP; j++)
        if (!memcmp(k_expect[j].code, p->code, 4) && k_expect[j].rev == rev) owned = 1;
      if (owned) continue;
      ctx_for(&rc, p->code, (uint8_t)rev);
      snprintf(w, sizeof w, "%s wrong rev %d rejected", p->code, rev);
      chk(w, rom_hand_open(&rh, &rc) == 0);
    }
    ctx_for(&rc, "ZZZZ", p->rev);
    chk("unknown code rejected", rom_hand_open(&rh, &rc) == 0);
  }

  /* unopened handle -> zero anchors, NULL out pointers tolerated */
  {
    RomHand rh; memset(&rh, 0, sizeof rh);
    int dx = 9, dy = 9;
    rom_hand_anchor(&rh, 0, &dx, &dy);
    chk("unopened handle anchors are 0,0", dx == 0 && dy == 0);
    rom_hand_anchor(0, 0, 0, 0);
    chk("NULL handle and NULL outs do not crash", 1);
  }
  /* a failed content check (blank sheet) must fail closed even on a pinned rev */
  {
    lay(&k_expect[3]);
    memset(g_img + (k_expect[3].sheet - ROM_BASE), 0, 512);
    RomCtx rc; RomHand rh; ctx_for(&rc, "AXVE", 2);
    chk("AXVE rev2 with a blank sheet fails closed", rom_hand_open(&rh, &rc) == 0);
  }

  printf("b522g rom_hand test: %d checks, %d failure(s)\n", checks, fails);
  free(g_img);
  return fails ? 1 : 0;
}

/* Host test for P472-M2-A steps 2+3: the Gen-1 hidden-object tables (rgm1x_hidden) and the trainer objects'
 * own beaten-flag locator (rgm1x_trainer_flag), both found BY SHAPE in the user's real Red.gb / Yellow.gb. A
 * missing ROM SKIPs. ORACLE: an independent Python re-derivation that reads the same tables through the
 * pokered / pokeyellow symbol files (not through the shape patterns) -- per-map item/coin counts, the item-id
 * checksum, the table offsets, and the trainer flag numbers (count, sum, distinct, the maps that fall back).
 * RUN_HOST_TESTS: no argv
 *   cc -std=c11 -Wall -Wextra -I source tests/host_rgm1hidden_test.c source/gb_shapescan.c source/rom_gbmap.c -o /tmp/hrgm1h && /tmp/hrgm1h
 */
#include "pdna_paths.h"
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include "rom_gbmap.h"

#define ROMS PDNA_ROMS "/gb"

static int g_fail = 0, g_check = 0, g_ran = 0;
static void chk(const char* who, const char* what, int cond) {
  g_check++;
  if (!cond) { printf("  !! FAIL [%s] %s\n", who, what); g_fail++; }
}

typedef struct { uint8_t* buf; uint32_t len; } Mem;
static bool rd_mem(void* ctx, uint32_t off, void* dst, uint32_t len) {
  Mem* m = (Mem*)ctx;
  if (off >= m->len || len > m->len - off) return false;
  memcpy(dst, m->buf + off, len);
  return true;
}
static Mem load_file(const char* path) {
  Mem m = { 0, 0 };
  FILE* f = fopen(path, "rb");
  if (!f) return m;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  m.buf = (uint8_t*)malloc((size_t)n);
  if (m.buf && fread(m.buf, 1, (size_t)n, f) == (size_t)n) m.len = (uint32_t)n; else { free(m.buf); m.buf = 0; }
  fclose(f);
  return m;
}

typedef struct { uint8_t map, items, coins; } PerMap;
typedef struct {
  const char* file; uint16_t nmaps, wevent;
  uint32_t hev_off, hev_ptr_off, hitem_off, hcoin_off, hitem_fn, hcoin_fn;
  uint32_t n_items, n_coins, item_sum;
  uint32_t trainers, located, flag_sum, distinct, silph_rocket;   /* trainers = objects on the maps that parse (the dummy ids are skipped) */
  const PerMap* per; uint32_t nper;
} Want;

static const PerMap RED_PER[] = {
  {1,1,0},{3,1,0},{5,1,0},{6,1,0},{15,1,0},{20,1,0},{21,2,0},{22,1,0},{23,1,0},{24,2,0},{28,5,0},{34,3,0},{36,2,0},
  {51,2,0},{61,2,0},{83,2,0},{100,1,0},{104,1,0},{111,1,0},{119,2,0},{121,2,0},{135,0,12},{146,1,0},{156,1,0},
  {160,1,0},{161,1,0},{162,1,0},{165,1,0},{176,1,0},{194,2,0},{199,1,0},{201,1,0},{202,1,0},{210,1,0},{215,1,0},
  {216,1,0},{219,1,0},{227,1,0},{228,1,0},{233,1,0} };
static const PerMap YEL_PER[] = {
  {1,1,0},{3,1,0},{5,1,0},{6,1,0},{15,1,0},{20,1,0},{21,2,0},{22,1,0},{23,1,0},{24,2,0},{28,5,0},{34,3,0},{36,2,0},
  {51,2,0},{61,2,0},{83,2,0},{100,1,0},{104,1,0},{111,1,0},{119,2,0},{121,2,0},{135,0,12},{146,1,0},{156,1,0},
  {160,1,0},{161,1,0},{162,1,0},{165,1,0},{176,1,0},{194,2,0},{199,1,0},{201,1,0},{202,1,0},{210,1,0},{215,1,0},
  {216,1,0},{219,1,0},{226,1,0},{227,1,0},{228,1,0},{233,1,0} };
#define N(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))

static const Want WANT[] = {
  { "Red.gb", 248, 0xD747, 0x46A40, 0x46A96, 0x766B8, 0x76822, 0x76688, 0x76799, 54, 12, 12497,
    346, 322, 399949, 322, 1924, RED_PER, N(RED_PER) },
  { "Yellow.gb", 249, 0xD746, 0xF268D, 0, 0x75FAA, 0x7611E, 0x75F74, 0x7608E, 55, 12, 13070,
    341, 317, 395167, 317, 1925, YEL_PER, N(YEL_PER) },
};

static uint8_t g_scratch[ROM_GBMAP_SCRATCH_MIN];

static bool open_all(const Mem* m, RomGbMap1* g, RomGbMap1X* x) {
  if (!rgm1_open(g, rd_mem, (void*)m, m->len, g_scratch, sizeof g_scratch)) return false;
  return rgm1x_open(x, g, g_scratch, sizeof g_scratch);
}

static void test_game(const Want* w) {
  char path[512]; snprintf(path, sizeof path, "%s/%s", ROMS, w->file);
  Mem m = load_file(path);
  if (!m.buf) { printf("SKIP (no %s)\n", path); return; }
  g_ran++;
  const char* who = w->file;
  RomGbMap1 g; RomGbMap1X x;
  chk(who, "opens", open_all(&m, &g, &x));
  chk(who, "older tables still ok", x.ok == 1);
  chk(who, "hid_ok", x.hid_ok == 1);
  chk(who, "wevent", x.wevent == w->wevent);
  chk(who, "hev_off", x.hev_off == w->hev_off);
  chk(who, "hev_ptr_off", x.hev_ptr_off == w->hev_ptr_off);
  chk(who, "hitem_off", x.hitem_off == w->hitem_off);
  chk(who, "hcoin_off", x.hcoin_off == w->hcoin_off);
  chk(who, "hitem_fn", x.hitem_fn == w->hitem_fn);
  chk(who, "hcoin_fn", x.hcoin_fn == w->hcoin_fn);

  /* every map id: counts equal the oracle's per-map table (absent = 0,0) */
  uint32_t ni = 0, nc = 0, isum = 0, bad = 0;
  uint8_t seen_i[ROM_GBMAP1_HIDDEN_ITEMS_MAX], seen_c[ROM_GBMAP1_HIDDEN_COINS_MAX];
  memset(seen_i, 0, sizeof seen_i); memset(seen_c, 0, sizeof seen_c);
  for (uint32_t id = 0; id < 256; id++) {
    GbMap1Hidden hd[24]; uint8_t n = 99;
    bool ok = rgm1x_hidden(&x, (uint8_t)id, hd, 24, &n);
    uint32_t wi = 0, wc = 0;
    for (uint32_t k = 0; k < w->nper; k++) if (w->per[k].map == id) { wi = w->per[k].items; wc = w->per[k].coins; }
    uint32_t gi = 0, gc = 0;
    if (!ok) { bad++; continue; }
    for (uint32_t k = 0; k < n; k++) {
      if (hd[k].region == GBMAP1_HREG_ITEM) {
        gi++; isum += (uint32_t)hd[k].item + (uint32_t)hd[k].bit * 7u;
        if (hd[k].bit < sizeof seen_i) seen_i[hd[k].bit]++; else bad++;
      } else if (hd[k].region == GBMAP1_HREG_COIN) {
        gc++;
        if (hd[k].bit < sizeof seen_c) seen_c[hd[k].bit]++; else bad++;
        chk(who, "coin item is 0", hd[k].item == 0);
      } else bad++;
    }
    if (gi != wi || gc != wc) { printf("  map %u: got %u/%u want %u/%u\n", (unsigned)id, (unsigned)gi, (unsigned)gc, (unsigned)wi, (unsigned)wc); bad++; }
    ni += gi; nc += gc;
  }
  chk(who, "no map failed, every count matches the oracle", bad == 0);
  chk(who, "total hidden items", ni == w->n_items);
  chk(who, "total hidden coins", nc == w->n_coins);
  chk(who, "item id + bit checksum", isum == w->item_sum);
  uint32_t dup = 0, cover_i = 0, cover_c = 0;
  for (uint32_t b = 0; b < sizeof seen_i; b++) { if (seen_i[b] > 1) dup++; if (seen_i[b]) cover_i++; }
  for (uint32_t b = 0; b < sizeof seen_c; b++) { if (seen_c[b] > 1) dup++; if (seen_c[b]) cover_c++; }
  chk(who, "every coordinate-table bit used exactly once", dup == 0 && cover_i == w->n_items && cover_c == w->n_coins);

  /* cap behaviour: Celadon/Game Corner 12 coins; Route 25-ish map 28 has 5 items (Red+Yellow: map 28) */
  {
    GbMap1Hidden hd[2]; uint8_t n = 0;
    chk(who, "cap too small: false, true count reported", !rgm1x_hidden(&x, 28, hd, 2, &n) && n == 5);
    chk(who, "cap 0 counts", !rgm1x_hidden(&x, 28, hd, 0, &n) && n == 5);
    chk(who, "cap exact", rgm1x_hidden(&x, 28, hd, 5, &n) && n == 5);
    chk(who, "map without a list: true, 0", rgm1x_hidden(&x, 0, hd, 2, &n) && n == 0);
    chk(who, "map 255: true, 0", rgm1x_hidden(&x, 255, hd, 2, &n) && n == 0);
    chk(who, "null n", !rgm1x_hidden(&x, 28, hd, 2, NULL));
  }

  /* trainers: every real-parsing map's trainer objects */
  uint32_t tot = 0, loc = 0, fsum = 0, nmap_fallback = 0;
  uint8_t used[320]; memset(used, 0, sizeof used);
  uint32_t distinct = 0;
  for (uint32_t id = 0; id < w->nmaps; id++) {
    GbMap1Header hdr; GbMap1Objects ob;
    if (!rgm1_header(&g, (uint8_t)id, &hdr) || !rgm1_objects(&g, &hdr, &ob)) continue;
    uint32_t before = loc, here = 0;
    for (uint32_t k = 0; k < ob.nobjs; k++) {
      if (ob.obj[k].kind != GBMAP1_OBJ_TRAINER) continue;
      tot++; here++;
      uint16_t f = 0xFFFF;
      if (rgm1x_trainer_flag(&x, &hdr, (uint8_t)(ob.obj[k].raw[5] & 0x3F), &f)) {
        loc++; fsum += f;
        if (f >= ROM_GBMAP1_EVENT_BITS) chk(who, "flag below 2560", 0);
        else if (!used[f >> 3] || !(used[f >> 3] & (1u << (f & 7)))) { used[f >> 3] |= (uint8_t)(1u << (f & 7)); distinct++; }
      }
    }
    if (here && loc - before < here) nmap_fallback++;
  }
  printf("  [%s] trainers %u located %u flagsum %u distinct %u fallback maps %u\n", who, (unsigned)tot, (unsigned)loc, (unsigned)fsum, (unsigned)distinct, (unsigned)nmap_fallback);
  chk(who, "trainer objects", tot == w->trainers);
  chk(who, "trainer flags located", loc == w->located);
  chk(who, "trainer flag sum", fsum == w->flag_sum);
  chk(who, "trainer flags distinct", distinct == w->distinct);
  {
    /* Silph Co 11F (map 235): Giovanni's text_far must not read Rocket 1's header (the old 45-byte scan did) */
    GbMap1Header h235; GbMap1Objects o235; uint32_t nloc = 0, nunk = 0, own = 0;
    chk(who, "map 235 parses", rgm1_header(&g, 235, &h235) && rgm1_objects(&g, &h235, &o235));
    for (uint32_t k = 0; k < o235.nobjs; k++) {
      uint16_t f = 0;
      if (o235.obj[k].kind != GBMAP1_OBJ_TRAINER) continue;
      if (rgm1x_trainer_flag(&x, &h235, (uint8_t)(o235.obj[k].raw[5] & 0x3F), &f)) { nloc++; if (f == w->silph_rocket) own++; }
      else nunk++;
    }
    chk(who, "Silph 11F: Giovanni unlocated, Rocket 1 keeps its own flag once", nunk == 1 && own == 1 && nloc >= 1);
  }
  {
    uint16_t f = 0;
    chk(who, "text id 0 refused", !rgm1x_trainer_flag(&x, &(GbMap1Header){0}, 0, &f));
    GbMap1Header h0; rgm1_header(&g, 0, &h0);
    chk(who, "null flag refused", !rgm1x_trainer_flag(&x, &h0, 1, NULL));
  }

  /* fail-closed: break one shape byte at a time -> hid_ok drops, the older readers stay up */
  {
    uint8_t* orig = (uint8_t*)malloc(m.len);
    memcpy(orig, m.buf, m.len);
    /* the item routine's `call` opcode (a fixed shape byte, not a wildcard), the coin routine's first byte, none */
    uint32_t spots[3] = { x.hitem_fn + 3u, x.hcoin_fn, 0 };
    for (int s = 0; s < 3; s++) {
      memcpy(m.buf, orig, m.len);
      if (s < 2) m.buf[spots[s]] ^= 0x01;
      RomGbMap1 g2; RomGbMap1X x2;
      bool ok = open_all(&m, &g2, &x2);
      if (s < 2) chk(who, "a broken hidden shape claims nothing", ok && x2.ok && !x2.hid_ok);
      else chk(who, "unmutated control still locates", ok && x2.hid_ok);
    }
    /* a forged second copy of the map-list head makes the pattern ambiguous */
    memcpy(m.buf, orig, m.len);
    {
      RomGbMap1 g3; RomGbMap1X x3;
      uint32_t head = 0;                      /* find the head: the A/B pattern's own start sits in bank hev_bank, a few hundred B before the list */
      for (uint32_t i = 0; i + 8 < m.len && !head; i++)
        if (x.hev_ptr_off ? (orig[i] == 0x21 && orig[i + 3] == 0x2A && orig[i + 4] == 0x47 && orig[i + 5] == 0xFE && orig[i + 6] == 0xFF)
                          : (orig[i] == 0x21 && orig[i + 3] == 0x11 && orig[i + 4] == 0x03 && orig[i + 5] == 0x00 && orig[i + 6] == 0xFA)) head = i;
      chk(who, "pattern head found for the forgery", head != 0);
      uint32_t plen = x.hev_ptr_off ? 26u : 18u;
      uint32_t dst = 0x3F000u;                 /* an unused tail of bank 15 */
      uint32_t k = dst;
      while (k + plen < m.len && 1) { int z = 1; for (uint32_t j = 0; j < plen; j++) if (orig[k + j] != 0xFF && orig[k + j] != 0) { z = 0; break; } if (z) break; k += 16; }
      memcpy(m.buf + k, orig + head, plen);
      bool ok = open_all(&m, &g3, &x3);
      chk(who, "a second copy of the map-list shape: no claim, older readers stay up", ok && x3.ok && !x3.hid_ok);
    }
    memcpy(m.buf, orig, m.len);
    /* an item event whose coordinates are not in the coordinate table is skipped (needs the table's own 0xFF end) */
    {
      uint8_t e[3]; uint32_t at = 0, i = 0;
      for (; i < ROM_GBMAP1_HIDDEN_ITEMS_MAX; i++) { memcpy(e, orig + x.hitem_off + i * 3u, 3); if (e[0] == 28) break; }
      uint8_t bank = (uint8_t)(x.hitem_fn / 0x4000u), lo = (uint8_t)(x.hitem_fn & 0xFFu), hi = (uint8_t)(0x40u + ((x.hitem_fn % 0x4000u) >> 8));
      for (uint32_t k = x.hev_bank * 0x4000u; k + 6 < (x.hev_bank + 1u) * 0x4000u && !at; k++)
        if (orig[k] == e[1] && orig[k + 1] == e[2] && orig[k + 3] == bank && orig[k + 4] == lo && orig[k + 5] == hi) at = k;
      chk(who, "found map 28's first item event", at != 0);
      m.buf[at] ^= 0x40;                                   /* y -> not in the table */
      RomGbMap1 g4; RomGbMap1X x4; GbMap1Hidden hd[8]; uint8_t n = 0;
      bool ok = open_all(&m, &g4, &x4);
      chk(who, "uncatalogued item event: skipped, rest kept", ok && rgm1x_hidden(&x4, 28, hd, 8, &n) && n == 4);
      memcpy(m.buf, orig, m.len);
    }
    free(orig);
  }
  free(m.buf);
}

int main(void) {
  for (uint32_t i = 0; i < N(WANT); i++) test_game(&WANT[i]);
  printf("host_rgm1hidden_test: %d checks, %d failed, %d ROM(s) exercised\n", g_check, g_fail, g_ran);
  if (g_ran == 0) { printf("(no corpus found -- SKIPPED, not a pass)\n"); return 0; }
  return g_fail ? 1 : 0;
}

/* Host test for source/fused_gb.c's CART (non-delta) half -- B524-D: the ROM-payload API
 * reads the directory in place from ROM space, boot check = magic + trailer + bounds +
 * the Game Boy header checksum per ROM entry. Built WITHOUT -DPDNA_DELTA on purpose.
 *
 *   cc -std=c11 -Wall -Wextra -DFUSED_GB_TEST -I source tests/host_fusedgb_nd_test.c \
 *      source/fused_gb.c source/pdna_romver.c -o /tmp/hfgnd && /tmp/hfgnd
 *
 * Also pins that fused_gb.c stays a pure-C core: it must include no flashcartio/tonc/
 * FatFs header (toolkit rule 5), checked on the source text from a path in argv[0]'s
 * neighbourhood (cwd = repo root, as run_host_tests.py runs it). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "fused_gb.h"

static int failed = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); failed = 1; } } while (0)

#define ENTRY_SIZE 52u
#define BUFSZ 24576u

static void put_entry(uint8_t* e, uint32_t type, const char* name, uint32_t off,
                      uint32_t size, uint32_t pair) {
  uint32_t crc = 0;   /* the cart build never reads it: prove that by leaving it wrong */
  memset(e, 0, ENTRY_SIZE);
  memcpy(e + 0, &type, 4);
  strncpy((char*)(e + 4), name, 31);
  memcpy(e + 36, &off, 4);
  memcpy(e + 40, &size, 4);
  memcpy(e + 44, &crc, 4);
  memcpy(e + 48, &pair, 4);
}

static void fix_header_sum(uint8_t* rom) {
  uint8_t x = 0;
  for (unsigned k = 0x134; k <= 0x14C; k++) x = (uint8_t)(x - rom[k] - 1u);
  rom[0x14D] = x;
}

/* [pad][ROM 0x200 @0x100][LOC @0x400][directory @0x500]; 2 entries: ROM gen1, LOC. */
static void build(uint8_t* buf, uint32_t* dir_off, uint32_t* dir_size) {
  memset(buf, 0xAA, BUFSZ);
  for (unsigned i = 0; i < 0x200; i++) buf[0x100 + i] = (uint8_t)(i * 5 + 3);
  fix_header_sum(buf + 0x100);
  uint8_t* loc = buf + 0x400;                     /* PDNALOC1 + kind 1 + gen 1 + rec 4 */
  memset(loc, 0, 28);
  memcpy(loc, "PDNALOC1", 8);
  loc[8] = FUSED_GB_LOC_SPRITE; loc[9] = 1; loc[10] = 4; loc[11] = 0;
  uint32_t idh = 0x11223344u, rsz = 0x200u;
  memcpy(loc + 12, &idh, 4); memcpy(loc + 16, &rsz, 4);
  memcpy(loc + 20, "ABCD", 4);
  uint8_t* d = buf + 0x500;
  uint32_t count = 2, ds = 12 + ENTRY_SIZE * count + 16;
  memcpy(d, "PDNAGBD2", 8); memcpy(d + 8, &count, 4);
  put_entry(d + 12, FUSED_GB_ROM_GEN1, "Red.gb", 0x100, 0x200, FUSED_GB_NO_PAIR);
  put_entry(d + 12 + ENTRY_SIZE, FUSED_GB_LOC, "LOC.sprite.g1", 0x400, 24, 0);
  uint32_t t = 12 + ENTRY_SIZE * count;
  memcpy(d + t, &ds, 4); memcpy(d + t + 4, "PDNAGBD2", 8);
  memset(d + t + 12, 0, 4);
  *dir_off = 0x500; *dir_size = ds;
}

static void point(uint8_t* buf, uint32_t off, uint32_t size) {
  fused_gb_test_reset();
  g_fused_gb_test_base = buf;
  g_pdna_gbd.offset = off;
  g_pdna_gbd.size = size;
}

/* 1 iff every `#include` line of `path` is one of the pure-C core's three; -1 unreadable. */
static int includes_pure(const char* path) {
  char line[256];
  int n_inc = 0;
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  while (fgets(line, sizeof line, f)) {
    if (strncmp(line, "#include", 8) != 0) continue;
    n_inc++;
    if (!strstr(line, "<string.h>") && !strstr(line, "\"fused_gb.h\"") &&
        !strstr(line, "\"pdna_romver.h\"")) { fclose(f); return 0; }
  }
  fclose(f);
  return n_inc == 3;
}

int main(void) {
  static uint8_t buf[BUFSZ];
  uint32_t off, sz;
  const uint8_t* base = 0; uint32_t size = 0, type = 0; const char* name = 0;

  build(buf, &off, &sz);
  point(buf, off, sz);
  CHECK(fused_gb_present(), "good: present");
  CHECK(fused_gb_entry_count() == 2, "good: 2 entries");
  CHECK(fused_gb_entry(0, &type, &name, &size) && type == FUSED_GB_ROM_GEN1 &&
        strcmp(name, "Red.gb") == 0 && size == 0x200, "good: entry 0 is Red.gb");
  CHECK(name == (const char*)(buf + off + 12 + 4), "good: name points IN PLACE into the directory");
  CHECK(fused_gb_rom(1, &base, &size) && base == buf + 0x100 && size == 0x200, "good: rom(gen1) in place");
  CHECK(!fused_gb_rom(2, &base, &size), "good: no gen2 ROM");
  const uint8_t* rec = 0; uint32_t rl = 0, ih = 0, rs = 0;
  CHECK(fused_gb_loc(FUSED_GB_LOC_SPRITE, 1, &rec, &rl, &ih, &rs) && rec == buf + 0x400 + 20 &&
        rl == 4 && ih == 0x11223344u && rs == 0x200u, "good: loc resolves in place");
  CHECK(!fused_gb_loc(FUSED_GB_LOC_ICON, 1, &rec, &rl, &ih, &rs), "good: absent loc kind is false");
  CHECK(fused_gb_save_count() == 0 && !fused_gb_save(0, 0, 0, 0), "good: saves stay stubs");
  printf("  cart good directory: %s\n", failed ? "FAILED" : "OK");

  /* header checksum reject: flip one byte inside 0x134..0x14C. */
  build(buf, &off, &sz); buf[0x100 + 0x140] ^= 0x01;
  point(buf, off, sz);
  CHECK(!fused_gb_rom(1, &base, &size), "bad header checksum: ROM rejected");
  CHECK(!fused_gb_entry(0, 0, 0, 0), "bad header checksum: entry 0 invisible");
  CHECK(fused_gb_present(), "bad header checksum: the LOC entry still valid, directory present");
  printf("  header checksum reject: %s\n", failed ? "FAILED" : "OK");

  /* a ROM too short to hold a header is rejected, not read past its end. */
  build(buf, &off, &sz);
  { uint32_t tiny = 0x100; memcpy(buf + off + 12 + 40, &tiny, 4); }
  point(buf, off, sz);
  CHECK(!fused_gb_rom(1, &base, &size), "short ROM (<0x150): rejected");

  /* bounds: payload runs past the directory. */
  build(buf, &off, &sz);
  { uint32_t big = 0x500; memcpy(buf + off + 12 + 40, &big, 4); }     /* 0x100+0x500 > 0x500 */
  fix_header_sum(buf + 0x100);
  point(buf, off, sz);
  CHECK(!fused_gb_rom(1, &base, &size), "payload past the directory: rejected");
  build(buf, &off, &sz);
  { uint32_t at = 0x500; memcpy(buf + off + 12 + 36, &at, 4); }       /* starts AT the directory */
  point(buf, off, sz);
  CHECK(!fused_gb_rom(1, &base, &size), "payload starting at the directory: rejected");
  printf("  bounds reject: %s\n", failed ? "FAILED" : "OK");

  /* directory framing: bad magic, bad trailer, wrong size, unfused, count over cap. */
  build(buf, &off, &sz); buf[off] ^= 0xFF; point(buf, off, sz);
  CHECK(!fused_gb_present(), "bad magic: unfused");
  build(buf, &off, &sz); buf[off + 12 + ENTRY_SIZE * 2 + 4] ^= 0xFF; point(buf, off, sz);
  CHECK(!fused_gb_present(), "bad trailer magic: unfused");
  build(buf, &off, &sz); point(buf, off, sz + 4);
  CHECK(!fused_gb_present(), "wrong record size: unfused");
  point(buf, 0, 0);
  CHECK(!fused_gb_present() && fused_gb_entry_count() == 0, "unfused record: absent");
  build(buf, &off, &sz); { uint32_t c = 25; memcpy(buf + off + 8, &c, 4); } point(buf, off, sz);
  CHECK(!fused_gb_present(), "count over FUSED_GB_MAX_ENTRIES: refused on the cart");
  printf("  directory framing: %s\n", failed ? "FAILED" : "OK");

  /* B524 review F4 / F5: guards the older cases never reached. */
  /* A: a ROM entry PAST the directory with a small size (dir_off - off would wrap): rejected. */
  build(buf, &off, &sz);
  {
    uint8_t* d = buf + 0x1000;
    uint32_t count = 1, ds = 12 + ENTRY_SIZE * count + 16, t = 12 + ENTRY_SIZE * count;
    memcpy(d, "PDNAGBD2", 8); memcpy(d + 8, &count, 4);
    put_entry(d + 12, FUSED_GB_ROM_GEN1, "Red.gb", 0x4000, 0x200, FUSED_GB_NO_PAIR);
    memcpy(d + t, &ds, 4); memcpy(d + t + 4, "PDNAGBD2", 8);
    memcpy(buf + 0x4000, buf + 0x100, 0x200);                     /* a valid header out there */
    point(buf, 0x1000, ds);
    CHECK(!fused_gb_rom(1, &base, &size), "A: ROM entry past the directory: rejected");
  }
  /* B: 25 entries with a CONSISTENT size and trailer: refused by the count cap, not the size check. */
  build(buf, &off, &sz);
  {
    uint8_t* d = buf + 0x500;
    uint32_t count = 25, ds = 12 + ENTRY_SIZE * count + 16, t = 12 + ENTRY_SIZE * count;
    memcpy(d + 8, &count, 4);
    for (uint32_t i = 0; i < count; i++) put_entry(d + 12 + i * ENTRY_SIZE, FUSED_GB_ROM_GEN1, "Red.gb", 0x100, 0x200, FUSED_GB_NO_PAIR);
    memcpy(d + t, &ds, 4); memcpy(d + t + 4, "PDNAGBD2", 8);
    point(buf, 0x500, ds);
    CHECK(!fused_gb_present(), "B: 25 consistent entries: refused by the count cap");
  }
  /* C: LOC entry size 30 but the header's rec_size says 4: not a LOC for that kind. */
  build(buf, &off, &sz); { uint32_t s30 = 30; memcpy(buf + off + 12 + ENTRY_SIZE + 40, &s30, 4); } point(buf, off, sz);
  CHECK(!fused_gb_loc(FUSED_GB_LOC_SPRITE, 1, &base, &size, 0, 0), "C: LOC framing (size != 20 + rec_size): rejected");
  /* D: LOC pair names index 1, not the ROM's index 0. */
  build(buf, &off, &sz); { uint32_t one = 1; memcpy(buf + off + 12 + ENTRY_SIZE + 48, &one, 4); } point(buf, off, sz);
  CHECK(!fused_gb_loc(FUSED_GB_LOC_SPRITE, 1, &base, &size, 0, 0), "D: LOC pair != the ROM's index: rejected");
  /* F: an unknown entry type is never valid. */
  build(buf, &off, &sz); { uint32_t nine = 9; memcpy(buf + off + 12 + ENTRY_SIZE + 0, &nine, 4); } point(buf, off, sz);
  CHECK(!fused_gb_entry(1, 0, 0, 0), "F: entry type 9: invisible");
  /* F5: a directory at or past the Omega's 20 MiB load limit is not trusted (32 MiB CART_SPAN is too wide). */
  {
    static uint8_t big[0x01400000u + 0x400u];
    memset(big, 0xAA, 0x1000);
    memcpy(big + 0x100, buf + 0x100, 0x200); fix_header_sum(big + 0x100);
    uint8_t* d = big + 0x01400000u;
    uint32_t count = 1, ds = 12 + ENTRY_SIZE * count + 16, t = 12 + ENTRY_SIZE * count;
    memcpy(d, "PDNAGBD2", 8); memcpy(d + 8, &count, 4);
    put_entry(d + 12, FUSED_GB_ROM_GEN1, "Red.gb", 0x100, 0x200, FUSED_GB_NO_PAIR);
    memcpy(d + t, &ds, 4); memcpy(d + t + 4, "PDNAGBD2", 8);
    point(big, 0x01400000u, ds);
    CHECK(!fused_gb_present(), "F5: directory at the 20 MiB limit: refused");
  }
  printf("  review F4/F5 guards: %s\n", failed ? "FAILED" : "OK");

  /* two gen-1 ROMs: the cart image carries one, a second is a loud failure. */
  build(buf, &off, &sz);
  {
    uint8_t* d = buf + off;
    uint32_t count = 3, ds = 12 + ENTRY_SIZE * count + 16, t = 12 + ENTRY_SIZE * count;
    memcpy(d + 8, &count, 4);
    memcpy(d + 12 + 2 * ENTRY_SIZE, d + 12, ENTRY_SIZE);              /* second ROM_GEN1 */
    memcpy(d + t, &ds, 4); memcpy(d + t + 4, "PDNAGBD2", 8);
    point(buf, off, ds);
    CHECK(fused_gb_present() && !fused_gb_rom(1, &base, &size), "two gen-1 ROMs: rom() false");
    CHECK(fused_gb_lookup_was_ambiguous() &&
          fused_gb_lookup_failed_reason() == FUSED_GB_FAIL_AMBIGUOUS, "two gen-1 ROMs: reason AMBIGUOUS");
  }

  /* purity: fused_gb.c includes only string.h, fused_gb.h, pdna_romver.h (toolkit rule 5). */
  CHECK(includes_pure("source/fused_gb.c") == 1,
        "fused_gb.c must include only string.h/fused_gb.h/pdna_romver.h (no flashcartio/tonc/FatFs)");

  printf(failed ? "host_fusedgb_nd_test: FAILED\n" : "host_fusedgb_nd_test: ALL OK\n");
  return failed;
}

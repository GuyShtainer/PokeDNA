/* Host test for P470-HIST step 1: jrn_key_path() -- the directory key of one save FILE (identity key folded with the save path).
 * Pure C (journal.c only). Vectors are FNV-1a 64 continued from the identity key over the case-folded path bytes.
 *
 *   cc -std=c11 -Wall -Wextra -I source tests/host_jrn_pathkey_test.c source/journal.c -o /tmp/hjrn-pathkey-t && /tmp/hjrn-pathkey-t
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "journal.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fails++; } } while (0)

/* An independent reference: the same FNV-1a 64 step written out here, so a drift in the product shows. */
static uint64_t ref(uint64_t h, const char* p, unsigned maxn) {
  unsigned i;
  for (i = 0; i < maxn && p[i]; i++) {
    unsigned c = (unsigned char)p[i];
    if (c >= 'A' && c <= 'Z') c += 32u;
    h = (h ^ c) * 0x100000001B3ull;
  }
  return h;
}

int main(void) {
  const uint64_t id = 0x0123456789ABCDEFull;
  char big[300];
  char big2[300];
  CHECK(jrn_key_path(id, 0) == id, "NULL path returns the identity key");
  CHECK(jrn_key_path(id, "") == id, "empty path returns the identity key");
  CHECK(jrn_key_path(0, 0) == 0, "identity 0 / NULL stays 0");
  /* known vector: FNV-1a 64 continued from 0xCBF29CE484222325 over "a" is 0xAF63DC4C8601EC8C */
  CHECK(jrn_key_path(0xCBF29CE484222325ull, "a") == 0xAF63DC4C8601EC8Cull, "FNV-1a 64 of \"a\" (published vector)");
  CHECK(jrn_key_path(0xCBF29CE484222325ull, "A") == 0xAF63DC4C8601EC8Cull, "\"A\" folds to \"a\"");
  CHECK(jrn_key_path(id, "/Emerald.sav") == ref(id, "/emerald.sav", 255), "matches the reference over the folded path");
  CHECK(jrn_key_path(id, "/Emerald.sav") == jrn_key_path(id, "/EMERALD.SAV"), "case-insensitive (FAT)");
  CHECK(jrn_key_path(id, "/Emerald.sav") != jrn_key_path(id, "/Emerald2.sav"), "two paths differ");
  CHECK(jrn_key_path(id, "/Emerald.sav") != id, "a path moves the key");
  CHECK(jrn_key_path(id, "/a.sav") != jrn_key_path(id + 1, "/a.sav"), "the identity still matters");
  CHECK(jrn_key_path(id, "/Games/Emerald.sav") != jrn_key_path(id, "/Emerald.sav"), "the folder is part of the path");
  CHECK(jrn_key_path(id, "[") != jrn_key_path(id, "{"), "only A-Z fold ('[' 0x5B vs '{' 0x7B)");
  CHECK(jrn_key_path(id, "@") != jrn_key_path(id, "`"), "only A-Z fold ('@' 0x40 vs '`' 0x60)");
  memset(big, 'x', sizeof big); big[299] = 0;
  memcpy(big2, big, sizeof big); big2[255] = 'y'; big2[256] = 'z';   /* differs only past byte 254 */
  CHECK(jrn_key_path(id, big) == ref(id, big, 255), "a long path reads exactly 255 bytes");
  CHECK(jrn_key_path(id, big) == jrn_key_path(id, big2), "bytes 255.. are ignored");
  big2[254] = 'y';
  CHECK(jrn_key_path(id, big) != jrn_key_path(id, big2), "byte 254 (the 255th) is read");
  if (!fails) printf("host_jrn_pathkey_test: all checks passed\n");
  return fails ? 1 : 0;
}

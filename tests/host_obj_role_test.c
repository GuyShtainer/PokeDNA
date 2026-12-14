/* Host test for B513-N step 1: the role tables (pure, no ROM). Words, 9-cell uniqueness, the RS exceptions, the
 * Crystal insert, table size, ids past each table.
 * RUN_HOST_TESTS:
 *   cc -std=c11 -Wall -Wextra -I source tests/host_obj_role_test.c source/obj_role.c source/obj_group.c -o /tmp/hor && /tmp/hor
 */
#include <stdio.h>
#include <string.h>
#include "obj_role.h"
#include "obj_group.h"

static int g_fail = 0, g_ran = 0;
#define CHECK(cond, ...) do { g_ran++; if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static int eq(const char* a, const char* b) { return a && b && strcmp(a, b) == 0; }

/* The 9-cell display text: 8 chars + "." when longer than 9 (a leading "!" is a separate cell and does not change it). */
static void cell9(const char* w, char* out) {
  size_t n = strlen(w);
  if (n <= 9) { strcpy(out, w); return; }
  memcpy(out, w, 8); out[8] = '.'; out[9] = 0;
}

int main(void) {
  unsigned nw = or_word_count();
  CHECK(or_table_bytes() <= 2400u, "tables %u B > 2400", or_table_bytes());
  CHECK(nw > 100u && nw < 260u, "word count %u", nw);
  printf("tables %u B, %u words\n", or_table_bytes(), nw);

  for (unsigned i = 1; i <= nw; i++) {
    const char* w = or_word(i);
    CHECK(w && w[0], "word %u missing", i);
    if (!w) continue;
    size_t n = strlen(w);
    CHECK(n <= 12u, "word %u '%s' is %zu chars", i, w, n);
    CHECK(w[0] >= 'A' && w[0] <= 'Z', "word %u '%s' not Title case", i, w);
    for (size_t k = 1; k < n; k++) CHECK(!(w[k] >= 'A' && w[k] <= 'Z') || w[k - 1] == ' ' || w[k - 1] == '-' || w[0] == 'T',
                                          "word %u '%s' stray capital", i, w);
    for (unsigned j = i + 1; j <= nw; j++) {
      const char* v = or_word(j);
      char a[16], b[16];
      cell9(w, a); cell9(v, b);
      CHECK(strcmp(w, v) != 0, "words %u and %u are both '%s'", i, j, w);
      CHECK(strcmp(a, b) != 0, "'%s' and '%s' share 9 cells '%s'", w, v, a);
    }
  }
  CHECK(or_word(0) == NULL && or_word(nw + 1) == NULL, "or_word bounds");

  /* RS vs Emerald */
  CHECK(eq(or_role(OG_T_RUBY, 95), "Machoke"), "RS 95 = %s", or_role(OG_T_RUBY, 95) ? or_role(OG_T_RUBY, 95) : "(null)");
  CHECK(eq(or_role(OG_T_RUBY, 98), "Poochyena"), "RS 98");
  CHECK(eq(or_role(OG_T_EMERALD, 95), "Vigoroth"), "Emerald 95");
  CHECK(eq(or_role(OG_T_EMERALD, 98), "Zigzagoon"), "Emerald 98");
  CHECK(or_role(OG_T_RUBY, 41) && or_role(OG_T_EMERALD, 41) && !eq(or_role(OG_T_RUBY, 41), or_role(OG_T_EMERALD, 41)),
        "RS 41 must differ from Emerald 41");
  /* RS shares Emerald everywhere else below its own end (217) except the listed ids */
  static const unsigned exc[] = { 41, 70, 71, 72, 73, 74, 75, 95, 96, 98 };
  for (unsigned g = 0; g < 218; g++) {
    int isx = 0;
    for (unsigned k = 0; k < sizeof exc / sizeof exc[0]; k++) if (exc[k] == g) isx = 1;
    const char *r = or_role(OG_T_RUBY, g), *e = or_role(OG_T_EMERALD, g);
    if (!isx) CHECK((!r && !e) || eq(r, e), "RS %u differs from Emerald without being listed", g);
  }

  /* Crystal insert */
  CHECK(eq(or_role(OG_T_CRYSTAL, 103), or_role(OG_T_GS, 96)) && or_role(OG_T_GS, 96), "Crystal 103 == GS 96");
  CHECK(eq(or_role(OG_T_CRYSTAL, 102 + 1 + 20), or_role(OG_T_GS, 96 + 20)), "Crystal 123 == GS 116");
  for (unsigned c = 0; c < 96; c++)
    CHECK((!or_role(OG_T_CRYSTAL, c) && !or_role(OG_T_GS, c)) || eq(or_role(OG_T_CRYSTAL, c), or_role(OG_T_GS, c)), "Crystal %u == GS %u", c, c);
  for (unsigned c = 96; c < 103; c++) CHECK(or_role(OG_T_CRYSTAL, c) != NULL, "Crystal insert %u has a role", c);
  { static const char* const ins[7] = { "Player", "Player", "Old man", "Suicune", "Entei", "Raikou", "Youngster" };   /* the 7 Crystal-only sprites */
    for (unsigned c = 96; c < 103; c++) CHECK(eq(or_role(OG_T_CRYSTAL, c), ins[c - 96]), "Crystal insert %u = %s", c, ins[c - 96]);
    for (unsigned c = 103; c < og_gfx_count(OG_T_CRYSTAL); c++)
      CHECK((!or_role(OG_T_CRYSTAL, c) && !or_role(OG_T_GS, c - 7)) || eq(or_role(OG_T_CRYSTAL, c), or_role(OG_T_GS, c - 7)), "Crystal %u == GS %u", c, c - 7);
    CHECK(eq(or_role(OG_T_CRYSTAL, 105), "Growlithe") && eq(or_role(OG_T_GS, 98), "Growlithe"), "Crystal 105 / GS 98 Growlithe");
  }
  /* Past each table -> NULL */
  for (int t = 0; t < OG_TABLES; t++) {
    unsigned n = og_gfx_count(t);
    CHECK(n > 0, "table %d empty", t);
    CHECK(or_role(t, n) == NULL && or_role(t, n + 50) == NULL && or_role(t, 0xFFFFu) == NULL, "table %d past end", t);
    unsigned nrole = 0;
    for (unsigned g = 0; g < n; g++) if (or_role(t, g)) nrole++;
    printf("table %d: %u of %u ids have a role\n", t, nrole, n);
    CHECK(nrole * 10u >= n * 8u, "table %d: only %u of %u ids have a role", t, nrole, n);
  }
  CHECK(or_role(-1, 0) == NULL && or_role(OG_TABLES, 0) == NULL, "bad table");

  CHECK(eq(or_role(OG_T_EMERALD, 96), "Zigzagoon") || or_role(OG_T_EMERALD, 96), "Emerald 96 has a role");

  /* the override rows (scanned off the retail ROMs 2026-12-10): Emerald + RS givers, FRLG none, Gen 2 daily givers */
  CHECK(eq(or_named(OG_T_EMERALD, 31, 0, 0), "Berry Master") && eq(or_named(OG_T_EMERALD, 31, 0, 1), "Berry wife"), "Emerald Berry house");
  CHECK(eq(or_named(OG_T_RUBY, 31, 0, 0), "Berry Master") && eq(or_named(OG_T_RUBY, 0, 5, 15), "Berry man"), "RS Berry rows");
  CHECK(or_named(OG_T_EMERALD, 31, 0, 2) == NULL && or_named(OG_T_EMERALD, 31, 0, 1 + 1) == NULL && or_named(OG_T_FRLG, 31, 0, 0) == NULL, "no override on the next idx / FRLG");
  CHECK(eq(or_named(OG_T_GS, 3, 45, 5), "Merchant") && eq(or_named(OG_T_CRYSTAL, 3, 53, 5), "Merchant") && or_named(OG_T_GS, 3, 53, 5) == NULL, "Gen 2 merchant rows");
  /* B520 (2026-12-14): the rival rows are Emerald only */
  CHECK(eq(or_word(107), "Rival"), "word 107 is Rival");
  CHECK(eq(or_named(OG_T_EMERALD, 0, 9, 6), "Rival") && !eq(or_named(OG_T_RUBY, 0, 9, 6), "Rival"), "Emerald (0,9,6) is the Rival, Ruby's is not");
  CHECK(eq(or_named(OG_T_EMERALD, 16, 4, 1), "Rival") && eq(or_named(OG_T_EMERALD, 0, 3, 13), "Rival") && eq(or_named(OG_T_EMERALD, 0, 34, 24), "Rival"), "first, middle and last rival rows");
  CHECK(or_named(OG_T_FRLG, 0, 9, 6) == NULL && or_named(OG_T_EMERALD, 0, 9, 7) == NULL, "no rival row on FRLG / the next idx");
  {  /* every rival row (B520 as-built review X1/X2): word 107 under the Emerald mask, nothing "Rival" under Ruby/Sapphire (one table) and FRLG */
    static const uint8_t k_rival[14][3] = { {16,4,1}, {0,12,6}, {0,12,7}, {0,5,16}, {0,9,6}, {1,4,2}, {0,10,3}, {0,18,1}, {0,19,33},
                                            {0,25,27}, {0,25,28}, {0,34,15}, {0,34,24}, {0,3,13} };
    for (unsigned i = 0; i < 14; i++) {
      CHECK(eq(or_named(OG_T_EMERALD, k_rival[i][0], k_rival[i][1], k_rival[i][2]), "Rival"), "Emerald rival row %u", i);
      CHECK(!eq(or_named(OG_T_RUBY, k_rival[i][0], k_rival[i][1], k_rival[i][2]), "Rival"), "Ruby/Sapphire rival row %u is not Rival", i);
      CHECK(!eq(or_named(OG_T_FRLG, k_rival[i][0], k_rival[i][1], k_rival[i][2]), "Rival"), "FRLG rival row %u is not Rival", i);
    }
  }
  CHECK(or_over_count() == 25, "override count 25, got %u", or_over_count());
  CHECK(or_named(OG_T_RB, 31, 0, 0) == NULL && or_named(-1, 31, 0, 0) == NULL, "Gen 1 / bad table: none");

  /* or_gb_person_name needs bit 8 */
  MlRow r; memset(&r, 0, sizeof r);
  char buf[16];
  r.id = 1;   /* no bit 8: a trainer / item id, never a sprite */
  CHECK(!or_gb_person_name(OG_T_GS, NULL, &r, buf, sizeof buf), "no bit 8 -> false");
  r.id = 0x100u | 1u;
  CHECK(or_gb_person_name(OG_T_GS, NULL, &r, buf, sizeof buf) && buf[0], "bit 8 -> a name");
  CHECK(!or_gb_person_name(OG_T_GS, NULL, NULL, buf, sizeof buf), "null row");
  r.id = 0x1FF;
  CHECK(!or_gb_person_name(OG_T_GS, NULL, &r, buf, sizeof buf), "unknown sprite 0xFF -> false");

  printf("host_obj_role_test: %d checks, %d failed\n", g_ran, g_fail);
  return g_fail ? 1 : 0;
}

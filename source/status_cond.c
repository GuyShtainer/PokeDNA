#include "status_cond.h"

#define SC_PSN 0x08u
#define SC_BRN 0x10u
#define SC_FRZ 0x20u
#define SC_PAR 0x40u
#define SC_TOX 0x80u
#define SC_SLP 0x07u

static void put(char* out, int n, const char* s, int* len) {
  int i = 0;
  while (s[i] != 0 && i < n - 1) { out[i] = s[i]; i++; }
  out[i] = 0;
  *len = i;
}

int sc_tag(int gen, uint8_t st, uint16_t hp, char* out, int n) {
  int len = 0;
  if (out == 0 || n < 1) return 0;
  out[0] = 0;
  if (gen < 1 || gen > 3) return 0;
  if (hp == 0) { put(out, n, "FNT", &len); return len; }
  if (gen == 3) {
    if (st & SC_TOX)      put(out, n, "TOX", &len);
    else if (st & SC_PSN) put(out, n, "PSN", &len);
    else if (st & SC_PAR) put(out, n, "PAR", &len);
    else if (st & SC_SLP) { char b[SC_TAG_MAX]; b[0]='S'; b[1]='L'; b[2]='P'; b[3]=(char)('0' + (st & SC_SLP)); b[4]=0; put(out, n, b, &len); }
    else if (st & SC_FRZ) put(out, n, "FRZ", &len);
    else if (st & SC_BRN) put(out, n, "BRN", &len);
    else                  put(out, n, "OK", &len);
    return len;
  }
  if (st & SC_PSN)      put(out, n, "PSN", &len);
  else if (st & SC_BRN) put(out, n, "BRN", &len);
  else if (st & SC_FRZ) put(out, n, "FRZ", &len);
  else if (st & SC_PAR) put(out, n, "PAR", &len);
  else if (st & SC_SLP) { char b[SC_TAG_MAX]; b[0]='S'; b[1]='L'; b[2]='P'; b[3]=(char)('0' + (st & SC_SLP)); b[4]=0; put(out, n, b, &len); }
  else                  put(out, n, "OK", &len);
  return len;
}

/* Canonical cycle. Gen 3 has TOX after PSN (13 states), Gen 1/2 has 12. */
static const uint8_t CYC3[13] = { 0, 1, 2, 3, 4, 5, 6, 7, SC_PSN, SC_TOX, SC_BRN, SC_FRZ, SC_PAR };
static const uint8_t CYC12[12] = { 0, 1, 2, 3, 4, 5, 6, 7, SC_PSN, SC_BRN, SC_FRZ, SC_PAR };

uint8_t sc_step(int gen, uint8_t st, int dir) {
  const uint8_t* cyc = (gen == 3) ? CYC3 : CYC12;
  int n = (gen == 3) ? 13 : 12;
  int i;
  for (i = 0; i < n; i++) {
    if (cyc[i] == st) break;
  }
  if (i == n) return 0;                     /* multi-bit / unknown / TOX outside gen 3 */
  i += (dir > 0) ? 1 : n - 1;
  return cyc[i % n];
}

uint8_t sc_press(uint8_t st) {
  return (st != 0) ? 0 : SC_PSN;
}

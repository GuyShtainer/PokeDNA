/* Host test for gen3_dex: confirm the SaveBlock2 dex-flag offsets match what the
 * trainer card reports (cross-check), proving the layout is right; plus a
 * self-contained per-game round-trip of the National-Dex unlock (magic+var+flag).
 *   cc -std=c11 -I source tests/host_dex_test.c source/gen3_save.c source/gen3_dex.c source/gen3_flags.c source/gen3_trainer.c source/gen3_mon.c source/gen3_box.c source/gen3_edit.c source/gen3_daycare.c source/data_tables.c -o /tmp/hx
 *   /tmp/hx tests/fixtures/POKEMON_EMER_BPEE00.sav   (expects seen=195 owned=108)
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "gen3_save.h"
#include "gen3_dex.h"
#include "gen3_flags.h"
#include "gen3_trainer.h"
static uint8_t save[1<<17], sb2[1<<13];

/* National-Dex unlock: write all three values, confirm pk_dex_national_on sees them at
 * exactly the per-game offsets/values verified against the decomps, then clear + recheck. */
static uint8_t nsb1[1<<16], nsb2[1<<13];
static int natl_case(const char* tag, PkGame g, int magic_abs, uint8_t magic,
                     int var_abs, uint16_t var_v, int flag){
  int fail=0;
  memset(nsb1,0,sizeof nsb1); memset(nsb2,0,sizeof nsb2);
  if (pk_dex_national_on(nsb1,nsb2,g)){ printf("  %s: blank reads as national!\n",tag); fail++; }
  pk_dex_set_national(nsb1,nsb2,g,true);
  uint16_t vv=(uint16_t)(nsb1[var_abs]|(nsb1[var_abs+1]<<8));
  int ok = nsb2[magic_abs]==magic && vv==var_v && pk_flag_get(nsb1,g,flag) && pk_dex_national_on(nsb1,nsb2,g);
  printf("  %s ON : magic[%#x]=%#x(exp %#x) var[%#x]=%#x(exp %#x) flag %#x=%d -> %s\n",
         tag, magic_abs, nsb2[magic_abs], magic, var_abs, vv, var_v, flag, pk_flag_get(nsb1,g,flag), ok?"OK":"BAD");
  if(!ok) fail++;
  pk_dex_set_national(nsb1,nsb2,g,false);
  int off = !pk_dex_national_on(nsb1,nsb2,g) && nsb2[magic_abs]==0 && !pk_flag_get(nsb1,g,flag);
  printf("  %s OFF: %s\n", tag, off?"OK":"BAD");
  if(!off) fail++;
  return fail;
}
static int natl_roundtrip(void){
  printf("National-Dex unlock round-trip:\n");
  int fail=0;
  /* RS:  magic sb2[0x1A]=0xDA, var sb1[0x13CC]=0x302, flag 0x836 */
  fail += natl_case("RS  ", PK_RS,      0x1A, 0xDA, 0x1340+0x46*2, 0x302,  0x836);
  /* EM:  magic sb2[0x1A]=0xDA, var sb1[0x1428]=0x302, flag 0x896 */
  fail += natl_case("EM  ", PK_EMERALD, 0x1A, 0xDA, 0x139C+0x46*2, 0x302,  0x896);
  /* FRLG:magic sb2[0x1B]=0xB9, var sb1[0x109C]=0x6258, flag 0x840 */
  fail += natl_case("FRLG", PK_FRLG,    0x1B, 0xB9, 0x1000+0x4E*2, 0x6258, 0x840);
  printf("%s\n\n", fail?"national: FAIL":"national: OK");
  return fail;
}

/* BACKLOG #370: Emerald dex VIEW byte (SB2 pokedex+0x01) / ORDER byte (+0x00). */
#define VIEW_OFF (0x18 + 0x01)
#define ORDER_OFF (0x18 + 0x00)
static int natl_view_case(void){
  int fail=0;
  /* A: National ALREADY on, Hoenn view, alphabetical order -> Catch ALL's set_national(true) must not touch either byte */
  memset(nsb1,0,sizeof nsb1); memset(nsb2,0,sizeof nsb2);
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,true);
  nsb2[VIEW_OFF]=0; nsb2[ORDER_OFF]=1;
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,true);
  if (nsb2[VIEW_OFF]!=0 || nsb2[ORDER_OFF]!=1){ printf("  370A: already-on Catch ALL moved view/order (%d/%d)\n",nsb2[VIEW_OFF],nsb2[ORDER_OFF]); fail++; }
  /* B: locked -> unlocked still flips the view to National and the order to 0 (documented behaviour) */
  memset(nsb1,0,sizeof nsb1); memset(nsb2,0,sizeof nsb2); nsb2[ORDER_OFF]=1;
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,true);
  if (nsb2[VIEW_OFF]!=1 || nsb2[ORDER_OFF]!=0){ printf("  370B: unlock transition did not set the National view (%d/%d)\n",nsb2[VIEW_OFF],nsb2[ORDER_OFF]); fail++; }
  /* C: lock again (Undo of a Catch ALL that auto-unlocked) -> view back to Hoenn */
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,false);
  if (nsb2[VIEW_OFF]!=0){ printf("  370C: locking National left the National view on (%d)\n",nsb2[VIEW_OFF]); fail++; }
  /* D: other games never get the Emerald-only bytes written */
  memset(nsb1,0,sizeof nsb1); memset(nsb2,0,sizeof nsb2); nsb2[VIEW_OFF]=7; nsb2[ORDER_OFF]=9;
  pk_dex_set_national(nsb1,nsb2,PK_FRLG,true);  pk_dex_set_national(nsb1,nsb2,PK_FRLG,false);
  pk_dex_set_national(nsb1,nsb2,PK_RS,true);    pk_dex_set_national(nsb1,nsb2,PK_RS,false);
  if (nsb2[VIEW_OFF]!=7 || nsb2[ORDER_OFF]!=9){ printf("  370D: a non-Emerald game had its view/order bytes written\n"); fail++; }
  printf("%s\n\n", fail?"national view/order (#370): FAIL":"national view/order (#370): OK");
  return fail;
}

/* BACKLOG #380: Catch ALL on a LOCKED Emerald dex zeroes the sort-order byte; the Undo path
 * (snapshot -> set_national(true) -> ... -> set_national(false) -> restore) must put it back. This
 * drives the REAL pure functions in the same order pdna_pick.c's bulk op / Undo call them (the
 * screen itself cannot link on the host; tests/host_zy_sites_test.py pins that order in the source). */
static int order_undo_case(void){
  int fail=0;
  memset(nsb1,0,sizeof nsb1); memset(nsb2,0,sizeof nsb2); nsb2[ORDER_OFF]=2;      /* locked, sort order 2 */
  uint8_t snap = pk_dex_order_get(nsb2,PK_EMERALD);
  bool snap_natl = pk_dex_national_on(nsb1,nsb2,PK_EMERALD);
  if (snap!=2 || snap_natl){ printf("  380: getter/snapshot wrong (%d)\n",snap); fail++; }
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,true);                                 /* Catch ALL */
  if (nsb2[ORDER_OFF]!=0){ printf("  380: premise: the unlock did not zero the order byte\n"); fail++; }
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,false);                                /* Undo: natl back */
  if (nsb2[ORDER_OFF]!=0){ printf("  380: premise: lock alone does not restore the order (the bug)\n"); fail++; }
  pk_dex_order_set(nsb2,PK_EMERALD,snap);                                         /* Undo: order back */
  if (nsb2[ORDER_OFF]!=2){ printf("  380: Undo did not restore the sort order (%d)\n",nsb2[ORDER_OFF]); fail++; }
  /* an already-unlocked dex: the bulk op never touches the byte, restoring it is a same-value write */
  memset(nsb1,0,sizeof nsb1); memset(nsb2,0,sizeof nsb2);
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,true); nsb2[ORDER_OFF]=3;
  snap = pk_dex_order_get(nsb2,PK_EMERALD);
  pk_dex_set_national(nsb1,nsb2,PK_EMERALD,true); pk_dex_order_set(nsb2,PK_EMERALD,snap);
  if (nsb2[ORDER_OFF]!=3){ printf("  380: already-on restore changed the order (%d)\n",nsb2[ORDER_OFF]); fail++; }
  /* other games: getter reads 0, setter writes nothing */
  memset(nsb2,0,sizeof nsb2); nsb2[ORDER_OFF]=9;
  if (pk_dex_order_get(nsb2,PK_FRLG)!=0 || pk_dex_order_get(nsb2,PK_RS)!=0){ printf("  380: non-Emerald getter read the byte\n"); fail++; }
  pk_dex_order_set(nsb2,PK_FRLG,1); pk_dex_order_set(nsb2,PK_RS,1);
  if (nsb2[ORDER_OFF]!=9){ printf("  380: non-Emerald setter wrote the byte\n"); fail++; }
  pk_dex_order_set(NULL,PK_EMERALD,1); if (pk_dex_order_get(NULL,PK_EMERALD)!=0){ printf("  380: NULL\n"); fail++; }
  printf("%s\n\n", fail?"sort-order Undo (#380): FAIL":"sort-order Undo (#380): OK");
  return fail;
}

/* P460 #4240: byte-exact raw dex snapshot. Catch ALL (every species owned+seen, National on) -> raw put
 * must give back EVERY SB1/SB2 byte of the pre-image, including states no per-species loop can reach. */
static uint8_t raw_pre1[1<<16], raw_pre2[1<<13], raw_snap[G3_DEX_RAW_BYTES];
static void raw_prep(PkGame g, int mode){
  uint32_t x = 0x1234567u + (uint32_t)g * 77u + (uint32_t)mode;
  for (size_t i=0;i<sizeof nsb1;i++){ x = x*1664525u + 1013904223u; nsb1[i]=(uint8_t)(x>>24); }
  for (size_t i=0;i<sizeof nsb2;i++){ x = x*1664525u + 1013904223u; nsb2[i]=(uint8_t)(x>>24); }
  int s1 = g==PK_EMERALD ? 0x988 : 0x5F8, s2 = g==PK_EMERALD ? 0x3B24 : 0x3A18;
  for (int b=0;b<49;b++){ nsb2[0x28+b]=0; nsb2[0x5C+b]=0; nsb1[s1+b]=0; nsb1[s2+b]=0; }
  pk_dex_set_seen(nsb1,nsb2,g,217,true);                           /* seen2 #217 ... */
  nsb2[0x5C+27] &= (uint8_t)~1u; nsb1[s1+27] &= (uint8_t)~1u;      /* ... with seenA and seen1 clear */
  pk_dex_set_owned(nsb2,25,true);                                  /* owned without seen */
  pk_dex_set_seen(nsb1,nsb2,g,7,true);
  pk_dex_set_national(nsb1,nsb2,g,false);                          /* trio fully off, then per mode */
  int magic_off = g==PK_FRLG ? 0x1B : 0x1A; uint8_t magic = g==PK_FRLG ? 0xB9 : 0xDA;
  int var_off = g==PK_FRLG ? 0x1000+0x4E*2 : g==PK_EMERALD ? 0x139C+0x46*2 : 0x1340+0x46*2;
  if (mode==0){ nsb2[magic_off]=magic; nsb1[var_off]=0; nsb1[var_off+1]=0;   /* magic on, var 0, flag off */
                nsb2[0x18]=3; nsb2[0x19]= g==PK_EMERALD ? 1 : 0; }         /* order 3, Emerald view 1 */
  else        { nsb2[0x18]=5; nsb2[0x19]=0; }                              /* fully locked, order 5 */
}
static int raw_case(const char* tag, PkGame g, int mode){
  int fail=0;
  raw_prep(g,mode);
  memcpy(raw_pre1,nsb1,sizeof nsb1); memcpy(raw_pre2,nsb2,sizeof nsb2);
  pk_dex_raw_get(nsb1,nsb2,g,raw_snap);
  for (int n=1;n<=G3_DEX_NAT_MAX;n++){ pk_dex_set_owned(nsb2,(uint16_t)n,true); pk_dex_set_seen(nsb1,nsb2,g,(uint16_t)n,true); }
  pk_dex_set_national(nsb1,nsb2,g,true);
  if (!memcmp(raw_pre1,nsb1,sizeof nsb1) && !memcmp(raw_pre2,nsb2,sizeof nsb2)){ printf("  %s: Catch ALL changed nothing (test is vacuous)\n",tag); fail++; }
  pk_dex_raw_put(nsb1,nsb2,g,raw_snap);
  int d1=memcmp(raw_pre1,nsb1,sizeof nsb1), d2=memcmp(raw_pre2,nsb2,sizeof nsb2);
  printf("  %s mode %d: SB1 %s, SB2 %s\n",tag,mode,d1?"DIFFERS":"identical",d2?"DIFFERS":"identical");
  if (d1||d2) fail++;
  return fail;
}
static int raw_dex_case(void){
  int fail=0;
  printf("Raw dex snapshot (#4240):\n");
  fail += raw_case("EM  ",PK_EMERALD,0); fail += raw_case("EM  ",PK_EMERALD,1);
  fail += raw_case("FRLG",PK_FRLG,0);    fail += raw_case("FRLG",PK_FRLG,1);
  fail += raw_case("RS  ",PK_RS,0);      fail += raw_case("RS  ",PK_RS,1);
  pk_dex_raw_get(NULL,nsb2,PK_EMERALD,raw_snap); pk_dex_raw_put(nsb1,NULL,PK_EMERALD,raw_snap);
  printf("%s\n\n", fail?"raw dex (#4240): FAIL":"raw dex (#4240): OK");
  return fail;
}

int main(int c, char** v){
  int fail=0;
  fail += natl_roundtrip();
  fail += natl_view_case();
  fail += order_undo_case();
  fail += raw_dex_case();
  for (int a=1;a<c;a++){
    FILE* f=fopen(v[a],"rb"); if(!f)continue; size_t n=fread(save,1,sizeof save,f); fclose(f);
    Gen3SaveInfo info; if(!gen3_parse(save,(uint32_t)n,&info)){printf("%s parse fail\n",v[a]);fail++;continue;}
    int s0=gen3_find_section(save,info.slot,0);
    memcpy(sb2, save+(uint32_t)info.slot*G3_SLOT_BYTES+(uint32_t)s0*G3_SECTOR_SIZE, G3_SECTOR_DATA_SIZE);
    int seen,caught; pk_pokedex(sb2,&seen,&caught,0);
    int ds=pk_dex_count(sb2,false), dc=pk_dex_count(sb2,true);
    printf("%s: trainer seen=%d caught=%d | gen3_dex seen=%d owned=%d %s\n",
           v[a], seen, caught, ds, dc, (seen==ds&&caught==dc)?"OK":"MISMATCH");
    if (seen!=ds || caught!=dc) fail++;
  }
  printf("\n%s\n", fail?"FAIL":"OK");
  return fail?1:0;
}

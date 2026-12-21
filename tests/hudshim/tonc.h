/* host shim for host_hud_words_test: just enough of tonc.h for source/pdna_gbmap.c and pdna_gbmap2.c to compile on the PC.
 * Nothing here draws; the test never calls a painting function (unresolved ones are never reached). */
#ifndef HUDSHIM_TONC_H
#define HUDSHIM_TONC_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int8_t s8; typedef int16_t s16; typedef int32_t s32;
typedef uint16_t COLOR;
#define siprintf sprintf
#define RGB15(r, g, b) ((COLOR)((r) | ((g) << 5) | ((b) << 10)))
#define KEY_A 1
#define KEY_B 2
#define KEY_SELECT 4
#define KEY_START 8
#define KEY_RIGHT 16
#define KEY_LEFT 32
#define KEY_UP 64
#define KEY_DOWN 128
#define KEY_R 256
#define KEY_L 512
#define EWRAM_CODE
#define EWRAM_BSS
#define IWRAM_CODE
#define ALIGN4 __attribute__((aligned(4)))
#define REG_VCOUNT (*(volatile u16*)0)
#define KEY_ANY 0x03FF
void VBlankIntrWait(void); void key_poll(void); u16 key_curr_state(void); u16 key_hit(u16 k);
void m3_plot(int x, int y, COLOR c); void m3_frame(int l, int t, int r, int b, COLOR c);
void tte_set_ink(int c); void tte_set_pos(int x, int y); void tte_write(const char* s);
#endif

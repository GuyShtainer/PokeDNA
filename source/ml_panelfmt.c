#include <string.h>
#include "ml_panelfmt.h"
#include "rom_maplist.h"
#include "pdna_layout.h"

static void put(char* out, int cap, const char* s) {
  int n = 0;
  if (!out || cap <= 0) return;
  for (; s && s[n] && n < cap - 1 && n < MLF_COLS; n++) out[n] = s[n];
  out[n] = 0;
}

void mlf_cut(char* out, int cap, const char* s, int w) {
  int n = 0, len = 0;
  if (!out || cap <= 0) return;
  if (w > cap - 1) w = cap - 1;
  while (s && s[len]) len++;
  if (w <= 0) { out[0] = 0; return; }
  if (len <= w) { for (; n < len; n++) out[n] = s[n]; }
  else { for (; n < w - 1; n++) out[n] = s[n]; out[n++] = '.'; }
  out[n] = 0;
}

static int itoa_small(char* d, int v) {      /* 0..9999, no libc */
  char t[6]; int n = 0, k = 0;
  if (v < 0) v = 0;
  if (v > 9999) v = 9999;
  do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 5);
  while (n) d[k++] = t[--n];
  return k;
}

void mlf_tabline(char* out, int cap, const char* name, int tab, int ntabs) {
  char b[MLF_LINE + 8];
  int k = 0;
  b[k++] = '<'; b[k++] = ' ';
  char nm[MLF_LINE];
  mlf_cut(nm, (int)sizeof nm, name, 8);         /* the longest tab name ("TREES+ROCKS" is cut) leaves the numbers whole */
  for (int i = 0; nm[i] && k < MLF_COLS; i++) b[k++] = nm[i];
  b[k++] = ' ';
  k += itoa_small(b + k, tab);
  b[k++] = '/';
  k += itoa_small(b + k, ntabs);
  b[k++] = ' '; b[k++] = '>';
  if (k > MLF_COLS) k = MLF_COLS;
  b[k] = 0;
  put(out, cap, b);
}

void mlf_head(char* out, int cap, bool this_map, int n) {
  char b[MLF_LINE + 8];
  int k = 0;
  const char* a = this_map ? "THIS MAP " : "WHOLE GAME ";
  for (; a[k]; k++) b[k] = a[k];
  k += itoa_small(b + k, n);
  if (this_map) { const char* t = " here"; for (int i = 0; t[i]; i++) b[k++] = t[i]; }
  if (k > MLF_COLS) k = MLF_COLS;
  b[k] = 0;
  put(out, cap, b);
}

void mlf_row(char* out, int cap, const char* name, const char* word) {
  char nm[PDNA_A2_NAME + 1];
  if (!out || cap < MLF_LINE) { if (out && cap > 0) out[0] = 0; return; }
  for (int i = 0; i < MLF_COLS; i++) out[i] = ' ';
  mlf_cut(nm, (int)sizeof nm, name, PDNA_A2_NAME);
  for (int i = 0; nm[i]; i++) out[1 + i] = nm[i];
  for (int i = 0; word && word[i] && i < PDNA_A2_STATE; i++) out[PDNA_A2_STATE_COL + i] = word[i];
  out[MLF_COLS] = 0;
}

/* a state word may carry a " +N" tail ("hidden +2"): match the word, not the whole string */
static bool eq(const char* a, const char* b) {
  if (!a || !b) return false;
  size_t n = strlen(b);
  return strncmp(a, b, n) == 0 && (a[n] == 0 || a[n] == ' ');
}

const char* mlf_state(int list, int swkind, const char* state, int* col) {
  int c = MLF_C_WHITE;
  const char* w = PDNA_A2_W_TODAY;
  (void)list;
  if (swkind == ML_SW_FIXED)                         { w = PDNA_A2_W_FIXED; c = MLF_C_GREY; }
  else if (swkind == ML_SW_GIFT_DAILY && eq(state, PDNA_ML_S_TAKEN)) { w = PDNA_A2_W_TODAY; c = MLF_C_AMBER; }
  else if (eq(state, PDNA_ML_S_READY) || eq(state, PDNA_ML_S_HERE)) { w = eq(state, PDNA_ML_S_READY) ? "ready" : "here"; c = MLF_C_GREEN; }
  else if (eq(state, PDNA_ML_S_SHOWN))               { w = "shown"; c = MLF_C_GREEN; }
  else if (eq(state, PDNA_ML_S_HIDDEN))              { w = PDNA_A2_W_HID; c = MLF_C_GREY; }
  else if (eq(state, PDNA_ML_S_TAKEN))               { w = "taken"; c = MLF_C_GREY; }
  else if (eq(state, PDNA_ML_S_BEATEN))              { w = "done"; c = MLF_C_GREY; }
  else if (eq(state, PDNA_ML_S_GATE))                { w = "gate"; c = MLF_C_AMBER; }
  else if (eq(state, PDNA_ML_S_TEMP))                { w = "temp"; c = MLF_C_RED; }
  else if (eq(state, PDNA_ML_S_RESETS))              { w = "reset"; c = MLF_C_RED; }
  else { w = "?"; c = MLF_C_GREY; }
  if (col) *col = c;
  return w;
}

void mlf_detail(char out[4][MLF_LINE], int list, int swkind, const char* state, bool can_edit, bool tree) {
  const char* l0 = ""; const char* l1 = ""; const char* a = PDNA_A2_A_SWITCH;
  const bool done = eq(state, PDNA_ML_S_TAKEN) || eq(state, PDNA_ML_S_BEATEN) || eq(state, PDNA_ML_S_HIDDEN);
  if (swkind >= ML_SW_EXPLAIN_FROM) {
    a = PDNA_A2_A_EXPLAIN;
    switch (swkind) {
      case ML_SW_NO_TEMP:  l0 = PDNA_A2_D_TEMP;      l1 = PDNA_A2_D_NOSWITCH; break;
      case ML_SW_NO_RESET: l0 = PDNA_A2_D_RESET;     l1 = PDNA_A2_D_NOSWITCH; break;
      case ML_SW_NO_GATE:  l0 = PDNA_A2_D_GATE;      l1 = PDNA_A2_D_NOSWITCH; break;
      case ML_SW_FIXED:    l0 = PDNA_A2_D_FIXED;     l1 = PDNA_A2_D_NOSWITCH; break;
      default:             l0 = PDNA_A2_D_STORYGIFT; l1 = PDNA_A2_D_NOSWITCH; break;
    }
  } else {
    switch (swkind) {
      case ML_SW_GIFT_DAILY: if (tree) { l0 = PDNA_A2_D_TREE; l1 = done ? PDNA_A2_D_PICKED_TODAY : PDNA_A2_D_HAS_FRUIT;
                                         a = done ? PDNA_A2_A_REGROW : PDNA_A2_A_MARK_PICKED; break; }
                             l0 = PDNA_A2_D_DAILY; l1 = done ? PDNA_A2_D_GIVEN_TODAY : PDNA_A2_D_CAN_GIVE;
                             a = done ? PDNA_A2_A_AGAIN : PDNA_A2_A_MARK; break;
      case ML_SW_GIFT_ONCE:
      case ML_SW_GIFT_MON:   l0 = PDNA_A2_D_ONCE; l1 = done ? PDNA_A2_D_GIVEN : PDNA_A2_D_NOT_GIVEN;
                             a = done ? PDNA_A2_A_AGAIN : PDNA_A2_A_MARK; break;
      case ML_SW_WARN_OBJECT: l0 = PDNA_A2_D_STORY; l1 = PDNA_A2_D_ASKS; break;
      case ML_SW_WARN_TRAINER_READY:
      case ML_SW_WARN_TRAINER_BEATEN: l0 = PDNA_A2_D_TRAINER; l1 = done ? PDNA_A2_D_BEATEN : PDNA_A2_D_READY; break;
      default:
        if (list == ML_LIST_ITEMS)       { l0 = PDNA_A2_D_ITEM;   l1 = done ? PDNA_A2_D_PICKED : PDNA_A2_D_GROUND; }
        else if (list == ML_LIST_HIDDEN) { l0 = PDNA_A2_D_HIDDEN; l1 = done ? PDNA_A2_D_PICKED : PDNA_A2_D_GROUND; }
        else if (list == ML_LIST_TRAINERS) { l0 = PDNA_A2_D_TRAINER; l1 = done ? PDNA_A2_D_BEATEN : PDNA_A2_D_READY; }
        else                             { l0 = PDNA_A2_D_PERSON;  l1 = done ? PDNA_A2_D_HIDDEN_NOW : PDNA_A2_D_SHOWN; }
        break;
    }
    if (!can_edit) a = PDNA_A2_NOSW;
  }
  put(out[0], MLF_LINE, l0); put(out[1], MLF_LINE, l1); put(out[2], MLF_LINE, ""); put(out[3], MLF_LINE, a);
}

#ifndef BAG_TM_H
#define BAG_TM_H
/* B567-F6 row 10: the columns of a TM/HM row in the bag, shared by pdna_bag.c and the host test. The games
 * draw a "No" sign (or HM), the number, then every name in one column in the normal letter width, the count
 * ending at the pane's edge. nx = the name column of an ordinary row. */
/* The list's columns and rows. The chosen row has Ruby/Sapphire's red box round it, on all three layouts
 * (Guy 2026-12-24: "switch the arrow to a circle around the TM like the game does"). As in the game the box's sides
 * stand one column outside the pane and its corners are open. A row is 10 lines: box line, empty, 7 of letters,
 * empty; the box's lower line is the first line of the next row, so it never touches a letter. */
#define BAG_NAME_DX      1    /* where the names start, from list_x0                              */
#define BAG_COUNT_DX     1    /* the counts end this far before list_x1                           */
#define BAG_ROW_H       10
#define BAG_ROW_TEXT     2    /* the letters' first line within a row                             */
#define BAG_ROWS(h)     (((h) - 1) / BAG_ROW_H)   /* rows in a pane h lines high, the last box line inside */
#define BAG_TM_SIGN_W    7    /* our "No" sign's ink                                              */
#define BAG_TM_SIGN_ADV  8    /* sign + gap; the two digits follow                                */
#define BAG_TM_NUM_END  20    /* the number ends here: sign 8 + two digits of 6                   */
#define BAG_TM_HM_DIGIT 14    /* an HM's single digit, ending where a TM's number ends            */
#define BAG_TM_NAME_DX  25    /* where every move name starts                                     */
#define BAG_TM_COUNT_GAP 3    /* empty columns between a move name and its count, at least        */

/* Where the move name starts. Only a name too wide for the space before the count (count_x) starts further
 * left, by just the missing pixels; it is never drawn tighter and never cut. */
static inline int bag_tm_name_x(int nx, int name_w, int count_x) {
  int x = nx + BAG_TM_NAME_DX;
  int end = count_x - BAG_TM_COUNT_GAP;
  return x + name_w > end ? end - name_w : x;
}
#endif

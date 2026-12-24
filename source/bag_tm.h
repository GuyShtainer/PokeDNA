#ifndef BAG_TM_H
#define BAG_TM_H
/* B567-F6 row 10: the columns of a TM/HM row in the bag, shared by pdna_bag.c and the host test. The games
 * draw a "No" sign (or HM), the number, then every name in one column in the normal letter width, the count
 * ending at the pane's edge. nx = the name column of an ordinary row. */
#define BAG_TM_SIGN_W    7    /* our "No" sign's ink                                              */
#define BAG_TM_SIGN_ADV  8    /* sign + gap; the two digits follow                                */
#define BAG_TM_NUM_END  20    /* the number ends here: sign 8 + two digits of 6                   */
#define BAG_TM_HM_DIGIT 14    /* an HM's single digit, ending where a TM's number ends            */
#define BAG_TM_NAME_DX  22    /* where every move name starts                                     */

/* Where the move name starts. Only a name too wide for the space before the count (count_x) starts further
 * left, by just the missing pixels; it is never drawn tighter and never cut. */
static inline int bag_tm_name_x(int nx, int name_w, int count_x) {
  int x = nx + BAG_TM_NAME_DX;
  return x + name_w > count_x ? count_x - name_w : x;
}
#endif

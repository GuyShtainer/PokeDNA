/* gb_glove: the glove as a sprite on the Game Boy map screens (B522-F, Mode 3).
 * The map is a Mode-3 bitmap with OBJ off; only OBJ tiles 512..1023 exist there and
 * the screens use no sprites, so this module owns the whole OAM while a map is open.
 * The art is the box screen's own glove (boxoam_glove_pal/upload): the ROM's when a
 * Gen-3 ROM is registered, else the drawn one. */
#ifndef GB_GLOVE_H
#define GB_GLOVE_H

/* Palette (bank 13 white, bank 14 orange), then tiles to OBJ tile 512, OBJ on, every
 * other OAM entry hidden. Call once after the Mode-3 shell is open. */
void gbglove_on(void);
/* Sprite so its fingertip lands on (tip_x, tip_y); orange picks bank 14. */
void gbglove_place(int tip_x, int tip_y, int orange);
void gbglove_hide(void);
/* B541: a map dialog (the panel's switch/warning popups draw into the same Mode-3 bitmap) hides the glove and remembers
 * where it stood; gbglove_dialog_end re-places it there (the panel's next erase calls it). No-op when it was not shown. */
void gbglove_dialog_hide(void);
void gbglove_dialog_end(void);
/* B567: the map-list panel was repainted. The glove is put back where it stood unless its 32x32 rectangle touches the panel
 * (or `wide`, the chooser that covers the whole screen): then it stays hidden until a later repaint or place. */
void gbglove_panel(int wide);
/* Hide and clear DCNT_OBJ. Call on every exit of the map. */
void gbglove_off(void);

#endif

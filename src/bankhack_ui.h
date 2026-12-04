#ifndef HH_BANKHACK_UI_H
#define HH_BANKHACK_UI_H

/* (988) BANKHACK an API[398]: Blockieren, Eingabe, Zeichnen (2D-Ersatz).
 * See bankhack_ui.c and bankhack.h. */

struct asb_script;

/* 1 = Raetsel offen oder Ergebnis schon geschoben, 0 = nichts getan. */
int  bankhack_ui_open(struct asb_script *s);
int  bankhack_ui_blocks(struct asb_script *s);
void bankhack_ui_init(void);

#endif

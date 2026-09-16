#ifndef HH_LIST_WIDGET_H
#define HH_LIST_WIDGET_H

#include <stdint.h>

/* (684) The generic list widget's drawer, FUN_8c11d814 (read from the
 * opcode -- Ghidra's text is FPU noise).  The widget (FUN_8c11d350, 0x68
 * bytes, DAT_8c154d60 = the one being drawn): +0 rows, +0x14..+0x20 x y w
 * h (FUN_8c11d41c), +0x24 cursor, +0x38 pulse period, +0x3c mode
 * (FUN_8c11d708: 0 -> 30, 1 -> 15, 2 -> 45 frames; 3 = a highlight object
 * at +0x40 instead of a pulse), +0x44 the font name.  A row (FUN_8c11d458,
 * 0x18 bytes) is kind 1 = one string or kind 2 = "a&b&c" options; +0x10
 * flags, bit 0 = centred in w.
 *
 * Per draw (one per 30 Hz logic tick): modes 0..2 step the pulse counter
 * DAT_8c154d68 to the period, flip DAT_8c154d6c, and set DAT_8c154d64 =
 * 0xff - 120 t (falling) or 0x87 + 120 t (rising), t = counter/period.
 * Row i sits at y + i * (h / rows), x + (w - width)/2 when centred, in the
 * list's font: 0xff787878 grey, the cursor row white with the pulse alpha
 * (FUN_8c0e8460).  Kind-2 rows and mode 3 are not on this port. */

#define LIST_WIDGET_ROWS 8

typedef struct {
    const char *font;
    int x, y, w, h;
    int count, cursor;
    int centred;                    /* the rows' flag bit 0 */
    int mode;                       /* 0/1/2 */
    const char *rows[LIST_WIDGET_ROWS];
} ListWidget;

void list_widget_draw(const ListWidget *l);
void list_widget_reset(void);       /* the pulse from the start (a new list) */

#endif /* HH_LIST_WIDGET_H */

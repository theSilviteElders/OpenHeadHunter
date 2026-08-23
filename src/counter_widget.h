#ifndef COUNTER_WIDGET_H
#define COUNTER_WIDGET_H

/* The counter-widget text system -- ASB API[61]..[70].
 *
 * The DC keeps a table of 0xc38-byte records at 0x8c209820. A record holds a
 * per-glyph position array in its first 0xc00 bytes and a tail of control
 * fields, of which these are ground-truthed:
 *
 *   +0xc04  glyph advance (x step per character)
 *   +0xc08  row height    (y step per line)
 *   +0xc0c  cursor x      \_ FUN_8c047c56 writes both
 *   +0xc10  cursor y      /
 *   +0xc14  column        -- the left margin, in GLYPHS not pixels (API[64])
 *   +0xc18  integer place value = 10^(digits_a - 1)   (API[65])
 *   +0xc1c  fraction place value = 10^digits_b        (API[65])
 *   +0xc20  pad character used for suppressed leading zeros
 *   +0xc30  object type the widget is bound to
 *
 * The API family:
 *   [61] init(charset, 8 ints)      FUN_8c0220a8 -> FUN_8c047d88
 *   [62] set_cursor(slot, x, y)     FUN_8c022140 -> FUN_8c047c56
 *   [63] set_cursor_timed(slot,x,b) FUN_8c022194 -> FUN_8c047c78
 *   [64] set_column(slot, column)   FUN_8c0221e4 -> FUN_8c047ca8
 *   [65] set_digit_scale(slot,a,b)  FUN_8c022228 -> FUN_8c047cbc
 *   [66] newline(slot)              FUN_8c022278 -> FUN_8c047d4e
 *   [67] draw_int(value, slot)      FUN_8c0222ac -> FUN_8c048376
 *   [68] draw_float(value, slot)    FUN_8c0222f0 -> FUN_8c0484a0
 *   [69] draw_string(text, slot)    FUN_8c022334 -> FUN_8c04854a
 *   [70] clear(slot)                FUN_8c022378 -> FUN_8c047ff0
 *
 * Every drawn glyph goes out through FUN_8c048178 -> FUN_8c010744, the
 * PowerVR2 TA vertex primitive. This port instead accumulates the drawn runs
 * and hands them to ui_text_draw_now() from the overlay hook, which resolves
 * the same named font atlas the rest of the 2D layer uses. A run persists
 * until API[70] clears its slot -- that is the DC's own lifetime rule
 * ("zeroes the widget's live glyph count"), not a per-frame expiry.
 *
 * Four of API[61]'s eight integers were placed 2026-08-23 by reading
 * FUN_8c047d88's prologue against the SH-4 ABI (r4..r7 spilled to 40/36/32/28
 * of its own frame, stack arguments from 48 upwards):
 *
 *   args[0]  the slot index -- the widget base is args[0]*0xc38 + 0x8c209820
 *   args[1]  the atlas COLUMN COUNT: cell row = pos / args[1], col = pos % it
 *   args[3]  numerator of the horizontal cell scale (divided by the font's
 *            own u16 at +6 to give the U step)
 *   args[4]  the same for the vertical scale (font u16 at +8)
 *   args[7]  the OBJECT TYPE, stored at +0xc30 -- this is what selects the
 *            font, via (*0x8c24dab8)[type] -> +8 -> +104 -> u16@12 -> the
 *            glyph-metrics table *0x8c238930
 *
 * args[2], args[5] and args[6] are still unplaced.
 *
 * `glyph advance` and `row height` are NOT taken from API[61]'s eight
 * integers: the DC resolves them out of the font's own glyph-metrics table
 * (_DAT_8c238930) in FPU code Ghidra renders unusably. This port takes them
 * from the loaded atlas for the same reason and to the same effect; the
 * eight integers are kept verbatim so a later reading can place them.
 */

#define CW_SLOTS      8
#define CW_MAX_RUNS 192
#define CW_RUN_CHARS 64
#define CW_CELL_MAP  96   /* FUN_8c047b1c's map: ASCII 0x20..0x7f, keyed c-0x20 */

void counter_widget_reset_all(void);

/* API[61]. `args` are the eight integers in script push order. Returns 1 if
 * the slot was accepted. */
int  counter_widget_init(int slot, const char *charset, const int args[8]);

void counter_widget_set_cursor(int slot, int x, int y);          /* [62] */
void counter_widget_set_cursor_timed(int slot, int x, int base); /* [63] */
void counter_widget_set_column(int slot, int column);            /* [64] */
void counter_widget_set_digit_scale(int slot, int a, int b);     /* [65] */
void counter_widget_newline(int slot);                           /* [66] */
void counter_widget_draw_int(int slot, int value);               /* [67] */
void counter_widget_draw_float(int slot, float value);           /* [68] */
void counter_widget_draw_string(int slot, const char *text);     /* [69] */
void counter_widget_clear(int slot);                             /* [70] */

/* Called from ui_text's overlay hook. */
void counter_widget_render(void);

/* Inspection, for the selftest. */
int         counter_widget_active(int slot);
int         counter_widget_run_count(int slot);
const char *counter_widget_run(int slot, int i, int *x, int *y);
int         counter_widget_cursor_x(int slot);
int         counter_widget_cursor_y(int slot);
const char *counter_widget_charset(int slot);
const char *counter_widget_font(int slot);
/* The widget's own char -> atlas-cell map (FUN_8c047b1c). -1 = not drawable. */
int         counter_widget_cell_of(int slot, char c);
void        counter_widget_dump(const char *why);

#endif /* COUNTER_WIDGET_H */

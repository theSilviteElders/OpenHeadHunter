/* Counter-widget text system -- see counter_widget.h for the ROM layout. */

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "counter_widget.h"
#include "ui_text.h"
#include "kamui2.h"

typedef struct {
    int  x, y;
    char text[CW_RUN_CHARS];
} CwRun;

typedef struct {
    int   active;
    char  charset[96];
    signed char cell[CW_CELL_MAP];   /* FUN_8c047b1c's char -> cell map */
    char  font[64];
    int   args[8];

    int   advance;      /* +0xc04 */
    int   row_height;   /* +0xc08 */
    int   cursor_x;     /* +0xc0c */
    int   cursor_y;     /* +0xc10 */
    int   column;       /* +0xc14 */
    int   place_int;    /* +0xc18 */
    int   place_frac;   /* +0xc1c */
    char  pad;          /* +0xc20 */

    CwRun runs[CW_MAX_RUNS];
    int   n_runs;
} CwSlot;

static CwSlot g_cw[CW_SLOTS];

static CwSlot *cw(int slot)
{
    if (slot < 0 || slot >= CW_SLOTS) return NULL;
    return &g_cw[slot];
}

void counter_widget_reset_all(void)
{
    memset(g_cw, 0, sizeof(g_cw));
}

/* The DC's own charset argument: 27 of 28 corpus sites pass "0123456789:"
 * and the 28th the full alphabet. It is what the widget is ALLOWED to draw,
 * so a character outside it is dropped rather than substituted -- the DC has
 * no glyph for it at all. */
/* FUN_8c047b1c, faithfully. A 96-entry map covering ASCII 0x20..0x7f:
 *
 *   map[c - 0x20] = the character's position in the charset string
 *
 * On top of that the DC folds case. It carries a flag that latches on the
 * FIRST cased letter in the string: lowercase first -> 0, uppercase first
 * -> 1. While the flag is 1 every 'A'..'Z' additionally writes map[c]; since
 * the primary key is c-0x20, map[65] is where lowercase 'a' looks, so an
 * uppercase-only charset makes lowercase resolve to the uppercase cells.
 * While the flag is 0 every 'a'..'z' writes map[c - 0x40], which is where
 * uppercase 'A' looks -- the mirror image. Either way a charset that names
 * only one case can still draw both.
 *
 * The DC keeps this in one global scratch buffer (0x8c20bd20) and copies the
 * derived per-character records straight into the widget, so a per-widget
 * copy is the same thing with the scratch step removed. -1 means "this widget
 * draws no such character", the same gate charset_allows() applies. */
static void build_cell_map(CwSlot *w, const char *charset)
{
    for (int i = 0; i < CW_CELL_MAP; i++) w->cell[i] = -1;
    if (!charset) return;

    int fold = -1;
    for (int i = 0; charset[i] && i < CW_CELL_MAP; i++) {
        int c = (unsigned char)charset[i];
        if (fold < 0) {
            if (c >= 'a' && c <= 'z') fold = 0;
            if (c >= 'A' && c <= 'Z') fold = 1;
        }
        if (fold == 0 && c >= 'a' && c <= 'z') {
            int k = c - 0x40;
            if (k >= 0 && k < CW_CELL_MAP) w->cell[k] = (signed char)i;
        } else if (fold == 1 && c >= 'A' && c <= 'Z') {
            if (c < CW_CELL_MAP) w->cell[c] = (signed char)i;
        }
        int k = c - 0x20;
        if (k >= 0 && k < CW_CELL_MAP) w->cell[k] = (signed char)i;
    }
}

int counter_widget_cell_of(int slot, char c)
{
    const CwSlot *w = cw(slot);
    int i = (unsigned char)c - 0x20;
    if (!w || i < 0 || i >= CW_CELL_MAP) return -1;
    return w->cell[i];
}

static int charset_allows(const CwSlot *w, char c)
{
    if (!w->charset[0]) return 1;
    return strchr(w->charset, c) != NULL;
}

static void emit(CwSlot *w, const char *text)
{
    if (!text || !*text) return;

    char filtered[CW_RUN_CHARS];
    int  n = 0;
    for (const char *p = text; *p && n < CW_RUN_CHARS - 1; p++)
        if (charset_allows(w, *p)) filtered[n++] = *p;
    filtered[n] = '\0';
    if (!n) return;

    if (w->n_runs < CW_MAX_RUNS) {
        CwRun *r = &w->runs[w->n_runs++];
        r->x = w->cursor_x;
        r->y = w->cursor_y;
        memcpy(r->text, filtered, (size_t)n + 1);
    }
    /* The cursor advances by the full run either way -- an overflowing run
     * is dropped from the draw list, not from the layout, so the text after
     * it does not slide left. */
    w->cursor_x += n * w->advance;
}

int counter_widget_init(int slot, const char *charset, const int args[8])
{
    CwSlot *w = cw(slot);
    if (!w) return 0;

    memset(w, 0, sizeof(*w));
    w->active = 1;
    snprintf(w->charset, sizeof(w->charset), "%s", charset ? charset : "");
    for (int i = 0; i < 8; i++) w->args[i] = args ? args[i] : 0;

    /* Which font a slot draws with is NOT in API[61]'s arguments. Read out of
     * the ROM 2026-08-23: FUN_8c047d88 stores args[7] at +0xc30 as an OBJECT
     * TYPE, resolves it through the type-descriptor table (*0x8c24dab8)[type]
     * -> +8 -> +104 -> u16 at +12, and uses that as the index into the glyph-
     * metrics table *0x8c238930. The font therefore comes from the widget's
     * bound object type, through two tables that are built at load time and
     * so cannot be read out of the image. Until they can be, the port picks by
     * the shape of the charset, which is the one thing the script does say:
     * 27 of the 28 corpus sites pass digits plus a colon, and one passes a
     * full alphabet -- and COUNTER30.PVR holds exactly 11 glyphs, so the
     * alphabetic site cannot be that atlas. This is a stand-in, not a
     * reading. */
    int has_alpha = 0;
    for (const char *p = charset ? charset : ""; *p; p++)
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) { has_alpha = 1; break; }
    snprintf(w->font, sizeof(w->font), "%s",
             has_alpha ? "FONT_ESTILESMALL" : "COUNTER30");

    /* The charset is a cell ordering -- but a WIDGET-LOCAL one, and it must
     * not be handed to font2d. Ground truth (2026-08-23): FUN_8c047b1c fills
     * a 96-byte scratch map at 0x8c20bd20 with map[c - 0x20] = the character's
     * position in the charset string, and FUN_8c047d88 then turns each
     * position into a cell as row = pos / args[1], col = pos % args[1],
     * copying the resulting UV pair into the widget's own record at
     * widget + i*32 (96 records = the 0..0xc00 sub-array). 0x8c20bd20 is
     * rebuilt from scratch on every init, so the mapping is per-widget state,
     * not a property of the font.
     *
     * Registering it globally was a real bug on this port, and the render
     * measurement is what caught it: the alphabetic site declared 53 cells
     * against COUNTER30.PVR's 11 glyphs, and because a runtime registration
     * beats font2d's table (see charset_for()), it overwrote the correct
     * atlas-derived "1234567890: " map for every other user of that font. */
    build_cell_map(w, charset);
    w->advance    = 12;
    w->row_height = 16;
    w->column     = 0;
    w->place_int  = 1;
    w->place_frac = 10;
    w->pad        = ' ';
    return 1;
}

void counter_widget_set_cursor(int slot, int x, int y)   /* [62] */
{
    CwSlot *w = cw(slot);
    if (!w) return;
    w->cursor_x = x;
    w->cursor_y = y;
}

/* [63]. FUN_8c047c78 writes the same two offsets, but the second as
 * `(int)game_clock - base`. Reproduced literally. Whether +0xc10 is a cursor
 * or a timer base in this call is genuinely unresolved: the newline helper
 * treats it as a cursor, this one as a clock, and API[61] stamps a start/end
 * time pair into the same record. Recorded as the open question it is
 * rather than settled by picking the reading that looks tidier. */
void counter_widget_set_cursor_timed(int slot, int x, int base)
{
    CwSlot *w = cw(slot);
    if (!w) return;
    w->cursor_x = x;
    w->cursor_y = (int)kmyGetFrameCount() - base;
}

void counter_widget_set_column(int slot, int column)     /* [64] */
{
    CwSlot *w = cw(slot);
    if (w) w->column = column;
}

/* [65]. FUN_8c047cbc: place_int starts at 1 and is multiplied by 10
 * (a-1) times; place_frac starts at 10 and is multiplied (b-1) times. */
void counter_widget_set_digit_scale(int slot, int a, int b)
{
    CwSlot *w = cw(slot);
    if (!w) return;
    w->place_int = 1;
    for (int i = (a & 0xff); i > 1; i--) w->place_int *= 10;
    w->place_frac = 10;
    for (int i = (b & 0xff); i > 1; i--) w->place_frac *= 10;
}

/* [66]. FUN_8c047d4e: x back to the margin, y down one row. Note the margin
 * is `column * advance` -- the column is counted in GLYPHS. */
void counter_widget_newline(int slot)
{
    CwSlot *w = cw(slot);
    if (!w) return;
    w->cursor_x = w->column * w->advance;
    w->cursor_y = w->cursor_y + w->row_height;
}

/* FUN_8c048376(widget, value, leading_blank). Fixed-width, right-aligned:
 * digits above the first significant one are drawn as the pad character at
 * +0xc20, not skipped -- which is why the column stays put across values. */
static void format_int(CwSlot *w, int value, int leading_blank, int place,
                       char *out, size_t out_size)
{
    size_t n = 0;
    if (value < 0) {
        if (n + 1 < out_size) out[n++] = '-';
        value = -value;
    }
    int suppress = leading_blank;
    if (value != 0) {
        while (place > 0 && n + 1 < out_size) {
            int d = value / place;
            if (!suppress || d != 0) {
                out[n++] = (char)('0' + d);
                value -= d * place;
                suppress = 0;
            } else {
                out[n++] = w->pad;
            }
            place /= 10;
        }
    } else {
        while (place > 0 && n + 1 < out_size) {
            out[n++] = (place == 1) ? '0' : w->pad;
            place /= 10;
        }
    }
    out[n] = '\0';
}

void counter_widget_draw_int(int slot, int value)        /* [67] */
{
    CwSlot *w = cw(slot);
    if (!w) return;
    char buf[CW_RUN_CHARS];
    format_int(w, value, 1, w->place_int, buf, sizeof(buf));
    emit(w, buf);
}

/* [68]. FUN_8c0484a0 splits the value, calls the integer formatter for the
 * whole part, emits a literal '.', then calls it again for the fraction --
 * with leading-zero suppression OFF, so "1.05" does not print as "1.5". */
void counter_widget_draw_float(int slot, float value)
{
    CwSlot *w = cw(slot);
    if (!w) return;

    int neg = value < 0.0f;
    if (neg) value = -value;
    int whole = (int)value;
    int frac  = (int)((value - (float)whole) * (float)w->place_frac + 0.5f);
    if (frac >= w->place_frac) { frac = 0; whole++; }

    char buf[CW_RUN_CHARS];
    format_int(w, neg ? -whole : whole, 1, w->place_int, buf, sizeof(buf));
    emit(w, buf);
    emit(w, ".");
    format_int(w, frac, 0, w->place_frac / 10, buf, sizeof(buf));
    emit(w, buf);
}

void counter_widget_draw_string(int slot, const char *text)   /* [69] */
{
    CwSlot *w = cw(slot);
    if (w) emit(w, text);
}

/* [70]. FUN_8c047ff0 zeroes the live glyph count and re-primes the polygon
 * header. Here that is: drop every accumulated run. The cursor is NOT reset
 * -- the DC does not touch +0xc0c/+0xc10 there, and CONSOLE.ASB relies on
 * that, clearing once per frame and then setting the cursor itself. */
void counter_widget_clear(int slot)
{
    CwSlot *w = cw(slot);
    if (w) w->n_runs = 0;
}

void counter_widget_render(void)
{
    for (int i = 0; i < CW_SLOTS; i++) {
        const CwSlot *w = &g_cw[i];
        if (!w->active) continue;
        for (int r = 0; r < w->n_runs; r++)
            ui_text_draw_now(w->font, w->runs[r].x, w->runs[r].y,
                             0xffffffffu, w->runs[r].text);
    }
}

int counter_widget_active(int slot)    { const CwSlot *w = cw(slot); return w ? w->active : 0; }
int counter_widget_run_count(int slot) { const CwSlot *w = cw(slot); return w ? w->n_runs : 0; }
int counter_widget_cursor_x(int slot)  { const CwSlot *w = cw(slot); return w ? w->cursor_x : 0; }
int counter_widget_cursor_y(int slot)  { const CwSlot *w = cw(slot); return w ? w->cursor_y : 0; }

const char *counter_widget_font(int slot)
{
    const CwSlot *w = cw(slot);
    return w ? w->font : "";
}

const char *counter_widget_charset(int slot)
{
    const CwSlot *w = cw(slot);
    return w ? w->charset : "";
}

const char *counter_widget_run(int slot, int i, int *x, int *y)
{
    const CwSlot *w = cw(slot);
    if (!w || i < 0 || i >= w->n_runs) return NULL;
    if (x) *x = w->runs[i].x;
    if (y) *y = w->runs[i].y;
    return w->runs[i].text;
}

void counter_widget_dump(const char *why)
{
    for (int i = 0; i < CW_SLOTS; i++) {
        const CwSlot *w = &g_cw[i];
        if (!w->active) continue;
        fprintf(stderr, "[cw] %s -- Platz %d: Zeichensatz='%s' Zeiger=(%d,%d) "
                        "Spalte=%d Stellen=%d/%d Fuellzeichen='%c' %d Laeufe\n",
                why ? why : "", i, w->charset, w->cursor_x, w->cursor_y,
                w->column, w->place_int, w->place_frac,
                w->pad ? w->pad : ' ', w->n_runs);
        for (int r = 0; r < w->n_runs && r < 12; r++)
            fprintf(stderr, "[cw]     (%3d,%3d) \"%s\"\n",
                    w->runs[r].x, w->runs[r].y, w->runs[r].text);
    }
}

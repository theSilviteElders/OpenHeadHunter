/* list_widget.c -- (684) FUN_8c11d814's simple rows; see list_widget.h. */

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "list_widget.h"
#include "kamui2.h"
#include "ui_text.h"
#include "pause_menu.h"

static int   g_counter;             /* DAT_8c154d68 */
static int   g_rising;              /* DAT_8c154d6c */
static int   g_alpha = 0xff;        /* DAT_8c154d64 */
static float g_acc;                 /* the 30 Hz ticks behind a 60 Hz draw */

void list_widget_reset(void) { g_counter = 0; g_rising = 0; g_alpha = 0xff; g_acc = 0.0f; }

static void step(int period)
{
    if (period <= 0) period = 30;
    if (++g_counter >= period) { g_counter = 0; g_rising = !g_rising; }
    float t = (float)g_counter / (float)period;
    g_alpha = g_rising ? (int)(t * 120.0f) + 0x87 : 0xff - (int)(t * 120.0f);
}

static void text(const char *font, float x, float y, int align, uint32_t argb, const char *s)
{
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    char up[96];
    /* the options / Estile atlases carry only capitals */
    if (strncasecmp(font, "font_options", 12) == 0 || strncasecmp(font, "Font_Estile", 11) == 0) {
        size_t k = 0;
        for (const char *c = s; *c && k + 1 < sizeof(up); c++) up[k++] = (char)toupper((unsigned char)*c);
        up[k] = 0;
    } else snprintf(up, sizeof(up), "%s", s);
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, up);
    pause_menu_place_text(vw, vh, x, y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, up);
}

void list_widget_draw(const ListWidget *l)
{
    if (!l || l->count <= 0 || !l->font) return;
    static const int k_period[3] = { 30, 15, 45 };          /* FUN_8c11d708 */
    g_acc += kmyGetDeltaTime() * 30.0f;
    int steps = (int)g_acc; if (steps > 4) steps = 4;
    g_acc -= (float)steps;
    for (int s = 0; s < steps; s++) step(k_period[l->mode >= 0 && l->mode < 3 ? l->mode : 0]);

    int row_h = l->h / l->count;                            /* FUN_8c123b38 = the division */
    for (int i = 0; i < l->count && i < LIST_WIDGET_ROWS; i++) {
        const char *s = l->rows[i];
        if (!s) continue;
        uint32_t argb = (i == l->cursor) ? ((uint32_t)g_alpha << 24) | 0xffffffu : 0xff787878u;
        if (l->centred)
            text(l->font, (float)l->x + (float)l->w * 0.5f, (float)(l->y + i * row_h), PM_ALIGN_C, argb, s);
        else
            text(l->font, (float)l->x, (float)(l->y + i * row_h), PM_ALIGN_L, argb, s);
    }
}

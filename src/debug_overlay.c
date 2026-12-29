#include "camera.h"
#include <stdlib.h>
#include "debug_overlay.h"
#include "kamui2.h"
#include "object.h"
#include "asb_vm.h"
#include <stdio.h>

static int g_enabled = 0;

void debug_overlay_toggle(void)
{
    g_enabled = !g_enabled;
    /* Only pay for the ASB CALL_API trace ring buffer while it's visible. */
    asb_set_trace_overlay_enabled(g_enabled);
}

int debug_overlay_enabled(void) { return g_enabled; }

#define ROW_H 14.0f
#define COL_TEXT_SCALE 1.6f

static float draw_line(float x, float y, uint8_t r, uint8_t g, uint8_t b, const char *s)
{
    kmyDrawText(x, y, COL_TEXT_SCALE, r, g, b, 255, "%s", s);
    return y + ROW_H;
}

static void draw_entity_list(float x, float y, float y_max)
{
    ObjectManager *mgr = objman_get_global();
    y = draw_line(x, y, 255, 220, 80, "-- ENTITIES --");

    int shown = 0;
    int total_active = 0;
    int count = objman_count(mgr);
    for (int i = 0; i < count && y < y_max; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o) continue;
        total_active++;
        char line[96];
        int anim_clip = o->anim ? o->anim_clip : -1;
        /* RM is this port's own visibility gate; DM is the DC's obj+0x1e5
         * draw-path selector (see object.h). They used to be the same field,
         * which is how API[34] ended up hiding things. */
        snprintf(line, sizeof(line),
                 "%3d %-14.14s P%5.0f,%5.0f,%5.0f ST%d RM%d DM%d AN%d",
                 i, o->name[0] ? o->name : "?",
                 o->pos[0], o->pos[1], o->pos[2],
                 o->state, o->render_mode, o->dc_draw_mode, anim_clip);
        uint8_t r = (o->flags & OBJ_FLAG_ACTIVE) ? 200 : 100;
        uint8_t g = (o->flags & OBJ_FLAG_ACTIVE) ? 255 : 100;
        y = draw_line(x, y, r, g, 200, line);
        shown++;
    }
    if (shown == 0)
        draw_line(x, y, 150, 150, 150, "(none)");
    else if (total_active > shown) {
        char more[48];
        snprintf(more, sizeof(more), "... +%d more (truncated)", total_active - shown);
        draw_line(x, y, 150, 150, 150, more);
    }
}

static float draw_script_trace(float x, float y, float y_max)
{
    y = draw_line(x, y, 255, 220, 80, "-- ASB CALL_API TRACE --");

    char lines[16][96];
    int n = asb_get_trace_lines(lines, 16);
    if (n == 0) {
        y = draw_line(x, y, 150, 150, 150, "(no CALL_API executed yet)");
        return y;
    }
    for (int i = 0; i < n && y < y_max; i++)
        y = draw_line(x, y, 180, 220, 255, lines[i]);
    return y;
}

static void draw_script_list(float x, float y, float y_max)
{
    y = draw_line(x, y, 255, 220, 80, "-- ASB SCRIPTS --");

    asb_manager_t *m = asb_get_manager();
    if (!m || m->count == 0) {
        draw_line(x, y, 150, 150, 150, "(none loaded)");
        return;
    }
    for (int i = 0; i < m->count && y < y_max; i++) {
        asb_script_t *sc = m->scripts[i];
        if (!sc) continue;
        char line[96];
        snprintf(line, sizeof(line),
                 "%2d %-24.24s %s%s STK%2d EV%u,%u JT%u",
                 i, sc->name ? sc->name : "?",
                 sc->active ? "A" : "-", sc->yielded ? "Y" : "-",
                 sc->stack_top, sc->event_arg0, sc->event_arg1, sc->jumptable_count);
        uint8_t r = sc->active ? 200 : 120;
        uint8_t g = sc->active ? 255 : 120;
        y = draw_line(x, y, r, g, 150, line);
    }
}

void debug_overlay_draw(void)
{
    int w = 0, h = 0;
    kmyGetDisplayRegionSize(&w, &h);
    if (w <= 0) w = 640;
    if (h <= 0) h = 480;

    {   /* (2008) HH_DRAW_TRACE=<n>: draw calls and triangles every n-th frame, with the eye */
        static int every = -1, k = 0;
        if (every < 0) { const char *e = getenv("HH_DRAW_TRACE"); every = e ? atoi(e) : 0; }
        const Camera *c = camera_get_active();
        if (every > 0 && ++k % every == 0 && c)
            fprintf(stderr, "[draws] Bild %u: %d Aufrufe, %d Dreiecke, %d fps, Auge (%.0f %.0f %.0f) Blick (%.0f %.0f)\n", (unsigned)kmyGetFrameCount(),
                    kmyGetDrawCallCount(), kmyGetTriCount(), kmyGetFPS(), c->pos[0], c->pos[1], c->pos[2], c->target[0] - c->pos[0], c->target[2] - c->pos[2]);
    }
    /* Always-on one-line status strip, top-left. */
    char status[120];
    /* Only mention the texture filter when it is NOT in the correct
     * per-surface mode, so the normal status line stays uncluttered but an
     * A/B override can never be left on unnoticed. */
    static const char *filt[3] = { "", "  FILT:FORCE-BILINEAR", "  FILT:FORCE-POINT" };
    int fo = kmyGetFilterOverride();
    snprintf(status, sizeof(status), "FPS%3d  DRAWCALLS%4d  TRIS%6d  [F1]%s",
             kmyGetFPS(), kmyGetDrawCallCount(), kmyGetTriCount(),
             filt[(fo >= 0 && fo <= 2) ? fo : 0]);
    kmyDrawText(8.0f, 6.0f, COL_TEXT_SCALE, 255, 255, 0, 255, "%s", status);

    if (!g_enabled) return;

    float y_max = (float)h - 8.0f;
    draw_entity_list(8.0f, 24.0f, y_max);
    float trace_end_y = draw_script_trace((float)w * 0.55f, 24.0f, y_max);
    draw_script_list((float)w * 0.55f, trace_end_y + ROW_H, y_max);
}

/* tracer.c -- (1317) the bullet tracers, FUN_8c0f17a8..0x8c0f1b1e; see
 * tracer.h for the ROM reading.  Port differences: the step is the head's
 * last displacement (the ROM keeps the spawn velocity, the same thing for
 * a straight shot), and the tick runs once per rendered frame like the
 * DC's 60-Hz render loop.  Night vision needs no branch here: the level's
 * post-render pass already masks to green (kmyNightVision, (1137)). */
#include "tracer.h"
#include "kamui2.h"

#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define TR_N 30

typedef struct {
    float head[3], tail[3], step[3];
    int   active, done, n, a_head, a_tail, first;
} Tracer;

static Tracer s_tr[TR_N];

int tracer_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_TRACER"); on = !(e && e[0] == '0'); }
    return on;
}

void tracer_reset(void)                                  /* FUN_8c0f17a8 */
{
    for (int i = 0; i < TR_N; i++) s_tr[i].active = 0;
}

int tracer_spawn(const float head[3], const float step[3])   /* FUN_8c0f17d4 */
{
    if (!tracer_enabled()) return -1;
    int i = 0;
    while (i < TR_N && s_tr[i].active) i++;
    if (i >= TR_N) return -1;
    Tracer *t = &s_tr[i];
    memcpy(t->head, head, sizeof t->head);
    memcpy(t->tail, head, sizeof t->tail);
    memcpy(t->step, step, sizeof t->step);
    t->active = 1; t->done = 0; t->n = 0;
    t->a_head = 60; t->a_tail = 60; t->first = 1;
    if (getenv("HH_TRACER_TRACE"))
        fprintf(stderr, "[tracer] %d angelegt bei (%.0f, %.0f, %.0f), Schritt %.1f\n", i, head[0], head[1], head[2],
                (double)sqrtf(step[0] * step[0] + step[1] * step[1] + step[2] * step[2]));
    return i;
}

void tracer_update(int i, const float head[3])          /* FUN_8c0f18f2 */
{
    if (i < 0 || i >= TR_N || !s_tr[i].active) return;
    Tracer *t = &s_tr[i];
    for (int k = 0; k < 3; k++) t->step[k] = head[k] - t->head[k];
    memcpy(t->head, head, sizeof t->head);
    t->n++;
    if (t->first) {                                       /* tail += (head - tail) * 0.7 */
        for (int k = 0; k < 3; k++) t->tail[k] += (head[k] - t->tail[k]) * 0.7f;
        t->first = 0;
    }
}

void tracer_kill(int i)                                  /* port: a spawn the caller takes back */
{
    if (i >= 0 && i < TR_N) s_tr[i].active = 0;
}

void tracer_finish(int i)                                /* FUN_8c0f1b08 */
{
    if (i < 0 || i >= TR_N) return;
    s_tr[i].done = 1;
}

int tracer_active_count(void)
{
    int n = 0;
    for (int i = 0; i < TR_N; i++) n += s_tr[i].active;
    return n;
}

static void tail_step(Tracer *t)
{
    for (int k = 0; k < 3; k++) t->tail[k] += t->step[k];
}

void tracer_draw(void)                                   /* FUN_8c0f19a8 */
{
    if (!tracer_enabled()) return;
    if (getenv("HH_TRACER_TRACE")) { static int said = 0; if (!said++) fprintf(stderr, "[tracer] Zeichentakt laeuft (%d aktiv)\n", tracer_active_count()); }
    int any = 0;
    for (int i = 0; i < TR_N; i++) {
        Tracer *t = &s_tr[i];
        if (!t->active) continue;
        if (!t->done) {
            if (t->n < 6) { if (t->a_tail > 0) t->a_tail -= 12; }
            else { tail_step(t); t->a_tail = 0; t->n--; }
        } else if (t->n == 0) {
            t->active = 0;
        } else {
            if (t->a_tail == 0) { tail_step(t); t->n--; }
            if (t->a_head > 0) t->a_head -= 12;
            if (t->a_tail > 0) t->a_tail -= 12;
        }
        if (t->a_head < 0) t->a_head = 0;
        if (t->a_tail < 0) t->a_tail = 0;
        any = 1;
    }
    if (!any) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    glPushAttrib(GL_ENABLE_BIT | GL_LINE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_CURRENT_BIT);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glLineWidth(2.0f * (float)vh / 480.0f);               /* fr4 = 2.0 in DC pixels */
    glBegin(GL_LINES);
    for (int i = 0; i < TR_N; i++) {
        Tracer *t = &s_tr[i];
        if (!t->active) continue;
        glColor4f(1.0f, 1.0f, 0.4f, (float)t->a_head / 255.0f); glVertex3fv(t->head);   /* 0xffff66 */
        glColor4f(1.0f, 1.0f, 1.0f, (float)t->a_tail / 255.0f); glVertex3fv(t->tail);   /* 0xffffff */
    }
    glEnd();
    glPopAttrib();
    static int tr = -1, k = 0;
    if (tr < 0) tr = getenv("HH_TRACER_TRACE") ? 1 : 0;
    if (tr && (k++ % 10) == 0) {
        for (int i = 0; i < TR_N; i++) if (s_tr[i].active) {
            Tracer *t = &s_tr[i];
            float dx = t->head[0] - t->tail[0], dy = t->head[1] - t->tail[1], dz = t->head[2] - t->tail[2];
            fprintf(stderr, "[tracer] %d: n %d done %d alpha %d/%d Laenge %.0f\n", i, t->n, t->done, t->a_head, t->a_tail,
                    (double)sqrtf(dx * dx + dy * dy + dz * dz));
        }
    }
}

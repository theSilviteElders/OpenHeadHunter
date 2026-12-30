/* follow_job.c -- siehe follow_job.h. */

#include "follow_job.h"
#include "object.h"
#include "camera.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int type; int obj; } FollowJob;

static FollowJob g_jobs[FOLLOW_JOB_MAX];
static int       g_count;

/* Die Position, die der DC aus `[0x8c148848]` in seinen Zwischenpuffer
 * kopiert. Hier direkt geholt -- siehe die benannte Abweichung im Header. */
static int active_camera_pos(float out[3])
{
    Camera *c = camera_get_active();
    if (!c) return 0;
    out[0] = c->pos[0]; out[1] = c->pos[1]; out[2] = c->pos[2];
    return 1;
}

int follow_job_add(int obj_handle)
{
    if (g_count >= FOLLOW_JOB_MAX) {
        fprintf(stderr, "[follow] Warteschlange voll (%d) -- '%d' nicht aufgenommen\n",
                FOLLOW_JOB_MAX, obj_handle);
        return -1;
    }
    if (!objman_get(objman_get_global(), obj_handle)) return -1;
    g_jobs[g_count].type = FOLLOW_JOB_TYPE_CAMERA;
    g_jobs[g_count].obj  = obj_handle;
    return g_count++;
}

void follow_job_cancel(int idx)
{
    int i;
    if (idx < 0 || idx >= g_count) return;
    /* `FUN_8c0a12dc`: den Rest nachruecken, Zaehler minus eins. */
    for (i = idx; i < g_count - 1; i++) g_jobs[i] = g_jobs[i + 1];
    g_count--;
    memset(&g_jobs[g_count], 0, sizeof(g_jobs[g_count]));
}

int follow_job_early(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_FOLLOW_EARLY"); v = e && e[0] == '1'; }
    return v;
}

void follow_job_tick(void)
{
    float p[3];
    int i;
    if (g_count <= 0) return;
    if (!active_camera_pos(p)) return;
    for (i = 0; i < g_count; i++) {
        GameObject *o;
        if (g_jobs[i].type != FOLLOW_JOB_TYPE_CAMERA) continue;
        o = objman_get(objman_get_global(), g_jobs[i].obj);
        if (!o) continue;
        if (follow_job_early()) obj_set_pos(o, p[0], p[1], p[2]);
        else obj_move_late(o, p[0], p[1], p[2]);
        if (getenv("HH_FOLLOW_TRACE"))
            fprintf(stderr, "[follow] '%s' -> (%.0f, %.0f, %.0f) Flags 0x%x\n", o->name, p[0], p[1], p[2], (unsigned)o->flags);
    }
}

int  follow_job_count(void) { return g_count; }
int  follow_job_object(int idx)
{ return (idx >= 0 && idx < g_count) ? g_jobs[idx].obj : -1; }
void follow_job_reset(void) { g_count = 0; memset(g_jobs, 0, sizeof(g_jobs)); }

/* ------------------------------------------------------------------ */

static int g_fj_fail;
static void fj_chk(int ok, const char *what)
{ if (!ok) { g_fj_fail++; fprintf(stderr, "[follow-test] ABWEICHUNG: %s\n", what); } }

void follow_job_selftest(void)
{
    if (!getenv("HH_FOLLOW_TEST")) return;
    g_fj_fail = 0;
    follow_job_reset();

    /* Der Abbruch ist die Haelfte, die der DC-Rumpf genau vorschreibt:
     * Eintrag entfernen, Rest NACHRUECKEN. Ein Test, der nur die Zahl
     * prueft, wuerde ein "letzten an die Luecke schieben" durchgehen
     * lassen -- deshalb wird die REIHENFOLGE geprueft. */
    {
        int i, ids[5];
        for (i = 0; i < 5; i++) { g_jobs[i].type = 0; g_jobs[i].obj = 100 + i; ids[i] = i; }
        g_count = 5;
        (void)ids;
        follow_job_cancel(1);
        fprintf(stderr, "[follow-test] nach Abbruch von 1: %d Eintraege, Objekte %d %d %d %d\n",
                g_count, follow_job_object(0), follow_job_object(1),
                follow_job_object(2), follow_job_object(3));
        fj_chk(g_count == 4, "der Zaehler sinkt um eins");
        fj_chk(follow_job_object(0) == 100 && follow_job_object(1) == 102 &&
               follow_job_object(2) == 103 && follow_job_object(3) == 104,
               "der Rest rueckt in der Reihenfolge nach");
        fj_chk(follow_job_object(4) == -1, "hinter dem Ende steht nichts mehr");
    }

    /* Kontrollen: die Grenzen duerfen nichts tun. */
    {
        int before = follow_job_count();
        follow_job_cancel(-1);
        follow_job_cancel(before);
        follow_job_cancel(999);
        fprintf(stderr, "[follow-test] Kontrolle: drei Abbrueche ausserhalb -> %d (vorher %d)\n",
                follow_job_count(), before);
        fj_chk(follow_job_count() == before, "Abbrueche ausserhalb der Reihe tun nichts");
    }

    /* Kapazitaet: die 41. Aufnahme muss scheitern, nicht ueberlaufen. */
    {
        int i, last = 0;
        follow_job_reset();
        for (i = 0; i < FOLLOW_JOB_MAX; i++) { g_jobs[i].obj = i; }
        g_count = FOLLOW_JOB_MAX;
        last = follow_job_add(0);
        fprintf(stderr, "[follow-test] Kapazitaet %d voll -> add() = %d\n",
                FOLLOW_JOB_MAX, last);
        fj_chk(last == -1, "die Reihe laeuft nicht ueber");
        fj_chk(follow_job_count() == FOLLOW_JOB_MAX, "der Zaehler bleibt stehen");
    }

    /* Und der eigentliche Zweck: ein Tick ohne Kamera darf nicht knallen. */
    follow_job_reset();
    follow_job_tick();
    fj_chk(follow_job_count() == 0, "ein leerer Tick laesst die Reihe leer");

    fprintf(stderr, "[follow-test] %s (%d Abweichungen)\n",
            g_fj_fail ? "FEHLER" : "in Ordnung", g_fj_fail);
}

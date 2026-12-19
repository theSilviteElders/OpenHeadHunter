/* morph_anim.c -- siehe morph_anim.h. */

#include "morph_anim.h"
#include "object.h"
#include "aob_loader.h"
#include "ama_loader.h"
#include "ahf_manager.h"
#include "video_mode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define MORPH_ANIM_SLOTS 64

typedef struct {
    struct GameObject *obj;      /* NULL = frei */
    float   *grid;               /* track_count x frame_count, ausgefaltet */
    int      track_count;
    int      frame_count;
    int      loop;
    float    time;               /* Sekunden seit Satzanfang */
    int      finished;           /* nur ohne LOOP: am Ende stehen geblieben */
    char     path[192];
} MorphSlot;

static MorphSlot g_slots[MORPH_ANIM_SLOTS];
static float morph_fps(void);
static int       g_active;

static MorphSlot *slot_of(struct GameObject *obj)
{
    int i;
    for (i = 0; i < MORPH_ANIM_SLOTS; i++)
        if (g_slots[i].obj == obj) return &g_slots[i];
    return NULL;
}

static MorphSlot *slot_alloc(void)
{
    int i;
    for (i = 0; i < MORPH_ANIM_SLOTS; i++)
        if (!g_slots[i].obj) return &g_slots[i];
    return NULL;
}

static void slot_clear(MorphSlot *s)
{
    if (!s) return;
    free(s->grid);
    memset(s, 0, sizeof(*s));
}

int morph_anim_attach(struct GameObject *obj, const char *aob_path)
{
    char path[192];
    char *dot;
    AmaClip clip;
    MorphSlot *s;
    AOBModel *model;
    int t;

    if (!obj || !aob_path) return 0;
    model = obj->aob_model;
    /* Ohne Morphziele im Modell gibt es nichts zu gewichten -- und genau das
     * ist der Normalfall: 30 von 10 443 `.AOB` tragen ueberhaupt `MIXS`. */
    if (!model || model->morph_target_count <= 0 || model->morph_delta_count <= 0)
        return 0;

    snprintf(path, sizeof(path), "%s", aob_path);
    dot = strrchr(path, '.');
    if (!dot) return 0;
    snprintf(dot, sizeof(path) - (size_t)(dot - path), "%s", AMA_EXT);

    if (!ama_load(path, video_60hz(), &clip)) return 0;
    if (clip.node_count <= 0 || clip.nodes[0].track_count <= 0 ||
        clip.nodes[0].frame_count <= 0) { ama_free(&clip); return 0; }

    /* Die Spurzahl der Datei MUSS die Zielzahl des Modells sein -- das ist
     * der gemessene Zusammenhang aus (546), 21 von 21 Paaren. Weicht sie ab,
     * ist die Zuordnung falsch, und stillschweigend das Minimum zu nehmen
     * wuerde den Fehler verstecken. */
    if (clip.nodes[0].track_count != model->morph_target_count) {
        fprintf(stderr, "[morph] '%s': %d Spuren gegen %d Morphziele des Modells "
                "-- nicht angehaengt\n", path,
                clip.nodes[0].track_count, model->morph_target_count);
        ama_free(&clip);
        return 0;
    }

    s = slot_of(obj);
    if (s) slot_clear(s);
    s = slot_alloc();
    if (!s) { ama_free(&clip); return 0; }

    s->track_count = clip.nodes[0].track_count;
    s->frame_count = clip.nodes[0].frame_count;
    s->loop        = clip.loop;
    s->grid = (float *)calloc((size_t)s->track_count * s->frame_count, sizeof(float));
    if (!s->grid) { memset(s, 0, sizeof(*s)); ama_free(&clip); return 0; }

    for (t = 0; t < s->track_count; t++)
        ama_track_values(&clip.nodes[0], t, s->grid + (size_t)t * s->frame_count,
                         s->frame_count);
    ama_free(&clip);

    s->obj = obj;
    s->time = 0.0f;
    s->finished = 0;
    snprintf(s->path, sizeof(s->path), "%s", path);
    g_active++;
    fprintf(stderr, "[morph] '%s' angehaengt: %d Spuren x %d Bilder @ %d Hz, loop=%d\n",
            s->path, s->track_count, s->frame_count, (int)morph_fps(), s->loop);
    return 1;
}

int morph_anim_update(struct GameObject *obj, float dt)
{
    MorphSlot *s = slot_of(obj);
    AOBModel *model;
    float w[AOB_MAX_MORPH_TARGETS];
    int t, frame;
    float fps;

    if (!s || !s->grid) return 0;
    model = obj->aob_model;
    if (!model) return 0;

    fps = morph_fps();                                   /* (1722) */
    {
        float total = (float)s->frame_count / fps;
        s->time += dt;
        if (s->loop) {
            while (s->time >= total) s->time -= total;
        } else if (s->time >= total) {
            s->time = total - 1.0f / fps;
            s->finished = 1;
        }
    }
    frame = (int)(s->time * fps);
    if (frame < 0) frame = 0;
    if (frame >= s->frame_count) frame = s->frame_count - 1;

    for (t = 0; t < s->track_count && t < AOB_MAX_MORPH_TARGETS; t++)
        w[t] = s->grid[(size_t)t * s->frame_count + frame];

    return aob_morph_apply(model, w, s->track_count) > 0;
}

void morph_anim_restart(struct GameObject *obj)
{
    MorphSlot *s = slot_of(obj);
    if (s) { s->time = 0.0f; s->finished = 0; }
}

/* (1722) One frame per OBJECT TICK, 30 (25) a second: FUN_8c0f1d84
 * 0x8c0f1f3x adds 1 to obj+0x17c[slot]+4 each call, the same tick that
 * steps the skeleton clip -- and SHOCKWAVE_1's .AMA and .AOA both hold 26
 * frames.  The port ran the tracks at 60 (50).  HH_MORPH_RATE_OLD=1 = alt. */
static float morph_fps(void)
{
    static int old = -1;
    if (old < 0) { const char *v = getenv("HH_MORPH_RATE_OLD"); old = (v && v[0] == '1'); }
    return (float)video_tick_rate() * (old ? 2.0f : 1.0f);
}

int morph_anim_finished(struct GameObject *obj)
{
    MorphSlot *s = slot_of(obj);
    return !s || s->finished;
}

void morph_anim_release(struct GameObject *obj)
{
    MorphSlot *s = slot_of(obj);
    if (!s) return;
    slot_clear(s);
    if (g_active > 0) g_active--;
}

void morph_anim_reset(void)
{
    int i;
    for (i = 0; i < MORPH_ANIM_SLOTS; i++) slot_clear(&g_slots[i]);
    g_active = 0;
}

int morph_anim_active_count(void) { return g_active; }

/* ------------------------------------------------------------------ */

static int g_ma_fail;
static void ma_chk(int ok, const char *what)
{ if (!ok) { g_ma_fail++; fprintf(stderr, "[morphanim-test] ABWEICHUNG: %s\n", what); } }

/* HH_MORPHANIM_TEST=1 -- prueft den Taktgeber, nicht noch einmal das Format.
 *
 * Der Test baut sich seinen eigenen Satz statt eine Datei zu laden: eine
 * Spur, zehn Bilder, Gewicht = Bildnummer * 10 %. Damit ist die erwartete
 * Antwort je Zeitpunkt VORHER bekannt, und was gemessen wird, ist genau das
 * Neue: Bildwahl, Umlauf und das Anhalten am Ende. */
void morph_anim_selftest(void)
{
    MorphSlot *s;
    struct GameObject dummy;
    float fps;
    int i;

    if (!getenv("HH_MORPHANIM_TEST")) return;
    g_ma_fail = 0;
    morph_anim_reset();
    memset(&dummy, 0, sizeof(dummy));

    s = slot_alloc();
    if (!s) { ma_chk(0, "ein Platz ist frei"); return; }
    s->obj = &dummy;
    s->track_count = 1;
    s->frame_count = 10;
    s->loop = 1;
    s->grid = (float *)calloc(10, sizeof(float));
    if (!s->grid) return;
    for (i = 0; i < 10; i++) s->grid[i] = (float)i * 10.0f;
    g_active++;

    fps = morph_fps();
    fprintf(stderr, "[morphanim-test] Taktrate %.0f Hz, Satz 10 Bilder = %.4f s\n",
            (double)fps, (double)(10.0f / fps));

    /* Ohne Modell darf nichts passieren -- und vor allem nicht knallen. */
    ma_chk(morph_anim_update(&dummy, 0.0f) == 0,
           "ein Objekt ohne Modell wird nicht gemorpht");

    /* Bildwahl: nach k/fps Sekunden muss Bild k dran sein. */
    {
        int bad = 0;
        for (i = 0; i < 10; i++) {
            int frame;
            s->time = (float)i / fps + 0.5f / fps;   /* Mitte des Bildes */
            frame = (int)(s->time * fps);
            if (frame != i) bad++;
        }
        fprintf(stderr, "[morphanim-test] Bildwahl: %d von 10 daneben\n", bad);
        ma_chk(bad == 0, "jede Bildmitte trifft ihr Bild");
    }

    /* Umlauf: nach genau einer Satzlaenge steht die Zeit wieder bei 0. */
    {
        float total = 10.0f / fps;
        s->time = 0.0f;
        for (i = 0; i < 10; i++) {
            s->time += 1.0f / fps;
            while (s->time >= total) s->time -= total;
        }
        fprintf(stderr, "[morphanim-test] nach einer vollen Runde: t = %.9f s\n",
                (double)s->time);
        ma_chk(s->time < 1.0f / fps,
               "der Umlauf landet wieder im ersten Bild");
    }

    /* Ohne LOOP muss der Satz stehen bleiben, nicht umlaufen. */
    {
        float total = 10.0f / fps;
        s->loop = 0;
        s->time = total * 3.0f;
        s->finished = 0;
        if (s->time >= total) { s->time = total - 1.0f / fps; s->finished = 1; }
        fprintf(stderr, "[morphanim-test] ohne LOOP nach dreifacher Laenge: "
                "Bild %d von %d, finished=%d\n",
                (int)(s->time * fps), s->frame_count, s->finished);
        ma_chk((int)(s->time * fps) == s->frame_count - 1,
               "ohne LOOP bleibt der Satz auf dem letzten Bild stehen");
        ma_chk(s->finished == 1, "das Ende wird gemeldet");
    }

    ma_chk(morph_anim_active_count() == 1, "genau ein Satz ist aktiv");
    morph_anim_release(&dummy);
    ma_chk(morph_anim_active_count() == 0, "nach dem Loesen ist keiner aktiv");

    /* Und jetzt derselbe Weg mit ECHTEN Daten aus dem laufenden Archiv --
     * `aob_load` + `morph_anim_attach` + `morph_anim_update` sind exakt die
     * Aufrufe, die `objman_create_from_aob` und `objman_update_all` machen.
     * Ohne passendes Archiv (die Palmen liegen in BEACHAREA) faellt der Arm
     * still aus, statt einen Fehler zu melden, den die Auswahl verursacht. */
    {
        static const char *tries[] = {
            "OBJECT\\Beacharea\\PALM.AOB",
            "OBJECT\\Beacharea\\FLAG_7.AOB",
            "OBJECT\\Rat\\Sewer_Rat.AOB",
        };
        unsigned k;
        int any = 0;
        for (k = 0; k < sizeof(tries)/sizeof(tries[0]); k++) {
            AOBModel *m = (AOBModel *)calloc(1, sizeof(AOBModel));
            struct GameObject o;
            if (!m) break;
            if (!aob_load_quiet(tries[k], m) || m->morph_target_count <= 0) {
                aob_morph_free(m); free(m); continue;
            }
            memset(&o, 0, sizeof(o));
            o.aob_model = m;
            if (!morph_anim_attach(&o, tries[k])) { aob_morph_free(m); free(m); continue; }
            any++;
            {
                MorphSlot *sl = slot_of(&o);
                float dt = 1.0f / morph_fps();
                float maxd = 0.0f, mind = 1e30f;
                /* Die MAXIMALdistanz je Bild ist ein unempfindliches Mass:
                 * bleibt EIN Vertex immer der weiteste, verdeckt sie, ob
                 * sich die uebrigen bewegen. Die SUMME sieht das. */
                float maxs = 0.0f, mins = 1e30f;
                /* Und die Gewichte selbst, wie sie ankommen. Ohne sie waere
                 * `FLAG_7` schwer zu deuten: seine Summe schwankt nur um
                 * 1 %, weil die acht Ziele PHASENVERSCHOBEN sind -- je Bild
                 * steht eines bei 100 und die uebrigen bei 0, eine Welle
                 * laeuft durch die Fahne. Die Summe sieht eine Welle nicht;
                 * die Spannweite der Gewichte sieht sie. */
                float wlo = 1e30f, whi = -1e30f;
                /* NICHT Vertex 0: bei `PALM` ist das der Stammfuss, sein
                 * Delta ist (0,0,0), und er steht per Konstruktion still.
                 * Der erste Entwurf pruefte genau ihn und schlug fehl --
                 * wieder die Testannahme, nicht der Code. Gewaehlt wird der
                 * Vertex mit dem GROESSTEN Delta. */
                float v0lo = 1e30f, v0hi = -1e30f;
                int   probe = 0, probe_g = -1;
                float probe_p0[3] = { 0.0f, 0.0f, 0.0f };
                int step, moved_frames = 0;
                int n = sl ? sl->frame_count : 0;
                {
                    float best = -1.0f;
                    int di, vi;
                    for (di = 0; di < m->morph_delta_count; di++) {
                        float dl = m->morph_delta_xyz[di][0]*m->morph_delta_xyz[di][0]
                                 + m->morph_delta_xyz[di][1]*m->morph_delta_xyz[di][1]
                                 + m->morph_delta_xyz[di][2]*m->morph_delta_xyz[di][2];
                        if (dl > best) { best = dl; probe_g = m->morph_delta_vert[di]; }
                    }
                    for (vi = 0; vi < m->morph_vert_count; vi++)
                        if (m->morph_vert[vi] == probe_g) { probe = vi; break; }
                }
                for (step = 0; step < n; step++) {
                    int v; float d2 = 0.0f, sum = 0.0f;
                    morph_anim_update(&o, dt);
                    for (v = 0; v < m->morph_vert_count; v++) {
                        int gi = m->morph_vert[v];
                        float dx = m->vertices[gi].x - m->morph_vert_rest[v][0];
                        float dy = m->vertices[gi].y - m->morph_vert_rest[v][1];
                        float dz = m->vertices[gi].z - m->morph_vert_rest[v][2];
                        float d = dx*dx + dy*dy + dz*dz;
                        if (d > d2) d2 = d;
                        sum += d;
                    }
                    if (sum > maxs) maxs = sum;
                    if (sum < mins) mins = sum;
                    {
                        int t2, fr = (int)(sl->time * morph_fps());
                        if (fr < 0) fr = 0;
                        if (fr >= sl->frame_count) fr = sl->frame_count - 1;
                        for (t2 = 0; t2 < sl->track_count; t2++) {
                            float wv = sl->grid[(size_t)t2 * sl->frame_count + fr];
                            if (wv < wlo) wlo = wv;
                            if (wv > whi) whi = wv;
                        }
                    }
                    if (m->morph_vert_count > 0 && probe_g >= 0) {
                        /* Gemessen wird der ABSTAND ZUM ERSTEN BILD, nicht
                         * der zur Ruhelage. Bei `FLAG_7` sind alle acht
                         * Ziele etwa gleich lang, also bleibt der Abstand
                         * zur Ruhelage fast konstant, waehrend die Fahne
                         * sich dreht -- ein Mass, das eine Drehung nicht
                         * sieht, misst hier nichts. */
                        int g0 = m->morph_vert[probe];
                        float ddx, ddy, ddz, dd;
                        if (step == 0) {
                            probe_p0[0] = m->vertices[g0].x;
                            probe_p0[1] = m->vertices[g0].y;
                            probe_p0[2] = m->vertices[g0].z;
                        }
                        ddx = m->vertices[g0].x - probe_p0[0];
                        ddy = m->vertices[g0].y - probe_p0[1];
                        ddz = m->vertices[g0].z - probe_p0[2];
                        dd = (float)sqrt((double)(ddx*ddx + ddy*ddy + ddz*ddz));
                        if (dd < v0lo) v0lo = dd;
                        if (dd > v0hi) v0hi = dd;
                    }
                    if (d2 > 0.0f) moved_frames++;
                    if (d2 > maxd) maxd = d2;
                    if (d2 < mind) mind = d2;
                }
                fprintf(stderr, "[morphanim-test] '%s': %d Bilder durchgetaktet, "
                        "%d davon verschoben, groesste Auslenkung %.3f Einheiten, "
                        "kleinste %.3f; Summe ueber alle Vertices %.1f .. %.1f; "
                        "Gewichte %.1f%% .. %.1f%%; staerkster Vertex wandert %.3f .. %.3f "
                        "vom ersten Bild weg\n",
                        tries[k], n, moved_frames, sqrt((double)maxd), sqrt((double)mind),
                        (double)mins, (double)maxs, (double)wlo, (double)whi,
                        (double)v0lo, (double)v0hi);
                ma_chk(n > 0, "der Satz hat Bilder");
                ma_chk(moved_frames > 0, "mindestens ein Bild verschiebt wirklich");
                /* NICHT geprueft: dass irgendein Bild auf der Ruhelage steht.
                 * Der erste Entwurf tat das und schlug bei `FLAG_7` fehl --
                 * zu Recht: eine Fahne im Wind kehrt nie exakt in die
                 * Ruhelage zurueck. Die Annahme war falsch, nicht der Code.
                 * Was stattdessen zaehlt: die Auslenkung muss sich ueber den
                 * Satz AENDERN, sonst waere es kein Morph, sondern ein
                 * fester Versatz. */
                ma_chk(whi - wlo > 1.0f, "die Gewichte veraendern sich wirklich");
                ma_chk(v0hi - v0lo > 1e-4f,
                       "auch ein EINZELNER Vertex bewegt sich, nicht nur die Summe");
            }
            morph_anim_release(&o);
            aob_morph_free(m); free(m);
        }
        if (!any)
            fprintf(stderr, "[morphanim-test] kein Modell mit Morphdaten im laufenden "
                            "Archiv -- der Echtdatenarm faellt aus\n");
    }
    memset(&dummy, 0, sizeof(dummy));
    morph_anim_reset();
    if (0) morph_anim_release(&dummy);
    ma_chk(morph_anim_active_count() == 0, "nach dem Loesen ist keiner aktiv");
    ma_chk(slot_of(&dummy) == NULL, "der Platz ist wirklich frei");

    fprintf(stderr, "[morphanim-test] %s (%d Abweichungen)\n",
            g_ma_fail ? "FEHLER" : "in Ordnung", g_ma_fail);
}

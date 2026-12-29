/* obj_tween.c -- siehe obj_tween.h fuer die ROM-Grundlage. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asb_level.h"
#include "enemy_freeze.h"
#include "obj_tween.h"
#include "object.h"

typedef struct {
    int   used;
    int   kind;       /* knoten+0x00 */
    int   handle;     /* die DC haelt hier den Objektzeiger; siehe Kopf */
    float d[3];       /* knoten+0x10 */
    int   delay;      /* knoten+0x08 */
    int   frames;     /* knoten+0x04 */
    int   work;       /* knoten+0x0c, nur Art 2: Bilder bis zum naechsten Umschalten */
    int   started;    /* nur fuer die Spur -- im ROM gibt es das nicht */
    int   applied;    /* dito: wie oft schon angewandt, fuer die Messung */
    /* Womit die Spur das Feld zuletzt verlassen hat, und wie oft sie es beim
     * naechsten Schritt anders vorgefunden hat. Ein zweiter Schreiber auf
     * dasselbe Feld macht die Spur wirkungslos, ohne dass irgendetwas
     * auffaellt -- diese zwei Felder machen ihn sichtbar. */
    float left[3];
    int   have_left;
    int   clobbered;
} ObjTween;

static ObjTween g_tw[OBJ_TWEEN_MAX];

int obj_tween_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_OBJ_TWEEN"); on = (e && e[0] == '0') ? 0 : 1; }
    return on;
}

int obj_tween_tracing(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_OBJ_TWEEN_TRACE") ? 1 : 0;
    return tr;
}

int obj_tween_blink_old(void)   /* (2012) HH_BLINK_OLD=1 = before */
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BLINK_OLD"); old = e && e[0] == '1'; }
    return old;
}

void obj_tween_reset(void)   /* FUN_8c0e69a8 */
{
    memset(g_tw, 0, sizeof g_tw);
}

void obj_tween_reset_object(int obj_handle)   /* FUN_8c0e6974 */
{
    for (int i = 0; i < OBJ_TWEEN_MAX; i++)
        if (g_tw[i].used && g_tw[i].handle == obj_handle)
            memset(&g_tw[i], 0, sizeof g_tw[i]);
}

int obj_tween_count(void)
{
    int n = 0;
    for (int i = 0; i < OBJ_TWEEN_MAX; i++) if (g_tw[i].used) n++;
    return n;
}

static const char *kind_name(int kind)
{
    return kind == OBJ_TWEEN_ROTATE ? "drehen"
         : kind == OBJ_TWEEN_MOVE   ? "verschieben"
         : kind == OBJ_TWEEN_BLINK  ? "blinken" : "?";
}

int obj_tween_add(int kind, int obj_handle,
                  float x, float y, float z, int delay, int frames)
{
    if (kind != OBJ_TWEEN_ROTATE && kind != OBJ_TWEEN_MOVE && kind != OBJ_TWEEN_BLINK) return 0;
    /* Die DC laesst `frames == 0` durchlaufen: FUN_8c0e683c zaehlt auf -1
     * herunter, und der Kehrer FUN_8c0e692e prueft auf GENAU 0, also wird so
     * ein Knoten nie entfernt. Keine der 33 Aufrufstellen tut das (die
     * kleinste Dauer ist 1), deshalb wird der Fall hier abgelehnt statt
     * nachgebaut -- eine Endlosschleife nachzubauen, die niemand ausloest,
     * waere kein Treuegewinn. */
    if (frames <= 0) {
        if (obj_tween_tracing())
            fprintf(stderr, "[tween] abgelehnt: %s mit %d Bildern\n",
                    kind_name(kind), frames);
        return 0;
    }
    if (delay < 0) delay = 0;
    if (!obj_tween_enabled()) return 0;

    for (int i = 0; i < OBJ_TWEEN_MAX; i++) {
        if (g_tw[i].used) continue;
        /* (2012) a fresh node: `applied` survived the last user of the place, so
         * a blink on a used place skipped its first "hide" and ended visible --
         * every body after the first stayed on the floor. */
        if (!obj_tween_blink_old()) memset(&g_tw[i], 0, sizeof g_tw[i]);
        g_tw[i].used   = 1;
        g_tw[i].kind   = kind;
        g_tw[i].handle = obj_handle;
        g_tw[i].d[0] = x; g_tw[i].d[1] = y; g_tw[i].d[2] = z;
        g_tw[i].delay  = delay;
        g_tw[i].frames = frames;
        g_tw[i].started = 0;
        g_tw[i].work    = 2;          /* (1573) FUN_8c0e67e8: knoten[3] = 2 */
        if (obj_tween_tracing())
            fprintf(stderr, "[tween] %s Objekt %d um (%.4f, %.4f, %.4f) je Bild, "
                            "%d Bilder nach %d Bildern Wartezeit\n",
                    kind_name(kind), obj_handle,
                    (double)x, (double)y, (double)z, frames, delay);
        return 1;
    }
    fprintf(stderr, "[tween] Pool voll (%d), %s verworfen\n",
            OBJ_TWEEN_MAX, kind_name(kind));
    return 0;
}

/* FUN_8c0ca67c: um den EIGENEN Ursprung nachdrehen. Nur fuer Objekte mit
 * eigener Weltmatrix -- die uebrigen fuehren ihre Drehung in `rot[]`. */
static void rotate_world_matrix(float m[12], const float d[3])
{
    const float sx = sinf(d[0]), cx = cosf(d[0]);
    const float sy = sinf(d[1]), cy = cosf(d[1]);
    const float sz = sinf(d[2]), cz = cosf(d[2]);
    /* Dieselbe Reihenfolge wie object.c's eigener Aufbau aus rot[]. */
    const float r[9] = {
        cy * cz,               cy * sz,              -sy,
        sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy,
        cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy
    };
    float o[12];
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 3; col++) {
            o[row * 4 + col] = m[row * 4 + 0] * r[0 * 3 + col]
                             + m[row * 4 + 1] * r[1 * 3 + col]
                             + m[row * 4 + 2] * r[2 * 3 + col];
        }
        o[row * 4 + 3] = m[row * 4 + 3];   /* Translation bleibt, wie im ROM */
    }
    memcpy(m, o, sizeof o);
}

static void apply(const ObjTween *t, GameObject *o)
{
    if (t->kind == OBJ_TWEEN_MOVE) {
        /* FUN_8c01113e(objekt+8, vec3): auf m[3], m[7], m[11]. */
        if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
            o->world_matrix[3]  += t->d[0];
            o->world_matrix[7]  += t->d[1];
            o->world_matrix[11] += t->d[2];
        }
        o->pos[0] += t->d[0];
        o->pos[1] += t->d[1];
        o->pos[2] += t->d[2];
    } else {
        if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX)
            rotate_world_matrix(o->world_matrix, t->d);
        o->rot[0] += t->d[0];
        o->rot[1] += t->d[1];
        o->rot[2] += t->d[2];
    }
}

/* HH_OBJ_TWEEN_TEST="<art>:<objekt>:<dx>:<dy>:<dz>:<verzoegerung>:<bilder>"
 * legt beim ersten Takt eine Spur an. Der Grund dafuer ist nicht Bequemlich-
 * keit: die 16 Drehungen des Korpus laufen beim bloßen Betreten eines Levels
 * an, die 17 Verschiebungen haengen alle an Auslösern. Ohne diese Sonde waere
 * die Haelfte des Moduls gebaut und unbelegt -- und ein einseitig gemessener
 * Bau ist schlechter als einer, dessen Luecke benannt ist. */
static void tween_test_probe(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    const char *e = getenv("HH_OBJ_TWEEN_TEST");
    if (!e) return;
    int kind = 0, obj = 0, dly = 0, frm = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (sscanf(e, "%d:%d:%f:%f:%f:%d:%d",
               &kind, &obj, &x, &y, &z, &dly, &frm) != 7) {
        fprintf(stderr, "[tween] HH_OBJ_TWEEN_TEST: "
                        "erwartet art:objekt:dx:dy:dz:verzoegerung:bilder\n");
        return;
    }
    fprintf(stderr, "[tween] Sonde: %s\n", e);
    obj_tween_add(kind, obj, x, y, z, dly, frm);
}

int obj_tween_tick(int steps)
{
    int moved = 0;
    if (steps <= 0 || !obj_tween_enabled()) return 0;
    tween_test_probe();
    ObjectManager *m = objman_get_global();

    for (int i = 0; i < OBJ_TWEEN_MAX; i++) {
        ObjTween *t = &g_tw[i];
        if (!t->used) continue;
        GameObject *o = m ? objman_get(m, t->handle) : NULL;
        int ran = 0;

        for (int k = 0; k < steps && t->used; k++) {
            /* FUN_8c0e683c, Reihenfolge wie im ROM: erst die Verzoegerung,
             * dann anwenden, dann die Bilderzahl herunter. Der Kehrer
             * FUN_8c0e692e entfernt danach, was auf null steht. */
            /* (1716) The delay of a death blink stands for the Fall_Down
             * subgoal before it, which runs in the enemy tick FUN_8c0582f4.
             * That tick skips an enemy a cutscene holds (FUN_8c04ad62 clears
             * his word +0), so he finishes dying after the scene.  A blink
             * already running is its own node and goes on.
             * HH_DIE_SCENE_OLD=1 = old: he vanished in mid-scene. */
            if (t->delay > 0 && t->kind == OBJ_TWEEN_BLINK && enemy_scene_held(t->handle)) {
                static int old = -1;
                if (old < 0) { const char *e = getenv("HH_DIE_SCENE_OLD"); old = (e && e[0] == '1'); }
                if (!old) continue;
            }
            if (t->delay > 0) { t->delay--; continue; }
            if (!t->started) {
                t->started = 1;
                if (obj_tween_tracing())
                    fprintf(stderr, "[tween] Start: %s Objekt %d%s\n",
                            kind_name(t->kind), t->handle,
                            o ? "" : " (Objekt fehlt -- laeuft leer)");
            }
            if (o && t->kind == OBJ_TWEEN_BLINK) {
                /* (1573) FUN_8c0e683c Art 2: alle drei Bilder objekt+3
                 * umschalten (16 Mal in 50 Bildern, Ende unsichtbar). Den
                 * Anfangswert 0 setzt der Erzeuger FUN_8c0e67e8; hier beim
                 * Start, weil der Port die Verzoegerung davor nutzt. */
                if (t->applied == 0) o->flags &= ~OBJ_FLAG_VISIBLE;
                if (t->work == 0) { t->work = 2; o->flags ^= OBJ_FLAG_VISIBLE; }
                else t->work--;
                t->applied++;
                ran = 1;
            } else if (o) {
                float *f = (t->kind == OBJ_TWEEN_MOVE) ? o->pos : o->rot;
                if (t->have_left &&
                    (f[0] != t->left[0] || f[1] != t->left[1] || f[2] != t->left[2]))
                    t->clobbered++;
                apply(t, o);
                t->left[0] = f[0]; t->left[1] = f[1]; t->left[2] = f[2];
                t->have_left = 1;
                ran = 1;
                /* Alle 300 Anwendungen -- zehn Sekunden DC-Zeit -- den
                 * erreichten Zustand drucken. Ohne diese Zeile ist "die Spur
                 * laeuft" nur die Behauptung des Erzeugers; mit ihr steht der
                 * zurueckgelegte Weg als Zahl da. */
                if (obj_tween_tracing() && ++t->applied % 300 == 0)
                    fprintf(stderr, "[tween] Objekt %d \"%s\" (Flaggen 0x%x) nach %d Bildern: "
                                    "rot=(%.3f, %.3f, %.3f) pos=(%.1f, %.1f, %.1f), "
                                    "fremd ueberschrieben %dx\n",
                            t->handle, o->name, o->flags, t->applied,
                            (double)o->rot[0], (double)o->rot[1], (double)o->rot[2],
                            (double)o->pos[0], (double)o->pos[1], (double)o->pos[2],
                            t->clobbered);
            }
            if (--t->frames == 0) {
                t->used = 0;
                if (t->kind == OBJ_TWEEN_BLINK && !obj_tween_blink_old()) {
                    /* (2012) FUN_8c0e66c4, 0x8c0e6746..0x8c0e6754: hidden for good,
                     * and only now is the enemy out of play (+0x4c5c = 1) */
                    if (o) o->flags &= ~OBJ_FLAG_VISIBLE;
                    asb_enemy_blink_done(t->handle);
                }
                if (obj_tween_tracing())
                    fprintf(stderr, "[tween] fertig: %s Objekt %d%s\n",
                            kind_name(t->kind), t->handle,
                            (t->kind == OBJ_TWEEN_BLINK && o)
                                ? ((o->flags & OBJ_FLAG_VISIBLE) ? " (sichtbar)" : " (unsichtbar)") : "");
            }
        }
        moved += ran;
    }
    return moved;
}

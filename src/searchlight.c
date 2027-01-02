/* searchlight.c -- siehe searchlight.h fuer die Grundwahrheit. */

#include "searchlight.h"
#include "object.h"
#include "glow_pool.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

typedef struct {
    int   used;
    int   mode;        /* +0x30 */
    int   alive;       /* +0x34 */
    float point[3];    /* +0x38 -- Zielpunkt */
    int   target;      /* +0x44 -- objman-Griff des Zielobjekts, oder -1 */
    float size;        /* +0x64 */
    int   fx_obj;      /* +0x70 -- objman-Griff des FX-Modells, oder -1 */
    int   beam_obj;    /* +0x48 -- das Objekt, das API[556] zuletzt bekam */
    float aim_yaw;     /* +0x4c -- die laufende Ausrichtung */
    float aim_pitch;   /* +0x50 */
    float reach_max;   /* +0x68 -- maximale Reichweite */
    float reach;       /* +0x6c -- laufende Reichweite */
    float origin[3];   /* +0x78..+0x80 -- zuletzt gesehener Ort des Helden */
    float trigger;     /* +0x84 -- Ausloesezeitstempel, in Sekunden */
    float yaw;         /* +0x54 */
    float pitch;       /* +0x58 */
    float yaw_half;    /* +0x5c */
    float pitch_half;  /* +0x60 */
} SearchlightSlot;

static SearchlightSlot g_slot[SEARCHLIGHT_MAX];
static int g_count;             /* DAT_8c151e3c */
static int g_fx_type = -1;      /* _DAT_8c2d39b0 */
static int g_lightmap = -1;     /* _DAT_8c2d39e4 */

void searchlight_reset_all(void)
{
    memset(g_slot, 0, sizeof(g_slot));
    for (int i = 0; i < SEARCHLIGHT_MAX; i++)
        { g_slot[i].target = -1; g_slot[i].fx_obj = -1; g_slot[i].beam_obj = -1; }
    g_count = 0;
    g_fx_type = -1;
    g_lightmap = -1;
}

/* API[553] / FUN_8c0e4208 */
void searchlight_init(int fx_type, int lightmap)
{
    /* Der DC setzt den Zaehler auf 0 und nullt 0x30 Byte hinter der
     * Tabelle -- also: der Vorrat faengt bei jedem [553] von vorn an. Die
     * schon angelegten Objekte raeumt er dabei NICHT weg; dieser Port tut
     * dasselbe und laesst sie stehen, damit die Abweichung nicht in eine
     * Richtung geht, die der DC nicht kennt. */
    memset(g_slot, 0, sizeof(g_slot));
    for (int i = 0; i < SEARCHLIGHT_MAX; i++)
        { g_slot[i].target = -1; g_slot[i].fx_obj = -1; g_slot[i].beam_obj = -1; }
    g_count    = 0;
    g_fx_type  = fx_type;
    g_lightmap = lightmap;
    fprintf(stderr, "[searchlight] init: FX-Typ=%d Lightmap=%d, Vorrat geleert\n",
            g_fx_type, g_lightmap);
}

int searchlight_fx_type(void)  { return g_fx_type; }
int searchlight_lightmap(void) { return g_lightmap; }

/* API[554] / FUN_8c0e4264 */
int searchlight_spawn(int mode, const float pos[3], float size, int fx_obj)
{
    if (g_count >= SEARCHLIGHT_MAX) {
        fprintf(stderr, "[searchlight] Vorrat voll (%d) -- kein Platz\n", SEARCHLIGHT_MAX);
        return -1;
    }
    int i = g_count++;
    SearchlightSlot *s = &g_slot[i];
    memset(s, 0, sizeof(*s));           /* der DC nullt die vollen 0x88 */
    s->used   = 1;
    s->alive  = 1;                      /* +0x34 = 1 */
    s->mode   = mode;                   /* +0x30 */
    s->size   = size;                   /* +0x64 */
    s->fx_obj = fx_obj;                 /* +0x70 */
    s->target   = -1;
    s->beam_obj = -1;
    s->reach     = SEARCHLIGHT_REACH_INIT;   /* +0x6c, fldi1 bei 0x8c0e4328 */
    s->reach_max = SEARCHLIGHT_REACH_MAX;    /* +0x68, Literal 0x8c0e440c  */
    if (pos) { s->point[0] = pos[0]; s->point[1] = pos[1]; s->point[2] = pos[2]; }

    /* Das FX-Objekt steht dort, wo der Strahl seinen Ursprung hat. Der DC
     * setzt seine Position nicht hier -- FUN_8c09934a legt es am Ursprung
     * an, und die Ausrichtung macht FUN_8c0e4584. Dieser Port setzt sie
     * auf den Startpunkt, damit ueberhaupt etwas an einer sinnvollen
     * Stelle steht; das ist eine ABWEICHUNG und keine Grundwahrheit. */
    ObjectManager *mgr = objman_get_global();
    if (mgr && fx_obj >= 0 && fx_obj < mgr->count) {
        GameObject *o = mgr->slots[fx_obj];
        if (o) { o->pos[0] = s->point[0]; o->pos[1] = s->point[1]; o->pos[2] = s->point[2]; }
    }

    /* Die Vertexzahl steht dabei, weil "FX-Objekt 66" auch ein Objekt ohne
     * Geometrie sein kann -- derselbe blinde Fleck wie beim Bankhack. */
    int nv = -1;
    if (mgr && fx_obj >= 0 && fx_obj < mgr->count) {
        GameObject *o = mgr->slots[fx_obj];
        if (o && o->aob_model) nv = o->aob_model->vertex_count;
    }
    fprintf(stderr, "[searchlight] Platz %d: Modus %d, Groesse %.2f (Radius %.0f), "
                    "Start (%.0f, %.0f, %.0f), FX-Objekt %d (Vertices %d)\n",
            i, mode, size, searchlight_radius(i),
            s->point[0], s->point[1], s->point[2], fx_obj, nv);
    return i;
}

/* API[555] / FUN_8c0e4512 */
void searchlight_set_target(int slot, int obj)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !g_slot[slot].used) return;
    g_slot[slot].target = obj;
    if (obj <= 0) return;               /* `if (+0x44 != 0)` -- Punkt bleibt */

    ObjectManager *mgr = objman_get_global();
    if (!mgr || obj >= mgr->count) return;
    GameObject *o = mgr->slots[obj];
    if (!o) return;
    /* FUN_8c09aeb2(obj + 8, &punkt) -- die Translation aus der Objektmatrix.
     * Dieser Port fuehrt die Weltposition in `pos`, also von dort. */
    g_slot[slot].point[0] = o->pos[0];
    g_slot[slot].point[1] = o->pos[1];
    g_slot[slot].point[2] = o->pos[2];
}

/* (1760) API[558] / FUN_8c0e43d8 (on), FUN_8c0e441c (off): +0x34 gates the
 * whole per-frame tick, and the FX model's visibility byte obj+3 follows. */
void searchlight_set_enabled(int slot, int on)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !g_slot[slot].used) return;
    g_slot[slot].alive = on ? 1 : 0;
    ObjectManager *mgr = objman_get_global();
    int fx = g_slot[slot].fx_obj;
    GameObject *o = (mgr && fx >= 0 && fx < mgr->count) ? mgr->slots[fx] : NULL;
    if (!o) return;
    if (on) o->flags |= OBJ_FLAG_VISIBLE;
    else    o->flags &= ~OBJ_FLAG_VISIBLE;
}

int   searchlight_count(void) { return g_count; }
int   searchlight_alive(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].alive : 0; }
int   searchlight_mode(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].mode : -1; }
float searchlight_size(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].size : 0.0f; }
int   searchlight_fx_obj(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].fx_obj : -1; }
int   searchlight_target(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].target : -1; }
const float *searchlight_point(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX && g_slot[slot].used) ? g_slot[slot].point : NULL; }

float searchlight_radius(int slot)
{
    /* KORRIGIERT (todo.md 532): +0x64 * +0x6c * 1150, nicht +0x64^2.
     * Siehe die Herleitung im Header. */
    if (slot < 0 || slot >= SEARCHLIGHT_MAX) return 0.0f;
    return g_slot[slot].size * g_slot[slot].reach * SEARCHLIGHT_RADIUS_SCALE;
}

/* ------------------------------------------------------------------
 * API[556] / FUN_8c0e4584 -- der Richtungsloeser. Grundwahrheit im Header.
 */

static SearchlightHideFn g_hide_fn;
void searchlight_set_hide_fn(SearchlightHideFn fn) { g_hide_fn = fn; }

/* Die drei Konstanten stehen als Literale bei 0x8c0e44b4/b8/bc im ROM --
 * float-2pi, float-pi, float--pi, nicht die double-Werte. */
#define SL_2PI  6.2831854820251465f
#define SL_PI   3.1415927410125732f

/* FUN_8c0e4450(fr4 = a, fr5 = b): d = b - a, dann erst nach unten, dann
 * nach oben gewickelt. Die Reihenfolge ist die des ROMs. */
float searchlight_angle_delta(float a, float b)
{
    float d = b - a;
    while (d >  SL_PI) d -= SL_2PI;
    while (d < -SL_PI) d += SL_2PI;
    return d;
}

/* FUN_8c0a7ae8: |b - a|, ueber fipr + fsqrt. */
static float sl_dist(const float a[3], const float b[3])
{
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* acos(dy / D). ABWEICHUNG, benannt: der DC laesst `__in_acoss` den
 * Bereichsfehler behandeln (errno 0x44c/0x44d) und rechnet mit dem, was
 * herauskommt; hier wird das Argument geklemmt, damit ein NaN nicht in
 * die Winkelfelder laeuft. Unterscheiden kann sich das nur dort, wo der
 * DC selbst kein Ergebnis hat. */
static float sl_incl(const float p[3], const float target[3])
{
    float d = sl_dist(p, target);
    if (d == 0.0f) return 0.0f;
    float c = (target[1] - p[1]) / d;
    if (c >  1.0f) c =  1.0f;
    if (c < -1.0f) c = -1.0f;
    return acosf(c);
}

static float sl_yaw(const float p[3], const float target[3])
{
    return atan2f(target[0] - p[0], target[2] - p[2]);   /* +Z ist 0 */
}

int searchlight_aim(int slot, int obj, const float origin[3],
                    const float *tx, const float *ty, const float *tz,
                    int frames)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX) return 0;
    SearchlightSlot *s = &g_slot[slot];

    /* Der DC nullt +0x5c und +0x60 als ERSTES, noch vor jedem Test --
     * die halben Spannen sind also auch nach einem Fruehausstieg 0. */
    s->yaw_half   = 0.0f;
    s->pitch_half = 0.0f;

    int solved = 0;
    if (origin && tx && ty && tz && frames > 0) {
        float acc[3] = { origin[0], origin[1], origin[2] };  /* r15+44 */
        float p[3]   = { origin[0], origin[1], origin[2] };  /* r15+32 */

        float yaw0 = sl_yaw(p, s->point);
        float inc0 = sl_incl(p, s->point);
        float dmin = 0.0f, dmax = 0.0f;
        float nmin = inc0, nmax = inc0;

        /* Bild 0 ist der Startpunkt selbst; die Schleife faengt bei 1 an. */
        for (int i = 1; i < frames; i++) {
            acc[0] += tx[i];                /* FUN_8c0a78f0: dst += src */
            acc[1] += ty[i];
            acc[2] += tz[i];
            p[0] = acc[0]; p[1] = acc[1]; p[2] = acc[2];

            float yaw = sl_yaw(p, s->point);
            float inc = sl_incl(p, s->point);

            float dd = searchlight_angle_delta(yaw0, yaw);
            if (dd   > dmax) dmax = dd;
            if (dmin > dd)   dmin = dd;
            if (nmin > inc)  nmin = inc;
            if (inc  > nmax) nmax = inc;
        }

        float centre = (yaw0 + dmin)
                     + 0.5f * searchlight_angle_delta(yaw0 + dmin, yaw0 + dmax);
        s->yaw        = centre;
        s->yaw_half   = fabsf(searchlight_angle_delta(centre + dmin,
                                                      centre + dmax)) * 0.5f;
        s->pitch      = (nmax + nmin) / 2.0f;
        s->pitch_half = fabsf(nmax - nmin) / 2.0f;
        solved = 1;
    }

    /* Der gemeinsame Schluss -- der DC laeuft hier auch nach beiden
     * Fruehausstiegen durch. */
    s->beam_obj = obj;
    if (g_hide_fn) g_hide_fn(obj);
    return solved;
}

float searchlight_yaw(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].yaw : 0.0f; }
float searchlight_pitch(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].pitch : 0.0f; }
float searchlight_yaw_half(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].yaw_half : 0.0f; }
float searchlight_pitch_half(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].pitch_half : 0.0f; }
int   searchlight_beam_obj(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].beam_obj : -1; }

/* ------------------------------------------------------------------
 * Die Ausrichtung je Bild -- die erste Haelfte von FUN_8c0e4ac6.
 * Grundwahrheit im Header.
 */

/* FUN_8c0e44c0(fr4 = a, fr5 = b, fr6 = limit): wrap(b - a), auf |limit|
 * geklemmt und dabei mit dem Vorzeichen von limit versehen -- der DC
 * rechnet `(d/|d|) * limit`, nicht `sign(d)*|limit|`. */
static float sl_clamp_delta(float a, float b, float limit)
{
    float d = searchlight_angle_delta(a, b);
    float ad = fabsf(d);
    if (ad > fabsf(limit)) {
        if (ad == 0.0f) return 0.0f;
        d = (d / ad) * limit;
    }
    return d;
}

void searchlight_set_origin(int slot, const float o[3])
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !o) return;
    g_slot[slot].origin[0] = o[0];
    g_slot[slot].origin[1] = o[1];
    g_slot[slot].origin[2] = o[2];
}
const float *searchlight_origin(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].origin : NULL; }

void searchlight_set_mode_bits(int slot, int mode)
{ if (slot >= 0 && slot < SEARCHLIGHT_MAX) g_slot[slot].mode = mode; }

void searchlight_set_trigger(int slot, float t)
{ if (slot >= 0 && slot < SEARCHLIGHT_MAX) g_slot[slot].trigger = t; }

int searchlight_aim_tick(int slot, float now,
                         const float *beam_pos, const float *target_pos,
                         int target_has_clip)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX) return 0;
    SearchlightSlot *s = &g_slot[slot];
    if (!s->alive) return 0;                    /* +0x34 == 0 -> Platz uebersprungen */

    if (target_pos) {
        /* Ein Ziel MIT Clip loescht das Bit: dann treibt dessen eigene
         * Animation die Ausrichtung, nicht dieser Loeser. */
        if (target_has_clip) s->mode &= ~SEARCHLIGHT_MODE_AIM;
        /* FUN_8c09aeb2(ziel + 8, +0x38): der Zielpunkt folgt dem Objekt. */
        s->point[0] = target_pos[0];
        s->point[1] = target_pos[1];
        s->point[2] = target_pos[2];
    }

    /* A -- die Peilung vom festen Ursprung, in die Huelle geklemmt. */
    float ay = sl_yaw(s->origin, s->point);
    float ap = sl_incl(s->origin, s->point);
    ay = s->yaw   + sl_clamp_delta(s->yaw,   ay, s->yaw_half);
    ap = s->pitch + sl_clamp_delta(s->pitch, ap, s->pitch_half);

    /* B -- die Peilung vom Strahlobjekt, oder der Leerlaufschwenk. */
    float by, bp;
    if (beam_pos) {
        by = sl_yaw(beam_pos, s->point);
        bp = sl_incl(beam_pos, s->point);
    } else {
        by = s->yaw   + s->yaw_half   * sinf(now / SEARCHLIGHT_SWEEP_YAW_PERIOD);
        bp = s->pitch + s->pitch_half * cosf(now / SEARCHLIGHT_SWEEP_PITCH_PERIOD);
    }

    float dt = now - s->trigger;                /* +0x84 */

    /* KORREKTUR (todo.md 530). Modusbit 3 schaltet die Ausrichtung nicht
     * AB -- es waehlt einen anderen Zweig. Der DC springt bei geloeschtem
     * Bit nach 0x8c0e5118, und dort steht `+0x4c = B_gier; +0x50 =
     * B_neig`: der Platz uebernimmt B unmittelbar, ohne Zeitplan.
     * Gesetztes Bit heisst also nicht "an", sondern "mit Zeitplan". */
    if (!(s->mode & SEARCHLIGHT_MODE_AIM)) {
        s->aim_yaw   = by;
        s->aim_pitch = bp;
        return 1;
    }

    if (dt < SEARCHLIGHT_LOCK_IN) {
        s->aim_yaw   = by + 2.0f * dt * searchlight_angle_delta(by, ay);
        s->aim_pitch = bp + 2.0f * dt * (ap - bp);
    } else if (dt < SEARCHLIGHT_LOCK_HOLD) {
        s->aim_yaw   = ay;
        s->aim_pitch = ap;
    } else if (dt < SEARCHLIGHT_LOCK_OUT) {
        float k = dt - SEARCHLIGHT_LOCK_MID;
        s->aim_yaw   = ay + k * searchlight_angle_delta(ay, by);
        s->aim_pitch = ap + k * (bp - ap);
    } else {
        s->aim_yaw   = by;
        s->aim_pitch = bp;
    }
    return 1;
}

float searchlight_trigger(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].trigger : 0.0f; }
float searchlight_aim_yaw(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].aim_yaw : 0.0f; }
float searchlight_aim_pitch(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].aim_pitch : 0.0f; }

/* ------------------------------------------------------------------
 * Der Erfassungstest -- 0x8c0e5282..0x8c0e533e. Grundwahrheit im Header.
 */
static SearchlightRayFn g_ray_fn;
void searchlight_set_ray_fn(SearchlightRayFn fn) { g_ray_fn = fn; }

float searchlight_cone_cos(int slot)
{
    /* Der DC normalisiert (1, size*0.5, 0) und liest die x-Komponente.
     * Genau das steht hier, nicht die aequivalente Kosinusformel --
     * damit ein size von 0 dasselbe gibt wie dort (naemlich 1.0). */
    float h = searchlight_size(slot) * 0.5f;
    return 1.0f / sqrtf(1.0f + h * h);
}

static int searchlight_dir_rom(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_SEARCHLIGHT_DIR"); v = !(e && e[0] == '0'); }
    return v;
}

/* (1760) 0x8c0e55fc..0x8c0e5822: the FX cone's matrix is
 * Ry(yaw) * Rx(pitch) * diag(size*reach*0.6, reach*0.6, size*reach*0.6) and
 * its place is the light. */
void searchlight_place_fx(int slot)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !g_slot[slot].used || !searchlight_dir_rom()) return;
    const SearchlightSlot *s = &g_slot[slot];
    ObjectManager *mgr = objman_get_global();
    GameObject *o = (mgr && s->fx_obj >= 0 && s->fx_obj < mgr->count) ? mgr->slots[s->fx_obj] : NULL;
    if (!o) return;
    float k[3];
    searchlight_fx_scale(slot, k);
    float sa = sinf(s->aim_pitch), ca = cosf(s->aim_pitch), sb = sinf(s->aim_yaw), cb = cosf(s->aim_yaw);
    float *m = o->world_matrix;
    m[0] =  cb * k[0];  m[1] = sa * sb * k[1];  m[2]  = ca * sb * k[2];  m[3]  = s->point[0];
    m[4] = 0.0f;        m[5] = ca * k[1];       m[6]  = -sa * k[2];      m[7]  = s->point[1];
    m[8] = -sb * k[0];  m[9] = sa * cb * k[1];  m[10] = ca * cb * k[2];  m[11] = s->point[2];
    o->flags |= OBJ_FLAG_USE_WORLD_MATRIX;
    for (int i = 0; i < 3; i++) o->pos[i] = s->point[i];
    obj_world_matrix_to_nodes(o);                /* (2098) */
}

/* (2098) 0x8c0e4bdc..0x8c0e4c18: a lamp object WITHOUT a clip gets the matrix
 * FUN_8c09a69c(pitch, yaw, 0) -- the ship's spotlights turn with their beam.
 * HH_SEARCHLIGHT_LAMP_OLD=1 = alt (they stood still). */
void searchlight_turn_lamp(int slot)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_SEARCHLIGHT_LAMP_OLD"); old = e && e[0] == '1'; }
    if (old || slot < 0 || slot >= SEARCHLIGHT_MAX || !g_slot[slot].used) return;
    const SearchlightSlot *s = &g_slot[slot];
    ObjectManager *mgr = objman_get_global();
    GameObject *o = (mgr && s->target >= 0 && s->target < mgr->count) ? mgr->slots[s->target] : NULL;
    if (!o || !o->aob_model || o->anim) return;
    float sa = sinf(s->aim_pitch), ca = cosf(s->aim_pitch), sb = sinf(s->aim_yaw), cb = cosf(s->aim_yaw);
    const float m[12] = { cb, sa * sb, ca * sb, o->pos[0],  0.0f, ca, -sa, o->pos[1],  -sb, sa * cb, ca * cb, o->pos[2] };
    memcpy(o->world_matrix, m, sizeof m);
    o->flags |= OBJ_FLAG_USE_WORLD_MATRIX;
    obj_world_matrix_to_nodes(o);
}

void searchlight_aim_direction(int slot, float out[3])
{
    if (!out) return;
    float y = searchlight_aim_yaw(slot);
    float p = searchlight_aim_pitch(slot);
    float sp = sinf(p);
    /* (1760) 0x8c0e517c..0x8c0e51c6: the beam is the turned vector
     * (0, -L, 0) -- the light looks along its local -Y.  yaw/pitch are measured
     * from the aim object UP to the light, so the beam is their negative.
     * The port sent it into the ceiling (28 units) and no camera ever saw
     * Jack.  HH_SEARCHLIGHT_DIR=0 = alt. */
    float k = searchlight_dir_rom() ? -1.0f : 1.0f;
    out[0] = k * sp * sinf(y);
    out[1] = k * cosf(p);
    out[2] = k * sp * cosf(y);
}

int searchlight_detect(int slot, const float hero[3], const float *dir)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !hero) return 0;
    SearchlightSlot *s = &g_slot[slot];

    float d[3];
    if (dir) { d[0] = dir[0]; d[1] = dir[1]; d[2] = dir[2]; }
    else     searchlight_aim_direction(slot, d);

    /* v = normalize(held - lichtfleck) */
    float v[3] = { hero[0] - s->point[0], hero[1] - s->point[1],
                   hero[2] - s->point[2] };
    float len = sqrtf(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    if (len == 0.0f) return 0;
    v[0] /= len; v[1] /= len; v[2] /= len;

    float dot = d[0]*v[0] + d[1]*v[1] + d[2]*v[2];
    if (!(dot > searchlight_cone_cos(slot))) return 0;   /* ausserhalb des Kegels */

    /* FUN_8c0470da(welt, +0x38, v, 3, &treffer), dann:
     * erfasst = |held - +0x38| <= |treffer - +0x38|. Der Abstand des
     * Helden IST `len`. */
    if (!g_ray_fn) return 1;                 /* ABWEICHUNG, siehe Header */
    float hit = g_ray_fn(s->point, v, len);   /* (1257) ROM: Ende = Held (0x8c2e1a64) */
    if (hit < 0.0f) return 1;                /* nichts im Weg */
    return !(len > hit);
}

/* ------------------------------------------------------------------
 * Erfassung und Reichweite -- 0x8c0e5496..0x8c0e5646. Header hat die
 * Grundwahrheit.
 */
static SearchlightCaughtFn g_caught_fn;
void searchlight_set_caught_fn(SearchlightCaughtFn fn) { g_caught_fn = fn; }

/* FUN_8c0e4190. Der DC multipliziert die Rate mit DAT_8c147b44, und das
 * steht im Abbild auf 1.0 -- also ein reiner Schritt. */
void searchlight_approach(float *value, float target, float rate)
{
    if (!value) return;
    if (target > *value) {
        *value += rate;
        if (*value > target) *value = target;
    } else {
        *value -= rate;
        if (target > *value) *value = target;
    }
}

void searchlight_set_reach_max(int slot, float m)
{ if (slot >= 0 && slot < SEARCHLIGHT_MAX) g_slot[slot].reach_max = m; }
float searchlight_reach_max(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].reach_max : 0.0f; }
float searchlight_reach(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].reach : 0.0f; }
const float *searchlight_last_seen(int slot)
{ return (slot >= 0 && slot < SEARCHLIGHT_MAX) ? g_slot[slot].origin : NULL; }

void searchlight_update_reach(int slot, float ray_len)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX) return;
    SearchlightSlot *s = &g_slot[slot];
    float target = (ray_len / SEARCHLIGHT_REACH_UNIT) * SEARCHLIGHT_REACH_FILL;
    searchlight_approach(&s->reach, target, SEARCHLIGHT_REACH_RATE);
    if (s->reach > s->reach_max) s->reach = s->reach_max;
}

int searchlight_capture(int slot, float now, const float hero[3], int detected)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX || !hero || !detected) return 0;
    SearchlightSlot *s = &g_slot[slot];

    /* Was der Strahl nicht erreicht, sieht er auch nicht. */
    float dx = hero[0] - s->point[0];
    float dy = hero[1] - s->point[1];
    float dz = hero[2] - s->point[2];
    float d  = sqrtf(dx*dx + dy*dy + dz*dz);
    if (!(s->reach * SEARCHLIGHT_REACH_SCALE > d)) return 0;

    s->origin[0] = hero[0];             /* +0x78 = zuletzt gesehener Ort */
    s->origin[1] = hero[1];
    s->origin[2] = hero[2];

    float dt = now - s->trigger;
    /* VIER aufeinanderfolgende if, kein else if -- bei grossem dt gewinnt
     * das letzte. Genau so steht es im ROM. */
    if (SEARCHLIGHT_CATCH_FRESH > dt && g_caught_fn) g_caught_fn(slot, hero);
    if (dt > SEARCHLIGHT_LOCK_IN)   s->trigger = now - 0.6f;
    if (dt > SEARCHLIGHT_LOCK_MID)  s->trigger = (dt - SEARCHLIGHT_LOCK_MID) * 0.5f
                                               + now - 0.5f;
    if (dt > SEARCHLIGHT_LOCK_OUT)  s->trigger = now;
    return 1;
}

/* ------------------------------------------------------------------
 * Das Bild: FX-Skalierung und Leuchtvorrat. Header hat die Grundwahrheit.
 */
void searchlight_fx_scale(int slot, float out[3])
{
    if (!out) return;
    float sz = searchlight_size(slot);
    float r  = searchlight_reach(slot);
    out[0] = sz * r * SEARCHLIGHT_FX_SCALE;
    out[1] =      r * SEARCHLIGHT_FX_SCALE;   /* die Laengsachse: +Y */
    out[2] = sz * r * SEARCHLIGHT_FX_SCALE;
}

void searchlight_build_glow(int slot)
{
    if (slot < 0 || slot >= SEARCHLIGHT_MAX) return;
    float rad = searchlight_radius(slot);

    /* EIN Vorrat, zwei Schreiber (todo.md 533): der DC schreibt hier an
     * `platz = scheinwerferplatz`, waehrend `API[239]` ueber den
     * suchenden Erzeuger geht. Deshalb glow_pool_write() und nicht
     * glow_pool_add(). */
    GlowSlot g;
    memset(&g, 0, sizeof(g));
    g.active   = 1;
    g.lightmap = g_lightmap;                 /* *(u16 *)0x8c2d39e4 */
    /* Der DC legt hier &platz ab -- einen Zeiger auf den
     * Scheinwerferplatz, dessen +0x0c/+0x1c/+0x2c die Translationsspalte
     * der Strahlmatrix sind. Dieser Port fuehrt keine Matrix am Platz und
     * reicht deshalb -1 herein: die Position setzt der Aufrufer. Benannte
     * ABWEICHUNG, keine Uebersetzung. */
    /* (2098) The entry's object is never null there, so the pool's tick adds
     * the rate (0x8c095b60): 70.8 + 80 = 150.8 is what gets drawn.  With -1 the
     * port skipped it and the spot was less than half as strong. */
    {   static int old = -1;
        if (old < 0) { const char *e = getenv("HH_SEARCHLIGHT_RATE_OLD"); old = e && e[0] == '1'; }
        g.obj  = old ? -1 : GLOW_FIXED; }
    g.radius   = rad;
    /* Der DC rechnet 1.0/x ohne Test; bei x == 0 kaeme dort eine
     * Unendlichkeit heraus. Hier steht 0, damit sie nicht weiterlaeuft --
     * an genau der Stelle, an der der DC selbst kein Ergebnis hat. */
    g.uv_scale = (rad != 0.0f) ? (1.0f / rad) : 0.0f;
    g.value    = SEARCHLIGHT_GLOW_VALUE;
    g.life     = SEARCHLIGHT_GLOW_LIFE;
    g.age      = 0;
    g.rate     = SEARCHLIGHT_GLOW_RATE;
    g.accel    = 0.0f;
    const float *p = searchlight_point(slot);
    if (p) {
        /* (1760) 0x8c0e5840..0x8c0e58dc: at the far end of the beam,
         * reach * 1000 along it from the light */
        float d[3];
        searchlight_aim_direction(slot, d);
        float l = searchlight_dir_rom() ? g_slot[slot].reach * SEARCHLIGHT_REACH_UNIT : 0.0f;
        for (int i = 0; i < 3; i++) g.pos[i] = p[i] + d[i] * l;
    }
    glow_pool_write(slot, &g);
}

const GlowSlot *searchlight_glow(int slot)
{ return glow_pool_slot(slot); }

void searchlight_dump(const char *why)
{
    fprintf(stderr, "[searchlight] %s: %d Platz/Plaetze, FX-Typ=%d Lightmap=%d\n",
            why ? why : "", g_count, g_fx_type, g_lightmap);
    for (int i = 0; i < g_count; i++)
        fprintf(stderr, "[searchlight]   %d: Modus %d Groesse %.2f Ziel %d FX %d "
                        "Punkt (%.0f, %.0f, %.0f)\n",
                i, g_slot[i].mode, g_slot[i].size, g_slot[i].target, g_slot[i].fx_obj,
                g_slot[i].point[0], g_slot[i].point[1], g_slot[i].point[2]);
}

/* ------------------------------------------------------------------ */
static int g_hide_count;
static void sl_test_hide(int obj) { (void)obj; g_hide_count++; }
static float sl_test_ray_near(const float f[3], const float d[3], float l)
{ (void)f; (void)d; (void)l; return 50.0f; }
static float sl_test_ray_far(const float f[3], const float d[3], float l)
{ (void)f; (void)d; (void)l; return 500.0f; }
static int g_caught_count;
static void sl_test_caught(int slot, const float h[3])
{ (void)slot; (void)h; g_caught_count++; }

void searchlight_selftest(void)
{
    if (!getenv("HH_SEARCHLIGHT_TEST")) return;

    SearchlightSlot saved[SEARCHLIGHT_MAX];
    memcpy(saved, g_slot, sizeof(saved));
    int c0 = g_count, t0 = g_fx_type, l0 = g_lightmap;

    /* 1. Der Radius ist QUADRATISCH in der Groesse. Zwei Werte, weil ein
     *    einzelner mit jeder Formel vereinbar waere -- 0.6 und 1.5 sind
     *    genau die beiden, die im Korpus vorkommen. */
    float p[3] = { 100.0f, 200.0f, 300.0f };
    g_count = 0;
    int a = searchlight_spawn(0, p, 0.6f, -1);
    int b = searchlight_spawn(1, p, 1.5f, -1);
    /*    KORRIGIERT (532): der Radius ist `groesse * REICHWEITE * 1150`,
     *    nicht `groesse^2 * 1150`. Der alte Arm war gruen, weil er die
     *    Behauptung aus (214) gegen sich selbst geprueft hat -- zwei
     *    Zahlen aus einer Formel bestaetigen die Formel nicht. Deshalb
     *    misst dieser Arm jetzt an ZWEI Reichweiten: bei gleicher Groesse
     *    muss sich der Radius mit der Reichweite mitbewegen, und genau das
     *    kann die alte Formel nicht. */
    float r06_1 = searchlight_radius(a);          /* Reichweite 1.0 */
    g_slot[a].reach = 4.5f;
    float r06_45 = searchlight_radius(a);         /* Reichweite 4.5 */
    g_slot[a].reach = SEARCHLIGHT_REACH_INIT;
    fprintf(stderr, "[searchlight-test] Radius: 0.6 bei Reichweite 1.0 -> %.0f, "
                    "bei 4.5 -> %.0f, 1.5 bei 1.0 -> %.0f  %s\n",
            r06_1, r06_45, searchlight_radius(b),
            (a == 0 && b == 1 &&
             r06_1  > 689.0f  && r06_1  < 691.0f  &&    /* 0.6*1.0*1150 */
             r06_45 > 3104.0f && r06_45 < 3106.0f &&    /* 0.6*4.5*1150 */
             searchlight_radius(b) > 1724.0f &&
             searchlight_radius(b) < 1726.0f)           /* 1.5*1.0*1150 */
                ? "groesse * reichweite * 1150 (alt waeren 414 gewesen)"
                : "ABWEICHUNG");

    /* 2. Zehn Plaetze, und der elfte faellt durch. Der Kontrollarm ist der
     *    zehnte: ohne ihn waere "voll" auch mit einer kleineren Kapazitaet
     *    vereinbar. */
    g_count = 0;
    int last = -2, over = -2;
    for (int i = 0; i < SEARCHLIGHT_MAX; i++) last = searchlight_spawn(0, p, 1.0f, -1);
    over = searchlight_spawn(0, p, 1.0f, -1);
    fprintf(stderr, "[searchlight-test] Kapazitaet: 10. Platz -> %d, 11. -> %d  %s\n",
            last, over,
            (last == SEARCHLIGHT_MAX - 1 && over == -1)
                ? "zehn, aus dem Adressabstand hergeleitet" : "ABWEICHUNG");

    /* 3. API[555] mit 0 loescht das Ziel, laesst den Punkt aber stehen --
     *    der DC schreibt den Punkt nur im Nicht-Null-Zweig. Zwei Arme, weil
     *    genau das der Unterschied ist. */
    g_count = 0;
    int s3 = searchlight_spawn(0, p, 1.0f, -1);
    searchlight_set_target(s3, 0);
    const float *pt = searchlight_point(s3);
    float keep = pt ? pt[0] : -1.0f;
    int   tgt0 = searchlight_target(s3);
    fprintf(stderr, "[searchlight-test] Ziel 0: Griff %d, Punkt x=%.0f (Start 100)  %s\n",
            tgt0, keep,
            (tgt0 == 0 && keep > 99.0f && keep < 101.0f)
                ? "Griff gesetzt, Punkt unberuehrt" : "ABWEICHUNG");

    /* ---- API[556], der Richtungsloeser --------------------------- */

    /* 4. Der Winkelabstand wickelt. Der Kontrollarm ist das Paar ohne
     *    Naht: waere `wrap` ein blosses `b - a`, faende Arm 4a nichts. */
    float w_seam  = searchlight_angle_delta(3.0f, -3.0f);
    float w_plain = searchlight_angle_delta(0.1f,  0.3f);
    fprintf(stderr, "[searchlight-test] Wickel: (3.0 -> -3.0) = %.4f, "
                    "(0.1 -> 0.3) = %.4f  %s\n", w_seam, w_plain,
            (w_seam > 0.28f && w_seam < 0.29f &&
             w_plain > 0.19f && w_plain < 0.21f)
                ? "+0.2832 statt -6.0, und der Kontrollfall bleibt 0.2"
                : "ABWEICHUNG");

    /* 5. Es ist acos, nicht asin: ein Ziel SENKRECHT UEBER dem
     *    Scheinwerfer gibt Neigung 0 (Polarwinkel von +Y). asin haette
     *    hier pi/2 geliefert -- der Arm druckt beide, damit der
     *    Unterschied im Log steht und nicht nur in der Zusage. */
    g_count = 0;
    float up[3] = { 0.0f, 100.0f, 0.0f };
    float zero3[3] = { 0.0f, 0.0f, 0.0f };
    float t0f[3] = { 0.0f, 0.0f, 0.0f };
    int s5 = searchlight_spawn(0, up, 1.0f, -1);
    searchlight_aim(s5, -1, zero3, t0f, t0f, t0f, 1);
    fprintf(stderr, "[searchlight-test] Ziel senkrecht darueber: Neigung %.4f "
                    "(acos -> 0.0, asin haette %.4f gegeben)  %s\n",
            searchlight_pitch(s5), 1.5707964f,
            (fabsf(searchlight_pitch(s5)) < 0.001f)
                ? "acos, wie der Kern __in_acoss sagt" : "ABWEICHUNG");

    /* 6. Ein stehender Scheinwerfer hat keine Spanne. Der Kontrollarm
     *    dazu ist Arm 7: dieselbe Anordnung mit Bewegung gibt > 0. */
    g_count = 0;
    float tgt6[3] = { 0.0f, 0.0f, 100.0f };
    float still[3] = { 0.0f, 0.0f, 0.0f };
    int s6 = searchlight_spawn(0, tgt6, 1.0f, -1);
    int r6 = searchlight_aim(s6, -1, zero3, still, still, still, 3);
    fprintf(stderr, "[searchlight-test] Stillstand: Mitte %.4f, halbe Spanne %.5f "
                    "(3 Bilder ohne Versatz)  %s\n",
            searchlight_yaw(s6), searchlight_yaw_half(s6),
            (r6 == 1 && fabsf(searchlight_yaw(s6)) < 0.001f &&
             searchlight_yaw_half(s6) < 0.001f)
                ? "Mitte 0 (Ziel auf +Z), Spanne 0" : "ABWEICHUNG");

    /* 7. Die Wurzelbewegung wird AUFSUMMIERT. Zwei Bilder mit je +10 in X
     *    setzen den Scheinwerfer auf x=20, nicht auf x=10. Beide Zahlen
     *    stehen im Log, weil sich genau darin die zwei Lesarten von
     *    FUN_8c0a78f0 unterscheiden. */
    g_count = 0;
    float tgt7[3] = { 0.0f, 0.0f, 100.0f };
    float tx7[3] = { 0.0f, 10.0f, 10.0f };
    float t07[3] = { 0.0f,  0.0f,  0.0f };
    int s7 = searchlight_spawn(0, tgt7, 1.0f, -1);
    searchlight_aim(s7, -1, zero3, tx7, t07, t07, 3);
    float half7 = searchlight_yaw_half(s7);
    fprintf(stderr, "[searchlight-test] Summierung: halbe Spanne %.4f "
                    "(summierend 0.0987, kopierend waere 0.0499)  %s\n", half7,
            (half7 > 0.097f && half7 < 0.100f)
                ? "x=20 nach zwei Bildern -- dst += src" : "ABWEICHUNG");

    /* 8. Ueber die +-pi-Naht. Der Scheinwerfer steht bei +Z hinter dem
     *    Ziel, der Gierwinkel liegt also bei pi und kippt beim Wandern
     *    auf -pi. Ohne Wickeln waere die halbe Spanne ~pi. */
    g_count = 0;
    float tgt8[3] = { 0.0f, 0.0f, 0.0f };
    float org8[3] = { 0.0f, 0.0f, 100.0f };
    float tx8[3] = { 0.0f, 5.0f, -10.0f };
    int s8 = searchlight_spawn(0, tgt8, 1.0f, -1);
    searchlight_aim(s8, -1, org8, tx8, t07, t07, 3);
    float half8 = searchlight_yaw_half(s8);
    fprintf(stderr, "[searchlight-test] Naht: halbe Spanne %.4f "
                    "(gewickelt ~0.05, ungewickelt waere ~3.14)  %s\n", half8,
            (half8 > 0.045f && half8 < 0.055f)
                ? "die Naht kostet nichts" : "ABWEICHUNG");

    /* 9. Der Fruehausstieg. Ohne Clip rechnet der DC nichts, setzt aber
     *    +0x48 und nullt die halben Spannen -- beides wird geprueft,
     *    weil ein blosses "return" das erste vergessen wuerde. */
    g_count = 0;
    int s9 = searchlight_spawn(0, tgt7, 1.0f, -1);
    searchlight_aim(s9, -1, zero3, tx7, t07, t07, 3);   /* erst rechnen */
    float had = searchlight_yaw_half(s9);
    int r9 = searchlight_aim(s9, 77, zero3, NULL, NULL, NULL, 0);
    fprintf(stderr, "[searchlight-test] Fruehausstieg: Rueckgabe %d, "
                    "Spanne vorher %.4f jetzt %.4f, +0x48 = %d  %s\n",
            r9, had, searchlight_yaw_half(s9), searchlight_beam_obj(s9),
            (r9 == 0 && had > 0.09f && searchlight_yaw_half(s9) == 0.0f &&
             searchlight_beam_obj(s9) == 77)
                ? "nichts gerechnet, Schluss trotzdem gelaufen" : "ABWEICHUNG");

    /* 10. Der Verbergen-Haken laeuft in BEIDEN Zweigen -- der DC faellt
     *     nach dem Fruehausstieg in denselben Schluss. */
    g_count = 0;
    g_hide_count = 0;
    SearchlightHideFn hf0 = g_hide_fn;
    searchlight_set_hide_fn(sl_test_hide);
    int s10 = searchlight_spawn(0, tgt7, 1.0f, -1);
    searchlight_aim(s10, 5, zero3, tx7, t07, t07, 3);   /* gerechnet */
    searchlight_aim(s10, 6, zero3, NULL, NULL, NULL, 0); /* Fruehausstieg */
    searchlight_set_hide_fn(hf0);
    fprintf(stderr, "[searchlight-test] Verbergen-Haken: %d Aufrufe bei "
                    "2 Laeufen (gerechnet + Fruehausstieg)  %s\n", g_hide_count,
            (g_hide_count == 2) ? "beide Zweige" : "ABWEICHUNG");

    /* ---- die Ausrichtung je Bild (erste Haelfte FUN_8c0e4ac6) ----- */

    /* Ein Aufbau, in dem A und B weit auseinanderliegen: Ursprung im
     * Nullpunkt, Zielpunkt auf +Z (also A = 0), Strahlobjekt auf +X
     * (also B = atan2(-100, 100) = -0.7854). */
    float sl_org[3] = { 0.0f, 0.0f, 0.0f };
    float sl_pt[3]  = { 0.0f, 0.0f, 100.0f };
    float sl_beam[3] = { 100.0f, 0.0f, 0.0f };
    #define SL_SETUP(sv)  do {                                          \
        g_count = 0;                                                    \
        (sv) = searchlight_spawn(0, sl_pt, 1.0f, -1);                   \
        searchlight_set_origin((sv), sl_org);                           \
        g_slot[sv].yaw = 0.0f;        g_slot[sv].yaw_half   = 1.0f;     \
        g_slot[sv].pitch = 1.5707964f; g_slot[sv].pitch_half = 1.0f;    \
        g_slot[sv].mode = SEARCHLIGHT_MODE_AIM;                         \
        g_slot[sv].trigger = 0.0f;                                      \
    } while (0)

    /* 11. Modusbit 3 ist das Tor. Der Kontrollarm ist derselbe Aufruf MIT
     *     Bit -- ohne ihn waere "0" auch mit einem kaputten Aufruf
     *     vereinbar. */
    int s11; SL_SETUP(s11);
    g_slot[s11].mode = 0;
    g_slot[s11].trigger = 1.0f;         /* dt = 0.0 -> der Zeitplan gibt B->A */
    searchlight_aim_tick(s11, 1.0f, sl_beam, NULL, 0);
    float m_off = searchlight_aim_yaw(s11);        /* Bit AUS: B unmittelbar */
    g_slot[s11].mode = SEARCHLIGHT_MODE_AIM;
    searchlight_aim_tick(s11, 1.25f, sl_beam, NULL, 0);   /* dt = 0.25 */
    float m_on = searchlight_aim_yaw(s11);
    fprintf(stderr, "[searchlight-test] Modusbit 3: ohne -> %.4f (B = -0.7854), "
                    "mit -> %.4f (halbe Rampe -0.3927)  %s\n", m_off, m_on,
            (m_off < -0.78f && m_off > -0.79f && m_on < -0.39f && m_on > -0.40f)
                ? "das Bit waehlt den ZWEIG, es schaltet nicht ab" : "ABWEICHUNG");

    /* 12. Ein Ziel MIT Clip loescht das Bit; ohne Clip bleibt es stehen. */
    int s12; SL_SETUP(s12);
    searchlight_aim_tick(s12, 4.0f, sl_beam, sl_pt, 0);
    int m_noclip = g_slot[s12].mode;
    searchlight_aim_tick(s12, 4.0f, sl_beam, sl_pt, 1);
    int m_clip = g_slot[s12].mode;
    fprintf(stderr, "[searchlight-test] Zielclip: ohne -> Modus %d, mit -> %d  %s\n",
            m_noclip, m_clip,
            (m_noclip == SEARCHLIGHT_MODE_AIM && m_clip == 0)
                ? "ein animiertes Ziel treibt sich selbst" : "ABWEICHUNG");

    /* 13. Die vier Zeitphasen. A = 0.0000, B = -0.7854; die Rampen liegen
     *     bei dt in [0, 0.5] und [2.5, 3.5]. Alle sechs Werte stehen im
     *     Log, weil erst die FOLGE die Phasengrenzen belegt. */
    int s13; SL_SETUP(s13);
    float ph[6]; const float dts[6] = { 0.0f, 0.25f, 1.0f, 2.5f, 3.0f, 4.0f };
    for (int i = 0; i < 6; i++) {
        searchlight_aim_tick(s13, dts[i], sl_beam, NULL, 0);
        ph[i] = searchlight_aim_yaw(s13);
    }
    fprintf(stderr, "[searchlight-test] Phasen (dt=0/.25/1/2.5/3/4): "
                    "%.4f %.4f %.4f %.4f %.4f %.4f  %s\n",
            ph[0], ph[1], ph[2], ph[3], ph[4], ph[5],
            (ph[0] < -0.78f && ph[0] > -0.79f &&      /* B          */
             ph[1] < -0.39f && ph[1] > -0.40f &&      /* halbe Rampe*/
             fabsf(ph[2]) < 0.001f &&                 /* A          */
             fabsf(ph[3]) < 0.001f &&                 /* A          */
             ph[4] < -0.39f && ph[4] > -0.40f &&      /* Rueckweg   */
             ph[5] < -0.78f && ph[5] > -0.79f)        /* B          */
                ? "B -> A -> halten -> B, mit 2.5 als Nullpunkt" : "ABWEICHUNG");

    /* 14. Die Klemme. Ein Zielpunkt WEIT ausserhalb der Huelle laesst A
     *     genau auf der Huellengrenze liegen; der Kontrollarm mit einem
     *     Punkt INNERHALB gibt die echte Peilung. */
    int s14; SL_SETUP(s14);
    float far_pt[3]  = { -100.0f, 0.0f, 0.0f };   /* Peilung -pi/2 = -1.5708 */
    float near_pt[3] = {  -50.0f, 0.0f, 100.0f }; /* Peilung -0.4636         */
    g_slot[s14].point[0] = far_pt[0]; g_slot[s14].point[1] = far_pt[1];
    g_slot[s14].point[2] = far_pt[2];
    searchlight_aim_tick(s14, 1.0f, NULL, NULL, 0);   /* dt=1 -> reines A */
    float clamped = searchlight_aim_yaw(s14);
    g_slot[s14].point[0] = near_pt[0]; g_slot[s14].point[1] = near_pt[1];
    g_slot[s14].point[2] = near_pt[2];
    searchlight_aim_tick(s14, 1.0f, NULL, NULL, 0);
    float inside = searchlight_aim_yaw(s14);
    fprintf(stderr, "[searchlight-test] Klemme: aussen -1.5708 -> %.4f "
                    "(Grenze -1.0), innen -0.4636 -> %.4f  %s\n",
            clamped, inside,
            (clamped < -0.999f && clamped > -1.001f &&
             inside < -0.463f && inside > -0.465f)
                ? "auf die halbe Spanne geklemmt, innen unberuehrt" : "ABWEICHUNG");

    /* 15. Der Leerlaufschwenk laeuft nur OHNE Strahlobjekt. sin(t/2) ist
     *     bei t=pi maximal und bei t=2pi null -- zwei Zeitpunkte, weil
     *     einer auch zu einer Konstanten passen wuerde. */
    int s15; SL_SETUP(s15);
    g_slot[s15].trigger = -100.0f;                /* dt gross -> reines B */
    searchlight_aim_tick(s15, 3.1415927f, NULL, NULL, 0);
    float sw_max = searchlight_aim_yaw(s15);
    searchlight_aim_tick(s15, 6.2831854f, NULL, NULL, 0);
    float sw_mid = searchlight_aim_yaw(s15);
    fprintf(stderr, "[searchlight-test] Leerlaufschwenk: t=pi -> %.4f "
                    "(Mitte+Spanne 1.0), t=2pi -> %.4f (Mitte 0.0)  %s\n",
            sw_max, sw_mid,
            (sw_max > 0.999f && sw_max < 1.001f && fabsf(sw_mid) < 0.001f)
                ? "sin(t/2) mit der halben Spanne als Amplitude" : "ABWEICHUNG");

    /* 16. Ein Zielobjekt zieht den Zielpunkt nach (FUN_8c09aeb2). */
    int s16; SL_SETUP(s16);
    float moved[3] = { 7.0f, 8.0f, 9.0f };
    searchlight_aim_tick(s16, 1.0f, sl_beam, moved, 0);
    const float *p16 = searchlight_point(s16);
    fprintf(stderr, "[searchlight-test] Zielpunkt folgt: (%.0f, %.0f, %.0f)  %s\n",
            p16 ? p16[0] : -1.0f, p16 ? p16[1] : -1.0f, p16 ? p16[2] : -1.0f,
            (p16 && p16[0] == 7.0f && p16[1] == 8.0f && p16[2] == 9.0f)
                ? "nachgezogen" : "ABWEICHUNG");

    /* 17. +0x34 == 0 ueberspringt den Platz -- vor allem anderen. */
    int s17; SL_SETUP(s17);
    g_slot[s17].alive = 0;
    int r17 = searchlight_aim_tick(s17, 4.0f, sl_beam, moved, 0);
    const float *p17 = searchlight_point(s17);
    fprintf(stderr, "[searchlight-test] Tot: Rueckgabe %d, Punkt z=%.0f "
                    "(unveraendert 100)  %s\n", r17, p17 ? p17[2] : -1.0f,
            (r17 == 0 && p17 && p17[2] == 100.0f)
                ? "uebersprungen, auch die Nachfuehrung" : "ABWEICHUNG");
    /* ---- der Erfassungstest -------------------------------------- */

    /* 18. Der Kegelwinkel haengt an der GROESSE, quadratisch im Kosinus.
     *     Drei Groessen, weil eine allein zu jeder Formel passt. */
    int s18; SL_SETUP(s18);
    g_slot[s18].size = 0.0f;  float k0 = searchlight_cone_cos(s18);
    g_slot[s18].size = 2.0f;  float k2 = searchlight_cone_cos(s18);
    g_slot[s18].size = 4.0f;  float k4 = searchlight_cone_cos(s18);
    fprintf(stderr, "[searchlight-test] Kegel: size 0 -> %.4f, 2 -> %.4f, "
                    "4 -> %.4f  %s\n", k0, k2, k4,
            (fabsf(k0 - 1.0f) < 0.001f &&
             fabsf(k2 - 0.70711f) < 0.001f &&      /* 1/sqrt(2), halber Winkel 45 Grad */
             fabsf(k4 - 0.44721f) < 0.001f)        /* 1/sqrt(5)                        */
                ? "1/sqrt(1+(size*0.5)^2), size 0 gibt 1.0" : "ABWEICHUNG");

    /* 19. Innerhalb und ausserhalb des Kegels. Der Lichtfleck liegt im
     *     Nullpunkt, der Strahl zeigt auf +Y; bei size 2 ist der halbe
     *     Winkel 45 Grad. Ein Held bei (0,100,0) ist drin, einer bei
     *     (100,100,0) genau auf der Kante und einer bei (200,100,0)
     *     draussen -- drei Punkte, weil zwei auch zu einem anderen
     *     Winkel passen wuerden. */
    int s19; SL_SETUP(s19);
    g_slot[s19].size = 2.0f;
    g_slot[s19].point[0] = 0.0f; g_slot[s19].point[1] = 0.0f;
    g_slot[s19].point[2] = 0.0f;
    SearchlightRayFn ray0 = g_ray_fn;
    searchlight_set_ray_fn(NULL);
    float up_dir[3] = { 0.0f, 1.0f, 0.0f };
    float h_in[3]   = {   0.0f, 100.0f, 0.0f };
    float h_edge[3] = { 100.0f, 100.0f, 0.0f };
    float h_out[3]  = { 200.0f, 100.0f, 0.0f };
    int d_in   = searchlight_detect(s19, h_in,   up_dir);
    int d_edge = searchlight_detect(s19, h_edge, up_dir);
    int d_out  = searchlight_detect(s19, h_out,  up_dir);
    fprintf(stderr, "[searchlight-test] Kegeltest (45 Grad): mittig %d, "
                    "Kante %d, aussen %d  %s\n", d_in, d_edge, d_out,
            (d_in == 1 && d_edge == 0 && d_out == 0)
                ? "die Kante faellt raus -- der DC prueft `>`, nicht `>=`"
                : "ABWEICHUNG");

    /* 20. Die Sichtlinie. Derselbe Held im Kegel, einmal mit einem
     *     Hindernis VOR ihm und einmal DAHINTER. Der Kontrollarm ist
     *     „dahinter": ohne ihn waere „0" auch mit einem kaputten Kegel
     *     vereinbar. */
    searchlight_set_ray_fn(sl_test_ray_near);   /* Treffer bei 50 */
    int los_blocked = searchlight_detect(s19, h_in, up_dir);
    searchlight_set_ray_fn(sl_test_ray_far);    /* Treffer bei 500 */
    int los_clear = searchlight_detect(s19, h_in, up_dir);
    searchlight_set_ray_fn(ray0);
    fprintf(stderr, "[searchlight-test] Sichtlinie (Held bei 100): "
                    "Hindernis bei 50 -> %d, bei 500 -> %d  %s\n",
            los_blocked, los_clear,
            (los_blocked == 0 && los_clear == 1)
                ? "|held| <= |treffer|" : "ABWEICHUNG");

    /* 21. Die Richtung ist die Umkehrung der gemessenen Winkel: Neigung
     *     0 zeigt auf +Y, Neigung pi/2 mit Gier 0 auf +Z. Zwei Faelle,
     *     weil einer die Achsenzuordnung nicht festlegt. */
    int s21; SL_SETUP(s21);
    float dir_a[3], dir_b[3];
    g_slot[s21].aim_yaw = 0.0f; g_slot[s21].aim_pitch = 0.0f;
    searchlight_aim_direction(s21, dir_a);
    g_slot[s21].aim_pitch = 1.5707964f;
    searchlight_aim_direction(s21, dir_b);
    fprintf(stderr, "[searchlight-test] Richtung: neig 0 -> (%.2f, %.2f, %.2f), "
                    "neig pi/2 gier 0 -> (%.2f, %.2f, %.2f)  %s\n",
            dir_a[0], dir_a[1], dir_a[2], dir_b[0], dir_b[1], dir_b[2],
            (fabsf(dir_a[1] + 1.0f) < 0.001f && fabsf(dir_a[0]) < 0.001f &&
             fabsf(dir_b[2] + 1.0f) < 0.001f && fabsf(dir_b[1]) < 0.001f)
                ? "-Y bei 0, -Z bei pi/2 -- lokales -Y, (1760)"
                : "ABWEICHUNG");
    /* ---- Erfassung und Reichweite -------------------------------- */

    /* 22. Die Reichweite wandert mit 0.02 je Bild auf 95 % der freien
     *     Strecke zu und wird bei +0x68 gedeckelt. Drei Punkte: der erste
     *     Schritt, der Zielwert nach vielen Schritten, und der Deckel. */
    int s22; SL_SETUP(s22);
    g_slot[s22].reach = 0.0f; g_slot[s22].reach_max = 1.0f;
    searchlight_update_reach(s22, 1000.0f);       /* Ziel 0.95 */
    float r_step = searchlight_reach(s22);
    for (int i = 0; i < 200; i++) searchlight_update_reach(s22, 1000.0f);
    float r_end = searchlight_reach(s22);
    g_slot[s22].reach = 0.0f;
    for (int i = 0; i < 200; i++) searchlight_update_reach(s22, 100000.0f);
    float r_cap = searchlight_reach(s22);
    fprintf(stderr, "[searchlight-test] Reichweite: 1. Schritt %.3f, "
                    "Ziel %.3f (0.95), Deckel %.3f (+0x68 = 1.0)  %s\n",
            r_step, r_end, r_cap,
            (fabsf(r_step - 0.02f) < 0.001f && fabsf(r_end - 0.95f) < 0.001f &&
             fabsf(r_cap - 1.0f) < 0.001f)
                ? "0.02 je Bild, 95 %, gedeckelt" : "ABWEICHUNG");

    /* 23. Das Reichweitentor: derselbe Held, einmal innerhalb und einmal
     *     ausserhalb von (+0x6c)*1300. */
    int s23; SL_SETUP(s23);
    g_slot[s23].point[0] = 0.0f; g_slot[s23].point[1] = 0.0f;
    g_slot[s23].point[2] = 0.0f;
    g_slot[s23].reach = 1.0f; g_slot[s23].reach_max = 1.0f;
    float near_h[3] = { 1000.0f, 0.0f, 0.0f };   /* < 1300 */
    float far_h[3]  = { 2000.0f, 0.0f, 0.0f };   /* > 1300 */
    int c_near = searchlight_capture(s23, 10.0f, near_h, 1);
    int c_far  = searchlight_capture(s23, 10.0f, far_h,  1);
    int c_nodet = searchlight_capture(s23, 10.0f, near_h, 0);
    fprintf(stderr, "[searchlight-test] Reichweitentor (1.0*1300): 1000 -> %d, "
                    "2000 -> %d, ohne Erfassung -> %d  %s\n",
            c_near, c_far, c_nodet,
            (c_near == 1 && c_far == 0 && c_nodet == 0)
                ? "was der Strahl nicht erreicht, sieht er nicht" : "ABWEICHUNG");

    /* 24. Der Zeitstempel wird so gesetzt, dass der Zeitplan aus (529) in
     *     der HALTEPHASE bleibt, solange der Held erfasst ist. Vier
     *     Ausgangswerte von dt, weil die vier `if` aufeinanderfolgen und
     *     bei grossem dt das letzte gewinnt. */
    int s24; SL_SETUP(s24);
    g_slot[s24].point[0] = 0.0f; g_slot[s24].point[1] = 0.0f;
    g_slot[s24].point[2] = 0.0f;
    g_slot[s24].reach = 1.0f; g_slot[s24].reach_max = 1.0f;
    float tsn[4]; const float dt_in[4] = { 0.2f, 1.0f, 3.0f, 5.0f };
    for (int i = 0; i < 4; i++) {
        g_slot[s24].trigger = 10.0f - dt_in[i];
        searchlight_capture(s24, 10.0f, near_h, 1);
        tsn[i] = 10.0f - g_slot[s24].trigger;      /* das neue dt */
    }
    fprintf(stderr, "[searchlight-test] Zeitstempel (dt 0.2/1/3/5 -> neu): "
                    "%.2f %.2f %.2f %.2f  %s\n", tsn[0], tsn[1], tsn[2], tsn[3],
            (fabsf(tsn[0] - 0.2f) < 0.01f &&      /* unter 0.5: unberuehrt */
             fabsf(tsn[1] - 0.6f) < 0.01f &&      /* Haltephase            */
             fabsf(tsn[2] - 0.25f) < 0.01f &&     /* halber Rueckweg       */
             fabsf(tsn[3] - 0.0f)  < 0.01f)       /* dt>3.5: von vorn      */
                ? "0.6 haelt die Klemme, 3.0 wird halbiert" : "ABWEICHUNG");

    /* 25. Der Alarm feuert nur bei frischer Erfassung (dt < 0.3). Der
     *     Kontrollarm ist dt = 1.0 -- genau der Fall, den Arm 24 als
     *     „bleibt erfasst" zeigt: da darf NICHT nochmal Alarm sein. */
    int s25; SL_SETUP(s25);
    g_slot[s25].point[0] = 0.0f; g_slot[s25].point[1] = 0.0f;
    g_slot[s25].point[2] = 0.0f;
    g_slot[s25].reach = 1.0f; g_slot[s25].reach_max = 1.0f;
    SearchlightCaughtFn cf0 = g_caught_fn;
    g_caught_count = 0;
    searchlight_set_caught_fn(sl_test_caught);
    g_slot[s25].trigger = 9.8f;  searchlight_capture(s25, 10.0f, near_h, 1); /* dt 0.2 */
    int a_fresh = g_caught_count;
    g_slot[s25].trigger = 9.0f;  searchlight_capture(s25, 10.0f, near_h, 1); /* dt 1.0 */
    int a_held = g_caught_count;
    searchlight_set_caught_fn(cf0);
    const float *ls = searchlight_last_seen(s25);
    fprintf(stderr, "[searchlight-test] Alarm: frisch -> %d, weiter erfasst -> %d, "
                    "+0x78 = (%.0f, %.0f, %.0f)  %s\n", a_fresh, a_held,
            ls ? ls[0] : -1.0f, ls ? ls[1] : -1.0f, ls ? ls[2] : -1.0f,
            (a_fresh == 1 && a_held == 1 && ls && ls[0] == 1000.0f)
                ? "einmal bei 0x1e, dann nicht mehr; Ort gemerkt" : "ABWEICHUNG");
    /* ---- das Bild -------------------------------------------------- */

    /* 26. Die FX-Skalierung: die MITTLERE Diagonale ist die einzige ohne
     *     die Groesse -- daher ist +Y die Laengsachse, dieselbe Achse, von
     *     der `acos` in (528) misst. Zwei Groessen, damit sichtbar wird,
     *     welches Glied sie enthaelt. */
    int s26; SL_SETUP(s26);
    g_slot[s26].size = 2.0f; g_slot[s26].reach = 3.0f;
    float fx[3]; searchlight_fx_scale(s26, fx);
    fprintf(stderr, "[searchlight-test] FX-Skalierung (Groesse 2, Reichweite 3): "
                    "(%.2f, %.2f, %.2f)  %s\n", fx[0], fx[1], fx[2],
            (fabsf(fx[0] - 3.6f) < 0.01f &&    /* 2*3*0.6 */
             fabsf(fx[1] - 1.8f) < 0.01f &&    /* 3*0.6 -- ohne Groesse */
             fabsf(fx[2] - 3.6f) < 0.01f)
                ? "Y ist die Laengsachse, X/Z die Breite" : "ABWEICHUNG");

    /* 27. Der Leuchtvorrat-Eintrag. Alle zehn Felder, weil der DC sie
     *     einzeln schreibt und ein einzelnes geprueftes Feld nichts ueber
     *     die anderen sagt. +0x18 ist exakt der Kehrwert von +0x14. */
    int s27; SL_SETUP(s27);
    g_slot[s27].size = 0.6f; g_slot[s27].reach = 1.0f;
    int lm0 = g_lightmap; g_lightmap = 7;
    searchlight_build_glow(s27);
    g_lightmap = lm0;
    const GlowSlot *gl = searchlight_glow(s27);
    fprintf(stderr, "[searchlight-test] Leuchtvorrat: aktiv=%d lightmap=%d "
                    "obj=%d r=%.0f 1/r=%.6f wert=%.1f leben=%d alter=%d "
                    "rate=%.1f beschl=%.1f  %s\n",
            gl->active, gl->lightmap, gl->obj, gl->radius,
            gl->uv_scale, gl->value, gl->life, gl->age, gl->rate, gl->accel,
            (gl->active == 1 && gl->lightmap == 7 && gl->obj == GLOW_FIXED &&
             gl->radius > 689.0f && gl->radius < 691.0f &&
             fabsf(gl->uv_scale * gl->radius - 1.0f) < 0.0001f &&
             fabsf(gl->value - 70.8f) < 0.01f && gl->life == 3 &&
             gl->age == 0 && fabsf(gl->rate - 80.0f) < 0.01f &&
             gl->accel == 0.0f)
                ? "zehn Felder, +0x18 ist der Kehrwert von +0x14"
                : "ABWEICHUNG");

    /* 28. Die Reichweite deckelt bei 4.5, nicht bei der Groesse. Der
     *     Kontrollarm ist eine ANDERE Groesse mit demselben Deckel --
     *     waere +0x68 die Groesse, muessten die zwei sich unterscheiden. */
    int s28; SL_SETUP(s28);
    g_slot[s28].size = 0.6f; g_slot[s28].reach = 0.0f;
    for (int i = 0; i < 500; i++) searchlight_update_reach(s28, 1.0e9f);
    float cap_a = searchlight_reach(s28);
    g_slot[s28].size = 1.5f; g_slot[s28].reach = 0.0f;
    for (int i = 0; i < 500; i++) searchlight_update_reach(s28, 1.0e9f);
    float cap_b = searchlight_reach(s28);
    fprintf(stderr, "[searchlight-test] Reichweitendeckel: Groesse 0.6 -> %.2f, "
                    "1.5 -> %.2f (beide 4.5)  %s\n", cap_a, cap_b,
            (fabsf(cap_a - 4.5f) < 0.01f && fabsf(cap_b - 4.5f) < 0.01f)
                ? "+0x68 ist ein Literal, keine Funktion der Groesse"
                : "ABWEICHUNG");
    #undef SL_SETUP

    memcpy(g_slot, saved, sizeof(saved));
    g_count = c0; g_fx_type = t0; g_lightmap = l0;
}

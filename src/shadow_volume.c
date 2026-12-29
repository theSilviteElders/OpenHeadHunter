/* shadow_volume.c -- siehe shadow_volume.h fuer die Grundwahrheit. */

#include "deck_boss.h"
#include "shadow_volume.h"
#include "object.h"
#include "aob_loader.h"
#include "camera.h"
#include "object_type.h"
#include "lighting.h"
#include "game_mode.h"
#include "bike.h"
#include "asb_vm.h"
#include "kamui2.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Die sechs Koepfe aus `FUN_8c03f256`, in ROM-Reihenfolge. */
const ShadowStripHead shadow_strip_heads[SHADOW_STRIP_HEADS] = {
    { 0x8c2071c0u, SHADOW_LIST_OPAQUE_MOD, 0                     },
    { 0x8c207200u, SHADOW_LIST_OPAQUE_MOD, 0                     },
    { 0x8c207240u, SHADOW_LIST_OPAQUE_MOD, SHADOW_VOL_INSTR_LAST },
    { 0x8c207280u, SHADOW_LIST_TRANS_MOD,  0                     },
    { 0x8c2072c0u, SHADOW_LIST_TRANS_MOD,  0                     },
    { 0x8c207300u, SHADOW_LIST_TRANS_MOD,  SHADOW_VOL_INSTR_LAST },
};

/* _DAT_8c3208cc / _DAT_8c3208c8, gesetzt von `_kmSetCheapShadowMode`. */
static int g_cheap_value   = SHADOW_CHEAP_INIT;
static int g_cheap_enabled = 1;

/* Die Nebentabelle fuer `obj+0x1b8`. */
static struct { int obj; int live; ShadowDesc d; } g_desc[SHADOW_DESC_SLOTS];

/* (1733) FUN_8c03f60c COPIES the bound light's direction into the record at
 * obj+0x1b8 -- in mode 5 the hero's, in mode 6 the bike's -- and no branch
 * ever puts it back.  In every other mode (message box 10, lift panel 9,
 * cutscene ...) the last direction therefore stays.  [0] = hero, [1] = bike;
 * the model stands for the record's lifetime (the builder FUN_8c09934a
 * starts a new one straight down). */
static struct { const AOBModel *model; int obj, live; float dir[3]; } g_cast[2];

void shadow_desc_clear_all(void)
{
    memset(g_cast, 0, sizeof(g_cast));
    memset(g_desc, 0, sizeof(g_desc));
}

int shadow_desc_used(void)
{
    int i, n = 0;
    for (i = 0; i < SHADOW_DESC_SLOTS; i++) if (g_desc[i].live) n++;
    return n;
}

const ShadowDesc *shadow_desc_peek(int obj_handle)
{
    int i;
    for (i = 0; i < SHADOW_DESC_SLOTS; i++)
        if (g_desc[i].live && g_desc[i].obj == obj_handle) return &g_desc[i].d;
    return NULL;
}

ShadowDesc *shadow_desc_for(int obj_handle)
{
    int i, free_slot = -1;
    for (i = 0; i < SHADOW_DESC_SLOTS; i++) {
        if (g_desc[i].live && g_desc[i].obj == obj_handle) return &g_desc[i].d;
        if (!g_desc[i].live && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) {
        fprintf(stderr, "[shadow] Nebentabelle voll (%d) -- Objekt %d ohne Satz\n",
                SHADOW_DESC_SLOTS, obj_handle);
        return NULL;
    }
    memset(&g_desc[free_slot], 0, sizeof(g_desc[free_slot]));
    g_desc[free_slot].obj  = obj_handle;
    g_desc[free_slot].live = 1;
    /* (869) Wie der Erbauer `FUN_8c09934a`: 1 Scheibe, Richtung senkrecht
     * nach unten. Die Laenge setzt der Aufrufer (`API[154]`); der DC traegt
     * hier die SHAD-Laenge ein und richtet (0, -L, 0) aus -- normiert wird
     * die Richtung ohnehin. */
    g_desc[free_slot].d.slices = 1;
    g_desc[free_slot].d.dir[1] = -1.0f;
    return &g_desc[free_slot].d;
}

void shadow_desc_reset(ShadowDesc *d)
{
    if (d) memset(d, 0, sizeof(*d));
}

/* `FUN_8c023be4`: `*(u16*)(rec + 0xe) = wert`. */
void shadow_desc_set_length(ShadowDesc *d, int v)
{
    if (d) d->length = (int)(unsigned short)v;
}

/* `FUN_8c023c1c`: `*(u8*)(rec + 0xc) = wert`; gelesen wird das Feld als
 * `mov.b` = VORZEICHENBEHAFTET. */
void shadow_desc_set_slices(ShadowDesc *d, int v)
{
    if (d) d->slices = (int)(signed char)(unsigned char)v;
}

/* `FUN_8c023bb0` -> `_kmSetCheapShadowMode((int)(prozent * 2.55f))`. */
void shadow_set_cheap_percent(float percent)
{
    int v = (int)(percent * SHADOW_CHEAP_SCALE);   /* ftrc: gegen 0 */

    g_cheap_value   = (v < 0x100) ? v : SHADOW_CHEAP_MAX;
    g_cheap_enabled = (v >= 0);
    kmySetShadowIntensity(g_cheap_value, g_cheap_enabled);   /* (869) */
}

int shadow_cheap_intensity(void) { return g_cheap_value; }
int shadow_cheap_enabled(void)   { return g_cheap_enabled; }

int shadow_volume_step(const ShadowDesc *d, int mesh_type,
                       const float pos_cam[3], float out_step[3])
{
    float len, a, b, n;
    int   slices;

    if (!d || !out_step) return 0;

    /* Netztyp 1: der Richtungsvektor IST der Schritt. Kein Tor, keine
     * Nahgrenze, keine Normalisierung -- `FUN_8c0c4ce0` springt vor
     * allem anderen ab. */
    if (mesh_type == SHADOW_MESH_TYPE_DIRECT) {
        out_step[0] = d->dir[0];
        out_step[1] = d->dir[1];
        out_step[2] = d->dir[2];
        return d->slices;
    }

    len = (float)d->length;             /* API[154] */
    if (len == 0.0f) return 0;          /* 0 heisst: kein Schatten */

    if (!pos_cam) return 0;
    if (!(pos_cam[2] > SHADOW_NEAR_Z)) return 0;

    if (SHADOW_DIR_Z_EPS > d->dir[2]) {
        a = d->dir[2] * len;                    /* < 0 */
        b = pos_cam[2] + a - SHADOW_NEAR_Z;     /* z der Spitze - 70 */
        if (0.0f > b) len *= 1.0f - b / a;      /* Spitze exakt auf 70 */
        if (0.0f > len) return 0;               /* unerreichbar, s. .h */
    }

    slices = d->slices;                 /* API[155] */
    /* Der DC teilt hier ungeprueft. Dieser Port meldet den Fall und
     * zeichnet nichts -- benannte Abweichung, kein Nachbau eines
     * Absturzes. */
    if (slices == 0) {
        fprintf(stderr, "[shadow] Scheibenzahl 0 -- DC teilt hier durch null\n");
        return 0;
    }

    len /= (float)slices;

    /* `FUN_8c0114e0(v, len)`: v = normalize(v) * len, und bei |v| == 0
     * bleibt v unveraendert. Der DC nimmt `fsrra` (Naeherung), hier die
     * exakte Wurzel -- benannte Abweichung. */
    out_step[0] = d->dir[0];
    out_step[1] = d->dir[1];
    out_step[2] = d->dir[2];
    n = d->dir[0]*d->dir[0] + d->dir[1]*d->dir[1] + d->dir[2]*d->dir[2];
    if (n != 0.0f) {
        float s = len / sqrtf(n);
        out_step[0] *= s;
        out_step[1] *= s;
        out_step[2] *= s;
    }
    return slices;
}

void shadow_volume_offset(const float step[3], int slice, float out[3])
{
    if (!step || !out) return;
    out[0] = step[0] * (float)slice;
    out[1] = step[1] * (float)slice;
    out[2] = step[2] * (float)slice;
}

/* ---- (869) Der Zeichenweg ---------------------------------------- */

#define SV_STRIP_MAX 512

/* Weltpunkt -> DC-Kameraraum (z nach vorn). GL schaut entlang -z. */
static void sv_to_cam(const float v[16], const float p[3], int is_point, float out[3])
{
    float w = is_point ? 1.0f : 0.0f;
    out[0] =   v[0] * p[0] + v[4] * p[1] + v[8]  * p[2] + v[12] * w;
    out[1] =   v[1] * p[0] + v[5] * p[1] + v[9]  * p[2] + v[13] * w;
    out[2] = -(v[2] * p[0] + v[6] * p[1] + v[10] * p[2] + v[14] * w);
}

/* Wohin die Dreiecke gehen: der Renderer, oder der Selbsttest. */
static void (*sv_sink)(const float *, const float *, const float *);
static int sv_skip_end_edge;   /* nur der Kontrollarm des Selbsttests */

static void sv_tri(const float *a, const float *b, const float *c)
{
    if (sv_sink) sv_sink(a, b, c);
    else         kmyShadowVolumeTri(a, b, c);
}

static void sv_quad(const float *a, const float *b, const float *a2, const float *b2)
{
    /* Ein 4er-Streifen (a, b, a', b') wie in `FUN_8c0bdd40`. */
    sv_tri(a, b, a2);
    sv_tri(b, a2, b2);
}

/* Ein Prisma fuer einen Streifen mit n Ecken (`near`), versetzt um `step`. */
static void sv_prism(float (*nearp)[3], int n, const float step[3])
{
    static float farp[SV_STRIP_MAX][3];
    int k;
    for (k = 0; k < n; k++) {
        farp[k][0] = nearp[k][0] + step[0];
        farp[k][1] = nearp[k][1] + step[1];
        farp[k][2] = nearp[k][2] + step[2];
    }
    if (!sv_sink) kmyShadowVolumeBegin();
    /* Die beiden Kappen: der Streifen selbst, nah und fern. */
    for (k = 0; k + 2 < n; k++) {
        sv_tri(nearp[k], nearp[k + 1], nearp[k + 2]);
        sv_tri(farp[k],  farp[k + 1],  farp[k + 2]);
    }
    /* Die Seiten: Anfangskante (0,1), gerade Kette, ungerade Kette,
     * Endkante (n-2, n-1) -- der Rand eines Dreiecksstreifens. */
    sv_quad(nearp[0], nearp[1], farp[0], farp[1]);
    for (k = 0; k + 2 < n; k += 2)
        sv_quad(nearp[k], nearp[k + 2], farp[k], farp[k + 2]);
    for (k = 1; k + 2 < n; k += 2)
        sv_quad(nearp[k], nearp[k + 2], farp[k], farp[k + 2]);
    if (!sv_skip_end_edge)
        sv_quad(nearp[n - 2], nearp[n - 1], farp[n - 2], farp[n - 1]);
    if (!sv_sink) kmyShadowVolumeEnd();
}

static int sv_handle_of(const GameObject *obj)
{
    ObjectManager *mgr = objman_get_global();
    int i;
    if (!mgr) return -1;
    for (i = 0; i < mgr->count; i++)
        if (objman_get(mgr, i) == obj) return i;
    return -1;
}

int shadow_volume_receives(const GameObject *obj)
{
    const ObjTypeRecord *t;
    if (!obj) return 1;
    if (obj->aob_model && obj->aob_model->shadow_len > 0) return 0;
    {   /* (1999) taking over a figure (0x8c0caa98) and setting the vehicle
         * (0x8c0caaf6) also call FUN_8c0a16b0 on its type: JackOnBike casts
         * nothing and got the bike's shadow across his leg.
         * HH_SHADOW_RIDER_OLD=1 = alt. */
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_SHADOW_RIDER_OLD"); old = e && e[0] == '1'; }
        if (!old && (bike_is_vehicle(obj) || obj == objman_get(objman_get_global(), asb_get_player_slot()))) return 0;
    }
    t = obj->type_handle > 0 ? objtype_get(obj->type_handle, obj->type_space) : NULL;
    return !(t && t->no_modvol);
}

/* Ein Modellpunkt unter Matrix 0 des Objekts -- dem Lauf, den
 * `FUN_8c03eefc` dem Quader gibt (Versatz 0 in `obj+0x180`). Mit Knoten:
 * Knotenmatrix von Knochenslot 0 bzw. dem Wurzelknoten, im Format von
 * aob_xform_point(); ohne Knoten: die Objektmatrix wie obj_render_inner(). */
static void sv_obj_point(const GameObject *obj, const AOBModel *model,
                         const float p[3], float out[3])
{
    if (model && model->node_count > 0) {
        int ni = model->slot_to_node[0];
        if (ni < 0 || ni >= model->node_count) ni = 0;
        aob_xform_point(model->nodes[ni].world_matrix, p[0], p[1], p[2],
                        &out[0], &out[1], &out[2]);
        return;
    }
    if (obj->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
        const float *r = obj->world_matrix;
        out[0] = r[0] * p[0] + r[1] * p[1] + r[2]  * p[2] + r[3];
        out[1] = r[4] * p[0] + r[5] * p[1] + r[6]  * p[2] + r[7];
        out[2] = r[8] * p[0] + r[9] * p[1] + r[10] * p[2] + r[11];
        return;
    }
    {
        float sc = (obj->scale != 0.0f) ? obj->scale : 1.0f;
        float sa = sinf(obj->rot[0]), ca = cosf(obj->rot[0]);
        float sb = sinf(obj->rot[1]), cb = cosf(obj->rot[1]);
        float ss = sinf(obj->rot[2]), cs = cosf(obj->rot[2]);
        float m[9] = {
            cb * cs,                cb * ss,                -sb,
            sa * sb * cs - ca * ss, sa * sb * ss + ca * cs, sa * cb,
            ca * sb * cs + sa * ss, ca * sb * ss - sa * cs, ca * cb,
        };
        out[0] = (m[0] * p[0] + m[1] * p[1] + m[2] * p[2]) * sc + obj->pos[0];
        out[1] = (m[3] * p[0] + m[4] * p[1] + m[5] * p[2]) * sc + obj->pos[1];
        out[2] = (m[6] * p[0] + m[7] * p[1] + m[8] * p[2]) * sc + obj->pos[2];
    }
}

/* (871) Netztyp 1: der Quader aus `API[152]` (`FUN_8c03eefc`). Vier Ecken
 * (x nach Bit 0, z nach Bit 1, y fest), ein Streifen, Matrix 0. Der
 * Schritt ist die Satzrichtung ROH -- `FUN_8c0c4ce0` springt vor Tor,
 * Nahgrenze und Drehung ab --, also (0, -L, 0) im KAMERAraum, in dem die
 * Punkte liegen; L = Satz+0x1a. Eine Scheibe. */
static int sv_emit_box(const GameObject *obj, const ObjTypeRecord *t, const float view[16])
{
    float pts[4][3], step[3], up[3], n, c[3];
    int k;
    for (k = 0; k < 4; k++) {
        float lp[3];
        lp[0] = (k & 1) ? t->shadow_max[0] : t->shadow_min[0];
        lp[1] = t->shadow_y;
        lp[2] = (k & 2) ? t->shadow_max[1] : t->shadow_min[1];
        sv_obj_point(obj, obj->aob_model, lp, pts[k]);
    }
    /* Kamera-y in Weltkoordinaten: die zweite Zeile der Sichtmatrix. */
    up[0] = view[1]; up[1] = view[5]; up[2] = view[9];
    n = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (n == 0.0f || t->shadow_tint <= 0) return 0;
    for (k = 0; k < 3; k++) step[k] = -up[k] / n * (float)t->shadow_tint;
    for (k = 0; k < 4; k++) {          /* FUN_8c011b28: z < 1 -> nichts */
        float fp[3] = { pts[k][0] + step[0], pts[k][1] + step[1], pts[k][2] + step[2] };
        sv_to_cam(view, pts[k], 1, c); if (c[2] < 1.0f) return 0;
        sv_to_cam(view, fp, 1, c);     if (c[2] < 1.0f) return 0;
    }
    sv_prism(pts, 4, step);
    return 1;
}

int shadow_volume_emit(const GameObject *obj)
{
    static int off = -1;
    const AOBModel *model;
    const ShadowDesc *d;
    ShadowDesc cd;
    float proj[16], view[16], pos[3], pos_cam[3], dir_cam[3], step_cam[3];
    float step[3], dlen, slen, world_dir[3];
    int slices, si, sl, emitted = 0;
    static const float identity[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };

    if (off < 0) { const char *e = getenv("HH_SHADOW_OFF"); off = (e && e[0] == '1'); }
    if (off || !obj) return 0;
    model = obj->aob_model;
    if (!model) return 0;
    {   /* HH_SV_BOX_PROBE=2: SONDE -- auch Objekte MIT SHAD-Netz (Jack, der
         * immer im Bild ist) bekommen statt ihres Netzes den Quader. */
        static int p2 = -1;
        if (p2 < 0) { const char *e = getenv("HH_SV_BOX_PROBE"); p2 = (e && e[0] == '2'); }
        if (p2 && model->shadow_len > 0) {
            static ObjTypeRecord pt;
            memset(&pt, 0, sizeof(pt));
            pt.shadow = 1;
            pt.shadow_min[0] = pt.shadow_min[1] = -60.0f;
            pt.shadow_max[0] = pt.shadow_max[1] =  60.0f;
            pt.shadow_y = -50.0f;
            pt.shadow_tint = 100;
            if (!camera_get_world_matrices(proj, view)) return 0;
            return sv_emit_box(obj, &pt, view);
        }
    }
    if (model->shadow_len <= 0) {
        /* (871) kein SHAD-Netz: vielleicht ein Quader am Typ (API[152]). */
        const ObjTypeRecord *t = obj->type_handle > 0
            ? objtype_get(obj->type_handle, obj->type_space) : NULL;
        /* HH_SV_BOX_PROBE=1: SONDE, nicht das Spiel -- jedes sichtbare
         * typisierte Objekt ohne eigenes Netz bekommt einen 120x120-Quader
         * auf Hoehe 0, Laenge 100, damit der Netztyp-1-Weg ohne Verkehr im
         * Bild pruefbar ist. */
        static int probe = -1;
        static ObjTypeRecord pt;
        if (probe < 0) { const char *e = getenv("HH_SV_BOX_PROBE"); probe = (e && e[0] == '1'); }
        if (probe && obj->type_handle > 0 && (!t || !t->shadow)) {
            memset(&pt, 0, sizeof(pt));
            pt.shadow = 1;
            pt.shadow_min[0] = pt.shadow_min[1] = -60.0f;
            pt.shadow_max[0] = pt.shadow_max[1] =  60.0f;
            pt.shadow_y = 0.0f;
            pt.shadow_tint = 100;
            t = &pt;
        }
        if (!t || !t->shadow) return 0;
        if (!camera_get_world_matrices(proj, view)) return 0;
        return sv_emit_box(obj, t, view);
    }
    if (model->node_count == 0) return 0;
    if (!camera_get_world_matrices(proj, view)) return 0;

    /* Der Satz bei `obj+0x1b8`: aus der Nebentabelle, wenn ein Skript ihn
     * angefasst hat (`API[154]`), sonst die Vorgabe des Erbauers. */
    d = shadow_desc_peek(sv_handle_of(obj));
    if (d) {
        cd = *d;
    } else {
        shadow_desc_reset(&cd);
        cd.length = model->shadow_len;
        cd.slices = 1;
        cd.dir[1] = -1.0f;
    }
    /* `FUN_8c03f60c`, je Bild aus der Hauptschleife `FUN_8c04d830`: in
     * Modus 5 bekommt der Held (`_DAT_8c2e1a38`), in Modus 6 das Motorrad
     * (`_DAT_8c2e1570`) die 12 Byte ab `obj+0xfc` als Wurfrichtung -- die
     * Richtung seines gebundenen Lichts (`FUN_8c0c7054`, todo (75)). Nur bei
     * `DAT_8c148cb0` 0 oder 1; die 2 (`API[156]` in SXX_SHIP_DECK_BOSS,
     * und jedes Bild aus dem Deckboss-Takt FUN_8c0b4306) ist hier
     * `deck_boss_shadow_dir()` (1747). Ohne Bindung bleibt es senkrecht. */
    {
        int h = sv_handle_of(obj), mode = game_mode_get(), ok = 0;
        float ld[3];
        if (mode == 5 && h >= 0 && h == asb_get_player_slot()) ok = 1;
        if (mode == 6 && h >= 0 && h == bike_vehicle_handle()) ok = 1;
        if (h >= 0 && h == asb_get_player_slot() && deck_boss_shadow_dir(ld)) {   /* (1747) 0x8c148cb0 = 2 */
            cd.dir[0] = ld[0]; cd.dir[1] = ld[1]; cd.dir[2] = ld[2];
        } else if (ok && hh_light_bound_dir(model, ld)) {
            static float last[3];
            if (ld[0] != last[0] || ld[1] != last[1] || ld[2] != last[2]) {
                fprintf(stderr, "[shadow] Modus %d: Objekt %d wirft entlang seines Lichts "
                        "(%.3f, %.3f, %.3f)\n", mode, h, ld[0], ld[1], ld[2]);
                memcpy(last, ld, sizeof(last));
            }
            cd.dir[0] = ld[0]; cd.dir[1] = ld[1]; cd.dir[2] = ld[2];
            int w = mode == 6;
            g_cast[w].model = model; g_cast[w].obj = h; g_cast[w].live = 1;
            memcpy(g_cast[w].dir, ld, sizeof(ld));
        } else {
            static int old = -1;   /* HH_SHADOW_KEEP_OLD=1 = straight down outside mode 5/6 */
            if (old < 0) { const char *e = getenv("HH_SHADOW_KEEP_OLD"); old = (e && e[0] == '1'); }
            for (int w = 0; !old && w < 2; w++)
                if (g_cast[w].live && g_cast[w].obj == h && g_cast[w].model == model)
                    memcpy(cd.dir, g_cast[w].dir, sizeof(g_cast[w].dir));
        }
    }

    if (obj->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
        pos[0] = obj->world_matrix[3];
        pos[1] = obj->world_matrix[7];
        pos[2] = obj->world_matrix[11];
    } else {
        pos[0] = obj->pos[0]; pos[1] = obj->pos[1]; pos[2] = obj->pos[2];
    }
    sv_to_cam(view, pos, 1, pos_cam);

    /* `DAT_8c148cb0` = 1 (gesetzt in `FUN_8c094e6c`): die Richtung wird
     * vor der Rechnung in den Kameraraum gedreht. */
    world_dir[0] = cd.dir[0]; world_dir[1] = cd.dir[1]; world_dir[2] = cd.dir[2];
    {
        float wd[3] = { cd.dir[0], cd.dir[1], cd.dir[2] };
        sv_to_cam(view, wd, 0, dir_cam);
        cd.dir[0] = dir_cam[0]; cd.dir[1] = dir_cam[1]; cd.dir[2] = dir_cam[2];
    }
    slices = shadow_volume_step(&cd, 0, pos_cam, step_cam);
    if (slices <= 0) return 0;

    /* Zurueck in die Welt: die Klemmung aendert nur die LAENGE, die
     * Richtung bleibt die der Weltrichtung. */
    slen = sqrtf(step_cam[0]*step_cam[0] + step_cam[1]*step_cam[1] + step_cam[2]*step_cam[2]);
    {
        float wd[3] = { world_dir[0], world_dir[1], world_dir[2] };
        dlen = sqrtf(wd[0]*wd[0] + wd[1]*wd[1] + wd[2]*wd[2]);
        if (dlen == 0.0f) return 0;
        step[0] = wd[0] / dlen * slen;
        step[1] = wd[1] / dlen * slen;
        step[2] = wd[2] / dlen * slen;
    }

    float low = 1e9f;                      /* HH_SHADOW_LOW_TRACE=1: the mesh's lowest point over the hero's feet */
    for (si = 0; si < model->surface_count; si++) {
        int idx_start, idx_count, idx_end, n_strips, s, idx, bone, bni;
        const float *m;
        if (!model->surf_shadow[si]) continue;
        idx_start = model->surf_idx_start[si];
        idx_count = model->surf_idx_count[si];
        if (idx_count < 3) continue;
        idx_end = idx_start + idx_count;
        if (idx_end > model->index_count) idx_end = model->index_count;

        bone = model->surf_bone[si];
        bni  = (bone >= 0 && bone < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bone] : -1;
        m    = (bni >= 0 && bni < model->node_count) ? model->nodes[bni].world_matrix : identity;

        n_strips = model->surf_strip_count[si];
        idx = idx_start;
        for (s = 0; s < (n_strips > 0 ? n_strips : 1) && idx < idx_end; s++) {
            static float pts[SV_STRIP_MAX][3];
            int slen_i = (n_strips > 0) ? (int)model->surf_strip_lens[si][s] : idx_count;
            int n = 0, k, behind = 0;
            for (k = 0; k < slen_i && idx < idx_end; k++, idx++) {
                int vi = model->indices[idx];
                const float *bm;
                if (vi < 0 || vi >= model->vertex_count || n >= SV_STRIP_MAX) continue;
                bm = aob_resolve_vertex_matrix(model, vi, m);
                aob_xform_point(bm, model->vertices[vi].x, model->vertices[vi].y,
                                model->vertices[vi].z, &pts[n][0], &pts[n][1], &pts[n][2]);
                if (pts[n][1] < low) low = pts[n][1];
                n++;
            }
            if (n < 3) continue;
            for (sl = 0; sl < slices; sl++) {
                float off3[3], near3[SV_STRIP_MAX][3];
                shadow_volume_offset(step, sl, off3);
                behind = 0;
                for (k = 0; k < n; k++) {
                    float c[3], fp[3];
                    near3[k][0] = pts[k][0] + off3[0];
                    near3[k][1] = pts[k][1] + off3[1];
                    near3[k][2] = pts[k][2] + off3[2];
                    /* `FUN_8c011b28` gibt 0 zurueck, sobald ein Punkt (nah
                     * oder fern) im Kameraraum bei z < 1 liegt; dann
                     * unterbleiben die echten Dreiecke dieser Scheibe. */
                    sv_to_cam(view, near3[k], 1, c);
                    if (c[2] < 1.0f) behind = 1;
                    fp[0] = near3[k][0] + step[0];
                    fp[1] = near3[k][1] + step[1];
                    fp[2] = near3[k][2] + step[2];
                    sv_to_cam(view, fp, 1, c);
                    if (c[2] < 1.0f) behind = 1;
                }
                if (behind) continue;
                sv_prism(near3, n, step);
                emitted++;
            }
        }
    }
    static int lt = -1;
    if (lt < 0) lt = getenv("HH_SHADOW_LOW_TRACE") != NULL;
    if (lt && sv_handle_of(obj) == asb_get_player_slot() && obj->anim && obj->anim_clip >= 0 && obj->anim_clip < obj->anim->clip_count) {
        const AoaClip *lc = &obj->anim->clips[obj->anim_clip];
        fprintf(stderr, "[shadow] %s %.1f: tiefster Punkt %.1f ueber den Fuessen, Wurzel %.1f\n", lc->name, obj->anim_time * (float)lc->fps,
                low - obj->pos[1], model->nodes[model->slot_to_node[0] >= 0 ? model->slot_to_node[0] : 0].world_matrix[7] - obj->pos[1]);
    }
    return emitted;
}

/* ------------------------------------------------------------------ */

static int g_shadow_fail;

static void chk(int ok, const char *what)
{
    if (!ok) { g_shadow_fail++; fprintf(stderr, "[shadow-test] ABWEICHUNG: %s\n", what); }
}

static int near_eq(float a, float b) { return fabsf(a - b) < 1e-3f; }

#define SV_CAP_MAX 256
static float g_cap[SV_CAP_MAX][3][3];
static int   g_cap_n;

static void sv_capture(const float *a, const float *b, const float *c)
{
    if (g_cap_n >= SV_CAP_MAX) return;
    memcpy(g_cap[g_cap_n][0], a, 12);
    memcpy(g_cap[g_cap_n][1], b, 12);
    memcpy(g_cap[g_cap_n][2], c, 12);
    g_cap_n++;
}

static int sv_same(const float *a, const float *b)
{
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

/* Kanten, die nicht genau zweimal vorkommen. */
static int sv_open_edges(void)
{
    int t, e, u, f, open = 0;
    for (t = 0; t < g_cap_n; t++)
        for (e = 0; e < 3; e++) {
            const float *p = g_cap[t][e], *q = g_cap[t][(e + 1) % 3];
            int cnt = 0;
            if (sv_same(p, q)) continue;
            for (u = 0; u < g_cap_n; u++)
                for (f = 0; f < 3; f++) {
                    const float *r = g_cap[u][f], *w = g_cap[u][(f + 1) % 3];
                    if ((sv_same(p, r) && sv_same(q, w)) || (sv_same(p, w) && sv_same(q, r)))
                        cnt++;
                }
            if (cnt != 2) open++;
        }
    return open;
}

void shadow_volume_selftest(void)
{
    ShadowDesc d;
    float step[3], off[3], pos[3];
    int n, i;

    if (!getenv("HH_SHADOW_TEST")) return;
    g_shadow_fail = 0;

    /* 1 -- Torwert: 0 zeichnet nichts, 300 (der Korpuswert) zeichnet. */
    shadow_desc_reset(&d);
    d.dir[1] = -1.0f; d.slices = 6;
    pos[0] = 0.0f; pos[1] = 0.0f; pos[2] = 500.0f;
    shadow_desc_set_length(&d, 0);
    n = shadow_volume_step(&d, 0, pos, step);
    shadow_desc_set_length(&d, 300);
    i = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Tor: Laenge 0 -> %d Scheiben, Laenge 300 -> %d\n", n, i);
    chk(n == 0 && i == 6, "Torwert +0xe");

    /* 2 -- Nahgrenze 70.0: strikt groesser. */
    pos[2] = SHADOW_NEAR_Z;
    n = shadow_volume_step(&d, 0, pos, step);
    pos[2] = SHADOW_NEAR_Z + 0.1f;
    i = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Nahgrenze: z=70.0 -> %d, z=70.1 -> %d\n", n, i);
    chk(n == 0 && i == 6, "Nahgrenze 70.0");

    /* 3 -- Schritt ohne Klemmung: 300 / 6 = 50, Richtung -y. */
    pos[2] = 500.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Schritt: n=%d step=(%.3f, %.3f, %.3f)\n",
            n, step[0], step[1], step[2]);
    chk(n == 6 && near_eq(step[0], 0.0f) && near_eq(step[1], -50.0f)
              && near_eq(step[2], 0.0f), "Schritt = normalize(dir) * len/N");

    /* 4 -- Die Laenge des Eingangsvektors ist gleichgueltig. */
    d.dir[1] = -3.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Normalisierung: dir=(0,-3,0) -> (%.3f, %.3f, %.3f)\n",
            step[0], step[1], step[2]);
    chk(n == 6 && near_eq(step[1], -50.0f), "Normalisierung");
    d.dir[1] = 0.0f;

    /* 5 -- Klemmung: Spitze landet exakt auf z = 70. */
    shadow_desc_reset(&d);
    d.dir[2] = -1.0f; d.slices = 5;
    shadow_desc_set_length(&d, 300);
    pos[2] = 200.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    {
        float tip = pos[2] + step[2] * (float)n;
        fprintf(stderr, "[shadow-test] Klemmung: n=%d step.z=%.4f Spitze z=%.4f\n",
                n, step[2], tip);
        chk(n == 5 && near_eq(step[2], -26.0f) && near_eq(tip, SHADOW_NEAR_Z),
            "Klemmung auf z = 70");
    }

    /* 6 -- Kontrollfall zu 5: dir.z ueber -0.01 klemmt NICHT, obwohl
     *      dieselbe Spitze weit vor der Nahgrenze laege. */
    d.dir[2] = 0.0f; d.dir[0] = -1.0f;
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Kein Klemmen bei dir.z=0: step=(%.3f, %.3f, %.3f)\n",
            step[0], step[1], step[2]);
    chk(n == 5 && near_eq(step[0], -60.0f), "Klemmung nur bei dir.z < -0.01");

    /* 7 -- Die Laengenwaechter-Zeile `if (0 > len) return` ist im ROM
     *      unerreichbar. Gemessen statt behauptet: der Faktor 1 - b/a
     *      liegt ueber dem ganzen erreichbaren Feld in (0, 1]. */
    {
        float worst = 2.0f, best = -1.0f;
        float z, L, dz;
        int   clamped = 0;
        for (z = 70.5f; z < 3000.0f; z += 37.0f)
            for (L = 1.0f; L < 3000.0f; L += 41.0f)
                for (dz = -1.0f; dz < SHADOW_DIR_Z_EPS; dz += 0.031f) {
                    float aa = dz * L;
                    float bb = z + aa - SHADOW_NEAR_Z;
                    float f;
                    if (!(0.0f > bb)) continue;
                    f = 1.0f - bb / aa;
                    clamped++;
                    if (f < worst) worst = f;
                    if (f > best)  best  = f;
                }
        fprintf(stderr, "[shadow-test] Faktor ueber %d geklemmte Faelle: "
                        "min=%.6f max=%.6f\n", clamped, worst, best);
        chk(clamped > 0 && worst > 0.0f && best <= 1.0f,
            "Faktor immer in (0,1] -- der len<0-Waechter ist tot");
    }

    /* 8 -- Netztyp 1: roher Vektor, kein Tor, keine Nahgrenze. */
    shadow_desc_reset(&d);
    d.dir[0] = 7.0f; d.dir[1] = -8.0f; d.dir[2] = 9.0f; d.slices = 3;
    shadow_desc_set_length(&d, 0);
    pos[2] = 0.0f;
    n = shadow_volume_step(&d, SHADOW_MESH_TYPE_DIRECT, pos, step);
    fprintf(stderr, "[shadow-test] Netztyp 1: n=%d step=(%.1f, %.1f, %.1f)\n",
            n, step[0], step[1], step[2]);
    chk(n == 3 && near_eq(step[0], 7.0f) && near_eq(step[1], -8.0f)
              && near_eq(step[2], 9.0f), "Netztyp 1 umgeht alles");
    /* Kontrollfall: derselbe Satz als Typ 0 zeichnet nichts. */
    n = shadow_volume_step(&d, 0, pos, step);
    fprintf(stderr, "[shadow-test] Netztyp 0, gleicher Satz: %d\n", n);
    chk(n == 0, "Kontrollfall zu Netztyp 1");

    /* 9 -- Feldbreiten: +0xe ist u16, +0xc ist s8. */
    shadow_desc_reset(&d);
    shadow_desc_set_length(&d, 0x10000 + 300);
    shadow_desc_set_slices(&d, 200);
    fprintf(stderr, "[shadow-test] Feldbreiten: Laenge 65836 -> %d, "
                    "Scheiben 200 -> %d\n", d.length, d.slices);
    chk(d.length == 300 && d.slices == -56, "u16 / s8");

    /* 10 -- API[153]: Prozent * 2.55, und der Startwert des ROMs. */
    shadow_set_cheap_percent(100.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 100%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(shadow_cheap_intensity() == 255 && shadow_cheap_enabled(), "100 %% -> 255");
    shadow_set_cheap_percent(60.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 60%% -> %d, ROM-Startwert %d\n",
            shadow_cheap_intensity(), SHADOW_CHEAP_INIT);
    chk(shadow_cheap_intensity() == SHADOW_CHEAP_INIT, "60 %% == 0x99");

    /* 11 -- Klemmung nach oben und das Aus-Signal. */
    shadow_set_cheap_percent(200.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 200%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(shadow_cheap_intensity() == 255 && shadow_cheap_enabled(), "Klemmung 255");
    shadow_set_cheap_percent(-1.0f);
    fprintf(stderr, "[shadow-test] Intensitaet -1%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(!shadow_cheap_enabled(), "negativ schaltet ab");
    shadow_set_cheap_percent(0.0f);
    fprintf(stderr, "[shadow-test] Intensitaet 0%% -> %d (aktiv %d)\n",
            shadow_cheap_intensity(), shadow_cheap_enabled());
    chk(shadow_cheap_intensity() == 0 && shadow_cheap_enabled(), "0 %% bleibt AN");
    shadow_set_cheap_percent(SHADOW_CHEAP_INIT / SHADOW_CHEAP_SCALE);

    /* 12 -- Die Strip-Kopf-Tabelle: drei opake, drei durchscheinende,
     *       je das dritte mit der Volumen-Schlussinstruktion. */
    {
        int op = 0, tr = 0, last = 0;
        for (i = 0; i < SHADOW_STRIP_HEADS; i++) {
            if (shadow_strip_heads[i].list == SHADOW_LIST_OPAQUE_MOD) op++;
            if (shadow_strip_heads[i].list == SHADOW_LIST_TRANS_MOD)  tr++;
            if (shadow_strip_heads[i].instr == SHADOW_VOL_INSTR_LAST) last++;
        }
        fprintf(stderr, "[shadow-test] Koepfe: %d opak, %d durchscheinend, "
                        "%d mit Schlussinstruktion (0x%08x/0x%08x sind benutzt)\n",
                op, tr, last, shadow_strip_heads[0].addr, shadow_strip_heads[2].addr);
        chk(op == 3 && tr == 3 && last == 2, "Kopftabelle");
        chk(shadow_strip_heads[2].instr == SHADOW_VOL_INSTR_LAST
            && shadow_strip_heads[1].instr == 0, "Schlussdreieck ist das dritte");
    }

    /* 13 -- Versatz: die erste Scheibe liegt bei 0. */
    step[0] = 0.0f; step[1] = -50.0f; step[2] = 0.0f;
    shadow_volume_offset(step, 0, off);
    chk(near_eq(off[1], 0.0f), "Scheibe 0 bei Versatz 0");
    shadow_volume_offset(step, 3, off);
    fprintf(stderr, "[shadow-test] Versatz: Scheibe 0 -> %.1f, Scheibe 3 -> %.1f\n",
            0.0f, off[1]);
    chk(near_eq(off[1], -150.0f), "Scheibe 3 bei 3 * step");

    /* 14 -- Die Nebentabelle: derselbe Griff liefert denselben Satz,
     *        ein anderer einen eigenen, und Ueberlauf meldet sich. */
    {
        ShadowDesc *a, *b, *c;
        int used_before;
        shadow_desc_clear_all();
        a = shadow_desc_for(17);
        shadow_desc_set_length(a, 300);
        b = shadow_desc_for(17);
        c = shadow_desc_for(18);
        used_before = shadow_desc_used();
        fprintf(stderr, "[shadow-test] Nebentabelle: 17==17 %d, 17!=18 %d, "
                        "Laenge ueber den zweiten Griff %d, belegt %d\n",
                a == b, a != c, b ? b->length : -1, used_before);
        chk(a == b && a != c && b && b->length == 300 && used_before == 2,
            "Nebentabelle nach Objektgriff");
        for (i = 0; i < SHADOW_DESC_SLOTS; i++) (void)shadow_desc_for(1000 + i);
        fprintf(stderr, "[shadow-test] Nebentabelle nach Ueberlauf: belegt %d von %d, "
                        "voller Griff -> %p\n",
                shadow_desc_used(), SHADOW_DESC_SLOTS, (void *)shadow_desc_for(9999));
        chk(shadow_desc_used() == SHADOW_DESC_SLOTS
            && shadow_desc_for(9999) == NULL, "Ueberlauf meldet sich");
        chk(shadow_desc_peek(4242) == NULL, "peek legt nicht an");
        shadow_desc_clear_all();
    }

    /* (869) Das Prisma je Streifen ist GESCHLOSSEN: jede Kante gehoert zu
     * genau zwei Dreiecken. Nur dann zaehlt die Paritaet richtig -- ein
     * offener Rand liesse Pixel neben dem Schatten kippen. Gerade und
     * ungerade Eckenzahl, und ein Kontrollarm ohne die Endkante, der
     * durchfallen MUSS. */
    {
        int nn, ctl;
        for (ctl = 0; ctl < 2; ctl++) {
            for (nn = 3; nn <= (ctl ? 4 : 9); nn++) {
                float pts[16][3], step[3] = { 0.0f, -300.0f, 0.0f };
                int k, open = 0;
                for (k = 0; k < nn; k++) {           /* ein Zickzack-Band */
                    pts[k][0] = (float)(k / 2) * 10.0f;
                    pts[k][1] = 700.0f + (float)k;
                    pts[k][2] = (k & 1) ? 10.0f : 0.0f;
                }
                g_cap_n = 0;
                sv_sink = sv_capture;
                sv_skip_end_edge = ctl;
                sv_prism(pts, nn, step);
                sv_sink = NULL;
                sv_skip_end_edge = 0;
                open = sv_open_edges();
                if (!ctl)
                    fprintf(stderr, "[shadow-test] Prisma n=%d: %d Dreiecke, %d offene Kanten\n",
                            nn, g_cap_n, open);
                else
                    fprintf(stderr, "[shadow-test] Kontrolle ohne Endkante n=%d: %d offene Kanten\n",
                            nn, open);
                chk(ctl ? open > 0 : (open == 0 && g_cap_n == 2 * (nn - 2) + 2 * (nn + 0)),
                    ctl ? "Kontrollarm muss offen sein" : "Prisma geschlossen");
            }
        }
    }

    fprintf(stderr, "[shadow-test] %s (%d Abweichungen)\n",
            g_shadow_fail ? "FEHLER" : "in Ordnung", g_shadow_fail);
}

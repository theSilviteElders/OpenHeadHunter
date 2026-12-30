/* lighting.c -- the Dreamcast ROM's per-vertex lighting model.
 * See lighting.h for the full provenance chain and for what is deliberately
 * NOT ported. Everything below that is marked "ROM" is traced to a specific
 * function in 1ST_READ.BIN; everything marked "stand-in" is not. */

#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include "lighting.h"
#include "avt_loader.h"
#include "aob_loader.h"   /* AobLight */
#include "asb_level.h"    /* the runtime static-light registry */
#include "asw_loader.h"

#include <math.h>
#include "kamui2.h"     /* (780) frame clock for the cross-fade */

int g_lighting_enabled = 1;

/* The ROM's gather keeps at most four lights per object -- FUN_8c0c7216 fills a
 * fixed four-slot array and the ftrv kernel consumes exactly four rows in one
 * instruction. Not a tunable: five lights cannot be expressed by the hardware
 * path this model exists to reproduce. */
#define HH_MAX_ACTIVE_LIGHTS 4

/* The three shading constants are NOT globals and NOT guesses -- they are
 * stored per model in the AOB's own `OBLI` tag, and the ROM reads them straight
 * into the kernel's registers (todo.md (79)):
 *
 *   FUN_8c0c6dd8, building one ftrv row per light k:
 *     row[0..2] = dirs[k].xyz * fr15        <- OBLI record +0x04
 *     row[3]    = scalars[k]  * fr14        <- OBLI record +0x08
 *   FUN_8c01047c, after max(d0..d3):
 *     factor    = max(factor, fr13)         <- OBLI record +0x0c
 *
 * All three come from ONE 16-byte record picked by a u16 index that `LGLI`
 * supplies, out of the table at `obj+0x54 -> +8`. `obj+0x54` being both "the
 * light-group table pointer" and "the static/dynamic switch" earlier sessions
 * saw is one fact: no table, no runtime lighting.
 *
 * Correcting the earlier reading of the kernel: there is no `lgts[1]`/`lgts[2]`
 * pair of GLOBAL scales and no separate constant term. The kernel is exactly
 *   d[k] = Lx*nx + Ly*ny + Lz*nz + I    (one ftrv, `fldi1 fr7` supplying w=1)
 * with the scaling already folded into the rows by the caller above.
 *
 * These defaults are the corpus modes, used only for geometry with no OBLI
 * record of its own; models that have one now get their real values through
 * hh_shade_const_for_vertex(). */
float hh_light_last_best;   /* (1189) */
const HhShadeConst HH_SHADE_DEFAULT = { 1.0f, 0.5f, 0.5f };

static float dot3(const float a[3], const float b[3])
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

/* Distance attenuation, ROM: FUN_8c0c6b28's tail. Three radii, in the order the
 * kernel tests them. NAER is 3ds Max "Near Attenuation" -- inside it the light
 * ramps back DOWN toward its own centre, which reads as a bug until you know
 * the DCC feature it implements. */
static float distance_atten(const AswLight *l, float d)
{
    /* ROM: d = max(len, 1.0) before any of this, so a vertex sitting exactly on
     * a light never divides by zero and never blows up. */
    if (d < 1.0f) d = 1.0f;

    if (l->far_end > 0.0f && d >= l->far_end) return 0.0f;

    float att = 1.0f;
    if (l->far_end > l->far_start && d > l->far_start)
        att = (l->far_end - d) / (l->far_end - l->far_start);

    if (l->near_end > 0.0f && d < l->near_end)
        att *= d / l->near_end;

    return att;
}

/* One light against one world-space point. Returns the scalar (0 = does not
 * contribute) and writes the unit direction TOWARD the light, scaled by the
 * attenuation -- the ROM folds the attenuation into both terms, which is why
 * the direction is not normalised on the way out. */
static float light_at(const AswLight *l, const float wp[3], float out_dir[3])
{
    float to_light[3];
    float att;

    switch (l->type) {
    case ASW_LIGHT_SUN:
        /* ROM: `-rec[0x04]`, attenuation fixed at 1.0, no distance maths at
         * all. NOPO stores the direction the light TRAVELS, so the direction
         * toward the source is its negation. */
        out_dir[0] = -l->dir[0];
        out_dir[1] = -l->dir[1];
        out_dir[2] = -l->dir[2];
        att = 1.0f;
        break;

    case ASW_LIGHT_DIRE: {
        /* (1190) ROM FUN_8c0c6b28 type 2 (0x8c0c6cf2..0x8c0c6da2) via
         * FUN_8c097254: the common distance ramp (FASR/FAER/NAER, measured
         * from the light's POSITION) applies like for every non-sun light;
         * t = dir . (P - pos) with the unit NOPO direction, t < 0 -> 0 (no
         * clamp to the segment); r = |pos + t*dir - P| against HOTS/FALL as
         * beam radii; the direction handed on is (pos - P)/d -- toward the
         * source, not toward the beam axis. The old port code clamped t to
         * [0,1] on a unit axis, i.e. measured the radius from the source
         * point. Control arm HH_DIRE_OLD=1. */
        static int dire_old = -1;
        if (dire_old < 0) { const char *e = getenv("HH_DIRE_OLD"); dire_old = (e && e[0] == '1'); }
        if (!dire_old) {
            to_light[0] = l->pos[0] - wp[0];
            to_light[1] = l->pos[1] - wp[1];
            to_light[2] = l->pos[2] - wp[2];
            float d = sqrtf(dot3(to_light, to_light));
            att = distance_atten(l, d);
            if (att <= 0.0f) return 0.0f;
            if (d < 1.0f) d = 1.0f;
            float t = -dot3(to_light, l->dir);
            if (t < 0.0f) return 0.0f;
            float rv[3] = { l->pos[0] + l->dir[0]*t - wp[0],
                            l->pos[1] + l->dir[1]*t - wp[1],
                            l->pos[2] + l->dir[2]*t - wp[2] };
            float r = sqrtf(dot3(rv, rv));
            if (r > l->falloff) return 0.0f;
            if (r > l->hotspot && l->falloff - l->hotspot != 0.0f)
                att *= (l->falloff - r) / (l->falloff - l->hotspot);
            out_dir[0] = to_light[0]/d; out_dir[1] = to_light[1]/d; out_dir[2] = to_light[2]/d;
            break;
        }
        /* 3ds Max "Direct": a parallel beam of finite cross-section. ROM takes
         * the closest point on the segment (pos .. pos + axis) and reuses
         * HOTS/FALL as the inner/outer beam RADII -- not as cone angles, which
         * is the correction (74) made to (73). */
        float seg[3] = { l->dir[0], l->dir[1], l->dir[2] };
        float rel[3] = { wp[0]-l->pos[0], wp[1]-l->pos[1], wp[2]-l->pos[2] };
        float seg_len2 = dot3(seg, seg);
        float t = (seg_len2 > 1e-6f) ? dot3(rel, seg) / seg_len2 : 0.0f;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        float closest[3] = { l->pos[0] + seg[0]*t,
                             l->pos[1] + seg[1]*t,
                             l->pos[2] + seg[2]*t };
        to_light[0] = closest[0] - wp[0];
        to_light[1] = closest[1] - wp[1];
        to_light[2] = closest[2] - wp[2];
        float r = sqrtf(dot3(to_light, to_light));
        if (l->falloff > 0.0f && r >= l->falloff) return 0.0f;
        att = 1.0f;
        if (l->falloff > l->hotspot && r > l->hotspot)
            att = (l->falloff - r) / (l->falloff - l->hotspot);
        if (r > 1e-4f) {
            out_dir[0] = to_light[0]/r; out_dir[1] = to_light[1]/r; out_dir[2] = to_light[2]/r;
        } else {
            out_dir[0] = 0.0f; out_dir[1] = 1.0f; out_dir[2] = 0.0f;
        }
        break;
    }

    case ASW_LIGHT_SPOT:
    case ASW_LIGHT_OMNI:
    default: {
        to_light[0] = l->pos[0] - wp[0];
        to_light[1] = l->pos[1] - wp[1];
        to_light[2] = l->pos[2] - wp[2];
        float d = sqrtf(dot3(to_light, to_light));
        att = distance_atten(l, d);
        if (att <= 0.0f) return 0.0f;
        if (d > 1e-4f) {
            out_dir[0] = to_light[0]/d; out_dir[1] = to_light[1]/d; out_dir[2] = to_light[2]/d;
        } else {
            out_dir[0] = 0.0f; out_dir[1] = 1.0f; out_dir[2] = 0.0f;
        }

        if (l->type == ASW_LIGHT_SPOT) {
            /* (1189) ROM FUN_8c0c6b28 0x8c0c6c84..0x8c0c6cd8, with c = dir . (unit
             * vector vertex->light) and dir the direction the spot SHINES:
             *   c > 0            -> 0   (vertex behind the spot)
             *   u = c + 1        -> 0 at the axis, 1 at 90 degrees
             *   u > FALL (+0x3c) -> 0
             *   u > HOTS (+0x38) -> att *= (FALL - u) / (FALL - HOTS)
             * The old port test used 1 - c and only cut at t <= FALL, which
             * lit the whole half-space in front of the spot (Villa: Jack 78
             * degrees off Spotlight_BAR_04's axis, lit at full strength; the
             * DC intensities read live from 0x8c25f3a0 fit the sun ALONE to
             * 0.014). Control arm HH_SPOT_CONE_OLD=1. */
            static int old = -1;
            if (old < 0) { const char *e = getenv("HH_SPOT_CONE_OLD"); old = (e && e[0] == '1'); }
            float c = l->dir[0]*out_dir[0] + l->dir[1]*out_dir[1] + l->dir[2]*out_dir[2];
            if (!old) {
                if (c > 0.0f) return 0.0f;
                float u = c + 1.0f;
                if (u > l->falloff) return 0.0f;
                if (u > l->hotspot && l->falloff - l->hotspot != 0.0f)
                    att *= (l->falloff - u) / (l->falloff - l->hotspot);
            } else {
                float t = -c + 1.0f;
                if (t <= l->falloff) return 0.0f;
                if (l->hotspot > l->falloff && t < l->hotspot)
                    att *= (t - l->falloff) / (l->hotspot - l->falloff);
            }
        }
        break;
    }
    }

    out_dir[0] *= att; out_dir[1] *= att; out_dir[2] *= att;
    return l->intensity * att;
}

/* ------------------------------------------------------------------ */
/* Per-object SUN intensity (API[24]) -- see lighting.h                 */
/* ------------------------------------------------------------------ */

#define HH_SUN_BINDINGS 64

/* (780) A binding also carries FUN_8c0c7054's cross-fade: obj+0x1c4 (w),
 * +0x1cc (to), +0x1d0 (from), and obj+0x1b0 -- which light record is
 * bound (-1 unknown).  `intensity` is +0x1c8, the value the gather uses. */
typedef struct {
    const void *key; float intensity;
    float from, to, w; int blending; int light;
    uint32_t frame;          /* last frame the fade advanced */
} HhSunBinding;

static HhSunBinding s_sun[HH_SUN_BINDINGS];
static int          s_sun_count;
static float        s_sun_current;      /* intensity for the model being drawn */
static int          s_sun_current_on;

static HhSunBinding *sun_slot(const void *model_key, int create)
{
    for (int i = 0; i < s_sun_count; i++)
        if (s_sun[i].key == model_key) return &s_sun[i];
    if (!create || s_sun_count >= HH_SUN_BINDINGS) return NULL;
    HhSunBinding *b = &s_sun[s_sun_count++];
    memset(b, 0, sizeof *b);
    b->key = model_key;
    b->intensity = 1.0f;     /* unbound: the light at its own strength */
    b->light = -1;
    return b;
}

int hh_light_bind_sun(const void *model_key, float intensity)
{
    if (!model_key) return 0;
    HhSunBinding *b = sun_slot(model_key, 1);
    if (!b) return 0;
    /* FUN_8c0c69dc: weight 1.0 -- snapped, any fade in progress is over. */
    int changed = (b->intensity != intensity) || b->blending;
    b->intensity = b->to = intensity;
    b->w = 1.0f;
    b->blending = 0;
    return changed;
}

void hh_light_note_sun_light(const void *model_key, int light)
{
    HhSunBinding *b = model_key ? sun_slot(model_key, 0) : NULL;
    if (b) b->light = light;
}

int hh_light_bound_dir(const void *model_key, float out[3])
{
    HhSunBinding *b = model_key ? sun_slot(model_key, 0) : NULL;
    if (!out) return 0;
    int li = b && b->light >= 0 && b->light < g_asw_lights.count ? b->light : -1;
    /* (2036) unbound: record 0, here the previous level's sun (nameless) */
    for (int i = 0; li < 0 && i < g_asw_lights.count; i++)
        if (g_asw_lights.lights[i].type == ASW_LIGHT_SUN && g_asw_lights.lights[i].reg < 0 && !g_asw_lights.lights[i].name[0]) li = i;
    if (li < 0) return 0;
    const AswLight *l = &g_asw_lights.lights[li];
    if (!l->has_dir) return 0;
    out[0] = l->dir[0]; out[1] = l->dir[1]; out[2] = l->dir[2];
    return 1;
}

int hh_light_blend_sun(const void *model_key, float target, int light)
{
    if (!model_key) return 0;
    HhSunBinding *b = sun_slot(model_key, 1);
    if (!b) return 0;
    /* FUN_8c0c6a78's guard: nothing when that record is already bound. */
    if (light >= 0 && b->light == light) return 0;
    b->from = b->intensity;      /* +0x1d0 <- +0x1c8 */
    b->to = target;              /* +0x1cc */
    b->w = 0.0f;                 /* +0x1c4 */
    b->blending = 1;
    b->light = light;            /* +0x1b0 */
    b->frame = kmyGetFrameCount();
    return 1;
}

/* FUN_8c0c7054: while w < 1, intensity = w*to + (1-w)*from, then w += 0.1
 * (0x8c0c71f4), clamped at 1.  The DC steps once per gather, i.e. once per
 * drawn frame of its 30-Hz game; here 0.1 per 1/30 s of real time, once
 * per frame however many render passes ask. */
static void sun_fade_step(HhSunBinding *b)
{
    if (!b->blending) return;
    uint32_t f = kmyGetFrameCount();
    if (f == b->frame) return;
    b->frame = f;
    b->intensity = b->w * b->to + (1.0f - b->w) * b->from;
    b->w += 0.1f * kmyGetDeltaTime() * 30.0f;
    if (b->w >= 1.0f) { b->w = 1.0f; b->intensity = b->to; b->blending = 0; }
}

float hh_light_sun_intensity(const void *model_key)
{
    HhSunBinding *b = model_key ? sun_slot(model_key, 0) : NULL;
    return b ? b->intensity : 1.0f;
}

void hh_light_unbind_sun(const void *model_key)
{
    for (int i = 0; i < s_sun_count; i++) {
        if (s_sun[i].key != model_key) continue;
        s_sun[i] = s_sun[--s_sun_count];
        return;
    }
}

void hh_light_bindings_reset(void)
{
    s_sun_count      = 0;
    s_sun_current_on = 0;
}

/* (1663) EINE Sonne je Objekt.  FUN_8c0c7216 nimmt als Licht 0 immer den
 * eigenen Satz obj+0xf8 -- eine Kopie des gebundenen Satzes *(obj+0x1b0),
 * ohne Bindung Satz 0 der benannten Lichter (FUN_8c09934a, (1654)
 * Nachtrag) -- und danach nur Zelllichter.  Die Sonnen (SUNL) stehen nicht
 * im Objektregister ((417)), also in keiner Zelle.  Der Port bot jede Sonne
 * jedem Objekt an: in S27_HQ_1 (zwei Sonnen) doppeltes Sonnenlicht.
 * s_sun_pick = Index der einen Sonne in g_asw_lights, -2 = keine (an ein
 * Nicht-Sonnenlicht gebunden), -1 = alle (alt).  HH_SUN_ONE_OLD=1 = alt. */
static int s_sun_pick = -1;

static int sun_pick_for(const HhSunBinding *b)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_SUN_ONE_OLD"); old = (e && e[0] == '1'); }
    if (old) return -1;
    if (b && b->light >= 0 && b->light < g_asw_lights.count)
        return g_asw_lights.lights[b->light].type == ASW_LIGHT_SUN ? b->light : -2;
    for (int i = 0; i < g_asw_lights.count; i++)
        if (g_asw_lights.lights[i].type == ASW_LIGHT_SUN) return i;
    return -1;
}

void hh_light_begin_model(const void *model_key)
{
    static int obj_old = -1;
    if (obj_old < 0) { const char *e = getenv("HH_SUN_OBJ_OLD"); obj_old = (e && e[0] == '1'); }
    s_sun_current_on = 0;
    s_sun_pick = -1;
    if (!model_key) return;
    s_sun_pick = sun_pick_for(sun_slot(model_key, 0));
    /* (1168) no API[24] binding: the object's own obj+0x1c8, 1.0 */
    if (!obj_old) { s_sun_current = 1.0f; s_sun_current_on = 1; }
    for (int i = 0; i < s_sun_count; i++) {
        if (s_sun[i].key != model_key) continue;
        sun_fade_step(&s_sun[i]);            /* (780) */
        s_sun_current    = s_sun[i].intensity;
        s_sun_current_on = 1;
        return;
    }
}

int hh_lighting_active(void)
{
    /* (1137) the night goggles: 0x8c0c434c..0x8c0c43b8 writes 1.0 to every
     * vertex's light value instead of lighting it -- unlit, full colour */
    static int model = -1;                 /* HH_LIGHTMODEL=0: unlit, a control arm */
    if (model < 0) { const char *e = getenv("HH_LIGHTMODEL"); model = !(e && e[0] == '0'); }
    return model && g_lighting_enabled && g_asw_lights.count > 0 && !kmyNightVision();
}

/* (654) Candidate lights for the object being drawn.  The ROM gathers a
 * vertex's candidates from the object's CELL (FUN_8c0c7216), never from
 * the whole level; this port has no cell runtime and offered every light
 * to every vertex -- 9 lights x 42 000 lit vertices a frame in S22_GS,
 * 377 000 attenuation kernels, 43 ms of the 89 ms frame (gprof:
 * light_at 21 %, hh_light_vertex 14 %).  The bounding sphere gives the
 * same answer as the cell for a light with a finite reach: a light whose
 * far end (OMNI/SPOT) or beam radius (DIRE) does not reach the sphere
 * returns 0 for EVERY vertex in it, so leaving it out changes no pixel.
 * Lights without a finite reach and SUN stay candidates. */
#define HH_MAX_CANDIDATES 256
static int      s_cand[HH_MAX_CANDIDATES];
static AswLight s_cand_light[HH_MAX_CANDIDATES];   /* resolved once per object, not per vertex */
static int s_cand_count = -1;        /* -1 = no object scope: offer all */
static long s_cand_stats_obj, s_cand_stats_in, s_cand_stats_all;
static long s_type_seen[4], s_type_kept[4];   /* (1168) HH_LIGHT_STATS */

static float seg_point_dist2(const float a[3], const float ab[3], const float p[3])
{
    float rel[3] = { p[0]-a[0], p[1]-a[1], p[2]-a[2] };
    float l2 = dot3(ab, ab);
    float t = (l2 > 1e-6f) ? dot3(rel, ab) / l2 : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float c[3] = { a[0] + ab[0]*t - p[0], a[1] + ab[1]*t - p[1], a[2] + ab[2]*t - p[2] };
    return dot3(c, c);
}

static int light_reaches_sphere(const AswLight *l, const float bounds[4])
{
    float r = bounds[3];
    switch (l->type) {
    case ASW_LIGHT_SUN: return 1;
    case ASW_LIGHT_DIRE: {
        if (!(l->falloff > 0.0f)) return 1;
        float d2 = seg_point_dist2(l->pos, l->dir, bounds);
        float reach = l->falloff + r;
        return d2 < reach * reach;
    }
    default: {
        if (!(l->far_end > 0.0f)) return 1;
        float dx = l->pos[0]-bounds[0], dy = l->pos[1]-bounds[1], dz = l->pos[2]-bounds[2];
        float reach = l->far_end + r;
        return dx*dx + dy*dy + dz*dz < reach * reach;
    }
    }
}

/* (1191) FUN_8c0c7216 0x8c0c7510..0x8c0c756a: every light is attenuated ONCE
 * per object, at the object's origin (obj[0x22c] +0x14/+0x24/+0x34 = the
 * translation of the matrix at obj+8), and the kernel then uses that one
 * direction and scalar for every vertex. NULL / not set = per vertex (the
 * old port, still used for ASW world models, which on the DC do not take
 * this gather at all -- (1168)). Control arm HH_LIGHT_PER_VERTEX=1. */
static float s_origin[3];
static int   s_origin_on;
static float s_occl = 1.0f;          /* (1957) fr15 of FUN_8c0c7216: the shade the figure stands in */

void hh_light_set_origin(const float origin[3])
{
    static int pv = -1;
    if (pv < 0) { const char *e = getenv("HH_LIGHT_PER_VERTEX"); pv = (e && e[0] == '1'); }
    s_origin_on = (origin && !pv);
    if (s_origin_on) { s_origin[0] = origin[0]; s_origin[1] = origin[1]; s_origin[2] = origin[2]; }
    s_occl = s_origin_on ? avt_occlusion(s_origin, NULL) : 1.0f;
}

static int s_cell_on;                /* (1994) the candidates are the ROM's, in its order */

void hh_light_set_cell(const float p[3])
{
    static int old = -1;             /* HH_LIGHT_CELL_OLD=1 = every light in reach, the four strongest */
    if (old < 0) { const char *e = getenv("HH_LIGHT_CELL_OLD"); old = e && e[0] == '1'; }
    if (old || s_cand_count < 0) return;
    float at[3] = { p[0], p[1] + 10.0f, p[2] };                /* 0x8c1157e4 */
    int cell = asw_cell_at(at);
    if (cell < 0) return;
    const int *list = NULL;
    int cn = asw_cell_lights(cell, &list), n_asw = g_asw_lights.count, n = 0;
    static int      idx[HH_MAX_CANDIDATES];
    static AswLight rec[HH_MAX_CANDIDATES];
    /* FUN_8c0c7216: the object's own sun, the moving lights, the cell's list */
    for (int i = 0; i < n_asw && n < HH_MAX_CANDIDATES; i++)
        if (g_asw_lights.lights[i].reg < 0) { idx[n] = i; rec[n++] = g_asw_lights.lights[i]; }
    for (int k = 0; k < s_cand_count && n < HH_MAX_CANDIDATES; k++)
        if (s_cand[k] >= n_asw) { idx[n] = s_cand[k]; rec[n++] = s_cand_light[k]; }
    for (int k = 0; k < cn && n < HH_MAX_CANDIDATES; k++)
        if (list[k] >= 0) { idx[n] = list[k]; rec[n++] = g_asw_lights.lights[list[k]]; }
    memcpy(s_cand, idx, (size_t)n * sizeof(idx[0]));
    memcpy(s_cand_light, rec, (size_t)n * sizeof(rec[0]));
    s_cand_count = n;
    s_cell_on = 1;
}

#define HH_OWN_SUN (-3)              /* its place in s_cand and s_sun_pick: no level light has it */
void hh_light_bind_own_sun(const float dir[3], const float colour[3])
{
    if (s_cand_count < 0) return;
    if (!s_cand_count || s_cand[0] != HH_OWN_SUN) {
        if (s_cand_count >= HH_MAX_CANDIDATES) s_cand_count = HH_MAX_CANDIDATES - 1;
        memmove(s_cand + 1, s_cand, (size_t)s_cand_count * sizeof(s_cand[0]));
        memmove(s_cand_light + 1, s_cand_light, (size_t)s_cand_count * sizeof(s_cand_light[0]));
        s_cand_count++;
    }
    AswLight *l = &s_cand_light[0];
    memset(l, 0, sizeof *l);
    l->type = ASW_LIGHT_SUN; l->intensity = 1.0f; l->reg = -1;
    memcpy(l->dir, dir, sizeof l->dir); memcpy(l->colour, colour, sizeof l->colour);
    s_cand[0] = HH_OWN_SUN;
    s_sun_pick = HH_OWN_SUN; s_sun_current = 1.0f; s_sun_current_on = 1;
}

void hh_light_begin_object(const float bounds[4])
{
    s_cell_on = 0;
    s_origin_on = 0; s_occl = 1.0f;
    s_cand_count = -1;
    if (!hh_lighting_active() || !bounds || !(bounds[3] > 0.0f)) return;
    int n_asw = g_asw_lights.count, n_static = asb_static_light_count();
    int n = 0;
    for (int i = 0; i < n_asw + n_static && n < HH_MAX_CANDIDATES; i++) {
        AswLight tmp; const AswLight *l;
        if (i < n_asw) l = &g_asw_lights.lights[i];
        else {
            float world[3];
            const AobLight *sl = asb_static_light_at(i - n_asw, world);
            if (!sl) continue;
            memset(&tmp, 0, sizeof(tmp));
            tmp.type = sl->type;
            memcpy(tmp.pos, world, sizeof(tmp.pos));
            memcpy(tmp.dir, sl->dir, sizeof(tmp.dir));
            tmp.falloff = sl->falloff; tmp.far_end = sl->far_end; tmp.intensity = sl->intensity;
            l = &tmp;
        }
        if (l->intensity <= 0.0f) continue;
        if (!light_reaches_sphere(l, bounds)) continue;
        s_cand[n] = i;
        if (i < n_asw) s_cand_light[n] = *l;
        else {
            /* the full record, as hh_light_vertex's own rebuild would make it */
            const AobLight *sl = asb_static_light_at(i - n_asw, NULL);
            memset(&s_cand_light[n], 0, sizeof(s_cand_light[n]));   /* (1155) colour_b = 0 */
            memcpy(s_cand_light[n].colour, sl->colour, sizeof(tmp.colour));
            s_cand_light[n].type = sl->type;
            memcpy(s_cand_light[n].pos, tmp.pos, sizeof(tmp.pos));
            memcpy(s_cand_light[n].dir, sl->dir, sizeof(tmp.dir));
            s_cand_light[n].hotspot = sl->hotspot; s_cand_light[n].falloff = sl->falloff;
            s_cand_light[n].intensity = sl->intensity;
            s_cand_light[n].far_start = sl->far_start; s_cand_light[n].far_end = sl->far_end;
            s_cand_light[n].near_end = sl->near_end;
        }
        n++;
    }
    s_cand_count = n;
    s_cand_stats_obj++; s_cand_stats_in += n; s_cand_stats_all += n_asw + n_static;

    /* (1155) The face OFFSET colour: FUN_8c0c7216's second accumulator --
     * colour B (light record +0x2c) weighted by each accepted light's
     * scalar, divided by their sum (frame[0x138], (82)) -- published to the
     * header's +0x30 and added after texturing (PCW 0x42E has the offset
     * bit; every vertex carries offset intensity 1.0).  One value per
     * gather, so per object here, evaluated at the object's centre with
     * the same <= 4 lights the vertex kernel would take.
     * HH_LIGHT_OFFSET=0 = without it, the old port. */
    /* (1451) WIDERRUFEN: raw 0x8c0c77d8..0x8c0c78f2 accumulates only
     * frame+0x210..0x218 (from frame+0x1cc = weight * light+0x20, colour A);
     * frame+0x200..0x208 are set to 0.0 at 0x8c0c7730..0x8c0c773e and
     * never written again, and 0x8c0c7942.. copies frame+0x1fc..0x208 =
     * (1, 0, 0, 0) into the header's +0x30.  The face offset colour of a
     * lit object is therefore always ZERO; colour B goes elsewhere (the
     * frame+0x19c array handed to the vertex kernel 0x8c0c6dd8).  The
     * offset made the bike and Jack olive-yellow in the S14 tunnel, where
     * the original video shows them near black (tyre (12..16, 7..9, 2..3)
     * against the port's (70, 47, 8)).  Default off; HH_LIGHT_OFFSET=1 =
     * the (1155) offset. */
    static int off_on = -1;
    if (off_on < 0) { const char *e = getenv("HH_LIGHT_OFFSET"); off_on = (e && e[0] == '1'); }
    if (off_on) {
        float sc[HH_MAX_ACTIVE_LIGHTS], cb[HH_MAX_ACTIVE_LIGHTS][3]; int na = 0;
        for (int k = 0; k < n; k++) {
            const AswLight *l = &s_cand_light[k];
            if (l->intensity <= 0.0f) continue;
            if (l->type == ASW_LIGHT_SUN && s_sun_pick != -1 && s_cand[k] != s_sun_pick) continue;   /* (1663) */
            float d[3];
            float s = light_at(l, s_origin_on ? s_origin : bounds, d);
            if (l->type == ASW_LIGHT_SUN && s_sun_current_on) s = s_sun_current;
            if (!(s > 0.0f)) continue;
            int slot = na;
            if (na >= HH_MAX_ACTIVE_LIGHTS) {
                int w = 0;
                for (int j = 1; j < HH_MAX_ACTIVE_LIGHTS; j++) if (sc[j] < sc[w]) w = j;
                if (sc[w] >= s) continue;
                slot = w;
            } else na++;
            sc[slot] = s; cb[slot][0] = l->colour_b[0]; cb[slot][1] = l->colour_b[1]; cb[slot][2] = l->colour_b[2];
        }
        float sum = 0.0f, acc[3] = { 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < na; k++) { sum += sc[k]; for (int j = 0; j < 3; j++) acc[j] += cb[k][j] * sc[k]; }
        uint8_t o[3] = { 0, 0, 0 };
        if (sum > 1e-4f)
            for (int j = 0; j < 3; j++) {
                float v = acc[j] / sum * 255.0f;
                o[j] = (uint8_t)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v + 0.5f);
            }
        if (getenv("HH_LIGHT_OFFSET_TRACE") && (o[0] | o[1] | o[2])) {
            static int shown = 0;
            if (shown++ < 12) fprintf(stderr, "[light] Offset (%d %d %d) aus %d Licht(ern) bei (%.0f %.0f %.0f)\n",
                                      o[0], o[1], o[2], na, bounds[0], bounds[1], bounds[2]);
        }
        if (getenv("HH_LIGHT_OFFSET_PROBE")) { o[0] = 255; o[1] = 0; o[2] = 255; }   /* (1155) sichtbar machen */
        kmySetOffsetColor(o[0], o[1], o[2]);
    }
}

void hh_light_print_active(const float at[3])
{
    for (int k = 0; k < s_cand_count; k++) {
        const AswLight *l = &s_cand_light[k];
        float d[3], v = light_at(l, at, d);
        if (l->type == ASW_LIGHT_SUN) {
            if (s_sun_pick != -1 && s_cand[k] != s_sun_pick) continue;
            v = (s_sun_current_on ? s_sun_current : v) * s_occl;
        }
        if (v > 0.0f)
            fprintf(stderr, "[light]   %d von %d Typ %d '%s' Staerke %.3f Farbe (%.2f %.2f %.2f) Lage (%.0f %.0f %.0f) Reichweite %.0f..%.0f\n",
                    s_cand[k], g_asw_lights.count, l->type, l->name, v, l->colour[0], l->colour[1], l->colour[2],
                    l->pos[0], l->pos[1], l->pos[2], l->far_start, l->far_end);
    }
}

void hh_light_end_object(void)
{
    s_cand_count = -1; s_cell_on = 0;
    s_origin_on = 0; s_occl = 1.0f;   /* (1191) */
    kmySetOffsetColor(0, 0, 0);    /* (1155) */
}

void hh_light_candidate_stats(long *objects, long *offered, long *total)
{
    if (objects) *objects = s_cand_stats_obj;
    if (offered) *offered = s_cand_stats_in;
    if (total)   *total   = s_cand_stats_all;
}

uint32_t hh_light_vertex(uint32_t argb, const float wp[3], const float wn[3],
                         const HhShadeConst *sc)
{
    if (!hh_lighting_active()) return argb;

    /* No normal means no NVER block on this object. Returning the colour
     * unchanged is deliberate: inventing a facing here would shade geometry by
     * distance alone, which looks like lighting but is not. */
    float nlen2 = dot3(wn, wn);
    if (nlen2 < 1e-8f) return argb;
    float inv = 1.0f / sqrtf(nlen2);
    float n[3] = { wn[0]*inv, wn[1]*inv, wn[2]*inv };

    /* Gather, ROM FUN_8c0c7216: attenuate every candidate, DROP the ones whose
     * scalar is not strictly positive (the `fcmp/gt fr3,fr2` + `bf` at
     * 0x8c0c762c -- a filter, not a colour branch, see todo.md (77)), and keep
     * at most four. The candidates come from the object's cell
     * (hh_light_set_cell, (1994)); without one every light in reach is offered. */
    float dirs[HH_MAX_ACTIVE_LIGHTS][3];
    float scal[HH_MAX_ACTIVE_LIGHTS];
    float tint[HH_MAX_ACTIVE_LIGHTS][3];
    int   n_active = 0;

    /* The level's own lights, then the ones props registered at runtime
     * (API[504]). The DC keeps them in separate tables too and its per-frame
     * gather walks both; merging them here into one candidate loop keeps the
     * four-light cap and the max-reduction below applying across the two,
     * which is what the ROM does. */
    int n_asw     = g_asw_lights.count;
    int n_static  = asb_static_light_count();
    int n_offer   = (s_cand_count >= 0) ? s_cand_count : n_asw + n_static;
    for (int ci = 0; ci < n_offer; ci++) {
        int i = (s_cand_count >= 0) ? s_cand[ci] : ci;
        AswLight tmp;
        const AswLight *l;
        if (s_cand_count >= 0) {
            l = &s_cand_light[ci];
        } else if (i < n_asw) {
            l = &g_asw_lights.lights[i];
        } else {
            float world[3];
            const AobLight *sl = asb_static_light_at(i - n_asw, world);
            if (!sl) continue;
            /* Rebuild an AswLight so the shared attenuation kernel applies
             * unchanged -- a registered light must behave exactly like the
             * same light loaded from a .ASW. */
            memset(&tmp, 0, sizeof(tmp));
            tmp.type = sl->type;
            memcpy(tmp.pos,    world,      sizeof(tmp.pos));
            memcpy(tmp.dir,    sl->dir,    sizeof(tmp.dir));
            memcpy(tmp.colour, sl->colour, sizeof(tmp.colour));
            tmp.hotspot   = sl->hotspot;
            tmp.falloff   = sl->falloff;
            tmp.intensity = sl->intensity;
            tmp.far_start = sl->far_start;
            tmp.far_end   = sl->far_end;
            tmp.near_end  = sl->near_end;
            l = &tmp;
        }
        if (l->intensity <= 0.0f) continue;
        if (l->type == ASW_LIGHT_SUN && s_sun_pick != -1 && i != s_sun_pick) continue;   /* (1663) */

        float d[3];
        float s = light_at(l, s_origin_on ? s_origin : wp, d);

        /* FUN_8c0c7216: a SUN light's scalar comes from the object, not
         * from the attenuation -- see lighting.h.  Applied before the
         * `s <= 0` filter, because that filter is testing the value the
         * ROM would actually have put in the slot. */
        if (l->type == ASW_LIGHT_SUN && s_sun_current_on) s = s_sun_current;
        {   static float force = -2.0f;
            if (force == -2.0f) { const char *e = getenv("HH_SUN_FORCE"); force = e ? (float)atof(e) : -1.0f; }
            if (force >= 0.0f && l->type == ASW_LIGHT_SUN) s = force; }
        float occl = l->type == ASW_LIGHT_SUN ? s_occl : 1.0f;     /* (1957) 0x8c0c75c0, colours 0x8c0c764a.. */
        s *= occl;

        s_type_seen[l->type & 3]++;
        if (s <= 0.0f) continue;
        s_type_kept[l->type & 3]++;

        int slot = n_active;
        if (n_active >= HH_MAX_ACTIVE_LIGHTS) {
            if (s_cell_on) break;            /* (1994) the first four */
            /* Full. The ROM keeps the first four its cell walk offers, which is
             * meaningful only because a cell's light set is already the
             * spatially relevant one. Without cells, "first four in file order"
             * would be arbitrary, so the weakest is evicted instead -- a
             * deliberate divergence, and the only one in this function. */
            int weakest = 0;
            for (int k = 1; k < HH_MAX_ACTIVE_LIGHTS; k++)
                if (scal[k] < scal[weakest]) weakest = k;
            if (scal[weakest] >= s) continue;
            slot = weakest;
        } else {
            n_active++;
        }

        dirs[slot][0] = d[0]; dirs[slot][1] = d[1]; dirs[slot][2] = d[2];
        scal[slot]    = s;
        tint[slot][0] = l->colour[0] * occl;
        tint[slot][1] = l->colour[1] * occl;
        tint[slot][2] = l->colour[2] * occl;
    }

    /* The reduction, ROM FUN_8c01047c: one ftrv computes all four lanes, then
     * the result is the MAXIMUM over them and the floor -- never a sum. This is
     * the single most consequential fact about the model; summing four lights
     * blows out to white everywhere they overlap, which is exactly what the
     * port used to do with its two hand-placed lights. */
    float best     = sc->floor;
    int   best_idx = -1;
    for (int k = 0; k < n_active; k++) {
        float d = sc->diffuse * dot3(n, dirs[k])
                + sc->intensity * scal[k];
        if (d > best) { best = d; best_idx = k; }
    }
    hh_light_last_best = best;   /* (1189) probe: the intensity before saturation */
    /* (1185) FUN_8c01047c stores the maximum unclamped (fmov fr4,@r4 at
     * 0x8c0104d2), and FUN_8c010744 hands it to the TA as the vertex's
     * Base Intensity (float, intensity colour type). The TA saturates that
     * float to 0..1 when it builds the 8-bit vertex colour (face colour x
     * intensity) -- the hardware cannot make a vertex brighter than its face
     * colour. The port let 1..2 through and so lit up to twice as bright.
     * HH_LIGHT_NO_SAT=1 = unclamped. */
    {   static int nosat = -1;
        if (nosat < 0) { const char *e = getenv("HH_LIGHT_NO_SAT"); nosat = (e && e[0] == '1'); }
        if (!nosat && best > 1.0f) best = 1.0f;
    }
    {   static int st = -1; if (st < 0) st = getenv("HH_LIGHT_STATS") ? 1 : 0;
        if (st) {   /* (1168) the dot of each kept light, and who won */
            static long cnt = 0, win = 0, pos = 0; static double sdot = 0;
            for (int k = 0; k < n_active; k++) { float dd = dot3(n, dirs[k]); sdot += dd; pos += dd > 0; cnt++; }
            win += best_idx >= 0;
            if (cnt && cnt % 200000 == 0) { fprintf(stderr, "[light]   Winkel mittel %.2f, positiv %.0f%%, Licht schlaegt Untergrenze %ld\n",
                                                sdot / 200000, 100.0 * pos / 200000, win); sdot = 0; pos = 0; win = 0; }
        }
    }

    /* Colour: a WEIGHTED SUM over the accepted lights, not the winner's tint.
     *
     * ROM (todo.md (81)), the gather's second loop at 0x8c0c77d8:
     *     w        = scalars[n] * <a global factor at frame+0x138>
     *     accA.rgb += colourA[n].rgb * w        -> frame+0x210..0x218
     *     (1451: there is NO accB -- frame+0x200..0x208 stay 0, raw 0x8c0c77d8..)
     * Both accumulators start as `(1.0, 0, 0, 0)` -- `fldi1` then three
     * `fldi0` at 0x8c0c7710 -- and are published to `[0x8c150dfc]+0x20`
     * and `+0x30`.
     *
     * So the model splits cleanly: `max` decides how BRIGHT a vertex is
     * (per vertex, monochrome, the ftrv kernel), `sum` decides what COLOUR
     * the lighting has. The previous code tinted by the winning light alone,
     * which was flagged as a stand-in and is now replaced.
     *
     * That `(1.0, 0, 0, 0)` also corrects (71)'s reading of this block as a
     * constant: it is the accumulator's INITIAL value, observed before
     * anything had been summed into it. */
    float sum[3] = { 0.0f, 0.0f, 0.0f };
    float wsum = 0.0f;
    for (int k = 0; k < n_active; k++) {
        float w = scal[k];
        sum[0] += tint[k][0] * w;
        sum[1] += tint[k][1] * w;
        sum[2] += tint[k][2] * w;
        wsum   += w;
    }
    /* Normalised, and this is ROM too (todo.md (82)) -- an earlier version of
     * this comment claimed the ROM left the accumulator unnormalised and that
     * dividing here was the port's own call. It is not. The global weight
     * `frame[0x138]` the loop above multiplies by is built at 0x8c0c777c as
     *     frame[0x138] = 0; for n: frame[0x138] += scalars[n];
     *     if (frame[0x138] > 1e-4f) frame[0x138] = 1.0f / frame[0x138];
     *     else                      skip the whole colour accumulation
     * i.e. exactly `1 / sum(scalars)`, making the accumulation a weighted
     * MEAN. The early-out is also why (71) saw the published block sitting at
     * its initial `(1,0,0,0)`: with no lights, nothing is ever summed in. */
    float tr = 1.0f, tg = 1.0f, tb = 1.0f;
    if (wsum > 1e-4f) {
        tr = sum[0] / wsum; tg = sum[1] / wsum; tb = sum[2] / wsum;
        /* Lights whose colour never got a COLO sub-tag parse as black. Treating
         * that as "no tint" keeps them lighting rather than erasing geometry. */
        if (tr <= 0.0f && tg <= 0.0f && tb <= 0.0f) { tr = tg = tb = 1.0f; }
    }
    (void)best_idx;

    static int stats_on = -1;
    if (stats_on < 0) stats_on = getenv("HH_LIGHT_STATS") ? 1 : 0;
    if (stats_on) {   /* (1156) Messspur: Lichtwert je Ecke, gemittelt */
        static long n = 0; static double sb = 0, st = 0; static float mn = 9, mx = 0; static int na_sum = 0;
        n++; sb += best; st += (tr + tg + tb) / 3.0; if (best < mn) mn = best; if (best > mx) mx = best; na_sum += n_active;
        if (n % 200000 == 0) { fprintf(stderr, "[light] %ld Ecken: Licht mittel %.2f (%.2f..%.2f), Toenung %.2f, Lichter je Ecke %.2f, Boden %.2f diff %.2f int %.2f\n",
                                       n, sb / 200000, mn, mx, st / 200000, na_sum / 200000.0, sc->floor, sc->diffuse, sc->intensity);
                               fprintf(stderr, "[light]   je Typ angeboten/behalten: 0:%ld/%ld 1:%ld/%ld 2:%ld/%ld 3:%ld/%ld\n",
                                       s_type_seen[0], s_type_kept[0], s_type_seen[1], s_type_kept[1],
                                       s_type_seen[2], s_type_kept[2], s_type_seen[3], s_type_kept[3]);
                               memset(s_type_seen, 0, sizeof s_type_seen); memset(s_type_kept, 0, sizeof s_type_kept);
                               sb = st = 0; mn = 9; mx = 0; na_sum = 0; }
    }
    float r = (float)((argb >> 16) & 0xFF) * best * tr;
    float g = (float)((argb >>  8) & 0xFF) * best * tg;
    float b = (float)((argb      ) & 0xFF) * best * tb;

    int ri = (int)(r + 0.5f); if (ri > 255) ri = 255; if (ri < 0) ri = 0;
    int gi = (int)(g + 0.5f); if (gi > 255) gi = 255; if (gi < 0) gi = 0;
    int bi = (int)(b + 0.5f); if (bi > 255) bi = 255; if (bi < 0) bi = 0;

    return (argb & 0xFF000000u) | ((uint32_t)ri << 16) | ((uint32_t)gi << 8) | (uint32_t)bi;
}

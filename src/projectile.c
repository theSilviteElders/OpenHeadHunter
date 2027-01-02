/* The 30-slot projectile pool.  See projectile.h for the ground truth,
 * the DC record layout, and the four places this port knowingly diverges. */

#include "dc_rng.h"
#include "deck_boss.h"
#include "seq_loader.h"
#include "footsteps.h"
#include "projectile.h"
#include "video_mode.h"
#include "tracer.h"
#include "kamui2.h"
#include "rigid_body.h"
#include "asb_level.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "act_loader.h"
#include "asb_vm.h"
#include "object.h"
#include "player_hp.h"
#include "hero_hit.h"
#include "positional_audio.h"
#include "impact_fx.h"
#include "decal.h"
#include "hull_world.h"

/* FUN_8c0d9380's inner do-while re-runs the sweep after every ricochet
 * until the step is used up.  It has no explicit iteration cap -- the loop
 * exits on `local_60`, set when the remaining step length reaches zero.
 * A cap is added here because a projectile trapped in a degenerate corner
 * of a hand-authored .ACT mesh would otherwise spin the frame forever;
 * the DC's 0.1-unit-thick leaf skin (act_loader.h, divergence 2) makes
 * that far less likely on hardware than it is here. */
#define PROJ_MAX_BOUNCES 4

/* Restitution on a ricochet.  Not a DC constant: FUN_8c0d9380 builds the
 * reflected direction through FUN_8c011526 (dot), FUN_8c0a792c and
 * FUN_8c0a7a12 (normalise), and whatever scale it applies is buried in
 * the same paired-single FPU noise as the spawn arithmetic. */
#define PROJ_BOUNCE_DAMPING 0.5f

/* Below this, a ricochet is treated as a stop rather than a slide. */
#define PROJ_MIN_SPEED 1.0f

/* Resting contact.  A bounce that leaves the surface slower than the
 * gravity a couple of frames will put back cannot actually leave it, and
 * treating it as a bounce anyway makes a grenade jitter on the floor
 * forever -- measured: the self-test's arcing shot logged a hit every
 * frame at the same spot, amplitude shrinking, never reaching
 * PROJ_MIN_SPEED because gravity re-accelerated it each step.  This is a
 * standard rigid-body rest condition, not a DC finding; FUN_8c0d9380's
 * own loop exits on the remaining step length and the DC's grenade never
 * gets here because the fuse retires it first. */
#define PROJ_REST_FRAMES 2.0f

/* How far off the surface a ricochet restarts.  The first version used
 * 0.05, which is nothing at this game's scale -- world coordinates run in
 * the tens of thousands and the character controller's own step height is
 * 50 units -- so the next sweep started on the surface it had just left
 * and hit the same polygon again at t~0.  Kept well under OBJ_STEP_HEIGHT
 * so it cannot push a projectile through thin geometry. */
#define PROJ_SURFACE_OFFSET 0.5f

static Projectile s_pool[PROJ_MAX];
static ProjHitFn  s_hit_cb;
static float      s_last_dt = 1.0f / 60.0f;

/* HH_PROJ_TEST=1 also turns on a per-hit trace.  Ordinary world hits are
 * silent otherwise -- a rifle burst would drown the log -- but they are
 * the majority case, so without this the self-test below proves only that
 * a slot was allocated. */
static int proj_trace(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *env = getenv("HH_PROJ_TEST");
        cached = (env && env[0] == '1') ? 1 : 0;
    }
    return cached;
}

/* ------------------------------------------------------------------ */
/* small vector helpers -- deliberately local, this module owns no
 * shared math header and object.c's own mul_3x4 is a matrix routine    */
/* ------------------------------------------------------------------ */

static void v_copy(float d[3], const float s[3]) { d[0]=s[0]; d[1]=s[1]; d[2]=s[2]; }

static float v_dot(const float a[3], const float b[3])
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

static float v_len(const float a[3]) { return sqrtf(v_dot(a, a)); }

static void v_mad(float d[3], const float a[3], const float b[3], float k)
{
    d[0] = a[0] + b[0]*k; d[1] = a[1] + b[1]*k; d[2] = a[2] + b[2]*k;
}

static int v_normalise(float a[3])
{
    float l = v_len(a);
    if (l < 1e-6f) return 0;
    a[0] /= l; a[1] /= l; a[2] /= l;
    return 1;
}

/* Uniform in [-1, 1] -- the shape of FUN_8c0d80c8's two `r*2-1` spread
 * terms, from the game's own sequence (FUN_8c0b6d16, (1941)). */
static float rand_signed(void)
{
    return dc_frand() * 2.0f - 1.0f;
}

/* ------------------------------------------------------------------ */

static ProjStunFn s_stun_cb;   /* (946) asb_enemy_stun_hit, installed by the script layer */
void projectile_set_hit_callback(ProjHitFn fn) { s_hit_cb = fn; }

/* FUN_8c0d7a34.  The DC also walks each slot's owning entity (+0x30) and
 * releases its sub-object records; this port has no such ownership link,
 * so clearing the array is the whole job. */
void projectile_reset_all(void)
{
    memset(s_pool, 0, sizeof(s_pool));
    tracer_reset();                                       /* (1317) FUN_8c0d7a34 -> FUN_8c0f17a8 */
}

int projectile_active_count(void)
{
    int n = 0;
    for (int i = 0; i < PROJ_MAX; i++) if (s_pool[i].active) n++;
    return n;
}

const Projectile *projectile_get(int slot)
{
    if (slot < 0 || slot >= PROJ_MAX) return NULL;
    return &s_pool[slot];
}

/* FUN_8c0d80c8.  The DC's search is `for (i = 0; i < 0x1e && slot->active;
 * i++)` -- first free slot, and if none is free it falls out of the loop
 * and spawns nothing rather than recycling the oldest.  Kept. */
/* Read out of 1ST_READ.BIN at 0x8C14B288, stride 0x48. See projectile.h.
 * Authored constants, so the exact bits are kept. */
static ProjDescriptor s_desc[PROJ_DESC_COUNT] = {   /* (1674) nicht mehr const: FUN_8c01c040 schreibt +0x08 */
    { 1, 0, 210.0f, 13000.0f, 10.0f },   /* (1081) +0x08 damage */
    { 0, 0, 100.0f, 13000.0f,  5.0f },
    { 1, 0, 400.0f, 13000.0f,  5.0f },
};

/* (1674) FUN_8c01c040 Modus 0/5: 0x8c14b290 = Zeile 0 +0x08 (Wp_Gun-Schaden)
 * fuer die Dauer des Aquadome-Kampfs auf 2,0 und zurueck. */
float projectile_descriptor_set_damage(int idx, float dmg)
{
    if (idx < 0 || idx >= PROJ_DESC_COUNT) return 0.0f;
    float old = s_desc[idx].damage;
    s_desc[idx].damage = dmg;
    return old;
}

const ProjDescriptor *projectile_descriptor(int idx)
{ return (idx >= 0 && idx < PROJ_DESC_COUNT) ? &s_desc[idx] : NULL; }

int projectile_spawn_desc(const float origin[3], const float dir[3],
                          int desc_idx, float damage, float life,
                          int armed, float spread_rad, int owner_slot)
{
    const ProjDescriptor *d = projectile_descriptor(desc_idx);
    if (!d) return -1;
    /* `desc[+0x14] * 100.0`; the DC's extra `/ (fps >> 1)` is its
     * per-frame conversion and cancels against this port's per-second
     * integration -- see projectile.h. Gravity 0: the descriptor has no
     * such field, and inventing one would be worse than a straight line. */
    int slot = projectile_spawn(origin, dir, d->motion,
                                d->speed * PROJ_DESC_SPEED_SCALE,
                                damage, 0.0f, life, armed, spread_rad, owner_slot);
    projectile_set_trail(slot, d->trail);               /* (1317) FUN_8c0d80c8: desc+1 */
    return slot;
}

/* (1317) the tracer's step: the ROM's +0x18 is the velocity per frame */
static void trail_start(Projectile *p)
{
    float st[3] = { p->vel[0] / 60.0f, p->vel[1] / 60.0f, p->vel[2] / 60.0f };
    int i = tracer_spawn(p->pos, st);
    p->trail = i >= 0 ? i + 1 : 0;
}

void projectile_set_trail(int slot, int on)
{
    if (slot < 0 || slot >= PROJ_MAX || !s_pool[slot].active) return;
    Projectile *p = &s_pool[slot];
    if (on && !p->trail_on) { p->trail_on = 1; trail_start(p); }
    else if (!on && p->trail_on) { if (p->trail) tracer_kill(p->trail - 1); p->trail = 0; p->trail_on = 0; }
}

/* (1317) FUN_8c0d8410: every hit ends the tracer (FUN_8c0f1b08) and a shot
 * that flies on from the impact gets a new one (FUN_8c0f17d4 at the impact
 * point with the new velocity, 0x8c0d89fa).  The port also restarts it for
 * the pass-through of (1092), which runs through the same hit code. */
static void trail_after_hit(Projectile *p)
{
    if (p->trail) { tracer_finish(p->trail - 1); p->trail = 0; }
    if (p->trail_on && p->active && !p->stopped) trail_start(p);
}

int projectile_spawn(const float origin[3], const float dir[3],
                     int motion, float speed, float damage,
                     float gravity, float life, int armed, float spread_rad,
                     int owner_slot)
{
    int slot = -1;
    for (int i = 0; i < PROJ_MAX; i++) {
        if (!s_pool[i].active) { slot = i; break; }
    }
    if (slot < 0) return -1;

    float d[3] = { dir[0], dir[1], dir[2] };
    if (!v_normalise(d)) return -1;

    /* Two independent random spread angles about the aim direction, the
     * shape of the DC's two FUN_8c0b6d16 calls.  Built here by perturbing
     * the direction along two axes orthogonal to it, then renormalising --
     * for the small angles a weapon cone actually uses this is
     * indistinguishable from the rotation the DC composes, and unlike the
     * decompiled version it is readable. */
    if (spread_rad > 0.0f) {
        float up[3] = { 0.0f, 1.0f, 0.0f };
        if (fabsf(d[1]) > 0.99f) { up[0] = 1.0f; up[1] = 0.0f; }
        float right[3] = {
            up[1]*d[2] - up[2]*d[1],
            up[2]*d[0] - up[0]*d[2],
            up[0]*d[1] - up[1]*d[0]
        };
        v_normalise(right);
        float u[3] = {
            d[1]*right[2] - d[2]*right[1],
            d[2]*right[0] - d[0]*right[2],
            d[0]*right[1] - d[1]*right[0]
        };
        float a = rand_signed() * spread_rad;
        float b = rand_signed() * spread_rad;
        d[0] += right[0]*tanf(a) + u[0]*tanf(b);
        d[1] += right[1]*tanf(a) + u[1]*tanf(b);
        d[2] += right[2]*tanf(a) + u[2]*tanf(b);
        if (!v_normalise(d)) return -1;
    }

    Projectile *p = &s_pool[slot];
    memset(p, 0, sizeof(*p));
    v_copy(p->pos,  origin);
    v_copy(p->prev, origin);
    p->vel[0] = d[0]*speed; p->vel[1] = d[1]*speed; p->vel[2] = d[2]*speed;
    p->gravity    = gravity;
    p->damage     = damage;
    p->life       = life > 0.0f ? life : 5.0f;
    p->radius     = 4.0f;   /* this port's number, not a DC constant */
    p->armed      = armed;
    p->motion     = motion;
    p->owner_slot = owner_slot;
    p->active     = 1;
    return slot;
}

/* ------------------------------------------------------------------ */
/* object sweep -- divergence 3                                         */
/* ------------------------------------------------------------------ */

/* Closest point on segment a->b to `c`, returned as the parameter t in
 * [0,1].  This is the same primitive FUN_8c097b7e implements and both
 * proximity scans (FUN_8c0d7c1a / FUN_8c0d7abc) call before their
 * distance test. */
static float closest_t_on_segment(const float a[3], const float b[3], const float c[3])
{
    float ab[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
    float ac[3] = { c[0]-a[0], c[1]-a[1], c[2]-a[2] };
    float denom = v_dot(ab, ab);
    if (denom < 1e-9f) return 0.0f;
    float t = v_dot(ac, ab) / denom;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t;
}

/* (1084) THE FIGURES' HIT BOXES.  The DC hits a figure through the
 * collision query's dynamic phase, i.e. through its COLS hulls -- on Jack
 * and the enemies ten 8-corner, 12-triangle boxes, each in its bone's local
 * frame (NODE = bone slot: 6 head, 3 torso about 61 x 40 x 27, the limbs
 * 0..55 along +x).  bone_table[slot] holds the bone's WORLD matrix once the
 * animation has run (object.c, root included), so a corner in the world
 * is v x bone_table[node].  Returns 1 and the segment parameter of the
 * nearest triangle the segment a->b crosses.  HH_PROJ_HIT_BOXES=0 = alt
 * (the sphere alone). */
static int hit_boxes_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PROJ_HIT_BOXES"); on = !(e && e[0] == '0'); }
    return on;
}
static void bone_point(const float m[12], const float v[3], float w[3])
{
    w[0] = v[0]*m[0] + v[1]*m[4] + v[2]*m[8]  + m[3];
    w[1] = v[0]*m[1] + v[1]*m[5] + v[2]*m[9]  + m[7];
    w[2] = v[0]*m[2] + v[1]*m[6] + v[2]*m[10] + m[11];
}
/* Moeller-Trumbore on the segment a->b; t in [0, 1] */
static int seg_tri(const float a[3], const float b[3], const float p0[3], const float p1[3],
                   const float p2[3], float *t_out)
{
    float d[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
    float e1[3] = { p1[0]-p0[0], p1[1]-p0[1], p1[2]-p0[2] };
    float e2[3] = { p2[0]-p0[0], p2[1]-p0[1], p2[2]-p0[2] };
    float h[3] = { d[1]*e2[2]-d[2]*e2[1], d[2]*e2[0]-d[0]*e2[2], d[0]*e2[1]-d[1]*e2[0] };
    float det = e1[0]*h[0] + e1[1]*h[1] + e1[2]*h[2];
    if (fabsf(det) < 1e-9f) return 0;
    float inv = 1.0f / det;
    float s[3] = { a[0]-p0[0], a[1]-p0[1], a[2]-p0[2] };
    float u = inv * (s[0]*h[0] + s[1]*h[1] + s[2]*h[2]);
    if (u < 0.0f || u > 1.0f) return 0;
    float q[3] = { s[1]*e1[2]-s[2]*e1[1], s[2]*e1[0]-s[0]*e1[2], s[0]*e1[1]-s[1]*e1[0] };
    float v = inv * (d[0]*q[0] + d[1]*q[1] + d[2]*q[2]);
    if (v < 0.0f || u + v > 1.0f) return 0;
    float t = inv * (e2[0]*q[0] + e2[1]*q[1] + e2[2]*q[2]);
    if (t < 0.0f || t > 1.0f) return 0;
    *t_out = t;
    return 1;
}
/* (1093) A PROP is hittable only through its COLS hulls: the DC's dynamic
 * phase sees just objects registered into the BSPT with collision polygons
 * ((643), FUN_8c116178's leaf gate) -- Hq\E3_HQ2_LIGHTCHANGE_01 (no COLS,
 * sphere r = 1258) caught shots in the port, the cans/crates/bikes all
 * carry hulls.  The hull corners are object-local (as the doors', hero_body
 * .c).  -1 = no hulls (not hittable), 0 = missed, 1 = hit.
 * HH_PROJ_PROP_HULLS=0 = alt (the sphere for every prop). */
static int prop_hulls_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PROJ_PROP_HULLS"); on = !(e && e[0] == '0'); }
    return on;
}
/* (1100) the struck hull's flags (FUN_8c0bfb48 record+2: 0x1000 Shot,
 * 0x2000 Decal, the low bits the material) and the triangle's world normal
 * facing the shooter -- the frame's +0x2a / +0x0c for an object hit */
static unsigned s_hull_flags;
static float    s_hull_normal[3];
static unsigned s_hull_mask;        /* (1785) 0 = every hull, else only those with one of the bits */
static int prop_hull_hit(const GameObject *obj, const float a[3], const float b[3], float *t_out)
{
    const AOBModel *m = obj->aob_model;
    if (!m || m->hull_count <= 0) return -1;
    int any = 0; float best = 2.0f;
    for (int h = 0; h < m->hull_count; h++)
        for (int k = 0; k < m->hulls[h].ntri; k++) {
            if (s_hull_mask && !(m->hulls[h].flags & s_hull_mask)) break;
            const uint16_t *tr = m->hull_tris[m->hulls[h].tri0 + k];
            float w[3][3]; int ok = 1;
            for (int j = 0; j < 3; j++) {
                int vi = m->hulls[h].vert0 + tr[j];
                if (tr[j] >= m->hulls[h].nvert || vi >= m->hull_nverts) { ok = 0; break; }
                obj_hull_point_world(obj, h, m->hull_verts[vi], w[j]);   /* (1111) through the node */
            }
            float t;
            if (ok && seg_tri(a, b, w[0], w[1], w[2], &t) && t < best) {
                best = t; any = 1;
                float e1[3] = { w[1][0]-w[0][0], w[1][1]-w[0][1], w[1][2]-w[0][2] };
                float e2[3] = { w[2][0]-w[0][0], w[2][1]-w[0][1], w[2][2]-w[0][2] };
                float n[3] = { e1[1]*e2[2] - e1[2]*e2[1], e1[2]*e2[0] - e1[0]*e2[2], e1[0]*e2[1] - e1[1]*e2[0] };
                float d[3] = { b[0]-a[0], b[1]-a[1], b[2]-a[2] };
                float nl = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
                if (nl > 0.0f) { if (n[0]*d[0] + n[1]*d[1] + n[2]*d[2] > 0.0f) nl = -nl;
                                 for (int k = 0; k < 3; k++) s_hull_normal[k] = n[k] / nl; }
                s_hull_flags = m->hulls[h].flags;
            }
        }
    if (any) *t_out = best;
    if (getenv("HH_PROJ_BOX_TRACE")) {
        static int n = 0;
        if (n++ < 40) {
            float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
            for (int v = 0; v < m->hull_nverts; v++) { float w[3]; obj_local_to_world(obj, m->hull_verts[v], w);
                for (int k = 0; k < 3; k++) { if (w[k] < lo[k]) lo[k] = w[k]; if (w[k] > hi[k]) hi[k] = w[k]; } }
            fprintf(stderr, "[projectile] Huelle '%s' (%d): %s; Welt x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f, Strecke (%.0f,%.0f,%.0f)->(%.0f,%.0f,%.0f)\n",
                    obj->name, m->hull_count, any ? "Treffer" : "vorbei", lo[0], hi[0], lo[1], hi[1], lo[2], hi[2],
                    a[0], a[1], a[2], b[0], b[1], b[2]);
        }
    }
    return any;
}

/* -1 = the object has no hit boxes (use the sphere), 0 = missed, 1 = hit */
static int hit_boxes(const GameObject *obj, const float a[3], const float b[3], float *t_out)
{
    const AOBModel *m = obj->aob_model;
    if (!hit_boxes_on() || !m || m->hull_count <= 0 || !obj->anim) return -1;
    int any = 0; float best = 2.0f;
    for (int h = 0; h < m->hull_count; h++) {
        int slot = m->hulls[h].node;
        if (slot < 0 || slot >= AOB_MAX_BONE_SLOTS) continue;
        const float *bm = m->bone_table[slot];
        for (int k = 0; k < m->hulls[h].ntri; k++) {
            const uint16_t *tr = m->hull_tris[m->hulls[h].tri0 + k];
            float w[3][3]; int ok = 1;
            for (int j = 0; j < 3; j++) {
                int vi = m->hulls[h].vert0 + tr[j];
                if (tr[j] >= m->hulls[h].nvert || vi >= m->hull_nverts) { ok = 0; break; }
                bone_point(bm, m->hull_verts[vi], w[j]);
            }
            float t;
            if (ok && seg_tri(a, b, w[0], w[1], w[2], &t) && t < best) { best = t; any = 1; }
        }
    }
    if (any) *t_out = best;
    if (getenv("HH_PROJ_BOX_TRACE")) {
        static int n = 0;
        if (n++ < 2000) fprintf(stderr, "[projectile] Trefferquader '%s': %d Huellen -> %s\n",
                              obj->name, m->hull_count, any ? "Treffer" : "vorbei");
    }
    return any;
}

/* Nearest object whose bounding sphere the segment a->b enters.  Returns
 * the slot index and writes the parametric distance, or -1.
 *
 * GameObject.bounds is (cx, cy, cz, radius) and has exactly one writer in
 * this codebase -- asw_loader.c, three places -- and that writer stores a
 * WORLD-SPACE centre (tmp_pos / prop_matr[3,7,11]), not an offset from
 * obj->pos.  An earlier version of this function added obj->pos to it and
 * double-counted the position.  Worse, every other object-creation path
 * (objman_create_from_aob, the AGD DYNO spawns, api_368's NPC spawns)
 * never touches bounds at all, so radius stays 0 -- which is why the
 * self-test's first run reported "no eligible object to aim at" in a
 * level with 8 spawned DYNO objects.  A bounds-only sweep would have been
 * silently dead for everything except ASW scene props.
 *
 * So: use bounds as a world centre when its radius is set, otherwise fall
 * back to the object's own position and its AOB model radius, and to a
 * character-sized default when there is no model either. */
#define PROJ_DEFAULT_OBJ_RADIUS 60.0f

#define PROJ_CHARACTER_CENTRE_Y  90.0f
#define PROJ_CHARACTER_RADIUS   100.0f

static float object_sphere(const GameObject *obj, int slot, float centre[3])
{
    if (obj->bounds[3] > 0.0f) {
        centre[0] = obj->bounds[0];
        centre[1] = obj->bounds[1];
        centre[2] = obj->bounds[2];
        return obj->bounds[3];
    }
    centre[0] = obj->pos[0];
    centre[1] = obj->pos[1];
    centre[2] = obj->pos[2];
    if (obj->anim || asb_enemy_index_for_object(slot) >= 0 || slot == asb_get_player_slot()) {
        /* (643) A skinned character: its AOB bounds describe the BIND pose
         * (a biker's come out as centre (67,6,6), r=89 -- the cloud lies
         * along X), which says nothing about where the animated body is.
         * The DC hits the skinned mesh itself; this port uses a body-sized
         * sphere on the standing figure: 90 up from the feet, r=100. */
        centre[1] += PROJ_CHARACTER_CENTRE_Y;
        return PROJ_CHARACTER_RADIUS;
    }
    if (obj->aob_model && obj->aob_model->radius > 0.0f) {
        /* (643) The model's radius is about its bounding-box CENTRE, not
         * its origin: a biker's origin is at the feet and its centre ~90
         * units up, so a sphere at the origin missed every chest-high
         * shot by 30 units.  Rotate the centre by the object's yaw; the
         * x/z part is small for characters, so the yaw-only rotation is
         * exact enough where it matters. */
        const float *c = obj->aob_model->center;
        float s = sinf(obj->rot[1]), k = cosf(obj->rot[1]);
        centre[0] += c[0]*k + c[2]*s;
        centre[1] += c[1];
        centre[2] += -c[0]*s + c[2]*k;
        return obj->aob_model->radius;
    }
    return PROJ_DEFAULT_OBJ_RADIUS;
}

static unsigned s_sweep_flags;      /* (1100) the best hit's hull flags, 0 = no hull */
static float    s_sweep_normal[3];
static int sweep_objects(const float a[3], const float b[3], float proj_radius,
                         int exclude_slot, float *out_t, float out_point[3])
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return -1;

    int   best      = -1;
    int   best_hull = 0; unsigned best_flags = 0; float best_n[3] = { 0, 0, 0 };   /* (1100) */
    float best_t    = 2.0f;

    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!obj || i == exclude_slot) continue;
        if (!(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->flags & OBJ_FLAG_STATIC) continue;   /* level geometry: the .ACT tree owns it */
        /* (643) The DC's dynamic phase only sees objects registered into the
         * BSPT (visible, with collision polygons -- FUN_8c116178's leaf
         * gate).  A hidden prop or an FX placeholder (FX_fuelpump1's
         * explosion light stood in front of every shot in S22_GS) is not
         * in that tree, so it cannot be hit here either. */
        if (!(obj->flags & OBJ_FLAG_VISIBLE)) continue;
        if (obj->render_mode == 2) continue;
        if (obj->hit_off) continue;                   /* (777) collider switched off (a dead rat) */
        if (!obj->aob_model || obj->aob_model->vertex_count <= 0) continue;

        int hull_now = 0;                              /* (1100) */
        float c[3];
        float r = object_sphere(obj, i, c) + proj_radius;
        if (r <= 0.0f) continue;

        float t = closest_t_on_segment(a, b, c);
        float q[3];
        q[0] = a[0] + (b[0]-a[0])*t;
        q[1] = a[1] + (b[1]-a[1])*t;
        q[2] = a[2] + (b[2]-a[2])*t;
        float dx = q[0]-c[0], dy = q[1]-c[1], dz = q[2]-c[2];
        /* (654) A segment that STARTS inside the sphere is a shot fired
         * from within a prop's over-approximating bounds (a biker next
         * to S22_GS's burning car, r=313): the DC tests the mesh, which
         * is not there; the sphere is.  Let it out. */
        /* (1080) ...but only for props.  A figure's sphere (hero, enemy:
         * 90 up, r=100) is no over-approximation -- the mesh IS there, and an
         * enemy firing from 80 units away started inside Jack's sphere, so
         * not one point-blank shot hit him (todo (1079)).  A figure the
         * segment starts in is hit at t = 0 when the shot passes within 0.4 r
         * of its centre -- the torso, a port stand-in for the DC's mesh test,
         * so that a pellet sprayed 50 degrees off still misses.
         * HH_PROJ_INSIDE_SKIP_ALL=1 = alt. */
        {
            static int skip_all = -1;
            if (skip_all < 0) { const char *e = getenv("HH_PROJ_INSIDE_SKIP_ALL"); skip_all = (e && e[0] == '1'); }
            int figure = i == asb_get_player_slot() || asb_enemy_index_for_object(i) >= 0 || deck_boss_is_boss(i);   /* (1747) */
            float sx = a[0]-c[0], sy = a[1]-c[1], sz = a[2]-c[2];
            int inside = sx*sx + sy*sy + sz*sz < r*r;
            if (!figure && prop_hulls_on()) {             /* (1093) props: the hulls decide */
                if (!inside && dx*dx + dy*dy + dz*dz > r*r) continue;   /* the sphere as broad phase */
                float tp;
                if (prop_hull_hit(obj, a, b, &tp) != 1) continue;
                hull_now = 1;
                t = tp;
                q[0] = a[0] + (b[0]-a[0])*t; q[1] = a[1] + (b[1]-a[1])*t; q[2] = a[2] + (b[2]-a[2])*t;
                dx = dy = dz = 0.0f;
                goto take;
            }
            if (inside && (skip_all || !figure)) continue;
            /* (1084) a figure with hit boxes: the boxes decide, inside or not */
            float tb;
            int hb = figure ? hit_boxes(obj, a, b, &tb) : -1;
            if (hb == 0) continue;
            if (hb == 1) {
                t = tb;
                q[0] = a[0] + (b[0]-a[0])*t; q[1] = a[1] + (b[1]-a[1])*t; q[2] = a[2] + (b[2]-a[2])*t;
                dx = dy = dz = 0.0f;
            } else if (inside) {
                float core = 0.4f * (r - proj_radius);
                if (dx*dx + dy*dy + dz*dz > core*core) continue;   /* passes beside the torso */
                t = 0.0f; q[0] = a[0]; q[1] = a[1]; q[2] = a[2];
                dx = dy = dz = 0.0f;
            }
        }
        if (proj_trace() && dx*dx + dy*dy + dz*dz < 4.0f*r*r)
            fprintf(stderr, "[projectile]   sweep near '%s': t=%.2f miss=%.0f r=%.0f\n",
                    obj->name, t, sqrtf(dx*dx + dy*dy + dz*dz), r);
        if (dx*dx + dy*dy + dz*dz > r*r) continue;
take:
        if (t < best_t) {
            best_t = t;
            best   = i;
            best_hull = hull_now;
            if (hull_now) { best_flags = s_hull_flags; memcpy(best_n, s_hull_normal, sizeof best_n); }
            if (out_point) { out_point[0]=q[0]; out_point[1]=q[1]; out_point[2]=q[2]; }
        }
    }
    if (best >= 0 && out_t) *out_t = best_t;
    s_sweep_flags = (best >= 0 && best_hull) ? best_flags : 0;
    memcpy(s_sweep_normal, best_n, sizeof s_sweep_normal);
    return best;
}

/* (1785) FUN_8c116800 for props: the nearest object hull on a segment whose
 * flags share a bit with `mask` (rec+0x28). -1 = none. */
int projectile_hull_on_segment(const float a[3], const float b[3], unsigned mask, const GameObject *self, float *t_out)
{
    ObjectManager *mgr = objman_get_global();
    int best = -1; float best_t = 2.0f;
    s_hull_mask = mask;
    for (int i = 0; mgr && i < mgr->count; i++) {
        const GameObject *o = mgr->slots[i];
        if (!o || o == self || !(o->flags & OBJ_FLAG_ACTIVE) || !(o->flags & OBJ_FLAG_VISIBLE) || o->hit_off) continue;
        if (!o->aob_model || !(o->aob_model->col_flags & mask)) continue;
        float t;
        if (prop_hull_hit(o, a, b, &t) == 1 && t < best_t) { best_t = t; best = i; }
    }
    s_hull_mask = 0;
    if (best >= 0 && t_out) *t_out = best_t;
    return best;
}

int projectile_body_on_segment(const float a[3], const float b[3], unsigned mask, int skip1, int skip2)
{
    ObjectManager *mgr = objman_get_global();
    float mid[3], len2 = 0.0f;
    for (int k = 0; k < 3; k++) { mid[k] = 0.5f * (a[k] + b[k]); len2 += (b[k] - a[k]) * (b[k] - a[k]); }
    float half = 0.5f * sqrtf(len2);
    int found = -1;
    s_hull_mask = mask;
    for (int i = 0; mgr && i < mgr->count && found < 0; i++) {
        const GameObject *o = mgr->slots[i];
        if (!o || i == skip1 || i == skip2 || !(o->flags & OBJ_FLAG_ACTIVE) || !(o->flags & OBJ_FLAG_VISIBLE) || o->hit_off) continue;
        if (!o->aob_model || !(o->aob_model->col_flags & mask)) continue;
        float dx = o->pos[0] - mid[0], dy = o->pos[1] - mid[1], dz = o->pos[2] - mid[2];
        float reach = half + (o->anim ? 250.0f : o->aob_model->radius + 250.0f);
        if (dx*dx + dy*dy + dz*dz > reach * reach) continue;
        float t;
        if ((o->anim ? hit_boxes(o, a, b, &t) : prop_hull_hit(o, a, b, &t)) == 1) found = i;
    }
    s_hull_mask = 0;
    return found;
}

/* (1748) the first object on a segment, boxes and hulls -- the dynamic
 * phase of a `_dec` query */
int projectile_object_on_segment(const float a[3], const float b[3], float *t)
{
    float p[3];
    return sweep_objects(a, b, 0.0f, -1, t, p);
}
int projectile_object_on_segment_but(const float a[3], const float b[3], int but, float *t)
{
    float p[3];
    return sweep_objects(a, b, 0.0f, but, t, p);
}

/* (2092) The props' COLS hulls for a rigid body (FUN_8c0a538a's `_dec` query,
 * mask 0x3000, exclusion list = hero, enemies, every rigid body's object).
 * Returns the nearest prop or -1; word = its hull word, n = the normal
 * towards a. */
int projectile_prop_on_segment(const float a[3], const float b[3], unsigned mask, float *t_out, float n_out[3], unsigned *word)
{
    ObjectManager *mgr = objman_get_global();
    int best = -1; float bt = 2.0f;
    if (!mgr) return -1;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = mgr->slots[i];
        if (!o || !(o->flags & OBJ_FLAG_ACTIVE) || (o->flags & OBJ_FLAG_STATIC) || !(o->flags & OBJ_FLAG_VISIBLE)) continue;
        if (o->render_mode == 2 || o->hit_off || !o->aob_model || o->aob_model->hull_count <= 0) continue;
        if (i == asb_get_player_slot() || asb_enemy_index_for_object(i) >= 0 || rb_world_for_object(i) >= 0) continue;
        float c[3], r = object_sphere(o, i, c), t = closest_t_on_segment(a, b, c), d2 = 0.0f;
        for (int k = 0; k < 3; k++) { float q = a[k] + (b[k] - a[k]) * t - c[k]; d2 += q * q; }
        if (d2 > r * r) continue;
        unsigned keep = s_hull_mask; float tp;
        s_hull_mask = mask;
        int hit = prop_hull_hit(o, a, b, &tp) == 1;
        s_hull_mask = keep;
        if (!hit || tp >= bt) continue;
        bt = tp; best = i; *word = s_hull_flags; memcpy(n_out, s_hull_normal, sizeof s_hull_normal);
    }
    *t_out = bt;
    return best;
}

/* (1085) THE IMPACT SOUNDS of FUN_8c0d8410.  Group 33 (G_8c240108,
 * filled at 0x8c0762de): 0 PunchGun, 1 PunchGun2, 2 ConcreteImpact1,
 * 3 MetalImpact1, 4 FleshImpact1, 5 GlassImpact1.  Each use has its own
 * lock on the clock G_8c14a220 (30-Hz ticks): it plays only once the clock
 * has passed the lock, then the lock = clock + n.
 *   the hero hit:  slot 4, 0.2, reach 1000, lock 2  (0x8c0d85d0..0x8c0d85f4)
 *   an enemy hit:  slot 4, 1.0, reach 1000, lock 2  (0x8c0d86ae..0x8c0d86d2)
 *   the world, outside VR (flag 0xbd/1 clear) and on material 2 or 7: a
 *     random BulletRicohet1..8 (group 10, G_8c2400ac: 8 slots, (1099)), 1.0, 1000..2000,
 *     lock 2 (0x8c0d8a16..0x8c0d8a5c); then by material
 *       2      ConcreteImpact1, 1.0, 1000..2000, lock 5   (0x8c0d8ac8)
 *       7, 11  MetalImpact1,    0.5,  500..2000, lock 5   (0x8c0d8b02)
 *       9      GlassImpact1,    1.0, 1000..2000           (0x8c0d8bc8)
 *       11     Lab\LBCold2 (a .SEQ, 2 s) as well, 1.0, 0..800, lock 51, only where
 *              API[378](11, 1) registered it (S27_HQ_3, S48_HQ_3, SXX_LAB_FOYER;
 *              else G_8c240164 = -1) (0x8c0d8b1a..0x8c0d8b64) (1930)
 * HH_IMPACT_SOUND=0 = alt. */
static float s_impact_clock;
static float s_lock_hero, s_lock_enemy, s_lock_rico, s_lock_conc, s_lock_metal, s_lock_glass;
static float s_lock_cold;       /* (1930) G_8c151dd8 */
static float s_lock_rico2;      /* (1087) G_8c151dc4, the ricochet's own lock */
static int   s_dc_ricochet;     /* (1087) set by resolve_hit: reflect without damping */
/* (1100) the world sounds' locks (G_8c151dc4/dc8/dcc/dd0/dd4) are re-armed
 * only for a shot WITHOUT a shooter (+0x24 == 0, 0x8c0d894a, 0x8c0d8a4e,
 * 0x8c0d8acc, 0x8c0d8b06, 0x8c0d8bcc): an enemy's bullet checks them but
 * leaves them as they are.  HH_IMPACT_LOCK_ALL=1 = alt. */
static int   s_lock_keep;
static void  lock_keep_for(const Projectile *p)
{
    static int all = -1;
    if (all < 0) { const char *e = getenv("HH_IMPACT_LOCK_ALL"); all = (e && e[0] == '1'); }
    s_lock_keep = !all && p->owner_slot >= 0 && asb_enemy_index_for_object(p->owner_slot) >= 0;
}

static void impact_play(float *lock, int n, const char *name, const float at[3],
                        float gain, float ref, float reach)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_IMPACT_SOUND"); on = !(e && e[0] == '0'); }
    if (!on || !(s_impact_clock > *lock)) return;
    if (!s_lock_keep) *lock = s_impact_clock + (float)n;
    int h = pos_audio_emitter_start(name, at[0], at[1], at[2], ref, reach, gain, 0, 1);
    if (getenv("HH_IMPACT_TRACE"))
        fprintf(stderr, "[impact] %s %.1f bei (%.0f, %.0f, %.0f) -> %s\n", name, gain, at[0], at[1], at[2],
                h >= 0 ? "spielt" : "kein Klang");
}

static void impact_world(const ProjHit *hit)
{
    unsigned m = hit->material & 0x3fu;
    { const char *e = getenv("HH_IMPACT_MATERIAL"); if (e) m = (unsigned)atoi(e); }      /* probe */
    if ((m == 2 || m == 7) && !asb_cond_flag_query(0xbd, 1)) {
        char rn[40];
        snprintf(rn, sizeof rn, "Weapons\\BulletRicohet%d", 1 + dc_rand_range(0, 7));
        impact_play(&s_lock_rico, 2, rn, hit->point, 1.0f, 1000.0f, 2000.0f);
    }
    if (m == 2)                impact_play(&s_lock_conc,  5, "Weapons\\ConcreteImpact1", hit->point, 1.0f, 1000.0f, 2000.0f);
    else if (m == 7 || m == 11) impact_play(&s_lock_metal, 5, "Weapons\\MetalImpact1",    hit->point, 0.5f,  500.0f, 2000.0f);
    if (m == 11 && footsteps_material_tier(11) > 0 && s_impact_clock > s_lock_cold) {   /* (1930) the cold pipe hisses */
        static SeqSound cold; static int have = -1;
        const char *off = getenv("HH_IMPACT_SOUND");
        if (have < 0) have = seq_load("HEADHUNTER\\SAMPLES\\LAB\\LBCOLD2.SEQ", &cold) && cold.entry_count > 0;
        if (have && !(off && off[0] == '0')) {
            if (!s_lock_keep) s_lock_cold = s_impact_clock + 51.0f;
            int h = seq_play_at(&cold, hit->point[0], hit->point[1], hit->point[2], 0.0f, 800.0f, 1.0f);
            if (getenv("HH_IMPACT_TRACE")) fprintf(stderr, "[impact] Lab\\LBCold2 bei (%.0f, %.0f, %.0f) -> %s\n",
                                                   hit->point[0], hit->point[1], hit->point[2], h >= 0 ? "spielt" : "kein Klang");
        }
    }
    if (m == 9)                impact_play(&s_lock_glass, 5, "Weapons\\GlassImpact1",    hit->point, 1.0f, 1000.0f, 2000.0f);
}

/* ------------------------------------------------------------------ */
/* hit resolution -- FUN_8c0d8410 / FUN_8c0d8d98                        */
/* ------------------------------------------------------------------ */

/* FUN_8c0d8410 opens with `if ((hit->surface_mask & 0x1000) != 0)`, and
 * FUN_8c0d9380 routes that case to FUN_8c0d8d98 instead.  Bit 0x1000 sits
 * in the category half of the packed leaf word (act_loader.h: the low 6
 * bits are the material, the top ten are categories), so it marks a
 * surface class, not a material value. */
#define ACT_SURFACE_SPECIAL 0x1000u
#define PROJ_WORLD_QUERY_MASK 0x7000u   /* FUN_8c0d9380: 0x700f, categories only */

extern int asb_dec_query_segment_mode3(const float a[3], const float b[3], unsigned mask, ActHit *out);   /* (2080) */
extern int asb_dec_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);
/* (1260) FUN_8c0d9384 0x8c0d94f6: FUN_8c0470da(_dec, ., ., MODE 3, rec+0x28 =
 * 0x700f) -> the two-sided walk.  HH_PROJ_ROM=0 = the old ray test. */
static int proj_world_query(const float a[3], const float b[3], unsigned mask, ActHit *h);
extern int asb_dec_query_segment_masked(const float a[3], const float b[3],
                                        unsigned query_mask, ActHit *out);

static int  blast_now(int slot, Projectile *p, const float at[3]);   /* (966) */
static void guided_tick(Projectile *p);

static void resolve_hit(int slot, Projectile *p, const ProjHit *hit)
{
    /* (966) 0x8c0d9524: Shot category (objects carry 0x1000 in COLS, (954))
     * and a blast radius -> FUN_8c0d8d98 instead of FUN_8c0d8410 */
    if ((hit->kind == PROJ_HIT_OBJECT || hit->kind == PROJ_HIT_WORLD_SPECIAL) && blast_now(slot, p, hit->point))
        return;
    switch (hit->kind) {
    case PROJ_HIT_OBJECT: {
        /* FUN_8c0d8410 compares the struck object against _DAT_8c2e1a38
         * (the player) and calls FUN_8c10e8b6 -- the damage primitive
         * player_hp.h already names -- otherwise it walks the enemy table
         * and notifies the one that was hit. */
        if (hit->object_slot == asb_get_player_slot()) {
            /* (722)/(1021) FUN_8c10e8b6: the HP (with the 0.75 bonus), the
             * running total, the rumble and the reaction -- kind 1, the shot. */
            float left;
            {
                ObjectManager *mgr = objman_get_global();
                GameObject *pl = mgr ? objman_get(mgr, hit->object_slot) : NULL;
                left = pl ? hero_hit_damage(pl, p->pos, p->damage, 1) : player_hp_damage(p->damage);
            }
            fprintf(stderr, "[projectile] slot %d hit the player for %.0f (%.0f left)\n",
                    slot, p->damage, left);
            impact_play(&s_lock_hero, 2, "Weapons\\FleshImpact1", hit->point, 0.2f, 0.0f, 1000.0f);   /* (1085) */
        } else {
            ObjectManager *mgr = objman_get_global();
            GameObject *obj = mgr ? objman_get(mgr, hit->object_slot) : NULL;
            /* (642) FUN_8c0d8410's enemy-table walk: the enemy whose +0x1c
             * is the struck object takes the hit (FUN_8c05b28c, variant
             * 1 while the projectile is still armed, 0 once it is not). */
            /* (653) FUN_8c05b28c's last argument: 1 = the damage path
             * (Shot 0x40, the hit counter), 0 = event 0x21 plus the
             * Shot_By_Enemy message only.  (1099) Corrected reason: the
             * DC's enemies DO shoot through this pool ((1079), FUN_8c067c94
             * -> FUN_8c0d80c8), and record +0x24 is the SHOOTER's enemy
             * record (r6 at spawn), not an "armed" flag -- 0x8c0d861e takes
             * the no-damage path for +0x24 != 0.  An enemy's bullet never
             * hurts another enemy; the owner test below is exactly that. */
            int variant = p->armed ? 1 : 0;
            if (p->owner_slot >= 0 && asb_enemy_index_for_object(p->owner_slot) >= 0) variant = 0;
            /* (946) 0x8c0d863c: descriptor byte 3 == 2 (the NeuroStunner)
             * takes FUN_8c05b558 -- the stun message -- INSTEAD of the
             * damage path.  HH_STUN=0 = the old damage path. */
            static int stun_on = -1;
            if (stun_on < 0) { const char *se = getenv("HH_STUN"); stun_on = !(se && se[0] == '0'); }
            int enemy = (stun_on && s_stun_cb && p->kind == 2 && variant == 1)
                      ? s_stun_cb(hit->object_slot, p->vel)
                      : asb_enemy_hit_ex(hit->object_slot, p->damage, variant, p->prev, p->heavy);
            if (enemy) impact_play(&s_lock_enemy, 2, "Weapons\\FleshImpact1", hit->point, 1.0f, 0.0f, 1000.0f);   /* (1085) */
            /* (653) FUN_8c0d8410, first branch: an object that owns a
             * rigid-body world (FUN_8c0cfc8c finds it by owner) is KICKED
             * -- FUN_8c0a4168(world, 0, &v) with the shot's velocity, then
             * FUN_8c0a41f4(world, 0, (1,1,1)).  That is what topples the
             * cans of S22_GS's target practice.  The magnitude here is the
             * port's: 400 units/s along the flight, a little lift. */
            /* (1359) FUN_8c0d8410 0x8c0d8466..0x8c0d8522, roh gelesen:
             *   d = normalize(Schussrichtung); d.y = 0.2; d = normalize(d)
             *   Staerke = satz+0x08 (Schaden) * satz+0x14 (Tempo) * 0.1,
             *             doppelt, wenn das Ziel die Granate von Platz 0 ist
             *   FUN_8c0a4168(welt, 0, {d, Staerke});
             *   FUN_8c0a41f4(welt, 0, {1, 1, 1, 10})      -- der Drall
             * Port-Einheit wie grenade_pool/hero_grenade: Vektorlaenge =
             * Staerke * 100 / tick_rate (rb_world_impulse rechnet zurueck).
             * (1946) Vorgabe seit 2026-12-28: Dem Loeser fehlte die Bodenreibung
             * (FUN_8c0cfe3c, rigid_body.c).  Bodenschuss live / Port: Tempo
             * danach 6,9 / 6,9, Hub 42..109 / 63, Ruhe nach 46 / 52 Takten.
             * HH_CAN_KICK_ROM=0 = alt (400 E/s, +120, kein Drall). */
            int kicked = 0;
            if (!enemy) {
                static int kold = -1;
                if (kold < 0) { const char *ke = getenv("HH_CAN_KICK_ROM"); kold = (ke && ke[0] == '0'); }
                float vl = sqrtf(p->vel[0]*p->vel[0] + p->vel[1]*p->vel[1] + p->vel[2]*p->vel[2]);
                if (vl > 0.0f && kold) {
                    float v[3] = { p->vel[0]/vl*400.0f, p->vel[1]/vl*400.0f + 120.0f, p->vel[2]/vl*400.0f };
                    kicked = rb_world_impulse(hit->object_slot, v);
                } else if (vl > 0.0f) {
                    float d[3] = { p->vel[0]/vl, 0.2f, p->vel[2]/vl };
                    float dl = sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
                    float str = p->damage * (vl / PROJ_DESC_SPEED_SCALE) * 0.1f;
                    { const char *se = getenv("HH_CAN_KICK_STR"); if (se) str = (float)atof(se); }   /* Pruefvariable */
                    float len = str * 100.0f / 30.0f;   /* (1946) FUN_8c0a4168 divides by G_8c147b44: the same speed at 50 Hz */
                    float v[3] = { d[0]/dl*len, d[1]/dl*len, d[2]/dl*len };
                    kicked = rb_world_impulse(hit->object_slot, v);
                    if (kicked) {
                        const float axis[3] = { 1.0f, 1.0f, 1.0f };
                        rb_world_spin(hit->object_slot, axis, 10.0f);
                        fprintf(stderr, "[projectile] Anstoss (FUN_8c0d8410): Staerke %.1f (Schaden %.0f x Tempo %.0f x 0.1), Richtung (%.2f, %.2f, %.2f), Drall 10\n",
                                str, p->damage, vl / PROJ_DESC_SPEED_SCALE, d[0]/dl, d[1]/dl, d[2]/dl);
                    }
                }
            }
            float c[3] = {0,0,0}, r = obj ? object_sphere(obj, hit->object_slot, c) : 0.0f;
            fprintf(stderr, "[projectile] slot %d hit object %d '%s' for %.0f%s "
                            "[sphere (%.0f,%.0f,%.0f) r=%.0f at (%.0f,%.0f,%.0f)]\n",
                    slot, hit->object_slot,
                    (obj && obj->name[0]) ? obj->name : "?", p->damage,
                    enemy ? " (enemy)" : kicked ? " (rigid body kicked)" : "", c[0], c[1], c[2], r,
                    hit->point[0], hit->point[1], hit->point[2]);
            /* (1100) every object hit of FUN_8c0d8410 -- the kick, the hero,
             * the enemy walk -- jumps to 0x8c0d8702 and runs the SAME tail as
             * a world hit, with the material from the struck hull (frame
             * +0x2a): the particle effect (0x8c0d881e), the impact sounds
             * (0x8c0d8a16..), and at 0x8c0d8bee the hole -- for frame +0x1c
             * == 0 into the OBJECT pool, FUN_8c0545e8.  Port: props hit
             * through their COLS hulls ((1093)); the figures' hit boxes carry
             * no flags.  The ricochet is not taken over for objects.
             * HH_PROP_IMPACT=0 = alt. */
            static int pi_on = -1;
            if (pi_on < 0) { const char *e = getenv("HH_PROP_IMPACT"); pi_on = !(e && e[0] == '0'); }
            if (pi_on && !enemy && hit->surface_mask && p->kind == 0) {
                if (hit->surface_mask & 0x1000u) {
                    impact_fx_world(hit->material, hit->point, hit->normal);
                    lock_keep_for(p);
                    impact_world(hit);
                    s_lock_keep = 0;
                }
                if (hit->surface_mask & 0x2000u)
                    decal_add_object(hit->object_slot, hit->material, hit->point, hit->normal);
                if (getenv("HH_IMPACT_TRACE"))
                    fprintf(stderr, "[impact] Objekttreffer '%s': Huelle 0x%04x, Material %u\n",
                            (obj && obj->name[0]) ? obj->name : "?", hit->surface_mask, hit->material);
            }
        }
        p->stopped = 1;
        break;
    }
    case PROJ_HIT_WORLD_SPECIAL:
        /* (1085) CORRECTED: bit 0x1000 is not the special case, it is the
         * ORDINARY hittable surface.  FUN_8c0d9380 (0x8c0d9524..0x8c0d9576)
         * sends a bit-0x1000 hit to FUN_8c0d8d98 only when the row's +0x1c
         * or +0x20 is > 0 (not so for the three bullet rows), else to
         * FUN_8c0d8410 -- and FUN_8c0d8410 works ONLY on bit-0x1000 hits
         * (0x8c0d843c..0x8c0d8442: clear -> straight to its end).  So this
         * is where the impact sounds and the decal belong.
         * FUN_8c0d8d98's four branches each call FUN_8c06ffbc with a
         * different bitmask (5 and 7 are the two read out).  That is
         * API[206]'s blast dispatcher, which this port does not have as a
         * callable primitive -- the callback is the handover. */
        lock_keep_for(p);                                  /* (1100) */
        if (p->kind == 0) impact_fx_world(hit->material, hit->point, hit->normal);   /* (1086) 0x8c0d881e: row byte 3 == 0 */
        /* (1089) the bullet hole, FUN_8c0d8410's end (0x8c0d8bee..): every
         * bit-0x1000 hit gets there, the ricochet included -- on a surface
         * with bit 0x2000 and row byte 3 == 0 */
        if (p->kind == 0 && (hit->surface_mask & 0x2000u)) decal_add(hit->material, hit->point, hit->normal);
        /* (1087) THE RICOCHET, 0x8c0d88ae..0x8c0d8a0c: row byte 3 == 0,
         * material 2 or 7, a grazing hit (|dir . n| < 0.2, 0x8c0d88ce), not
         * ricocheted yet (+0x36, here: no bounce yet) and outside VR (flag
         * 0xbd/1): the ricochet sound (its own lock G_8c151dc4, 2 ticks; on
         * metal 30 % add MetalImpact1 at 0.5 first),
         * the direction mirrored at FULL speed (+0x18 = reflected * row
         * speed), and the shot flies on -- the impact sounds below are
         * skipped.  HH_RICOCHET=0 = alt. */
        {
            static int rico_on = -1;
            if (rico_on < 0) { const char *e = getenv("HH_RICOCHET"); rico_on = !(e && e[0] == '0'); }
            unsigned m = hit->material & 0x3fu;
            float vl = v_len(p->vel);
            float graze = vl > 0.0f ? fabsf(v_dot(p->vel, hit->normal)) / vl : 1.0f;
            if (rico_on && p->kind == 0 && (m == 2 || m == 7) && graze < 0.2f && p->bounces == 0 &&
                !asb_cond_flag_query(0xbd, 1)) {
                char rn[40];
                snprintf(rn, sizeof rn, "Weapons\\BulletRicohet%d", 1 + dc_rand_range(0, 7));
                /* 0x8c0d8902..0x8c0d8930: on metal, rand % 10 < 3 first adds
                 * MetalImpact1 (group 33 slot 3) at 0.5, 500..2000, under the
                 * same lock */
                int roll = (m == 7 && s_impact_clock > s_lock_rico2) ? (int)(dc_lcg() % 10) : 99;
                if (getenv("HH_IMPACT_TRACE") && roll != 99) fprintf(stderr, "[impact] Metallwurf %d (< 3 = Zusatzklang)\n", roll);
                if (roll < 3) {
                    float keep = s_lock_rico2;
                    impact_play(&s_lock_rico2, 0, "Weapons\\MetalImpact1", hit->point, 0.5f, 500.0f, 2000.0f);
                    s_lock_rico2 = keep;
                }
                impact_play(&s_lock_rico2, 2, rn, hit->point, 1.0f, 1000.0f, 2000.0f);
                s_dc_ricochet = 1;
                s_lock_keep = 0;
                if (getenv("HH_IMPACT_TRACE"))
                    fprintf(stderr, "[impact] Abpraller: Einfall %.2f, Material %u\n", graze, m);
                break;
            }
        }
        impact_world(hit);                                 /* (1085) */
        s_lock_keep = 0;
        fprintf(stderr, "[projectile] slot %d hit special surface (mask 0x%04x, material %u)\n",
                slot, hit->surface_mask, hit->material);
        p->stopped = 1;
        break;
    case PROJ_HIT_WORLD:
    default:
        /* (1092) a surface WITHOUT bit 0x1000: FUN_8c0d8410's early exit
         * (0x8c0d8442) jumps straight to its decal part at 0x8c0d8bee, so a
         * bit-0x2000 surface still gets its hole; FUN_8c0d9380 then carries
         * the shot on through it (0x8c0d96dc..0x8c0d9702), see step_one. */
        if (p->kind == 0 && (hit->surface_mask & 0x2000u)) decal_add(hit->material, hit->point, hit->normal);
        if (proj_trace())
            fprintf(stderr, "[projectile] slot %d hit world at (%.1f, %.1f, %.1f) "
                            "material %u mask 0x%04x bounce %u\n",
                    slot, hit->point[0], hit->point[1], hit->point[2],
                    hit->material, hit->surface_mask, p->bounces);
        break;
    }

    if (s_hit_cb) s_hit_cb(slot, p, hit);
}

/* ------------------------------------------------------------------ */
/* the integrator -- FUN_8c0d9380                                       */
/* ------------------------------------------------------------------ */

static void step_one(int slot, Projectile *p, float dt)
{
    p->life -= dt;
    if (p->life <= 0.0f) { p->active = 0; return; }

    /* FUN_8c0d9380 skips the whole step for a stopped slot (+0x37) but
     * leaves it live, so its trail and effects keep running; the slot is
     * freed elsewhere. Lifetime does the freeing here. */
    if (p->stopped) return;

    if (p->motion == PROJ_MOTION_GUIDED && p->speed_tick > 0.0f) {
        /* (966) FUN_8c0d9044, once per 30-Hz tick */
        p->steer_acc += dt * video_step_rate();
        while (p->steer_acc >= 1.0f) { p->steer_acc -= 1.0f; guided_tick(p); }
    }

    if (p->gravity != 0.0f) p->vel[1] -= p->gravity * dt;

    v_copy(p->prev, p->pos);

    float remaining = dt;
    for (int iter = 0; iter <= PROJ_MAX_BOUNCES && remaining > 0.0f; iter++) {
        float from[3], to[3];
        v_copy(from, p->pos);
        v_mad(to, p->pos, p->vel, remaining);

        /* Both sweeps run against the same segment; the nearer wins.
         * On the DC this arbitration is FUN_8c0470da's job. */
        /* (654) FUN_8c0d9380 queries the `_dec` tree (DAT_8c148ce0 --
         * the shot/visibility/decal geometry, not `_col`'s movement hull)
         * with 0x700f in the hit record's query word (+0x28): a bullet
         * meets only surfaces of category Shot (0x1000), Decal (0x2000)
         * or with the event callback (0x4000).  S22_GS's cans stand
         * behind a Hero|Enemies (0x0300) `_col` blocker that stopped
         * every unmasked shot 21 units short of them. */
        ActHit wh;
        int    world_hit = proj_world_query(from, to, PROJ_WORLD_QUERY_MASK, &wh);
        float  world_t   = world_hit ? wh.t : 2.0f;

        float obj_t = 2.0f, obj_pt[3] = {0,0,0};
        int   obj_slot = sweep_objects(from, to, p->radius, p->owner_slot, &obj_t, obj_pt);

        if (!world_hit && obj_slot < 0) {
            v_copy(p->pos, to);
            if (p->trail) tracer_update(p->trail - 1, p->pos);   /* (1317) FUN_8c0f18f2, 0x8c0d9732 */
            return;
        }

        ProjHit hit;
        memset(&hit, 0, sizeof(hit));
        hit.object_slot = -1;

        if (obj_slot >= 0 && obj_t <= world_t) {
            hit.kind = PROJ_HIT_OBJECT;
            v_copy(hit.point, obj_pt);
            hit.object_slot = obj_slot;
            hit.surface_mask = s_sweep_flags;              /* (1100) the hull's, 0 without */
            hit.material     = s_sweep_flags & 0x3fu;
            v_copy(hit.normal, s_sweep_normal);
            v_copy(p->pos, obj_pt);
            resolve_hit(slot, p, &hit);
            trail_after_hit(p);                            /* (1317) */
            return;
        }

        hit.kind = (wh.surface_mask & ACT_SURFACE_SPECIAL) ? PROJ_HIT_WORLD_SPECIAL
                                                           : PROJ_HIT_WORLD;
        v_copy(hit.point,  wh.point);
        hit.material     = wh.material;
        hit.surface_mask = wh.surface_mask;

        /* Orient the plane normal against the incoming direction.  ActHit
         * carries the polygon's own precomputed normal (act_loader.c's
         * per-polygon plane precompute, FUN_8c04370c), which faces
         * whichever way the polygon was wound -- it is NOT guaranteed to
         * face the projectile.  Reflecting about an away-facing normal
         * sends the projectile straight back into the surface: measured,
         * not theorised -- the first run of the self-test had the
         * downward shot hit the same floor point twice and then pass
         * through it into the level below. */
        float n[3] = { wh.normal[0], wh.normal[1], wh.normal[2] };
        float vn = v_dot(p->vel, n);
        if (vn > 0.0f) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; vn = -vn; }
        v_copy(hit.normal, n);

        /* Restart the next sweep just off the surface, not on it. */
        v_mad(p->pos, wh.point, n, PROJ_SURFACE_OFFSET);
        s_dc_ricochet = 0;
        resolve_hit(slot, p, &hit);
        trail_after_hit(p);                                /* (1317) */
        if (p->stopped) return;
        /* (1092) FUN_8c0d9380, 0x8c0d96dc..0x8c0d9702: a shot that met a
         * surface without bit 0x1000 neither stops nor bounces -- the loop
         * restarts from the hit point along the flight and it passes
         * through.  Only the straight-flying pool shots (gravity 0); the
         * port's thrown probes keep their bounce.  HH_PROJ_PASS_THROUGH=0
         * = alt (the port's damped bounce). */
        {
            static int pass_on = -1;
            if (pass_on < 0) { const char *e = getenv("HH_PROJ_PASS_THROUGH"); pass_on = !(e && e[0] == '0'); }
            if (pass_on && hit.kind == PROJ_HIT_WORLD && p->gravity <= 0.0f) {
                float vl = v_len(p->vel);
                if (vl > 0.0f) {
                    float dirn[3] = { p->vel[0]/vl, p->vel[1]/vl, p->vel[2]/vl };
                    v_mad(p->pos, wh.point, dirn, PROJ_SURFACE_OFFSET);
                }
                if (proj_trace() || getenv("HH_IMPACT_TRACE"))
                    fprintf(stderr, "[projectile] slot %d passes through (mask 0x%04x, material %u)\n",
                            slot, wh.surface_mask, wh.material);
                float used = wh.t * remaining;
                remaining -= used;
                if (used <= 0.0f) return;
                continue;
            }
        }
        if (s_dc_ricochet) {                              /* (1087) full speed, once */
            p->vel[0] -= 2.0f * vn * n[0];
            p->vel[1] -= 2.0f * vn * n[1];
            p->vel[2] -= 2.0f * vn * n[2];
            if (p->bounces < 255) p->bounces++;
            float used = wh.t * remaining;
            remaining -= used;
            if (used <= 0.0f) return;
            continue;
        }

        /* Ricochet: reflect the velocity about the hit normal and carry
         * on with whatever fraction of the step is left -- the shape of
         * FUN_8c0d9380's inner loop. */
        p->vel[0] -= 2.0f * vn * n[0];
        p->vel[1] -= 2.0f * vn * n[1];
        p->vel[2] -= 2.0f * vn * n[2];
        p->vel[0] *= PROJ_BOUNCE_DAMPING;
        p->vel[1] *= PROJ_BOUNCE_DAMPING;
        p->vel[2] *= PROJ_BOUNCE_DAMPING;
        if (p->bounces < 255) p->bounces++;

        /* vn is the (now inward-negative) normal speed before reflection,
         * so |vn| is the speed with which the bounce leaves the surface. */
        float rest_speed = (p->gravity > 0.0f) ? p->gravity * dt * PROJ_REST_FRAMES
                                               : PROJ_MIN_SPEED;
        if (fabsf(vn) < rest_speed) {
            p->stopped = 1;
            if (proj_trace())
                fprintf(stderr, "[projectile] slot %d came to rest at (%.1f, %.1f, %.1f) "
                                "after %u bounce(s)\n",
                        slot, p->pos[0], p->pos[1], p->pos[2], p->bounces);
            return;
        }

        if (v_len(p->vel) < PROJ_MIN_SPEED) {
            p->stopped = 1;
            if (proj_trace())
                fprintf(stderr, "[projectile] slot %d came to rest at (%.1f, %.1f, %.1f) "
                                "after %u bounce(s)\n",
                        slot, p->pos[0], p->pos[1], p->pos[2], p->bounces);
            return;
        }

        float consumed = wh.t * remaining;
        remaining -= consumed;
        if (consumed <= 0.0f) return;   /* degenerate: give up this frame */
    }
}

/* (1099) FUN_8c0d7c1a, the hero-side scan: an ENEMY's bullet (record
 * +0x24 = the shooter's enemy record, non-zero) whose swept segment
 * prev->cur passes the ACTIVE CAMERA (DAT_8c148848 + 0x9c) -- the
 * projection must fall inside the segment (FUN_8c097b7e returns 1 only for
 * 0 <= t <= 1, the point unclamped) and closer than 200 (40000 = 200^2) --
 * plays FUN_8c0d6228(11, point, 0.4, 100, 200): a random BulletBy1..6, the
 * cache's group 11 (FUN_8c0741b8 case 0xb, G_8c2400b0).  Lock
 * G_8c151db8 = 2 after a whiz; FUN_8c0d9380 scans only at lock 0 and else
 * counts it down (0x8c0d938e..0x8c0d93a4).  At most 3 per scan, over the
 * 30 slots.  (1113) The 11 is a literal ALLOCATION number (FUN_8c0d6228
 * indexes 0x8c2c1690 with it; FUN_8c0d5118 hands out a running counter
 * reset per level by FUN_8c0d2814), while every other caller passes its
 * group's variable (the ricochet G_8c2400ac = 0x8c240084 + 4*10) -- and
 * G_8c2400b0, group 11's, is written and never read.  Most likely a DC
 * bug: allocation 11 is whichever group the level built twelfth (the hero
 * init alone loads 31,0,33,10,11,49,2,6,1,3,5,...).  The port plays the
 * intended group, BulletBy.  The camera is pos_audio_listener().
 * HH_WHIZ=0 = alt. */
static float s_whiz_lock;
static void projectile_whiz_by_camera(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WHIZ"); on = !(e && e[0] == '0'); }
    if (!on || !(s_impact_clock > s_whiz_lock)) return;
    const float *cam = pos_audio_listener();
    if (!cam) return;
    int found = 0;
    for (int i = 0; i < PROJ_MAX && found < 3; i++) {
        Projectile *p = &s_pool[i];
        if (!p->active || p->owner_slot < 0 || asb_enemy_index_for_object(p->owner_slot) < 0) continue;
        if (p->pos[0] == p->prev[0] && p->pos[1] == p->prev[1] && p->pos[2] == p->prev[2]) continue;
        float ab[3] = { p->pos[0]-p->prev[0], p->pos[1]-p->prev[1], p->pos[2]-p->prev[2] };
        float ac[3] = { cam[0]-p->prev[0], cam[1]-p->prev[1], cam[2]-p->prev[2] };
        float den = v_dot(ab, ab);
        if (den < 1e-9f) continue;
        float t = v_dot(ac, ab) / den;
        if (t < 0.0f || t > 1.0f) continue;
        float q[3] = { p->prev[0] + ab[0]*t, p->prev[1] + ab[1]*t, p->prev[2] + ab[2]*t };
        float dx = q[0]-cam[0], dy = q[1]-cam[1], dz = q[2]-cam[2];
        if (!(40000.0f > dx*dx + dy*dy + dz*dz)) continue;
        char name[32];
        snprintf(name, sizeof name, "Weapons\\BulletBy%d", 1 + dc_rand_range(0, 5));
        int h = pos_audio_emitter_start(name, q[0], q[1], q[2], 100.0f, 200.0f, 0.4f, 0, 1);
        s_whiz_lock = s_impact_clock + 2.0f;
        found++;
        if (getenv("HH_IMPACT_TRACE"))
            fprintf(stderr, "[impact] Vorbeipfeifen %s, Geschoss %d %.0f an der Kamera vorbei -> %s\n",
                    name, i, sqrtf(dx*dx + dy*dy + dz*dz), h >= 0 ? "spielt" : "kein Klang");
    }
}

/* HH_HULL_NODE_CHECK=<frame>: once, for every object with hulls and no
 * animation, the hull centre the port uses (object matrix only) against the
 * one with the hull node's model matrix first (FUN_8c03fef8 0x8c0400e8:
 * obj+0x184 + node*48).  Prints objects whose centres differ by > 5. */
static void hull_node_check(void)
{
    static int at = -2, fr = 0;
    if (at == -2) { const char *e = getenv("HH_HULL_NODE_CHECK"); at = e ? atoi(e) : -1; }
    if (at < 0 || ++fr != at) return;
    ObjectManager *mgr = objman_get_global();
    int n = 0, off = 0;
    for (int i = 0; mgr && i < mgr->count; i++) {
        GameObject *o = mgr->slots[i];
        const AOBModel *m = o ? o->aob_model : NULL;
        if (!m || m->hull_count <= 0) continue;
        n++;
        for (int h = 0; h < m->hull_count; h++) {
            int slot = m->hulls[h].node;
            int ni = (slot >= 0 && slot < AOB_MAX_BONE_SLOTS) ? m->slot_to_node[slot] : -1;
            float a[3] = {0,0,0}, b[3] = {0,0,0}; int cnt = 0;
            for (int v = 0; v < m->hulls[h].nvert; v++) {
                int vi = m->hulls[h].vert0 + v;
                if (vi >= m->hull_nverts) break;
                float w0[3], mv[3], w1[3];
                obj_local_to_world(o, m->hull_verts[vi], w0);
                /* A: the node chain into model space, then the object */
                memcpy(mv, m->hull_verts[vi], sizeof mv);
                for (int nn = ni, g = 0; nn >= 0 && nn < m->node_count && g < 64; nn = m->nodes[nn].parent, g++) {
                    float t[3]; bone_point(m->nodes[nn].local_matrix, mv, t); memcpy(mv, t, sizeof mv);
                }
                obj_local_to_world(o, mv, w0);
                /* B: the renderer's node world matrix (current for non-static objects) */
                if (ni >= 0 && ni < m->node_count) bone_point(m->nodes[ni].world_matrix, m->hull_verts[vi], w1);
                else memcpy(w1, w0, sizeof w1);
                for (int k = 0; k < 3; k++) { a[k] += w0[k]; b[k] += w1[k]; }
                cnt++;
            }
            if (!cnt) continue;
            float d = 0; for (int k = 0; k < 3; k++) { a[k] /= cnt; b[k] /= cnt; d += (a[k]-b[k])*(a[k]-b[k]); }
            d = sqrtf(d);
            if (d > 5.0f && !(o->flags & OBJ_FLAG_STATIC)) { off++;
                if (off <= 25) fprintf(stderr, "[hullnode] '%s' Gier %.2f Huelle %d Knoten %d (Index %d): A (%.0f, %.0f, %.0f) B (%.0f, %.0f, %.0f), %.0f auseinander%s\n",
                                       o->name, o->rot[1], h, slot, ni, a[0], a[1], a[2], b[0], b[1], b[2], d, o->anim ? " [animiert]" : ""); }
        }
    }
    fprintf(stderr, "[hullnode] %d Objekte mit Huellen, %d Huellen weichen ab\n", n, off);
}

void projectile_update_all(float dt)
{
    hull_node_check();
    if (dt <= 0.0f) return;
    s_impact_clock += dt * video_step_rate();                          /* (1085) G_8c14a220 */
    projectile_whiz_by_camera();                           /* (1099) */
    {   /* (1087) HH_RICOCHET_TEST="<frame>:x:y:z:dx:dy:dz" -- one shot, nobody's */
        static int n = 0, done = 0;
        const char *e = done ? NULL : getenv("HH_RICOCHET_TEST");
        int f; float o[3], d[3];
        if (e && ++n >= 1 && sscanf(e, "%d:%f:%f:%f:%f:%f:%f", &f, &o[0], &o[1], &o[2], &d[0], &d[1], &d[2]) == 7 && n >= f) {
            done = 1;
            int sl = projectile_spawn_desc(o, d, 0, 10.0f, 3.0f, 1, 0.0f, -1);
            fprintf(stderr, "[impact] Abprall-Sonde: Geschoss %d von (%.0f, %.0f, %.0f)\n", sl, o[0], o[1], o[2]);
            {   ActHit qh; float b2[3] = { o[0] + d[0]*350.0f, o[1] + d[1]*350.0f, o[2] + d[2]*350.0f };
                int r = proj_world_query(o, b2, PROJ_WORLD_QUERY_MASK, &qh);
                fprintf(stderr, "[impact]   _dec-Abfrage: %d bei (%.1f, %.1f, %.1f) Maske 0x%04x\n", r,
                        r ? qh.point[0] : 0.0f, r ? qh.point[1] : 0.0f, r ? qh.point[2] : 0.0f, r ? qh.surface_mask : 0u); }
        }
    }
    {   /* HH_RICOCHET_AT="<frame>:<objekt>:dx:dy:dz" -- Sonde: ein Schuss aus
         * Objektlage + (dx,dy,dz) auf die Kugelmitte des Objekts, wo es dann liegt */
        static int n2 = 0, done2 = 0;
        const char *e = done2 ? NULL : getenv("HH_RICOCHET_AT");
        int f, slot; float off[3];
        if (e && sscanf(e, "%d:%d:%f:%f:%f", &f, &slot, &off[0], &off[1], &off[2]) == 5 && ++n2 >= f) {
            done2 = 1;
            ObjectManager *mg = objman_get_global();
            GameObject *ob = mg ? objman_get(mg, slot) : NULL;
            if (ob) {
                float c[3] = { 0, 0, 0 }; object_sphere(ob, slot, c);
                float o[3] = { c[0] + off[0], c[1] + off[1], c[2] + off[2] }, d[3] = { -off[0], -off[1], -off[2] };
                float l = sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
                for (int k = 0; k < 3; k++) d[k] /= l;
                int sl = projectile_spawn_desc(o, d, 0, 10.0f, 3.0f, 1, 0.0f, -1);
                fprintf(stderr, "[impact] Sonde AT: Geschoss %d auf Objekt %d bei (%.0f, %.0f, %.0f)\n", sl, slot, c[0], c[1], c[2]);
            }
        }
    }
    for (int i = 0; i < PROJ_MAX; i++) {
        if (s_pool[i].active) step_one(i, &s_pool[i], dt);
        /* (1317) FUN_8c0d9380 0x8c0d945a: a retiring or resting shot ends its tracer */
        Projectile *p = &s_pool[i];
        if (p->trail && (!p->active || p->stopped)) { tracer_finish(p->trail - 1); p->trail = 0; }
    }
}

/* HH_PROJ_TEST=1 fires one salvo from the player as soon as a level's
 * collision tree is up, so the pool can be exercised against real .ACT
 * geometry without a fire button (nothing calls projectile_spawn() yet --
 * the DC's caller is FUN_8c1000c8, the per-shot weapon executor, which
 * needs the input/weapon path this port does not have).  Same idea as
 * API[218]'s existing collision self-test.  Three shots: straight down
 * (must hit the floor), forward and flat (hits a wall or flies out), and
 * an arcing grenade (gravity, ricochets). */
static void proj_selftest(void)
{
    static int done;
    if (done) return;

    const char *env = getenv("HH_PROJ_TEST");
    if (!env || env[0] != '1') { done = 1; return; }

    int player_slot = asb_get_player_slot();
    if (player_slot < 0) return;
    ObjectManager *mgr = objman_get_global();
    GameObject *pl = mgr ? objman_get(mgr, player_slot) : NULL;
    if (!pl) return;

    /* Probe for a loaded tree before spending the salvo. */
    float a[3] = { pl->pos[0], pl->pos[1] + 500.0f, pl->pos[2] };
    float b[3] = { pl->pos[0], pl->pos[1] - 500.0f, pl->pos[2] };
    ActHit probe;
    if (!asb_collision_query_segment(a, b, &probe)) return;

    done = 1;
    float origin[3] = { pl->pos[0], pl->pos[1] + 100.0f, pl->pos[2] };
    float down[3]    = {  0.0f, -1.0f,  0.0f };
    float forward[3] = {  0.0f,  0.0f, -1.0f };
    float arc[3]     = {  0.0f,  0.4f, -1.0f };

    fprintf(stderr, "[projectile] self-test: floor at y=%.1f, firing from (%.1f, %.1f, %.1f)\n",
            probe.point[1], origin[0], origin[1], origin[2]);
    /* A fourth shot, aimed straight at the nearest object the sweep is
     * allowed to hit.  Without it the self-test exercises only the world
     * half; the object half is the part that is new here. */
    int   target = -1;
    float best_d2 = 0.0f;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = mgr->slots[i];
        if (!o || i == player_slot) continue;
        if (!(o->flags & OBJ_FLAG_ACTIVE) || (o->flags & OBJ_FLAG_STATIC)) continue;
        float oc[3];
        (void)object_sphere(o, i, oc);
        float dx = oc[0]-origin[0], dy = oc[1]-origin[1], dz = oc[2]-origin[2];
        float d2 = dx*dx + dy*dy + dz*dz;
        if (target < 0 || d2 < best_d2) { target = i; best_d2 = d2; }
    }
    if (target >= 0) {
        GameObject *o = mgr->slots[target];
        float oc[3];
        float orad = object_sphere(o, target, oc);
        float aim[3] = { oc[0]-origin[0], oc[1]-origin[1], oc[2]-origin[2] };
        fprintf(stderr, "[projectile] self-test: aiming at object %d '%s' r=%.1f at %.1f units\n",
                target, o->name[0] ? o->name : "?", orad, sqrtf(best_d2));
        projectile_spawn(origin, aim, PROJ_MOTION_STRAIGHT, 2000.0f, 15.0f,
                         0.0f, 5.0f, 1, 0.0f, player_slot);
    } else {
        fprintf(stderr, "[projectile] self-test: no eligible object to aim at\n");
    }

    /* And one at the player, fired by nobody (owner_slot -1 so the sweep
     * does not exclude him), to exercise the FUN_8c0d8410 branch that
     * calls the damage primitive -- the other four can never hit him
     * because he is their owner. */
    {
        float pc[3];
        (void)object_sphere(pl, player_slot, pc);
        float from[3] = { pc[0] + 200.0f, pc[1], pc[2] };
        float at[3]   = { pc[0]-from[0], pc[1]-from[1], pc[2]-from[2] };
        projectile_spawn(from, at, PROJ_MOTION_STRAIGHT, 1500.0f, 7.0f,
                         0.0f, 5.0f, 1, 0.0f, -1);
    }

    fprintf(stderr, "[projectile] self-test: down=%d forward=%d arc=%d\n",
            projectile_spawn(origin, down,    PROJ_MOTION_STRAIGHT, 800.0f, 10.0f,
                             0.0f, 5.0f, 1, 0.0f, player_slot),
            projectile_spawn(origin, forward, PROJ_MOTION_STRAIGHT, 1200.0f, 25.0f,
                             0.0f, 5.0f, 1, 0.02f, player_slot),
            projectile_spawn(origin, arc,     PROJ_MOTION_STRAIGHT, 700.0f, 50.0f,
                             1000.0f, 5.0f, 1, 0.0f, player_slot));
}

void projectile_tick(void)
{
    /* (814) The frame's own dt (kmyGetDeltaTime: fixed under HH_FIXED_DT,
     * else the clock capped at 0.1 s).  This used to read the wall clock
     * itself and clamp it to at least 1/240 s: with no frame cap (max_fps=0,
     * every headless run) a 60-Hz HH_FIXED_DT frame lasted 1/240 s here, so
     * all fifteen readers of projectile_last_dt() -- enemy AI, the quick-
     * select fades, armour decay, the perception counters -- ran at a
     * quarter of the game's time, and a game running faster than 240 fps
     * would have run them too FAST. */
    float dt = kmyGetDeltaTime();
    if (!(dt > 0.0f)) dt = 1.0f / 60.0f;
    if (dt > 1.0f/15.0f) dt = 1.0f/15.0f;   /* a stall must not teleport a bullet */
    s_last_dt = dt;

    proj_selftest();
    projectile_update_all(dt);
}

/* FUN_8c0d7c1a / FUN_8c0d7abc.  Both skip a slot whose current and
 * previous positions are identical (a projectile that has not moved this
 * frame raises no reaction), test the closest point on prev->cur, and
 * stop after 3 findings. */
int projectile_danger_near(const float pos[3], float radius, int max_hits)
{
    int found = 0;
    for (int i = 0; i < PROJ_MAX && found < max_hits; i++) {
        Projectile *p = &s_pool[i];
        if (!p->active || !p->armed) continue;
        if (p->pos[0] == p->prev[0] && p->pos[1] == p->prev[1] && p->pos[2] == p->prev[2])
            continue;

        float t = closest_t_on_segment(p->prev, p->pos, pos);
        float q[3];
        q[0] = p->prev[0] + (p->pos[0]-p->prev[0])*t;
        q[1] = p->prev[1] + (p->pos[1]-p->prev[1])*t;
        q[2] = p->prev[2] + (p->pos[2]-p->prev[2])*t;
        float dx = q[0]-pos[0], dy = q[1]-pos[1], dz = q[2]-pos[2];
        if (dx*dx + dy*dy + dz*dz <= radius*radius) found++;
    }
    return found;
}

/* (945) FUN_8c0d7abc for one enemy: a moving projectile fired by `owner`
 * whose swept segment passes within `radius` of `pos`.  The DC sets
 * enemy+0x4bd0 = 20 frames on a hit (radius 150, 22500 = 150^2) and the
 * perception raises 0x100000 (Fired_At) while it runs.  The owner filter
 * is the port's: its enemies shoot through this pool, the DC's do not. */
int projectile_whiz_near(const float pos[3], float radius, int owner)
{
    for (int i = 0; i < PROJ_MAX; i++) {
        Projectile *p = &s_pool[i];
        if (!p->active || p->owner_slot != owner) continue;
        if (p->pos[0] == p->prev[0] && p->pos[1] == p->prev[1] && p->pos[2] == p->prev[2])
            continue;
        float t = closest_t_on_segment(p->prev, p->pos, pos);
        float q[3];
        q[0] = p->prev[0] + (p->pos[0]-p->prev[0])*t;
        q[1] = p->prev[1] + (p->pos[1]-p->prev[1])*t;
        q[2] = p->prev[2] + (p->pos[2]-p->prev[2])*t;
        float dx = q[0]-pos[0], dy = q[1]-pos[1], dz = q[2]-pos[2];
        if (dx*dx + dy*dy + dz*dz < radius*radius) return 1;
    }
    return 0;
}

/* (1100) FUN_8c0d7abc as the ROM has it: a moving shot WITHOUT a shooter
 * (+0x24 == 0 -- the hero, fake soldiers, traps; port: no enemy owner), not
 * a stun shot (descriptor byte 3 == 2, 0x8c0d7b34), whose segment passes
 * `pos` with the projection INSIDE it (FUN_8c097b7e: 0 <= t <= 1,
 * unclamped) and closer than `radius`. */
int projectile_fired_at_near(const float pos[3], float radius)
{
    for (int i = 0; i < PROJ_MAX; i++) {
        Projectile *p = &s_pool[i];
        if (!p->active || p->kind == 2) continue;
        if (p->owner_slot >= 0 && asb_enemy_index_for_object(p->owner_slot) >= 0) continue;
        if (p->pos[0] == p->prev[0] && p->pos[1] == p->prev[1] && p->pos[2] == p->prev[2]) continue;
        float ab[3] = { p->pos[0]-p->prev[0], p->pos[1]-p->prev[1], p->pos[2]-p->prev[2] };
        float ac[3] = { pos[0]-p->prev[0], pos[1]-p->prev[1], pos[2]-p->prev[2] };
        float den = v_dot(ab, ab);
        if (den < 1e-9f) continue;
        float t = v_dot(ac, ab) / den;
        if (t < 0.0f || t > 1.0f) continue;
        float dx = p->prev[0] + ab[0]*t - pos[0], dy = p->prev[1] + ab[1]*t - pos[1], dz = p->prev[2] + ab[2]*t - pos[2];
        if (radius * radius > dx*dx + dy*dy + dz*dz) return 1;
    }
    return 0;
}

void projectile_set_stun_callback(ProjStunFn fn) { s_stun_cb = fn; }

static ProjBlastFn s_blast_cb;
void projectile_set_blast_callback(ProjBlastFn fn) { s_blast_cb = fn; }

void projectile_set_guided(int slot, int target_obj, float target_h)
{
    if (slot < 0 || slot >= PROJ_MAX || !s_pool[slot].active) return;
    Projectile *p = &s_pool[slot];
    p->target_obj = target_obj;
    p->target_h   = target_h;
    p->speed_tick = sqrtf(p->vel[0]*p->vel[0] + p->vel[1]*p->vel[1] + p->vel[2]*p->vel[2]) / video_step_rate();
}

void projectile_set_blast(int slot, float inner, float outer)
{
    if (slot < 0 || slot >= PROJ_MAX || !s_pool[slot].active) return;
    s_pool[slot].blast_inner = inner;
    s_pool[slot].blast_outer = outer;
}

/* FUN_8c0d8d98, case byte 3 == 3: the blast at the impact point. */
static int blast_now(int slot, Projectile *p, const float at[3])
{
    if (p->blast_outer <= 0.0f && p->blast_inner <= 0.0f) return 0;
    fprintf(stderr, "[projectile] slot %d explodes at (%.0f, %.0f, %.0f): inner %.0f, radius %.0f, damage %.0f\n",
            slot, at[0], at[1], at[2], p->blast_inner, p->blast_inner + p->blast_outer, p->damage);
    if (s_blast_cb) s_blast_cb(p->owner_slot, at, p->blast_inner, p->blast_inner + p->blast_outer, p->damage,
                               (p->kind == 1 || p->kind == 5) ? 5 : 7);   /* (1722) 0x8c0d8e0e / 0x8c0d8f08 */
    memcpy(p->pos, at, sizeof p->pos);
    p->stopped = 1;
    p->life = 0.0f;
    return 1;
}

/* FUN_8c0d9044, one 30-Hz tick. */
static void guided_tick(Projectile *p)
{
    ObjectManager *mgr = objman_get_global();
    GameObject *t = (mgr && p->target_obj >= 0) ? objman_get(mgr, p->target_obj) : NULL;
    if (!t || !(t->flags & OBJ_FLAG_ACTIVE)) return;                  /* FUN_8c11cee4 == 0: straight */
    float T[3] = { t->pos[0], t->pos[1] + p->target_h, t->pos[2] };
    float D[3] = { T[0] - p->pos[0], T[1] - p->pos[1], T[2] - p->pos[2] };
    float V[3] = { p->vel[0], p->vel[1], p->vel[2] };
    const float R = video_step_rate(), g = 30.0f / R;   /* (1984) 0x8c0d9126, 0x8c0d91b8, 0x8c0d91e0: dt = 1.2 at 50 Hz */
    float old_vy = p->vel[1] / R;
    if (!v_normalise(V) || !v_normalise(D)) return;
    float E[3] = { D[0] - V[0], D[1] - V[1], D[2] - V[2] };          /* FUN_8c0a792c */
    if (E[0] < -0.03f * g) E[0] = -0.03f * g; if (E[0] > 0.03f * g) E[0] = 0.03f * g; /* FUN_8c0d79b8 */
    if (E[2] < -0.03f * g) E[2] = -0.03f * g; if (E[2] > 0.03f * g) E[2] = 0.03f * g;
    V[0] += E[0]; V[1] += E[1]; V[2] += E[2];                          /* FUN_8c0a78f0 */
    float l = sqrtf(V[0]*V[0] + V[1]*V[1] + V[2]*V[2]);
    if (l > 0.0f) { V[0] *= p->speed_tick / l; V[1] *= p->speed_tick / l; V[2] *= p->speed_tick / l; }   /* FUN_8c0114e0 */
    float vy = (T[1] - p->pos[1]) * 0.1f;
    if (vy < -20.0f * g) vy = -20.0f * g; if (vy > 20.0f * g) vy = 20.0f * g;
    V[1] = old_vy + 0.25f * (vy - old_vy);
    p->vel[0] = V[0] * R; p->vel[1] = V[1] * R; p->vel[2] = V[2] * R;
    if (getenv("HH_MISSILE_TRACE")) {
        static int n = 0;
        if ((n++ % 4) == 0) {
            float dx = T[0] - p->pos[0], dz = T[2] - p->pos[2];
            fprintf(stderr, "[missile] bei (%.0f %.0f %.0f), Kurs %.1f Grad, zum Ziel %.1f Grad, %.0f entfernt\n",
                    p->pos[0], p->pos[1], p->pos[2], atan2f(p->vel[0], p->vel[2]) * 57.2958f,
                    atan2f(dx, dz) * 57.2958f, sqrtf(dx*dx + dz*dz));
        }
    }
}

void projectile_set_heavy(int slot, int heavy)
{
    if (slot >= 0 && slot < PROJ_MAX && s_pool[slot].active) s_pool[slot].heavy = (uint8_t)(heavy != 0);
}

void projectile_set_kind(int slot, int kind)
{
    if (slot >= 0 && slot < PROJ_MAX && s_pool[slot].active) s_pool[slot].kind = (uint8_t)kind;
}

/* The dt projectile_tick() last measured, so a second per-frame system
 * wired into the same hook steps by the identical amount rather than
 * timing itself independently. */
float projectile_last_dt(void) { return s_last_dt; }

static int proj_world_query(const float a[3], const float b[3], unsigned mask, ActHit *h)
{
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_PROJ_ROM"); rom = !(e && e[0] == '0'); }
    int r = rom ? asb_dec_query_segment_mode3(a, b, mask, h) : asb_dec_query_segment_masked(a, b, mask, h);
    static int st = -1; static long n = 0, hits = 0, diff = 0;   /* HH_PROJ_QSTATS=1 */
    if (st < 0) st = getenv("HH_PROJ_QSTATS") != NULL;
    if (st) {
        ActHit o; int r2 = rom ? asb_dec_query_segment_masked(a, b, mask, &o) : asb_dec_query_segment_rom(a, b, 1, mask, &o);
        int d = (r != 0) != (r2 != 0);
        if (!d && r) { float q = 0; for (int k = 0; k < 3; k++) q += (h->point[k]-o.point[k])*(h->point[k]-o.point[k]); d = q > 1.0f; }
        n++; hits += r != 0; diff += d;
        if (d && diff <= 3) fprintf(stderr, "[projq] anders: (%.1f %.1f %.1f)->(%.1f %.1f %.1f) dieser %d andere %d\n", a[0], a[1], a[2], b[0], b[1], b[2], r, r2);
        if ((n & 63) == 0) fprintf(stderr, "[projq] %ld Abfragen, %ld Treffer, %ld anders\n", n, hits, diff);
    }
    return r;
}

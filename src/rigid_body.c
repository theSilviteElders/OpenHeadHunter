/* Rigid-body definitions and simulation worlds.  See rigid_body.h for the
 * ROM layout, the pool limits the DC's own assertion strings name, and
 * the line between what is transcribed and what is this port's own. */

#include "rigid_body.h"
#include "asw_loader.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "act_loader.h"
#include "grenade_pool.h"
#include "projectile.h"
#include "asb_fire.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"
#include "video_mode.h"

/* (654) The DC's body-vs-world test is FUN_8c0a538a: FUN_8c0470da on the
 * `_dec` tree (DAT_8c148ce0) with query categories 0x3000 (Shot|Decal),
 * mode 0x8004 -- the same tree and nearly the same mask as the bullet.
 * `_col` is the character movement hull; the cans of S22_GS stand on a
 * ledge that only `_dec` carries, and fell into the void from `_col`. */
extern int asb_dec_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);
extern int asb_dec_query_segment_masked(const float a[3], const float b[3],
                                        unsigned query_mask, ActHit *out);
/* (789) ...and, when the .ACT has nothing, the room geometry's ground --
 * the same second tier FUN_8c046e96 has (695), and the one the port's
 * character probe already uses.  Measured in S22_GS: under the eight cans
 * of the opening there is no polygon in _dec NOR in _col (tools/
 * act_probe.py, 0 over that XZ; the ground at the hero's start is missing
 * from both layers too) -- the ground is BSPG only.  Without this tier a
 * kicked can fell for ever (y -400000 by the time the hero arrived).  The
 * segment counts as hitting the ground when its start is above and its
 * end below the ground found under its end point. */
/* The body is placed `surface offset + radius` above a contact; the ground
 * tier tests against that raised plane, or a resting can sinks back to the
 * plane every step, falls the whole lift and never slows below the rest
 * threshold (measured: 12..15 units of endless bounce on S22_GS's ground). */
static float s_query_lift = 0.0f;
static int rb_world_query(const float a[3], const float b[3], ActHit *out)
{
    /* (1260) FUN_8c0a538c 0x8c0a5718: FUN_8c0470da(_dec, ., ., 0x8004, rec)
     * -> mode 4 = the ONE-SIDED walk.  HH_RB_ROM=0 = the old ray test. */
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_RB_ROM"); rom = !(e && e[0] == '0'); }
    int r0 = rom ? asb_dec_query_segment_rom(a, b, 2, 0x3000u, out)
                 : asb_dec_query_segment_masked(a, b, 0x3000u, out);
    {   static int st = -1; static long n = 0, hits = 0, diff = 0;   /* HH_RB_QSTATS=1 */
        if (st < 0) st = getenv("HH_RB_QSTATS") != NULL;
        if (st) {
            ActHit o; int r2 = rom ? asb_dec_query_segment_masked(a, b, 0x3000u, &o) : asb_dec_query_segment_rom(a, b, 2, 0x3000u, &o);
            int d = (r0 != 0) != (r2 != 0);
            if (!d && r0) { float q = 0; for (int k = 0; k < 3; k++) q += (out->point[k]-o.point[k])*(out->point[k]-o.point[k]); d = q > 1.0f; }
            n++; hits += r0 != 0; diff += d;
            if ((n & 63) == 0) fprintf(stderr, "[rbq] %ld Abfragen, %ld Treffer, %ld anders\n", n, hits, diff);
        }
    }
    if (r0) return 1;
    float gy; int surf = 0;
    if (!asw_ground_probe(b[0], a[1], b[2], &gy, &surf)) return 0;
    float plane = gy + s_query_lift;
    if (!(a[1] >= plane - 0.01f && b[1] < plane)) return 0;
    float dy = b[1] - a[1];
    float t = (dy != 0.0f) ? (plane - a[1]) / dy : 0.0f;
    if (t < 0.0f) t = 0.0f;
    if (out) {
        memset(out, 0, sizeof *out);
        for (int k = 0; k < 3; k++) out->point[k] = a[k] + (b[k] - a[k]) * t;
        out->point[1] = gy;
        out->normal[1] = 1.0f;
        out->t = t;
        out->poly_index = -1;
        out->surface_mask = (uint16_t)(surf & 0x3f);
        out->material = (unsigned)(surf & 0x3f);
    }
    return 1;
}

static RigidBodyDef s_defs[RB_MAX_DEFS];
static SimWorld     s_worlds[RB_MAX_WORLDS];
static int          s_def_count;
static int          s_world_count;

/* This port's dynamics constants, matching object.c's own -- see the
 * header: the DC's solver was not transcribed, so these are the same
 * estimates the character controller already runs on rather than
 * invented physics parameters dressed up as findings. */
#define RB_GRAVITY        1000.0f   /* == OBJ_GRAVITY (object.c) */
#define RB_RESTITUTION       0.45f
#define RB_SURFACE_OFFSET     0.5f  /* == PROJ_SURFACE_OFFSET    */
#define RB_REST_FRAMES        2.0f
#define RB_MAX_BOUNCES        4

static float v_dot(const float a[3], const float b[3]);
static int rb_use_dc(void);
static int def_valid(int d) { return d >= 0 && d < RB_MAX_DEFS && s_defs[d].used; }

/* HH_RB_TRACE=1 logs pool activity.  Off by default: DSO_GRENADE.ASB
 * pushes up to 100 bounding vertices per definition in a loop, so a
 * per-vertex line would bury the log. */
static int rb_trace(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *env = getenv("HH_RB_TRACE");
        cached = (env && env[0] == '1') ? 1 : 0;
    }
    return cached;
}

int rb_def_create(float f0, float f1, int vertex_capacity, int arg4)
{
    if (s_def_count >= RB_MAX_DEFS) {
        fprintf(stderr, "[rigid] Too many rigid body definitions (max %d)\n", RB_MAX_DEFS);
        return -1;
    }
    if (vertex_capacity < 0) vertex_capacity = 0;

    int d = s_def_count++;
    RigidBodyDef *def = &s_defs[d];
    memset(def, 0, sizeof(*def));
    def->used     = 1;
    def->f0       = f0;
    def->f1       = f1;
    def->vert_cap = vertex_capacity;
    def->arg4     = arg4;
    if (vertex_capacity > 0) {
        def->verts = calloc((size_t)vertex_capacity, sizeof(*def->verts));
        if (!def->verts) def->vert_cap = 0;
    }
    /* FUN_8c0c8bf8's own defaults. */
    def->prop_14[0] = def->prop_14[1] = def->prop_14[2] = 1.0f;
    def->k_lin = 0.04f; def->k_ang = 0.02f; def->k_quad = 0.0001f;   /* (1003) 0x8c0c8cd4.. */
    def->k_up  = -0.3f; def->k_side = -0.34f;
    if (rb_trace())
        fprintf(stderr, "[rigid] definition %d: cap=%d f=(%g, %g) arg4=%d\n",
                d, vertex_capacity, f0, f1, arg4);
    return d;
}

void rb_def_set_prop14(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    s_defs[d].prop_14[0] = x; s_defs[d].prop_14[1] = y; s_defs[d].prop_14[2] = z;
    if (rb_trace()) fprintf(stderr, "[rigid] def %d +0x14 = (%g, %g, %g)\n", d, x, y, z);
}

void rb_def_set_prop20(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    s_defs[d].prop_20[0] = x; s_defs[d].prop_20[1] = y; s_defs[d].prop_20[2] = z;
    if (rb_trace()) fprintf(stderr, "[rigid] def %d +0x20 = (%g, %g, %g)\n", d, x, y, z);
}

void rb_def_set_prop2c(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    s_defs[d].prop_2c[0] = x; s_defs[d].prop_2c[1] = y; s_defs[d].prop_2c[2] = z;
    if (rb_trace()) fprintf(stderr, "[rigid] def %d +0x2c = (%g, %g, %g)\n", d, x, y, z);
}

/* (1003) FUN_8c0c9000 / FUN_8c0c9040 / FUN_8c0c9070. */
void rb_def_set_damping(int d, float lin, float ang)
{
    if (!def_valid(d)) return;
    s_defs[d].k_lin = lin; s_defs[d].k_ang = ang;
    if (rb_trace()) fprintf(stderr, "[rigid] def %d Daempfung lin %g ang %g\n", d, lin, ang);
}
void rb_def_set_quad_drag(int d, float q)
{
    if (!def_valid(d)) return;
    s_defs[d].k_quad = q;
    if (rb_trace()) fprintf(stderr, "[rigid] def %d quad %g\n", d, q);
}
void rb_def_set_rest_window(int d, float up, float side)
{
    if (!def_valid(d)) return;
    s_defs[d].k_up = up; s_defs[d].k_side = side;
}

/* FUN_8c0c8ef4: the capacity check is `live_count < capacity`, and a
 * failure is an assertion, not a resize -- so the vertex is dropped. */
void rb_def_add_vertex(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    RigidBodyDef *def = &s_defs[d];
    if (def->vert_count >= def->vert_cap || !def->verts) {
        fprintf(stderr, "[rigid] Too many bounding vertices added to rigid body "
                        "definition (cap %d)\n", def->vert_cap);
        return;
    }
    def->verts[def->vert_count][0] = x;
    def->verts[def->vert_count][1] = y;
    def->verts[def->vert_count][2] = z;
    def->vert_count++;
}

/* FUN_8c0c8d3c.  The decompile is FPU noise, but its SHAPE is legible:
 * walk every accumulated bounding vertex, sum per-axis dot-product-style
 * terms, write three reciprocals over the +0x14 triple.  That is the
 * standard diagonal inverse-inertia of a point cloud, so that is what is
 * computed here -- as the arithmetic the ROM performs, not as a claim
 * about what the field means. A zero sum keeps the (1,1,1) default
 * rather than dividing by it. */
void rb_def_finalize(int d)
{
    if (!def_valid(d)) return;
    RigidBodyDef *def = &s_defs[d];
    if (def->vert_count <= 0) return;

    /* (1003) read from the opcodes (0x8c0c8d3c..0x8c0c8e4e): every vertex
     * carries def[0] / count of the mass, and the vertices are the stored
     * ones -- FUN_8c0c8ef4 keeps API[113]'s value / 100, simulation units.
     * The first version summed raw world units without the mass share, an
     * inverse inertia 10^4 too small: bodies never turned. */
    float mi = (def->f0 != 0.0f ? def->f0 : 1.0f) / (float)def->vert_count;
    float sx = 0.0f, sy = 0.0f, sz = 0.0f;
    for (int i = 0; i < def->vert_count; i++) {
        float x = def->verts[i][0] * 0.01f, y = def->verts[i][1] * 0.01f, z = def->verts[i][2] * 0.01f;
        sx += mi * (z*z + y*y);
        sy += mi * (z*z + x*x);
        sz += mi * (y*y + x*x);
    }
    if (sx > 0.0f) def->prop_14[0] = 1.0f / sx;
    if (sy > 0.0f) def->prop_14[1] = 1.0f / sy;
    if (sz > 0.0f) def->prop_14[2] = 1.0f / sz;
}

int rb_world_create(int def, int object_slot)
{
    if (s_world_count >= RB_MAX_WORLDS) {
        fprintf(stderr, "[rigid] Too many simulation worlds (max %d)\n", RB_MAX_WORLDS);
        return -1;
    }
    int w = s_world_count++;
    SimWorld *world = &s_worlds[w];
    memset(world, 0, sizeof(*world));
    world->used        = 1;
    world->lead        = 1;
    world->def         = def_valid(def) ? def : -1;
    world->object_slot = object_slot;
    {   /* (791) FUN_8c0a3d48, 0x8c0a3f8e: the creation snapshot */
        ObjectManager *mgr = objman_get_global();
        GameObject *o = mgr ? objman_get(mgr, object_slot) : NULL;
        if (o) {
            memcpy(world->spawn_pos, o->pos, sizeof(world->spawn_pos));
            memcpy(world->spawn_rot, o->rot, sizeof(world->spawn_rot));
            world->has_spawn = 1;
        }
    }
    if (rb_trace()) {
        ObjectManager *mgr = objman_get_global();
        GameObject *o = mgr ? objman_get(mgr, object_slot) : NULL;
        fprintf(stderr, "[rigid] world %d: def=%d object=%d '%s' verts=%d\n",
                w, def, object_slot, (o && o->name[0]) ? o->name : "?",
                def_valid(def) ? s_defs[def].vert_count : -1);
    }
    return w;
}

/* FUN_8c0cfc8c: a linear scan matching the owning object, nothing more. */
int rb_world_for_object(int object_slot)
{
    for (int i = 0; i < s_world_count; i++)
        if (s_worlds[i].used && s_worlds[i].object_slot == object_slot) return i;
    return -1;
}

void rb_world_reset_for_object(int object_slot)
{
    int w = rb_world_for_object(object_slot);
    if (w < 0) return;
    s_worlds[w].lead    = 0;
    s_worlds[w].resting = 0;
    s_worlds[w].vel[0]  = s_worlds[w].vel[1] = s_worlds[w].vel[2] = 0.0f;
}

/* API[121] -> FUN_8c0a6b04 (791, read from the disassembly): ten vectors
 * of the body zeroed (+0x218 .. +0x324: the velocities and accumulators),
 * the creation transform +0x48 copied back into the object's matrix
 * (obj+8) and into the body's two transform copies, the creation position
 * +0x3c likewise, and body+0x78 = 0 -- asleep again until the next push.
 * The one corpus caller is S22_GS.ASB's timer (event 0): whenever Jack is
 * back on the practice side (z < 15000) it puts all eight cans back where
 * the script stood them.  The last store of FUN_8c0a6b04 (a slot of the
 * list at 0x8c2961ac, indexed by body+0x338) has no counterpart here. */
void rb_world_notify_owner(int object_slot)
{
    int w = rb_world_for_object(object_slot);
    if (w < 0) return;
    SimWorld *world = &s_worlds[w];
    if (!world->has_spawn) return;
    ObjectManager *mgr = objman_get_global();
    GameObject *o = mgr ? objman_get(mgr, object_slot) : NULL;
    if (!o) return;
    int moved = (o->pos[0] != world->spawn_pos[0] || o->pos[1] != world->spawn_pos[1] ||
                 o->pos[2] != world->spawn_pos[2]);
    memcpy(o->pos, world->spawn_pos, sizeof(o->pos));
    memcpy(o->rot, world->spawn_rot, sizeof(o->rot));
    world->vel[0] = world->vel[1] = world->vel[2] = 0.0f;
    memset(world->v, 0, sizeof world->v); memset(world->L, 0, sizeof world->L);   /* (1003) */
    memset(world->w, 0, sizeof world->w); world->dc_init = 0;
    world->awake = 0;
    world->resting = 0;
    world->fell = 0;
    world->traced = 0;
    if (moved) {
        static int said = 0;
        if (said < 16) { said++;
            fprintf(stderr, "[rigid] world %d '%s' reset to its creation place (%.0f, %.0f, %.0f) (API[121])\n",
                    w, o->name, o->pos[0], o->pos[1], o->pos[2]); }
    }
}

/* (942) world+0x00 directly: FUN_8c07734c writes `*(slot+0x18) = 1` when it
 * throws a grenade, FUN_8c0779ac writes 0 when the slot is cleaned up --
 * DSO_GRENADE.ASB's own setup has just zeroed it through API[122]. */
int rb_world_set_lead(int object_slot, int lead)
{
    int w = rb_world_for_object(object_slot);
    if (w < 0) return 0;
    s_worlds[w].lead = lead;
    if (lead) { s_worlds[w].resting = 0; s_worlds[w].vel[0] = s_worlds[w].vel[1] = s_worlds[w].vel[2] = 0.0f; }
    if (lead) {   /* (1003) FUN_8c0a6c64: velocities, momenta and both lists
                   * cleared, the object's matrix = identity at the throw point */
        SimWorld *wd = &s_worlds[w];
        memset(wd->v, 0, sizeof wd->v); memset(wd->L, 0, sizeof wd->L); memset(wd->w, 0, sizeof wd->w);
        wd->n_imp = wd->n_tor = 0; wd->dc_init = 0;
        ObjectManager *mgr = objman_get_global();
        GameObject *o = mgr ? objman_get(mgr, object_slot) : NULL;
        if (o && rb_use_dc()) o->rot[0] = o->rot[1] = o->rot[2] = 0.0f;
    }
    return 1;
}

int rb_world_impulse(int object_slot, const float v[3])
{
    int w = rb_world_for_object(object_slot);
    if (w < 0) return 0;
    SimWorld *world = &s_worlds[w];
    world->awake   = 1;
    world->resting = 0;
    world->vel[0] += v[0]; world->vel[1] += v[1]; world->vel[2] += v[2];
    {   /* (1003) FUN_8c0a4168: (direction, strength) into the force list,
         * at most 10; strength / w as a force over one tick T gives the
         * caller's velocity change dv (world units) = strength * T * 100. */
        float l = sqrtf(v_dot(v, v));
        if (l > 0.0f && world->n_imp < 10) {
            float *e = world->imp[world->n_imp++];
            e[0] = v[0] / l; e[1] = v[1] / l; e[2] = v[2] / l;
            e[3] = l * 0.01f * (float)video_tick_rate();
        }
    }
    if (rb_trace())
        fprintf(stderr, "[rigid] world %d impulse (%.0f, %.0f, %.0f) -> awake\n",
                w, v[0], v[1], v[2]);
    return 1;
}

int rb_world_spin(int object_slot, const float axis[3], float strength)
{
    int w = rb_world_for_object(object_slot);
    if (w < 0) return 0;
    SimWorld *world = &s_worlds[w];
    float l = sqrtf(v_dot(axis, axis));
    if (l > 0.0f && world->n_tor < 10) {   /* FUN_8c0a41f4, body+0x120 / +0x1c4 */
        float *e = world->tor[world->n_tor++];
        e[0] = axis[0] / l; e[1] = axis[1] / l; e[2] = axis[2] / l;
        e[3] = strength * (float)video_tick_rate() / 30.0f;   /* (1946) / G_8c147b44 (1.0 at 30 ticks/s, 1.2 at 25) */
    }
    world->awake = 1;
    return 1;
}

int                 rb_world_count(void)      { return s_world_count; }
const SimWorld     *rb_world_get(int i)       { return (i >= 0 && i < s_world_count) ? &s_worlds[i] : NULL; }
const RigidBodyDef *rb_def_get(int i)         { return def_valid(i) ? &s_defs[i] : NULL; }

/* FUN_8c0cfbe0: both counters go back to zero and every definition's
 * vertex array is released. */
void rb_reset_all(void)
{
    for (int i = 0; i < RB_MAX_DEFS; i++) {
        if (s_defs[i].verts) free(s_defs[i].verts);
    }
    memset(s_defs,   0, sizeof(s_defs));
    memset(s_worlds, 0, sizeof(s_worlds));
    s_def_count   = 0;
    s_world_count = 0;
}

/* ------------------------------------------------------------------ */
/* the step -- this port's dynamics, not the DC's solver               */
/* ------------------------------------------------------------------ */

static float v_dot(const float a[3], const float b[3])
{
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

/* The body's collision radius: the largest bounding vertex the
 * definition accumulated, which is the only extent information the DC
 * stores that this port can read without the solver.  Falls back to a
 * small default for a definition with no vertices yet. */
static float body_radius(const RigidBodyDef *def)
{
    if (!def || def->vert_count <= 0) return 8.0f;
    float best = 0.0f;
    for (int i = 0; i < def->vert_count; i++) {
        float r = sqrtf(v_dot(def->verts[i], def->verts[i]));
        if (r > best) best = r;
    }
    return best > 0.0f ? best : 8.0f;
}

static void step_world(SimWorld *world, float dt)
{
    if (!world->used || !world->lead) return;
    if (world->object_slot < 0) return;

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    GameObject *obj = objman_get(mgr, world->object_slot);
    if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) return;
    /* Never drive level geometry.  A prop script that has not been given
     * its own object yet resolves handle 0, which in a loaded level is a
     * static scene object -- the self-test hit exactly that ('Floor_08').
     * Moving the floor would be a spectacular way to fail. */
    if (obj->flags & OBJ_FLAG_STATIC) return;
    if (!world->awake) return;      /* body+0x78 == 0: the object drives, see rigid_body.h */
    if (world->resting) return;

    if (!world->traced) world->wake_y = obj->pos[1];
    if (!world->fell && obj->pos[1] < world->wake_y - 3000.0f) {
        world->fell = 1;
        fprintf(stderr, "[rigid] world %d '%s' fell out of the world: (%.0f, %.0f, %.0f), woke at y=%.0f\n",
                (int)(world - s_worlds), obj->name, obj->pos[0], obj->pos[1], obj->pos[2], world->wake_y);
    }
    if (rb_trace() && !world->traced) {
        world->traced = 1;
        fprintf(stderr, "[rigid] world %d first step: obj %d at (%.1f, %.1f, %.1f) dt=%.4f\n",
                (int)(world - s_worlds), world->object_slot,
                obj->pos[0], obj->pos[1], obj->pos[2], dt);
        float a[3] = { obj->pos[0], obj->pos[1] + 200.0f, obj->pos[2] };
        float b[3] = { obj->pos[0], obj->pos[1] - 5000.0f, obj->pos[2] };
        ActHit probe;
        if (rb_world_query(a, b, &probe))
            fprintf(stderr, "[rigid]   floor probe: hit at y=%.1f material %u mask 0x%04x\n",
                    probe.point[1], probe.material, probe.surface_mask);
        else
            fprintf(stderr, "[rigid]   floor probe: nothing within 5000 below\n");
    }

    const RigidBodyDef *def = (world->def >= 0) ? &s_defs[world->def] : NULL;
    float radius = body_radius(def);

    world->vel[1] -= RB_GRAVITY * dt;
    s_query_lift = RB_SURFACE_OFFSET + radius;

    /* (636) Event 0x12 = "I hit something".  FUN_8c0a4484, the DC's solver
     * step, keeps two locals across its bounce loop: a hit flag and the
     * largest |velocity| at any contact (FUN_8c0114c2 on the body's
     * velocity triple at +0x218).  Its raycast callback FUN_8c0a538a
     * records the struck surface's material as `DAT_8c151884 = word & 0xf`.
     * After the loop, if the flag is set and the owning object has a
     * script list (obj+0x1e0 != 0), it calls
     *     FUN_8c0dc278(*(obj+0x18c), 0x12, (int)max_speed, DAT_8c151884)
     * -- the FIRST script only, arg0 the speed as an INT.  The handlers
     * agree: DECOY.ASB does int_to_float(arg0) > 5.5 and picks
     * ShellWood/ShellMetal/ShellConcrete from arg1 == 6/7/else,
     * DSO_XMUSTCAN.ASB does arg0 > 1 and plays a random Coke_Can clatter.
     * (This is the mover/rigid-body producer; the other four ROM sites are
     * the tripwire API[588] and the raycast hit test FUN_8c116800/980,
     * whose arg0 is the hit OBJECT -- different event shape, same code.) */
    int      hit_any   = 0;
    float    hit_speed = 0.0f;
    unsigned hit_mat   = 0;

    float remaining = dt;
    for (int iter = 0; iter <= RB_MAX_BOUNCES && remaining > 0.0f; iter++) {
        float from[3] = { obj->pos[0], obj->pos[1], obj->pos[2] };
        float to[3]   = { from[0] + world->vel[0]*remaining,
                          from[1] + world->vel[1]*remaining,
                          from[2] + world->vel[2]*remaining };

        ActHit hit;
        if (!rb_world_query(from, to, &hit)) {
            obj->pos[0] = to[0]; obj->pos[1] = to[1]; obj->pos[2] = to[2];
            break;
        }

        {
            float sp = sqrtf(v_dot(world->vel, world->vel));
            if (!hit_any || sp > hit_speed) hit_speed = sp;
            hit_any = 1;
            hit_mat = (unsigned)hit.surface_mask & 0xfu;
        }

        /* Same normal-orientation rule the projectile pool needed: the
         * .ACT normal follows the polygon's winding, not the incoming
         * direction. */
        float n[3] = { hit.normal[0], hit.normal[1], hit.normal[2] };
        float vn = v_dot(world->vel, n);
        if (vn > 0.0f) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; vn = -vn; }

        obj->pos[0] = hit.point[0] + n[0] * (RB_SURFACE_OFFSET + radius);
        obj->pos[1] = hit.point[1] + n[1] * (RB_SURFACE_OFFSET + radius);
        obj->pos[2] = hit.point[2] + n[2] * (RB_SURFACE_OFFSET + radius);

        world->vel[0] = (world->vel[0] - 2.0f*vn*n[0]) * RB_RESTITUTION;
        world->vel[1] = (world->vel[1] - 2.0f*vn*n[1]) * RB_RESTITUTION;
        world->vel[2] = (world->vel[2] - 2.0f*vn*n[2]) * RB_RESTITUTION;

        if (fabsf(vn) < RB_GRAVITY * dt * RB_REST_FRAMES) {
            world->resting = 1;
            if (rb_trace())
                fprintf(stderr, "[rigid] world %d came to rest at (%.1f, %.1f, %.1f)\n",
                        (int)(world - s_worlds), obj->pos[0], obj->pos[1], obj->pos[2]);
            world->vel[0] = world->vel[1] = world->vel[2] = 0.0f;
            break;
        }

        float consumed = hit.t * remaining;
        remaining -= consumed;
        if (consumed <= 0.0f) break;
    }

    if (hit_any && obj->linked_script_count > 0) {
        /* Unit of arg0.  FUN_8c0a425c, the per-frame caller, hands the
         * solver dt = 1 / (tick_rate >> 1) -- one solver step is 1/25 s at
         * 50 Hz, 1/30 s at 60 Hz -- and the thresholds the handlers use
         * (5.5, 1) are far too small for units per second in a world whose
         * coordinates run in the tens of thousands.  So the velocity the
         * DC measures is read here as units per solver STEP: this port's
         * per-second speed divided by the DC's own step rate.  That is an
         * inference from the thresholds, not a decoded field -- the raw
         * per-second value is logged next to it so a wrong guess shows. */
        int speed_i = (int)(hit_speed / (float)video_tick_rate());
        int ran = asb_object_fire(obj, 0x12, (uint32_t)speed_i, hit_mat, 1);
        if (rb_trace() || ran)
            fprintf(stderr, "[rigid] world %d hit: event 0x12 (speed %d = %.0f/s, material %u) "
                            "-> '%s' %s\n",
                    (int)(world - s_worlds), speed_i, (double)hit_speed, hit_mat,
                    obj->name[0] ? obj->name : "?", ran ? "handled" : "no handler");
    }
}

/* ------------------------------------------------------------------ */
/* (1003) the DC solver, read from the SH-4 disassembly                */
/* ------------------------------------------------------------------ */
/*
 * FUN_8c0a425c (per world, once per LOGIC tick): FUN_8c0a4484(world,
 * T = 1/(fps>>1)), then the object follows its body --
 *     obj = 100 * x - R * def+0x20,  obj rotation = R.
 * FUN_8c0a4484, one tick:
 *     t0 = 0, tEnd = T; while T > t0:
 *         ++iter > 10 -> give up (> 5 sets body+0x7c, the body-body skip);
 *         forces (FUN_8c0a5f8c) on the current buffer, integrate (FUN_8c0a62fc)
 *         by tEnd - t0 into the other, vertices (FUN_8c0a61fc), collide
 *         (FUN_8c0a538a);
 *         clear -> accept, t0 = tEnd, tEnd = T;
 *         penetrating -> |v| into the hit maximum, bisect [t0, tEnd] down to
 *         0.005 (0x8c0a470e), integrate to the last clear time, impulse
 *         response (FUN_8c0a5b08), accept that.
 *     then both force lists are emptied, and with a hit event 0x12 goes
 *     to the object's first script with (int)max |v| -- SIMULATION units,
 *     so the handlers' 5.5 / 1 thresholds are 550 / 100 world units/s.
 * Forces: F = g/w + sum dir*s/w (g = (0,-10,0), 0x8c13c858; w = body[0] =
 *     1/def[0]); |v| < 1 -> F -= 2*k_lin*v, else F -= k_quad*|v|^2*v;
 *     tau = sum axis*s/w - 2*k_ang*omega.
 * Integrate by dt: x += v dt;  R += dt [omega]x R  (FUN_8c09b048/b0c8/
 *     af9c, then orthonormalised FUN_8c09b166);  v += F dt w -- any
 *     |v_i| > 100 resets the body (FUN_8c0a6b04, API[121]'s path);
 *     L += tau dt;  Iw = R diag(def+0x14) R^T;  omega = Iw L.
 * Vertices: world = R * (API[113] value / 100) + x (FUN_8c0c8ef4 divides).
 * Collide: every vertex's swept segment old -> new (x100, world units)
 *     against the _dec tree, mask 0x3000 / mode 0x8004 (FUN_8c0470da);
 *     the first hit gives normal, vertex and material (& 0xf).
 * Response (no friction, e = def[0x04]):
 *     r = R l;  vn = (v + omega x r) . n;
 *     j = -(1+e) vn / (w + ((Iw (r x n)) x r) . n);
 *     v += j n w;  L += r x (j n);  omega = Iw L.
 * PORT DEVIATIONS: the normal is turned against the vertex velocity (the
 * .ACT winding gives no side -- the ROM uses it as stored); the room-ground
 * tier of rb_world_query() stands in where _dec has no polygon (789); the
 * second collider FUN_8c0a492c (G_8c2402dc) and body-vs-body (FUN_8c0a5d04)
 * are not built -- every corpus world has one body.
 */
#define DC_T_MIN 0.005f

typedef struct { float x[3], R[9], v[3], L[3], Iw[9], w[3]; } DcState;
typedef struct { float n[3]; int vtx; unsigned mat; } DcHit;

static int rb_use_dc(void)
{
    static int c = -1;
    if (c < 0) c = getenv("HH_RB_PORT") ? 0 : 1;
    return c;
}
int rb_solver_is_dc(void) { return rb_use_dc(); }

static void m3_vec(const float M[9], const float v[3], float o[3])
{
    float a = v[0], b = v[1], c = v[2];
    o[0] = M[0]*a + M[1]*b + M[2]*c;
    o[1] = M[3]*a + M[4]*b + M[5]*c;
    o[2] = M[6]*a + M[7]*b + M[8]*c;
}
static void v_cross(const float a[3], const float b[3], float o[3])
{
    float x = a[1]*b[2] - a[2]*b[1], y = a[2]*b[0] - a[0]*b[2], z = a[0]*b[1] - a[1]*b[0];
    o[0] = x; o[1] = y; o[2] = z;
}
static float v_len(const float a[3]) { return sqrtf(v_dot(a, a)); }

/* obj_local_to_world()'s ROM euler terms (0x8c011434), and back. */
static void euler_to_R(const float r[3], float R[9])
{
    float sa = sinf(r[0]), ca = cosf(r[0]), sb = sinf(r[1]), cb = cosf(r[1]);
    float sc = sinf(r[2]), cc = cosf(r[2]);
    R[0] = cb*cc;            R[1] = cb*sc;            R[2] = -sb;
    R[3] = sa*sb*cc - ca*sc; R[4] = sa*sb*sc + ca*cc; R[5] = sa*cb;
    R[6] = ca*sb*cc + sa*sc; R[7] = ca*sb*sc - sa*cc; R[8] = ca*cb;
}
static void R_to_euler(const float R[9], float r[3])
{
    float sb = -R[2];
    if (sb > 1.0f) sb = 1.0f;
    if (sb < -1.0f) sb = -1.0f;
    r[1] = asinf(sb);
    r[2] = atan2f(R[1], R[0]);
    r[0] = atan2f(R[5], R[8]);
}
static void orthonormalize(float R[9])   /* FUN_8c09b166: rows, Gram-Schmidt */
{
    float *a = R, *b = R + 3, *c = R + 6;
    float l = v_len(a); if (l > 0.0f) { a[0] /= l; a[1] /= l; a[2] /= l; }
    float d = v_dot(a, b);
    b[0] -= d*a[0]; b[1] -= d*a[1]; b[2] -= d*a[2];
    l = v_len(b); if (l > 0.0f) { b[0] /= l; b[1] /= l; b[2] /= l; }
    v_cross(a, b, c);
}
static void inertia_world(const RigidBodyDef *def, const float R[9], float Iw[9])
{
    const float d[3] = { def->prop_14[0], def->prop_14[1], def->prop_14[2] };
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            Iw[i*3+j] = R[i*3+0]*d[0]*R[j*3+0] + R[i*3+1]*d[1]*R[j*3+1] + R[i*3+2]*d[2]*R[j*3+2];
}
static float inv_mass(const RigidBodyDef *def)   /* body[0] = 1/def[0] (0x8c0a3ddc) */
{
    return (def->f0 != 0.0f) ? 1.0f / def->f0 : 1.0f;
}

static void dc_load(const SimWorld *w, DcState *S)
{
    memcpy(S->x, w->x, sizeof S->x); memcpy(S->R, w->R, sizeof S->R);
    memcpy(S->v, w->v, sizeof S->v); memcpy(S->L, w->L, sizeof S->L);
    memcpy(S->Iw, w->Iw, sizeof S->Iw); memcpy(S->w, w->w, sizeof S->w);
}
static void dc_store(SimWorld *w, const DcState *S)
{
    memcpy(w->x, S->x, sizeof S->x); memcpy(w->R, S->R, sizeof S->R);
    memcpy(w->v, S->v, sizeof S->v); memcpy(w->L, S->L, sizeof S->L);
    memcpy(w->Iw, S->Iw, sizeof S->Iw); memcpy(w->w, S->w, sizeof S->w);
}

/* The body takes the object's place (a sleeping body follows its object,
 * FUN_8c0a425c); velocities are kept, the DC never clears L on sleep. */
static void dc_begin(SimWorld *w, const RigidBodyDef *def, const GameObject *o)
{
    euler_to_R(o->rot, w->R);
    float off[3]; m3_vec(w->R, def->prop_20, off);
    for (int k = 0; k < 3; k++) w->x[k] = (o->pos[k] + off[k]) * 0.01f;
    inertia_world(def, w->R, w->Iw);
    m3_vec(w->Iw, w->L, w->w);
    w->dc_init = 1;
}

static void dc_forces(const SimWorld *wd, const RigidBodyDef *def, const DcState *S,
                      float F[3], float tau[3])
{
    float wm = inv_mass(def);
    F[0] = 0.0f; F[1] = -10.0f / wm; F[2] = 0.0f;
    tau[0] = tau[1] = tau[2] = 0.0f;
    for (int i = 0; i < wd->n_imp; i++)
        for (int k = 0; k < 3; k++) F[k] += wd->imp[i][k] * wd->imp[i][3] / wm;
    for (int i = 0; i < wd->n_tor; i++)
        for (int k = 0; k < 3; k++) tau[k] += wd->tor[i][k] * wd->tor[i][3] / wm;
    float sp = v_len(S->v);
    float kd = (sp < 1.0f) ? 2.0f * def->k_lin : def->k_quad * sp * sp;
    for (int k = 0; k < 3; k++) F[k] -= S->v[k] * kd;
    for (int k = 0; k < 3; k++) tau[k] -= S->w[k] * 2.0f * def->k_ang;
}

/* Returns 0, or -1 when the velocity guard (> 100 per axis) fired. */
static int dc_integrate(const SimWorld *wd, const RigidBodyDef *def, const DcState *S,
                        float dt, DcState *N)
{
    float F[3], tau[3];
    dc_forces(wd, def, S, F, tau);
    float wm = inv_mass(def);
    float W[9] = { 0.0f, -S->w[2], S->w[1],  S->w[2], 0.0f, -S->w[0],  -S->w[1], S->w[0], 0.0f };
    for (int k = 0; k < 3; k++) N->x[k] = S->x[k] + S->v[k] * dt;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            N->R[i*3+j] = S->R[i*3+j] + dt * (W[i*3+0]*S->R[0*3+j] + W[i*3+1]*S->R[1*3+j] + W[i*3+2]*S->R[2*3+j]);
    for (int k = 0; k < 3; k++) N->v[k] = S->v[k] + F[k] * dt * wm;
    if (fabsf(N->v[0]) > 100.0f || fabsf(N->v[1]) > 100.0f || fabsf(N->v[2]) > 100.0f) return -1;
    for (int k = 0; k < 3; k++) N->L[k] = S->L[k] + tau[k] * dt;
    orthonormalize(N->R);
    inertia_world(def, N->R, N->Iw);
    m3_vec(N->Iw, N->L, N->w);
    return 0;
}

static void dc_vertex(const RigidBodyDef *def, const DcState *S, int i, float out[3])
{
    float l[3] = { def->verts[i][0] * 0.01f, def->verts[i][1] * 0.01f, def->verts[i][2] * 0.01f };
    m3_vec(S->R, l, out);
    for (int k = 0; k < 3; k++) out[k] = (out[k] + S->x[k]) * 100.0f;
}

/* PORT RULE (1003): the DC's leaf test is a two-sided 0.1 skin (docs/
 * formats.md, FUN_8c045f7c), and a script-placed prop can stand with its
 * lowest vertex a few units inside its table (S27_HQ_3's cans: 2.7) -- the
 * first push then caught the table top from below and slammed the can
 * down.  Here the normal is turned to the side of the body's centre, and a
 * crossing counts only when the vertex moves AGAINST it, i.e. into the
 * surface from the body's own side; leaving it is no contact. */
/* (2092) A GRENADE against the props.  0x8c0a5726..0x8c0a57ba: a prop with
 * scripts whose hull word is material 9 (glass) without bit 0x1000 gets event
 * 29 (object, 0) -- the glass scripts read 0 as "durability gone" -- and the
 * grenade flies on; any other prop is a contact like the world.  The ROM asks
 * this way for every body; the port only for grenades so far (the cans stand
 * on props and are approved as they are).  HH_GRENADE_PROPS_OLD=1 = alt:
 * grenades passed through every prop. */
static int dc_prop_hit(int self, const float a[3], const float b[3], float tmax, ActHit *hit)
{
    static int old = -1, said;
    if (old < 0) { const char *e = getenv("HH_GRENADE_PROPS_OLD"); old = e && e[0] == '1'; }
    static int all = -1;                     /* (2093) every body asks, as in the ROM; HH_RB_PROPS_OLD=1 = grenades only */
    if (all < 0) { const char *e = getenv("HH_RB_PROPS_OLD"); all = !(e && e[0] == '1'); }
    int grenade = grenade_pool_is_grenade(self);
    if (old || (!all && !grenade)) return 0;
    float t, n[3]; unsigned w = 0;
    int o = projectile_prop_on_segment(a, b, 0x3000u, &t, n, &w);
    if (o < 0 || t >= tmax) return 0;
    GameObject *ob = objman_get(objman_get_global(), o);
    int glass = grenade && (w & 15u) == 9 && !(w & 0x1000u) && ob && ob->linked_script_count > 0;
    if (said < 40) { said++; fprintf(stderr, "[%s] prop %d '%s' word 0x%04x: %s\n", grenade ? "grenade" : "rb", o, ob ? ob->name : "?", w, glass ? "glass, event 29" : "bounce"); }
    if (glass) { asb_broadcast_event_to_object(o, 29, (uint32_t)o, 0); return 0; }
    memset(hit, 0, sizeof *hit);
    for (int k = 0; k < 3; k++) { hit->point[k] = a[k] + (b[k] - a[k]) * t; hit->normal[k] = n[k]; }
    hit->t = t; hit->poly_index = -1; hit->surface_mask = (uint16_t)w; hit->material = w & 0x3fu;
    return 1;
}

static int dc_collide(int self, const RigidBodyDef *def, const DcState *A, const DcState *B, DcHit *h)
{
    s_query_lift = 0.0f;
    const float c[3] = { A->x[0] * 100.0f, A->x[1] * 100.0f, A->x[2] * 100.0f };
    for (int i = 0; i < def->vert_count; i++) {
        float a[3], b[3];
        dc_vertex(def, A, i, a);
        dc_vertex(def, B, i, b);
        ActHit hit;
        int got = rb_world_query(a, b, &hit);
        if (dc_prop_hit(self, a, b, got ? hit.t : 2.0f, &hit)) got = 1;       /* (2092) */
        if (!got) continue;
        {
            float n[3] = { hit.normal[0], hit.normal[1], hit.normal[2] };
            float cp[3] = { c[0] - hit.point[0], c[1] - hit.point[1], c[2] - hit.point[2] };
            if (v_dot(cp, n) < 0.0f) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
            float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            if (!(v_dot(d, n) < 0.0f)) continue;
            hit.normal[0] = n[0]; hit.normal[1] = n[1]; hit.normal[2] = n[2];
        }
        {
            static int said = 0;
            if (getenv("HH_RB_DC_HITS") && said < 12) { said++;
                fprintf(stderr, "[rbdc] Treffer v%d t %.3f n (%.2f, %.2f, %.2f) a.y %.2f b.y %.2f hit.y %.2f poly %d\n",
                        i, hit.t, hit.normal[0], hit.normal[1], hit.normal[2], a[1], b[1], hit.point[1], hit.poly_index); }
        }
        memcpy(h->n, hit.normal, sizeof h->n);
        h->vtx = i;
        h->mat = (unsigned)hit.surface_mask & 0xfu;
        return 1;
    }
    return 0;
}

static void dc_response(const RigidBodyDef *def, DcState *N, const DcHit *h)
{
    float wm = inv_mass(def), e = def->f1;
    float l[3] = { def->verts[h->vtx][0] * 0.01f, def->verts[h->vtx][1] * 0.01f, def->verts[h->vtx][2] * 0.01f };
    float r[3], vp[3], n[3] = { h->n[0], h->n[1], h->n[2] };
    m3_vec(N->R, l, r);
    v_cross(N->w, r, vp);
    for (int k = 0; k < 3; k++) vp[k] += N->v[k];
    float vn = v_dot(vp, n);
    if (vn > 0.0f) return;       /* already separating along the outward normal */
    float t[3], u[3], kk[3];
    v_cross(r, n, t);
    m3_vec(N->Iw, t, u);
    v_cross(u, r, kk);
    float den = wm + v_dot(kk, n);
    if (!(den > 0.0f)) return;
    float j = -(1.0f + e) * vn / den;
    float J[3] = { n[0]*j, n[1]*j, n[2]*j }, rJ[3];
    for (int k = 0; k < 3; k++) N->v[k] += J[k] * wm;
    v_cross(r, J, rJ);
    for (int k = 0; k < 3; k++) N->L[k] += rJ[k];
    m3_vec(N->Iw, N->L, N->w);
}

/* FUN_8c0d0096 for one body. */
static int dc_sleep_test(const RigidBodyDef *def, const SimWorld *w)
{
    float v[3] = { w->v[0], w->v[1], w->v[2] };
    if (v[1] < 0.0f && v[1] > -0.35f) v[1] = 0.0f;
    if (!(w->x[1] < -200.0f) && !(v_len(w->w) < 0.35f && v_len(v) < 0.25f)) return 0;
    float d = w->R[4];             /* (R * up) . up, either matrix convention */
    if (def->k_up > 1.0f - d || 0.01f > 1.0f - d) return 1;
    return (def->k_up > d && d > def->k_side);
}

/* (1946) FUN_8c0cfe3c, read raw 0x8c0cfe3c..0x8c0d0048: before the solver, for
 * every awake body that moves (horizontal speed > 0.001) with its centre less
 * than def+0x2c above the ground under it (FUN_8c077d9c):
 *   |v| > 0.01: torque (up x v/|v|, |v| * def+0x34) through FUN_8c0a41f4 --
 *               the rolling;  v *= 1 - def+0x30 -- the ground friction.
 * The three come from API[115]; S22_GS's cans: 25 / 0.08 / 1.5.  Measured live
 * 2026-12-28: a can near the ground loses exactly 8 % per tick, in all three
 * components.  Without it a kicked can slid on without end.
 * HH_RB_FRICTION_OLD=1 = without. */
static void dc_ground_friction(SimWorld *world, const RigidBodyDef *def)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_RB_FRICTION_OLD"); old = (e && e[0] == '1'); }
    if (old || !(world->v[0] * world->v[0] + world->v[2] * world->v[2] > 0.001f * 0.001f)) return;
    float gy; int surf = 0;
    if (!asw_ground_probe(world->x[0] * 100.0f, world->x[1] * 100.0f, world->x[2] * 100.0f, &gy, &surf)) return;
    if (!(def->prop_2c[0] <= world->x[1] * 100.0f - gy)) {
        float sp = v_len(world->v);
        if (!(sp > 0.01f)) return;
        const float axis[3] = { world->v[2], 0.0f, -world->v[0] };   /* (0,1,0) x v */
        if (world->n_tor < 10) {
            float *e = world->tor[world->n_tor++];
            /* the ROM does not normalise again: |up x v^| = the horizontal share */
            for (int k = 0; k < 3; k++) e[k] = axis[k] / sp;
            e[3] = sp * def->prop_2c[2] * (float)video_tick_rate() / 30.0f;
        }
        for (int k = 0; k < 3; k++) world->v[k] *= 1.0f - def->prop_2c[1];
    }
}

static void dc_step_world(SimWorld *world, float T)
{
    if (!world->used || !world->lead || world->object_slot < 0) return;
    ObjectManager *mgr = objman_get_global();
    GameObject *obj = mgr ? objman_get(mgr, world->object_slot) : NULL;
    if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE) || (obj->flags & OBJ_FLAG_STATIC)) return;
    const RigidBodyDef *def = (world->def >= 0) ? &s_defs[world->def] : NULL;
    if (!def || def->vert_count <= 0) return;
    if (!world->awake) { world->dc_init = 0; return; }
    if (!world->dc_init) dc_begin(world, def, obj);
    dc_ground_friction(world, def);

    DcState cur, nxt, tmp;
    dc_load(world, &cur);
    float t0 = 0.0f, tEnd = T, maxsp = 0.0f;
    int iter = 0, hit_any = 0;
    unsigned hit_mat = 0;
    while (T > t0) {
        if (++iter > 10) break;
        if (dc_integrate(world, def, &cur, tEnd - t0, &nxt) < 0) goto reset;
        DcHit h;
        if (!dc_collide(world->object_slot, def, &cur, &nxt, &h)) { cur = nxt; t0 = tEnd; tEnd = T; continue; }
        float sp = v_len(cur.v);
        if (sp > maxsp) { maxsp = sp; hit_any = 1; }
        hit_mat = h.mat;
        float lo = t0, hi = tEnd;
        while (hi - lo > DC_T_MIN) {
            float mid = (lo + hi) * 0.5f;
            DcHit h2;
            if (dc_integrate(world, def, &cur, mid - t0, &tmp) < 0) goto reset;
            if (dc_collide(world->object_slot, def, &cur, &tmp, &h2)) { hi = mid; h = h2; }
            else lo = mid;
        }
        if (dc_integrate(world, def, &cur, lo - t0, &nxt) < 0) goto reset;
        dc_response(def, &nxt, &h);
        cur = nxt; t0 = lo; tEnd = T;
    }
    dc_store(world, &cur);
    world->n_imp = world->n_tor = 0;

    {   /* FUN_8c0a425c: the object follows */
        float off[3]; m3_vec(world->R, def->prop_20, off);
        for (int k = 0; k < 3; k++) obj->pos[k] = 100.0f * world->x[k] - off[k];
        R_to_euler(world->R, obj->rot);
    }
    {   /* HH_RB_DC_TRACE=<world>: one line per tick */
        static int tw = -2;
        if (tw == -2) { const char *e = getenv("HH_RB_DC_TRACE"); tw = e ? atoi(e) : -1; }
        if (tw == (int)(world - s_worlds))
            fprintf(stderr, "[rbdc] w%d obj (%.0f, %.0f, %.0f) v (%.2f, %.2f, %.2f) |w| %.2f up.y %.2f iter %d\n",
                    tw, obj->pos[0], obj->pos[1], obj->pos[2], world->v[0], world->v[1], world->v[2],
                    v_len(world->w), world->R[4], iter);
    }
    if (rb_trace() && !world->traced) {
        world->traced = 1;
        fprintf(stderr, "[rigid] world %d (DC) first tick: x=(%.2f, %.2f, %.2f) v=(%.2f, %.2f, %.2f) |w|=%.2f\n",
                (int)(world - s_worlds), world->x[0], world->x[1], world->x[2],
                world->v[0], world->v[1], world->v[2], v_len(world->w));
    }
    if (hit_any && obj->linked_script_count > 0) {
        int ran = asb_object_fire(obj, 0x12, (uint32_t)(int)maxsp, hit_mat, 1);
        if (rb_trace() || ran)
            fprintf(stderr, "[rigid] world %d hit (DC): event 0x12 (speed %d sim = %.0f/s, material %u) -> '%s' %s\n",
                    (int)(world - s_worlds), (int)maxsp, maxsp * 100.0f, hit_mat,
                    obj->name[0] ? obj->name : "?", ran ? "handled" : "no handler");
    }
    if (dc_sleep_test(def, world)) {
        world->awake = 0; world->dc_init = 0;
        world->v[0] = world->v[1] = world->v[2] = 0.0f;
        world->w[0] = world->w[1] = world->w[2] = 0.0f;
        if (rb_trace())
            fprintf(stderr, "[rigid] world %d asleep (DC) at (%.0f, %.0f, %.0f)\n",
                    (int)(world - s_worlds), obj->pos[0], obj->pos[1], obj->pos[2]);
    }
    return;
reset:
    fprintf(stderr, "[rigid] world %d: velocity guard (> 100 sim) -> reset (FUN_8c0a6b04)\n",
            (int)(world - s_worlds));
    world->n_imp = world->n_tor = 0;
    memset(world->L, 0, sizeof world->L);
    rb_world_notify_owner(world->object_slot);
}

/* HH_RB_TEST=1 loads the real DSO_GRENADE.ASB once a level's collision
 * tree is up.  Nothing in this port throws a grenade yet, and all three
 * scripts that use this family (DSO_GRENADE, DECOY, DSO_XMUSTCAN) are
 * on-demand prop instances, never level-side -- so without this the pool
 * would be reachable and untested.  Running the shipped script through
 * the real VM exercises the whole call order the DC uses, rather than a
 * synthetic sequence chosen to match the implementation. */
static void rb_selftest(void)
{
    static int done;
    if (done) return;
    const char *env = getenv("HH_RB_TEST");
    if (!env || (env[0] != '1' && env[0] != '2')) { done = 1; return; }

    /* HH_RB_TEST=2 (636): kick every sleeping body once, ~2 s after the
     * level is up, with the impulse a grenade blast would give it -- the
     * shortest path to the awake -> bounce -> event 0x12 chain without a
     * thrown grenade.  The S27_HQ_3 cans are the fixture: ten script-spawned
     * DSO_X-mustCan on the office floor. */
    if (env[0] == '2') {
        static int frames;
        if (s_world_count == 0) return;
        if (++frames < 120) return;
        done = 1;
        for (int i = 0; i < s_world_count; i++) {
            float v[3] = { 150.0f, 500.0f, 100.0f };
            rb_world_impulse(s_worlds[i].object_slot, v);
        }
        fprintf(stderr, "[rigid] self-test 2: %d world(s) kicked\n", s_world_count);
        return;
    }

    /* Probe at the player, not at the origin: world coordinates here run
     * in the tens of thousands, so a vertical segment through (0,0) misses
     * every level in the game -- the first version of this test silently
     * never fired for exactly that reason. */
    int slot = asb_get_player_slot();
    if (slot < 0) return;
    ObjectManager *mgr = objman_get_global();
    GameObject *pl = mgr ? objman_get(mgr, slot) : NULL;
    if (!pl) return;
    float a[3] = { pl->pos[0], pl->pos[1] + 500.0f, pl->pos[2] };
    float b[3] = { pl->pos[0], pl->pos[1] - 500.0f, pl->pos[2] };
    ActHit probe;
    if (!rb_world_query(a, b, &probe)) return;   /* no level yet */

    done = 1;
    int idx = asb_load_script_instance("DSO_GRENADE");
    fprintf(stderr, "[rigid] self-test: DSO_GRENADE -> script index %d\n", idx);

    /* API[197] cannot be reached the same way.  Every one of its 154
     * callers is a DSO prop script, and all of them call it from a
     * detonation branch -- loading the script is not enough, something
     * has to blow the prop up first, which needs the item/trigger path
     * this port does not drive yet.  So the API wiring is verified by
     * inspection (the pop order matches the call sites decoded out of
     * DSO_GRENADE.ASB and DECOY.ASB byte for byte) and the behaviour is
     * verified here, against the real level: the same arguments
     * DSO_GRENADE passes, and then DECOY's. */
    float at[3] = { pl->pos[0], pl->pos[1], pl->pos[2] };
    asb_alert_enemies_at(at, 5000.0f, 0, 1);   /* DSO_GRENADE: all in range, no LOS gate */
    asb_alert_enemies_at(at, 2000.0f, 1, 0);   /* DECOY: nearest only, LOS gated       */
}

void rb_step_all(float dt)
{
    {   /* HH_RB_KICK="<call>:<object>:<x>:<y>:<z>" -- one impulse on a body (2093) */
        static const char *e; static int parsed, n;
        if (!parsed) { parsed = 1; e = getenv("HH_RB_KICK"); }
        int f, o; float v[3];
        if (e && sscanf(e, "%d:%d:%f:%f:%f", &f, &o, &v[0], &v[1], &v[2]) == 5 && ++n == f)
            fprintf(stderr, "[rb] kick %d: %d\n", o, rb_world_impulse(o, v));
    }
    rb_selftest();
    if (rb_use_dc()) {
        /* (1003) FUN_8c0cfb88 runs in the logic tick: T = 1/(fps>>1) each */
        int steps = asb_logic_steps();
        float T = 1.0f / (float)video_tick_rate();
        for (int st = 0; st < steps; st++)
            for (int i = 0; i < s_world_count; i++) dc_step_world(&s_worlds[i], T);
        return;
    }
    if (dt <= 0.0f) return;
    for (int i = 0; i < s_world_count; i++) step_world(&s_worlds[i], dt);
}

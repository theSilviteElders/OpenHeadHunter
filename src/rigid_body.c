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
    if (asb_dec_query_segment_masked(a, b, 0x3000u, out)) return 1;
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
    if (rb_trace())
        fprintf(stderr, "[rigid] definition %d: cap=%d f=(%g, %g) arg4=%d\n",
                d, vertex_capacity, f0, f1, arg4);
    return d;
}

void rb_def_set_prop14(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    s_defs[d].prop_14[0] = x; s_defs[d].prop_14[1] = y; s_defs[d].prop_14[2] = z;
}

void rb_def_set_prop20(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    s_defs[d].prop_20[0] = x; s_defs[d].prop_20[1] = y; s_defs[d].prop_20[2] = z;
}

void rb_def_set_prop2c(int d, float x, float y, float z)
{
    if (!def_valid(d)) return;
    s_defs[d].prop_2c[0] = x; s_defs[d].prop_2c[1] = y; s_defs[d].prop_2c[2] = z;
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

    float sx = 0.0f, sy = 0.0f, sz = 0.0f;
    for (int i = 0; i < def->vert_count; i++) {
        float x = def->verts[i][0], y = def->verts[i][1], z = def->verts[i][2];
        sx += y*y + z*z;
        sy += x*x + z*z;
        sz += x*x + y*y;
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
    if (rb_trace())
        fprintf(stderr, "[rigid] world %d impulse (%.0f, %.0f, %.0f) -> awake\n",
                w, v[0], v[1], v[2]);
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
    rb_selftest();
    if (dt <= 0.0f) return;
    for (int i = 0; i < s_world_count; i++) step_world(&s_worlds[i], dt);
}

#ifndef HH_RIGID_BODY_H
#define HH_RIGID_BODY_H

/* The rigid-body / simulation-world system behind API[110]-[115] and
 * API[121]-[123] -- the DC's prop physics, and what DSO_GRENADE.ASB
 * actually builds its grenade out of.
 *
 * GROUND TRUTH
 * ------------
 * This is one of the few engine subsystems that names itself: the DC's
 * own assertion strings survive in rodata -- "Simulation.h", "Too many
 * rigid body definitions", "Too many bounding vertices added to rigid
 * body definition", "Too many simulation worlds".  Two pools:
 *
 *   DEFINITIONS  max 6, stride 0x50, base 0x8c270b5c, count DAT_8c151d10
 *     +0x00  float    role unresolved (corpus passes 1.0)
 *     +0x04  float    role unresolved (corpus passes 0.5)
 *     +0x08  int      live bounding-vertex count
 *     +0x0c  int      bounding-vertex capacity (the create argument)
 *     +0x10  vec3*    bounding-vertex array, malloc(capacity * 0xc)
 *     +0x14  vec3     (1,1,1) at creation; API[111] sets it, API[123]
 *                     recomputes it from the accumulated vertices
 *     +0x20  vec3     (0,0,0) at creation; API[112]
 *     +0x2c  vec3     (0,0,0) at creation; API[115]
 *     +0x38..+0x48    five constants from the function's literal pool
 *     +0x4c  int      the create call's 4th argument (corpus passes 0)
 *
 *   WORLDS       max 50, pointer array at 0x8c2961ac, count DAT_8c151d54
 *     +0x00  int      active/lead field -- API[122] zeroes exactly this
 *     +0x18/+0x1c     two indices used as `* 0x58` offsets, i.e. the
 *                     body state is DOUBLE-BUFFERED (previous/current)
 *     +0x24  ptr      whose +0x38 is the owning object handle; this is
 *                     the field FUN_8c0cfc8c matches API[121]/[122] on
 *     +0x40  int      body count
 *     +0x44  bodies, stride 0xec; per-body state at
 *                     world+0x80 + body*0xec + buf*0x58
 *
 *   FUN_8c0cfb88 is the per-frame step: FUN_8c0cfce0 (per body, build a
 *   delta into +0x10 and scale it by 1/(fps>>1) -- the same per-frame
 *   divisor the projectile pool uses), FUN_8c0cfe3c, then FUN_8c0a425c
 *   per world, then FUN_8c0d0096.  FUN_8c0cfbe0 tears both pools down.
 *
 * The call order is fixed and visible in the corpus (DSO_GRENADE.ASB):
 * API[110] create -> [111]/[112]/[115] set the three vec3 properties ->
 * [116]/[117]/[118] (a DIFFERENT, consumer-less table, deliberately not
 * implemented here) -> a loop of [113] adding bounding vertices ->
 * [330] create_object_light -> [114] create the world, binding the
 * definition to the object -> [122] reset.  Later, on detonation:
 * [206] blast twice and [197] alert the nearest enemy.
 *
 * WHAT THIS PORT DOES DIFFERENTLY
 * -------------------------------
 * The BOOKKEEPING is faithful: both pool capacities, the record layout,
 * the capacity check API[113] guards with, the (1,1,1)/(0,0,0) defaults,
 * the world<->object binding API[121]/[122] match on, and API[123]'s
 * recompute (per-axis sums over the accumulated bounding vertices, three
 * reciprocals written back over the +0x14 triple -- the shape of
 * FUN_8c0c8d3c, which is textbook inverse-inertia-from-a-point-cloud;
 * that reading is NOT claimed as confirmed, only the arithmetic shape is
 * transcribed).
 *
 * (1003) SUPERSEDED BY DEFAULT: rigid_body.c now runs the DC's own
 * solver, read from the SH-4 opcodes -- FUN_8c0a4484 (sub-steps, bisection
 * to 0.005), FUN_8c0a5f8c (forces), FUN_8c0a62fc (integration),
 * FUN_8c0a538a (per-vertex swept segments), FUN_8c0a5b08 (frictionless
 * impulse response), FUN_8c0d0096 (sleep).  See the block above
 * dc_step_world().  HH_RB_PORT=1 brings back the old point integrator
 * described in the rest of this paragraph.  (FUN_8c0d2a70 below is the
 * sound-emitter table, not the solver -- an old misreading.)
 *
 * The DYNAMICS are NOT the DC's.  FUN_8c0d2a70 (431 lines) is the solver
 * and it is paired-single FPU decompile throughout; transcribing it was
 * not attempted, and inventing the missing constants is exactly the
 * failure mode this project has had to retract five times.  What runs
 * here instead is the same integrator the projectile pool already proved
 * against real geometry -- gravity, a swept .ACT segment, reflect,
 * rest contact -- driving the bound object's position.  It is this
 * port's physics, plausible and observable, not a reconstruction.
 * Consequently the two unresolved floats at +0x00/+0x04 and the +0x20/
 * +0x2c vec3s are STORED but not consumed: no honest mapping from them
 * to a dynamics parameter exists yet.
 */

#include <stdint.h>

#define RB_MAX_DEFS   6    /* "Too many rigid body definitions" */
#define RB_MAX_WORLDS 50   /* "Too many simulation worlds"      */

typedef struct {
    int    used;
    float  f0, f1;         /* +0x00 / +0x04, roles unresolved */
    int    vert_count;     /* +0x08 */
    int    vert_cap;       /* +0x0c */
    float (*verts)[3];     /* +0x10 */
    float  prop_14[3];     /* +0x14, (1,1,1) at creation */
    float  prop_20[3];     /* +0x20, (0,0,0) at creation */
    float  prop_2c[3];     /* +0x2c, (0,0,0) at creation */
    /* (1003) +0x38..+0x48, FUN_8c0c8bf8's defaults 0.04/0.02/0.0001/-0.3/
     * -0.34; API[116] (+0x38 linear, +0x3c angular damping), API[117]
     * (+0x40 quadratic drag), API[118] (+0x44/+0x48 rest-attitude window,
     * FUN_8c0d0096).  All five write THIS table (0x8c270b5c, FUN_8c0c9000/
     * 9040/9070) -- the old note "a different, consumer-less table" was
     * wrong: the solver reads them through body+0x334 = definition. */
    float  k_lin, k_ang, k_quad, k_up, k_side;
    int    arg4;           /* +0x4c */
} RigidBodyDef;

typedef struct {
    int   used;
    int   lead;            /* +0x00 -- API[122] zeroes this */
    int   def;             /* definition index, or -1 */
    int   object_slot;     /* the object this world is bound to, or -1 */
    float vel[3];
    uint8_t resting;
    uint8_t traced;      /* HH_RB_TRACE: first-step line printed */
    uint8_t fell;        /* logged once: dropped 3000 below where it woke */
    float   wake_y;
    /* body+0x78 (636).  0 from the pool allocation, 1 once FUN_8c0a4168
     * queues the first impulse, never cleared.  FUN_8c0a5f8c integrates
     * only awake bodies, and FUN_8c0a425c copies the OBJECT's position
     * into a sleeping body instead of the other way round -- so a prop
     * that has a world but was never pushed just sits where its script
     * put it, whether or not there is a floor under it.  (S22_GS's eight
     * cans stand where the .ACT has no polygon at all.) */
    uint8_t awake;
    /* (791) body+0x48 / +0x3c: the object's transform at creation --
     * FUN_8c0a3d48 copies obj+8 into body+0x48 (0x8c0a3f8e), and API[121]
     * (FUN_8c0a6b04) copies it back.  Kept as position + Euler here, the
     * form this port's objects carry. */
    float spawn_pos[3], spawn_rot[3];
    uint8_t has_spawn;
    /* (1003) the DC solver's body (FUN_8c0a4484 and its helpers), used
     * unless HH_RB_PORT=1.  Simulation units: 1 = 100 world units; the
     * column convention world = R * local, as obj_local_to_world(). */
    uint8_t dc_init;
    float x[3], R[9], v[3], L[3], Iw[9], w[3];
    float imp[10][4];  int n_imp;   /* body+0x80, +0x1c0: (dir, strength) */
    float tor[10][4];  int n_tor;   /* body+0x120, +0x1c4 */
} SimWorld;

/* API[110] -- returns a definition handle (index), or -1 when the pool
 * is full.  The DC asserts and carries on; this returns -1 so the script
 * gets a value it can test. */
int  rb_def_create(float f0, float f1, int vertex_capacity, int arg4);

/* API[111] / [112] / [115] -- the three vec3 property setters. */
void rb_def_set_prop14(int def, float x, float y, float z);
void rb_def_set_prop20(int def, float x, float y, float z);
void rb_def_set_prop2c(int def, float x, float y, float z);

/* API[113] -- append one bounding vertex; silently ignored past the
 * capacity, which is what the DC's assertion path amounts to. */
void rb_def_add_vertex(int def, float x, float y, float z);

/* API[123] -- recompute the +0x14 triple from the accumulated vertices. */
void rb_def_finalize(int def);

/* API[114] -- bind a definition to an object.  Returns a world index, or
 * -1.  `object_slot` is this port's object index; the DC stores a handle
 * whose +0x38 the lookup matches on. */
int  rb_world_create(int def, int object_slot);

/* API[121] / [122] -- find the world bound to an object (FUN_8c0cfc8c). */
int  rb_world_for_object(int object_slot);
void rb_world_reset_for_object(int object_slot);   /* zeroes `lead` */
void rb_world_notify_owner(int object_slot);

/* (1003) API[116] / [117] / [118] -- FUN_8c0c9000 / 9040 / 9070. */
void rb_def_set_damping(int def, float lin, float ang);
void rb_def_set_quad_drag(int def, float q);
void rb_def_set_rest_window(int def, float up, float side);

/* (1003) FUN_8c0a41f4 -- queue a torque (axis, strength) on the body
 * bound to an object; the DC throw FUN_8c07734c gives a grenade
 * normalize(1,1,1) x 30.  Returns 1 when the object has a world. */
int  rb_world_spin(int object_slot, const float axis[3], float strength);

/* FUN_8c0a4168 -- queue an impulse on the body bound to an object, which
 * also wakes it.  Returns 1 when the object has a world.  The DC's queue
 * entry is a force folded into the next step's acceleration; here it is
 * added to the velocity directly, which is the same thing over one step
 * up to the (untranscribed) mass scaling. */
int  rb_world_impulse(int object_slot, const float v[3]);

/* (942) world+0x00 for the world bound to an object (the grenade pool's
 * throw sets 1, its cleanup 0).  Setting it also clears the velocity and
 * the resting flag.  Returns 1 when the object has a world. */
int  rb_world_set_lead(int object_slot, int lead);

/* (1003) 1 = the DC solver steps the worlds (default), 0 = HH_RB_PORT=1. */
int  rb_solver_is_dc(void);

/* FUN_8c0cfb88 -- one step for every live world. */
void rb_step_all(float dt);

/* FUN_8c0cfbe0 -- tear both pools down (level teardown). */
void rb_reset_all(void);

int                 rb_world_count(void);
const SimWorld     *rb_world_get(int i);
const RigidBodyDef *rb_def_get(int i);

#endif /* HH_RIGID_BODY_H */

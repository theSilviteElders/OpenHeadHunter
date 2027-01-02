#ifndef HH_PROJECTILE_H
#define HH_PROJECTILE_H

/* The 30-slot projectile pool -- the DC's general projectile physics
 * simulator, and this port's first object-vs-object collision.
 *
 * GROUND TRUTH
 * ------------
 * The DC keeps a fixed array of 30 records, stride 0x38, based at
 * 0x8c2ce9b4.  Every function that touches it was read for this port:
 *
 *   FUN_8c0d7a34  reset every slot (level teardown)
 *   FUN_8c0d80c8  spawn -- called from FUN_8c1000c8, the confirmed
 *                 per-shot weapon-fire executor (memory
 *                 project_weapon_use), among 6 other callers
 *   FUN_8c0d9380  the per-frame integrator: for each live slot, step the
 *                 position, sweep the segment against the primary .ACT
 *                 tree via FUN_8c0470da (the "next hit" query, mask 3),
 *                 resolve or ricochet, repeat until the step is consumed
 *   FUN_8c0d8410  hit resolution: player damage (FUN_8c10e8b6), enemy
 *                 notify, foley, decal
 *   FUN_8c0d8d98  the special-surface branch, taken when the hit leaf's
 *                 surface_mask has bit 0x1000 set -- a 4-way material
 *                 switch, each branch calling FUN_8c06ffbc (API[206]'s
 *                 confirmed blast-damage bitmask dispatcher) with a
 *                 different mask
 *   FUN_8c0d97b6  per-frame per-type dispatch (motion type at
 *                 descriptor+4, values 1..4)
 *   FUN_8c0d7c1a  "is a live projectile near the PLAYER" proximity scan
 *   FUN_8c0d7abc  the same scan for every ENEMY (stride 0x4d3c)
 *   FUN_8c0d82ee  per-weapon-type effect-resource lookup
 *
 * Record layout, confirmed by cross-reading all nine (each function
 * reaches the same field through a different base):
 *
 *   +0x00  float[3]  current position
 *   +0x0c  float[3]  previous position (the swept segment is prev->cur)
 *   +0x18  float[3]  velocity
 *   +0x24  ptr       (1099) the SHOOTER's enemy record (r6 at spawn,
 *                    G_8c14b0bc + 0x4d3c * index), 0 for the hero, fake
 *                    soldiers and traps -- not an "armed" flag.  Enemies
 *                    react only to shots with 0 (FUN_8c0d7abc), the hero's
 *                    whiz only to shots with non-zero (FUN_8c0d7c1a), and a
 *                    hit on an enemy takes the no-damage path for non-zero
 *                    (0x8c0d861e).  The port's field `armed` is not this:
 *                    the shooter is owner_slot.
 *   +0x28  (pair)    copied from descriptor+0x18 at spawn
 *   +0x2c  ptr       descriptor: +1 trail flag, +2/+3 state, +4 motion
 *                    type, +0x14 speed, +0x18 the pair above
 *   +0x30  ptr       owning entity (cleared on reset, sub-objects walked)
 *   +0x34  u8        active
 *   +0x35  u8        trail id + 1 (0 = none)
 *   +0x36  u8        noise-alert already raised
 *   +0x37  u8        stopped
 *
 * WHAT THIS PORT DOES DIFFERENTLY, and why
 * ----------------------------------------
 * 1. Velocity is in units per SECOND here, integrated against a real dt.
 *    The DC stores units per FRAME: spawn divides the descriptor's speed
 *    by (fps >> 1), where fps is 60 or 50 read from DAT_8c149f5c, i.e.
 *    the pool is tied to the display rate.  Reproducing that would make
 *    projectile speed depend on this port's uncapped frame rate.
 * 2. The exact spawn arithmetic was NOT transcribed.  FUN_8c0d80c8's
 *    decompile is dominated by SH-4 paired-single FPU artefacts
 *    (CONCAT44/in_FPSCR_SZ noise -- the failure mode memory
 *    project_sh4_rom_ground_truth describes), so the two RNG calls and
 *    the direction rotation are reproduced in SHAPE (two independent
 *    random spread angles, r*2-1 about the aim direction) but not in
 *    constants.  The spread angle is this port's number, not a finding.
 * 3. Object hits are found HERE.  On the DC they come out of the query
 *    dispatcher itself: FUN_8c0470da arbitrates between geometry sources
 *    by distance and writes the struck object into the hit record's
 *    +0x20 field.  This port's act_query_segment has no object field and
 *    no query mask (see act_loader.h's own divergence list), so the
 *    swept segment is tested against every live object's bounding sphere
 *    separately and the nearer of the two hits wins.  Same result, one
 *    layer lower.
 * 4. Script notification is not wired.  FUN_8c0d8410 notifies the struck
 *    enemy and FUN_8c0d8d98 raises a blast; both need the level's script
 *    manager, which is a static in game_main.c -- a file this pass does
 *    not modify.  projectile_set_hit_callback() is the handover point,
 *    the same shape asb_level.h uses for its own unwired half.
 */

#include <stdint.h>

/* 0x1e on the DC, the loop bound in all four functions that walk the pool. */
#define PROJ_MAX 30

/* Motion type, from the descriptor's +4 byte.  FUN_8c0d97b6 dispatches
 * 1..4; only type 2 gets its own per-step routine (FUN_8c0d9044, which
 * steers toward the record's +0x30 entity -- a guided/homing step).  The
 * other three share the straight-line path. */
typedef enum {
    PROJ_MOTION_STRAIGHT = 1,
    PROJ_MOTION_GUIDED   = 2,  /* FUN_8c0d9044; not reproduced, see .c */
    PROJ_MOTION_TYPE3    = 3,
    PROJ_MOTION_TYPE4    = 4
} ProjMotion;

typedef struct {
    float pos[3];
    float prev[3];
    float vel[3];       /* units/second -- see divergence 1 above */
    float gravity;      /* units/s^2, 0 for a flat-flying bullet */
    float radius;       /* projectile's own radius for the sphere test */
    float damage;
    float life;         /* seconds remaining; <= 0 retires the slot */
    int   armed;        /* +0x24 */
    int   motion;       /* descriptor+4 */
    int   owner_slot;   /* object index that fired it; never hit by it */
    uint8_t active;     /* +0x34 */
    uint8_t stopped;    /* +0x37 */
    uint8_t noise_done; /* +0x36 */
    uint8_t bounces;    /* ricochets so far, capped (see PROJ_MAX_BOUNCES) */
    uint8_t kind;       /* (946) byte 3 of the weapon descriptor at +0x2c:
                         * 2 = stun (the NeuroStunner row) */
    int   target_obj;   /* (966) rec+0x30 -> FUN_8c11cee4: the steered-at object, -1 none */
    float target_h;     /* (966) the target record's +0x14, added to its y */
    float blast_inner, blast_outer;   /* (966) weapon row +0x1c/+0x20: > 0 = explodes */
    float speed_tick;   /* (966) desc+0x14*100/(fps>>1): units per 30-Hz tick */
    float steer_acc;    /* (966) tick accumulator */
    int   trail;        /* (1317) +0x35: tracer index + 1, 0 = none */
    uint8_t heavy;      /* (1755) descriptor byte +2: Spas and launcher, FUN_8c05b28c's pellet branch */
    uint8_t trail_on;   /* (1317) the shot carries a tracer (descriptor byte +1) */
} Projectile;

/* What a projectile ran into.  PROJ_HIT_NONE means it retired on its
 * lifetime instead. */
typedef enum {
    PROJ_HIT_NONE = 0,
    PROJ_HIT_WORLD,        /* .ACT geometry, ordinary surface */
    PROJ_HIT_WORLD_SPECIAL,/* .ACT geometry, surface_mask & 0x1000 */
    PROJ_HIT_OBJECT        /* an object's bounding sphere */
} ProjHitKind;

typedef struct {
    ProjHitKind kind;
    float point[3];
    float normal[3];
    int   object_slot;     /* PROJ_HIT_OBJECT only, else -1 */
    unsigned material;     /* world hits; (1100) objects: the struck hull's */
    unsigned surface_mask; /* world hits; (1100) objects: hull flags, 0 = none */
} ProjHit;

/* Installed by whoever owns the level's script manager; see divergence 4.
 * `slot` indexes the pool, `p` is the record as it stood at impact. */
typedef void (*ProjHitFn)(int slot, const Projectile *p, const ProjHit *hit);
void projectile_set_hit_callback(ProjHitFn fn);

/* FUN_8c0d7a34 -- clears all 30 slots. Called on level teardown. */
void projectile_reset_all(void);

/* FUN_8c0d80c8.  `dir` need not be normalised. `spread_rad` is the
 * half-angle of the random cone (0 = perfectly accurate).  Returns the
 * slot index, or -1 when all 30 are busy -- the DC's own behaviour:
 * FUN_8c0d80c8's search loop simply falls through and spawns nothing. */
int projectile_spawn(const float origin[3], const float dir[3],
                     int motion, float speed, float damage,
                     float gravity, float life, int armed, float spread_rad,
                     int owner_slot);

/* ------------------------------------------------------------------ */
/* THE DESCRIPTOR TABLE -- 0x8C14B288 (todo.md 519)                     */
/*                                                                      */
/* Divergence 2 above says the spawn arithmetic "was NOT transcribed".  */
/* The part that matters IS transcribable, because it is integer-ish    */
/* and short. From the DISASSEMBLY of FUN_8c0d80c8 (0x8c0d8214..8280),  */
/* not from the decompile:                                              */
/*                                                                      */
/*     len = |dir|;                                                     */
/*     if (len > 0)                                                     */
/*         vel = dir * (desc[+0x14] * 100.0) / (len * (fps >> 1));      */
/*     if (desc[+1]) rec[+0x35] = FUN_8c0f17d4(rec, rec+0x18) + 1;      */
/*     rec[+0x28] = desc[+0x18];                                        */
/*     rec[+0x36] = 0;                                                  */
/*     rec[+0x2c] = desc;                                               */
/*                                                                      */
/* So the descriptor supplies exactly THREE things at spawn: the speed  */
/* (times a fixed **100.0**, the constant at 0x8c0d82a0), the trail     */
/* flag, and the +0x18 float. Gravity and lifetime are NOT in it.      */
/* (1081) CORRECTED: the DAMAGE is -- spawn keeps the row pointer at    */
/* record +0x2c (0x8c0d827a) and the hit hands +0x2c->+0x08 to the hero */
/* damage FUN_8c10e8b6 (0x8c0d8576/0x8c0d85c0): 10 / 5 / 5.  The rows   */
/* are class 0's weapon rows (ai+0x22c = 0x8c14b288 at 0x8c065e98, row  */
/* = weapon - 1): 0 Wp_Gun, 1 Wp_Spas (per pellet, ten of them), 2 Mp5. */
/*                                                                      */
/* Because the DC stores units per FRAME and divides by (fps >> 1) = 30,*/
/* while this port integrates against a real dt in units per SECOND,    */
/* the two cancel: **port speed = desc.speed * 100**.                   */
/*                                                                      */
/* The table has THREE entries; entry 3 onward reads as NaN and pointer */
/* bytes. The address-gap trick that sized the searchlight pool does    */
/* not work here -- 0x8c14b2b0 and 0x8c14b2cc are referenced elsewhere  */
/* but lie INSIDE record 0, because other code addresses single fields. */
/* The boundary had to come from the data.                              */
/*                                                                      */
/* Known consumer: API[586]/FUN_8c07053c stores &table[idx] into a fake */
/* soldier's +0x5c, and the shipped script passes idx = 2.              */
/* ------------------------------------------------------------------ */
typedef struct {
    unsigned char trail;    /* +0x01 -- non-zero: attach a trail */
    unsigned char motion;   /* +0x04 -- 0 in all three shipped rows */
    float speed;            /* +0x14 -- multiplied by 100 at spawn */
    float pair;             /* +0x18 -- copied to record +0x28 */
    float damage;           /* +0x08 -- (1081) the HIT's damage, see below */
} ProjDescriptor;

#define PROJ_DESC_COUNT 3
#define PROJ_DESC_SPEED_SCALE 100.0f    /* 0x8c0d82a0 */

const ProjDescriptor *projectile_descriptor(int idx);
/* (1674) setzt +0x08 einer Zeile, gibt den alten Wert zurueck */
float projectile_descriptor_set_damage(int idx, float dmg);

/* FUN_8c0d80c8 with a descriptor index instead of unrolled physics.
 * `damage` and `life` stay the caller's: they are not in the descriptor.
 * Returns the slot, or -1. */
/* (1317) switch the tracer of a live slot on or off (descriptor byte +1;
 * the hero's rows say it themselves, 0x8c15225c byte +1). */
void projectile_set_trail(int slot, int on);

int projectile_spawn_desc(const float origin[3], const float dir[3],
                          int desc_idx, float damage, float life,
                          int armed, float spread_rad, int owner_slot);

/* FUN_8c0d9380 -- one integration step for every live slot. */
void projectile_update_all(float dt);

/* Same, self-timed against CLOCK_MONOTONIC.  Exists because the only
 * per-frame hook this pass can wire into (asb_manager_execute_all) is
 * handed no dt; the first call after a reset steps by 1/60. */
void projectile_tick(void);

/* The dt projectile_tick() last measured -- shared with any other
 * system stepped from the same per-frame hook. */
float             projectile_last_dt(void);

int               projectile_active_count(void);
const Projectile *projectile_get(int slot);

/* FUN_8c0d7c1a / FUN_8c0d7abc -- is a live, armed projectile within
 * `radius` of `pos`, measured against the swept segment rather than the
 * current point (both DC functions use the closest point on prev->cur).
 * Returns the number found, capped at `max_hits` (the DC caps at 3). */
int projectile_danger_near(const float pos[3], float radius, int max_hits);
/* (1100) FUN_8c0d7abc as the ROM has it: any moving non-stun shot without
 * an enemy shooter, projection inside its segment, closer than radius. */
int projectile_fired_at_near(const float pos[3], float radius);
/* (945) FUN_8c0d7abc for one enemy, restricted to projectiles of `owner`. */
int projectile_whiz_near(const float pos[3], float radius, int owner);
/* (946) rec+0x2c's descriptor byte 3 for a spawned slot (0 by default). */
void projectile_set_kind(int slot, int kind);
void projectile_set_heavy(int slot, int heavy);   /* (1755) descriptor byte +2 */
/* (946) FUN_8c05b558's port: called instead of asb_enemy_hit for a kind-2
 * shot; returns 1 when the object is an enemy. */
typedef int (*ProjStunFn)(int obj_slot, const float vel[3]);
void projectile_set_stun_callback(ProjStunFn fn);

/* (966) The missile.  FUN_8c0d9044 (motion type 2) steers once per 30-Hz
 * tick toward the target: E = dir_to_target - dir, E.x/E.z clamped to
 * +-0.03, dir += E, |v| = speed per tick; vy -> 0.25 of the way to
 * clamp(0.1 * dy, +-20).  FUN_8c0d9380 0x8c0d9524: a surface with the Shot
 * category (0x1000) and a weapon row with a blast radius goes to
 * FUN_8c0d8d98 -- the blast FUN_8c06ffbc(owner, point, 7, inner,
 * inner + outer, damage) -- instead of the bullet path. */
void projectile_set_guided(int slot, int target_obj, float target_h);
void projectile_set_blast(int slot, float inner, float outer);
typedef void (*ProjBlastFn)(int owner_slot, const float pos[3], float inner, float radius, float damage, int mask);
void projectile_set_blast_callback(ProjBlastFn fn);

struct GameObject;
int projectile_object_on_segment(const float a[3], const float b[3], float *t);   /* (1748) handle or -1 */
int projectile_prop_on_segment(const float a[3], const float b[3], unsigned mask, float *t_out, float n_out[3], unsigned *word);   /* (2092) */
int projectile_object_on_segment_but(const float a[3], const float b[3], int but, float *t);   /* (2082) the same without one object */
/* (1826) FUN_8c1166ac: the first moving object whose COLS hulls (flags & mask)
 * the segment meets, in list order, but for two excluded slots; -1 = none.
 * Figures through their bones, props through their nodes. */
int projectile_body_on_segment(const float a[3], const float b[3], unsigned mask, int skip1, int skip2);
int projectile_hull_on_segment(const float a[3], const float b[3], unsigned mask, const struct GameObject *self, float *t_out);   /* (1785) */

#endif /* HH_PROJECTILE_H */

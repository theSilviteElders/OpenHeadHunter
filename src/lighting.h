/* lighting.h -- the Dreamcast ROM's per-vertex lighting model, ported.
 *
 * Ground truth chain (todo.md (69)-(77), memory project_aob_lighting):
 *
 *   object world position
 *     -> FUN_8c012024   BSP descent over the .ASW `BSPT` tree
 *     -> leaf           -> a 36-byte `BSPG` cell record
 *     -> obj+0x1ac      the cell pointer
 *     -> cell+0x18/+0x1c  the cell's static lights (count bounded at 32)
 *     -> FUN_8c0c7216   gather: attenuate, drop non-positive, cap at 4
 *     -> FUN_8c0c6b28   per-light attenuation, returns a scalar AND a scaled dir
 *     -> FUN_8c01047c   one ftrv: d[k] = dot(N, L[k]) + I[k], factor = max(d, floor)
 *
 * What is ported here and what is not:
 *
 *  - PORTED, ROM-exact: the attenuation kernel's four light types and its three
 *    radii, the `scalar > 0` filter, the four-light cap, and the `max` reduction
 *    (the engine takes the MAXIMUM over lights, never a sum -- see (72)).
 *
 *  - NOT ported: the cell association itself. The port has no BSPT/BSPG runtime,
 *    so every light in `g_asw_lights` is a candidate for every vertex. That is a
 *    superset of what the ROM would consider, and it is safe *because* of the
 *    filter above: a light whose attenuation has reached zero contributes
 *    nothing and never occupies one of the four slots. It costs speed, not
 *    correctness -- with one exception, that two cells the ROM would keep apart
 *    can now compete for the same four slots.
 *
 *  - NOT ported: the two colour triples. The gather scales BOTH `rec+0x20`
 *    (colour A) and `rec+0x2c` (colour B) by the occlusion factor into two
 *    separate output arrays (todo.md (77)), but the ftrv kernel takes only
 *    directions and scalars -- where those two arrays are consumed is untraced.
 *    Here colour A is used as a straight tint, which is the conventional
 *    reading and visibly right, but it is NOT ground truth.
 *
 *  - PORTED since (1957): the occlusion query (`fr15`), avt_occlusion().
 *  - NOT ported: the light cross-fade of FUN_8c0c7054.
 */
#ifndef HH_LIGHTING_H
#define HH_LIGHTING_H

#include <stdint.h>

/* Lighting master switch. Off leaves every vertex colour untouched, which is
 * the pre-(77) behaviour. Toggled at runtime; see game_main.c. */
extern int g_lighting_enabled;

/* The model's three shading constants, straight out of one 16-byte OBLI record
 * (todo.md (79)). Fields are in record order; `+0x00` is omitted because it is
 * 0.0 in all 2806 corpus records and the ROM never reads it. */
typedef struct {
    float diffuse;    /* OBLI +0x04 -- scales the light directions  (fr15) */
    float intensity;  /* OBLI +0x08 -- scales the light scalars     (fr14) */
    float floor;      /* OBLI +0x0c -- the value `max` bottoms out at (fr13) */
} HhShadeConst;

/* The corpus modes, for geometry that carries no OBLI record of its own.
 * Diffuse 1.0 (37%), intensity 0.5 (84%), floor 0.5 (61%) over all 2806
 * records in the 650 .AOB files that have the tag. */
extern const HhShadeConst HH_SHADE_DEFAULT;

/* Apply the ROM's lighting model to one vertex colour.
 *
 * `argb` is the vertex's own colour (from SIND's argb index or the surface
 * fallback), `wp` its world position, `wn` its world-space normal, and `sc`
 * the model's own shading constants -- pass &HH_SHADE_DEFAULT when the
 * geometry has no OBLI table. Returns the lit colour; alpha passes through.
 *
 * A zero-length normal (an object with no NVER block) returns `argb` unchanged
 * rather than inventing a facing -- the ROM has real normals for everything it
 * lights this way, and guessing one here would tint geometry by distance alone. */
uint32_t hh_light_vertex(uint32_t argb, const float wp[3], const float wn[3],
                         const HhShadeConst *sc);

/* Resolving a vertex's own OBLI record through its LGLI index needs the model
 * type, so hh_shade_const_for_vertex() is declared in aob_loader.h instead --
 * AOBModel is an anonymous typedef and cannot be forward-declared here. */

/* True when the level actually has lights to apply. Callers use this to skip
 * the per-vertex work entirely on unlit content (the AHF browser scene). */
int hh_lighting_active(void);

/* (654) Scope the candidate lights to the object about to be drawn --
 * its world bounding sphere (cx, cy, cz, r).  Lights that cannot reach
 * the sphere are skipped by hh_light_vertex() until hh_light_end_object();
 * the result is pixel-identical (see lighting.c) and, in S22_GS, five
 * times fewer attenuation kernels. */
void hh_light_begin_object(const float bounds[4]);
/* (1191) after hh_light_begin_object: evaluate every light once at this
 * point (the object's origin, as FUN_8c0c7216 does). */
void hh_light_set_origin(const float origin[3]);
/* (1994) offer only the lights of the room cell at p (obj+0x1ac), after
 * hh_light_begin_object. p = the object's origin in the world. */
void hh_light_set_cell(const float p[3]);
/* (1996) the model now being drawn is bound to this sun instead of a level
 * sun; call after hh_light_begin_model, it lasts until the next one. */
void hh_light_bind_own_sun(const float dir[3], const float colour[3]);
void hh_light_end_object(void);
void hh_light_print_active(const float at[3]);   /* HH_LIGHT_ORIGIN_TRACE */
void hh_light_candidate_stats(long *objects, long *offered, long *total);

/* ------------------------------------------------------------------ */
/* Per-object SUN intensity -- API[24]                                  */
/* ------------------------------------------------------------------ */
/* Ground truth (FUN_8c0c7216 @ 0x8c0c74e2 in the gather above): when a
 * candidate light's type byte is 3 -- SUN, the same value this port calls
 * ASW_LIGHT_SUN -- the scalar written into the four-light array is NOT the
 * attenuation result.  It is `obj+0x1c8`, the float API[24] stores on the
 * object (optionally multiplied by an occlusion query when _DAT_8c296130
 * is set, which this port does not have).  All 308 corpus call sites of
 * API[24] pass a light named Sunlight/SunLight/Sunlight_tunnel/
 * Sunlight01/Sunlight_inside, and every one of those is a SUN record.
 *
 * Note the scope: the override applies to EVERY sun light the gather
 * considers, not only to the record the object is bound to.  The binding
 * itself (obj+0x1b0) selects which record the cross-fade FUN_8c0c7054
 * works on, and that function is not ported.
 *
 * The binding is keyed by the object's AOBModel pointer rather than by an
 * object handle, because that is what the render paths have in scope --
 * and each GameObject owns its own malloc'd copy of the model, so the
 * pointer is unique per object.  `const void *` rather than `AOBModel *`
 * for the reason given above: AOBModel is an anonymous typedef.
 *
 * hh_light_begin_model() is what makes a binding take effect for the
 * vertices that follow; a render path that never calls it is simply
 * unaffected, which is why adding this did not require touching every
 * caller of hh_light_vertex(). */
/* Returns 1 when the binding is new or its intensity changed, 0 when the
 * call repeated what was already bound -- (639) the ambience-zone handlers
 * bind every frame (FUN_8c04ec14 fires 0x1a each frame an enemy stands in
 * a zone), so callers use this to log only real changes. */
int  hh_light_bind_sun(const void *model_key, float intensity);
void hh_light_unbind_sun(const void *model_key);
/* (780) API[25] = FUN_8c0c6a78 + the per-frame FUN_8c0c7054: cross-fade
 * the model's SUN intensity from its current value to `target` -- w from 0
 * by 0.1 per 1/30 s, intensity = w*target + (1-w)*from.  `light` is the
 * named-light record (index into the level's LGTS table): a fade to the
 * record already bound does nothing, as FUN_8c0c6a78 checks obj+0x1b0.
 * API[24]'s hh_light_bind_sun() snaps (w = 1) and ends a running fade;
 * hh_light_note_sun_light() records its record.  Returns 1 when a fade
 * started.  The DC also cross-fades the light's colour/direction fields
 * (obj+0x9c.. -> obj+0x118..); this port lights with the level's own
 * light parameters and has no per-object copy of them to fade. */
int   hh_light_blend_sun(const void *model_key, float target, int light);
void  hh_light_note_sun_light(const void *model_key, int light);
float hh_light_sun_intensity(const void *model_key);
/* (869) Die Richtung des gebundenen Lichts (`obj+0x1b0` -> Satz +4), die
 * `FUN_8c0c7054` nach `obj+0xfc` blendet und `FUN_8c03f60c` dem Helden und
 * dem Motorrad als Wurfrichtung des Schattens gibt. 0, wenn das Modell an
 * kein Licht mit Richtung gebunden ist. Ohne die Richtungsblende des DC
 * (Slerp ueber 10 Takte): die Zielrichtung, sofort. */
int   hh_light_bound_dir(const void *model_key, float out[3]);
void hh_light_bindings_reset(void);

/* (1168) The DC's SUN scalar for an object without an API[24] binding is
 * its own obj+0x1c8, and that is 1.0 for every placed object (Flycast, Stern
 * Mansion: Jack and all 27 objects bound to the SunLight record) -- not the
 * light's own intensity, which the port used (0.5 there). The inline world
 * models read 0, but they do not go through this gather at all (their colour
 * is the level's COLA bank). HH_SUN_OBJ_OLD=1 = the old port rule;
 * HH_SUN_FORCE=<s> = every SUN scalar forced, a probe for what this model
 * lights at all. */

/* Select whose binding the following hh_light_vertex() calls use.  NULL,
 * or a key with no binding, restores the light's own attenuation. */
void hh_light_begin_model(const void *model_key);

extern float hh_light_last_best;   /* (1189) the last vertex's intensity, pre-saturation (probe) */
#endif /* HH_LIGHTING_H */

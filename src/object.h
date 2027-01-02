#ifndef HH_OBJECT_H
#define HH_OBJECT_H

#include <stdint.h>
#include <math.h>
#include "aob_loader.h"
#include "aoa_loader.h"

/* (605) 4096 war zu klein, und zwar messbar: drei Level sprengen die
 * Grenze schon beim Laden ihres `.ASW`.
 *
 *     FACTORYAREA_NIGHT  7743 OBJS-Marken
 *     RACE               6944
 *     FACTORYAREA        6903
 *     BEACHAREA          3568   <- passte, deshalb fiel es nie auf
 *     alle uebrigen      <= 485
 *
 * Was danach kam, scheiterte still: in FACTORYAREA meldete die
 * DYNO-Schleife `42 record(s), 0 spawned, 42 unresolved` -- und
 * "unresolved" las sich wie ein fehlendes Modell, obwohl die Modelle da
 * waren und nur kein Platz mehr. Die eigentliche Meldung stand daneben und
 * hiess `[obj] max objects reached (4096)`.
 *
 * 8192 deckt den groessten gemessenen Fall mit Luft nach oben; die
 * Verwaltung waechst dabei nur um das Zeigerfeld (8 KB auf 64-Bit), die
 * Objekte selbst liegen ohnehin einzeln im Speicher. */
#define MAX_OBJECTS 8192

// Bit flags for object flags field
#define OBJ_FLAG_ACTIVE           (1u << 0)
#define OBJ_FLAG_VISIBLE          (1u << 1)
#define OBJ_FLAG_STATIC           (1u << 2)
#define OBJ_FLAG_NO_SHADOW        (1u << 3)
#define OBJ_FLAG_BILLBOARD        (1u << 4)  /* rotate to face camera each frame */
#define OBJ_FLAG_USE_WORLD_MATRIX (1u << 5)  /* use world_matrix (3×4 row-major) instead of pos/rot/scale */
/* (1196) pos is the DC object origin = the figure's ROOT (hip), as for AGD DYNO
 * placements: the root node's own translation is not added. The DC hangs the
 * root at the origin for every object ((1129); Flycast: Jack's obj+8 y 639.68 =
 * port feet 541.7 + root 98). The port's hero/enemies keep pos at the feet and
 * need the root height, so this is opt-in per object. */
#define OBJ_FLAG_ORIGIN_IS_ROOT   (1u << 6)

// Object draw types (matches Ghidra SubObject field at +1)
typedef enum {
    OBJ_DRAW_OPAQUE = 0,
    OBJ_DRAW_TRANSPARENT = 1,
    OBJ_DRAW_ADDITIVE = 2,
    OBJ_DRAW_PUNCHTHROUGH = 3,
    OBJ_DRAW_INVISIBLE = 4,
} ObjDrawType;

// Mesh descriptor — references a sub-range within a loaded AOB
typedef struct {
    int vertex_start;
    int vertex_count;
    int index_start;
    int index_count;
    char texture_name[64];
    uint32_t vram_handle;
    float u_scale, v_scale;
} ObjMesh;

typedef struct GameObject {
    uint32_t flags;                  // active, visible, static, etc.
    ObjDrawType draw_type;
    uint8_t shadow_flag;
    uint8_t pad;

    /* render_mode is this port's OWN visibility gate: ==2 means "skip update
     * and render". object.c checks it in seven places and asb_api.c reuses it
     * for room activation. Nothing on the DC corresponds to it.
     *
     * CORRECTED 2026-07-31 — it used to be documented as DC obj+0x1e5 with
     * "==2 means dead/hidden". Both halves were wrong, and the second one
     * made API[34] hide 57 script call sites' objects. obj+0x1e5 is a
     * **draw-path selector**, not a visibility flag: FUN_8c0cd668 branches on
     * it and *all four* values render, differing only in where the transform
     * comes from and which per-instance draw routine runs —
     *
     *   0  transform from the shared global at _DAT_8c270e54+0x14,  FUN_8c0cd9de
     *   1  no transform load at all,                                FUN_8c0cdbd4
     *   2  the object's own matrix at +0x174, plus a one-shot latch
     *      (+0x1e4) that starts the clip selected by +0x1e7/+0x1d8, FUN_8c0cda90
     *   3  same own-matrix path as 2 but without the one-shot,      FUN_8c0cda90
     *
     * dc_draw_mode below is the faithful mirror of that field. It is
     * deliberately separate from render_mode so that a script writing it
     * cannot make anything disappear.
     *
     * state is DC obj+0x1e8, and it is not a "dead" flag either: FUN_8c0f2ff4
     * uses it as an **index** into a 0xa4-stride per-object-type record table
     * (`*(obj+0x1e8) * 0xa4 + base`, fed to FUN_8c0cace2). Stored and returned
     * faithfully; this port does not interpret it. The recurring script pair
     * is (state=5, dc_draw_mode=2) — API[33] pushes 5 at all 28 call sites,
     * API[84] pushes 2 at all 18, and FUN_8c0208ee forces exactly that pair
     * for a non-base outfit variant. */
    uint8_t render_mode;
    uint8_t state;
    uint8_t dc_draw_mode;

    /* Welcher OBJEKTTYP dieses Objekt erzeugt hat -- der Griff aus API[49]
     * bzw. API[105], 0 = keiner.
     *
     * Auf der DC kennt jedes Objekt seinen Typdatensatz; ohne diese
     * Rueckverweisung laesst sich alles, was PRO TYP abgelegt ist, nicht auf
     * die Instanzen anwenden. Der erste Verbraucher ist der Bodenschatten aus
     * `object_type.h` (`API[152]` legt ihn beim Typ ab, gezeichnet werden
     * muss er bei jeder Instanz). Gesetzt wird das Feld dort, wo der Griff
     * ohnehin vorliegt: `api_173`s Gegner-Spawn und `agd_loader.c`s
     * DYNO-Schleife. */
    int type_handle;
    /* Aus welchem Indexraum `type_handle` stammt -- OBJTYPE_SPACE_* aus
     * object_type.h. Ohne das trifft ein Gegner mit Namensgriff 2 den
     * Schatten des Fahrzeugtyps 2; gemessen, nicht befuerchtet. */
    int type_space;

    /* Die `ALPA`-Deckkraft eines `.ASW`-Objekts, 0..255, Vorgabe 255.
     *
     * Der DC-Leser `FUN_8c0bade4` hebt sie auf (Fall 9:
     * `fread(rec + 0x03, 1, 1, f)`); `asw_loader.c`s `parse_inline_mesh()`
     * hat sie bis (370) mit `offset += 1` uebersprungen -- bei **6902**
     * Vorkommen in einer einzigen `FACTORYAREA.ASW`. Hier wird sie zunaechst
     * nur GEMESSEN; ob und wie sie das Zeichnen aendert, ist eine eigene
     * Frage (siehe todo (369)). */
    int asw_alpha;

    /* DC obj+0x18c/obj+0x1e0/obj+0x1ea: up to 5 scripts an object can have
     * linked to it (link_script/unlink_last_script), each an index into
     * the level's asb_manager_t script pool (g_asb_manager, matching the
     * "script slot" convention already used by API[162]/fire_event).
     * state_machine is a generic status byte written 0x35 on link (its
     * other values aren't interpreted by this port). */
    int     linked_scripts[5];
    int     linked_script_count;
    uint8_t state_machine;

    /* DC obj+0x1e7 (outfit_variant, via API[83]/switch_outfit_variant ->
     * FUN_8c0208ee). The DC original also swaps a per-object-TYPE pair of
     * texture/mesh resource arrays here, which this port has no data for
     * (never parsed from the AHF archives) — deliberately not modeled.
     * What *is* ported faithfully is the state/draw-mode coupling: DC saves
     * the "variant 0" +0x1e8/+0x1e5 pair into the (also unmodeled) per-type
     * descriptor and forces state=5/draw_mode=2 for any non-zero variant,
     * restoring on return to variant 0 — saved_state/saved_draw_mode are this
     * port's per-object stand-in for that. That pair is the engine's ordinary
     * "non-base variant" setup, NOT a hide (see the dc_draw_mode note above);
     * it used to be modeled as one and made the object vanish. */
    int     outfit_variant;
    uint8_t saved_state;
    uint8_t saved_draw_mode;

    float pos[3];                    // world position
    float rot[3];                    // euler rotation (radians)
    /* (1327) rot came from a DYNO record (FUN_8c09934a -> FUN_8c09a1a0 with
     * the negated file angles, v x M): the skinned ROOT path (v x M here)
     * must use the transposed rotation -- the non-skinned path (M x v)
     * already is.  Cleared by obj_set_rot().
     * (1330) 2 = set by API[19] (FUN_8c09a69c, angles NOT negated: the DC
     * maps by v x P) -- then the non-skinned path and obj_local_to_world
     * (M x v) take the transpose instead.  0 = the port's own angles,
     * left as they were tuned. */
    uint8_t rot_from_file;
    float scale;                     // uniform scale
    float bounds[4];                 // bounding sphere (cx,cy,cz,radius)

    uint16_t mesh_count;
    uint16_t bone_count;
    uint32_t data_tag;               // for debugging: file tag that spawned this

    void *mesh_table;                // array of ObjMesh
    void *bone_table;                // array of bone transforms

    // Direct AOB model (for simple objects)
    AOBModel *aob_model;
    /* (409) 0 = dieses Objekt besitzt sein Modell und gibt es frei;
     * 1 = es zeigt nur darauf. Die Vorgabe ist bewusst "besitzt", damit
     * jede bestehende Zuweisung ohne Aenderung weiterhin freigegeben wird
     * -- nur der LODO-Verweis aus (408) setzt die 1. `objman_clear()` und
     * `objman_remove()` in object.c pruefen das Bit. */
    int  model_shared;
    char aob_path[128];

    // Animation state
    AoaAnim *anim;                   // loaded AOA animation (or NULL)
    int      anim_clip;              // current clip index within anim
    float    anim_time;              // current animation time (seconds)
    float    anim_rate;              // (1700) playback factor, 0 = 1.0; set per frame by the enemy gait
    int      anim_playing;           // 1 if actively playing
    uint8_t  anim_once;              // (642) play to the last frame and hold it (death clips)
    uint8_t  anim_frozen;            // (772) obj+0x1e2: FUN_8c0f1d84 holds the frame (enemy_freeze.h)
    uint8_t  depth_always;           // (1318) drawn with ISP depth compare ALWAYS (the race arrow)
    uint8_t  alpa0_set, alpa0;       // (964) obj+0x1a4[0]: Laufzeit-ALPA des ersten Unterobjekts (Minenblinken)
    uint8_t  row_ovr[16];            // (1606) obj+0x1a4[i] je Objekt (Fahrzeuglampen)
    uint16_t row_ovr_mask;           // (1606) Bit i = row_ovr[i] gilt
    uint8_t  anim_reverse;           // (959) aiobj+0x128: FUN_8c07eb2c samples frame count-1-f (reset by every clip start)
    uint8_t  hit_off;                // (777) obj+0x1ec->+4 = 0: collider off, shots pass (rat_pool.h)
    char     aoa_path[128];          // path to current animation AOA/AIA

    /* Full 3×4 row-major world transform (set when OBJ_FLAG_USE_WORLD_MATRIX is active).
       Translation at [3], [7], [11]. Overrides pos/rot/scale at render time. */
    float world_matrix[12];

    void *user_data;                 // game-specific data

    char name[64];

    /* Animation crossfade state — set when switching clips with obj_blend_to_clip().
       blend_alpha runs 0→1 over ANIM_BLEND_DURATION seconds, then blend is done. */
    int   blend_prev_clip;
    float blend_prev_time;
    float blend_alpha;              /* 0 = fully old clip, 1 = fully new clip (done) */
    float blend_dur;                /* (1115) seconds for this blend; 0 = ANIM_BLEND_DURATION */

    /* Horizontal-collision state (objman_horizontal_collision_object,
     * object.c) — the last XZ position confirmed clear of wall geometry.
     * phys_last_safe_valid==0 means "not yet initialized" (first frame
     * after spawn, or after a teleport/reset). Per-object so every
     * dynamic object (player + enemies) tracks its own wall-slide state
     * independently. */
    float phys_last_safe_x, phys_last_safe_z;
    int   phys_last_safe_valid;
    int   phys_block_log;            /* (702) how often the wall test spoke -- its log is rate-limited */

    /* Vertical fall velocity (objman_ground_snap_object, object.c) --
     * accumulates while the object is falling further than a "step" below
     * it (a real drop, not stairs), integrated each frame and zeroed on
     * landing. 0 while grounded/stepping. */
    float phys_vel_y;
    uint8_t phys_falling;   /* (1284) the hero's ctx+0xc4: a fall is under way */

    /* Last known line-of-sight-to-player state (objman_check_los_to_player,
     * object.c). 0/1; only used to log on state transitions, not gameplay
     * behavior yet. */
    uint8_t phys_had_los_to_player;
    uint8_t phys_ground_material;    /* (658) the .ACT material of the last ground hit (low nibble) */
} GameObject;

#define ANIM_BLEND_DURATION 0.25f

// Object manager tracks all game objects
typedef struct {
    int count;
    GameObject *slots[MAX_OBJECTS];  // pointers to allocated objects
} ObjectManager;

// --- Object manager API ---
void      objman_init(ObjectManager *mgr);
void      objman_clear(ObjectManager *mgr);
int       objman_count(const ObjectManager *mgr);
GameObject *objman_alloc(ObjectManager *mgr);
void      objman_free(ObjectManager *mgr, GameObject *obj);
GameObject *objman_get(const ObjectManager *mgr, int idx);
void      objman_update_all(ObjectManager *mgr, float dt);
void      objman_render_all(const ObjectManager *mgr);

// Create an object from an AOB file (loads model + textures)
GameObject *objman_create_from_aob(ObjectManager *mgr, const char *aob_path,
                                   float x, float y, float z, float scale);

/* Yaw (rot[1]) that makes a character MODEL face world direction (dx, 0, dz).
 *
 * A character's forward axis is AOB-space **-Z**, not +Z. Ground truth from
 * JACKHALFACTION.AOB's own bind pose, in world space after the row-vector fix
 * (todo.md (39)): All_Shades centres at z=-6.6 and Goggles at z=-11.6, both in
 * front of the head joint at z=+1.5, and All_CasioWatch sits at x=+52..60 --
 * the left wrist, exactly as in original_screenshots/jack_front_1st_mission.png.
 * With up=+Y and forward=-Z that makes character-left = +X, which is a
 * consistent right-handed frame.
 *
 * The three call sites this replaces had it as `atan2f(dx, dz)` (twice) and
 * `-atan2f(dx, dz)` (once) -- not even consistent with each other, and all
 * three derived from a comment claiming local +Z maps to (sin, 0, cos), which
 * is wrong in both the axis and the sign of X. The visible symptom was the
 * user's report: pressing W moved Jack forward while he faced backwards. That
 * only shows up for movement along Z; `atan2f(dx, dz)` mirrors the facing
 * through the X axis, so pure-X movement (A/D) happened to look correct.
 *
 * SIGN CORRECTED (ROM ground truth): the previous `atan2(dx, -dz)` /
 * `(sin, 0, -cos)` pair was derived from object.c's root build at a time when
 * that build was written TRANSPOSED to keep placement bit-identical through
 * the row-vector change -- which had silently mirrored every Y rotation. The
 * DC's own euler->matrix builder (0x8c011434, located via its three `fsca`
 * instructions) yields, for a pure yaw b, row0=[cb,0,-sb] and row2=[sb,0,cb];
 * object.c now uses those terms verbatim. Transforming local -Z through them
 * gives facing = (-sin(yaw), 0, -cos(yaw)), and inverting that:
 *
 *     yaw = atan2(-dx, -dz)
 *
 * Both forms agree at yaw = 0 and 180 deg and differ everywhere else, which is
 * why the earlier pair still walked Jack in the direction he faced: it is
 * self-consistent. The sign only becomes observable once a yaw arrives from
 * game data instead of from this atan2 -- e.g. API[256], whose own comment in
 * asb_api.c already quoted the DC as row0=[cos,0,-sin] and then wrongly
 * claimed object.c matched it term for term. */
static inline float obj_yaw_for_direction(float dx, float dz)
{
    return atan2f(-dx, -dz);
}

/* Unit world-space forward vector for a yaw produced by the above. */
static inline void obj_forward_from_yaw(float yaw, float *out_x, float *out_z)
{
    *out_x = -sinf(yaw);
    *out_z = -cosf(yaw);
}

// --- GameObject helpers ---
void      obj_set_pos(GameObject *obj, float x, float y, float z);
void obj_move_late(GameObject *obj, float x, float y, float z);   /* (2025) nodes too */
void obj_world_matrix_to_nodes(GameObject *obj);   /* (2098) */
void      obj_set_rot(GameObject *obj, float rx, float ry, float rz);
/* (883) Ein Punkt im Modellraum in die Welt -- genau die Abbildung, mit der
 * obj_render() die (nicht gehaeuteten) Vertices setzt: world_matrix, sonst
 * die ROM-Eulerterme (0x8c011434) mal Skala plus Position. */
void      obj_local_to_world(const GameObject *obj, const float in[3], float out[3]);
void      obj_look_at(GameObject *obj, float tx, float ty, float tz);
void      obj_render(GameObject *obj);

// --- Global object manager ---
ObjectManager *objman_get_global(void);

// --- Animation ---
void      obj_play_anim(GameObject *obj, const char *aoa_path, int clip_idx);
/* Append one AOA/IANI file as an extra clip without disturbing existing clips. */
void      obj_append_anim_clip(GameObject *obj, const char *aoa_path);
void      obj_stop_anim(GameObject *obj);
int       obj_update_anim(GameObject *obj, float dt);
int       obj_pose_model_space(GameObject *obj, float t);   /* (1641) Menuevorschau, siehe object.c */
/* Switch to clip_idx with a smooth blend from the current pose over ANIM_BLEND_DURATION seconds. */
/* (1856) the pelvis over the feet: the ROM's object matrix, enemy+0x5c and
 * 0x8c2e1a64 all sit there, the port's pos is the feet.  The HGT_ of the pose
 * (hero: 97.6 / 40.6), 97.6 without one.  HH_HIP_OLD=1 = 0. */
float obj_hip_height(const GameObject *o);
void      obj_blend_to_clip(GameObject *obj, int clip_idx);

// --- Object system init (called once on startup) ---
void      object_system_init(void);

int rot_script_old(void);   /* (1330) */

#endif

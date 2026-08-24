#ifndef HH_CAMERA_H
#define HH_CAMERA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CAMERA_FREE = 0,
    CAMERA_FIXED,
    CAMERA_FOLLOW,
    CAMERA_FIRST_PERSON,
    CAMERA_CINEMATIC,
    CAMERA_HELICOPTER,
    CAMERA_TYPE_COUNT
};

enum {
    CAMERA_FLAG_ACTIVE  = 1 << 0,
    CAMERA_FLAG_DIRTY   = 1 << 1,
    CAMERA_FLAG_LOCKED  = 1 << 2,
};

#define CAMERA_STRUCT_SIZE 0x178

typedef struct {
    float   pos[3];
    int32_t _pad0;

    float   target[3];
    int32_t _pad1;

    float   up[3];
    int32_t _pad2;

    float   right[3];
    int32_t _pad3;

    float   fov_y;
    float   aspect;
    float   near_clip;
    float   far_clip;

    float   view[16];
    float   proj[16];

    int32_t type;
    int32_t flags;

    int32_t vp_x, vp_y, vp_w, vp_h;

    float   yaw;
    float   pitch;
    float   roll;
    float   distance;

    float   shake_intensity;
    float   shake_speed;
    float   target_fov;
    float   lerp_speed;

    /* PC-port-only camera-shake envelope state, driving shake_intensity/
     * shake_speed above once per frame (see api_506/start_camera_shake in
     * asb_api.c). Not part of the real DC Camera struct -- appended after
     * the DC-mirrored fields, doesn't affect CAMERA_STRUCT_SIZE/_pad. */
    int32_t shake_active;
    int32_t shake_elapsed_frames;
    float   shake_magnitude;
    int32_t shake_ramp_up_frames;
    int32_t shake_sustain_frames;
    int32_t shake_ramp_down_frames;

    float   target_pos[3];
    int32_t _pad4;
    float   target_lookat[3];
    int32_t _pad5;
    float   target_up[3];
    int32_t _pad6;

    uint8_t _pad[0x178 - 0x138];
} Camera;

void  camera_init(Camera *cam);
void  camera_set_active(Camera *cam);
Camera *camera_get_active(void);
int   camera_set_type(Camera *cam, int type);
void  camera_look_at(Camera *cam, const float pos[3], const float target[3], const float up[3]);
void  camera_set_perspective(Camera *cam, float fov_y, float aspect, float near_clip, float far_clip);
void  camera_update(Camera *cam, float dt);
void  camera_apply(Camera *cam);

/* Die Projektions- und Sichtmatrix, die das letzte `camera_apply()` gesetzt
 * hat -- je 16 Floats, GL-Spaltenreihenfolge. Gibt 0 zurueck, solange in
 * diesem Lauf noch keine Weltkamera gesetzt wurde.
 *
 * Warum das hier steht: die Ueberlagerungshaken (`kmyAddOverlayHook`) laufen
 * nach dem 3D-Flush, und jeder von ihnen richtet sich seine eigene 2D-Ortho
 * ein. Ein Modul, das danach noch etwas in die WELT zeichnen will -- der
 * Bodenschatten aus `object_type.h` etwa -- kann die Weltmatrizen im
 * GL-Zustand nicht mehr voraussetzen. Sie hier abzuholen ist der Unterschied
 * zwischen einer Zusicherung und einer Hoffnung; `g_cam` selbst ist eine
 * dateilokale Groesse von `game_main.c` und steht nicht zur Verfuegung. */
int   camera_get_world_matrices(float proj[16], float view[16]);
void  camera_invalidate_world_matrices(void);
/* Per-frame driver hook for CAMERA_CINEMATIC.
 *
 * `camera_update` calls this (when installed) at the start of its
 * CAMERA_CINEMATIC case; if the hook returns non-zero it has fully placed
 * the camera and the built-in placeholder orbit is skipped for that frame.
 *
 * This exists so a scripted camera-path player can live in src/ (where the
 * file formats are parsed) and still be driven every frame, without
 * sdk/impl having to include a src/ header — the dependency would point the
 * wrong way — and without needing a new call site in the main loop.
 * `src/cani_loader.c` installs it when a `.AOA`/CANI path starts playing. */
typedef int (*CameraPathHook)(Camera *cam, float dt);
void  camera_set_path_hook(CameraPathHook hook);

void  camera_orbit(Camera *cam, float dyaw, float dpitch);
void  camera_dolly(Camera *cam, float delta);
void  camera_pan(Camera *cam, float dx, float dz);

/* ---------------------------------------------------------------------------
 * Camera slots — the DC's script-facing camera-instance table
 *
 * On hardware the ASB camera APIs do not talk to "the" camera; they index a
 * table of camera-instance pointers at `0x8c2051d0` and write into the
 * selected instance. Ground-truthed 2026-07-29 by disassembling the four
 * script entry points (see asb_api.c's api_125/126/131/137 for the full
 * writeups), which together pin down three fields of that instance:
 *
 *     instance + 0x90 .. 0x98   rotation, radians   (API[131] writes; its
 *                                                    caller scales by pi/180,
 *                                                    so scripts pass degrees)
 *     instance + 0x9c .. 0xa4   look-at target      (API[125] writes,
 *                                                    API[126] reads back;
 *                                                    identified as the target
 *                                                    rather than the eye by
 *                                                    API[132]'s earlier pass)
 *     instance + 0x124          focal length        (API[137] writes, as
 *                                                    0.5*screen / tan(fov*pi/360)
 *                                                    -- so scripts pass the
 *                                                    full vertical FOV in deg)
 *
 * `0x8c148848` holds a pointer to whichever instance is currently active;
 * API[137] mirrors its focal length into the renderer's own global only when
 * the instance it just wrote *is* that active one.
 *
 * This port has a single `Camera`, so the table is mirrored here as plain
 * storage and one slot at a time drives it. That used to be **slot 0,
 * hardcoded** — justified by the corpus at the time: all 56 API[137] call
 * sites pass index 0, while API[125]'s 20 sites spread over indices 1..37 and
 * never once use 0.
 *
 * CORRECTED 2026-07-29: the DC does have an explicit active-slot selector, it
 * was simply hiding behind three mislabeled APIs. `_DAT_8c2055d0` is written
 * by API[143] (and API[144], with blend parameters) and read by API[142], all
 * three previously filed as "scene flag" accessors; FUN_8c032a72 is the
 * consumer, and it is unambiguous — it indexes this very table and prints
 * "%d No such camera!" when the entry is null. 518 corpus call sites select a
 * camera through it. See `camera_slot_set_active` below.
 *
 * The DC applies no bounds check at all on this table (only API[137] gates,
 * at idx <= 10); CAMERA_SLOT_COUNT is this port's own guard, sized past the
 * highest index the corpus actually uses.
 *
 * That highest index is 218, not the ~37 the setter APIs suggested: resolving
 * the literal argument at all 437 API[143] call sites with a literal operand
 * gives a range of 0..218 (most common 8 x85 and 0 x83). 64 was too small and
 * silently rejected two thirds of the selections. Sized to 256 on the same
 * measurement.
 *
 * Worth knowing before reading a refusal as a bug: API[125] only ever writes
 * slots 1..37, so most of the slots scripts *select* are never configured
 * through the script API at all — the rest come from each room's AGD `CAMS`
 * block, which this port does not load yet. Until it does,
 * camera_slot_set_active() will decline those and keep the current camera.
 * ------------------------------------------------------------------------- */
#define CAMERA_SLOT_COUNT 256

void camera_slot_set_target(int idx, float x, float y, float z);
void camera_slot_set_rotation_deg(int idx, float rx_deg, float ry_deg, float rz_deg);
void camera_slot_set_fov_deg(int idx, float fov_deg);
/* Fills out[3] and returns 1 if slot `idx` has a known look-at target, else 0.
   Slot 0 falls back to the live active camera's target. */
int  camera_slot_get_target(int idx, float out[3]);

/* Das Anhaengsel des Slots -- `inst+0xac` plus das Versatztripel bei
 * `inst+0x118/11c/120` im DC-Datensatz (Zeigertabelle 0x8c2051d0).
 *
 * `API[128]` / FUN_8c033660 setzt beides. Wichtig, weil der Wrapper es
 * verraet und die alte Beschriftung es verfehlte: er poppt **einen Float und
 * zwei Ints** und ruft dann
 *     FUN_8c033660(slot, objekt, fr4=0.0, fr5=f, fr6=0.0)
 * -- X und Z sind fest 0, nur die **Hoehe** ist einstellbar. Es ist also
 * "haenge die Kamera an dieses Objekt, `f` Einheiten darueber", keine
 * beliebige Versatzangabe.
 *
 * `API[127]` / FUN_8c0331f6 liest die Weltposition des Angehaengten zurueck:
 * es holt `*(inst+0xac)`, geht 8 Byte hinein und laesst FUN_8c09aeb2 die
 * Elemente 12/28/44 der Matrix herausziehen -- die Translationsspalte einer
 * 4x4. Dieser Port haelt Objektmatrizen als 3x4 mit der Translation auf
 * m[3]/m[7]/m[11], dieselben drei Werte.
 *
 * `API[129]` / FUN_8c0336c4 loest das Anhaengsel wieder (`inst+0xac = 0`) und
 * setzt `inst+0x170` und `inst+0x174` auf 1.0. */
void camera_slot_attach(int idx, int obj_handle,
                        float ox, float oy, float oz);
void camera_slot_detach(int idx);
/* Fuellt `out[3]` mit der Weltposition des angehaengten Objekts plus Versatz
 * und liefert 1; ohne Anhaengsel bleibt `out` unberuehrt und es kommt 0. */
int  camera_slot_attached_position(int idx, float out[3]);
int  camera_slot_attached_object(int idx);
/* Fuellt `out[3]` mit der Drehung des Slots in RADIANT -- was `API[130]` /
 * FUN_8c033460 aus den Spiegeln 0x8c205950/54/58 herausgibt. 0, wenn der
 * Slot keine Drehung traegt. */
int  camera_slot_get_rotation(int idx, float out[3]);

/* Which slot drives the live camera — the DC's _DAT_8c2055d0, written by
 * API[143]/[144] and read by API[142]. Setting it refuses slots no script has
 * ever configured, mirroring FUN_8c032a72's own "%d No such camera!" guard;
 * returns 1 only if the active slot actually changed. */
int  camera_slot_set_active(int idx);
int  camera_slot_get_active(void);

/* Whether slot `idx` holds anything at all -- i.e. whether
 * camera_slot_set_active() would accept it. Exists because a measurement that
 * selects an unconfigured slot measures the refusal, not the switch: the
 * first attempt at proving API[259]'s camera half picked slot 8 (the corpus's
 * most common API[143] argument) and got "slot 8 selected but never
 * configured", because the slots a level publishes are its own AGD's, not the
 * corpus-wide favourites. */
int  camera_slot_is_configured(int idx);

/* Fills `out` with up to `max` configured slot indices, ascending; returns how
 * many were written. */
int  camera_slot_list_configured(int *out, int max);

#ifdef __cplusplus
}
#endif

#endif

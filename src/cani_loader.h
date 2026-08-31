/* cani_loader.h — `.AOA` camera-path variant (`CANI` blocks).
 *
 * A *different* format from the character-animation `.AOA`/`.AIA` files that
 * `aoa_loader.c` handles, despite sharing the `AOA_` magic. Files live under
 * `HEADHUNTER\CAMERAANIMATION\` and are read on the DC by its own dedicated
 * loader, `FUN_8c037828` (reached from `API[497]`/`load_camera_animation`) —
 * not by `FUN_8c0bcf24`, the character-clip reader. The tag right after the
 * magic is `CANI`, not `ANIM`, and the 4-byte field between them is non-zero
 * here while it is always zero in character clips, so a reader that assumes
 * the character layout desyncs immediately. See `docs/formats.md`'s
 * "`.AOA` camera-path variant" section for the full byte-level writeup.
 *
 * Unlike the character-clip format there is no bone/quaternion content at
 * all: a CANI block is a flat, densely sampled array of (position, target)
 * Vec3 pairs — one pair per frame of a pre-authored cutscene camera move.
 */

#ifndef CANI_LOADER_H
#define CANI_LOADER_H

#include "camera.h"   /* (446) fuer cani_apply_to_camera */
#include <stdint.h>

/* Every one of the 41 real corpus files carries exactly 2 blocks; the cap is
 * deliberately larger so an unexpected file logs a warning instead of
 * corrupting memory. */
#define CANI_MAX_BLOCKS 8

/* One sampled camera frame.
 *
 * NOTE — both fields correct `docs/formats.md`'s original description, which
 * read this as "camera position" + "camera target/aim point (or second
 * track)". The aim-point reading does not survive contact with the data
 * (measured over all 60483 records in all 41 real files, 2026-07-25):
 *
 *   - The second Vec3 is a ROTATION, not a point. Its components span
 *     [-0.032, 0.125], [-1.004, 0.550] and [-3.140, 3.140] — i.e. roll is
 *     exactly 0.0 in 74.5% of records, pitch is inside [-pi/2, +pi/2] in
 *     100% of them, and yaw is inside [-pi, +pi] in 100% of them, hitting
 *     +/-3.140 exactly at the extremes (the signature of an angle wrapped to
 *     [-pi, pi]). An aim POINT would share the position's world-unit
 *     magnitude; these are four orders of magnitude smaller.
 *
 *   - The stored axis order is (X, Z, Y), not (X, Y, Z): `raw_pos[2]` is
 *     height. Confirmed by cross-referencing a camera file against the level
 *     it belongs to — CAM_GAS_CUT01 starts at raw (25867.84, 14348.43,
 *     928.00) while live API[18] calls in that same gas-station level
 *     (S22_GS) place objects at x~24946..24962, y~0..811, z~15461..17732.
 *     Component 1 matches the level's Z range and component 2 its Y range.
 *
 * Fields are kept in raw file order; use `cani_key_to_engine()` to get
 * engine-convention (X, Y, Z) values. */
typedef struct {
    float raw_pos[3];  /* camera position, file order (X, Z, Y) */
    float raw_rot[3];  /* camera rotation in radians, file order (roll, pitch, yaw) */
} CaniKey;

typedef struct {
    int      key_count;
    CaniKey *keys;     /* [key_count] */
} CaniBlock;

typedef struct {
    char      path[256];
    uint32_t  header_field;   /* see cani_parse() — a byte offset, now resolved */
    int       block_count;
    CaniBlock blocks[CANI_MAX_BLOCKS];
} CaniPath;

/* Parse from memory (the normal path — these files come out of an AHF
 * archive). Returns 0 on success, negative on error. `name` is optional and
 * only used for diagnostics. */
int  cani_parse_memory(const uint8_t *data, int size, const char *name, CaniPath *out);

/* Parse from a file on disk. Returns 0 on success, negative on error. */
int  cani_parse(const char *path, CaniPath *out);

void cani_free(CaniPath *out);

/* Pick the block matching a display refresh rate. Real files store the same
 * camera move twice: a longer 60 Hz take and a shorter 50 Hz one (NTSC/PAL),
 * one record per displayed frame. `hz` is 60 or 50. Returns a block index,
 * or -1 if the path holds no blocks.
 *
 * The DC makes this same choice at load time by seeking past the unwanted
 * block; see the implementation comment and docs/formats.md's CANI section. */
int  cani_pick_block(const CaniPath *p, int hz);

/* Sample a block at normalized time `t` (0..1), linearly interpolating
 * between adjacent keys. Outputs are in ENGINE convention: `out_pos` is
 * (X, Y, Z) with Y up, `out_rot` is (roll, pitch, yaw) in radians. Either
 * may be NULL. Returns 0 on success, negative if the block index or the
 * path is unusable.
 *
 * Yaw is interpolated the short way around the circle, so a move crossing
 * the +/-pi wrap point does not spin the camera the long way. */
int  cani_sample(const CaniPath *p, int block, float t,
                 float out_pos[3], float out_rot[3]);

/* Convert one key from raw file order to engine convention. Either output
 * may be NULL. */
void cani_key_to_engine(const CaniKey *k, float out_pos[3], float out_rot[3]);

/* ------------------------------------------------------------------ */
/* Playback: driving the active camera along a loaded path             */
/* ------------------------------------------------------------------ */

/* Start playing `p` on the active camera. The path is NOT copied — the
 * caller must keep it alive until playback stops (`cani_play_stop()`, or the
 * path running out with `loop == 0`).
 *
 * `hz` selects which stored take to use (see cani_pick_block); pass 0 for
 * the 60 Hz default. `loop` restarts at the beginning instead of stopping.
 *
 * Switches the active camera to CAMERA_CINEMATIC and installs the per-frame
 * hook, so no main-loop change is needed. Returns 0 on success. */
int  cani_play_start(const CaniPath *p, int hz, int loop);

/* Stop playback and restore the camera type that was active before it
 * started. Safe to call when nothing is playing. */
void cani_play_stop(void);

/* Non-zero while a path is driving the camera. */
int  cani_play_active(void);

/* (446) Eine Kamerastellung direkt setzen, ohne den eigenen Zeitgeber aus
 * `cani_play_start()`.
 *
 * Der `.ACM`-Abspieler braucht das, weil der Bildzaehler der SZENE die Uhr
 * ist -- `FUN_8c04b51a` schiebt alle Spuren aus demselben Zaehler weiter, es
 * gibt konsolenseitig keinen zweiten Zeitgeber nur fuer die Kamera. Ausserdem
 * setzt `level_frame_camera()` in `game_main.c` jedes Bild
 * `CAMERA_FOLLOW`, weshalb der ueber `camera_set_path_hook()` eingehaengte
 * Weg dort nie zum Zug kommt: der Haken wird nur im Zweig `CAMERA_CINEMATIC`
 * abgefragt. Diese Funktion schreibt statt dessen unmittelbar, und der
 * Abspieler ruft sie NACH der Levelkamera.
 *
 * `t` ist 0..1 ueber den Block. 0 = gesetzt. */
int  cani_apply_to_camera(const CaniPath *p, int block, float t, Camera *cam);

#endif /* CANI_LOADER_H */

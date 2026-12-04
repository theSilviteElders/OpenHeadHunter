#pragma once
/*
 * aob_anim.h — .AOA/.AIA skeletal animation playback for aob_viewer.
 *
 * The keyframe interpolation (quaternion SLERP) and quaternion->matrix
 * composition are ported from src/object.c's obj_update_anim/kf_to_matrix/
 * slerp_q. The .AOA `ANGL` tag PARSING is NOT ported from src/aoa_loader.c
 * -- that file's 48-byte-record layout was never Ghidra-derived and,
 * hand-verified, only decoded a small fraction of any real clip correctly.
 * This file's parser was independently ground-truthed against the real
 * Dreamcast loader (see aob_anim.c's header comment). aob_viewer also has
 * no AHF archive state (it opens a bare .AOB path on disk), so file reads
 * go through a plain fopen/fread here instead of game_ahf_find_entry.
 */

#include "aob_parser.h"

/* Per-bone keyframe: rotation quaternion only. Ground truth (see
 * aob_anim.c's parse_angl_block()/aob_aoa_parse_iani()) found NO per-bone
 * translation channel in either the real ANGL (.AOA) data or IANI (.AIA)
 * data -- tx/ty/tz are unused/always 0 for both; IANI's only
 * translation-like data is a single CLIP-level world XYZ preamble (see
 * aob_aoa_clip_t.pos_tracks below), not per-bone. Kept only for
 * struct-shape stability. */
typedef struct {
    float tx, ty, tz;
    float qx, qy, qz, qw;
} aob_aoa_keyframe_t;

/* One animation clip (one ANIM block in an .AOA, or one .AIA file). */
typedef struct {
    char name[64];
    int  bone_count;
    int  frame_count;
    int  fps;
    int  total_keyframes;
    aob_aoa_keyframe_t *keyframes; /* [bone_count][frame_count], heap-owned */

    /* Root motion -- ground-truthed 2026-07-15 by reading FUN_8c0bcf24's own
     * case bodies for tags POSI/POS2/HGT_ (indices 0x11/0x12/0x13): each
     * calls the SAME shared RLE decoder as ANGL (FUN_8c0bcdd0), just with a
     * different (slot_count, channels_per_slot) shape -- POSI=(1,3),
     * POS2=(2,3), HGT_=(1,1) vs ANGL's (bone_count,4). Byte layout is
     * confirmed; WHAT the two POS2 slots represent semantically is not
     * established (old pre-ground-truth code's "first=X, second=Z" guess is
     * unconfirmed) -- parsed and stored for future use, still not applied to
     * gameplay/rendering (same caveat pre-existing root-motion code always
     * had). height_track is independent (from a separate HGT_ tag).
     *
     * (438) korrigiert: die Schlitzzahl ist NICHT immer 1 (POSI) bzw. 2
     * (POS2). Traegt die Datei `APOS YES_`, ist sie die KNOCHENZAHL, die
     * Spur also per Knochen -- ground truth in aob_anim.c's APOS-Fall.
     * Gemessen: 898 Dateien `NO__`+POS2, 171 `NO__`+POSI, 89 `YES_`+POS2. */
    float *pos_tracks;    /* [pos_slot_count][3][frame_count], heap-owned, or NULL */
    int    pos_slot_count; /* 0, 1, 2 -- oder bone_count bei `APOS YES_` */
    float *height_track;  /* [frame_count], heap-owned, or NULL (from HGT_) */
} aob_aoa_clip_t;

/* A loaded .AOA resource: usually several clips (one AoaAnim can carry
 * multiple named ANIM blocks); .AIA files parse into exactly one clip. */
typedef struct {
    char path[256];
    int  clip_count;
    aob_aoa_clip_t *clips; /* [clip_count], heap-owned */
} aob_aoa_anim_t;

/* Parse an .AOA file (AOA_ container, one or more ANIM...EOA_ blocks) from
 * a plain filesystem path. Returns 0 on success, negative on failure. */
int aob_aoa_parse(const char *path, aob_aoa_anim_t *out_anim);

/* (437) Welche der beiden Bildratenfassungen einer `.AOA` gelesen wird:
 * 0 = Block 1 (60 Hz, Vorgabe), 1 = Block 2 (50 Hz). Ohne Aufruf entscheidet
 * die Umgebungsvariable `HH_AOA_PAL`. */
void aob_aoa_set_pal(int on);

/* Kennzahlen des letzten `.AOA`-Tagstrom-Laufs -- siehe (436). */
void aob_aoa_walk_stats(int *resyncs, int *bytes, int *first_off,
                        const char **first_tag, int *end_off, int *size);

/* Parse a single .AIA file (IANI format, always exactly one clip) from a
 * plain filesystem path. Returns 0 on success, negative on failure. */
int aob_aoa_parse_iani(const char *path, aob_aoa_clip_t *out_clip);

/* Try path, then the same path with its extension swapped to .AIA, matching
 * objman_create_from_aob()'s real fallback order (src/object.c). Wraps a
 * successful .AIA parse as a single-clip aob_aoa_anim_t. Returns 0 on
 * success, negative if neither format parsed. */
int aob_aoa_load_any(const char *path, aob_aoa_anim_t *out_anim);

void aob_aoa_clip_free(aob_aoa_clip_t *clip);
void aob_aoa_anim_free(aob_aoa_anim_t *anim);

/*
 * aob_apply_animation_frame — pose `model`'s skeleton at `time_seconds` into
 * `clip` (looping) and re-skin every draw vertex to match.
 *
 * Requires model to have been aob_load()-ed already (needs n_nodes, and
 * draw_vert_src_poin[]/draw_vert_bone[] populated by build_draw_verts() at
 * load time). Mutates model->nodes[i].local_matrix/world_matrix and
 * model->draw_verts[i].x/y/z in place; u/v/argb are untouched. The caller
 * is responsible for re-uploading draw_verts to the GPU afterward (see
 * renderer_update_fallback_vertices()).
 *
 * Returns 1 if any bone was posed, 0 if the clip has no usable data.
 */
int aob_apply_animation_frame(aob_model_t *model, const aob_aoa_clip_t *clip, float time_seconds);

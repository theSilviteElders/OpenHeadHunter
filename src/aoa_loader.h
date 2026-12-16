#ifndef HH_AOA_LOADER_H
#define HH_AOA_LOADER_H

#include <stdint.h>

// AOA/AIA tag constants (4-byte ASCII)
#define AOA_TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

#define TAG_AOA_ AOA_TAG('A','O','A','_')
#define TAG_ANIM AOA_TAG('A','N','I','M')
#define TAG_MANI AOA_TAG('M','A','N','I')
#define TAG_DYNA AOA_TAG('D','Y','N','A')
#define TAG_EXPL AOA_TAG('E','X','P','L')
#define TAG_OBJ_ AOA_TAG('O','B','J','_')
#define TAG_BONE AOA_TAG('B','O','N','E')
#define TAG_LOCL AOA_TAG('L','O','C','L')
#define TAG_ALLI AOA_TAG('A','L','L','I')
#ifndef TAG_POSI
#define TAG_POSI AOA_TAG('P','O','S','I')  /* same 4 bytes as asw_loader.h's TAG_POSI */
#endif
#define TAG_APOS AOA_TAG('A','P','O','S')
#define TAG_NO__ AOA_TAG('N','O','_','_')
#define TAG_LOOP AOA_TAG('L','O','O','P')
#define TAG_EOA_ AOA_TAG('E','O','A','_')
#define TAG_ANGL AOA_TAG('A','N','G','L')
#define TAG_POS2 AOA_TAG('P','O','S','2')
#define TAG_HGT_ AOA_TAG('H','G','T','_')
#define TAG_IANI AOA_TAG('I','A','N','I')
#define TAG_NUM_ AOA_TAG('N','U','M','_')
#ifndef TAG_VERS
#define TAG_VERS AOA_TAG('V','E','R','S')
#endif
#ifndef TAG_RADI
#define TAG_RADI AOA_TAG('R','A','D','I')
#endif
#ifndef TAG_DATA
#define TAG_DATA AOA_TAG('D','A','T','A')
#endif
#ifndef TAG_EOF_
#define TAG_EOF_ AOA_TAG('E','O','F','_')
#define TAG_ALPA AOA_TAG('A','L','P','A')
#endif
#define TAG_END_ AOA_TAG('E','N','D','_')
#define TAG_COMP AOA_TAG('C','O','M','P')
#define TAG_USRN AOA_TAG('U','S','R','N')
#define TAG_USRC AOA_TAG('U','S','R','C')

// Maximum animation components. Sanity clamps only (defensive against
// corrupt data) -- the real ground-truthed NUM_ tag supplies the actual
// frame_count/bone_count directly, see aoa_parse()'s ANGL handling.
#define AOA_MAX_BONES 256
#define AOA_MAX_FRAMES 4096

/* Per-bone keyframe. tx/ty/tz are UNUSED for both .AOA and .AIA as of the
 * 2026-07-15 ground-truthing pass (see aoa_parse()'s and aoa_parse_iani()'s
 * header comments): .AOA's ANGL tag carries no per-bone translation channel
 * at all (just 4 quaternion-component channels), and .AIA's IANI format's
 * only translation-like data is a single CLIP-level world XYZ preamble
 * (stored in AoaClip.pos_tracks, not per-bone). MUST NOT be written into a
 * bone's local_matrix translation slot (object.c's kf_to_matrix
 * deliberately skips m[3]/m[7]/m[11] for this reason) -- child-bone
 * translation stays at the AOB's own bind-pose 3DTM value, exactly like a
 * normal rotate-only skeletal rig. Kept only for struct-shape stability. */
typedef struct {
    float tx, ty, tz;           // unused, see above
    float qx, qy, qz, qw;       // rotation quaternion
} AoaBoneKeyframe;

// Animation clip (one ANIM block in AOA, or one IANI file)
typedef struct {
    char name[64];              // clip name (from ANIM context)
    int  bone_count;            // number of animated bones
    int  frame_count;           // number of frames
    int  fps;                   // NOT encoded in the real format -- always a
                                 // fixed default (30) for .AOA clips, see
                                 // aoa_parse(). .AIA sets it too, same reason.
    int  total_keyframes;       // bone_count * frame_count

    // Keyframe arrays: indexed by [bone * frame_count + frame]
    // NULL if that bone has no animation for that channel
    AoaBoneKeyframe *keyframes; // [bone_count][frame_count]

    /* Root motion -- ground-truthed 2026-07-15 by reading FUN_8c0bcf24's own
       case bodies for tags POSI/POS2/HGT_ (indices 0x11/0x12/0x13): each
       calls the SAME shared RLE decoder as ANGL (FUN_8c0bcdd0), just with a
       different (slot_count, channels_per_slot) shape -- POSI=(1,3),
       POS2=(2,3), HGT_=(1,1) vs ANGL's (bone_count,4). Byte layout is
       confirmed; WHAT the two POS2 slots represent semantically is not
       established -- parsed and stored for future use, still not applied
       to gameplay (same caveat pre-existing root-motion code always had).
       At most one of pos_slot_count==1 (POSI) or ==2 (POS2) is set per
       clip; height_track is independent (from a separate HGT_ tag). Always
       NULL/0 for .AIA (not re-verified by this pass). */
    float *pos_tracks;          // [pos_slot_count][3][frame_count], or NULL
    int    pos_slot_count;      // 0, 1 (POSI), or 2 (POS2)
    float *height_track;        // [frame_count], or NULL (from HGT_)
    /* (1722) ALLI: the opacity of every sub-object, [frame * bone_count +
     * row] -- FUN_8c0c3c54 (the object's draw) copies the running frame's
     * row into obj+0x1a4.  13 clips carry it, all with values below 255:
     * the shards of broken glass vanish, the shock waves fade. */
    uint8_t *alli;
} AoaClip;

// Loaded animation resource
typedef struct {
    char path[256];
    int  clip_count;
    AoaClip *clips;             // [clip_count] (usually 1 for AIA, N for AOA)
} AoaAnim;

// Parse a single AIA file (IANI format) — returns a clip
int  aoa_parse_iani(const char *path, AoaClip *out_clip);

// Parse an AOA file (AOA_ container with ANIM blocks)
int  aoa_parse(const char *path, AoaAnim *out_anim);

// Append a single AOA/IANI file as a new clip into an existing AoaAnim
int  aoa_append_clip_from_path(AoaAnim *anim, const char *path);

// Free animation data
void aoa_clip_free(AoaClip *clip);
void aoa_anim_free(AoaAnim *anim);

#endif

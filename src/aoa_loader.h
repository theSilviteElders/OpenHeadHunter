#ifndef HH_AOA_LOADER_H
#define HH_AOA_LOADER_H

#include <stdint.h>

// AOA/AIA tag constants (4-byte ASCII)
#define AOA_TAG(a,b,c,d) ((uint32_t)((a)|((b)<<8)|((c)<<16)|((d)<<24)))

#define TAG_AOA_ AOA_TAG('A','O','A','_')
#define TAG_ANIM AOA_TAG('A','N','I','M')
#define TAG_DYNA AOA_TAG('D','Y','N','A')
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

// Maximum animation components
#define AOA_MAX_BONES 64
#define AOA_MAX_FRAMES 2048

// Per-bone keyframe
typedef struct {
    float tx, ty, tz;           // translation
    float qx, qy, qz, qw;       // rotation quaternion
} AoaBoneKeyframe;

// Animation clip (one ANIM block in AOA, or one IANI file)
typedef struct {
    char name[64];              // clip name (from ANIM context)
    int  bone_count;            // number of animated bones
    int  frame_count;           // number of frames
    int  fps;                   // frames per second (from LOOP flag)
    int  total_keyframes;       // bone_count * frame_count

    // Keyframe arrays: indexed by [bone * frame_count + frame]
    // NULL if that bone has no animation for that channel
    AoaBoneKeyframe *keyframes; // [bone_count][frame_count]

    /* Root motion: per-frame world-space root position from POS2/HGT_ tags.
       NULL when no POS2 data is present (clip has no root motion).
       Indexed [frame * 3 + axis], axes: 0=X, 1=Y, 2=Z. */
    float *root_pos;            // [frame_count][3], or NULL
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

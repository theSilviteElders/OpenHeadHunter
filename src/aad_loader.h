#ifndef HH_AAD_LOADER_H
#define HH_AAD_LOADER_H

#include <stdint.h>
#include <stddef.h>

/* .AAD -- "Animation Sequence" manifest, one per object type.
 *
 * Ground truth: FUN_8c0209a8 (195 lines), reached from ASB via API[82]. The
 * loader's own error strings name the format: "Error: Not an 'Animation
 * Sequnce'..." (the developer's typo confirms ASEQ = Animation SEQuence),
 * "Error: Invalid lod level!", "Error: Unknown label in 'Animati...'".
 * Full write-up: docs/formats.md's "AAD" section; tag table at ROM
 * 0x8c1327dc.
 *
 * On-disk shape (verified byte-for-byte against BIKE.AAD, 120 bytes):
 *
 *   "ASEQ"                                  opens the manifest
 *   "NUMA"  u16 count                       NUMber of Animations
 *           count x { u16 len; char[len] }  clip names, NOT null-terminated
 *   "STAT"  u16 count                       per-clip blend-graph nodes
 *           count x { u16 flags;
 *                     u16 lenA; u16 a[lenA];
 *                     u16 lenB; u16 b[lenB]; }
 *   "EVNT"  u16 n                           optional, only 6 of 56 files
 *           n x { u16 clip; u16 pairs;
 *                 pairs x { s16 marker_id; s16 frame } }
 *   "END_"
 *
 * NOTE on STAT's stride: docs/formats.md describes a 16-byte record, which is
 * the RUNTIME layout FUN_8c0204e8 walks (flags + two lengths + two heap
 * pointers). On disk the two edge lists are inline and the record is
 * variable-length -- 10 bytes for BIKE.AAD's 1+1 nodes. Do not confuse them.
 *
 * A negative `frame` is a placeholder: the DC resolves it post-parse to the
 * owning clip's own length - 1, i.e. "fire on this clip's last frame". This
 * parser keeps the raw value; resolving it needs the clip lengths, which only
 * the caller has after loading the .aoa files.
 */

/* Sized from the real corpus, not guessed: across all 56 shipped .AAD files
 * the maxima are 81 clips (JACK.AAD), 4 STAT nodes, 3 EVNT lists, 81 edges in
 * one list and 4 markers in one clip; the longest clip name is 31 chars.
 * The first draft of this header used 64 clips, which silently truncated
 * JACK.AAD's 81 -- and the run log's "64 clip(s), 64 loaded" read like a
 * success. Headroom is deliberate but the numbers below are documented so a
 * future corpus change can be re-measured rather than re-guessed. */
#define AAD_MAX_CLIPS   128
#define AAD_MAX_EDGES   128
#define AAD_MAX_MARKERS 32

typedef struct {
    uint16_t flags;
    int      n_a;
    uint16_t a[AAD_MAX_EDGES];
    int      n_b;
    uint16_t b[AAD_MAX_EDGES];
} AadStatNode;

typedef struct {
    int16_t marker_id;
    int16_t frame;        /* < 0 = "last frame of the owning clip" */
} AadMarker;

typedef struct {
    int       clip;
    int       n_markers;
    AadMarker markers[AAD_MAX_MARKERS];
} AadEventList;

typedef struct {
    int          clip_count;
    char         clip_names[AAD_MAX_CLIPS][64];
    int          stat_count;
    AadStatNode  stat[AAD_MAX_CLIPS];
    int          event_count;
    AadEventList events[AAD_MAX_CLIPS];
    int          bytes_total;
    int          bytes_consumed;   /* == bytes_total on a clean parse */
} AadManifest;

/* Parse an in-memory .AAD. Returns 1 on success. */
int aad_parse(AadManifest *m, const uint8_t *data, size_t size);
int aad_parse_file(AadManifest *m, const char *path);

/* Index of `name` in the manifest's clip list, or -1. Case-insensitive, to
 * match every other name lookup in this port. */
int aad_find_clip(const AadManifest *m, const char *name);

#endif /* HH_AAD_LOADER_H */

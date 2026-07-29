#ifndef HH_AGD_LOADER_H
#define HH_AGD_LOADER_H

#include <stdint.h>
#include <stddef.h>

// .AGD — "GameData": the per-room level-entity placement container.
// Standalone files (not AHF tags), found under assets/<LEVEL>/GAMEDATA/*/*.AGD
// (confirmed via the AHF-internal path HeadHunter\GameData\<name>.agd).
// Ground-truthed via FUN_8c0c0d4c (container dispatch) and its 5
// structurally-confirmed sub-parsers; byte-verified against a real file
// (E2_GASSTATION.AGD, every sub-tag lands exactly on the next tag with 0
// leftover bytes). Full discovery/verification writeup: docs/formats.md's
// "AGD" section.
//
// Container: char[4] "GADA", then a sequence of char[4] sub-tags, each
// routing to its own independently-versioned sub-parser, until "EOF_".
// CAMS (scripted camera placement) IS parsed as of 2026-07-29. The earlier
// note here said its per-record semantics were unconfirmed "even after
// byte-level real-data inspection" — the mistake was inspecting the data
// instead of the code. The real loader is FUN_8c0c2006: it checks the version
// literal "0003" (matching the value already recorded below), reads a u16
// count, and then reads exactly 30 four-byte fields per record — which is
// where the confirmed 120-byte stride comes from, and it fixes the field
// boundaries by construction rather than by guesswork. See AgdCamera.
//
// DOOR/ITEM/DYNO share a "groups of named instances" shape whose outer
// count field is a CUMULATIVE TOTAL INSTANCE COUNT across all groups, not a
// group count (confirmed: a real DYNO group had 3 instances under one
// name while the outer count only advanced by 3, not by "1 group"). Each
// sub-tag is also independently versioned (real values: PATH="0002",
// CAMS="0003", DOOR/ITEM/LOAT/DYNO="0001").

typedef struct {
    float    pos[3];
    uint32_t field;        /* unidentified; always 0 in every real sample seen */
    int      link_count;
    uint16_t *links;       /* indices into this SAME path's own points[] array —
                               a real bidirectional navigation graph, byte-verified
                               (every link value in-range, A links B iff B links A) */
} AgdPathPoint;

typedef struct {
    char  *name;
    int    is_search_points;      /* true for the special "Path_SearchPoints" entry */
    int    point_count;
    AgdPathPoint *points;          /* valid when !is_search_points */
    float (*search_pos)[3];        /* valid when is_search_points; the DC also reads a
                                       per-point trailing u16 list here whose content is
                                       unidentified and is intentionally discarded, matching
                                       the real loader (FUN_8c0a25e4 just seeks past it) */
} AgdPath;

typedef struct {
    char    *mesh_name;
    uint8_t  field2;       /* 0 in every real sample seen; gates `has_extra` below */
    uint16_t field0;
    uint8_t  fieldX;
    int      has_extra;    /* true when field2 != 1 (true for every real sample seen) */
    uint16_t extra[2];
    uint16_t field_a;
    float    pos[3];
} AgdDoorInstance;

typedef struct {
    char    *item_name;
    uint16_t item_type_id;
    uint8_t  field1;        /* 0 in every real sample seen */
    uint16_t field2;         /* 1 in every real sample seen */
    float    pos[3];
    /* placement_class intentionally omitted: on the DC it's not read from the file at
       all, it's computed at load time from a license/progress-flag check
       (FUN_8c094db6 -> FUN_8c07100c(0x50,...)) this port doesn't implement yet. */
} AgdItemInstance;

typedef struct {
    uint16_t radius_or_id;   /* squared at load time on the DC before use */
    uint8_t  flag;           /* 1 in every real sample seen */
    float    pos[3];
} AgdLoatPoint;

typedef struct {
    char    *object_name;
    uint16_t id;
    uint8_t  field1;
    float    pos[3];
    float    rot[3];   /* CONFIRMED rotation (radians) via real samples containing exact -pi
                           and small nonzero values, not a second position vector */
} AgdDynoInstance;

/* One CAMS record: 30 x 4 bytes, in the order FUN_8c0c2006 reads them.
 *
 * Five of the fields group into contiguous Vec3s in that function's own stack
 * frame, which is a useful self-check on the field boundaries. What each one
 * is used for is known to differing degrees, so they are labelled to differing
 * degrees rather than uniformly guessed:
 *
 *   target    -> FUN_8c033104 -> instance +0x148. Identified from the
 *                activation path (FUN_8c032cbc), which feeds *either* the new
 *                camera's +0x148 *or* the previous camera's +0x9c into the
 *                same call — and +0x9c is the already-ground-truthed look-at
 *                target (see camera.h). Strong.
 *   vec_b     -> unidentified.
 *   vec_c     -> FUN_8c0336c4, which clears +0xac, copies this through the
 *                shared struct-field copier FUN_8c123e20 and resets the two
 *                scale fields to 1.0. Destination not pinned down.
 *   vec_e     -> FUN_8c03377c, only for camera type 7.
 *   vec_f     -> FUN_8c033724, only for type 8; also paired with `target` via
 *                FUN_8c011526.
 *
 *   slot      the index into the camera-instance table (DAT_8c2051d0) — the
 *             same index API[143]/set_active_camera_slot selects. This is the
 *             field that makes the whole record reachable from scripts.
 *   type_raw  the file value; the DC increments it before passing it to the
 *             camera constructor, so the actual type is type_raw + 1.
 *
 * The remaining scalars keep their DC destination in the comment; three of
 * them are divided by a constant before landing in the instance's scale
 * fields (+0x16c/+0x170/+0x174). */
typedef struct {
    float    target[3];      /* fields 0..2   -> instance +0x148            */
    float    vec_b[3];       /* fields 3..5                                 */
    int32_t  slot;           /* field 6       camera-instance table index   */
    int32_t  type_raw;       /* field 7       real type = type_raw + 1      */
    float    vec_c[3];       /* fields 8..10  -> FUN_8c0336c4               */
    float    f11;            /* field 11      -> instance +0x128            */
    float    f12;            /* field 12      -> instance +0x12c            */
    float    f13;            /* field 13      used by types 2/4/7/8         */
    float    f14;            /* field 14      -> instance +0x174 (scaled)   */
    float    f15;            /* field 15      -> instance +0x170 (scaled)   */
    float    f16;            /* field 16      -> instance +0x16c (scaled)   */
    float    f17, f18;       /* fields 17,18                                */
    float    vec_e[3];       /* fields 19..21 type 7 only                   */
    float    f22, f23, f24, f25;
    float    vec_f[3];       /* fields 26..28 type 8 only                   */
    float    f29;            /* field 29      -> FUN_8c033724               */
} AgdCamera;

typedef struct {
    AgdPath          *paths;          int path_count;
    AgdDoorInstance  *doors;          int door_count;
    AgdItemInstance  *items;          int item_count;
    AgdLoatPoint     *loat_points;    int loat_count;
    AgdDynoInstance  *dyno_instances; int dyno_count;
    AgdCamera        *cameras;        int camera_count;
} AgdFile;

// Parses an in-memory .AGD file. Returns 1 on success, 0 on malformed/
// unrecognized data (bad "GADA" magic, an unknown sub-tag, or a truncated
// buffer). On success, file owns malloc'd arrays -- release with agd_free().
// On failure, file is left zeroed (safe to agd_free() a failed load).
int  agd_load(AgdFile *file, const uint8_t *data, size_t size);

// Convenience wrapper: reads the whole file at `path` and calls agd_load().
int  agd_load_file(AgdFile *file, const char *path);

void agd_free(AgdFile *file);

#endif

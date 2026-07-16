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
// CAMS (scripted camera placement) is intentionally NOT parsed here — its
// per-record field semantics beyond position/a rotation-like block are
// unconfirmed even after byte-level real-data inspection (see
// docs/formats.md); skipped via its own header + fixed 120-byte stride.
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

typedef struct {
    AgdPath          *paths;          int path_count;
    AgdDoorInstance  *doors;          int door_count;
    AgdItemInstance  *items;          int item_count;
    AgdLoatPoint     *loat_points;    int loat_count;
    AgdDynoInstance  *dyno_instances; int dyno_count;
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

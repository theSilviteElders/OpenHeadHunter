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
    int    is_search_points;      /* true for the special "Path_SearchPoints" entry — not a path
                                       at all, but the level's pool of "places to look when the
                                       player is lost", consumed by enemy Goal 1 (FindHero,
                                       FUN_8c064938) via FUN_8c0cf210. See docs/formats.md,
                                       "Runtime side of Path_SearchPoints". */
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
    /* placement_class is not a file field: the DC computes it while reading
       (FUN_8c0c19d0, flag bank 0x50 via FUN_8c094db6). The port computes it at
       spawn time in agd_item_spawn_all() -- same rule, checked in (1240). */
} AgdItemInstance;

typedef struct {
    uint16_t radius_or_id;   /* squared at load time on the DC before use */
    uint8_t  flag;           /* 1 in every real sample seen */
    float    pos[3];
} AgdLoatPoint;

typedef struct {
    /* "<Dir>\<Base>", e.g. "Mall\DSO_Stain01" -- the DC splits it on the last
     * '\' (FUN_8c0c0d4c searches for byte 0x5c) and builds "Object\<Dir>\<Base>".
     * Every one of the 610 real records across the 54 shipped .AGD files has
     * exactly that two-component shape, and the resulting path exists in the
     * matching archive (OBJECT\MALL\DSO_STAIN01.AOB, ...). The name is stored
     * once per *group* in the file and shared by that group's instances; this
     * parser copies it into every instance. */
    char    *object_name;
    uint16_t id;
    /* Record +0x02. A **flags byte**, not a scalar -- ground truth is
     * FUN_8c056798, which walks the whole runtime registry and, for every
     * record with `field1 & 2`, appends the level script to that object's
     * linked-script array and stamps 0x35 into obj+0x1ea. That is byte-for-byte
     * what API[15]/link_script does. Corpus distribution across all 610 records
     * is 0/1/2/3 only, consistent with two flag bits and nothing else; the
     * bit-1 records are the interactive ones (Dummy\ActionObject, LEILA\Checkpoint,
     * Manhole_lid, Dispenser, DISMOUNT_*), the bit-1-clear ones the inert props
     * (DSO_* scenery, PALM, GATEBOM_BA).
     *
     * NOT acted on by this port: the DC performs that link from level-init
     * (FUN_8c095274), not from the AGD load, so which script gets linked is a
     * separate question from who parses the table. See agd_dyno_spawn_all().
     *
     * **Bit 0 is the instance's initial visibility**, and this port does act on
     * it. FUN_8c056770 runs on every record straight after the spawn and does
     * `*(byte *)(record->object + 3) = record->flags & 1` -- obj+3 being the
     * visibility byte API[21]/API[22] toggle. The data agrees: the bit-0-clear
     * records are exactly the markers (`AngelasPlace\Dummy`, `Factoryarea\Dummy`,
     * `Dummy\ActionObject`), never a real prop. The two bits together account for
     * all four values the byte takes across the 610 shipped records. */
    uint8_t  field1;
    float    pos[3];
    /* Rotation, in RADIANS on disk. Originally inferred from real samples holding
     * exact -pi; now confirmed from the loader itself, which is stronger than a
     * sample argument: FUN_8c0c1de8 reads the triple and immediately calls
     * FUN_8c0a79e4 (a scale-vec3-by-scalar helper) with the float literal at
     * 0x8c0c1fec -- byte value 0x42652ee1, i.e. **57.29578 = 180/pi**. A file
     * field that is multiplied by 180/pi at load time is radians being converted
     * to degrees, and nothing else. So the engine's own in-memory rotation unit
     * is degrees; this port keeps radians (GameObject.rot), so the on-disk values
     * are used as-is.
     *
     * (884) Euler order, now verified: FUN_8c09934a stores the triple NEGATED
     * (times pi/180) into 0x8c23feb8 and builds the matrix with FUN_8c09a1a0,
     * which composes Ez*Ex*Ey (tools/rom_matrix_emu.py, error 0 over 100
     * random triples). With the DC's v x M that maps vertices by Ey*Ex*Ez of
     * the FILE angles; the port's obj_render (0x8c011434 terms, M x v) by
     * Ex*Ey*Ez. Identical per single axis and whenever pitch or yaw is 0 --
     * true of all 148 DYNO records measured (todo.md (884)). */
    float    rot[3];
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

// (1239) The parse alone (src/agd_parse.c), without publishing cameras.
int  agd_parse(AgdFile *file, const uint8_t *data, size_t size);

// Convenience wrapper: reads the whole file at `path` and calls agd_load().
int  agd_load_file(AgdFile *file, const char *path);

void agd_free(AgdFile *file);

/* ------------------------------------------------------------------ */
/* DYNO runtime registry                                              */
/* ------------------------------------------------------------------ */
/* The DC keeps the parsed DYNO table alive for the whole room as an array of
 * 0xc-byte records between `DAT_8c14b0ac` (base) and `_DAT_8c23556c` (end):
 *
 *      +0x00  u16  id          straight from the file
 *      +0x02  u8   flags       straight from the file (see field1 above)
 *      +0x04  ptr  object      filled in when the instance is spawned
 *      +0x08  u8   first_of_group   1 for the first instance under each name
 *
 * Allocated and filled by FUN_8c0c1de8 (the DYNO sub-parser), completed by
 * FUN_8c0c0d4c's third spawn loop (which writes +0x04), reset to empty by
 * FUN_8c094e6c on level teardown, and read back by exactly three lookups:
 *
 *      FUN_8c0567f8   id     -> object     (behind API[28])
 *      FUN_8c0568d8   object -> id         (behind API[31])
 *      FUN_8c056848   node name -> object
 *
 * This is what makes API[28]/get_object_by_gamedata_id resolve: its argument
 * is a DYNO id, not an objman slot. Before this registry existed the handler
 * had nothing to map onto and returned "no object" at all 718 corpus sites.
 *
 * Handle convention differs from the DC on purpose. FUN_8c0567f8 returns 0
 * when an id is absent, because on the DC every real object is a non-null
 * pointer; here handles are objman slot indices and slot 0 is Jack, so 0
 * would be a valid object. Both lookups return -1 for "not found", matching
 * the value API[28] already pushed. */

/* Drop every record. FUN_8c094e6c's `DAT_8c14b0ac = 0; _DAT_8c23556c = 0`.
 * Does NOT destroy the spawned objects -- objman_clear() owns those. */
void agd_dyno_reset(void);

/* FUN_8c09934a's tail, shared by the DYNO loop and API[14]: instantiate
 * every script the object's .AOB names (ASLF tag), link each one and hand
 * it event 1 with the object.  Returns the number attached; *missing (may
 * be NULL) is incremented per name the archive lacks. */
struct GameObject;
int agd_attach_type_scripts(struct GameObject *obj, const char *label, int *missing);

/* Spawn one GameObject per DYNO instance and register id -> slot.
 * Port of FUN_8c0c0d4c's third spawn loop. Returns the number of records
 * registered (spawned or not -- a record whose model is missing is still
 * registered, with handle -1, exactly as the DC registers the id before the
 * spawn call decides anything). Replaces any previous contents. */
int agd_dyno_spawn_all(const AgdFile *file);

/* FUN_8c0567f8: id -> objman slot, or -1. */
int agd_dyno_object_from_id(int id);

/* (1746) record n of the registry in file order -> objman slot, or -1: API[401]
 * reads DAT_8c14b0ac + n * 12 directly instead of searching for an id. */
int agd_dyno_object_at(int index);

/* FUN_8c0568d8: objman slot -> id, or -1. */
int agd_dyno_id_from_object(int handle);

/* Number of registered records (0 outside a loaded room). */
int agd_dyno_record_count(void);

/* ---------------------------------------------------------------------------
 * DOOR and ITEM runtime tables -- FUN_8c0c0d4c's first and second spawn loops.
 *
 * The AGD loader on the DC runs three spawn loops back to back, one per table.
 * Only the third (DYNO, above) was implemented here; doors and items were
 * parsed into AgdFile and then never spawned, so no level of this port has ever
 * had a door as an object and API[344]/[345] had nothing to look up. Ground
 * truth for everything below is FUN_8c0c0d4c plus the two section readers
 * (FUN_8c0c1c10 for DOOR, FUN_8c0c19d0 for ITEM) and FUN_8c055084 (door
 * post-spawn init).
 *
 * DC DOOR record, 0x2c bytes, base DAT_8c14b0a0, end _DAT_8c233ea8:
 *   +0x00 u16  door id            (the value API[344] returns)
 *   +0x02 u8   motion class (file `field2`; 0 = SWING, 1 = sliding -- (1048))
 *   +0x03 u8   1 on the first instance of a name group, cleared by
 *              FUN_8c055084 and reused from then on as "motion in progress"
 *   +0x04 u8   axis bool computed at init from the model's own AABB
 *   +0x06 u16  slide start        (file `extra[0]`, class 0 only)
 *   +0x08 u16  slide end          (file `extra[1]`, class 0 only)
 *   +0x0a u16  rotation amount    (file `field_a`)
 *   +0x0c u32  spawned object     (what API[344] matches on, API[345] returns)
 *   +0x10 f32  motion rate per frame   -- overlaps the position below
 *   +0x14 f32  motion current value    -- overlaps the position below
 *   +0x10 12B  world position, read by the spawn loop and then overwritten by
 *              the two motion floats. Modelled as separate fields here: the
 *              position is only ever read once, at spawn.
 *   +0x1c s16  motion duration in frames
 *   +0x1e u16  initial-state flags (file `fieldX`)
 *
 * DC ITEM record, 0x0c bytes, base DAT_8c150dec, end DAT_8c150df0:
 *   +0x00 u32  item type id
 *   +0x04 u16  file `field2`
 *   +0x06 u8   file `field1`
 *   +0x07 u8   placement class, computed at load from condition-flag bank
 *              0x50 -- see agd_item_spawn_all()
 *   +0x08 u32  spawned object (what API[320] matches on)
 * Positions live in a parallel 0xc-byte array, not in the record.
 */

/* Build "OBJECT\<prefix><name>.AOB" and check it exists in the mounted
 * archive, falling back to the basename. The DC's own shape: FUN_8c0c0d4c
 * hands "Doors\"/"Items\" to the generic resource opener, and the radar-map
 * system does the same with "Maps\"/"IngameMenu\". Returns 1 and fills `out`
 * on success. */
int agd_resolve_object_model(const char *prefix, const char *name,
                             char *out, size_t out_size);

/* Drop both tables. Does not destroy the spawned objects -- objman_clear()
 * owns those, exactly as with agd_dyno_reset(). */
void agd_door_reset(void);
void agd_item_reset(void);

/* Spawn one GameObject per DOOR / ITEM instance and register it.
 * Ports FUN_8c0c0d4c's first and second spawn loops. Return the number of
 * records registered (a record whose model is missing is still registered,
 * with handle -1). Replace any previous contents. */
int agd_door_spawn_all(const AgdFile *file);
int agd_item_spawn_all(const AgdFile *file);

/* ---- LOAT: the "look-at" point runtime table (DC 0x8C242200) ----------
 *
 * Producer ground-truthed 2026-08-21: FUN_8c0c1864, the AGD LOAT parser
 * ("ERROR: Version mismatch of lookat format!"), called only from the AGD
 * loader FUN_8c0c0d4c. Record is 0x14 bytes -- 3 floats world position, the
 * file's u16 radius SQUARED, and one per-frame runtime float. Condition-flag
 * bank 0x40 bit i is the one-shot "initialised" guard, bank 0x30 bit i the
 * live enabled flag. See agd_loader.c for the full writeup. */
int  agd_loat_register_all(const AgdFile *file);
void agd_loat_reset(void);
int  agd_loat_count(void);
const float *agd_loat_pos(int i);
float agd_loat_radius_sq(int i);
int  agd_loat_enabled(int i);
void agd_loat_set_enabled(int i, int on);
/* Record +0x10, the per-frame fade state FUN_8c082e68 drives. 0 = fully
 * visible, 1 = faded out / not drawn. Owned by src/loat_marker.c. */
float agd_loat_runtime(int i);
void  agd_loat_set_runtime(int i, float v);

/* FUN_8c025e34 / API[269]: clear look-at point `idx` unless a live item still
 * stands EXACTLY at its coordinates. Returns 1 if cleared. */
int  agd_loat_verify_taken(int idx);

/* FUN_8c055554 -- objman slot -> door id, or -1.  This is API[344]. */
int agd_door_id_from_object(int handle);

/* FUN_8c055508 + `+0xc` -- door id -> objman slot, or -1.  This is API[345]. */
int agd_door_object_from_id(int id);

/* (1042) FUN_8c055084's DOOR +0x04: 1 = wider in x than in z (the hero
 * passes along z), 0 = the other way, -1 = unknown. */
int agd_door_axis(int id);

/* FUN_8c08ffba -- objman slot -> ITEM-table *index*, or -1.  This is API[320].
 * Note the asymmetry with doors, which is real and not a transcription slip:
 * the door lookup returns a stored id field, the item lookup returns the
 * record's array index (the DC divides the byte offset by the 0xc stride). */
int agd_item_index_from_object(int handle);

/* Arm a door's motion.  FUN_8c0552c0 (forward, API[338]) and FUN_8c0553e4
 * (reverse, API[339]).  `duration` is in frames; <= 0 is clamped to 1 by the
 * DC, and 0 additionally means "apply instantly". Return 1 if the door was
 * armed, 0 if it was not found, already moving, or gated out by its bank-0
 * condition flag. */
int agd_door_move_forward(int id, int duration);
int agd_door_move_reverse(int id, int duration);

/* Advance every armed door by one frame.  Called from the ASB per-frame pass. */
void agd_door_tick(void);

/* Current motion value of a door, or 0 if it has none.  Exposed because the
 * value is real, ground-truthed state that this port cannot yet turn into a
 * transform -- see the note in agd_door_tick(). */
float agd_door_value(int id);

/* FUN_8c08ff98 -- ITEM index -> objman slot, or -1.  This is API[321], and the
 * forward direction of agd_item_index_from_object(). */
int agd_item_object_handle(int index);

/* FUN_8c090010 -- give every live item the level's own script, which is how an
 * item becomes reachable by script events at all.  Returns the number linked;
 * idempotent, so a caller without a sharp "entered gameplay" edge may retry. */
int agd_item_link_script(int script_slot);

/* (1046) FUN_8c0558a0 -- the same for every door (no state stamp). */
int agd_door_link_script(int script_slot);

/* FUN_8c056798 -- (743) dasselbe fuer die DYNO-Saetze mit Flaggenbit 1
 * (Wert 2), den interaktiven. Die DC ruft beide aus FUN_8c095274 heraus.
 * Ohne diesen Aufruf findet obj_use.c nichts: benutzbar ist ein Objekt nur,
 * wenn eines seiner Skripte einen Ereignis-6-Handler traegt. */
int agd_dyno_link_script(int script_slot);

/* HH_AGD_TEST=1 -- round-trip both lookups against the live tables. */
void agd_registry_selftest(void);

int agd_door_record_count(void);

/* (687) FUN_8c0dcc50's Continue walks: doors placed + FUN_8c055084 again
 * (call AFTER the flag banks are restored), items visible again.  Both
 * return how many they touched. */
int agd_door_reinit_all(void);
void agd_item_mark_taken(int index);   /* (1519) */
int agd_item_revive_all(void);
/* The ITEM record's own type id (DC +0x00) and quantity (DC +0x04, signed).
 * Mode 15's focus step reads exactly these two and hands them to add_item --
 * see asb_api.c's asb_focus_step_frame(). Returns 0 on a bad index. */
int agd_item_record_type_id(int index, int *out_qty);

int agd_item_record_count(void);

#endif

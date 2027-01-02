#ifndef HH_ASB_VM_H
#define HH_ASB_VM_H

#include <stdint.h>
#include <stddef.h>
#include "act_loader.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Stack depth limit per script */
#define ASB_STACK_SIZE  64
/* Maximum active scripts */
#define ASB_MAX_SCRIPTS 128

/*
 * ASB script instance (mirrors DC struct at 0xa8 bytes).
 *
 * File format (reverse-engineered via FUN_8c0dc278 / FUN_8c0ce51a):
 *   u32 magic          = 0x0244
 *   u32 instr_count    instructions following
 *   u32 data1_size     mutable frame-A size (bytes)
 *   u32 jumptable_count event handler entries
 *   [instr_count × {u32 opcode, u32 operand}]
 *   [data1_size bytes]  frame-A initial data
 *   [data2: everything up to jump table]  frame-B constants/strings
 *   [jumptable_count × {u32 event_type, u32 instr_index}]
 */

typedef struct asb_script {
    /* Parsed script metadata */
    char     *name;          /* script name (owned, strdup'd) */
    uint32_t  script_class;  /* header field2: 0=level, 1/35=action, 7=system, 36=DSO object */

    /* Instruction stream */
    uint32_t  instr_count;
    uint8_t  *instr_buf;     /* instr_count × 8 bytes {u32 op, u32 arg} */

    /* Data frames */
    uint32_t  data1_size;    /* bytes of frame_a pre-initialiser in file (= script_class for DSOs) */
    uint8_t  *frame_a;       /* mutable local variable frame (heap-alloc'd, zero-init + pre-init) */
    uint8_t  *frame_b;       /* constant/mutable data (strings, runtime state) — points into raw_data,
                                or into the first-loaded instance's ("template") raw_data: (636) */
    uint32_t  data2_size;    /* bytes at frame_b */

    /* Jump table: {u32 event_type, u32 instr_index}  per entry */
    uint32_t  jumptable_count;
    uint8_t  *jumptable;     /* jumptable_count × 8 bytes, points into raw_data */

    /* Execution state */
    uint8_t  *pc;            /* current instruction pointer (into instr_buf) */
    uint32_t  event_arg0;    /* EVENT_ARG(0) value */
    uint32_t  event_arg1;    /* EVENT_ARG(1) value */
    int       active;        /* non-zero while script is running */
    int       yielded;       /* set when YIELD encountered; cleared on next dispatch */
    int32_t   sleep_remaining; /* frames left to skip before resuming (set by API[426]) */

    /* Value stack (int/float union — both stored as u32 bits) */
    uint64_t  stack[ASB_STACK_SIZE];  /* 64-bit slots so pointer refs fit on PC */
    int       stack_top;

    /* Raw file buffer (owned, free'd on destroy) */
    uint8_t  *raw_data;
    size_t    raw_size;

    /* (637) Continuations.  FUN_8c0dc278 runs a handler INSIDE the caller
     * and then restores the interrupted body.  When a handler fired into a
     * script that was mid-body (sleeping, blocked, or simply running) stops
     * short of its YIELD -- a blocking API, a sleep -- the body cannot be
     * restored yet; it is parked here and resumed when the handler's YIELD
     * finally comes (asb_script_execute pops it).  See asb_fire.c. */
    struct asb_cont {
        uint8_t *pc;
        uint32_t arg0, arg1;
        int      stack_top;
        int32_t  sleep_remaining;
        int      active;
    } cont[4];
    int cont_count;
    uint8_t *api_pc;      /* (2005) the CALL_API this script is inside of, or NULL */
} asb_script_t;

/* Script manager */
typedef struct {
    asb_script_t *scripts[ASB_MAX_SCRIPTS];
    int           count;
} asb_manager_t;

/* API function pointer type (used by g_asb_api_table in asb_api.c) */
typedef void (*asb_api_fn)(asb_script_t *s);

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

/* Load an ASB script from memory (data = raw file bytes).
 * Returns NULL on parse error. */
asb_script_t *asb_script_load(const uint8_t *data, size_t size, const char *name);

void          asb_script_destroy(asb_script_t *s);

/* Dispatch an event to a script (sets PC if the event has a handler).
 * arg0/arg1 become EVENT_ARG(0) and EVENT_ARG(1).
 * Returns 1 if the event was handled (handler found), 0 otherwise. */
int  asb_script_dispatch(asb_script_t *s, uint32_t event_type,
                         uint32_t arg0, uint32_t arg1);

/* Execute the script until it YIELDs or finishes.
 * Call after asb_script_dispatch() or each game tick for active scripts. */
void asb_script_execute(asb_script_t *s);

/* (637) The instruction loop alone, from the current PC to the next YIELD,
 * without the block/sleep/parked gates asb_script_execute() applies.  This
 * is what a fired handler runs through (asb_script_fire in asb_fire.c) --
 * the ROM's FUN_8c0ce44c does not consult any of those gates either. */
void asb_script_run_handler(asb_script_t *s);
void asb_script_run_fired_handler(asb_script_t *s);   /* (705) sleep does not stop it */

/* Stack helpers (used by API functions) */
int32_t  asb_pop_int(asb_script_t *s);
float    asb_pop_float(asb_script_t *s);
void    *asb_pop_ref(asb_script_t *s);
void     asb_push_int(asb_script_t *s, int32_t v);
void     asb_push_float(asb_script_t *s, float v);
void     asb_push_ref(asb_script_t *s, const void *p);  /* push 64-bit pointer */

/* Scene state (maintained by API[143]) */
int           asb_get_game_state(void);

/* Script manager reference — set by game_main.c so api_162 can dispatch events */
void          asb_set_manager(asb_manager_t *m);
asb_manager_t *asb_get_manager(void);

/* Print the CALL_API census collected when ASB_CENSUS=1 is set. No-op
 * otherwise. See asb_vm.c for what it measures and why. */
void asb_census_report(void);  /* for the debug overlay's script list */

/* Player object slot (set by level init, returned by API[14]) */
void          asb_set_player_slot(int slot);
int           asb_get_player_slot(void);

/* 3D-audio listener attach-mode override (API[381]-[384]). Returns 1 and
 * fills pos/fwd/up (each float[3]) if a script override is active, 0 if
 * the caller should keep the listener on the camera (default mode). */
int           asb_get_audio_listener_override(float *pos, float *fwd, float *up);

/* Ambience-zone .ACT BSP-tree grid (loaded by API[226]). Returns -1 if no
 * tree is currently loaded, else the classified leaf value for `pos`. */
int           asb_ambience_zone_classify(const float pos[3]);
int           asb_ambience_zone_present(void);

/* Per-frame ambience-zone event dispatcher -- classifies `pos` each frame
 * against the same tree and fires ASB event 9 (in-zone, arg=zone id, every
 * frame while nonzero) / event 10 (left-zone, arg=old zone id, on change)
 * to every loaded script, mirroring FUN_8c04ec14's ambience-zone half. Call
 * once per frame with the player/camera position. */
void          asb_ambience_zone_dispatch_events(const float pos[3]);
void          asb_listener_zone_dispatch_events(const float pos[3]);   /* (640) FUN_8c04ef1c */

/* 4th .ACT tree (API[464]). Returns -1 if no tree loaded, else the
 * classified leaf value for `pos`. */
int           asb_actionpoint_zone_classify(const float pos[3]);

/* Per-frame ActionPoint-zone event dispatcher -- fires ASB event 0x17
 * (arg=zone id) every frame `pos` classifies to a non-zero zone,
 * mirroring FUN_8c04ec14's DAT_8c148ce8 half. Call once per frame with
 * the player/camera position, alongside the two dispatchers above. */
void          asb_actionpoint_zone_dispatch_events(const float pos[3]);

/* Room-trigger grid array (loaded by API[295], up to 8 slots). Returns -1
 * if grid_index is out of range or not loaded, else the classified leaf
 * value for `pos`. */
int           asb_trigger_grid_classify(int grid_index, const float pos[3]);

/* Per-frame automatic room-trigger detector (the room-trigger half of
 * FUN_8c04ec14). Call once per frame with the player/camera position --
 * transitions the current room via the same core enter_room() uses if
 * `pos` falls into any registered trigger point's grid cell. */
void          asb_room_check_triggers(const float pos[3]);

/* Real ray/segment-vs-tree query against the main world-collision .ACT
 * mesh (loaded by API[218]). Returns 1 and fills *out on a hit (nearest
 * along the segment), 0 if no tree is loaded or nothing is hit. */
int           asb_collision_query_segment(const float a[3], const float b[3], ActHit *out);
void          asb_collision_room_tier(int on);   /* (699) GBSP ground + crates for characters only */
void          asb_enemy_post_all(uint32_t bits);
/* (668) the checkpoint (FUN_8c0dc9a8 / FUN_8c0dcc50): save at level entry
 * and from API[58]; restore = the Game Over screen's "Continue" */
void          asb_checkpoint_save(void);
void          asb_checkpoint_refresh_on_start(void);   /* (1520) */
int           asb_checkpoint_bomb_continue(void);                /* (1775) 1 = level change to S52_FA staged */
void          asb_checkpoint_keep_flags(void);   /* (1880) */
int           asb_checkpoint_restore(void);      /* 0 = nothing saved */   /* (667) FUN_8c05cb68: one message to every enemy */
int           asb_camera_query_segment(const float a[3], const float b[3], ActHit *out);   /* (656) the _cam layer */
int           asb_dec_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);   /* (1257) _dec, ROM walk */
int           asb_dec_query_segment_mode3(const float a[3], const float b[3], unsigned mask, ActHit *out);   /* (2080) _dec + GBSP ground */
const ActTree *asb_collision_tree(void);   /* (1273) NULL without _col */
int           asb_collision_sphere_rom(const float c[3], float r, unsigned mask);   /* (1256) FUN_8c0440b0 */
int           asb_collision_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);   /* (1255) _col, ROM walk */
int           asb_camera_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);   /* (1254) ROM walk, mode 1/2 */
int           asb_camera_tree_present(void);                                                /* (710) DAT_8c148ce4 != 0 */

/* Line-of-sight test: is the segment a->b unobstructed by world geometry?
 * Ground-truthed from FUN_8c09d03c/FUN_8c09d14c (the DC's stealth/
 * detection check). Returns 1 if clear (or if no collision tree is
 * loaded), 0 if blocked. */
int           asb_line_of_sight(const float a[3], const float b[3]);
int           asb_shot_line_clear(const float a[3], const float b[3]);   /* (1264) _dec, 0x1000, one-sided */
int           asb_enemy_sight_line(const float a[3], const float b[3]);   /* (652)/(1253) _dec, 0x400, ROM mode 1 */
int           asb_enemy_sight_line_bodies(const float a[3], const float b[3], int self);   /* (1972) + moving bodies (FUN_8c11658c) */

/* Trigger zones (registered by API[480]) */
typedef struct {
    const char *label;     /* pointer into script frame_b (valid while level loaded) */
    float min_x, min_y, min_z;
    float max_x, max_y, max_z;
} AsbTriggerZone;

#define ASB_MAX_TRIGGER_ZONES 32
extern AsbTriggerZone g_asb_trigger_zones[ASB_MAX_TRIGGER_ZONES];
extern int            g_asb_trigger_zone_count;
void                  asb_trigger_zones_reset(void);

/* NPC objects spawned by API[368] during action-script execution */
extern int g_asb_script_spawns;

/* Enemy model registry — populated from ENEMIES.AHF at level init */
void asb_clear_enemy_models(void);
void asb_register_enemy_model(const char *path);

/* Global entity name→handle registry (API[199] write / API[366] read) */
void asb_entity_registry_clear(void);

/* Global bitfield table (API[272] set, API[273] test) — 256 IDs × 32 bits each.
 * Scripts use this for cross-script persistent flags (e.g., bitfield 134). */
#define ASB_FLAG_TABLE_SIZE 256
extern uint32_t g_asb_flags[ASB_FLAG_TABLE_SIZE];
void asb_flags_reset(void);

/* Runtime CALL_API trace ring buffer for the debug overlay (Phase 9 —
 * separate from the compile-time ASB_TRACE stderr logging above: this one
 * is always compiled in, but only populated while enabled, so it costs
 * nothing when the overlay is closed). */
void asb_set_trace_overlay_enabled(int on);
int  asb_get_trace_overlay_enabled(void);
/* Copies up to max_lines of the most recent trace entries (oldest of the
 * selected window first) into out[][line_len]; returns the count copied. */
int  asb_get_trace_lines(char out[][96], int max_lines);

/* Manager */
void          asb_manager_init(asb_manager_t *m);
asb_script_t *asb_manager_load(asb_manager_t *m, const uint8_t *data,
                                size_t size, const char *name);
void          asb_manager_dispatch_all(asb_manager_t *m, uint32_t event_type,
                                       uint32_t arg0, uint32_t arg1);
void          asb_manager_execute_all(asb_manager_t *m);
void          asb_manager_clear(asb_manager_t *m);

#ifdef __cplusplus
}
#endif

/* (1101) per-bone hook for object.c: an enemy's reload layer (slots 0..14) */
struct GameObject;
void asb_enemy_pose_bone(const struct GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw);
float asb_enemy_gait_hip(const struct GameObject *obj, float h);   /* (1700) hip height of the mixed gait */

#endif /* HH_ASB_VM_H */

#include "shadow_volume.h"
#include "asb_vm.h"
#include "video_mode.h"   /* (1542) */
#include "asb_fire.h"
#include "music_fade.h"
#include "obj_tween.h"
#include "world_sensors.h"
#include "redfight.h"
#include "deck_boss.h"
#include "laser_gate.h"
#include "ship_puzzle.h"
#include "safe_puzzle.h"
#include "enemy_alert.h"
#include "leila_help.h"
#include "room_spawn.h"
#include "particle_fx.h"
#include "projectile.h"
#include "asb_level.h"
#include "lighting.h"
#include "aob_loader.h"
#include "mine_pool.h"
#include "grenade_pool.h"
#include "decoy_pool.h"
#include "missile_pool.h"
#include "greywolf_cannon.h"
#include "adam2_weapons.h"
#include "adam3_finale.h"
#include "adam1_pipes.h"
void asb_adam_armour_tick(void); void asb_adam_armour_reset(void);
#include "rigid_body.h"
#include "agd_loader.h"
#include "anim_state.h"
#include "crate_push.h"
#include "race_track.h"
#include "bike.h"
#include "race_gate.h"
#include "licence_test.h"
#include "ui_marker.h"
#include "inventory.h"
#include "document_db.h"
#include "licence.h"
#include "counter_widget.h"
#include "game_mode.h"
#include "camera_script.h"
#include "interaction_mode.h"
#include "puzzle_input.h"
#include <time.h>
#include "music.h"
#include "object_type.h"
#include "ped_path.h"
#include "traffic.h"
#include "seq_loader.h"
#include "positional_audio.h"
#include "audio64.h"
#include "seq_puzzle.h"
#include "ui_text.h"
#include "map_hud.h"
#include "hud_gauge.h"
#include "player_hp.h"
#include "hero_input.h"
#include "fmv_player.h"
#include "hud_radar.h"
#include "player_control.h"
#include "camera.h"
#include "object.h"
#include "kamui2.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <stdio.h>

/* ------------------------------------------------------------------ */
/* Forward declarations for the 619-entry API dispatch table           */
/* ------------------------------------------------------------------ */
typedef void (*asb_api_fn)(asb_script_t *s);
extern const asb_api_fn g_asb_api_table[619];

/* ------------------------------------------------------------------ */
/* Runtime CALL_API trace ring buffer (debug overlay)                  */
/* ------------------------------------------------------------------ */
#define ASB_TRACE_RING_CAP 32
static char s_trace_ring[ASB_TRACE_RING_CAP][96];
static int  s_trace_head  = 0;  /* next write index */
static int  s_trace_count = 0;
static int  g_asb_trace_overlay_enabled = 0;

void asb_set_trace_overlay_enabled(int on) { g_asb_trace_overlay_enabled = on; }
int  asb_get_trace_overlay_enabled(void)   { return g_asb_trace_overlay_enabled; }

static void asb_trace_push(const char *line)
{
    snprintf(s_trace_ring[s_trace_head], sizeof(s_trace_ring[0]), "%s", line);
    s_trace_head = (s_trace_head + 1) % ASB_TRACE_RING_CAP;
    if (s_trace_count < ASB_TRACE_RING_CAP) s_trace_count++;
}

int asb_get_trace_lines(char out[][96], int max_lines)
{
    int n = s_trace_count < max_lines ? s_trace_count : max_lines;
    int first = (s_trace_head - n + ASB_TRACE_RING_CAP) % ASB_TRACE_RING_CAP;
    for (int i = 0; i < n; i++) {
        int idx = (first + i) % ASB_TRACE_RING_CAP;
        snprintf(out[i], 96, "%s", s_trace_ring[idx]);
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* ASB file constants                                                  */
/* ------------------------------------------------------------------ */
#define ASB_MAGIC 0x0244u

/* ------------------------------------------------------------------ */
/* Stack helpers                                                       */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* CALL_API census (ASB_CENSUS=1 in the environment)                    */
/* ------------------------------------------------------------------ */
/* Counts every CALL_API actually executed, split by whether the calling
 * script's name looks like a level script or a prop/object script.
 *
 * Why the split: 43.9% of the corpus's CALL_API sites live in scripts that
 * are not level scripts (todo.md (263)), and until the ASLF work in (265)
 * none of those ever ran here. Every ranking this project has used to pick
 * what to implement next sorted by *corpus* frequency, which mixes calls
 * that can happen today with calls that cannot. This census measures what
 * actually executes instead.
 *
 * Off unless ASB_CENSUS=1, and it only counts -- no behaviour change. */
#define ASB_CENSUS_N 619
static int  s_census_on = -1;
static long s_census_level[ASB_CENSUS_N];
static long s_census_prop[ASB_CENSUS_N];

/* A headless run is normally ended with a timeout, i.e. SIGTERM, so
 * game_shutdown() never runs and the report would be lost -- hence the
 * handler.
 *
 * It only raises a flag. Printing from the handler was tried and does not
 * work: fprintf() is not async-signal-safe, and interrupting a print already
 * in progress truncated the report to a handful of lines (first the whole
 * per-API table went missing, then all but five of its rows). The next
 * CALL_API dispatch sees the flag and reports from normal context, where
 * stdio is sound. */
static volatile sig_atomic_t s_census_quit = 0;

static void census_signal(int sig)
{
    s_census_quit = (sig == SIGINT) ? 130 : 143;
}

static int census_enabled(void)
{
    if (s_census_on < 0) {
        const char *e = getenv("ASB_CENSUS");
        s_census_on = (e && *e && *e != '0') ? 1 : 0;
        if (s_census_on) {
            signal(SIGTERM, census_signal);
            signal(SIGINT,  census_signal);
        }
    }
    return s_census_on;
}

/* A prop script is one whose name starts with DSO_, or is one of the three
 * item scripts that carry no prefix. Everything else counts as level-side.
 * Deliberately a name test and not a "was this reached via linked_scripts"
 * test: a prop script can fire events at other scripts, and attributing
 * those to the prop would overstate the case. */
static int name_is_prop_script(const char *n)
{
    if (!n) return 0;
    const char *b = strrchr(n, '\\');
    b = b ? b + 1 : n;
    const char *f = strrchr(b, '/');
    if (f) b = f + 1;
    return (strncasecmp(b, "DSO_", 4) == 0) ||
           (strncasecmp(b, "GRENADE",  7) == 0) ||
           (strncasecmp(b, "MINE",     4) == 0) ||
           (strncasecmp(b, "DECOY",    5) == 0);
}

/* Per-script call totals. A flat table is enough: a level has well under 64
 * scripts loaded, and this only exists while ASB_CENSUS=1. */
#define ASB_CENSUS_SCRIPTS 256
static char s_census_sname[ASB_CENSUS_SCRIPTS][64];
static long s_census_scount[ASB_CENSUS_SCRIPTS];
static int  s_census_snum = 0;

static void census_note_script(const char *n)
{
    if (!n) n = "(unnamed)";
    const char *b = strrchr(n, '\\');
    b = b ? b + 1 : n;
    for (int i = 0; i < s_census_snum; i++)
        if (strcmp(s_census_sname[i], b) == 0) { s_census_scount[i]++; return; }
    if (s_census_snum >= ASB_CENSUS_SCRIPTS) return;
    snprintf(s_census_sname[s_census_snum], sizeof(s_census_sname[0]), "%s", b);
    s_census_scount[s_census_snum] = 1;
    s_census_snum++;
}

void asb_census_report(void)
{
    if (!census_enabled()) return;
    /* Both the signal handler and game_shutdown() call this, and a normal exit
     * runs neither exclusively -- print once. */
    static int done = 0;
    if (done) return;
    done = 1;
    long tl = 0, tp = 0;
    int  nl = 0, np = 0;
    for (int i = 0; i < ASB_CENSUS_N; i++) {
        tl += s_census_level[i]; tp += s_census_prop[i];
        if (s_census_level[i]) nl++;
        if (s_census_prop[i])  np++;
    }
    fprintf(stderr, "\n[census] executed CALL_API: %ld from level scripts (%d distinct), "
            "%ld from prop scripts (%d distinct)\n", tl, nl, tp, np);

    for (int i = 0; i < ASB_CENSUS_N; i++)
        if (s_census_level[i] || s_census_prop[i])
            fprintf(stderr, "[census] API[%d] level=%ld prop=%ld\n",
                    i, s_census_level[i], s_census_prop[i]);
    /* The per-API table is the point of this census, so it goes out first and
     * is flushed before the per-script list: this runs from a signal handler
     * that ends in _exit(), and an earlier version put the script list first
     * and lost every API line to that exit. */
    fflush(stderr);

    for (int i = 0; i < s_census_snum; i++)
        if (s_census_scount[i] > 0)
            fprintf(stderr, "[census] script %-32s %ld\n",
                    s_census_sname[i], s_census_scount[i]);
    fflush(stderr);
}

/* Index of the CALL_API handler currently executing (set right before the
 * dispatch call in the interpreter loop below), so an underflow triggered
 * from inside an api_NNN function's pop can be attributed to it directly —
 * without this, "[asb] stack underflow in '<script>'" gives no hint which
 * of the 619 API handlers over-popped. -1 outside of a CALL_API dispatch
 * (e.g. the INT_ADD/INT_SUB opcodes have their own inline underflow checks
 * and don't go through here). */
static int32_t s_asb_current_api_index = -1;
static const char *s_asb_current_api_script;
const char *asb_current_api_script(void) { return s_asb_current_api_script; }   /* (1938) */

/* Read-only accessor so asb_api.c's own argument checks can name the handler
 * they were called from. Declared locally at that file's use site rather than
 * in asb_vm.h, which carries unrelated uncommitted work. */
int32_t asb_current_api_index(void)
{
    return s_asb_current_api_index;
}

int32_t asb_pop_int(asb_script_t *s)
{
    /* HH_CALL_API ruft Handler mit s == NULL (todo.md 536). Ohne diese
     * Zeile stirbt jeder Handler, der ueberhaupt etwas holt, und die
     * Sonde war damit nur fuer die argumentlosen brauchbar. Fuer echte
     * Skripte aendert sie nichts -- dort ist `s` nie NULL. */
    if (!s) return 0;
    if (s->stack_top <= 0) {
        fprintf(stderr, "[asb] stack underflow in '%s' (API[%d]) @instr %zu\n",
                s->name ? s->name : "?", s_asb_current_api_index,
                (size_t)(s->pc - s->instr_buf) / 8);
        return 0;
    }
    return (int32_t)(uint32_t)s->stack[--s->stack_top];
}

float asb_pop_float(asb_script_t *s)
{
    uint32_t bits = (uint32_t)asb_pop_int(s);
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

void *asb_pop_ref(asb_script_t *s)
{
    if (!s) return NULL;              /* siehe asb_pop_int */
    if (s->stack_top <= 0) {
        fprintf(stderr, "[asb] stack underflow in '%s' (API[%d]) @instr %zu\n",
                s->name ? s->name : "?", s_asb_current_api_index,
                (size_t)(s->pc - s->instr_buf) / 8);
        return NULL;
    }
    return (void *)(uintptr_t)s->stack[--s->stack_top];
}

void asb_push_int(asb_script_t *s, int32_t v)
{
    if (!s) return;                   /* siehe asb_pop_int */
    if (s->stack_top >= ASB_STACK_SIZE) {
        fprintf(stderr, "[asb] stack overflow in '%s'\n", s->name ? s->name : "?");
        return;
    }
    s->stack[s->stack_top++] = (uint64_t)(uint32_t)v;
}

void asb_push_float(asb_script_t *s, float v)
{
    uint32_t bits;
    memcpy(&bits, &v, 4);
    asb_push_int(s, (int32_t)bits);
}

void asb_push_ref(asb_script_t *s, const void *p)
{
    if (s->stack_top >= ASB_STACK_SIZE) {
        fprintf(stderr, "[asb] stack overflow in '%s'\n", s->name ? s->name : "?");
        return;
    }
    s->stack[s->stack_top++] = (uint64_t)(uintptr_t)p;
}

/* ------------------------------------------------------------------ */
/* Script load / destroy                                               */
/* ------------------------------------------------------------------ */

asb_script_t *asb_script_load(const uint8_t *data, size_t size, const char *name)
{
    if (!data || size < 16) return NULL;

    /* FILE LAYOUT -- CORRECTED 2026-07-25.
     *
     * The real sequential layout, ground-truthed against FUN_8c0ce51a (the
     * DC loader) and byte-exact-validated against all 297 corpus scripts
     * (zero leftover bytes on every one, max jump-table count 13):
     *
     *   u32 magic; u32 instr_count;
     *   [instr_count x {u32 op, u32 arg}]
     *   u32 data1_size; [data1_size bytes]
     *   u32 data2_size; [data2_size bytes]
     *   u8  jumptable_count; [jumptable_count x {u32 event_type, u32 instr_index}]
     *
     * This VM previously used a fixed 16-byte header instead -- the same bug
     * `tools/inspect_asb.py` was fixed for and which was never carried over
     * here. Consequences, all now gone:
     *
     *   - `instr_buf` started at real instruction 1, so every script silently
     *     skipped its own instruction 0 and read 8 bytes past the end of the
     *     instruction array as a bogus trailing instruction. (Jumps still
     *     landed correctly, because the `- 1` in the target arithmetic
     *     happened to cancel the shift out -- see below, those are now gone
     *     too.)
     *   - The u32 length prefixes were never skipped and data2's own prefix
     *     was never read at all, so `frame_b` pointed into the middle of the
     *     string block. Every string ref a script pushed came out truncated
     *     at the front by an arbitrary amount ('Gasstation\CarLift_Loop'
     *     arriving as 'ation\CarLift_Loop'), which is why resource lookups
     *     across the whole API surface failed on names that plainly exist.
     *   - `jtable_count` was read as a u32 from offset 12 (really
     *     instruction 0's operand) rather than as the u8 it is. */
    uint32_t magic, instr_count;
    memcpy(&magic,       data + 0, 4);
    memcpy(&instr_count, data + 4, 4);

    if (magic != ASB_MAGIC) {
        fprintf(stderr, "[asb] bad magic 0x%04x in '%s'\n", magic, name ? name : "?");
        return NULL;
    }

    size_t header_sz = 8;
    size_t instrs_sz = (size_t)instr_count * 8;

    size_t pos = header_sz + instrs_sz;
    if (pos + 4 > size) {
        fprintf(stderr, "[asb] truncated file '%s' (size=%zu)\n", name ? name : "?", size);
        return NULL;
    }
    uint32_t data1_size;
    memcpy(&data1_size, data + pos, 4);
    pos += 4;
    size_t data1_off = pos;
    pos += data1_size;

    if (pos + 4 > size) {
        fprintf(stderr, "[asb] truncated file '%s' (size=%zu)\n", name ? name : "?", size);
        return NULL;
    }
    uint32_t data2_size;
    memcpy(&data2_size, data + pos, 4);
    pos += 4;
    size_t data2_off = pos;
    pos += data2_size;

    if (pos + 1 > size) {
        fprintf(stderr, "[asb] truncated file '%s' (size=%zu)\n", name ? name : "?", size);
        return NULL;
    }
    uint32_t jtable_count = data[pos];
    pos += 1;
    size_t jtable_off = pos;

    if (jtable_off + (size_t)jtable_count * 8 > size) {
        fprintf(stderr, "[asb] truncated jump table in '%s' (size=%zu)\n",
                name ? name : "?", size);
        return NULL;
    }

    asb_script_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;

    /* Own a copy of the raw file */
    s->raw_data = malloc(size);
    if (!s->raw_data) { free(s); return NULL; }
    memcpy(s->raw_data, data, size);
    s->raw_size = size;

    s->name         = name ? strdup(name) : NULL;
    /* `script_class` is the u32 at offset 8. Under the old (wrong) header
     * model that was believed to be a header "field2"; it is really the
     * opcode of instruction 0. The value is unchanged either way, so the
     * one consumer -- src/game_main.c's `script_class == 36` DSO test -- keeps
     * working: 36 is 0x24, EVENT_ARG, and DSO object scripts do open with it.
     * Kept as-is rather than renamed because game_main.c carries unrelated
     * uncommitted work; the test is a valid heuristic, just not the field it
     * was thought to be. */
    s->script_class = instr_count > 0 ? *(const uint32_t *)(data + 8) : 0;
    s->instr_count  = instr_count;
    s->instr_buf    = s->raw_data + header_sz;
    s->data1_size   = data1_size;
    s->jumptable_count = jtable_count;

    /* Scan instructions for the largest ADDR_A offset so frame_a is never too small.
     * ADDR_A (0x22) pushes frame_a + operand; we need at least operand+4 bytes. */
    uint32_t max_addr_a = 0;
    for (uint32_t i = 0; i < instr_count; i++) {
        uint32_t op, arg;
        memcpy(&op,  s->raw_data + header_sz + i * 8,     4);
        memcpy(&arg, s->raw_data + header_sz + i * 8 + 4, 4);
        if (op == 0x22 && arg > max_addr_a)
            max_addr_a = arg;
    }
    size_t frame_a_need = (size_t)max_addr_a + 4;
    size_t frame_a_sz   = frame_a_need > 256 ? frame_a_need : 256;
    if (data1_size > frame_a_sz) frame_a_sz = data1_size;

    s->frame_a = calloc(1, frame_a_sz);
    if (!s->frame_a) { free(s->raw_data); free(s->name); free(s); return NULL; }
    if (data1_size > 0)
        memcpy(s->frame_a, s->raw_data + data1_off, data1_size);

    /* Frame B: the data2 block (strings and runtime state). */
    s->frame_b   = s->raw_data + data2_off;
    s->data2_size = data2_size;

    s->jumptable = s->raw_data + jtable_off;

    /* PC starts at first instruction */
    s->pc     = s->instr_buf;
    s->active = 1;

    return s;
}

static void asb_timer_slot_release(asb_script_t *s);
void asb_waiters_forget(const struct asb_script *s) __attribute__((weak));
void asb_level_tables_reset(void) __attribute__((weak));
static asb_script_t *g_imode_victim;

void asb_script_destroy(asb_script_t *s)
{
    if (!s) return;
    asb_timer_slot_release(s);
    if (g_imode_victim == s) g_imode_victim = NULL;
    if (asb_waiters_forget) asb_waiters_forget(s);       /* (1881) */
    free(s->frame_a);
    free(s->raw_data);
    free(s->name);
    free(s);
}

/* ------------------------------------------------------------------ */
/* Event dispatch (mirrors FUN_8c0ce44c)                              */
/* ------------------------------------------------------------------ */

int asb_script_dispatch(asb_script_t *s, uint32_t event_type,
                        uint32_t arg0, uint32_t arg1)
{
    if (!s) return 0;
    /* Scripts may have finished their startup body (active==0) but still respond
       to events via their jump table — allow dispatch unconditionally if a handler
       exists, then reactivate the script for that handler's run. */

    /* Always update event_arg0 so linear scripts (jtable_count=0) receive
     * zone-state and other per-frame args via EVENT_ARG opcode.
     * event_arg1 is only overwritten when a jump-table handler fires or when
     * api_162 explicitly dispatches a scripted event — this preserves pending
     * event_arg1 values across the per-frame (event=0) dispatch. */
    s->event_arg0 = arg0;

    for (uint32_t i = 0; i < s->jumptable_count; i++) {
        uint32_t ev, idx;
        memcpy(&ev,  s->jumptable + i * 8,     4);
        memcpy(&idx, s->jumptable + i * 8 + 4, 4);
        if (ev == event_type) {
            {   /* HH_EVENT_TRACE=1: every handler entry, with its args */
                static int tr = -1;
                if (tr < 0) { const char *e = getenv("HH_EVENT_TRACE"); tr = (e && e[0] == '1'); }
                if (tr) fprintf(stderr, "[asb] dispatch event 0x%x (%d, %d) -> '%s' instr %u (frame %u, pc %ld%s%s)\n",
                                event_type, (int)arg0, (int)arg1, s->name, idx, (unsigned)kmyGetFrameCount(),
                                (long)((s->pc - s->instr_buf) / 8), s->yielded ? ", parked" : "", s->active ? ", active" : "");
            }
            /* Jump-table and JMP/JMP_IF_Z operands are 0-based instruction
               indices. The `- 1` that used to be here was not a 1-based
               convention -- it cancelled out `instr_buf` pointing at real
               instruction 1 under the old header model, which is why jumps
               kept working while instruction 0 was being skipped. Both are
               fixed now, so the index is used directly.
               Handlers read event args via EVENT_ARG opcode (reads event_arg0
               stored in the script struct), so no pre-push is needed. */
            s->pc         = s->instr_buf + idx * 8;
            s->active     = 1;
            s->event_arg1 = arg1;
            s->yielded    = 0;
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Interpreter loop (mirrors FUN_8c0dc278 inner switch)               */
/* ------------------------------------------------------------------ */

/* Set by asb_api.c through asb_set_script_block_fn(); see asb_level.h. */
static int (*g_script_block_fn)(asb_script_t *) = NULL;

/* How many script slices the block predicate has actually swallowed. This is
 * the only thing that directly measures the suspension: comparing a subject's
 * PC does not, because a script parked on a YIELD does not advance whether it
 * is blocked or not -- which is exactly what the first attempt at this
 * measurement got wrong, and what its own control arm exposed. */
static unsigned long g_block_skips = 0;
unsigned long asb_block_skip_count(void) { return g_block_skips; }

static int g_level_start_pending = 0;   /* (635) event 7 owed to the level's scripts */

/* (633): script slices refused because the script sits on a YIELD with no
 * event having re-entered it. Counted so the new rule is measurable. */
static unsigned long g_yield_parked = 0;
unsigned long asb_yield_parked_count(void) { return g_yield_parked; }

void asb_set_script_block_fn(int (*fn)(asb_script_t *))
{
    g_script_block_fn = fn;
}

void asb_script_execute(asb_script_t *s)
{
    /* HH_SCRIPT_STATE=<Namensteil> -- eine Zeile je Bild ueber den Zustand
     * genau eines Skripts. Nur zum Messen. */
    {
        static int st = -1; static const char *want = NULL;
        if (st < 0) { want = getenv("HH_SCRIPT_STATE"); st = want ? 1 : 0; }
        if (st && s && s->name && strstr(s->name, want))
            fprintf(stderr, "[state] '%s' pc=%ld act=%d yld=%d sleep=%d blk=%d top=%d\n",
                    s->name, s->pc ? (long)((s->pc - s->instr_buf) / 8) : -1,
                    s->active, s->yielded, s->sleep_remaining,
                    (g_script_block_fn && g_script_block_fn(s)) ? 1 : 0, s->stack_top);
    }
    if (!s || !s->active) return;

    /* External suspension (the modal message box).  Checked ahead of the
     * sleep counter so a blocked script does not also burn its sleep frames
     * while it waits. */
    if (g_script_block_fn && g_script_block_fn(s)) { g_block_skips++; return; }

    /* API[426] sleep: count down one frame, skip execution while sleeping */
    if (s->sleep_remaining > 0) {
        s->sleep_remaining--;
        if (s->sleep_remaining > 0) return;
    }

    /* (633) A script that reached YIELD is PARKED until an event dispatch
     * puts its PC on a handler again. That is FUN_8c0dc278's whole model:
     * FUN_8c0ce44c looks the event up in the jump table, the loop runs to
     * the next 0x15, and the caller's PC is written back -- there is no
     * "continue after the YIELD next frame" anywhere in the ROM. This port
     * used to do exactly that, so every script ran ALL of its handlers in
     * file order, one YIELD per frame: HQ_4 went init -> event-9 block ->
     * event-13 block -> event-3 block (the chapter-skip exit: fade out, two
     * movies, level change) within three frames of loading.
     * HH_YIELD_FALLTHROUGH=1 restores the old behaviour for comparison. */
    if (s->yielded) {
        static int fallthrough = -1;
        if (fallthrough < 0) {
            const char *e = getenv("HH_YIELD_FALLTHROUGH");
            fallthrough = (e && e[0] == '1');
        }
        if (!fallthrough) { g_yield_parked++; return; }
        s->yielded = 0;
    }

    asb_script_run_handler(s);
}

/* (705) FUN_8c0dc278 runs a fired handler in its own loop `while (op !=
 * YIELD)`, which never looks at the sleep counter: API[426] inside a
 * handler only SETS it, the handler runs on to its YIELD, and the body
 * inherits the sleep afterwards.  LICENCE_A02's zone-1 handler is
 * `sleep 25; API[536](0, ...)` and fires every frame the hero stands in
 * the exit -- stopping at the sleep left CLEARED unreachable. */
static int s_fired_inline = 0;
/* (2053) The bodies already parked when a handler is fired belong to the body
 * it interrupts, not to it: its YIELD returns to asb_script_fire(), which puts
 * the interrupted body back (FUN_8c0dc278 restores the PC of ITS caller).
 * S27_HQ_3_AS: event 6 parked, event 8 (the keypad) waiting for the scene, and
 * event 30 went on with event 6 -- the end of the keypad's handler was lost, the
 * doors stayed open and the camera outside.  HH_FIRE_CONT_OLD=1 = alt. */
static int s_fired_base = 0;
/* (853) HH_SLEEP_RUN_ON=1: the (705) behaviour, a fired handler runs over
 * API[426]. Off by default. */
static int sleep_runs_on(void)
{
    static int v = -1;
    if (v < 0) v = (getenv("HH_SLEEP_RUN_ON") && getenv("HH_SLEEP_RUN_ON")[0] == '1');
    return v && s_fired_inline;
}

void asb_script_run_fired_handler(asb_script_t *s)
{
    int prev = s_fired_inline, prev_base = s_fired_base;
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_FIRE_CONT_OLD"); old = e && e[0] == '1'; }
    s_fired_inline = 1;
    s_fired_base = old ? 0 : s->cont_count;
    asb_script_run_handler(s);
    s_fired_inline = prev; s_fired_base = prev_base;
}

void asb_script_run_handler(asb_script_t *s)
{
    if (!s) return;
    /* Guard against null / past-end PC */
    uint8_t *instr_end = s->instr_buf + (size_t)s->instr_count * 8;

    /* Runaway-loop watchdog: a script whose bytecode contains a backward JMP
     * that never reaches YIELD would otherwise spin here forever (100% CPU,
     * the game frame never completes) — observed in practice as a script
     * hammering CALL_API/PUSH in a tight loop after its value stack desyncs
     * (e.g. once a dropped stack-overflow push means the bytecode's assumed
     * stack depth no longer matches reality), logging hundreds of "[asb]
     * stack overflow" lines per frame. Cap iterations per execute() call and
     * force a yield instead of hanging/spinning indefinitely. */
    int watchdog = 200000;

    while (s->pc && s->pc < instr_end) {
        if (--watchdog <= 0) {
            fprintf(stderr, "[asb] runaway loop in '%s' — forcing yield\n",
                    s->name ? s->name : "?");
            s->yielded = 1;
            return;
        }
        uint32_t op, arg;
        memcpy(&op,  s->pc,     4);
        memcpy(&arg, s->pc + 4, 4);

        /* Check for YIELD (0x15) or opcode 0x00 with no instr_count left */
        if (op == 0x15) {
            s->pc += 8; /* advance past YIELD so resume continues correctly */
            s->yielded = 1;
            /* (637) A handler that had interrupted a running body ends
             * here: put the body back (asb_vm.h, struct asb_cont) and
             * carry on with it in this same slice, as the ROM does when
             * FUN_8c0dc278 returns into it. */
            if (s->cont_count > (s_fired_inline ? s_fired_base : 0)) {
                struct asb_cont c = s->cont[--s->cont_count];
                s->pc              = c.pc;
                s->event_arg0      = c.arg0;
                s->event_arg1      = c.arg1;
                s->stack_top       = c.stack_top;
                s->sleep_remaining = c.sleep_remaining;
                s->active          = c.active;
                s->yielded         = 0;
                if (s->sleep_remaining > 0) return;
                if (g_script_block_fn && g_script_block_fn(s)) return;
                continue;
            }
            return;
        }

        switch (op) {
        /* ---- Literals ---- */
        case 0x00: /* PUSH_INT */
            asb_push_int(s, (int32_t)arg);
            break;
        case 0x01: { /* PUSH_FLT */
            float f;
            memcpy(&f, &arg, 4);
            asb_push_float(s, f);
            break;
        }
        case 0x02: /* POP_INT */
            asb_pop_int(s);
            break;

        /* ---- Dereference ---- */
        case 0x03: { /* DEREF_INT */
            void *p = asb_pop_ref(s);
            int32_t v = 0;
            if (p) memcpy(&v, p, 4);
            asb_push_int(s, v);
            break;
        }
        case 0x04: { /* DEREF_FLT */
            void *p = asb_pop_ref(s);
            float f = 0.0f;
            if (p) memcpy(&f, p, 4);
            asb_push_float(s, f);
            break;
        }

        /* ---- Control flow ---- */
        case 0x05: { /* JMP_IF_Z  (operand = 0-based target instruction index) */
            int32_t cond = asb_pop_int(s);
            if (cond == 0)
                s->pc = s->instr_buf + (size_t)arg * 8 - 8; /* -8 before advance */
            break;
        }
        case 0x06: /* JMP  (operand = 0-based target instruction index) */
            s->pc = s->instr_buf + (size_t)arg * 8 - 8; /* -8 before advance */
            break;

        /* ---- API call ---- */
        case 0x07: { /* CALL_API */
            if (g_asb_trace_overlay_enabled) {
                size_t pc_idx = (size_t)(s->pc - s->instr_buf) / 8;
                char line[96];
                snprintf(line, sizeof(line), "%-16.16s @%4zu API[%3u] stk=%d",
                         s->name ? s->name : "?", pc_idx, arg, s->stack_top);
                asb_trace_push(line);
            }
#ifdef ASB_TRACE
            {
                size_t pc_idx = (size_t)(s->pc - s->instr_buf) / 8;
                fprintf(stderr, "[asb] %-28s @%4zu  API[%3u]  stk=%d [",
                        s->name ? s->name : "?", pc_idx, arg, s->stack_top);
                int show = s->stack_top < 6 ? s->stack_top : 6;
                for (int _i = s->stack_top - show; _i < s->stack_top; _i++) {
                    uint32_t v = (uint32_t)s->stack[_i];
                    float fv; memcpy(&fv, &v, 4);
                    /* print as both int and float */
                    if (fv > -1e6f && fv < 1e6f && (fv != 0.0f || v == 0))
                        fprintf(stderr, " %g", (double)fv);
                    else
                        fprintf(stderr, " %d", (int32_t)v);
                }
                fprintf(stderr, " ]\n");
            }
#endif
            uint8_t *pc_before = s->pc;
            if (census_enabled() && s_census_quit) {
                asb_census_report();
                exit(s_census_quit);
            }
            if (census_enabled() && arg < ASB_CENSUS_N) {
                if (name_is_prop_script(s->name)) s_census_prop[arg]++;
                else                              s_census_level[arg]++;
                /* Per-script totals, so a runaway can be attributed to the
                 * script that runs it rather than to a whole category. */
                census_note_script(s->name);
            }
            /* (808) a fired handler inside a script whose BODY is blocked
             * (a cutscene, a movie) must run on: FUN_8c0ce44c consults no
             * gate.  Only a block this very call sets up stops it. */
            int blocked_before = (s_fired_inline && g_script_block_fn) ? g_script_block_fn(s) : 0;
            if (arg < 619 && g_asb_api_table[arg]) {
                s_asb_current_api_index = (int32_t)arg;
                s_asb_current_api_script = s->name;
                uint8_t *outer = s->api_pc;
                s->api_pc = s->pc;
                g_asb_api_table[arg](s);
                s->api_pc = outer;
                s_asb_current_api_index = -1;
            } else
                fprintf(stderr, "[asb] CALL_API %u out of range\n", arg);

            /* An API handler may re-enter asb_dispatch() on *this very script*
             * — API[162]/fire_event does exactly that — which points the PC at
             * the target handler's first instruction. The `s->pc += 8` at the
             * bottom of this loop would then step straight over it.
             *
             * Ground-truthed against S37_39_MALL_SEWER.ASB: its event-24
             * handler starts at instr 526 with `PUSH_INT 10`, feeding
             * `CALL_API 461` (init_actionpoint_pool) at 527. Tracing showed
             * `dispatch ev=24 -> instr 526 from_api=162` immediately followed
             * by execution resuming at 527 with an empty stack — the push was
             * skipped, the pool was created with capacity 0, and every later
             * register_actionpoint in that level failed with "pool full or
             * uninitialized (cap=0)". S37_39_MALL_{BAS,GAR,MF,SF}.ASB show the
             * same shape one instruction wider (two ADDR_B pushes feeding
             * CALL_API 464).
             *
             * So: if the handler moved the PC, honour it verbatim. This also
             * covers the JMP-like redirects any future API might perform. */
            if (s->pc != pc_before) {
                if (s->sleep_remaining > 0 && !sleep_runs_on()) return;
                /* (2046) ... or the handler this script fired at itself stands
                 * in a blocking call (scene, film, message box): its PC is
                 * already past that call.  Running on here gave S37_39_MALL_SHOP
                 * its text and fog of AFTER the scene before the scene began.
                 * HH_FIRE_BLOCK_OLD=1 = alt. */
                static int bold = -1;
                if (bold < 0) { const char *e = getenv("HH_FIRE_BLOCK_OLD"); bold = (e && e[0] == '1'); }
                if (!bold && g_script_block_fn && !blocked_before && g_script_block_fn(s)) { g_block_skips++; return; }
                continue;
            }

            /* If the API set sleep_remaining, yield immediately after this
             * instr. (853) Also in a fired handler: API[426] is a nested
             * game loop on the DC (FUN_8c073a3a), so the handler STANDS --
             * (705)'s "the handler runs on" was wrong. What kept A02's zone
             * handler from re-firing on the DC is the mode 0x11 the wait
             * runs in (no 0x10 zone pass), asb_sleep_mode_enter(). The
             * interrupted body is parked by asb_fire.c as before.
             * HH_SLEEP_RUN_ON=1 restores (705) for comparison. */
            if (s->sleep_remaining > 0 && !sleep_runs_on()) {
                s->pc += 8;
                return;
            }
            /* (634) Same for a blocking API: the DC blocks INSIDE the call
             * (movie, message box, interaction mode), so nothing after it
             * runs until it returns. The predicate was only consulted at
             * the top of the slice, which let the rest of the handler run
             * on in the same frame -- S06_13_MOVIE faded out and changed
             * level while its first film was still on screen. */
            if (g_script_block_fn && !blocked_before && g_script_block_fn(s)) {
                s->pc += 8;
                g_block_skips++;
                return;
            }
            break;
        }

        /* ---- Integer arithmetic ----
         * On 64-bit hosts, ADDR_A/ADDR_B push 64-bit pointers.  INT_ADD is
         * also used for pointer+offset arithmetic (e.g. array indexing into
         * frame_a).  Detect which operand is a pointer by checking for high
         * bits (> 32-bit), then sign-extend the integer offset. */
        case 0x08: { /* INT_ADD */
            if (s->stack_top < 2) {
                fprintf(stderr, "[asb] stack underflow in '%s' (INT_ADD)\n", s->name ? s->name : "?");
                asb_push_int(s, 0);
                break;
            }
            uint64_t bv = s->stack[--s->stack_top];
            uint64_t av = s->stack[--s->stack_top];
            uint64_t result;
            if (bv >> 32) {
                /* b is pointer, a is integer offset */
                result = bv + (uint64_t)(int64_t)(int32_t)(uint32_t)av;
            } else if (av >> 32) {
                /* a is pointer, b is integer offset */
                result = av + (uint64_t)(int64_t)(int32_t)(uint32_t)bv;
            } else {
                /* both are 32-bit integers */
                result = (uint64_t)(uint32_t)((int32_t)(uint32_t)av + (int32_t)(uint32_t)bv);
            }
            s->stack[s->stack_top++] = result;
            break;
        }
        case 0x0a: { /* INT_MUL */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, a * b);
            break;
        }
        case 0x0c: { /* INT_SUB */
            if (s->stack_top < 2) {
                fprintf(stderr, "[asb] stack underflow in '%s' (INT_SUB)\n", s->name ? s->name : "?");
                asb_push_int(s, 0);
                break;
            }
            uint64_t bv = s->stack[--s->stack_top];
            uint64_t av = s->stack[--s->stack_top];
            uint64_t result;
            if (av >> 32) {
                /* a is pointer, b is integer offset */
                result = av - (uint64_t)(int64_t)(int32_t)(uint32_t)bv;
            } else {
                result = (uint64_t)(uint32_t)((int32_t)(uint32_t)av - (int32_t)(uint32_t)bv);
            }
            s->stack[s->stack_top++] = result;
            break;
        }
        case 0x0e: { /* (1588) INT_DIV -- war als RAND_INT falsch gedeutet.
             * ROM FUN_8c0dc278 @0x8c0dc49c..: erster Pop (oben, b) -> r0,
             * zweiter (a) -> r1, __divls 0x8c123b38 (FID) = r1 / r0, Ergebnis
             * per FUN_8c0dc18a zurueck.  Dieselbe Familie wie 0x0a/0x0b MUL,
             * 0x0c/0x0d SUB, 0x0f FLT_DIV, 0x10 MOD (__modls 0x8c123c94).
             * HH_VM_0E_OLD=1 = alt (Zufall), HH_VM_0E_TRACE = Werte. */
            static int old = -1, tr = -1, shown = 0;
            if (old < 0) { const char *e = getenv("HH_VM_0E_OLD"); old = (e && e[0] == '1'); tr = getenv("HH_VM_0E_TRACE") ? 1 : 0; }
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            int32_t r = old ? (b > 0 ? rand() % b : 0) : (b != 0 ? a / b : 0);
            if (tr && shown < 40) { shown++; fprintf(stderr, "[vm0e] '%s': %d / %d -> %d\n", s->name ? s->name : "?", a, b, r); }
            asb_push_int(s, r);
            break;
        }
        case 0x10: { /* MOD_INT */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, b != 0 ? a % b : 0);
            break;
        }

        /* ---- Float arithmetic ---- */
        case 0x09: { /* FLT_ADD */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_float(s, a + b);
            break;
        }
        case 0x0b: { /* FLT_MUL */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_float(s, a * b);
            break;
        }
        case 0x0d: { /* FLT_SUB */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_float(s, a - b);
            break;
        }
        case 0x0f: { /* FLT_DIV */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_float(s, b != 0.0f ? a / b : 0.0f);
            break;
        }

        /* ---- Store ---- */
        case 0x11: { /* STORE: pop addr, pop value, *addr = value */
            void *addr = asb_pop_ref(s);
            int32_t val = asb_pop_int(s);
            if (addr) memcpy(addr, &val, 4);
            break;
        }

        /* ---- Logic / bitwise ---- */
        case 0x12: { /* NOT */
            int32_t v = asb_pop_int(s);
            asb_push_int(s, v == 0 ? 1 : 0);
            break;
        }
        case 0x13: { /* INT_NEG */
            asb_push_int(s, -asb_pop_int(s));
            break;
        }
        case 0x14: { /* FLT_NEG */
            asb_push_float(s, -asb_pop_float(s));
            break;
        }
        case 0x1f: { /* INT_AND */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, (a != 0 && b != 0) ? 1 : 0);
            break;
        }
        case 0x20: { /* INT_OR */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, (a != 0 || b != 0) ? 1 : 0);
            break;
        }

        /* ---- Comparisons ----
         *
         * CORRECTED 2026-08-20 (todo.md (277)): six of these eight were
         * wrong, and had been since the VM was written.  Ground truth is
         * the ROM interpreter FUN_8c0dc278, which pops into two slots --
         * -0x2c is the FIRST pop (the LAST value pushed, `b` here) and
         * -0x28 the second (`a`) -- and then, for 0x16..0x19:
         *
         *   0x16  !(b <= a)  ==  a <  b     0x18   b <  a   ==  a >  b
         *   0x17  !(b <  a)  ==  a <= b     0x19   b <= a   ==  a >= b
         *
         * i.e. LT, LE, GT, GE -- and 0x1a..0x1d resolve to the identical
         * order.  The old table had the integers as GE, GT, LT, LE and
         * the floats as LT, GE, GT, LE: the integer group was rotated by
         * one and the float group had its middle pair swapped, so every
         * integer comparison in every script evaluated to the wrong
         * thing and half the float ones did.
         *
         * How it surfaced: DSO_GRENADE.ASB builds its collision hull as
         * two rings of five bounding vertices (declared capacity 10, the
         * exact product).  The outer `while (h < 2.0)` ring loop ran --
         * 0x1a was one of the two that happened to be right -- while the
         * inner `for (i = 0; i < 5; i++)` exited immediately, because
         * 0x16 asked `i >= 5`.  The definition came out with zero
         * vertices.  A wrong comparison does not crash; it silently
         * takes the other branch, which is why this survived every
         * previous audit of pop order, stack shape and argument types --
         * all of which were checking something else.
         *
         * inspect_asb.py's opcode table carried the same wrong names and
         * has been corrected with it. */
        case 0x16: { /* INT_LT */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, a < b ? 1 : 0);
            break;
        }
        case 0x17: { /* INT_LE */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, a <= b ? 1 : 0);
            break;
        }
        case 0x18: { /* INT_GT */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, a > b ? 1 : 0);
            break;
        }
        case 0x19: { /* INT_GE */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, a >= b ? 1 : 0);
            break;
        }
        case 0x1e: { /* INT_EQ */
            int32_t b = asb_pop_int(s), a = asb_pop_int(s);
            asb_push_int(s, a == b ? 1 : 0);
            break;
        }

        /* ---- Float comparisons ---- */
        case 0x1a: { /* FLT_LT */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_int(s, a < b ? 1 : 0);
            break;
        }
        case 0x1b: { /* FLT_LE */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_int(s, a <= b ? 1 : 0);
            break;
        }
        case 0x1c: { /* FLT_GT */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_int(s, a > b ? 1 : 0);
            break;
        }
        case 0x1d: { /* FLT_GE */
            float b = asb_pop_float(s), a = asb_pop_float(s);
            asb_push_int(s, a >= b ? 1 : 0);
            break;
        }

        /* ---- Address computation ---- */
        case 0x22: /* ADDR_A: push frame_a + operand */
            asb_push_ref(s, s->frame_a + arg);
            break;
        case 0x23: /* ADDR_B: push frame_b + operand */
            asb_push_ref(s, s->frame_b + arg);
            break;

        /* ---- Event arguments ---- */
        case 0x24: /* EVENT_ARG */
            asb_push_int(s, (int32_t)(arg == 0 ? s->event_arg0 : s->event_arg1));
            break;

        case 0x6c: /* SCRIPT_RESTART — rewind to instruction 0 and yield. */
            s->pc     = s->instr_buf;
            s->active = 1;
            s->yielded = 1;
            return;

        default:
            /* Other unknown opcodes — silently NOP. */
            break;
        }

        s->pc += 8;
    }

    /* PC ran off the end — script has finished */
    s->active = 0;
}

/* ------------------------------------------------------------------ */
/* Manager                                                             */
/* ------------------------------------------------------------------ */

void asb_manager_init(asb_manager_t *m)
{
    memset(m, 0, sizeof(*m));
}

asb_script_t *asb_manager_load(asb_manager_t *m, const uint8_t *data,
                                size_t size, const char *name)
{
    if (m->count >= ASB_MAX_SCRIPTS) {
        fprintf(stderr, "[asb] manager full (%d scripts)\n", ASB_MAX_SCRIPTS);
        return NULL;
    }
    asb_script_t *s = asb_script_load(data, size, name);
    if (!s) return NULL;

    /* (636) Template/instance split, the DC's ScriptList.c.  FUN_8c0ce51a
     * builds an instance from an existing template by copying POINTERS for
     * the instruction stream ([0]/[1]), the data2 block ([5]/[6]) and the
     * jump table ([0x29]/[7]) -- and allocating + memcpy'ing ONLY data1
     * ([3]/[4], FUN_8c011f62).  So ADDR_B storage is shared by every
     * instance of a script and ADDR_A is per instance.  The DSO prop
     * scripts are written for exactly that: DSO_XMUSTCAN.ASB guards its
     * rigid-body definition with `ADDR_B 100` ("class initialised") and
     * keeps its five Coke_Can sound handles in ADDR_B, while `ADDR_A 0` is
     * the instance's own object.  With a private data2 per instance, eight
     * cans built eight definitions and tripped the DC's own MAX 6.  Share
     * the first loaded copy's frame_b; every script lives until the level
     * reset destroys them all, so the template outlives its instances. */
    {
        const char *b = strrchr(name, '\\');
        b = b ? b + 1 : name;
        const char *f = strrchr(b, '/');
        if (f) b = f + 1;
        for (int i = 0; i < m->count; i++) {
            asb_script_t *t = m->scripts[i];
            if (!t || !t->name) continue;
            const char *tb = strrchr(t->name, '\\');
            tb = tb ? tb + 1 : t->name;
            const char *tf = strrchr(tb, '/');
            if (tf) tb = tf + 1;
            if (strcasecmp(tb, b) == 0 && t->instr_count == s->instr_count) {
                s->frame_b = t->frame_b;
                break;
            }
        }
    }

    m->scripts[m->count++] = s;
    return s;
}

void asb_manager_dispatch_all(asb_manager_t *m, uint32_t event_type,
                              uint32_t arg0, uint32_t arg1)
{
    /* FUN_8c0dc7e4(-4, ...): every registered script, in order, each
     * handler run before the next script is looked at. */
    for (int i = 0; i < m->count; i++) {
        if (asb_event_deferred()) asb_script_dispatch(m->scripts[i], event_type, arg0, arg1);
        else                      asb_script_fire(m->scripts[i], event_type, arg0, arg1);
    }
}

/* Implemented in asb_api.c. Declared here rather than in asb_vm.h so the
 * header stays untouched. Drains the hero-scripted-action queue, firing
 * ASB event 0x0f ("your hero action finished") at whichever script asked
 * for it — see the hero-action block above api_162 in asb_api.c. */
void asb_hero_action_tick(void);

/* ------------------------------------------------------------------ */
/* Scheduled events -- ASB event 0x00 (mirrors FUN_8c0cef40)           */
/* ------------------------------------------------------------------ */
/*
 * Ground truth: FUN_8c0cee28 / FUN_8c0cee62 / FUN_8c0ceed0 append a 0xc-byte
 * record {arg0, arg1, ticks} to a queue that lives on the DC's own script
 * instance (count at +0x28, array at +0x2c). FUN_8c0cef40 -- reached once per
 * game-logic tick from 0x8c04f054 -- walks every running script, counts every
 * record down, and on reaching zero calls
 *     FUN_8c0dc278(script, 0, record[0], record[1])
 * then removes the record by copying the current last one over it
 * (FUN_8c123e20, 12 bytes).
 *
 * That dispatcher is the consumer this file's API[0] writeup used to list as
 * "not found", and it is what makes **ASB event 0x00 a scheduled-timer
 * expiry, not a per-frame update tick** -- 197 handlers across 118 corpus
 * scripts, and no `fire_event` sender anywhere, because the sender is a
 * service rather than a script.
 *
 * The queue lives in a side table here instead of in `asb_script_t` because
 * asb_vm.h carries unrelated uncommitted work -- same reason
 * asb_current_api_index() and asb_hero_action_tick() are declared at their
 * use sites rather than in the header.
 */

/* 17 entries is the DC's own capacity, derived from the confirmed 0xf8-byte
 * script-instance record: 0x2c + 17*0xc = 0xf4. The DC never bounds-checks
 * the append. */
#define ASB_MAX_TIMERS 17

/* Delay unit for API[1]/API[2], which take seconds rather than ticks.
 * DC: ticks = (int)(seconds * (fps >> 1) + 0.5f), fps = 60 (NTSC) / 50 (PAL)
 * selected by DAT_8c149f5c -- i.e. the service counts *game-logic* ticks at
 * half the video rate, 30 or 25 Hz, not video frames. Since (677) this port
 * ticks timers and the executor (API[426]'s sleep_remaining) by game time
 * at that rate -- see asb_logic_steps_begin(). */
#define ASB_TIMER_TICKS_PER_SECOND 30

typedef struct {
    asb_script_t *owner;                  /* NULL = free slot */
    struct { uint32_t arg0, arg1; int32_t ticks; } q[ASB_MAX_TIMERS];
    int count;
    int overflow_warned;
} asb_timer_slot_t;

static asb_timer_slot_t s_timer_slots[ASB_MAX_SCRIPTS];

static asb_timer_slot_t *asb_timer_slot_for(asb_script_t *s, int create)
{
    asb_timer_slot_t *free_slot = NULL;
    for (int i = 0; i < ASB_MAX_SCRIPTS; i++) {
        if (s_timer_slots[i].owner == s) return &s_timer_slots[i];
        if (!free_slot && !s_timer_slots[i].owner) free_slot = &s_timer_slots[i];
    }
    if (!create || !free_slot) return NULL;
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->owner = s;
    return free_slot;
}

/* Called from asb_script_destroy() so a freed script cannot be matched by a
 * later allocation that happens to reuse its address. */
static void asb_timer_slot_release(asb_script_t *s)
{
    asb_timer_slot_t *slot = asb_timer_slot_for(s, 0);
    if (slot) memset(slot, 0, sizeof(*slot));
}

int asb_script_schedule_event(asb_script_t *s, uint32_t arg0, uint32_t arg1,
                              int32_t ticks)
{
    if (!s) return 0;
    asb_timer_slot_t *slot = asb_timer_slot_for(s, 1);
    if (!slot) return 0;

    if (slot->count >= ASB_MAX_TIMERS) {
        /* The DC appends unconditionally and would run off the end of its own
         * 0xf8-byte record here. Declining is the safe divergence.
         *
         * This *will* fire for as long as game_main.c still broadcasts event
         * 0x00 to every script once per frame: a handler that re-arms its own
         * timer then re-arms it every frame instead of every N ticks, and
         * saturates the queue within 17 frames (measured: 316 drops in 20 s
         * of S05_LAB). Warn once per script -- the condition is worth seeing,
         * the repetition is not. See todo.md (170). */
        if (!slot->overflow_warned) {
            slot->overflow_warned = 1;
            fprintf(stderr, "[asb] %s: scheduled-event queue full (%d) -- "
                            "further drops silent\n",
                    s->name ? s->name : "?", ASB_MAX_TIMERS);
        }
        return 0;
    }
    /* A zero/negative delay would never reach the `== 0` test below (the DC
     * decrements first and compares against zero exactly), so it would sit in
     * the queue forever. One tick is the shortest delay the DC can express. */
    if (ticks < 1) ticks = 1;

    slot->q[slot->count].arg0  = arg0;
    slot->q[slot->count].arg1  = arg1;
    slot->q[slot->count].ticks = ticks;
    slot->count++;
    {   /* HH_EVENT_TRACE=1 */
        static int tr = -1;
        if (tr < 0) { const char *e = getenv("HH_EVENT_TRACE"); tr = (e && e[0] == '1'); }
        if (tr) fprintf(stderr, "[asb] timer: '%s' event 0 (%d, %d) in %d ticks (queue %d)\n",
                        s->name, (int)arg0, (int)arg1, (int)ticks, slot->count);
    }
    return 1;
}

void asb_script_cancel_scheduled(asb_script_t *s)
{
    asb_timer_slot_t *slot = asb_timer_slot_for(s, 0);
    if (slot) slot->count = 0;
}

/* (677) The DC's whole game tick, FUN_8c04efe0 -- timer service
 * FUN_8c0cef40, script executor, the 2D passes -- runs once per LOGIC tick
 * at fps >> 1 = 30 (NTSC) / 25 (PAL) a second; FUN_8c0ceecc converts the
 * scripts' seconds with that rate.  This port ran timers AND scripts once
 * per rendered frame, so at 60 Hz every scripted delay, every sleep
 * (API[426]) and every frame-counting YIELD loop went twice as fast, and
 * without a frame cap at machine speed (found by LICENCE_C03's one-second
 * timer counting 20 in 10 s).  Now both step by game time: how many
 * 30 Hz ticks this rendered frame is worth, at most 4 (a stall does not
 * become a burst).  HH_TIMER_PER_FRAME=1 restores the old per-frame way. */
static int s_logic_steps = 1;

static int s_loading;   /* (1918) inside asb_manager_execute_loading() */
static void asb_logic_steps_begin(void)
{
    if (s_loading) { s_logic_steps = 0; return; }
    static float acc = 0.0f;
    static int per_frame = -1;
    if (per_frame < 0) { const char *e = getenv("HH_TIMER_PER_FRAME"); per_frame = (e && e[0] && e[0] != '0') ? 1 : 0; }
    if (per_frame) { s_logic_steps = 1; return; }
    /* (1542) fps >> 1: 30 ticks a second at 60 Hz, 25 at PAL-50 */
    acc += kmyGetDeltaTime() * (float)video_tick_rate();
    int steps = (int)acc;
    if (steps > 4) { steps = 4; acc = 0.0f; }
    else acc -= (float)steps;
    s_logic_steps = steps;
}

/* (827) the 30-Hz ticks of this frame, for the per-tick counters elsewhere */
int asb_logic_steps(void) { return s_logic_steps; }

void asb_manager_tick_timers(asb_manager_t *m)
{
    if (!m) return;
    /* (706) FUN_8c04efe0 reaches the timer service FUN_8c0cef40 only with
     * bit 0x8 of the mode's tick flags: the licence result screen (0x1a =
     * 0x0201) freezes the countdown, so a CLEARED is not followed by the
     * clock's FAILED. */
    if (!(game_mode_tick_flags(game_mode_get()) & 0x8u)) return;

    /* (677) The DC's service runs once per LOGIC tick, fps >> 1 = 30 a
     * second (FUN_8c0ceecc converts seconds with that rate); this port
     * called it once per rendered frame, so every scripted delay ran at
     * twice its length at 60 Hz and at machine speed without a cap --
     * LICENCE_C03's one-second timer counted 20 s in 10.  Now the ticks
     * follow game time.  HH_TIMER_PER_FRAME=1 restores the old way. */
    int steps = s_logic_steps;
    if (steps <= 0) return;

    for (int step = 0; step < steps; step++)
    for (int i = 0; i < m->count; i++) {
        asb_script_t *s = m->scripts[i];
        if (!s) continue;
        asb_timer_slot_t *slot = asb_timer_slot_for(s, 0);
        if (!slot || slot->count == 0) continue;

        /* Walk backwards, exactly as the DC does: an expiring entry is
         * replaced by the current last one (FUN_8c123e20 block copy of the
         * 0xc-byte record, after the count has already been decremented), so
         * removal never shifts an entry the loop has yet to visit. */
        for (int k = slot->count - 1; k >= 0; k--) {
            if (--slot->q[k].ticks != 0) continue;

            uint32_t arg0 = slot->q[k].arg0;
            uint32_t arg1 = slot->q[k].arg1;

            slot->count--;
            if (k != slot->count) slot->q[k] = slot->q[slot->count];

            /* FUN_8c0cef40: FUN_8c0dc278(script, 0, arg0, arg1) -- inline,
             * so two timers expiring in one frame both run, and a body that
             * is mid-run (sleeping, blocked) is not hijacked. */
            if (asb_event_deferred()) asb_script_dispatch(s, 0, arg0, arg1);
            else                      asb_script_fire(s, 0, arg0, arg1);
            /* The handler may have cancelled the queue (API[3]); do not
             * walk on into entries that no longer exist. */
            if (k > slot->count) k = slot->count;
        }
    }
}

/* (1900) the probes below keep a script across frames; its level may end */
static int probe_script_gone(const asb_manager_t *m, const asb_script_t *sub)
{
    for (int i = 0; sub && i < m->count; i++) if (m->scripts[i] == sub) return 0;
    return sub != NULL;
}

/* HH_MSGBOX_TEST=<frame>: at that frame, open a modal box on the first live
 * script through the same entry point API[351] uses, then print, once per
 * frame, the two numbers that decide whether this works -- the reveal counter
 * and the blocked script's PC.  A pass/fail line would hide exactly those:
 * "blocked" is only meaningful if the PC is the SAME number every frame, and
 * "typewriter" only if the reveal is a DIFFERENT one. */
static void asb_msgbox_selftest(asb_manager_t *m)
{
    static int   off = 0, armed = 0;
    static long  want = -1;
    static asb_script_t *sub = NULL;
    static uint8_t *pc0 = NULL;

    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_MSGBOX_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }

    if (probe_script_gone(m, sub)) { off = 1; return; }
    long frame = (long)kmyGetFrameCount();
    if (!armed) {
        if (frame < want) return;
        for (int i = 0; i < m->count && !sub; i++)
            if (m->scripts[i] && m->scripts[i]->active) sub = m->scripts[i];
        if (!sub) { fprintf(stderr, "[msgbox-test] no active script to block\n"); off = 1; return; }
        pc0 = sub->pc;
        asb_show_message_box_blocking(sub, "font_big", "HH_MSGBOX_SELFTEST");
        armed = 1;
        fprintf(stderr, "[msgbox-test] frame %ld: opened on '%s', pc=%td, "
                        "box_active=%d len=%d\n",
                frame, sub->name ? sub->name : "?",
                (ptrdiff_t)(sub->pc - sub->instr_buf) / 8,
                ui_text_message_box_active(), ui_text_msgbox_length());
        return;
    }

    if (frame > want + 40) { off = 1; return; }
    fprintf(stderr, "[msgbox-test] frame %ld: active=%d revealed=%d/%d "
                    "pc=%td (opened at %td) moved=%d sub_active=%d\n",
            frame, ui_text_message_box_active(),
            ui_text_msgbox_revealed(), ui_text_msgbox_length(),
            (ptrdiff_t)(sub->pc - sub->instr_buf) / 8,
            (ptrdiff_t)(pc0 - sub->instr_buf) / 8,
            sub->pc != pc0, sub->active);
}

/* HH_FOCUS_TEST=<frame>: drive API[259] through the real dispatch table on a
 * real script, then print that script's PC every frame. The corpus does call
 * API[259] (11 sites in S27_HQ_3_AS.ASB alone), but only from handlers an
 * unattended run never triggers -- so the alternative to this is measuring
 * nothing. Arguments in script order: (item index, count, value). */
static void asb_focus_selftest(asb_manager_t *m)
{
    static int off = 0, armed = 0;
    static long want = -1;
    static asb_script_t *sub = NULL;
    static uint8_t *pc0 = NULL;

    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_FOCUS_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 150;
    }
    /* Pick a script that is actually EXECUTING, not merely `active`.
     *
     * The first version took the first active script and measured that its PC
     * did not move while blocked. Its own control arm (HH_FOCUS_NOBLOCK=1)
     * printed exactly the same numbers -- because that script was parked on a
     * YIELD and was not advancing either way. A subject that never moves
     * cannot show that something stopped it. So: watch every script for a few
     * frames first and take one whose PC actually changed. */
    static uint8_t *seen[ASB_MAX_SCRIPTS];
    static int      moved[ASB_MAX_SCRIPTS];

    long frame = (long)kmyGetFrameCount();
    if (!armed && frame < want) {
        for (int i = 0; i < m->count && i < ASB_MAX_SCRIPTS; i++) {
            asb_script_t *sc = m->scripts[i];
            if (!sc || !sc->active) continue;
            if (seen[i] && sc->pc != seen[i]) moved[i]++;
            seen[i] = sc->pc;
        }
        return;
    }
    if (!armed) {
        int best = -1;
        for (int i = 0; i < m->count && i < ASB_MAX_SCRIPTS; i++)
            if (m->scripts[i] && m->scripts[i]->active && moved[i] > 0 &&
                (best < 0 || moved[i] > moved[best])) best = i;
        if (best >= 0) sub = m->scripts[best];
        if (!sub) {
            fprintf(stderr, "[focus-test] no script advanced in the %ld frames "
                            "before the test -- nothing to block\n", want);
            off = 1; return;
        }
        fprintf(stderr, "[focus-test] subject '%s' advanced on %d of the last "
                        "%ld frames\n", sub->name ? sub->name : "?",
                moved[best], want);
        pc0 = sub->pc;
        /* A slot THIS level actually published. Picking a corpus favourite
         * (slot 8) measured the refusal instead of the switch. */
        /* RETRACTED: an earlier version of this passed max=8 and then
         * reported "8 eingerichtete Kameraslots" as if that were the level's
         * total. It was the argument. The level configures 65. */
        int slots[CAMERA_SLOT_COUNT];
        int nslots = camera_slot_list_configured(slots, CAMERA_SLOT_COUNT);
        int pick = nslots ? slots[nslots > 1 ? 1 : 0] : 0;
        fprintf(stderr, "[focus-test] %d eingerichtete Kameraslots, nehme %d "
                        "(aktiv war %d)\n", nslots, pick, camera_slot_get_active());
        /* Real shape: (count, &items[], &cams[]) -- see api_259. Two frame-A
         * arrays, exactly as every corpus call site pushes them. Frame A is
         * zeroed at load, so writing the two little arrays here is the whole
         * setup. */
        int32_t *fa = (int32_t *)sub->frame_a;
        if (!fa || sub->data1_size < 160) {
            fprintf(stderr, "[focus-test] frame_a zu klein (%u), Test entfaellt\n",
                    sub->data1_size);
            off = 1; return;
        }
        fa[128/4 + 0] = 0;   fa[128/4 + 1] = 1;   /* zwei Elementindizes */
        fa[140/4 + 0] = pick; fa[140/4 + 1] = pick; /* zwei Kameraslots  */
        asb_push_int(sub, 2);                       /* count = 2 Schritte */
        asb_push_ref(sub, &fa[128/4]);
        asb_push_ref(sub, &fa[140/4]);
        if (g_asb_api_table[259]) g_asb_api_table[259](sub);
        armed = 1;
        fprintf(stderr, "[focus-test] frame %ld: API[259] on '%s', pc=%td\n",
                frame, sub->name ? sub->name : "?",
                (ptrdiff_t)(sub->pc - sub->instr_buf) / 8);
        return;
    }
    if (frame > want + 450) { off = 1; return; }
    if ((frame - want) % 10 != 0) return;
    fprintf(stderr, "[focus-test] frame %ld: Flagge(0x50,0)=%d Flagge(0x50,1)=%d "
                    "geblockte Scheiben=%lu "
                    "Steuerung=%s (kamui2 unterdrueckt=%d, %lu Bilder entzogen) Kameraslot=%d\n",
            frame, asb_cond_flag_query(0x50, 0), asb_cond_flag_query(0x50, 1),
            asb_block_skip_count(),
            player_control_enabled() ? "an" : "AUS",
            /* the kamui2 side, so the seam is measured and not just the flag */
            kmyPlayerInputSuppressed(),
            player_control_suppressed_frames(), camera_slot_get_active());
    /* The step's own effect, which is the point of the sequence: the two
     * elements it walks are supposed to end up in the inventory. */
    fprintf(stderr, "[focus-test]   Inventar: %d Steckplatz/Plaetze", inventory_slot_count());
    for (int i = 0; i < inventory_slot_count(); i++) {
        const InvSlot *sl = inventory_slot(i);
        fprintf(stderr, " | id=%d %s %d/%d", sl->id, inventory_item_name(sl->id),
                sl->count, inventory_capacity(sl->id));
    }
    fprintf(stderr, "\n");
    (void)pc0;
}

/* HH_INV_TEST=<frame>: run the ROM's own add/remove rules against real ids and
 * print the resulting VALUES. The control arm is HH_INV_TIER=<n>, which sets
 * numbered flag 12 -- the progression tier FUN_8c08f758 branches on -- so the
 * two arms differ in the mechanism itself (the capacity ladder), not in
 * anything incidental. Running both and getting the same numbers would mean
 * the ladder is not wired up. */
static void asb_inventory_selftest(void)
{
    static int off = 0;
    static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_INV_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    if ((long)kmyGetFrameCount() < want) return;
    off = 1;

    const char *t = getenv("HH_INV_TIER");
    int tier = t && t[0] ? (int)strtol(t, NULL, 0) : -1;
    asb_numbered_flag_write(12, tier);
    fprintf(stderr, "[inv-test] Stufe(Flagge 12)=%d\n", asb_numbered_flag_query(12));

    inventory_reset();

    /* The eight ids FUN_8c08f758's two ladders name, plus two that only ever
     * take the static table -- so a wrongly-applied ladder shows up as a
     * changed number on an id that should not change. */
    static const int probe[] = { 13, 56, 7, 6, 80, 82, 81, 83, 2, 22 };
    for (unsigned i = 0; i < sizeof(probe)/sizeof(probe[0]); i++) {
        int id = probe[i];
        fprintf(stderr, "[inv-test] id=%3d %-24s Kapazitaet=%3d Munition=%d\n",
                id, inventory_item_name(id), inventory_capacity(id),
                inventory_is_ammo_category(id));
    }

    /* add() past the cap, to see the clamp produce a number rather than a
     * verdict. 999 of everything; whatever comes back is the cap. */
    for (unsigned i = 0; i < sizeof(probe)/sizeof(probe[0]); i++)
        inventory_add(probe[i], 999);
    inventory_dump("nach add(999) auf jede Sonde");

    /* The four fixed reload ids: the DC throws the caller's amount away.
     * Asking for 1 must still yield 5/12/30/5 (clamped by the cap). */
    inventory_reset();
    static const int ammo[] = { 80, 81, 82, 83 };
    for (unsigned i = 0; i < 4; i++) {
        inventory_add(ammo[i], 1);
        fprintf(stderr, "[inv-test] add(%d, 1) -> Bestand=%d (Kapazitaet %d)\n",
                ammo[i], inventory_count(ammo[i]), inventory_capacity(ammo[i]));
    }

    /* remove(-1) empties and compacts; the slot count is the observable. */
    inventory_reset();
    inventory_add(22, 1); inventory_add(24, 1); inventory_add(26, 1);
    fprintf(stderr, "[inv-test] drei Schluesselgegenstaende -> %d Plaetze\n",
            inventory_slot_count());
    inventory_remove(24, -1);
    fprintf(stderr, "[inv-test] nach remove(24,-1) -> %d Plaetze:", inventory_slot_count());
    for (int i = 0; i < inventory_slot_count(); i++)
        fprintf(stderr, " %s", inventory_item_name(inventory_slot(i)->id));
    fprintf(stderr, "\n");

    /* id 89 is refused outright at the top of FUN_8c08f2dc. */
    fprintf(stderr, "[inv-test] add(89,1)=%d add(13,1)=%d\n",
            inventory_add(89, 1), inventory_add(13, 1));
    inventory_reset();
}

/* HH_DOC_TEST=<frame>: the document database and the chapter loadout, printed
 * as values. The control arm is HH_DOC_TIER=<n>, which sets numbered flag 12
 * before calling FUN_8c11b1bc's port -- each tier grants a DIFFERENT item and
 * document set, so two arms that print the same lists would mean the tier
 * branch is not wired up at all.
 *
 * The second half is the part worth measuring on its own: FUN_8c11b82c's two
 * visibility loops. Unlocking ONE document must also make its section heading
 * visible and leave every other heading hidden -- a rule no amount of reading
 * the flags word proves, because it is about the neighbours. */
static void asb_document_selftest(void)
{
    static int off = 0;
    static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_DOC_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    if ((long)kmyGetFrameCount() < want) return;
    off = 1;

    /* --- the visibility loops, on an empty table --- */
    document_db_reset();
    inventory_reset();

    /* Document 33 (DBF_CaseNotes) sits under the heading at record 32, i.e.
     * argument 31. Unlocking it alone must reveal exactly that heading. */
    document_set(32, 1);
    fprintf(stderr, "[doc-test] nach unlock(32) '%s': Zeile=%d, sichtbar=",
            document_name(32), document_cursor_row());
    int seen = 0;
    for (int i = 0; i < DOCDB_MAX_ARG; i++) {
        if (!document_is_visible(i)) continue;
        const char *nm = document_name(i);
        fprintf(stderr, " %d:%s", i, nm ? nm : "(Ueberschrift)");
        seen++;
    }
    fprintf(stderr, "  (%d Eintraege)\n", seen);

    /* A second document under the SAME heading: the heading must not be
     * counted twice, and the first document stays visible. */
    document_set(33, 1);
    int vis2 = 0;
    for (int i = 0; i < DOCDB_MAX_ARG; i++) if (document_is_visible(i)) vis2++;
    fprintf(stderr, "[doc-test] nach unlock(33) '%s': Zeile=%d, %d freigeschaltet, %d sichtbar\n",
            document_name(33), document_cursor_row(), document_unlocked_count(), vis2);

    /* Re-locking clears the bit again -- the observable is the count. */
    document_set(33, 0);
    fprintf(stderr, "[doc-test] nach lock(33): %d freigeschaltet\n", document_unlocked_count());

    /* --- the chapter loadout --- */
    const char *t = getenv("HH_DOC_TIER");
    int tier = t && t[0] ? (int)strtol(t, NULL, 0) : -1;

    document_db_reset();
    inventory_reset();
    asb_numbered_flag_write(12, tier);
    int to = document_grant_chapter_loadout();
    fprintf(stderr, "[doc-test] Startausruestung: Stufe %d -> %d (Flagge 12 jetzt %d)\n",
            tier, to, (int)(signed char)asb_numbered_flag_query(12));
    fprintf(stderr, "[doc-test]   Inventar: %d Platz/Plaetze", inventory_slot_count());
    for (int i = 0; i < inventory_slot_count(); i++) {
        const InvSlot *sl = inventory_slot(i);
        fprintf(stderr, " | %s %d/%d", inventory_item_name(sl->id), sl->count,
                inventory_capacity(sl->id));
    }
    for (int i = 0; i < INV_AMMO_CATEGORIES; i++) {
        int id = inventory_ammo_id(i);
        if (inventory_count(id) > 0)
            fprintf(stderr, " | Munition %#x %d/%d", id, inventory_count(id),
                    inventory_capacity(id));
    }
    fprintf(stderr, "\n");
    document_db_dump("nach der Startausruestung");
}

/* HH_LIC_TEST=<frame>: the licence progression and the two selection rings.
 *
 * The control arm is HH_LIC_DONE=<n>, the number of TRAINING licences per
 * group that are marked completed. At 2 nothing may promote and nothing may
 * advance; at 3 every exam must open. Two arms that print the same tier
 * would mean the evaluator is not reading the flags at all. */
static void asb_licence_selftest(void)
{
    static int off = 0;
    static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_LIC_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    if ((long)kmyGetFrameCount() < want) return;
    off = 1;

    const char *d = getenv("HH_LIC_DONE");
    int done = d && d[0] ? (int)strtol(d, NULL, 0) : 3;

    document_db_reset();
    licence_reset();
    asb_numbered_flag_write(12, -1);

    /* Story progress opens every group's training runs. */
    for (int g = 0; g < LICENCE_GROUPS; g++) licence_make_group_available(g);
    fprintf(stderr, "[lic-test] nach Freigabe aller Gruppen:\n");
    licence_dump("Ausgangslage");

    /* Finish `done` training runs per group, with a score that beats the
     * ROM default so the target bit shows up as well. */
    for (int g = 0; g < LICENCE_GROUPS; g++)
        for (int i = 0; i < done && i < 3; i++) {
            int n = g * 4 + i;
            licence_record_run(n, licence_default_score(n) - 1);
        }

    int tier = licence_progress_evaluate();
    fprintf(stderr, "[lic-test] %d/3 Trainingslaeufe je Gruppe -> Stufe=%d, %d Dokumente\n",
            done, tier, document_unlocked_count());
    licence_dump("nach der Auswertung");

    /* Now the exams. Only meaningful when they were promoted. */
    for (int g = 0; g < LICENCE_GROUPS; g++) {
        int exam = g * 4 + 3;
        if (licence_state(exam) & LIC_AVAILABLE)
            licence_record_run(exam, licence_default_score(exam) + 5);   /* worse -> kein Zielbit */
    }
    tier = licence_progress_evaluate();
    fprintf(stderr, "[lic-test] nach den Pruefungen -> Stufe=%d, %d Dokumente, letzter Rekord=%d\n",
            tier, document_unlocked_count(), licence_last_record());

    /* Idempotence: the DC's guards are `tier < g`, so a second pass must
     * change nothing at all. */
    int again = licence_progress_evaluate();
    fprintf(stderr, "[lic-test] zweite Auswertung -> Stufe=%d, %d Dokumente (unveraendert?)\n",
            again, document_unlocked_count());

    /* --- the two selection rings --- */
    inventory_reset();
    /* Three weapons (cat 1) and three items (cat 0), interleaved, so the
     * window cannot be right by accident of ordering. */
    static const int mix[] = { 2, 13, 7, 22, 9, 26 };
    for (unsigned i = 0; i < sizeof(mix)/sizeof(mix[0]); i++) inventory_add(mix[i], 1);
    inventory_rings_rebuild();
    for (int r = 0; r < INV_RINGS; r++) {
        fprintf(stderr, "[lic-test] Ring %d (%s): Zeiger=%d aktuell='%s'  Fenster=",
                r, r == 1 ? "Waffen" : "Gegenstaende",
                inventory_ring_cursor(r),
                inventory_item_name(inventory_ring_current_id(r)));
        for (int k = 0; k < INV_RING_WINDOW; k++) {
            int sl = inventory_ring_window(r, k);
            const InvSlot *e = sl >= 0 ? inventory_slot(sl) : NULL;
            fprintf(stderr, " [%d]=%s", k, e ? inventory_item_name(e->id) : "-");
        }
        fprintf(stderr, "\n");
    }
    /* Stepping must land on the next entry of the SAME category, skipping
     * the interleaved other one. */
    for (int r = 0; r < INV_RINGS; r++) {
        int a = inventory_ring_current_id(r);
        inventory_ring_step(r, +1);
        int b = inventory_ring_current_id(r);
        inventory_ring_step(r, -1);
        int c = inventory_ring_current_id(r);
        fprintf(stderr, "[lic-test] Ring %d: vor='%s' nach vor='%s' nach zurueck='%s'\n",
                r, inventory_item_name(a), inventory_item_name(b),
                inventory_item_name(c));
    }
    inventory_reset();
    document_db_reset();
    licence_reset();
}

/* HH_CW_TEST=<frame>: the counter-widget text system and the step-sequence
 * puzzle, printed as values.
 *
 * The counter half's point is the FORMATTER, not the plumbing: a fixed-width
 * right-aligned integer with pad characters is something a "looks right"
 * check cannot distinguish from a plain printf. The control arm is
 * HH_CW_DIGITS=<n>, the digit count API[65] sets -- changing it must change
 * the field width and nothing else.
 *
 * The puzzle half's control arm is HH_SEQ_GUESS=<n>: the same validate call
 * must produce three different outcomes for a guess below, at, and above the
 * current step. */
/* Der Interaktionsmodus-Selbsttest.
 *
 * Er beantwortet drei Fragen mit Werten statt mit Urteilen:
 *   1. Setzt der Einstieg den Modus wirklich um -- und stellt der Ausstieg
 *      genau den vorherigen wieder her?
 *   2. Haelt der Modalzustand das aufrufende Skript wirklich an? Der Zaehler
 *      asb_block_skip_count() ist der einzige direkte Messwert dafuer.
 *   3. Traegt das Aufloesen die Antwort in den reservierten Stapelplatz
 *      nach -- also bekommt das Skript etwas anderes als den Platzhalter?
 *
 * KONTROLLARM: derselbe Ablauf zweimal, einmal mit HH_IMODE_ANSWER und
 * einmal ohne. Sind beide Antworten gleich, hat der Wachhund die Antwort
 * gar nicht durchgereicht und der Test misst nichts.
 */
static asb_script_t *g_imode_victim = NULL;
static uint8_t      *g_imode_pc0 = NULL;
static unsigned long g_imode_skips0 = 0;
static long          g_imode_deadline = 0;

/* HH_CAM_TEST=<Bild>: die Kameraparameterfamilie API[127]/[128]/[130].
 *
 * Der Kontrollarm ist hier eingebaut statt angehaengt: jeder Wert wird VOR
 * dem Lesen auf -12345 gesetzt. Schreibt der Getter nicht, steht das im
 * Protokoll und laesst sich nicht mit einer plausiblen Null verwechseln.
 * Zweiter Arm: ein nie beschriebener Slot muss die Sentinels stehen lassen.
 */
/* HH_MUSIC_TEST=<Bild>: die Musikwiedergabe.
 *
 * Die entscheidende Zahl ist NICHT "hat geladen", sondern **wie viele Rahmen
 * der Mischer wirklich gezogen hat** -- eine Quelle, die nur eingehaengt ist,
 * aber nie gezogen wird, sieht von aussen genauso aus. Darum laeuft der Test
 * ueber mehrere Bilder und druckt den Zaehler und die Leseposition.
 *
 * Drei Arme: Titel A, Titel B (der Wechsel muss die Position zuruecksetzen
 * und den Namen aendern) und ein Titel, den es nicht gibt (muss scheitern und
 * den laufenden UNVERAENDERT lassen).
 */
/* HH_SHOT="<Bild>:<Pfad>" -- ein Bild wegschreiben und weiterlaufen.
 * Kein Selbsttest, nur ein Messhaken: ohne die Variable passiert nichts. */
/* Wanduhr ohne SDL-Header hier -- clock_gettime reicht und haelt die
 * Abhaengigkeiten dieser Datei, wie sie sind. */
static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* HH_DT_TEST=<Bild>: die Zeitspanne aus API[527].
 *
 * Kontrollarm gegen die Wanduhr: die Summe der gelieferten Zeitschritte ueber
 * N Bilder muss der tatsaechlich vergangenen Zeit entsprechen. Ein Wert in
 * TICKS statt Sekunden -- der naheliegende Irrtum -- laege um den Faktor der
 * Bildrate daneben und faellt hier sofort auf.
 */
static void asb_delta_selftest(void)
{
    static int off = 0; static long want = -1;
    static double sum = 0.0; static double t0 = 0.0; static long f0 = 0;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_DT_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    if (f == want) { sum = 0.0; t0 = now_seconds(); f0 = f; }
    sum += kmyGetDeltaTime();
    if (f < want + 90) return;
    off = 1;
    double wall = now_seconds() - t0;
    long frames = f - f0 + 1;
    fprintf(stderr, "[dt-test] %ld Bilder: Summe der Zeitschritte = %.3f s, "
                    "Wanduhr = %.3f s, Abweichung %.1f%%, mittlerer Schritt "
                    "%.4f s (= %.1f Bilder/s)\n",
            frames, sum, wall, wall > 0 ? 100.0 * (sum / wall - 1.0) : 0.0,
            sum / (double)frames, frames / (sum > 0 ? sum : 1.0));
    fprintf(stderr, "[dt-test] ein Zaehler mit 5.0 liefe damit %.2f s bzw. "
                    "%.0f Bilder -- in TICKS waeren es %.2f s\n",
            5.0, 5.0 / (sum / (double)frames),
            5.0 * (sum / (double)frames));
}

/* HH_SHADOW_TEST=<Bild>: der Bodenschatten.
 *
 * Der Zaehler ground_shadow_drawn() ist der Unterschied zwischen "der Typ hat
 * einen Quader" und "unter einer Instanz liegt wirklich einer". Ohne Instanz
 * mit passendem type_handle bleibt er 0, egal wie richtig die Geometrie ist.
 */
/* Verkehr: die Zahlen, nicht das Urteil.
 *
 * `HH_TRAFFIC_TEST=<bild>` druckt bei diesem Bild Strassenzahl, gesetzte
 * Fahrzeuge, deren Positionen und die gezeichneten Schattenvierecke.
 * `HH_TRAFFIC_OFF=1` ist der KONTROLLARM: derselbe Level, dasselbe Bild,
 * aber api_103 setzt nichts. Beide Laeufe zusammen zeigen, ob die Zahlen
 * wirklich am Verkehr haengen -- eine Schattenzahl allein zeigt das nicht,
 * denn Schatten koennten auch von etwas anderem kommen. */
static void asb_traffic_selftest(void)
{
    static int off = 0; static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_TRAFFIC_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }
    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    off = 1;

    const char *ctl = getenv("HH_TRAFFIC_OFF");
    {   /* Wirkung der Sequenzweiche aus (381), im laufenden Level gemessen. */
        extern void asb_emitter_stats(int *, int *, int *, int *);
        int tot, sq, sm, fl;
        asb_emitter_stats(&tot, &sq, &sm, &fl);
        fprintf(stderr, "[klang-test] Emitterregistrierungen: %d gesamt, "
                        "%d Sequenz, %d Sample, %d ohne Fund\n", tot, sq, sm, fl);

        /* Anheftung (API[371]/[372], siehe positional_audio.h). Die erste
         * Zahl entscheidet, ob der Weg im Lauf ueberhaupt betreten wird;
         * die dritte, ob am Ende wirklich etwas mitgezogen wird. */
        extern void asb_emitter_owner_stats(int *, int *, int *);
        int owned = 0, unowned = 0, origin3d = 0;
        asb_emitter_owner_stats(&owned, &unowned, &origin3d);
        fprintf(stderr, "[klang-test] API[371]/[372]: %d mit Besitzer, "
                        "%d ohne; gerade angeheftet: %d; "
                        "nach der alten Regel 3D auf (0,0,0): %d\n",
                owned, unowned, pos_audio_attached_count(), origin3d);
        pos_audio_attached_dump("[klang-test]");
        pos_audio_attach_selftest("[klang-test]");
        {   /* Vor dem Umstellen auf die Maske: passt sie ueberhaupt auf
             * Blaetter? Eine Maske ohne Treffer macht die Abfrage blind. */
            extern int asb_collision_leaf_mask_count(unsigned, int *);
            int total = 0;
            int m800 = asb_collision_leaf_mask_count(0x800u, &total);
            int any = asb_collision_leaf_mask_count(0xffc0u, NULL);
            fprintf(stderr, "[klang-test] Kollisionsblaetter gesamt %d, mit "
                            "IRGENDEINER Kategorie: %d, mit 0x800: %d\n",
                    total, any, m800);
            for (unsigned b = 6; b < 16; b++) {
                int c = asb_collision_leaf_mask_count(1u << b, NULL);
                if (c) fprintf(stderr, "[klang-test]   Bit %u (0x%04x): %d\n", b, 1u<<b, c);
            }
        }
        {   /* Raumklang je Bild: Entfernungsabschaltung und Verdeckung.
             * `HH_OCCL=0` schaltet nur die Verdeckung ab. */
            int w=0,fa=0,oc=0,dm=0; float mf=1.0f;
            pos_audio_tick_stats(&w,&fa,&oc,&dm,&mf);
            fprintf(stderr, "[klang-test] Raumklang: %d raeumlich, %d ausser "
                            "Reichweite, %d verdeckt, %d gedaempft, "
                            "kleinster Faktor %.3f (HH_OCCL=%s)\n",
                    w, fa, oc, dm, mf,
                    (getenv("HH_OCCL") && getenv("HH_OCCL")[0]=='0') ? "0" : "1");
        {   /* Vorfrage zu jedem Schrittklang: traegt der Weltbaum ueberhaupt
             * unterscheidbare Untergruende? Die DC kennt genau vier
             * (2/6/7/5), alles andere faellt auf Concrete zurueck. */
            extern int asb_collision_material_histogram(unsigned[64]);
            unsigned c[64] = {0};
            int leaves = asb_collision_material_histogram(c);
            if (leaves < 0) {
                fprintf(stderr, "[klang-test] Materialverteilung: kein Weltbaum geladen\n");
            } else {
                fprintf(stderr, "[klang-test] Materialverteilung (%d Blaetter):", leaves);
                for (int m = 0; m < 64; m++) {
                    if (!c[m]) continue;
                    const char *n = act_material_name((unsigned)m);
                    fprintf(stderr, "  %d%s%s%s=%u", m,
                            n ? "(" : "", n ? n : "", n ? ")" : "", c[m]);
                }
                unsigned schritt = c[2] + c[6] + c[7] + c[5];
                fprintf(stderr, "\n[klang-test]   davon Schrittmaterialien (2/6/7/5): "
                                "%u von %d = %.0f%%\n",
                        schritt, leaves, leaves ? 100.0 * schritt / leaves : 0.0);
            }
        }
            fprintf(stderr, "[klang-test] Gruppenmaske (API[380]): 0x%08x, "
                            "Bit 0 = %s\n",
                    pos_audio_group_mask(), pos_audio_group_enabled(0) ? "an" : "aus");
            int dmodel = pos_audio_distance_model();
            fprintf(stderr, "[klang-test] Abstandsmodell: 0x%04x (%s)\n", dmodel,
                    dmodel == 0xd004 ? "linear geklemmt -- wie FUN_8c0d707c"
                  : dmodel == 0xd002 ? "invers geklemmt -- OpenAL-Voreinstellung"
                  : "anderes");
            extern int asb_api379_calls(void);
            int ract=0, rst=0, rimm=0;
            pos_audio_ramp_stats(&ract, &rst, &rimm);
            fprintf(stderr, "[klang-test] API[379]-Blenden: %d angelegt, %d davon "
                            "sofort, %d gerade laufend, %d Aufrufe gesamt (HH_FADE=%s)\n",
                    rst, rimm, ract, asb_api379_calls(),
                    (getenv("HH_FADE") && getenv("HH_FADE")[0]=='0') ? "0" : "1");
            for (int h = 0; h < 16; h++) {
                float va = 0, vb = 0;
                if (!pos_audio_emitter_volume(h, &va, &vb)) continue;
                if (va == 1.0f && vb == 1.0f) continue;
                fprintf(stderr, "[klang-test]   Emitter %d: vol_a=%.3f vol_b=%.3f "
                                "-> %.3f\n", h, va, vb, va*vb);
            }
            if (getenv("HH_FADE_TEST"))
                pos_audio_ramp_selftest("[klang-test]", 0.25f, 4);
            const float *lp = pos_audio_listener();
            fprintf(stderr, "[klang-test] Hoerer bei (%.1f, %.1f, %.1f)\n",
                    lp[0], lp[1], lp[2]);
        }
        /* Kontrolle gegen den Fall "alle Klaenge landen auf demselben
         * Objekt, weil der Erzeuger kaputt ist": die DYNO-Tabelle einmal
         * ausgeben, id -> Platz. Mehrere Klaenge an einem Platz sind
         * richtig (ein Aufzug hat Auf- und Zuklang); mehrere IDS auf
         * einem Platz waeren der Fehler. */
        {
            int n = agd_dyno_record_count(), zero = 0;
            fprintf(stderr, "[klang-test] DYNO id->Platz (%d Saetze):", n);
            for (int id = 0; id < 64; id++) {
                int h = agd_dyno_object_from_id(id);
                if (h < 0) continue;
                fprintf(stderr, " %d->%d", id, h);
                if (h == 0) zero++;
            }
            fprintf(stderr, "\n[klang-test] davon auf Platz 0: %d\n", zero);
        }
    }
    fprintf(stderr, "[verkehr-test] Bild %ld, Kontrollarm=%s\n",
            f, (ctl && ctl[0] == '1') ? "AN (api_103 setzt nichts)" : "aus");
    fprintf(stderr, "[verkehr-test] Strassenknoten=%d  Fahrzeuge=%d  "
                    "Schattenvierecke=%d  Tick=%s\n",
            traffic_road_count(), traffic_count(), ground_shadow_drawn(),
            traffic_enabled() ? "an" : "aus");
    /* Der fuenfte u16 des ROAS-Kopfes je Strasse. Der Wert wird im ROM beim
     * Setzen in ein Fahrzeugfeld multipliziert; wofuer, ist offen. Die
     * VERTEILUNG ist die Frage: wenige Stufen -> eine Klasse, breite
     * Streuung -> eine Laenge. Deshalb wird jede Strasse gedruckt, nicht
     * eine Zusammenfassung. */
    for (int w = 0; w < 5; w++) {
        fprintf(stderr, "[verkehr-test] ROAS-Kopf u16 #%d:", w);
        for (int r = 0; r < traffic_road_count() && r < 40; r++)
            fprintf(stderr, " %d", traffic_road_header_u16(r, w));
        fprintf(stderr, "%s\n", traffic_road_count() > 40 ? " ..." : "");
    }
    /* Rundlauf: jedes Fahrzeug steht per Bau auf seiner Strasse, also MUSS
     * die Kandidatensuche genau diese Strasse zurueckgeben. Ein Test, der
     * seine eigene Erwartung kennt -- faellt er aus, liegt es an der Suche
     * und nicht an der Deutung. */
    int rt_ok = 0, rt_bad = 0;
    for (int i = 0; i < traffic_count() && i < 12; i++) {
        float p[3]; int road = -1, pt = -1;
        if (!traffic_get(i, p, &road, &pt)) continue;
        int qr = -1, qp = -1; float qt = 0.0f;
        int found = traffic_nearest_road(p, &qr, &qp, &qt);
        int same = (found && qr == road);
        if (same) rt_ok++; else rt_bad++;
        fprintf(stderr, "[verkehr-test]   #%d Strasse %d Punkt %d  "
                        "(%.1f, %.1f, %.1f)  Suche-> Strasse %d Punkt %d "
                        "t=%.3f  %s\n",
                i, road, pt, p[0], p[1], p[2], qr, qp, qt,
                same ? "gleich" : "ABWEICHUNG");
    }
    fprintf(stderr, "[verkehr-test] Rundlauf Kandidatensuche: %d gleich, "
                    "%d abweichend\n", rt_ok, rt_bad);

    /* GEGENPROBE. Ein Rundlauf, der 5 von 5 meldet, ist wertlos, solange
     * nicht gezeigt ist, dass er ueberhaupt scheitern KANN. Dieselben
     * Fahrzeuge, aber die Abfrage um 20000 Einheiten in X verschoben --
     * das liegt weit ausserhalb jeder Strasse dieses Levels. Bleibt die
     * Antwort dieselbe, misst der Rundlauf oben nichts. */
    int ng_same = 0, ng_diff = 0;
    for (int i = 0; i < traffic_count() && i < 12; i++) {
        float p[3]; int road = -1, pt = -1;
        if (!traffic_get(i, p, &road, &pt)) continue;
        float q[3] = { p[0] + 20000.0f, p[1], p[2] };
        int qr = -1, qp = -1; float qt = 0.0f;
        if (traffic_nearest_road(q, &qr, &qp, &qt) && qr == road) ng_same++;
        else ng_diff++;
    }
    fprintf(stderr, "[verkehr-test] Gegenprobe (+20000 in X): %d unveraendert, "
                    "%d verschoben -- der Rundlauf kann scheitern: %s\n",
            ng_same, ng_diff, ng_diff > 0 ? "ja" : "NEIN, Test ist wertlos");

    /* Das NAH-Trapez und die Strassenschnitte -- FUN_8c039d90s eigentliche
     * Arbeit. Der Punkt wird aus der STRASSE gerechnet (A + t*(B-A)); dass
     * er auf der VIERECKSKANTE liegt, ist eine davon unabhaengige Aussage
     * und damit die Pruefung. */
    float quad[4][3];
    if (!traffic_build_near_quad(quad)) {
        fprintf(stderr, "[verkehr-test] kein Nah-Trapez (keine Kamera "
                        "oder radius=0)\n");
        return;
    }
    fprintf(stderr, "[verkehr-test] Nah-Trapez in Weltkoordinaten:\n");
    for (int i = 0; i < 4; i++)
        fprintf(stderr, "[verkehr-test]   Ecke %d (%.0f, %.0f, %.0f)\n",
                i, quad[i][0], quad[i][1], quad[i][2]);

    float xs[64][3];
    int nx = traffic_border_crossings(quad, xs, 64);
    fprintf(stderr, "[verkehr-test] Strassenschnitte am Trapezrand: %d\n", nx);

    int shown = nx < 64 ? nx : 64;
    float worst = 0.0f;
    for (int i = 0; i < shown; i++) {
        /* Abstand zur naechsten Viereckskante, in XZ. */
        float best = -1.0f;
        for (int e = 0; e < 4; e++) {
            const float *P = quad[e], *Q = quad[(e + 1) & 3];
            float dx = Q[0] - P[0], dz = Q[2] - P[2];
            float dd = dx * dx + dz * dz;
            if (dd < 1e-9f) continue;
            float t = ((xs[i][0] - P[0]) * dx + (xs[i][2] - P[2]) * dz) / dd;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float ex = P[0] + dx * t - xs[i][0];
            float ez = P[2] + dz * t - xs[i][2];
            float d = sqrtf(ex * ex + ez * ez);
            if (best < 0.0f || d < best) best = d;
        }
        if (best > worst) worst = best;
        if (i < 6)
            fprintf(stderr, "[verkehr-test]   Schnitt %d (%.0f, %.0f, %.0f) "
                            "Abstand zur Kante %.3f\n",
                    i, xs[i][0], xs[i][1], xs[i][2], best);
    }
    if (shown > 0)
        fprintf(stderr, "[verkehr-test] groesster Kantenabstand ueber %d "
                        "Schnitte: %.4f  (muss ~0 sein)\n", shown, worst);

    /* Der Ring. Die Pruefung ist wieder unabhaengig von der Rechnung, die
     * sie prueft: gesetzt wird am Rand des NAHEN Trapezes, geprueft wird
     * gegen das FERNE. Ein Fahrzeug ausserhalb waere ein verpasster Abwurf. */
    float far_q[4][3];
    int have_far = traffic_build_far_quad(far_q);
    int inside = 0, outside = 0;
    for (int i = 0; i < traffic_count(); i++) {
        float p[3];
        if (!traffic_get(i, p, NULL, NULL)) continue;   /* nur aktive */
        if (!have_far) continue;
        if (traffic_point_in_quad(far_q, p)) inside++; else outside++;
    }
    fprintf(stderr, "[verkehr-test] Ring: angelegt=%d aktiv=%d  "
                    "nachgesetzt=%d abgeworfen=%d typtausch=%d\n",
            traffic_count(), traffic_active_count(),
            traffic_spawn_count(), traffic_drop_count(), traffic_swap_count());
    fprintf(stderr, "[verkehr-test] aktive Fahrzeuge im FERNEN Trapez: "
                    "%d innen, %d aussen  (aussen muss 0 sein)\n",
            inside, outside);

    /* "Im Trapez" ist nicht "auf dem Schirm". Ein Bildschirmfoto beantwortet
     * das hier nicht -- dieses Level zeichnet aus dieser Kamera ueberhaupt
     * keine Geometrie --, also wird stattdessen projiziert: Weltposition
     * durch proj*view, dann der Frustumtest ueber die homogene Koordinate.
     * Das ist genau die Frage, nur nachrechenbar statt ansehbar. */
    float pj[16], vw[16];
    if (camera_get_world_matrices(pj, vw)) {
        int on = 0, off = 0;
        for (int i = 0; i < traffic_count(); i++) {
            float p[3];
            if (!traffic_get(i, p, NULL, NULL)) continue;
            /* GL-Konvention: spaltenweise, m(r,c) = m[c*4+r]. */
            float e[4], c[4];
            for (int r = 0; r < 4; r++)
                e[r] = vw[0*4+r]*p[0] + vw[1*4+r]*p[1] + vw[2*4+r]*p[2] + vw[3*4+r];
            for (int r = 0; r < 4; r++)
                c[r] = pj[0*4+r]*e[0] + pj[1*4+r]*e[1] + pj[2*4+r]*e[2] + pj[3*4+r]*e[3];
            if (c[3] <= 0.0f) {
                off++;
                fprintf(stderr, "[verkehr-test]   #%d HINTER der Kamera "
                                "(w=%.1f)\n", i, c[3]);
                continue;
            }
            float nx = c[0]/c[3], ny = c[1]/c[3], nz = c[2]/c[3];
            int vis = (nx >= -1 && nx <= 1 && ny >= -1 && ny <= 1 &&
                       nz >= (kmyReversedZ() ? 0 : -1) && nz <= 1);   /* (1632) */
            if (vis) on++; else off++;
            fprintf(stderr, "[verkehr-test]   #%d NDC (%.2f, %.2f, %.2f) "
                            "Tiefe %.0f  %s\n",
                    i, nx, ny, nz, e[2], vis ? "IM BILD" : "ausserhalb");
        }
        fprintf(stderr, "[verkehr-test] im Bild: %d von %d aktiven\n",
                on, traffic_active_count());

        /* Wenn das Bild leer ist, ist die Frage nicht "wo ist mein Objekt",
         * sondern "wo ist alles andere" (todo (355)). Also: wo steht die
         * Kamera, wo liegen die geladenen Objekte, und wie viele davon
         * projizieren ueberhaupt ins Bild? */
        float R[9], cam[3];
        for (int r = 0; r < 3; r++)
            for (int c2 = 0; c2 < 3; c2++) R[r*3+c2] = vw[c2*4+r];
        /* cam = -R^T * t */
        for (int r = 0; r < 3; r++)
            cam[r] = -(R[0*3+r]*vw[12] + R[1*3+r]*vw[13] + R[2*3+r]*vw[14]);
        fprintf(stderr, "[verkehr-test] Kamera bei (%.0f, %.0f, %.0f)\n",
                cam[0], cam[1], cam[2]);

        ObjectManager *m2 = objman_get_global();
        int nobj = 0, nvis = 0, ngeo = 0;
        float lo[3] = {0}, hi[3] = {0}; int haveb = 0;
        for (int i = 0; m2 && i < m2->count; i++) {
            const GameObject *o = objman_get(m2, i);
            if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
            nobj++;
            if (o->aob_model) ngeo++;
            const float *q = o->pos;
            if (!haveb) { for (int r=0;r<3;r++){lo[r]=hi[r]=q[r];} haveb=1; }
            else for (int r=0;r<3;r++){ if(q[r]<lo[r])lo[r]=q[r]; if(q[r]>hi[r])hi[r]=q[r]; }
            float e2[4], c3[4];
            for (int r = 0; r < 4; r++)
                e2[r] = vw[0*4+r]*q[0] + vw[1*4+r]*q[1] + vw[2*4+r]*q[2] + vw[3*4+r];
            for (int r = 0; r < 4; r++)
                c3[r] = pj[0*4+r]*e2[0] + pj[1*4+r]*e2[1] + pj[2*4+r]*e2[2] + pj[3*4+r]*e2[3];
            if (c3[3] > 0.0f) {
                float ax=c3[0]/c3[3], ay=c3[1]/c3[3], az=c3[2]/c3[3];
                if (ax>=-1&&ax<=1&&ay>=-1&&ay<=1&&az>=-1&&az<=1) nvis++;
            }
        }
        fprintf(stderr, "[verkehr-test] objman: %d aktiv, %d mit Geometrie, "
                        "%d im Frustum\n", nobj, ngeo, nvis);
        if (haveb)
            fprintf(stderr, "[verkehr-test] Objekt-Huellbox x[%.0f..%.0f] "
                            "y[%.0f..%.0f] z[%.0f..%.0f]\n",
                    lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);

        /* Dieselben Tore wie `objman_render_all()`, hier nur gezaehlt:
         * `render_mode == 2` ueberspringt, und `draw_type` waehlt den
         * Durchgang. Das trennt "nicht abgeschickt" von "abgeschickt und
         * unsichtbar" -- ohne object.c anzufassen. */
        int skip_mode = 0, dt_cnt[8] = {0}, submit = 0;
        for (int i = 0; m2 && i < m2->count; i++) {
            const GameObject *o = objman_get(m2, i);
            if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
            if (o->render_mode == 2) { skip_mode++; continue; }
            int d = o->draw_type;
            if (d >= 0 && d < 8) dt_cnt[d]++;
            submit++;
        }
        fprintf(stderr, "[verkehr-test] Zeichentore: %d wegen render_mode==2 "
                        "uebersprungen, %d wuerden abgeschickt\n",
                skip_mode, submit);
        fprintf(stderr, "[verkehr-test] draw_type:");
        for (int d = 0; d < 8; d++) if (dt_cnt[d]) fprintf(stderr, " %d=%d", d, dt_cnt[d]);
        fprintf(stderr, "\n");

        /* A/B-Probe: `HH_TRAFFIC_ONLY=1` schaltet in DIESEM Bild alles ab,
         * was kein Fahrzeug ist. Erscheint der Verkehr danach im Bild, war
         * er vorher verdeckt -- und das Bild zeigte eine Flaeche vor der
         * Linse, nicht ein fehlendes Objekt. Ohne diese Probe waere
         * "unsichtbar" nicht von "verdeckt" zu unterscheiden. */
        const char *only = getenv("HH_TRAFFIC_ONLY");
        if (only && only[0] == '1') {
            int off2 = 0;
            for (int i = 0; m2 && i < m2->count; i++) {
                GameObject *o = objman_get(m2, i);
                if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
                int is_car = 0;
                for (int k = 0; k < traffic_count(); k++)
                    if (traffic_object(k) == o) { is_car = 1; break; }
                if (!is_car) { o->flags &= ~OBJ_FLAG_ACTIVE; off2++; }
            }
            fprintf(stderr, "[verkehr-test] A/B: %d Nicht-Fahrzeuge "
                            "abgeschaltet\n", off2);
        }
    }
}

static void asb_shadow_selftest(void)
{
    static int off = 0; static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_SHADOW_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }
    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    objtype_dump("beim Schattentest");
    ObjectManager *mgr = objman_get_global();
    int with_type = 0, active = 0;
    for (int i = 0; mgr && i < mgr->count; i++) {
        const GameObject *o = objman_get(mgr, i);
        if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
        active++;
        if (o->type_handle > 0) with_type++;
    }
    fprintf(stderr, "[schatten-test] Bild %ld: %d aktive Objekte, davon %d mit "
                    "type_handle; gezeichnete Vierecke im letzten Bild = %d\n",
            f, active, with_type, ground_shadow_drawn());

    /* ZWEITER ARM -- eine Sonde auf den ZEICHNER, nicht auf die Geometrie.
     * Die Geometrie ist schon gegen aob_viewers eigenen Parser geprueft
     * (todo.md (326)); offen ist nur, ob unter einer echten Instanz wirklich
     * ein Viereck landet. Dafuer bekommt der Typ der ersten Instanz hier eine
     * Kiste fester Groesse. Das entspricht NICHT dem, was das Skript
     * angefordert hat, und ist als Sonde beschriftet. */
    if (f == want && with_type > 0 && ground_shadow_drawn() == 0) {
        for (int i = 0; mgr && i < mgr->count; i++) {
            const GameObject *o = objman_get(mgr, i);
            if (!o || !(o->flags & OBJ_FLAG_ACTIVE) || o->type_handle <= 0) continue;
            const float bmin[2] = { -60.0f, -60.0f };
            const float bmax[2] = {  60.0f,  60.0f };
            fprintf(stderr, "[schatten-test] Sonde: Typ %d (Raum %d) bekommt "
                            "eine 120x120-Kiste\n", o->type_handle, o->type_space);
            objtype_set_ground_shadow(o->type_handle, o->type_space,
                                      bmin, bmax, 0, 0.0f, 0.0f, 0.0f, 128);
            break;
        }
        return;                       /* naechster Durchlauf misst */
    }
    off = 1;
}

/* asb_shot_hook() ist nach kamui2.c gewandert, direkt vor den
 * Buffer-Tausch -- dort feuert es in JEDER Szene. Siehe todo (357). */

static void asb_music_selftest(void)
{
    static int off = 0; static long want = -1; static long t0 = 0;
    static unsigned long pulled0 = 0;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_MUSIC_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    long f = (long)kmyGetFrameCount();
    if (f < want) return;
    if (f > want + 90) { off = 1; music_stop(); return; }

    const char *A = getenv("HH_MUSIC_A"); if (!A || !A[0]) A = "JackWalkGML";
    const char *B = getenv("HH_MUSIC_B"); if (!B || !B[0]) B = "Leila2GML";

    if (f == want) {
        fprintf(stderr, "[music-test] gefundene Titel auf der Disc: %d von 21\n",
                music_track_count());
        int ok = music_play(A, 1, 0);
        t0 = f; pulled0 = a64MusicFramesPulled();
        fprintf(stderr, "[music-test] '%s' gestartet=%d\n", A, ok);
    }
    if (f == want + 30) {
        music_dump("nach 30 Bildern");
        fprintf(stderr, "[music-test] Mischer zog seither %lu Rahmen "
                        "(= %.2f s bei 44100)\n",
                a64MusicFramesPulled() - pulled0,
                (double)(a64MusicFramesPulled() - pulled0) / 44100.0);
        /* Kontrollarm: derselbe Titel darf NICHT neu starten. */
        long before = music_position();
        music_play(A, 9, 9);
        fprintf(stderr, "[music-test] derselbe Titel erneut: Position %ld -> "
                        "%ld (muss weiterlaufen, nicht 0)\n",
                before, music_position());
    }
    if (f == want + 45) {
        /* Kontrollarm: ein Titel, den es nicht gibt. */
        char had[64]; snprintf(had, sizeof(had), "%s", music_current());
        long pos = music_position();
        int ok = music_play("GibtEsNichtGML", 0, 0);
        fprintf(stderr, "[music-test] erfundener Titel: gestartet=%d, laeuft "
                        "weiter '%s' (vorher '%s'), Position %ld -> %ld\n",
                ok, music_current(), had, pos, music_position());
    }
    if (f == want + 60) {
        fprintf(stderr, "[music-test] Wechsel auf '%s'\n", B);
        music_play(B, 2, 3);
        music_dump("direkt nach dem Wechsel");
    }
    if (f == want + 80) {
        music_dump("20 Bilder nach dem Wechsel");
    }
    (void)t0;
}

static void asb_camera_param_selftest(void)
{
    static int off = 0; static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_CAM_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    if ((long)kmyGetFrameCount() < want) return;
    off = 1;

    const float S = -12345.0f;
    float r[3];

    /* 1. Drehung: API[131] hinein (Grad), API[130] heraus (Grad). */
    camera_slot_set_rotation_deg(9, 30.0f, -45.0f, 90.0f);
    r[0] = r[1] = r[2] = S;
    int got = camera_slot_get_rotation(9, r);
    fprintf(stderr, "[cam-test] Drehung Slot 9: gesetzt (30, -45, 90) Grad -> "
                    "gelesen=%d Radiant (%.5f, %.5f, %.5f) -> Grad "
                    "(%.3f, %.3f, %.3f)\n",
            got, r[0], r[1], r[2],
            r[0] * 57.29578f, r[1] * 57.29578f, r[2] * 57.29578f);

    /* Kontrollarm: ein Slot, den nie jemand beschrieben hat. */
    r[0] = r[1] = r[2] = S;
    int got2 = camera_slot_get_rotation(200, r);
    fprintf(stderr, "[cam-test] Drehung Slot 200 (nie gesetzt): gelesen=%d "
                    "(%.1f, %.1f, %.1f) -- Sentinel ist %.1f\n",
            got2, r[0], r[1], r[2], S);

    /* 2. Anhaengsel: API[128] hinein, API[127] heraus. */
    ObjectManager *om = objman_get_global();
    int h = -1;
    /* Bevorzugt ein Objekt, das NICHT im Ursprung steht: bei (0,0,0) waere
     * "0 + 12 = 12" auch dann richtig, wenn die Position gar nicht aus dem
     * Objekt kaeme. Erst eine Zahl ungleich Null prueft die Summe. */
    for (int i = 0; i < 200 && om; i++) {
        GameObject *o = objman_get(om, i);
        if (o && (o->flags & OBJ_FLAG_ACTIVE) &&
            (o->world_matrix[3] != 0.0f || o->world_matrix[7] != 0.0f ||
             o->world_matrix[11] != 0.0f)) { h = i; break; }
    }
    for (int i = 0; i < 200 && om && h < 0; i++) {
        GameObject *o = objman_get(om, i);
        if (o && (o->flags & OBJ_FLAG_ACTIVE)) { h = i; break; }
    }
    if (h < 0) {
        fprintf(stderr, "[cam-test] kein aktives Objekt -- Anhaengsel nicht "
                        "pruefbar\n");
        return;
    }
    GameObject *o = objman_get(om, h);
    fprintf(stderr, "[cam-test] Objekt %d '%s' steht bei (%.2f, %.2f, %.2f)\n",
            h, o->name[0] ? o->name : "?", o->world_matrix[3],
            o->world_matrix[7], o->world_matrix[11]);

    /* Kein Objekt in diesem Lauf steht ausserhalb des Ursprungs, und bei
     * (0,0,0) waere "0 + 12 = 12" auch dann richtig, wenn die Position gar
     * nicht aus dem Objekt kaeme. Also wird sie hier kurz gesetzt und danach
     * zurueckgeschrieben -- so prueft die Summe wirklich beide Summanden. */
    float save[3] = { o->world_matrix[3], o->world_matrix[7], o->world_matrix[11] };
    o->world_matrix[3]  = 100.0f;
    o->world_matrix[7]  = 200.0f;
    o->world_matrix[11] = 300.0f;

    /* Drei verschiedene Versaetze, damit ein vertauschter oder verworfener
     * Versatz auffaellt. */
    camera_slot_attach(9, h, 3.0f, 12.0f, -7.0f);
    r[0] = r[1] = r[2] = S;
    int got3 = camera_slot_attached_position(9, r);
    fprintf(stderr, "[cam-test] Objekt auf (100, 200, 300) gesetzt, Versatz "
                    "(3, 12, -7): gelesen=%d (%.2f, %.2f, %.2f) -- erwartet "
                    "(103, 212, 293)\n", got3, r[0], r[1], r[2]);
    o->world_matrix[3] = save[0]; o->world_matrix[7] = save[1];
    o->world_matrix[11] = save[2];

    camera_slot_detach(9);
    r[0] = r[1] = r[2] = S;
    int got4 = camera_slot_attached_position(9, r);
    fprintf(stderr, "[cam-test] nach dem Loesen: gelesen=%d (%.1f, %.1f, %.1f)"
                    " -- Sentinel ist %.1f, Objekt=%d\n",
            got4, r[0], r[1], r[2], S, camera_slot_attached_object(9));
}

static void asb_interaction_selftest(asb_manager_t *m)
{
    static int off = 0;
    static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_IMODE_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    if ((long)kmyGetFrameCount() < want) return;
    off = 1;

    int mode_before = game_mode_get();
    fprintf(stderr, "[imode-test] Modus vorher = %d, blockierte Scheiben "
                    "bisher = %lu\n", mode_before, asb_block_skip_count());

    /* Die Modustabelle: der Kontrollpunkt ist Modus 10. ui_text.c hat
     * FUN_8c0a8740 unabhaengig von dieser Tabelle als Ruecklauf der
     * Meldungsbox belegt -- steht hier dieselbe Adresse, ist die Tabelle
     * an der richtigen Stelle gelesen. */
    fprintf(stderr, "[imode-test] Tabellenzeilen: 9->Flaggen=%#x Ruecklauf=%d | "
                    "10->Flaggen=%#x Ruecklauf=%d | 11->Flaggen=%#x Ruecklauf=%d | "
                    "5->Flaggen=%#x Ruecklauf=%d\n",
            interaction_mode_flags(9),  interaction_mode_has_tick(9),
            interaction_mode_flags(10), interaction_mode_has_tick(10),
            interaction_mode_flags(11), interaction_mode_has_tick(11),
            interaction_mode_flags(5),  interaction_mode_has_tick(5));

    /* Bestaetigungsdialog ohne Skript: der Modus muss auf 11 stehen. */
    game_mode_set(7);
    imode_confirm_begin(NULL, "SPIEL BEENDEN?", "Interface_selection_");
    fprintf(stderr, "[imode-test] Bestaetigung offen: Art=%d Modus=%d "
                    "gerettet=%d Antwort=%d\n",
            interaction_mode_active(), game_mode_get(), imode_saved_mode(),
            imode_answer());
    interaction_mode_dump("Bestaetigung offen");
    imode_exit_special();   /* beendet sie nicht -- andere Art */
    fprintf(stderr, "[imode-test] nach fremdem Ausstieg: Art=%d Modus=%d\n",
            interaction_mode_active(), game_mode_get());
    /* Statt abzuraeumen: den Wachhund arbeiten lassen. Genau hier haengt
     * der Kontrollarm -- mit HH_IMODE_ANSWER muss eine ANDERE Antwort
     * herauskommen als ohne. Kommt zweimal dasselbe, reicht der Wachhund
     * die Antwort gar nicht durch und dieser Test misst nichts. */
    for (int i = 0; i < 8 && interaction_mode_active(); i++)
        interaction_mode_tick();
    fprintf(stderr, "[imode-test] nach dem Wachhund: Art=%d Antwort=%d "
                    "Modus=%d (erwartet 7) aufgeloest=%lu\n",
            interaction_mode_active(), imode_answer(), game_mode_get(),
            imode_resolved_count());
    interaction_mode_reset();
    game_mode_set(mode_before);

    /* Das Tastenfeld: die Zellenanzeige und der Codevergleich. */
    game_mode_set(4);
    imode_keypad_begin(NULL, 1, 9, 8, 4);
    fprintf(stderr, "[imode-test] Tastenfeld offen: Modus=%d gerettet=%d "
                    "Anzeige=\"%s\" Stelle=%d\n",
            game_mode_get(), imode_saved_mode(), imode_display(),
            imode_keypad_position());
    imode_exit_pin();
    fprintf(stderr, "[imode-test] nach API[475]: Art=%d Modus=%d (erwartet 4)\n",
            interaction_mode_active(), game_mode_get());

    /* Sondermodus: Einstieg blockiert, API[478] beendet ihn. */
    game_mode_set(6);
    imode_special_begin(NULL, "DOOR_01", "Puzzle_Ship");
    int m_in = game_mode_get();
    imode_exit_special();
    fprintf(stderr, "[imode-test] Sondermodus: waehrenddessen Modus=%d "
                    "(erwartet 9), danach Modus=%d (erwartet 6), "
                    "aufgeloest=%lu\n",
            m_in, game_mode_get(), imode_resolved_count());

    game_mode_set(mode_before);
    fprintf(stderr, "[imode-test] Modus wieder = %d\n", game_mode_get());

    /* Das Auswahlrad braucht Inhalt, sonst misst der Radteil nichts: der
     * Inventar-Selbsttest raeumt am Ende auf, und ein leeres Rad kann auch
     * eine perfekt verdrahtete Taste nicht sichtbar machen. Zwei Kategorien,
     * damit auch das Umschalten etwas zu zeigen hat -- id 2 traegt cat 1,
     * id 13 traegt cat 0. */
    inventory_add(2, 1);
    inventory_add(1, 1);     /* h_decoy, ebenfalls cat 1 -- damit ein
                              * Radschritt wirklich weiterrueckt statt auf
                              * dem einzigen Eintrag stehenzubleiben */
    inventory_add(13, 1);
    inventory_rings_rebuild();
    fprintf(stderr, "[imode-test] Rad vorbereitet: Rad0-Zeiger=%d Rad1-Zeiger=%d\n",
            inventory_ring_cursor(0), inventory_ring_cursor(1));

    /* Die Raetseleingabe: erst ohne scharfes Raetsel (darf nichts tun),
     * dann mit. Zwei Laeufe, damit ein Nullergebnis eine Kontrolle hat. */
    puzzle_input_reset();
    puzzle_input_tick();
    fprintf(stderr, "[imode-test] Raetseleingabe ohne scharfes Raetsel: "
                    "Bewegungen=%lu Abgaben=%lu (scharf=%d Schritte=%d)\n",
            puzzle_input_moves(), puzzle_input_submits(),
            seq_puzzle_armed(), seq_puzzle_step_count());

    seq_puzzle_reset_all();
    seq_puzzle_set_step_values(1, 1, 2);
    seq_puzzle_set_step_timing(1, 20, 4.0f, 3);
    seq_puzzle_set_step_values(2, 3, 4);
    seq_puzzle_set_step_timing(2, 16, 5.0f, 4);
    seq_puzzle_start();
    fprintf(stderr, "[imode-test] Raetsel scharf: scharf=%d Schritte=%d "
                    "Position=%d erwartet=%d\n",
            seq_puzzle_armed(), seq_puzzle_step_count(),
            seq_puzzle_position(), seq_puzzle_expected_value());
    puzzle_input_dump("vor der Eingabe");
    seq_puzzle_dump("vor der Eingabe");

    /* Und die eine Frage, die die Aufrufe oben NICHT beantworten: haelt der
     * Modalzustand ein ECHTES Skript an? Alles bisher lief mit s == NULL.
     * Hier wird das erste geladene Skript geparkt; die naechsten Bilder
     * muessen den Zaehler asb_block_skip_count() steigen lassen, und der
     * Programmzeiger des Skripts darf sich dabei nicht bewegen. */
    if (m && m->count > 0) {
        asb_script_t *victim = m->scripts[0];
        g_imode_victim = victim;
        g_imode_pc0    = victim->pc;
        g_imode_skips0 = asb_block_skip_count();
        g_imode_deadline = (long)kmyGetFrameCount() + 10;
        imode_confirm_begin(victim, "BLOCKIERT DICH DAS?", "Interface_selection_");
        fprintf(stderr, "[imode-test] echtes Skript geparkt: '%s' "
                        "Stapelspitze=%d Schlafrest=%d\n",
                victim->name ? victim->name : "?", victim->stack_top,
                victim->sleep_remaining);
    }
}

/* Die Auswertung der Parkprobe, zehn Bilder spaeter. */
static void asb_interaction_block_check(void)
{
    if (!g_imode_victim) return;
    if ((long)kmyGetFrameCount() < g_imode_deadline) return;

    asb_script_t *v = g_imode_victim;
    unsigned long d = asb_block_skip_count() - g_imode_skips0;
    fprintf(stderr, "[imode-test] nach 10 Bildern: blockierte Scheiben +%lu, "
                    "Programmzeiger %s, Art=%d\n",
            d, (v->pc == g_imode_pc0) ? "unveraendert" : "BEWEGT",
            interaction_mode_active());

    /* Jetzt aufloesen und nachsehen, ob die Antwort im reservierten
     * Stapelplatz landet -- der Platzhalter war 1. */
    int slot = v->stack_top - 1;
    uint64_t before = (slot >= 0) ? v->stack[slot] : 0;
    imode_exit_pin();                 /* falsche Art: darf nichts aufloesen */
    fprintf(stderr, "[imode-test] falscher Ausstieg: Art=%d (muss 1 bleiben)\n",
            interaction_mode_active());
    interaction_mode_tick();
    /* Wachhund aus? Dann von Hand aufloesen, damit das Skript weiterlaeuft. */
    for (int i = 0; i < 4 && interaction_mode_active(); i++)
        interaction_mode_tick();
    if (interaction_mode_active()) interaction_mode_reset();
    uint64_t after = (slot >= 0) ? v->stack[slot] : 0;
    fprintf(stderr, "[imode-test] Stapelplatz %d: vorher=%llu nachher=%llu "
                    "(Platzhalter war 1)\n", slot,
            (unsigned long long)before, (unsigned long long)after);
    g_imode_victim = NULL;
}

static void asb_counter_selftest(void)
{
    static int off = 0;
    static long want = -1;
    if (off) return;
    if (want < 0) {
        const char *e = getenv("HH_CW_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 60;
    }
    if ((long)kmyGetFrameCount() < want) return;
    off = 1;

    const char *dg = getenv("HH_CW_DIGITS");
    int digits = dg && dg[0] ? (int)strtol(dg, NULL, 0) : 4;

    counter_widget_reset_all();
    static const int args[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
    counter_widget_init(0, " ABCDEFGHIJKLMNOPQRSTUVWXYZ.-!0123456789=+)=[]'&?:/%#", args);
    counter_widget_set_digit_scale(0, digits, 2);
    counter_widget_set_column(0, 2);
    counter_widget_set_cursor(0, 24, 40);

    /* CONSOLE.ASB's own sequence: string, int, newline -- fifty times over.
     * Three rows is enough to show the cursor really returns to the margin. */
    static const struct { const char *label; int value; } rows[] = {
        { "FPS", 30 }, { "DRAWN TRI", 1234 }, { "NEG", -7 },
    };
    for (unsigned i = 0; i < sizeof(rows)/sizeof(rows[0]); i++) {
        counter_widget_draw_string(0, rows[i].label);
        counter_widget_draw_int(0, rows[i].value);
        counter_widget_newline(0);
    }
    counter_widget_draw_float(0, 12.75f);
    counter_widget_dump("nach drei Zeilen plus einem Gleitkommawert");

    /* The charset really gates: a character the widget was not given must
     * not appear. Lowercase is absent from the set above. */
    counter_widget_clear(0);
    counter_widget_set_cursor(0, 0, 0);
    counter_widget_draw_string(0, "ABC abc 123");
    {
        int x = 0, y = 0;
        const char *r = counter_widget_run(0, 0, &x, &y);
        fprintf(stderr, "[cw-test] 'ABC abc 123' durch den Zeichensatz -> \"%s\"\n",
                r ? r : "(nichts)");
    }

    /* API[70] drops the runs but must NOT move the cursor. */
    int cx = counter_widget_cursor_x(0), cy = counter_widget_cursor_y(0);
    counter_widget_clear(0);
    fprintf(stderr, "[cw-test] nach clear: %d Laeufe, Zeiger (%d,%d) -> (%d,%d)\n",
            counter_widget_run_count(0), cx, cy,
            counter_widget_cursor_x(0), counter_widget_cursor_y(0));

    /* --- the step-sequence puzzle --- */
    seq_puzzle_reset_all();
    /* Four steps, 1-based as the scripts index them. */
    for (int i = 1; i <= 4; i++) {
        seq_puzzle_set_step_values(i, i * 10, i * 100);
        seq_puzzle_set_step_timing(i, 40 + i, (float)i * 0.5f, i);
    }
    seq_puzzle_dump("konfiguriert");
    seq_puzzle_start();
    fprintf(stderr, "[seq-test] nach start: Schrittnummer=%d erwartet=%d Summe=%d\n",
            seq_puzzle_step_number(), seq_puzzle_expected_value(), seq_puzzle_score());

    seq_puzzle_advance();
    fprintf(stderr, "[seq-test] nach advance: Schrittnummer=%d erwartet=%d Summe=%d\n",
            seq_puzzle_step_number(), seq_puzzle_expected_value(), seq_puzzle_score());

    /* Guess relative to the current position (1). The API takes a 1-based
     * index and subtracts one, so pass what a script would pass. */
    const char *gv = getenv("HH_SEQ_GUESS");
    int guess1 = gv && gv[0] ? (int)strtol(gv, NULL, 0) : 2;
    seq_puzzle_submit_guess(guess1 - 1);
    int before = seq_puzzle_state();
    seq_puzzle_validate();
    fprintf(stderr, "[seq-test] Tipp %d (Position %d): Zustand %d -> %d%s\n",
            guess1 - 1, seq_puzzle_position(), before, seq_puzzle_state(),
            seq_puzzle_state() == 4 ? "  (geloest)" : "  (Ereignis 6 gefeuert)");

    /* Run off the end: the last advance must disarm and report -1. */
    for (int i = 0; i < 6; i++) seq_puzzle_advance();
    fprintf(stderr, "[seq-test] ueber das Ende hinaus: scharf=%d Zustand=%d erwartet=%d\n",
            seq_puzzle_armed(), seq_puzzle_state(), seq_puzzle_expected_value());
    seq_puzzle_reset_all();

    /* Leave visible lines standing rather than clearing up: the whole point
     * of the render half is that the glyphs reach the screen through the real
     * atlas, and a widget emptied in the same frame never asks for one. The
     * font2d load line in the log is the evidence that they did.
     *
     * TWO slots, because the font is picked from the shape of the charset
     * (see counter_widget.c): slot 0 has the alphabetic outlier's set, slot 1
     * the digits-plus-colon set that 27 of the 28 corpus sites pass. They must
     * resolve to two DIFFERENT atlases -- one 11-glyph COUNTER30 and one
     * alphabetic -- and neither may register a charset with font2d, which is
     * what clobbered COUNTER30's own map before. */
    counter_widget_clear(0);
    counter_widget_set_cursor(0, 24, 40);
    counter_widget_draw_string(0, "SCORE");
    counter_widget_draw_int(0, 1234);

    static const int args1[8] = { 1, 4, 0, 32, 32, 0, 0, 0 };
    counter_widget_init(1, "0123456789:", args1);
    counter_widget_set_digit_scale(1, digits, 2);
    counter_widget_set_cursor(1, 24, 120);
    counter_widget_draw_int(1, 42);
    fprintf(stderr, "[cw-test] Zeichensatz-Schriftwahl: Platz 0 -> '%s', Platz 1 -> '%s'\n",
            counter_widget_font(0), counter_widget_font(1));
    /* The cell map, with the case fold as its own control: slot 0's charset
     * names only UPPERCASE letters, so 'a' must resolve to 'A''s cell rather
     * than to -1, while a character in neither set stays -1. */
    fprintf(stderr, "[cw-test] Zellenkarte Platz 1 (Ziffern): '0'->%d '9'->%d "
                    "':'->%d 'A'->%d\n",
            counter_widget_cell_of(1, '0'), counter_widget_cell_of(1, '9'),
            counter_widget_cell_of(1, ':'), counter_widget_cell_of(1, 'A'));
    fprintf(stderr, "[cw-test] Zellenkarte Platz 0 (Alphabet): 'A'->%d 'Z'->%d "
                    "'0'->%d | Faltung 'a'->%d 'z'->%d | '~'->%d\n",
            counter_widget_cell_of(0, 'A'), counter_widget_cell_of(0, 'Z'),
            counter_widget_cell_of(0, '0'),
            counter_widget_cell_of(0, 'a'), counter_widget_cell_of(0, 'z'),
            counter_widget_cell_of(0, '~'));
}

/* (1439) HH_ASB_POKE="<bild>:<skript>:<versatz>:<wert>[,...]": ab dem Bild
 * einmal ein 32-Bit-Wort im ADDR_A-Rahmen des ersten Skripts setzen, dessen
 * Name <skript> enthaelt (ohne Gross/Klein).  Kopflose Wegprobe fuer
 * Levelausgaenge, die an Skriptzustaenden haengen (z. B. S22_GS_AS A[0x10]
 * == 6).  Werkzeug, kein Spielverhalten. */
static void asb_poke_step(asb_manager_t *m)
{
    static int done[8];
    const char *e = getenv("HH_ASB_POKE");
    if (!e) return;
    unsigned long now = (unsigned long)kmyGetFrameCount();
    int idx = 0;
    for (const char *p = e; p && *p && idx < 8; idx++) {
        long f; char nm[64]; unsigned off; long val;
        if (sscanf(p, "%ld:%63[^:]:%i:%li", &f, nm, (int *)&off, &val) == 4 && !done[idx] && now >= (unsigned long)f) {
            for (int i = 0; i < m->count; i++) {
                asb_script_t *sc = m->scripts[i];
                if (!sc || !sc->name || !sc->frame_a || !strcasestr(sc->name, nm)) continue;
                int32_t v = (int32_t)val;
                memcpy(sc->frame_a + off, &v, 4);
                fprintf(stderr, "[poke] Bild %lu: %s A[0x%x] = %ld\n", now, sc->name, off, val);
                done[idx] = 1;
                break;
            }
        }
        p = strchr(p, ','); if (p) p++;
    }
}

int g_traffic_ticked_early = 0;   /* (1628) */
void asb_manager_execute_all(asb_manager_t *m)
{
    asb_poke_step(m);
    asb_msgbox_selftest(m);
    asb_focus_selftest(m);
    asb_inventory_selftest();
    asb_document_selftest();
    asb_counter_selftest();
    asb_licence_selftest();
    /* One frame of the player's agency gate -- counts the frames control is
     * taken away, which is what a measurement can see. See player_control.h. */
    asb_focus_tick();
    player_control_tick();
    /* Ein Bild des Interaktions-Modalzustands (API[470]/[472]/[474]/[477])
     * und ein Bild der Raetseleingabe. Beide gehoeren vor die Skripte: ein
     * Modalzustand, der in diesem Bild fertig wird, soll das angehaltene
     * Skript noch in diesem Bild freigeben. */
    interaction_mode_tick();
    puzzle_input_tick();
    /* Ein Bild Verkehr. Nach den Modalzustaenden, weil ein angehaltenes
     * Skript den Verkehr nicht anhaelt -- auf der DC laeuft er in
     * FUN_8c0394a6 unabhaengig von der Skriptschleife. */
    /* (821) die Bildzeit, nicht fest 1/60 s -- sonst liefen Verkehr und
     * Klangschritte bei mehr als 60 Bildern je Sekunde zu schnell */
    {
        float fdt = kmyGetDeltaTime();
        if (fdt > 1.0f / 15.0f) fdt = 1.0f / 15.0f;
        if (!g_traffic_ticked_early)   /* (1628) game_main ran it before objman_update_all */
        traffic_tick(fdt);
        seq_tick(fdt);            /* .SEQ-Schrittwechsel, siehe seq_loader.h */
    }
    /* Angeheftete Emitter dem Besitzer nachziehen -- der Port-Gegenpart zu
     * FUN_8c0d2a70s `if (satz->besitzer) FUN_8c09aeb2(besitzer+8, satz)`.
     * Muss NACH dem Verkehrstakt stehen: sonst haengt ein Fahrzeugklang ein
     * Bild hinter seinem Fahrzeug. */
    pos_audio_tick();
    asb_traffic_selftest();
    asb_shadow_selftest();
    asb_delta_selftest();
    asb_music_selftest();
    asb_camera_param_selftest();
    asb_interaction_selftest(m);
    asb_interaction_block_check();

    /* Per-frame check, so a level whose scripts have gone quiet still exits
     * on the signal -- the CALL_API path alone left such a run hanging until
     * SIGKILL. */
    if (census_enabled() && s_census_quit) {
        asb_census_report();
        exit(s_census_quit);
    }

    /* Before the scripts run, so a handler woken by event 0x0f gets its
     * first slice in the same frame the completion lands. */
    asb_hero_action_tick();

    /* Same reason, and the same order as the DC's main loop, which runs the
     * timer service (FUN_8c0cef40) ahead of the script executor. */
    asb_logic_steps_begin();
    /* (2056) 0x8c0afaac: the race's tick counter stands while 0x8c247664 is
     * set (pause list, FUN_8c09308a).  HH_RACE_PAUSE_OLD=1 = it ran on. */
    if (!licence_test_paused() || getenv("HH_RACE_PAUSE_OLD"))
    race_clock_tick(s_logic_steps);    /* (691) the race countdown, per logic tick */
    seq_puzzle_tick(s_logic_steps);    /* (1323) FUN_8c030d58, the bomb timer */
    asb_manager_tick_timers(m);

    /* The 30-slot projectile pool (FUN_8c0d9380), stepped once per frame.
     * It lives here rather than next to objman_update_all() for the same
     * reason asb_level.h documents for its own half: the per-frame level
     * loop is in game_main.c, a file this pass does not modify.  This is
     * the DC's own ordering anyway -- the projectile update runs in the
     * game tick alongside the script pass, not inside the object manager. */
    /* (706) bit 0x2 of the mode's tick flags is FUN_8c04d830, the level
     * simulation -- projectiles, bodies, mines, doors, enemies; the pause
     * menu (mode 2), the result screen (0x1a) and the VR menu (3) hold it. */
    int sim = (game_mode_tick_flags(game_mode_get()) & GM_TICK_LEVEL) != 0;
    if (sim) {
        projectile_tick();
        /* FUN_8c0cfb88, the simulation-world step, runs in the same tick. */
        rb_step_all(projectile_last_dt());
        mine_pool_tick(projectile_last_dt());
        grenade_pool_tick(projectile_last_dt());   /* (942) FUN_8c07746c */
        missile_pool_tick(projectile_last_dt());   /* (968) */
        gw_cannon_tick(projectile_last_dt());      /* (1722) */
        ad2_tick(projectile_last_dt());            /* (1724) */
        a1p_tick();                                /* (1726) */
        asb_adam_armour_tick();
        /* Armed doors advance one frame per script pass -- API[338]/[339] arm
         * them, FUN_8c0552c0/FUN_8c0553e4's transcribed state machine runs here. */
        for (int st = 0; st < s_logic_steps; st++)   /* (829) rate per DC frame */
            agd_door_tick();
        anim_state_tick();                 /* (688) the STAT clip queues */
    }
    ui_marker_sync();                  /* (692) FUN_8c0c36b4: the marker sprites */
    hud_radar_alert_frame();           /* (702) FUN_8c0591ac: alert max once a frame, event 0x16 */
    if (sim && game_mode_get() == 5 && asb_get_player_slot() >= 0)         /* (1781) */
        hud_gauge_hero_tick(s_logic_steps, hero_run_factor(), player_hp_armour(), hud_radar_get_alert());
    asb_items_link_level_script();   /* FUN_8c090010 */
    map_hud_refresh();               /* radar/map per-surface reveal */
    map_hud_selftest();
    asb_enemy_hit_selftest();     /* (642) HH_ENEMY_HIT_TEST */
    if (sim) asb_enemy_tick();    /* (644) Reaktionsklammern laufen aus */
    /* (843) FUN_8c07d2c2 (the three FUN_8c07d200) runs inside FUN_8c04ddb4's
     * world-HUD block -- once per DC frame, and not at all in the pause
     * menu or under the letterbox */
    if (game_mode_world_hud())
        for (int st = 0; st < s_logic_steps; st++)   /* (827) per 30-Hz tick, not per frame */
            hud_gauge_tick();        /* FUN_8c07d200 x3 -- API[439]..[442]'s fades (623) */
    fmv_player_tick();               /* API[438]: pumps a running .4XM (630) */
    agd_registry_selftest();
    aob_texa_selftest();
    enemy_alert_selftest();   /* (755) HH_ENEMY_ALERT_TEST=1 */
    leila_help_selftest();    /* (756) HH_LEILA_HELP_TEST=1 */
    room_spawn_selftest();    /* (758) HH_ROOM_SPAWN_TEST=1 */
    particle_fx_selftest();   /* (766) HH_PARTICLE_FX_TEST=1 */
    music_fade_duck_selftest();  /* (873) HH_MUSIC_DUCK_TEST=1 */

    /* (749) Der Blendenschrittmacher der Musik -- FUN_8c09f72a laeuft auf
     * der DC je Bild aus der Hauptschleife FUN_8c04efe0. Der Pegel wird nur
     * neu gesetzt, wenn sich wirklich etwas bewegt hat, damit die Blende
     * nicht jedes Bild gegen API[607] antritt. */
    if (music_fade_tick(s_logic_steps))
        a64SetMusicVolume(music_fade_volume255());
    music_alert_tick(s_logic_steps, hud_radar_get_alert());   /* (1764) */

    /* (754) Die Bewegungsspuren aus API[216]/[217] -- auf der DC laeuft ihr
     * Takt aus FUN_8c0f1bd8 ueber das globale Objektfeld, also je Bild. */
    if (game_mode_sim_runs())          /* (2065) 0x8c04d85a */
    obj_tween_tick(s_logic_steps);

    /* (677) the executor steps as many logic ticks as the frame is worth */
    for (int step = 0; step < s_logic_steps; step++)
        for (int i = 0; i < m->count; i++)
            asb_script_execute(m->scripts[i]);
    asb_sleep_mode_tick();             /* (853) API[426]s Modus 0x11 zurueck */

    /* (635) Event 7 = "level started", broadcast to every script by the level
     * transition executor FUN_8c0954b4 right after the archive is loaded,
     * the init handlers have run and the checkpoint is taken (a second
     * producer, FUN_8c0dcc50, is the continue/load path). 239 handlers in
     * 144 scripts hang on it -- HQ_3's unlocks and enters rooms from the
     * flag state and STARTS THE LEVEL MUSIC there. Fired here once every
     * script has come to rest after its init: on the DC init runs to its
     * YIELD synchronously, so "after init" is one instant; here a sleeping
     * or blocked init must be allowed to finish first, since a dispatch
     * would otherwise hijack its PC. */
    if (g_level_start_pending && !s_loading) {
        int busy = 0;
        for (int i = 0; i < m->count; i++) {
            asb_script_t *sc = m->scripts[i];
            if (!sc) continue;
            if (sc->sleep_remaining > 0 || (sc->active && !sc->yielded)) { busy = 1; break; }
            if (g_script_block_fn && g_script_block_fn(sc)) { busy = 1; break; }
        }
        if (!busy) {
            g_level_start_pending = 0;
            asb_checkpoint_refresh_on_start();       /* (1520) the ROM's checkpoint moment */
            { extern void asb_entry_apply_on_start(void); asb_entry_apply_on_start(); }   /* (2038) */
            int n = 0;
            /* Run each handler at once, the way FUN_8c0dc7e4(-4, 7) does --
             * a PC left for "next frame" can be overwritten by the timer
             * service's own dispatch before it ever runs. */
            for (int i = 0; i < m->count; i++)
                if (asb_script_fire(m->scripts[i], 7, 0, 0)) n++;
            fprintf(stderr, "[asb] level start: event 7 to %d of %d script(s) (FUN_8c0954b4)\n",
                    n, m->count);
        }
    }
}

/* (1895) The pass inside the level load.  It stepped the scripts only when the
 * frame happened to be worth a 30 Hz tick -- at 60 fps every other load -- and
 * then init AND event 7 ran before the entrance and the checkpoint were set.
 * FUN_8c0954b4: archive, init handlers, checkpoint, event 7.  That is the order
 * of the first regular pass (asb_checkpoint_refresh_on_start), so the scripts
 * always wait for it.  HH_LOAD_RUN_OLD=1 = alt. */
void asb_manager_execute_loading(asb_manager_t *m)
{
    int keep = s_logic_steps;
    /* (1918) setting s_logic_steps = 0 here was not enough: execute_all()
     * begins by counting the frame's ticks anew, so every other load still ran
     * init and event 7 early.  HH_LOAD_STEPS_OLD=1 = that state. */
    if (!getenv("HH_LOAD_RUN_OLD")) { s_logic_steps = 0; s_loading = !getenv("HH_LOAD_STEPS_OLD"); }
    asb_manager_execute_all(m);
    s_loading = 0;
    s_logic_steps = keep;
}

void asb_manager_request_level_start(asb_manager_t *m)
{
    (void)m;
    g_level_start_pending = 1;
}

void asb_hero_action_reset(void);
void asb_named_res_reset(void);
void asb_enemy_profiles_reset(void);
void asb_subtitle_tracks_reset(void);
void asb_vehicle_types_reset(void);
void asb_target_records_reset(void);
void asb_static_lights_reset(void);
void asb_enemy_spawns_reset(void);
void asb_emitters_reset(void);
void interaction_mode_reset(void);
void puzzle_input_reset(void);

void asb_manager_clear(asb_manager_t *m)
{
    /* The pending-action queue holds asb_script_t pointers; dropping them
     * before the scripts are freed is what keeps them from dangling into
     * the next level. */
    asb_hero_action_reset();
    asb_sleep_mode_reset();            /* (853) */

    /* Same reason, one level up: API[49]/[50]'s named-resource registry hands
     * scripts an index-plus-1 into a 128-slot table of resolved asset paths.
     * asb_named_res_reset() existed for this and had NO caller anywhere in
     * the port, so the table only ever grew -- across archives, across levels
     * -- until it was full, after which register() returns 0 and every
     * further API[49] hands out the "unresolved" handle for the rest of the
     * session. Measured: 96 levels use API[49]/[50], 21 distinct (dir, name)
     * pairs in the largest and a median of 5, so a long session really does
     * reach 128. Here and not in asb_api.c because the correct lifetime is
     * the level's script set, not the mounted archive: the port temporarily
     * mounts HERO and ENEMIES inside one level's setup (verified in a
     * headless run), so an archive-keyed flush would strand live handles.
     * todo.md (239). */
    asb_named_res_reset();

    /* Two more pools that hand scripts an index-plus-1 handle and so have
     * exactly the same lifetime, and exactly the same "defined but never
     * called" bug the paragraph above describes. API[172]'s enemy-profile
     * pool (todo.md (255)) and API[597]'s subtitle-track pool (todo.md
     * (257)) both hold parsed file contents that belong to the level being
     * torn down; the subtitle one additionally hands ui_text.c a pointer
     * into its own storage, so freeing it without stopping playback would
     * leave the overlay reading freed memory -- asb_subtitle_tracks_reset()
     * stops it first for that reason. */
    asb_enemy_profiles_reset();
    asb_subtitle_tracks_reset();
    projectile_reset_all();   /* FUN_8c0d7a34 */
    rb_reset_all();           /* FUN_8c0cfbe0 */
    /* Derselbe Grund: der Modalzustand haelt einen Zeiger auf das
     * aufrufende Skript. Ueberlebt er den Levelwechsel, zeigt er auf
     * freigegebenen Speicher. */
    interaction_mode_reset();
    puzzle_input_reset();
    /* (749) Nicht geraten: `FUN_8c09edbe` setzt `0x8c24d888`/`0x8c24d88c`
     * mit `fldi1` auf 1,0 und die Schrittweiten auf 0 -- und es laeuft aus
     * `FUN_8c094e6c`, dem belegten Level-Vollreset (siehe api_219). Ohne
     * das bliebe die Musik nach einem Level, das ausgeblendet hat, fuer
     * immer stumm. */
    music_fade_reset();
    /* (1798) Der Pegel gilt sofort, nicht erst beim naechsten API[607] oder
     * einer Blende: sonst spielte das Hauptmenue mit dem Startwert 160/255
     * oder dem Pegel des letzten Levels statt mit 1/3 (FUN_8c09ef84 ->
     * FUN_8c02b804: 200*log10(pegel) Zehntel-dB = lineare Amplitude). */
    if (!getenv("HH_MUSIC_BASE_OLD")) a64SetMusicVolume(music_fade_volume255());
    fprintf(stderr, "[musik] Levelreset: Musikpegel %d/255\n", a64GetMusicVolume());
    /* (754) FUN_8c0e69a8 loescht die Spuren aller Objekte. Sie haengen auf
     * der DC am Objekt und sterben mit ihm; dieser Port fuehrt sie in einem
     * eigenen Pool, der deshalb beim Levelwechsel geleert werden muss. */
    obj_tween_reset();
    world_sensors_reset();        /* (1739) */
    redfight_reset();             /* (1740) */
    ship_puzzle_reset();          /* (1745) */
    safe_puzzle_reset();          /* (1746) */
    deck_boss_reset();            /* (1747) */
    laser_gate_reset();           /* (1748) FUN_8c09290c */
    /* Die Typdatensaetze haengen an den Griffen aus API[49]/API[104], und
     * die werden beim Levelwechsel neu vergeben -- ein Schatten aus dem
     * vorigen Level gehoerte sonst zum falschen Modell. */
    objtype_reset_all();
    ped_path_reset_all();
    asb_enemy_alerts_reset(); /* API[197]'s side table */
    hh_light_bindings_reset(); /* API[24]'s per-object SUN intensities */
    asb_item_interaction_reset(); /* API[231]'s level-shared script */
    mine_pool_reset();            /* FUN_8c09cfe8 / level teardown */
    grenade_pool_reset();         /* (942) */
    decoy_pool_reset();           /* (1005) */
    missile_pool_reset();         /* (968) */
    gw_cannon_reset();            /* (1722) */
    shadow_desc_clear_all();   /* (1733) the records belong to the objects of the level that ends */
    player_control_set(1);        /* (1729) a new hero object is born with +3 = 1 */
    ad2_reset(); a3f_reset(); a1p_reset(); asb_adam_armour_reset();   /* (1724) */
    agd_door_reset();             /* AGD DOOR runtime table -- API[338]/[339]/[344]/[345] */
    race_clock_reset();           /* (691) */
    race_track_reset();           /* (694) */
    bike_reset();                 /* (699) */
    anim_state_reset();           /* (688) */
    crate_push_reset();           /* (693) the hero's crate, if he held one */
    camera_script_reset();        /* (708) the CAMS cameras of the level */
    agd_item_reset();             /* AGD ITEM runtime table -- API[320] */
    light_anim_reset();           /* (1750) */
    asb_triggers_reset();         /* FUN_8c114b08 -- API[423]/[425]'s 100 slots */
    ui_text_reset_subtitle_origin(); /* API[254]/[255]'s subtitle box origin */
    map_hud_reset();              /* radar/map instance pool -- API[292]/[293]/[297] */
    hud_gauge_level_reset();      /* (1148) FUN_8c094e6c lines 32/83: FUN_8c07e698 + FUN_8c07cba8(1,0,0) */
    hud_gauge_deactivate_boss();  /* FUN_8c094e6c line 84: FUN_8c07d000, record 0 only (623) */
    kmySetFogEnabled(0);          /* FUN_8c071c98: DAT_8c14b428 = 0 -- fog off until API[165] (625) */
    kmyFogVolumesClear();         /* FUN_8c071c98: Volumenpool leer (920) */
    hud_radar_set_state(0);       /* (1779) FUN_8c094e6c -> FUN_8c0b1378(0); the level script switches it on (API[416]) */
    hud_radar_blips_reset();      /* FUN_8c0b1424 -- API[413]/[414]/[415]/[417]/[422] */
    /* API[104]'s traffic-vehicle catalog -- same lifetime rule as
     * named_res: per level script reload, never per archive. */
    asb_vehicle_types_reset();
    traffic_reset();              /* API[103]s Fahrzeuge -- dieselbe Lebensdauer */
    seq_reset();                  /* laufende .SEQ, wie die Emitter selbst */
    /* API[330]'s target/lock-on registry -- same per-level lifetime. */
    asb_target_records_reset();
    /* API[504]'s runtime static lights -- same per-level lifetime. */
    asb_static_lights_reset();
    asb_enemy_spawns_reset();
    asb_emitters_reset();
    if (asb_level_tables_reset) asb_level_tables_reset();       /* (1884) */

    for (int i = 0; i < m->count; i++) {
        asb_script_destroy(m->scripts[i]);
        m->scripts[i] = NULL;
    }
    m->count = 0;
}

void asb_trigger_zones_reset(void)
{
    g_asb_trigger_zone_count = 0;
}

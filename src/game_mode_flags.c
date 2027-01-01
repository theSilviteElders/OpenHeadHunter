/* game_mode_flags.c -- (706) the per-mode tick flags of the DC's mode table.
 *
 * FUN_8c073870(mode) installs DAT_8c14b498/90/94 from the table at
 * 0x8c14b4a8 (stride 0xc: {u32 flags, fn *pre, fn *post}); the game tick
 * FUN_8c04efe0 then gates its stages on single bits of DAT_8c14b498:
 *
 *   0x001  FUN_8c04dc12 (the backdrop frame, asw_loader.c's BACK strip)
 *   0x002  FUN_8c04d830 (the level tick: objects, enemies, projectiles, doors)
 *   0x008  FUN_8c0cef40 (the timer service, event 0)
 *   0x010  FUN_8c04ec14 (zone events 9/10/0x17/0x1a/0x1b/0x23)
 *   0x020  the 0x17 pass inside FUN_8c04ec14
 *   0x040  the WORLD HUD is drawn (FUN_8c04ddb4; the old note "SKIPPED"
 *          had it backwards, (841) -- see game_mode_world_hud below)
 *   0x080  the pause menu may open (pause_menu.c)
 *   0x200  FUN_8c04ef1c (the LISTENER's map zone, events 0xb/0xc) and
 *          FUN_8c0d5b9e (the sound-emitter table's per-frame step)
 *
 * Entry 0x16 is the blocking puzzles': FUN_8c073eba(flags, hook, 0) fills it at
 * run time; (1746) 0x0205 is what the code lock, the monitor and the chemicals
 * puzzle pass -- the picture and the sound go on, the level and its HUD rest.
 * The 32 words below are the table read out of 1ST_READ.BIN.  What made
 * it matter: the licence result screen is mode 0x1a = 0x0201, so the zone
 * pass stops the moment API[536](0) switches modes -- the "CLEARED" branch
 * of a per-frame event-9 handler runs once, not every frame. */
#include "game_mode.h"
#include "letterbox.h"

#include <stdio.h>
#include <stdlib.h>

static const unsigned short k_flags[32] = {
    0xffff, 0x021f, 0x0280, 0x0201, 0x0041, 0xffff, 0xffff, 0xffff,
    0x0241, 0x025f, 0x021f, 0x0259, 0x0000, 0x0000, 0x0a3f, 0x0247,
    0x025f, 0x0a67, 0x0827, 0x0247, 0x0000, 0x0241, 0x0205, 0x0827,
    0x020f, 0x020f, 0x0201, 0x0241, 0x0200, 0x0a1f, 0x0200, 0x0006,
};

/* (853) siehe game_mode.h */
#define GM_STACK_MAX 16
static struct { int handle, mode, prev; unsigned hook; } s_gm_stack[GM_STACK_MAX];
static unsigned s_hook_flags = 0x205;   /* (1908) table entry 0x16, filled at run time */
static int s_gm_depth = 0, s_gm_next = 1;

int game_mode_push(int mode)
{
    if (s_gm_depth >= GM_STACK_MAX) {
        fprintf(stderr, "[mode] Stapel voll -- Modus %d nicht gesetzt\n", mode);
        return 0;
    }
    int h = s_gm_next++;
    if (s_gm_next <= 0) s_gm_next = 1;
    s_gm_stack[s_gm_depth].handle = h;
    s_gm_stack[s_gm_depth].mode   = mode;
    s_gm_stack[s_gm_depth].prev   = game_mode_get();
    s_gm_stack[s_gm_depth].hook   = s_hook_flags;
    s_gm_depth++;
    game_mode_set(mode);
    return h;
}

/* (1908) FUN_8c073eba(flags, hook, 0): mode 0x16 with the caller's own flags --
 * 0x200 bank puzzle, 0x203 end credits, 0x205 locks and chemicals, 0x207
 * L.E.I.L.A.'s help.  The port gave all of them 0x205.
 * HH_HOOK_FLAGS_OLD=1 = alt. */
int game_mode_push_hook(unsigned flags)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HOOK_FLAGS_OLD"); old = e && e[0] == '1'; }
    unsigned before = s_hook_flags;
    s_hook_flags = old ? 0x205 : flags;
    int h = game_mode_push(0x16);
    if (h) s_gm_stack[s_gm_depth - 1].hook = before;
    else   s_hook_flags = before;
    return h;
}

void game_mode_pop(int handle)
{
    int i;
    for (i = 0; i < s_gm_depth; i++)
        if (s_gm_stack[i].handle == handle) break;
    if (i >= s_gm_depth) return;
    if (i == s_gm_depth - 1) {
        s_hook_flags = s_gm_stack[i].hook;
        if (game_mode_get() == s_gm_stack[i].mode) game_mode_set(s_gm_stack[i].prev);
    } else {
        s_gm_stack[i + 1].prev = s_gm_stack[i].prev;
        s_gm_stack[i + 1].hook = s_gm_stack[i].hook;
    }
    for (; i < s_gm_depth - 1; i++) s_gm_stack[i] = s_gm_stack[i + 1];
    s_gm_depth--;
}

/* (1897) No mode outlives its level: on the DC these are nested loops, so none
 * can be open when the level changes.  What is left here is a forgotten one. */
int game_mode_stack_clear(void)
{
    int n = 0;
    while (s_gm_depth > 0) {
        fprintf(stderr, "[mode] Modus %d ueberlebte sein Level -- abgebaut\n", s_gm_stack[s_gm_depth - 1].mode);
        game_mode_pop(s_gm_stack[s_gm_depth - 1].handle); n++;
    }
    return n;
}

unsigned game_mode_tick_flags(int mode)
{
    if (mode < 0 || mode >= 32) return 0xffff;   /* an unknown mode gates nothing */
    return mode == 0x16 ? s_hook_flags : k_flags[mode];
}

/* (841) FUN_8c04ddb4, the per-frame 2D pass: the world HUD -- indicators
 * FUN_8c081af6, radar FUN_8c0b2758, bike gear FUN_8c030038, gauges
 * FUN_8c07e598/FUN_8c07d2c2, FUN_8c049420, the gadget wheel FUN_8c0ae260,
 * the start gate FUN_8c0c9930 -- runs only while the mode's flags carry
 * 0x40 AND the letterbox DAT_8c14a230 is down.  The pause menu (mode 2 =
 * 0x0280), the main and VR menus (1, 3) and the cutscene 0x17 have no 0x40.
 * Indicators alone also run in mode 10 (the modal box) through the branch
 * just before.  HH_WORLD_HUD_ALWAYS=1 is the control arm. */
static int world_hud_off_arm(void)
{
    static int a = -1;
    if (a < 0) a = getenv("HH_WORLD_HUD_ALWAYS") ? 1 : 0;
    return a;
}

int game_mode_world_hud(void)
{
    if (world_hud_off_arm()) return 1;
    return (game_mode_tick_flags(game_mode_get()) & 0x40) && !letterbox_on();
}

int game_mode_indicators(void)
{
    return game_mode_indicator_passes() > 0;
}

/* (842) FUN_8c081af6 (the indicators AND the use prompts, two loops in one
 * function, neither guarded) is called TWICE by FUN_8c04ddb4 in ordinary
 * play: once at 0x8c04de04 when (flags & 0x40) || mode == 10, and again at
 * 0x8c04de20 inside the world-HUD block (flags & 0x40, no letterbox), with
 * only FUN_8c0b6b34 between.  Every life/fade counter therefore moves 2 per
 * DC frame there, 1 in mode 10 or under the letterbox. */
int game_mode_indicator_passes(void)
{
    if (world_hud_off_arm()) return 2;
    int m = game_mode_get();
    int hud = (game_mode_tick_flags(m) & 0x40) != 0;
    /* (1909) L.E.I.L.A.'s hook draws them itself, FUN_8c081af6 at its end */
    if (m == 0x16 && s_hook_flags == 0x207) return 1;
    return ((hud || m == 10) ? 1 : 0) + ((hud && !letterbox_on()) ? 1 : 0);
}

/* (809) The object tick's hero branch (0x8c0f1dfc..0x8c0f1e42) asks
 * FUN_8c073980 four times and skips the hero tick FUN_8c103168 in modes
 * 0, 18, 23 (0x17, the cutscene, (808)) and 29: no move, no fire, no
 * weapon, no armour decay.  HH_HERO_GATE_TRACE=1 prints each change,
 * HH_HERO_GATE_OFF=1 is the control arm. */
int game_mode_runs_hero(int mode)
{
    int on = !(mode == 0 || mode == 18 || mode == 23 || mode == 29);
    static int last = -1;
    static int tr = -1;
    static int off = -1;   /* HH_HERO_GATE_OFF=1: the control arm, gate nothing */
    if (tr < 0) tr = getenv("HH_HERO_GATE_TRACE") ? 1 : 0;
    if (off < 0) off = getenv("HH_HERO_GATE_OFF") ? 1 : 0;
    if (off) on = 1;
    if (tr && on != last)
        fprintf(stderr, "[hero_gate] Modus %d: Heldentick %s\n", mode, on ? "an" : "AUS");
    last = on;
    return on;
}

/* (2065) see game_mode.h */
static int pause_sim_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_PAUSE_SIM_OLD"); old = e && e[0] == '1'; }
    return old;
}
int game_mode_sim_runs(void)    { return pause_sim_old() || (game_mode_tick_flags(game_mode_get()) & GM_TICK_LEVEL) != 0; }
int game_mode_render_runs(void) { return pause_sim_old() || (game_mode_tick_flags(game_mode_get()) & GM_TICK_RENDER) != 0; }

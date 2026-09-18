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
 *   0x040  the HUD/gadget tick is SKIPPED (API[580]'s reading)
 *   0x080  the pause menu may open (pause_menu.c)
 *   0x200  FUN_8c04ef1c (the LISTENER's map zone, events 0xb/0xc) and
 *          FUN_8c0d5b9e (the sound-emitter table's per-frame step)
 *
 * The 32 words below are the table read out of 1ST_READ.BIN.  What made
 * it matter: the licence result screen is mode 0x1a = 0x0201, so the zone
 * pass stops the moment API[536](0) switches modes -- the "CLEARED" branch
 * of a per-frame event-9 handler runs once, not every frame. */
#include "game_mode.h"

static const unsigned short k_flags[32] = {
    0xffff, 0x021f, 0x0280, 0x0201, 0x0041, 0xffff, 0xffff, 0xffff,
    0x0241, 0x025f, 0x021f, 0x0259, 0x0000, 0x0000, 0x0a3f, 0x0247,
    0x025f, 0x0a67, 0x0827, 0x0247, 0x0000, 0x0241, 0x0000, 0x0827,
    0x020f, 0x020f, 0x0201, 0x0241, 0x0200, 0x0a1f, 0x0200, 0x0006,
};

unsigned game_mode_tick_flags(int mode)
{
    if (mode < 0 || mode >= 32) return 0xffff;   /* an unknown mode gates nothing */
    return k_flags[mode];
}

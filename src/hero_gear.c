/* hero_gear.c -- see hero_gear.h. */
#include "hero_gear.h"
#include "object.h"
#include "aob_loader.h"
#include "asb_level.h"

#include <stdio.h>
#include <stdlib.h>

static int s_shades;          /* ctx+0x424 */
static int s_goggles;         /* DAT_8c147b54 */
static int s_goggles_set;     /* _DAT_8c2444a8 */

static int trace(void)
{
    static int t = -1;
    if (t < 0) t = getenv("HH_GEAR_TRACE") ? 1 : 0;
    return t;
}

int hero_gear_shades(void)  { return s_shades; }
int hero_gear_goggles(void) { return s_goggles; }

void hero_gear_use_shades(void)
{
    s_shades = !s_shades;
    if (trace()) fprintf(stderr, "[gear] shades %s (item 90)\n", s_shades ? "on" : "off");
}

void hero_gear_use_goggles(void)
{
    s_goggles = 0;
    asb_dispatch_level_event(0x11, 0, 50);              /* FUN_8c0dc7e4(-4, 17, 0, 50) */
    if (trace()) fprintf(stderr, "[gear] goggles used: off, event 0x11 (0, 50) to every script\n");
}

void hero_gear_set_goggles(int on, int mode)
{
    s_goggles_set = on;
    if (mode != 2) s_goggles = on;
    if (trace()) fprintf(stderr, "[gear] API[552] goggles %d (mode %d) -> %d\n", on, mode, s_goggles);
}

void hero_gear_level_reset(void) { s_goggles = 0; }

void hero_gear_tick(struct GameObject *hero)
{
    if (!hero || !hero->aob_model) return;
    AOBModel *m = hero->aob_model;
    int n = aob_set_surface_visible_by_name(m, "All_Shades", s_shades);
    {   static int said = 0;   /* HH_GEAR_TRACE: does the model carry the surfaces? */
        if (trace() && !said) { said = 1;
            fprintf(stderr, "[gear] first tick: All_Shades -> %d surface(s) %s, goggles %d\n",
                    n, s_shades ? "shown" : "hidden", s_goggles); } }
    if (asb_get_active_character() != 0) return;       /* ctx+0x28: Jack only */
    aob_set_surface_visible_by_name(m, "Goggles", s_goggles);
    aob_set_surface_visible_by_name(m, "Goggles_Head", s_goggles);
    aob_set_surface_visible_by_name(m, "All_Head", !s_goggles);
}

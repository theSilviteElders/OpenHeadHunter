/* hero_gear.c -- see hero_gear.h. */
#include "hero_gear.h"
#include "dc_rng.h"
#include "object.h"
#include "kamui2.h"
#include "quick_select.h"
#include <stdlib.h>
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
int hero_gear_goggles_set(void) { return s_goggles_set; }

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

void hero_gear_level_reset(void)
{
    s_goggles = 0;
    dc_srand(DC_RNG_LEVEL_SEED);   /* (1212) FUN_8c094e6c also seeds the RNG: FUN_8c0b6c14(0x3039) */
}

void hero_gear_tick(struct GameObject *hero)
{
    hero_gear_selftest();
    {   /* (1137) what the goggles DO: the green, unlit picture (kamui2.h).
         * HH_NIGHT_VISION=0 = alt, =1 forces it on (a test). */
        static int nv = -2;
        if (nv == -2) { const char *e = getenv("HH_NIGHT_VISION"); nv = e ? atoi(e) : -1; }
        kmySetNightVision(nv == 0 ? 0 : (nv == 1 || s_goggles));
    }
    {   /* HH_GEAR_USE="<frame>:<item>,...": use an item through the same
         * callback table the quick select and the pause menu's ITEM page
         * call (50 goggles, 90 shades) -- a test; frames = hero ticks */
        static const char *e = (const char *)1; static long n = 0;
        if (e == (const char *)1) e = getenv("HH_GEAR_USE");
        n++;
        for (const char *c = e; c && *c; ) {
            long f = strtol(c, (char **)&c, 10), id = 0;
            if (*c == ':') id = strtol(c + 1, (char **)&c, 10);
            if (f == n && id > 0) {
                fprintf(stderr, "[gear] HH_GEAR_USE: Gegenstand %ld in Tick %ld\n", id, n);
                quick_select_use_item((int)id);
            }
            while (*c && *c != ',') c++;
            if (*c == ',') c++; else break;
        }
    }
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

/* (819) FUN_8c08a434 / FUN_8c08a948: the pause menu takes the goggles off
 * on opening (saving the flag in _DAT_8c2444a8, the same word API[552]
 * writes) and puts the saved value back on closing. */
void hero_gear_pause_open(void)  { s_goggles_set = s_goggles; s_goggles = 0; }
void hero_gear_pause_close(void) { s_goggles = s_goggles_set; }

/* HH_GEAR_TEST=1: the goggles' flag through API[552] and the pause menu,
 * values printed (feedback_selftest_print_values) */
void hero_gear_selftest(void)
{
    static int done = 0;
    if (done || !getenv("HH_GEAR_TEST")) return;
    done = 1;
    int g0 = s_goggles, s0 = s_goggles_set;
    hero_gear_set_goggles(1, 5);  int a = s_goggles;
    hero_gear_pause_open();       int b = s_goggles, bs = s_goggles_set;
    hero_gear_pause_close();      int c = s_goggles;
    hero_gear_pause_open();
    hero_gear_set_goggles(0, 2);  int d = s_goggles;          /* a script in mode 2 */
    hero_gear_pause_close();      int e = s_goggles;
    fprintf(stderr, "[gear-test] API[552](1): %d; Menue auf: %d (gesichert %d); zu: %d; "
                    "auf + API[552](0) in Modus 2: %d; zu: %d -- %s\n", a, b, bs, c, d, e,
            (a == 1 && b == 0 && bs == 1 && c == 1 && d == 0 && e == 0) ? "ok" : "FALSCH");
    s_goggles = g0; s_goggles_set = s0;
}

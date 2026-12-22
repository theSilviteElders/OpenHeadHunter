/* rumble.c -- see rumble.h.  ROM, todo.md (1164):
 *
 *   FUN_8c1154c0(p, d)   if (enabled && (|p| > |pending| || expired))
 *                          pending = base + p; expiry = d*15>>1; dur = d
 *   FUN_8c115414         per frame: pending -> FUN_8c1153a8 =
 *                          _pdVibMxSetStopTime(port, d) + _pdVibMxStart
 *                          {unit 1, flag 1, power, freq 0x14, inc 0};
 *                          expired -> _pdVibMxStart(base) (base 0x8c152504
 *                          has no writer: 0)
 *   enabled              DAT_8c15250c, FUN_8c115560/574, the VIBRATION row
 *
 * SDL_GameControllerRumble carries its own duration, so the per-frame tick
 * is not needed: a request starts the motor for d*250 ms at |p|/7. */
#include "rumble.h"
#include "config.h"
#include "game_mode.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>

static int g_enabled = -1;      /* -1 = take opt_vibration on first use */
static int g_power;             /* |power| of the running request */
static Uint32 g_until;          /* SDL ticks when it expires */

void rumble_set_enabled(int on) { g_enabled = on ? 1 : 0; if (!on) g_power = 0; }
int  rumble_enabled(void)
{
    if (g_enabled < 0) g_enabled = g_config.opt_vibration ? 1 : 0;
    return g_enabled;
}

static SDL_GameController *first_pad(void)
{
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!SDL_IsGameController(i)) continue;
        SDL_GameController *c = SDL_GameControllerFromInstanceID(SDL_JoystickGetDeviceInstanceID(i));
        if (c) return c;        /* only pads the game itself has opened */
    }
    return NULL;
}

/* (1802) FUN_8c115584 = FUN_8c115104(0) != -1: a Jump Pack on port 0.
 * The port's equivalent: the first opened pad can rumble.  HH_RUMBLE_PRESENT
 * =0/1 forces the answer (a test aid). */
int rumble_present(void)
{
    const char *e = getenv("HH_RUMBLE_PRESENT");
    if (e && (e[0] == '0' || e[0] == '1')) return e[0] == '1';
    SDL_GameController *c = first_pad();
    return c && SDL_GameControllerHasRumble(c);
}

void rumble_request(int power, int duration)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_RUMBLE_TRACE") ? 1 : 0;
    if (!rumble_enabled() || duration <= 0) return;
    /* (1686) Ohne Levelsimulation (Pausenmenue, Ergebnisbild, VR-Menue)
     * ruft das ROM FUN_8c1154c0 nicht -- alle Rufer sitzen im Takt
     * FUN_8c04d830.  Hier als Sperre, damit kein Weg vorbeigeht.
     * HH_RUMBLE_MENU_OLD=1 = alt. */
    {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_RUMBLE_MENU_OLD"); old = (e && e[0] == '1'); }
        if (!old && !(game_mode_tick_flags(game_mode_get()) & GM_TICK_LEVEL)) {
            if (tr) fprintf(stderr, "[rumble] verworfen: Modus %d ohne Levelsimulation (Anfrage %d)\n",
                            game_mode_get(), power);
            return;
        }
    }
    int a = abs(power);
    if (a > 7) a = 7;                                   /* the pack's range */
    Uint32 now = SDL_GetTicks();
    int expired = (int)(now - g_until) >= 0;
    if (!(a > g_power || expired)) return;
    g_power = a;
    Uint32 ms = (Uint32)duration * 250u;
    g_until = now + ms;
    Uint16 lvl = (Uint16)(a * 0xffff / 7);
    SDL_GameController *c = first_pad();
    int ok = c ? SDL_GameControllerRumble(c, lvl, lvl, ms) : -1;
    if (tr) fprintf(stderr, "[rumble] Staerke %d (Anfrage %d), %u ms, Modus %d, Pad %s%s\n",
                    a, power, ms, game_mode_get(), c ? "ja" : "nein", c ? (ok == 0 ? "" : " (ohne Motor)") : "");
}

/* (1686) Laufendes Ruetteln sofort beenden (Pausenmenue auf). */
void rumble_stop(void)
{
    SDL_GameController *c = first_pad();
    g_power = 0; g_until = SDL_GetTicks();
    if (c) SDL_GameControllerRumble(c, 0, 0, 0);
}

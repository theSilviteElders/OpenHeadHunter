/* idle_dimmer.c -- (1351) FUN_8c0ce2f8, read raw; called every frame from
 * the main loop FUN_8c04efe0.
 *
 *   DAT_8c151d34 = the last input, in whole seconds (DAT_8c147b30): every
 *     FUN_8c08d890 read that returns a non-zero value stamps it.
 *   while dimmed (DAT_8c151d38): the sound mode 0x8c2ce854 is kept at 5
 *     (the old one saved once in _DAT_8c295ea8) -- every emitter below
 *     layer 5 holds, the menu's too.
 *   DAT_8c147b30 - DAT_8c151d34 < 301:
 *     if dimmed: undim, FUN_8c070114(0x90000000, 0, 0) (the fade back at
 *     once), sound mode back to the saved one.
 *   else, not dimmed: dim, FUN_8c070114(0x90000000, 1, 0x14) -- 20 frames
 *     towards alpha 0x90.
 * So after five minutes without a key the picture darkens to 56 % and the
 * game falls silent; any input lifts both.  HH_IDLE_DIMMER=0 = none;
 * HH_IDLE_SECONDS=<n> shortens the wait for a measurement. */
#include "idle_dimmer.h"
#include "kamui2.h"
#include "positional_audio.h"
#include "screen_fade.h"
#include "video_mode.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

static int g_dimmed;
static int g_saved_mode;   /* _DAT_8c295ea8 */
static int g_last = -1;

static int any_input(void)
{
    for (int k = 0; k < SDL_NUM_SCANCODES; k++) if (g_input.keys[k]) return 1;
    if (g_input.gp_buttons) return 1;
    if (fabsf(g_input.gp_left_x) > 0.0f || fabsf(g_input.gp_left_y) > 0.0f) return 1;
    if (g_input.gp_trigger_r >= 0.1f) return 1;
    /* PC stand-in: the mouse drives the camera here, the DC had none */
    if (g_input.mouse_dx || g_input.mouse_dy || g_input.mouse_buttons || g_input.mouse_wheel) return 1;
    { const char *e = getenv("HH_IDLE_WAKE_AT");      /* probe: an input on that frame */
      if (e && atol(e) == (long)kmyGetFrameCount()) return 1; }
    return 0;
}

void idle_dimmer_tick(void)
{
    static int on = -1, limit = 301;
    if (on < 0) {
        const char *e = getenv("HH_IDLE_DIMMER"); on = !(e && e[0] == '0');
        e = getenv("HH_IDLE_SECONDS"); if (e && atoi(e) > 0) limit = atoi(e);
    }
    if (!on) return;
    /* 0x8c0ce300..: while dimmed, EVERY frame -- a mode another system set
     * in the meantime (the pause menu's 4, its close's 0) is taken as the
     * one to come back to, and 5 is put back. */
    if (g_dimmed && pos_audio_get_mode() != 5) {
        g_saved_mode = pos_audio_get_mode();
        pos_audio_set_mode(5);
    }
    int now = video_clock_seconds();
    if (g_last < 0 || any_input()) g_last = now;
    if (now - g_last < limit) {
        if (g_dimmed) {
            g_dimmed = 0;
            screen_fade_start(0x90000000u, 0, 0);
            pos_audio_set_mode(g_saved_mode);
            fprintf(stderr, "[idle] Eingabe -- hell, Klang zurueck\n");
        }
    } else if (!g_dimmed) {
        g_dimmed = 1;
        screen_fade_start(0x90000000u, 0x14, 1);
        if (pos_audio_get_mode() != 5) g_saved_mode = pos_audio_get_mode();
        pos_audio_set_mode(5);
        fprintf(stderr, "[idle] %d s ohne Eingabe -- abgedunkelt, still\n", now - g_last);
    }
}

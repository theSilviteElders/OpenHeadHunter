/* player_control.c -- see player_control.h. */

#include "player_control.h"
#include "kamui2.h"
#include <stdio.h>

static int           g_enabled = 1;
static unsigned long g_suppressed_frames = 0;

void player_control_set(int enabled)
{
    g_enabled = enabled ? 1 : 0;
    kmySetPlayerInputSuppressed(!g_enabled);
}

int player_control_enabled(void) { return g_enabled; }

unsigned long player_control_suppressed_frames(void) { return g_suppressed_frames; }

void player_control_tick(void)
{
    if (!g_enabled) g_suppressed_frames++;
}

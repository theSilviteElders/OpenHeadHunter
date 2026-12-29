/* hero_hand.c -- (1989) THE SHAPE OF JACK'S HANDS, FUN_8c0ffd4c (called once a
 * hero tick, 0x8c10657e).
 *
 * Jack's body surface (`Normal_Body`, `HalfAction_Body`, `Action_Body`,
 * `Wet_Body`; ctx+0x1a8) carries five morph targets over the 140 points of
 * his hands.  No .AMA drives them: the hero tick does.  Every tick all
 * weights lose 20, the chosen one gains 40, clamped to 0..100 -- a change
 * takes five ticks.  Which one:
 *   Angela (ctx+0x28, the active character)                 0
 *   a weapon in the hand (ctx+0x1ac != 0)                   4
 *   no weapon, ready (ctx+0xfc > 0.5) and off the wall      0
 *   otherwise                                               3
 * Angela's body has one target, and only number 0 is ever asked of her.
 * Raw ticks, hence video_step_rate().  HH_HERO_HAND_OLD=1 = alt (rest shape). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hero_hand.h"
#include "object.h"
#include "aob_loader.h"
#include "asb_level.h"
#include "hero_input.h"
#include "hero_wall.h"
#include "hero_weapon.h"
#include "video_mode.h"

void hero_hand_tick(struct GameObject *hero, float dt)
{
    static int old = -1, trace = 0, last = -1;
    static float w[AOB_MAX_MORPH_TARGETS], acc;
    static const AOBModel *seen;
    if (old < 0) {
        const char *e = getenv("HH_HERO_HAND_OLD");
        old = e && e[0] == '1';
        trace = getenv("HH_HERO_HAND_TRACE") != NULL;
    }
    AOBModel *m = hero ? hero->aob_model : NULL;
    if (old || !m || m->morph_target_count <= 0 || m->morph_delta_count <= 0) return;
    if (m != seen) { memset(w, 0, sizeof w); acc = 0.0f; last = -1; seen = m; }   /* 0x8c1013ea */

    int n = m->morph_target_count, ticks = 0;
    if (n > AOB_MAX_MORPH_TARGETS) n = AOB_MAX_MORPH_TARGETS;
    int shape = 3;
    if (asb_get_active_character() == 1) shape = 0;
    else if (hero_weapon_current() != 0) shape = 4;
    else if (hero_run_factor() > 0.5f && hero_wall_contact() == 0.0f) shape = 0;

    for (acc += dt * video_step_rate(); acc >= 1.0f; acc -= 1.0f) {
        ticks++;
        for (int k = 0; k < n; k++) {
            w[k] += k == shape ? 20.0f : -20.0f;             /* -20 for all, +40 for the one */
            if (w[k] < 0.0f) w[k] = 0.0f;
            if (w[k] > 100.0f) w[k] = 100.0f;
        }
    }
    if (ticks) aob_morph_apply(m, w, n);
    if (trace && shape != last)
        fprintf(stderr, "[hand] Form %d (Waffe %d, Zielfaktor %.2f, %d Formen), %d Punkte, %d Gelenkpunkte\n", shape,
                hero_weapon_current(), hero_run_factor(), n, m->morph_vert_count, m->morph_bp_count);
    last = shape;
}

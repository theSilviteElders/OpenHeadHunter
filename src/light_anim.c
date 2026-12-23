/* light_anim.c -- (1750) animated lights, see light_anim.h.
 *
 * FUN_8c05617c (0x8c05617c..0x8c056570) is the twin of the COLA evaluator
 * FUN_8c113f14 (asw_loader.c, (1357)) with one float instead of a colour row,
 * and with a channel table of its own (0x8c2353dc) that follows the COLA one:
 *
 *   bound, COLA channel on, own channel off -> own on, start = stamp of the
 *                                              COLA channel, end = start + P
 *   bound and own channel off               -> nothing
 *   end set and past                        -> bound = 1, own channel off
 *   no loop and t > P (ping-pong: 2P)       -> nothing, it keeps its value
 *   rem = t mod P (2P), 0 -> P
 *   forwards:   blend first (key k-1 -> k), then hold k
 *   ping-pong, rem >= P: backwards from n-1, hold first, then blend to k-1
 *
 * Note `end = start + P`, not 2P: a bound ping-pong light climbs once and
 * stays up.  It comes down by FUN_8c056610 or is put on key 0 by
 * FUN_8c056080 -- which ignores its channel argument and sets every light
 * that has a track; looping ones overwrite that in the same picture. */
#include "light_anim.h"
#include "asw_loader.h"
#include "aob_loader.h"
#include "asb_level.h"
#include "kamui2.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHANNELS 100
static uint8_t s_chan[CHANNELS];           /* 0x8c2353dc */

int      asb_trigger_is_active(int id);          /* 0x8c2e31cc */
uint32_t asb_trigger_activated_frame(int id);    /* 0x8c2e335c */

static int anim_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_LIGHT_ANIM"); on = !(e && e[0] == '0'); }
    return on;
}

static int chan_get(int c) { return c >= 0 && c < CHANNELS && s_chan[c]; }
static void chan_set(int c, int v) { if (c >= 0 && c < CHANNELS) s_chan[c] = (uint8_t)v; }

int light_anim_parse(LightAnim *a, const uint8_t *p, int avail)
{
    int32_t h[5];
    memset(a, 0, sizeof *a);
    if (avail < (int)sizeof h) return -1;
    memcpy(h, p, sizeof h);
    int len = (int)sizeof h + h[4] * 12;
    if (h[4] < 0 || h[4] > LIGHT_ANIM_MAX || avail < len) return -1;
    a->loop = h[0]; a->gated = h[1]; a->channel = h[2]; a->pp = h[3]; a->n = h[4];
    for (int i = 0; i < a->n; i++) {
        int32_t k[3];
        memcpy(k, p + sizeof h + i * 12, sizeof k);
        a->level[i] = (float)k[0] / 100.0f;      /* 0x8c0ba1c8 */
        a->trans[i] = k[1];
        a->dwell[i] = k[2];
    }
    return len;
}

void light_anim_arm(LightAnim *a, int32_t now)
{
    a->armed = 1;
    a->start = now;
    a->end = 0;
    a->cur = -1;
    if (!a->gated) chan_set(a->channel, 1);
    if (a->pp) a->trans[0] = 0;
    a->period = 0;
    for (int i = 0; i < a->n; i++) a->period += a->trans[i] + a->dwell[i];
}

void light_anim_eval(LightAnim *a, float *intensity, int32_t now)
{
    if (a->n <= 0) return;
    if (!a->armed) light_anim_arm(a, now);
    if (a->gated && asb_trigger_is_active(a->channel) && !chan_get(a->channel)) {
        chan_set(a->channel, 1);
        a->start = (int32_t)asb_trigger_activated_frame(a->channel);
        a->end = a->start + a->period;
    }
    if (a->gated && !chan_get(a->channel)) return;
    if (a->end && a->end < now) { a->gated = 1; chan_set(a->channel, 0); return; }

    int32_t t = now - a->start, P = a->period;
    if (!a->loop && t > (a->pp ? 2 * P : P)) return;
    if (P <= 0 || t < 0) return;

    int to, from = 0, hold = 0;
    float wto = 0.0f;
    int32_t rem = a->pp ? t % (2 * P) : t % P;
    if (rem == 0) rem = a->pp ? 2 * P : P;
    if (a->pp && rem >= P) {
        rem -= P;
        for (to = a->n - 1; to >= 0; to--) {
            if (a->dwell[to] >= rem) { hold = 1; break; }
            rem -= a->dwell[to];
            if (a->trans[to] >= rem) {
                wto = (float)(a->trans[to] - rem) / (float)a->trans[to];
                from = to - 1;
                break;
            }
            rem -= a->trans[to];
        }
        if (to < 0) { to = 0; hold = 1; }
    } else {
        for (to = 0; to < a->n; to++) {
            if (a->trans[to] >= rem) {
                wto = (float)rem / (float)a->trans[to];
                from = to - 1;
                if (from < 0 && !a->pp) from = a->n - 1;
                break;
            }
            rem -= a->trans[to];
            if (a->dwell[to] >= rem) { hold = 1; break; }
            rem -= a->dwell[to];
        }
        if (to >= a->n) { to = a->n - 1; hold = 1; }
    }
    if (hold && a->cur == to) return;
    if (!hold && a->trans[to] != 0 && from >= 0) {
        *intensity = wto * a->level[to] + (1.0f - wto) * a->level[from];
        return;
    }
    if (a->cur == to) return;
    a->cur = to;
    *intensity = a->level[to];
}

#define FLASHES 24
static struct { int on, owner, a, h, d; int32_t start; float peak, pos[3]; } s_flash[FLASHES];
#define FLASH_TAG(i) (-100 - (i))          /* owner in the static-light table */

static int flash_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MUZZLE_LIGHT"); on = !(e && e[0] == '0'); }
    return on;
}

void muzzle_light(int owner, const float pos[3], const float rgb[3],
                  float peak, int attack, int hold, int decay)
{
    if (!flash_on() || !pos) return;
    int at = -1;
    for (int i = 0; i < FLASHES; i++) {
        if (s_flash[i].on && s_flash[i].owner == owner) { at = i; break; }
        if (!s_flash[i].on && at < 0) at = i;
    }
    if (at < 0) return;
    s_flash[at].on = 1; s_flash[at].owner = owner;
    s_flash[at].a = attack; s_flash[at].h = hold; s_flash[at].d = decay > 0 ? decay : 1;
    s_flash[at].peak = peak;
    memcpy(s_flash[at].pos, pos, sizeof s_flash[at].pos);
    s_flash[at].start = (int32_t)aob_game_clock();
    if (!asb_static_light_point(FLASH_TAG(at), pos, rgb, attack ? 0.0f : peak)) s_flash[at].on = 0;
    else if (getenv("HH_LIGHT_ANIM_TRACE"))
        fprintf(stderr, "[blitz] Bild %u Objekt %d bei (%.0f, %.0f, %.0f): Farbe (%.2f, %.2f, %.2f), %d/%d/%d Takte\n",
                (unsigned)kmyGetFrameCount(), owner, pos[0], pos[1], pos[2], rgb[0], rgb[1], rgb[2], attack, hold, s_flash[at].d);
}

/* (1833) JackFireLight hangs on the weapon: while it fades it goes where the
 * muzzle goes.  HH_MUZZLE_LIGHT_STAY=1 = alt (left where the shot fell). */
int asb_object_muzzle(int slot, float pos[3]);
static int flash_follows(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MUZZLE_LIGHT_STAY"); on = !(e && e[0] == '1'); }
    return on;
}

static void flash_tick(int32_t now)
{
    for (int i = 0; i < FLASHES; i++) {
        if (!s_flash[i].on) continue;
        int t = now - s_flash[i].start, a = s_flash[i].a, h = s_flash[i].h, d = s_flash[i].d;
        float k = t < a ? (float)t / (float)a : t <= a + h ? 1.0f : 1.0f - (float)(t - a - h) / (float)d;
        if (t < 0 || k <= 0.0f) k = (t >= 0 && t < a) ? 0.0f : -1.0f;
        if (k < 0.0f) { asb_static_light_remove(FLASH_TAG(i)); s_flash[i].on = 0; continue; }
        for (int n = 0; n < asb_static_light_count(); n++)
            if (asb_static_light_owner(n) == FLASH_TAG(i)) {
                AobLight *l = asb_static_light_rec(n);
                float p[3], c[3], *q = s_flash[i].pos;
                l->intensity = k * s_flash[i].peak;
                if (flash_follows() && asb_object_muzzle(s_flash[i].owner, p)) {
                    if (getenv("HH_LIGHT_ANIM_TRACE"))
                        fprintf(stderr, "[blitz] Bild %u Objekt %d: Licht %.1f weiter\n", (unsigned)kmyGetFrameCount(), s_flash[i].owner,
                                sqrtf((p[0]-q[0])*(p[0]-q[0]) + (p[1]-q[1])*(p[1]-q[1]) + (p[2]-q[2])*(p[2]-q[2])));
                    memcpy(q, p, sizeof p);
                    memcpy(c, l->colour, sizeof c);
                    asb_static_light_point(FLASH_TAG(i), p, c, l->intensity);
                }
            }
    }
}

void light_anim_tick(void)
{
    flash_tick((int32_t)aob_game_clock());
    if (!anim_on()) return;
    int32_t now = (int32_t)aob_game_clock();
    for (int i = 0; i < g_asw_lights.count; i++)
        light_anim_eval(&g_asw_lights.lights[i].anim, &g_asw_lights.lights[i].intensity, now);
    for (int i = 0; i < asb_static_light_count(); i++) {
        AobLight *l = asb_static_light_rec(i);
        if (l) light_anim_eval(&l->anim, &l->intensity, now);
    }

    static int trace = -1;
    if (trace < 0) { const char *e = getenv("HH_LIGHT_ANIM_TRACE"); trace = e ? atoi(e) : 0; }
    static int32_t last = -1;
    if (trace <= 0 || now == last || now % trace) return;
    last = now;
    char buf[256]; int n = 0, len = 0;
    for (int i = 0; i < g_asw_lights.count; i++) {
        if (g_asw_lights.lights[i].anim.n <= 0) continue;
        if (n++ < 12) len += snprintf(buf + len, sizeof buf - (size_t)len, " %.2f", (double)g_asw_lights.lights[i].intensity);
    }
    int ns = 0;
    for (int i = 0; i < asb_static_light_count(); i++) {
        AobLight *l = asb_static_light_rec(i);
        if (!l || l->anim.n <= 0) continue;
        if (n + ns++ < 12) len += snprintf(buf + len, sizeof buf - (size_t)len, " *%.2f", (double)l->intensity);
    }
    if (n + ns) fprintf(stderr, "[lgan] Takt %d: %d Levellichter, %d Modelllichter:%s\n", (int)now, n, ns, buf);
}

void light_anim_set_key(int value)
{
    int k = value - 10;
    if (!anim_on() || k < 0 || k >= LIGHT_ANIM_MAX) return;
    for (int i = 0; i < g_asw_lights.count; i++)
        if (g_asw_lights.lights[i].anim.n > 0)
            g_asw_lights.lights[i].intensity = g_asw_lights.lights[i].anim.level[k];
}

void light_anim_channel_off(int channel) { chan_set(channel, 0); }

void light_anim_reverse(int channel)
{
    int32_t now = (int32_t)aob_game_clock();
    for (int i = 0; i < g_asw_lights.count; i++) {
        LightAnim *a = &g_asw_lights.lights[i].anim;
        if (a->n <= 0 || a->channel != channel || a->pp != 1) continue;
        int32_t t = now - a->start;
        if (t >= a->period) continue;
        a->start = now - 2 * a->period + t;
        a->end = now + t;
    }
}

void light_anim_reset(void)
{
    memset(s_chan, 0, sizeof s_chan);
    for (int i = 0; i < FLASHES; i++) if (s_flash[i].on) asb_static_light_remove(FLASH_TAG(i));
    memset(s_flash, 0, sizeof s_flash);
}

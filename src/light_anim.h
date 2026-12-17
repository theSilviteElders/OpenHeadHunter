#ifndef HH_LIGHT_ANIM_H
#define HH_LIGHT_ANIM_H

#include <stdint.h>

/* light_anim.c -- (1750) the LGAN track of a light (record +0x74, 232 bytes):
 * brightness over time.  FUN_8c05617c plays it, called for every light the
 * gather FUN_8c0c7216 looks at; FUN_8c056574 arms it when it is loaded.
 * File: five words (loop, bound to a channel, channel, ping-pong, n <= 16),
 * then n times (brightness * 100, blend ticks, hold ticks). */
#define LIGHT_ANIM_MAX 16

typedef struct {
    int32_t n;                         /* +0x0c, 0 = the light has no track */
    int32_t loop;                      /* +0x00 */
    int32_t channel;                   /* +0x04, slot of API[423]/[425] */
    int32_t pp;                        /* +0x08 */
    float   level[LIGHT_ANIM_MAX];     /* +0x10 */
    int32_t trans[LIGHT_ANIM_MAX];     /* +0x50 */
    int32_t dwell[LIGHT_ANIM_MAX];     /* +0x90 */
    int32_t gated;                     /* +0xd0: waits for its channel */
    int32_t start, period, end;        /* +0xd4, +0xd8, +0xdc */
    int32_t cur;                       /* +0xe4, the key it stands on */
    int32_t armed;                     /* port: FUN_8c056574 has run */
} LightAnim;

/* Read the block behind the tag; returns its size in bytes, -1 if broken. */
int  light_anim_parse(LightAnim *a, const uint8_t *p, int avail);
void light_anim_arm(LightAnim *a, int32_t now);                       /* FUN_8c056574 */
void light_anim_eval(LightAnim *a, float *intensity, int32_t now);    /* FUN_8c05617c */

void light_anim_tick(void);                /* once per picture: all lights */
void light_anim_set_key(int value);        /* FUN_8c056080(id, value): key value - 10, EVERY light */
void light_anim_channel_off(int channel);  /* FUN_8c05606c */
void light_anim_reverse(int channel);      /* FUN_8c056610: run back the way it came */
/* (1751) the flash light every shooter carries (Jack\JackFireLight, made in
 * FUN_8c0fa8ac / FUN_8c0ffea0 at the muzzle, intensity 0).  A shot sets it:
 * FUN_8c0fa92c(ai, rgb, peak, attack, hold, decay, slot), FUN_8c0ffeec for the
 * hero; FUN_8c0faa0c / FUN_8c0fff5c run it down, in game pictures. */
void muzzle_light(int owner, const float pos[3], const float rgb[3],
                  float peak, int attack, int hold, int decay);

void light_anim_reset(void);               /* level change */

#endif

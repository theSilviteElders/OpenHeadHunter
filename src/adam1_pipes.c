/* (1726) Adam1 and the gas pipes.  See adam1_pipes.h. */
#include "adam1_pipes.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "adam2_weapons.h"
#include "dc_rng.h"
#include "hud_gauge.h"
#include "object.h"
#include "player_hp.h"
#include "positional_audio.h"
#include "ui_text.h"
#include "video_mode.h"

unsigned int kmyGetFrameCount(void);
int   asb_enemy_index_of_handle(int handle);
int   asb_enemy_object_handle(int idx);
float asb_enemy_hp_get(int idx);
void  asb_enemy_hp_set(int idx, float hp);
float asb_enemy_hp_max(int idx);
void  asb_enemy_post(int idx, uint32_t bits);
void  asb_enemy_hit_count_clear(int idx);
int   asb_ai_ticks(void);
void  asb_emitter_start_first(int handle);
int   asb_emitter_first_state(int handle);
void  asb_target_set_enabled(int owner, int on);
void  asb_trigger_activate(int id);
void  asb_event_to_level_script(uint32_t event, uint32_t arg0, uint32_t arg1);

static struct {
    int on, armed, handle, enemy, pipe[4];
    int zone, in_gas, near_;             /* 0x8c189ce8, d04, c6c */
    int timer, shots, primary, hint;     /* ce0, cd8, cdc, d0c */
    float urge;                          /* d08 */
    int voice[4], traced;
} P = { .enemy = -1, .zone = -1, .near_ = -1, .urge = 1.0f, .voice = { -1, -1, -1, -1 } };

static GameObject *obj_of(int handle)
{
    ObjectManager *mgr = objman_get_global();
    return (mgr && handle >= 0 && handle < mgr->count) ? mgr->slots[handle] : NULL;
}

void a1p_reset(void)
{
    memset(&P, 0, sizeof P);
    P.enemy = P.zone = P.near_ = -1;
    P.urge = 1.0f;
    for (int i = 0; i < 4; i++) P.voice[i] = P.pipe[i] = -1;
}

void a1p_voice(int slot, int n, const float at[3])
{
    static const char *const k[16] = { "Adam1", "Adam2", "Adam3", "Adam4", "Adam5", "Adam6", "Adam7", "Adam8",
                                       "Adam9", "Adam10", "Adam11", "Adam12", NULL, NULL, "Adam15", "Adam16" };
    char name[48];
    if (slot < 0 || slot > 3 || n < 0 || n > 15 || !k[n]) return;
    if (P.voice[slot] >= 0 && pos_audio_emitter_playing(P.voice[slot])) return;
    snprintf(name, sizeof name, "Enemies\\Adam\\%s", k[n]);
    P.voice[slot] = pos_audio_emitter_start(name, at[0], at[1], at[2], 100000.0f, 100000.0f, 1.0f, 0, 1);
}

static void gas_voice(void)
{
    GameObject *o = obj_of(asb_enemy_object_handle(P.enemy));
    if (o) a1p_voice(1, dc_rand_range(0, 1) == 1 ? 1 : 4, o->pos);
}

static void find_pipes(void)
{
    ObjectManager *mgr = objman_get_global();
    for (int k = 0; k < 4; k++) {
        char want[16];
        snprintf(want, sizeof want, "GasPipe_%d", 100 + k);
        P.pipe[k] = -1;
        for (int i = 0; mgr && i < mgr->count; i++) {
            GameObject *o = mgr->slots[i];
            const char *b = o ? strrchr(o->name, '\\') : NULL;
            if (o && strncasecmp(b ? b + 1 : o->name, want, strlen(want)) == 0) { P.pipe[k] = i; break; }
        }
    }
}

int a1p_call(int mode, int arg, const char *sound)
{
    if (!ad2_on()) return 0;
    if (mode == 0) {
        a1p_reset();
        P.handle = arg;
        P.enemy = asb_enemy_index_of_handle(arg);
        P.on = P.enemy >= 0;
        P.timer = 6;
        find_pipes();
        if (P.on) {
            float m = asb_enemy_hp_max(P.enemy);
            asb_enemy_hp_set(P.enemy, m);
            hud_gauge_set_value(m, m, 0);
        }
        fprintf(stderr, "[adam1] Kampf: Gegner %d, Rohre %d %d %d %d\n", P.enemy, P.pipe[0], P.pipe[1], P.pipe[2], P.pipe[3]);
        return 0;
    }
    if (mode == 1) {
        if (!P.armed) fprintf(stderr, "[adam1] beide Ventile offen: die Rohre fuehren Gas\n");
        P.armed = 1;
        asb_trigger_activate(0x14);
        return 1;
    }
    if (mode == 2) {
        int k = 0;
        while (k < 4 && P.pipe[k] != arg) k++;
        if (!P.armed || k == 4 || arg < 0 || asb_emitter_first_state(arg) != 0) return 0;
        asb_emitter_start_first(arg);
        fprintf(stderr, "[adam1] Rohr %d stroemt (Adam in Zone %d)\n", k, P.zone);
        GameObject *o = obj_of(arg);
        if (o && sound && sound[0]) {
            int h = pos_audio_emitter_start(sound, o->pos[0], o->pos[1], o->pos[2], 300.0f, 1200.0f, 1.0f, 1, 1);
            if (h >= 0) pos_audio_volume_ramp(h, 0.0f, 70, 1);
        }
        if (!P.hint && P.zone == -1) {
            P.hint = 1;
            ui_text_show_message_box("Font_Big", "I must slow him down near the pipes");
        }
        return 0;
    }
    if (mode == 3 && arg >= 0 && arg < 4) {
        if (asb_emitter_first_state(P.pipe[arg]) != 2) P.zone = arg;
        else if (P.urge < 2.0f) {
            if (P.zone == -1) {
                asb_enemy_post(P.enemy, 0x400u);
                gas_voice();
            } else P.in_gas = 1;
        }
        return 0;
    }
    if (mode == 4) { P.in_gas = 0; P.zone = -1; }
    if (mode == 5) P.on = 0;
    return 0;
}

void a1p_tick(void)
{
    GameObject *o = P.on ? obj_of(asb_enemy_object_handle(P.enemy)) : NULL;
    if (!o || !(player_hp_get() > 0.0f)) return;          /* ctx+0x9c */
    asb_enemy_hit_count_clear(P.enemy);
    {   /* HH_A1P_GAS=<frame>: PROBE, not ROM -- valves open from that frame on
         * and the pipe whose zone he stands in is "shot" whenever it is idle */
        static int gf = -2;
        if (gf == -2) { const char *v = getenv("HH_A1P_GAS"); gf = v ? atoi(v) : -1; }
        if (gf >= 0 && (int)kmyGetFrameCount() >= gf && P.zone >= 0) {
            if (!P.armed) a1p_call(1, 0, NULL);
            a1p_call(2, P.pipe[P.zone], NULL);
        }
    }
    for (int t = asb_ai_ticks(); t > 0; t--) {
        if (--P.timer < 0) {
            P.timer = 6;
            if (--P.shots < 0) P.shots = 0;
            int best = 0; float bd = 1e30f;
            for (int k = 0; k < 4; k++) {
                GameObject *q = obj_of(P.pipe[k]);
                if (!q) continue;
                float d = hypotf(q->pos[0] - o->pos[0], q->pos[2] - o->pos[2]);
                if (d < bd) { bd = d; best = k; }
            }
            if (best != P.near_) {
                asb_target_set_enabled(P.pipe[best], 1);
                if (P.near_ >= 0) asb_target_set_enabled(P.pipe[P.near_], 0);
                P.near_ = best;
            }
        }
        if (P.zone < 0 || asb_emitter_first_state(P.pipe[P.zone]) == 0) continue;
        float hp = asb_enemy_hp_get(P.enemy);
        if (!(hp > 0.0f)) continue;
        hp -= P.in_gas ? 10.0f : 20.0f;
        gas_voice();
        if (hp < 0.0f) hp = 0.0f;
        if (hp == 0.0f) asb_enemy_post(P.enemy, 0x8u);
        asb_enemy_hp_set(P.enemy, hp);
        hud_gauge_set_value(hp, asb_enemy_hp_max(P.enemy), 0);
        if (P.traced++ % 30 == 0) fprintf(stderr, "[adam1] im Gas von Rohr %d: %.0f HP\n", P.zone, hp);
    }
}

void a1p_shot_at(void)
{
    if (!P.primary || ++P.shots <= (video_tick_rate() == 25 ? 1 : 3)) return;
    P.shots = 0;
    asb_enemy_post(P.enemy, 0x80u);
    GameObject *o = obj_of(asb_enemy_object_handle(P.enemy));
    if (o) a1p_voice(0, 15, o->pos);
}

void  a1p_primary(int on) { P.primary = on; }
int   a1p_in_gas(void)    { return P.in_gas; }

float a1p_urge(float want)
{
    if (want < 0.0f) P.urge = 1.0f;
    else if (want > 0.0f) {
        if (P.urge > want) P.urge -= 0.25f;
        if (want > P.urge) P.urge = want;
    }
    return P.urge;
}

void a1p_wounded(void) { P.primary = 0; }

void a1p_dead(void)
{
    if (!P.on) return;
    P.on = 0;
    fprintf(stderr, "[adam1] tot: Ereignis 0x1e an das Levelskript\n");
    asb_event_to_level_script(0x1e, (uint32_t)P.handle, 0);
}

/* hero_hit.c -- (722) Jack's reaction to a hit.  See hero_hit.h. */
#include "video_mode.h"
#include "root_motion.h"
#include "hero_mine.h"
#include "hero_action.h"
#include "hero_grenade.h"
#include "rumble.h"
#include "dc_rng.h"   /* (1211) */
#include "player_hp.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "positional_audio.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "hero_hit.h"
#include "game_mode.h"
#include "hero_roll.h"
#include "hero_crouch.h"
#include "hero_aim_pose.h"
#include "object.h"
#include "aoa_loader.h"

/* 0x8c10ea08: above this running total a light hit becomes a heavy one */
#define HEAVY_AFTER   25.0f

#include "ahf_manager.h"

/* (1022) the light reaction, a pose sequence: the 32-byte records at
 * 0x8c1523cc { frames, t1, t2, t3, p1, p2, p3, behind-record } and the
 * second pose table's slots 10..21 (0x8c112036..: HitFront1_1..3_3,
 * HitBack1..3).  The sequencer 0x8c10f900..0x8c10fc14, once a hero tick. */
static const int k_seq[4][7] = {
    { 7, 0, 2, 4, 10, 11, 12 }, { 7, 0, 3, 5, 13, 14, 15 },
    { 7, 0, 1, 4, 16, 17, 18 }, { 7, 0, 3, 5, 19, 20, 21 },
};
static const char *k_pose[22] = {
    [10] = "HITFRONT1_1", [11] = "HITFRONT1_2", [12] = "HITFRONT1_3",
    [13] = "HITFRONT2_1", [14] = "HITFRONT2_2", [15] = "HITFRONT2_3",
    [16] = "HITFRONT3_1", [17] = "HITFRONT3_2", [18] = "HITFRONT3_3",
    [19] = "HITBACK1",    [20] = "HITBACK2",    [21] = "HITBACK3",
};
static int   s_seq_on;            /* ctx+0x2d4 */
static int   s_seq_rec;           /* ctx+0x2dc */
static int   s_seq_n;             /* ctx+0x2e8 */
static float s_seq_env;           /* ctx+0x2e4 */
static int   s_pose_a, s_pose_b;  /* ctx+0x2f0, ctx+0x2f4 */
static float s_pose_w;            /* ctx+0x2ec */
static float s_seq_acc;

/* (1736) The cry, the tail of FUN_8c10e8b6 (0x8c10eda4..0x8c10edfa): a coin
 * flip (FUN_8c0b6cc4(0,1) == 0), or kind 2/3 always, and the lock
 * G_8c152468 < clock: one of the five of bank 0x8c240104 -- Hero\JackHit1..5
 * or AngelaHit1..5 -- at ctx+0x50, gain 1, reach 1000; then the lock is
 * clock + trunc(0.5 + 30 * 1.0).  HH_HERO_CRY=0 = alt. */
static float s_cry_lock;           /* ticks */
static int s_replay;
static void hero_cry(const struct GameObject *pl, int kind)
{
    if (s_replay) return;              /* (2075) cried when he was hit */
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_CRY"); on = !(e && e[0] == '0'); }
    if (!on) return;
    int coin = dc_rand_range(0, 1) == 0;
    if (!(coin || kind == 2 || kind == 3) || s_cry_lock > 0.0f) return;
    char nm[32];
    snprintf(nm, sizeof nm, "Hero\\%sHit%d", asb_get_active_character() == 1 ? "Angela" : "Jack", 1 + dc_rand_range(0, 4));
    int h = pos_audio_emitter_start(nm, pl->pos[0], pl->pos[1], pl->pos[2], 0.0f, 1000.0f, 1.0f, 0, 1);
    s_cry_lock = 31.0f;            /* strictly past clock + 30 */
    if (getenv("HH_HERO_HIT_TRACE")) fprintf(stderr, "[hero_hit] Schmerzlaut %s -> %s\n", nm, h >= 0 ? "spielt" : "nicht im Archiv");
}

static int light_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_FLINCH"); on = !(e && e[0] == '0'); }
    return on;
}

static int find_clip(const struct GameObject *pl, const char *name);

/* The DC preloads the mode-5 .AIA set with API[242] from the resident HERO
 * archive (FUN_8c111f9c -> FUN_8c0bdaac); this port has one archive open,
 * so it swaps HERO in once per set, like API[95] does, and appends the
 * poses to Jack under their upper-case names.  (1029) shared with the wall
 * poses.  Returns how many of them are on Jack afterwards. */
int hero_poses_from_hero(struct GameObject *pl, const char *const *names, int n)
{
    if (!pl || !pl->anim) return 0;
    int have = 0;
    for (int i = 0; i < n; i++) if (find_clip(pl, names[i]) >= 0) have++;
    if (have == n) return n;
    int swapped = game_ahf_swap_to("HERO");
    for (int i = 0; i < n; i++) {
        if (find_clip(pl, names[i]) >= 0) continue;
        char want[64];
        snprintf(want, sizeof want, "%s\\%s.AIA", asb_get_active_character() == 1 ? "ANGELA" : "JACK", names[i]);   /* (1736) API[242] */
        int wl = (int)strlen(want), ne = game_ahf_entry_count();
        for (int e = 0; e < ne; e++) {
            const char *pth = game_ahf_entry_path(e);
            int pl_ = pth ? (int)strlen(pth) : 0;
            if (pl_ >= wl && strcasecmp(pth + pl_ - wl, want) == 0) {
                int before = pl->anim->clip_count;
                obj_append_anim_clip(pl, pth);
                if (pl->anim->clip_count > before) {
                    snprintf(pl->anim->clips[pl->anim->clip_count - 1].name, 64, "%s", names[i]);
                    have++;
                }
                break;
            }
        }
    }
    if (swapped) game_ahf_swap_restore();
    return have;
}

static void load_poses(struct GameObject *pl)
{
    /* (1736) no "once" flag: a level change builds a new figure without them */
    if (!pl || !pl->anim || find_clip(pl, k_pose[10]) >= 0) return;
    int got = hero_poses_from_hero(pl, &k_pose[10], 12);
    fprintf(stderr, "[hero_hit] Trefferposen aus HERO: %d von 12 geladen\n", got);
}

const char *hero_hit_pose_name(int slot) { return (slot >= 10 && slot <= 21) ? k_pose[slot] : NULL; }

int hero_hit_pose_state(int *a, int *b, float *w, float *env)
{
    *a = s_pose_a; *b = s_pose_b; *w = s_pose_w; *env = s_seq_env;
    return s_seq_env > 0.0f;
}

/* 0x8c10f900..0x8c10fc14 */
static void seq_step(void)
{
    const int *r = k_seq[s_seq_rec];
    if (s_seq_on && s_seq_n < r[0]) {
        int f = s_seq_n;
        if (f <= r[1])      { s_pose_w = r[1] ? (float)f / r[1] : 0.0f;                      s_pose_a = 0;    s_pose_b = r[4]; }
        else if (f <= r[2]) { s_pose_w = (r[2] - r[1]) ? (float)(f - r[1]) / (r[2] - r[1]) : 0.0f; s_pose_a = r[4]; s_pose_b = r[5]; }
        else if (f <= r[3]) { s_pose_w = (r[3] - r[2]) ? (float)(f - r[2]) / (r[3] - r[2]) : 0.0f; s_pose_a = r[5]; s_pose_b = r[6]; }
        else                { s_pose_w = (r[0] - r[3]) ? (float)(f - r[3]) / (r[0] - r[3]) : 0.0f; s_pose_a = r[6]; s_pose_b = 0; }
        s_seq_env += 0.3f * (1.0f - s_seq_env);
        s_seq_n++;
    } else {
        s_seq_env *= 0.5f;
        if (s_seq_env < 0.01f) s_seq_env = 0.0f;
        s_seq_on = 0;
    }
}

static RootMotionState s_rm;      /* (1675) siehe hit_root_on() */
static float s_turn_target;        /* (1677) ctx+0x2e0 */
static int   s_turn_on;
static float s_turn_acc;
static int s_rm_clip = -1;
static float g_total = 0.0f;
static int   g_prev_clip = -1;
static float g_left = 0.0f;
static int   g_trace = -1;

float hero_hit_total(void) { return g_total; }

static int s_wait_kind;
void hero_hit_reset(void)
{
    s_seq_on = 0; s_seq_env = 0.0f; s_seq_n = 0; s_seq_acc = 0.0f;
    g_total = 0.0f;
    g_prev_clip = -1;
    g_left = 0.0f;
    s_rm_clip = -1;
    s_wait_kind = -1;
}

static int find_clip(const struct GameObject *pl, const char *name)
{
    if (!pl->anim) return -1;
    for (int i = 0; i < pl->anim->clip_count; i++)
        if (strcasecmp(pl->anim->clips[i].name, name) == 0) return i;
    return -1;
}

/* (977) DAT_8c15211c, API[265]: FUN_8c10e8b6's very first test
 * (0x8c10e8ca) -- set, every hit is kind 2 (the heavy reaction). */
/* (1675) Zustand 12 (0x8c109294) spielt den schweren Trefferclip mit der
 * Abfolge der Rolle (Zustand 3, 0x8c107b94): FUN_8c07f258, dann
 * FUN_8c07eb2c(&S[0x4b4], &S[0x90] = Wurzelpuffer, Clip, Bild), Bild +1 je
 * Takt (FUN_8c100b8c).  Die POS2-Wurzelspur bewegt Jack also mit:
 * EXPLOSION_FRONT +283,5 nach hinten (101 Bilder), STUMBLE_BACKWARD +98.
 * Der Port spielte den Clip auf der Stelle.  X/Z; die Hoehe macht der Boden.
 * HH_HIT_ROOT_MOTION=0 = alt. */
static int hit_root_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HIT_ROOT_MOTION"); on = !(e && e[0] == '0'); }
    return on;
}

static int g_force_heavy;
void hero_hit_force_heavy(int on) { g_force_heavy = on; }

/* (1926) HH_HIT_OWNS_OLD=1 = alt: only the pace was held, so a stick pressed or
 * let go in the fall put RUN / STAND over it and he trod on the spot. */
int hero_hit_owns(const GameObject *pl)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HIT_OWNS_OLD"); old = e && e[0] == '1'; }
    return !old && g_left > 0.0f && pl && s_rm_clip >= 0 && pl->anim_clip == s_rm_clip;
}

int hero_hit_running(void) { return g_left > 0.0f && s_rm_clip >= 0; }
int hero_hit_lets_fall(const GameObject *pl)
{
    return !hero_hit_owns(pl) || pl->anim_time * 30.0f < 4.0f;     /* ctx+0x188: 0.0001 + 4 * 0.25 */
}
void hero_hit_give_way(GameObject *pl)
{
    if (!hero_hit_owns(pl)) return;
    g_left = 0.0f; g_prev_clip = -1; s_rm_clip = -1; s_turn_on = 0;
    pl->anim_once = 0;
}

int hero_hit_lost(const GameObject *pl) { return g_left > 0.0f && pl && s_rm_clip >= 0 && pl->anim_clip != s_rm_clip; }

int hero_hit_knocked_down(const GameObject *pl)
{
    if (g_left <= 0.0f || !pl || !pl->anim || pl->anim_clip < 0 || pl->anim_clip >= pl->anim->clip_count) return 0;
    const char *n = pl->anim->clips[pl->anim_clip].name;
    return n && strncasecmp(n, "EXPLOSION_", 10) == 0;
}

/* (1861) ctx+0xa8 is the damage of ONE tick: the hero tick clears it every time
 * (0x8c103434, all branches).  The port summed the whole fight up, so from the
 * third pistol hit on every one was a stumble -- which stood Jack up out of the
 * crouch.  HH_HIT_TOTAL_OLD=1 = alt. */
static int total_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HIT_TOTAL_OLD"); old = e && e[0] == '1'; }
    return old;
}

static int abort_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HIT_ABORT_OLD"); old = e && e[0] == '1'; }
    return old;
}

/* (2075) FUN_8c10e8b6 takes the HP, rumbles and cries at once, but the body's
 * part is only written into ctx (state 12 at +0x198, the clip at +0x194, the
 * light sequence at +0x2d4); the hero tick FUN_8c103168 plays it, and that does
 * not run in modes 0, 18, 0x17 (a scene) and 29.  The port started the clip at
 * once: Jack, shot at in a scene, left his scene clip, turned and walked off.
 * Now the reaction waits for the hero tick.  HH_HIT_SCENE_OLD=1 = alt. */
static int   s_wait_kind = -1;   /* kind + nothing waiting = -1 */
static float s_wait_from[3];
static int   s_wait_has_from;
static int hero_ticks(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HIT_SCENE_OLD"); old = e && e[0] == '1'; }
    return old || game_mode_runs_hero(game_mode_get());
}

int hero_hit_react(struct GameObject *pl, const float from[3], float amount, int kind)
{
    if (g_trace < 0) g_trace = getenv("HH_HERO_HIT_TRACE") ? 1 : 0;
    if (!pl || amount <= 0.0f) return -1;
    {   static int env = -1;                  /* HH_FORCE_HEAVY=1: Pruefstand, als haette API[265] 1 gesetzt */
        if (env < 0) env = getenv("HH_FORCE_HEAVY") ? 1 : 0;
        if (g_force_heavy || env) kind = 2; }

    /* (1164) FUN_8c10e8b6 0x8c10e8fa: FUN_8c1154c0(+-(amount/10 + 3), 1),
     * sign from FUN_8c0b6cc4(0,1); skipped while DAT_8c14adac is set (only
     * a nested dispatcher at 0x8c0b42c0 writes it, default 0). */
    if (!s_replay) rumble_request(dc_rand_range(0, 1) ? (int)(amount / 10.0f) + 3 : -3 - (int)(amount / 10.0f), 1);

    if (!s_replay) g_total += amount;        /* ctx+0xa8 */
    if (kind == 1 && (total_old() ? g_total > HEAVY_AFTER : g_total >= HEAVY_AFTER)) kind = 2;     /* 0x8c10e9c0 */

    if (!s_replay && !hero_ticks()) {        /* (2075) */
        int heavy = s_wait_kind >= 2;
        if (kind <= 1 ? s_wait_kind >= 0 : (heavy && (kind == 2 || s_wait_kind == 3))) return kind;   /* 0x8c10e9dc, 0x8c10ea0c, 0x8c10ea38 */
        s_wait_kind = kind;
        s_wait_has_from = from != NULL;
        if (from) memcpy(s_wait_from, from, sizeof s_wait_from);
        if (g_trace) fprintf(stderr, "[hero_hit] %.0f damage (total %.0f) -> kind %d, wartet auf den Heldentakt (Modus %d)\n", amount, g_total, kind, game_mode_get());
        hero_cry(pl, kind);
        return kind;
    }

    /* the direction the shot came from, in the hero's own frame: the DC
     * pushes him away from it (FUN_8c0a79e4 with -1), this port only uses
     * the sign to pick the stumble */
    int from_front = 1;
    if (from) {
        float fx, fz;
        obj_forward_from_yaw(pl->rot[1], &fx, &fz);
        float dx = from[0] - pl->pos[0], dz = from[2] - pl->pos[2];
        from_front = (dx * fx + dz * fz) >= 0.0f;
    }

    /* (1675) FUN_8c10e8b6 0x8c10ea0c..0x8c10ea84: waehrend Zustand 12 laeuft
     * (hier: g_left > 0), bekommt Art 2 keine neue Reaktion, und Art 3 nur,
     * wenn gerade gestolpert wird -- ein laufender EXPLOSION-Clip (77/78)
     * bleibt.  Der Schaden ist da schon abgezogen.  Der Port startete jeden
     * Treffer neu: der Blitz im Aquadome (Art 2 je Takt) hielt Jack mit
     * immer neuem STUMBLE fest.  Die zusaetzliche Bedingung ctx+0x188 != 0
     * ist nicht uebertragen.  HH_HIT_RESTART_OLD=1 = alt. */
    {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_HIT_RESTART_OLD"); old = (e && e[0] == '1'); }
        if (!old && g_left > 0.0f && kind >= 2 && pl->anim && pl->anim_clip >= 0 && pl->anim_clip < pl->anim->clip_count) {
            const char *cur = pl->anim->clips[pl->anim_clip].name;
            int expl = cur && strncasecmp(cur, "EXPLOSION_", 10) == 0;
            if (kind == 2 || expl) {
                if (g_trace) fprintf(stderr, "[hero_hit] %.0f damage (total %.0f) -> kind %d, laufende Reaktion %s bleibt\n",
                                     amount, g_total, kind, cur);
                return kind;
            }
        }
    }
    if (kind >= 2 && hero_action_active()) {
        /* (1929) PORT RULE.  On the DC the hit takes hero state 6/7 over
         * (0x8c10ec92), but that state alone gives back the controls it took
         * (FUN_8c08e704(0) at 0x8c10b110) and answers the script: cut off, both
         * would be missing.  The port played the fall and ran the door on by the
         * fall clip's frames.  Now: the damage counts, the door goes on.
         * HH_HIT_ACTION_OLD=1 = alt. */
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_HIT_ACTION_OLD"); old = e && e[0] == '1'; }
        if (!old) { hero_cry(pl, kind); return kind; }
    }
    if (kind >= 2) {
        /* hit from the front throws him backwards and the other way round;
         * (1008) kind 3, the blast over 30 (0x8c06fcc0), is EXPLOSION_FRONT /
         * _BACK (0x8c10ed38: 77 / 78 by ctx+0x2d8, "from behind"), kind 2
         * STUMBLE_BACKWARD / _FORWARD (80 / 79) -- read, no longer invented */
        const char *want = (kind == 3) ? (from_front ? "EXPLOSION_FRONT" : "EXPLOSION_BACK")
                                       : (from_front ? "STUMBLE_BACKWARD" : "STUMBLE_FORWARD");
        int idx = find_clip(pl, want);
        if (idx >= 0) {
            if (g_left <= 0.0f) g_prev_clip = pl->anim_clip;
            /* (1877) 0x8c10ec92..0x8c10ed32: state 12 takes the action over
             * whatever runs (roll, crouch clip); the port let the roll run on
             * and both clips moved him.  HH_HIT_ABORT_OLD=1 = alt. */
            if (!abort_old()) {
                /* the way back is the stand, not the clip of the action that is gone */
                if (hero_roll_active() || hero_crouch_busy() || hero_grenade_busy() || hero_mine_busy()) {
                    int st = find_clip(pl, hero_crouch_active() ? "CROUCH_STAND" : "STAND");
                    if (st >= 0) g_prev_clip = st;
                }
                hero_roll_abort(pl);
                hero_grenade_abort(); hero_mine_abort();          /* (1927) */
                if (hero_crouch_busy()) { hero_crouch_set(hero_crouch_active()); pl->anim_frozen = 0; }
            }
            obj_blend_to_clip(pl, idx);
            pl->anim_once = 1;
            /* (1677) FUN_8c10e8b6 0x8c10eb3a..0x8c10ec1a: Ziel ctx+0x2e0 =
             * atan2 der Richtung Jack - Quelle (lokales +Z, sein Ruecken, zeigt
             * dorthin), von hinten (> 90 Grad) + pi.  Zustand 12 zieht die Gier
             * je Takt mit 0,3 hin (0x8c109aa2 FUN_8c0ff0ae).  Gemessen in
             * Flycast: -35..+53 Grad Drehung in ~10 Bildern.  HH_HIT_TURN=0 = alt. */
            {
                static int on = -1;
                if (on < 0) { const char *e = getenv("HH_HIT_TURN"); on = !(e && e[0] == '0'); }
                s_turn_on = 0;
                if (on && from) {
                    float vx = pl->pos[0] - from[0], vz = pl->pos[2] - from[2];
                    if (vx * vx + vz * vz > 1e-4f) {
                        float t = atan2f(vx, vz);       /* lokales +Z -> Welt (sin b, cos b) */
                        if (!from_front) t += 3.14159265f;
                        s_turn_target = t; s_turn_on = 1; s_turn_acc = 0.0f;
                    }
                }
            }
            root_motion_reset(&s_rm);
            s_rm_clip = idx;
            const AoaClip *c = &pl->anim->clips[idx];
            g_left = (c->fps > 0) ? (float)c->frame_count / (float)c->fps : 0.6f;
            if (g_trace)
                fprintf(stderr, "[hero_hit] %.0f damage (total %.0f) -> kind %d, %s for %.2f s\n",
                        amount, g_total, kind, want, g_left);
            if (g_trace) {   /* (1674) Wurzelspur des Clips: versetzt er Jack? */
                float sum[3] = {0, 0, 0}, d[3];
                for (int f = 0; f < c->frame_count; f++) { root_motion_frame_delta(c, f, d); sum[0] += d[0]; sum[1] += d[1]; sum[2] += d[2]; }
                fprintf(stderr, "[hero_hit] %s: %d Bilder, Wurzelspur (%.1f, %.1f, %.1f)\n", want, c->frame_count, sum[0], sum[1], sum[2]);
                float acc = 0.0f;
                fprintf(stderr, "[hero_hit] %s Verlauf:", want);
                for (int f = 0; f < c->frame_count; f++) {
                    root_motion_frame_delta(c, f, d); acc += sqrtf(d[0]*d[0] + d[2]*d[2]);
                    if (f == 2 || f == 5 || f == 10 || f == 16 || f == 20 || f == 30 || f == 50 || f == c->frame_count - 1) fprintf(stderr, " %d:%.0f", f, acc);
                }
                fprintf(stderr, "\n");
            }
            hero_cry(pl, kind);
            return kind;
        }
    }
    /* (1736) 0x8c10e9dc: a light hit while the light sequence still runs
     * (ctx+0x2d4) starts nothing, no cry either */
    if (s_seq_on && light_enabled() && (kind == 0 || kind == 1)) return kind;
    /* (1877) 0x8c10e9f0: nor while a body action runs (ctx+0x188 != 0) */
    if (!abort_old() && (kind == 0 || kind == 1) &&
        (hero_roll_active() || hero_crouch_busy() || hero_aim_pose_body_busy())) return kind;
    /* (1022) kinds 0/1: 0x8c10eaf8..0x8c10ec1e -- kind 0 record 0, kind 1
     * FUN_8c0b6cc4(0, 2); more than 90 degrees from the facing ("behind",
     * ctx+0x2d8) the record's own +0x1c = 3, HitBack */
    if (light_enabled() && (kind == 0 || kind == 1)) {
        load_poses(pl);
        s_seq_rec = (kind == 0) ? 0 : dc_rand_range(0, 2);
        if (!from_front) s_seq_rec = 3;
        s_seq_on = 1; s_seq_n = 0; s_seq_env = 0.0f;
    }
    if (g_trace)
        fprintf(stderr, "[hero_hit] %.0f damage (total %.0f) -> kind %d, Posenfolge %d (%s)\n",
                amount, g_total, kind, s_seq_rec, from_front ? "vorn" : "hinten");
    hero_cry(pl, kind);
    return kind;
}

void hero_hit_tick(struct GameObject *pl, float dt)
{
    if (s_cry_lock > 0.0f) s_cry_lock -= dt * 30.0f;
    if (!hero_ticks()) {                     /* (2075) a reaction already running only runs out */
        if (g_left > 0.0f && g_left < 1e8f && (g_left -= dt) <= 0.0f) { g_left = 0.0f; g_prev_clip = -1; s_rm_clip = -1; s_turn_on = 0; }
        return;
    }
    if (s_wait_kind >= 0 && pl) {
        int k = s_wait_kind; s_wait_kind = -1;
        s_replay = 1;
        hero_hit_react(pl, s_wait_has_from ? s_wait_from : NULL, 1.0f, k);
        s_replay = 0;
    }
    if (!total_old()) {
        static float acc = 0.0f;
        acc += dt * video_step_rate();
        if (acc >= 0.999f) { acc -= (float)(int)(acc + 0.001f); if (acc < 0.0f) acc = 0.0f; g_total = 0.0f; }
    }
    {   /* (1022) HH_FLINCH_TEST=<bild>[:h] -- ein leichter Treffer (Art 1,
         * 5 Schaden) von vorn bzw. hinten, ohne Schuetzen */
        static int at = -2, fr = 0; static char side = 'v';
        if (at == -2) { const char *e = getenv("HH_FLINCH_TEST"); at = -1;
                        if (e) { at = atoi(e); const char *c = strchr(e, ':'); if (c) side = c[1]; } }
        if (pl && at >= 0 && ++fr == at) {
            float fx, fz; obj_forward_from_yaw(pl->rot[1], &fx, &fz);
            float sg = side == 'h' ? -1.0f : 1.0f;
            float from[3] = { pl->pos[0] + sg * fx * 300.0f, pl->pos[1], pl->pos[2] + sg * fz * 300.0f };
            hero_hit_react(pl, from, 5.0f, 1);
        }
    }
    if (s_seq_on || s_seq_env > 0.0f) {          /* once a hero tick, 30 Hz */
        s_seq_acc += dt * video_step_rate();   /* (1984) */
        while (s_seq_acc >= 1.0f) { s_seq_acc -= 1.0f; seq_step(); }
    }
    if (g_left <= 0.0f || !pl) return;
    if (s_turn_on && s_rm_clip >= 0 && pl->anim_clip == s_rm_clip) {   /* (1677) je Takt */
        s_turn_acc += dt * video_step_rate();
        while (s_turn_acc >= 1.0f) {
            s_turn_acc -= 1.0f;
            float d = s_turn_target - pl->rot[1];
            while (d >  3.14159265f) d -= 6.2831853f;
            while (d < -3.14159265f) d += 6.2831853f;
            pl->rot[1] += d * 0.3f;
            while (pl->rot[1] >  3.14159265f) pl->rot[1] -= 6.2831853f;
            while (pl->rot[1] < -3.14159265f) pl->rot[1] += 6.2831853f;
        }
    }
    if (hit_root_on() && s_rm_clip >= 0 && pl->anim_clip == s_rm_clip) {
        int n = root_motion_step(pl, &s_rm, 0, RM_X | RM_Z);
        if (g_trace && n > 0) {
            static int said = 0;
            if ((++said % 20) == 0)
                fprintf(stderr, "[hero_hit] Wurzelbewegung: Jack bei (%.0f, %.0f)\n", pl->pos[0], pl->pos[2]);
        }
    }
    g_left -= dt;
    if (g_left > 0.0f) return;
    if (pl->anim && g_prev_clip >= 0 && g_prev_clip < pl->anim->clip_count) {
        obj_blend_to_clip(pl, g_prev_clip);
        pl->anim_once = 0;
    }
    g_prev_clip = -1;
    s_rm_clip = -1;
}

static int   s_killed;
static float s_killed_from[3];
int hero_hit_death(struct GameObject *pl)
{
    if (!s_killed || !pl || !pl->anim) return 0;
    s_killed = 0;
    if (find_clip(pl, "EXPLOSION_FRONT") < 0 || find_clip(pl, "EXPLOSION_BACK") < 0) return 0;
    g_left = 0.0f;                                       /* state 13 takes over from 12 */
    s_wait_kind = -1;
    s_replay = !hero_ticks();                            /* (2075) the fall never waits */
    hero_hit_react(pl, s_killed_from, 1.0f, 3);
    s_replay = 0;
    g_left = 1e9f;                                       /* nothing gives the old clip back */
    return 1;
}
void hero_hit_death_end(void) { s_killed = 0; if (g_left > 1e8f) { g_left = 0.0f; g_prev_clip = -1; s_rm_clip = -1; } }

float hero_hit_damage(struct GameObject *pl, const float from[3], float amount, int kind)
{
    float hp = amount;
    {   static int on = -1;                   /* HH_HERO_ARMOUR_BONUS=0 = ohne */
        if (on < 0) { const char *e = getenv("HH_HERO_ARMOUR_BONUS"); on = !(e && e[0] == '0'); }
        if (on && asb_cond_flag_query(0xbd, 6)) hp *= 0.75f;   /* 0x8c10e94e..0x8c10e968 */
    }
    float left = player_hp_damage(hp);
    s_killed = left <= 0.0f && from;
    if (s_killed) memcpy(s_killed_from, from, sizeof s_killed_from);
    hero_hit_react(pl, from, amount, kind);   /* ctx+0xa8 counts the full amount (0x8c10e9ac) */
    return left;
}

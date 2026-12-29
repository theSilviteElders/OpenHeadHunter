/* (658) Jack's footsteps -- see footsteps.h. */
#include "hero_crouch.h"
#include "video_mode.h"
#include "footsteps.h"
#include "hero_gait.h"
#include "positional_audio.h"
#include "ahf_manager.h"
#include "object.h"
#include "aoa_loader.h"
#include "asw_loader.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "dc_rng.h"
#include "aquadome_fight.h"
#include "kamui2.h"
#include <math.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOOTSTEP_STRIDE 150.0f     /* port value: ~3.3 steps/s at the 500 u/s run */

static float s_walked;
static int   s_last_variant = -1;

/* (715) API[378]'s 13-slot material table (0x8c240168, FUN_8c076fc4): the
 * tier a level registers per .ACT material -- 1 = the seven-variant set,
 * 2 = the cheap pair, 0 = no bank registered for that material.
 * Cleared per level by FUN_8c074160 (API[374]). */
static int   s_tier[16];
static int   s_tier_set;          /* any API[378] this level? else the archive probe decides */
void footsteps_reset(void) { s_walked = 0.0f; s_last_variant = -1; }
void footsteps_clear_tiers(void)
{
    memset(s_tier, 0, sizeof(s_tier)); s_tier_set = 0;
}
void footsteps_set_material_tier(unsigned material, int tier)
{
    if (material >= 16) return;
    s_tier[material] = tier; s_tier_set = 1;
}

int footsteps_material_tier(unsigned material) { return material < 16 ? s_tier[material] : 0; }

static const char *material_name(unsigned material)
{
    switch (material & 0xfu) {
    case 6:  return "Wood";
    case 7:  return "Metal";
    case 5:  return "Water";
    default: return "Concrete";    /* 2 and the catch-all */
    }
}

/* (1736) FUN_8c0741b8 fills the banks per character (keys 0x1d Jack, 0x1e
 * Angela, 0x8c0741b8..0x8c075d5a): the cheap pair is 1/2 for concrete and
 * metal, 5/6 for wood only, and water is always Jack's 1..4.  The port asked
 * for METAL5/6, which no small set ships: silent steps.  Angela has her own
 * walk and scuff samples; crouch, jump into water and water steps are Jack's
 * for both.  HH_STEP_BANK_OLD=1 = alt. */
static int bank_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_STEP_BANK_OLD"); old = (e && e[0] == '1'); }
    return old;
}
static const char *walker(unsigned material)
{
    return (!bank_old() && asb_get_active_character() == 1 && (material & 0xfu) != 5u) ? "Angela" : "Jack";
}

/* The bank as shipped: the seven-variant set when the level carries it,
 * else the cheap pair (docs/formats.md: 68 levels measured). */
static int pick_variant(const char *mat, unsigned material)
{
    static const int full[7] = { 1, 2, 3, 5, 6, 7, 8 };
    int have_full;
    if (s_tier_set) {
        /* the registered tier decides, as FUN_8c0741b8's bank cases do */
        int t = s_tier[material & 0xfu];
        if (t == 0) return 0;                 /* no bank for this material: silent */
        have_full = (t == 1);
    } else {
    char probe[128];
    snprintf(probe, sizeof(probe), "HEADHUNTER\\SAMPLES\\WALKSOUNDS\\%s\\%sFOOTSWALK%s%d.ADP",
             walker(material), walker(material), mat, bank_old() ? 1 : 3);   /* 3: the pair has a 1 too */
    for (char *p = probe; *p; p++) *p = (char)((*p >= 'a' && *p <= 'z') ? *p - 32 : *p);
    have_full = game_ahf_find_entry(probe) != 0;
    }
    int v;
    if (!bank_old()) {
        /* (1874) 0x8c106982..0x8c106a34: G_8c152120 counts the steps; below the
         * bank's size it names the sample itself (FUN_8c0d5204), from there to
         * twice the size FUN_8c0d5640 rolls one, then it starts over.
         * HH_STEP_ORDER_OLD=1 = alt (always rolled). */
        static int order_old = -1, count = 0;
        if (order_old < 0) { const char *e = getenv("HH_STEP_ORDER_OLD"); order_old = e && e[0] == '1'; }
        int size = (material & 0xfu) == 5u ? 4 : have_full ? 7 : 2, k;
        if (!order_old && count < size) k = count;
        else { k = dc_rand_range(0, size - 1); count %= size * 2; }
        count++;
        if ((material & 0xfu) == 5u) v = 1 + k;
        else if (have_full)          v = full[k];
        else                         v = ((material & 0xfu) == 6u ? 5 : 1) + k;
        s_last_variant = v;
        return v;
    }
    /* (1582) FUN_8c0d6228 wuerfelt die Variante GENAU EINMAL mit dem DC-LCG,
     * FUN_8c0b6cc4(0, Anzahl - 1) @0x8c0d62d8, und hat keine
     * Wiederholungssperre (roh gelesen bis rts 0x8c0d645e; die Schleife bis 32
     * davor sucht einen freien KANAL).  Die alte Schleife hier war erfunden
     * und zog libc-rand(), so dass Schrittklaenge die gemeinsame Zufallsfolge
     * nicht weiterrueckten wie im ROM.  HH_STEP_RNG_OLD=1 = alt. */
    static int rng_old = -1;
    if (rng_old < 0) { const char *e = getenv("HH_STEP_RNG_OLD"); rng_old = (e && e[0] == '1'); }
    if (!rng_old) {
        v = have_full ? full[dc_rand_range(0, 6)] : 5 + dc_rand_range(0, 1);
    } else {
        for (int tries = 0; tries < 4; tries++) {
            v = have_full ? full[rand() % 7] : 5 + rand() % 2;
            if (v != s_last_variant) break;
        }
    }
    s_last_variant = v;
    return v;
}

/* (1978) the step emitters: hero ctx+0x390/+0x394 (0x8c112432, 0x8c11244e) and
 * every enemy class ai+0x2e0/+0x2e4 (0x8c068ce2, 0x8c068cfe; 0x8c0613ae,
 * 0x8c0630ce) are made with 300 / 1000.  150 / 2500 and 150 / 1200 were port
 * values.  HH_STEP_RANGE_OLD=1 = alt. */
static int step_range_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_STEP_RANGE_OLD"); old = e && e[0] == '1'; }
    return old;
}

static void play_step(unsigned material, const float pos[3], float gain)
{
    const char *mat = material_name(material);
    /* the DC maps every other material to concrete (FUN_8c103168, 0x8c10337c) */
    unsigned mkey = (material & 0xfu);
    if (mkey != 6 && mkey != 7 && mkey != 5) mkey = 2;
    int v = pick_variant(mat, mkey);
    if (v == 0) return;
    char name[96];
    snprintf(name, sizeof(name), "Hero\\%sFootsWalk%s%d", walker(mkey), mat, v);
    int h = pos_audio_emitter_start(name, pos[0], pos[1], pos[2],
                                    step_range_old() ? 150.0f : 300.0f, step_range_old() ? 2500.0f : 1000.0f, gain, 0, 1);
    static int lg = -1;   /* HH_FOOTSTEP_LOG=1: every step, with its time */
    if (lg < 0) lg = getenv("HH_FOOTSTEP_LOG") ? 1 : 0;
    static int shown = 0;
    if (lg) fprintf(stderr, "[steps] Schritt %s gain %.2f\n", name, gain);
    if (shown < 6) { shown++;
        fprintf(stderr, "[steps] %s (material %u, gain %.2f) -> %s\n", name, material & 0xfu, gain,
                h >= 0 ? "playing" : "no sample in this archive"); }
}

/* (1068) G_8c240300 / G_8c2e2154 (0x8c103368): the GBSP ground
 * triangle's +0x08 under the hero, 0 with none.  `col_material` is what
 * the caller's _col probe found; HH_STEP_MATERIAL_COL=1 hands that back
 * instead (the port's old source). */
unsigned hero_ground_material(const GameObject *o, unsigned col_material)
{
    static int col = -1;
    if (col < 0) { const char *e = getenv("HH_STEP_MATERIAL_COL"); col = (e && e[0] == '1'); }
    if (col || !o) return col_material;
    float gy; int surf = 0;
    if (!asw_ground_probe(o->pos[0], o->pos[1], o->pos[2], &gy, &surf)) surf = 0;
    return (unsigned)surf;
}

/* (1065) The DC trigger, hero side (0x8c10682e..0x8c106a12): gait phase
 * ctx+0x2c, last frame's in ctx+0x30, += the pose rate (+0x41c of the pose
 * the weapon module samples) and wrapped to [0,1); a step when it crosses
 * 0.1 or 0.6.  Measured in Flycast (todo (1065)): the rate is 1/(frames-1)
 * of the gait clip -- RUN 20 frames 0.0526 (peak 0.05278), WALK 40 frames,
 * blends between -- so one gait cycle is one pass of the clip and the two
 * steps sit at 10 % and 60 % of it.  The port takes its own playing gait
 * clip's normalised time.  Volume (0x8c106940): rate * (fps*120 / 190) *
 * 0.5, at most 1.  Returns 0 when the hero plays no gait clip (the caller
 * then falls back to the distance stride).  HH_FOOTSTEP_STRIDE=1 = alt. */
/* (1071) The extra step sound, 0x8c106a3a..0x8c106aba: with sound bit 0
 * set (FUN_8c0d741c(0), API[380] -- only S27_HQ_1 sets it), one step in
 * five (rand % 10 < 2) adds, at 0.1 and a reach of 1000:
 *   rand % 3 == 0  slot 0 of the crouch bank S[0x58] (keys 0x19..0x1c):
 *                  Jack<Material>CrouchDown            (FUN_8c0d6462)
 *   else           a random entry of S[0x60] (keys 0x11..0x14): concrete
 *                  JackFootsSCUFFConcrete3/4, water JackWaterStandUp /
 *                  CrouchDown; wood and metal (0x12/0x13) are never filled,
 *                  so nothing                          (FUN_8c0d6228)
 * The banks as FUN_8c0741b8's Jack case fills them (0x8c074b26..0x8c075224).
 * HH_EXTRA_STEP=0 = alt; HH_EXTRA_STEP=1 forces bit 0 on (a test). */
static void extra_step(unsigned material, const float pos[3])
{
    static int mode = -2;
    if (mode == -2) { const char *e = getenv("HH_EXTRA_STEP"); mode = e ? atoi(e) : -1; }
    if (mode == 0) return;
    {   static int shown = 0;
        if (shown < 3 && getenv("HH_FOOTSTEP_LOG")) { shown++;
            fprintf(stderr, "[steps] Klangmaske 0x%x (Bit 0 = Zusatzschritt)\n", pos_audio_group_mask()); } }
    if (mode != 1 && !pos_audio_group_enabled(0)) return;
    if ((rand() % 10) >= 2) return;
    unsigned m = material & 0xfu;
    const char *mat = m == 6 ? "WOOD" : m == 7 ? "METAL" : m == 5 ? "Water" : "Concrete";
    char name[96];
    if (rand() % 3 == 0) {
        snprintf(name, sizeof name, "WalkSounds\\Jack\\Jack%sCrouchDown", mat);
    } else if (m == 6 || m == 7) {
        return;                                       /* banks 0x12/0x13 are empty */
    } else if (m == 5) {
        snprintf(name, sizeof name, "WalkSounds\\Jack\\JackWater%s", (rand() & 1) ? "CrouchDown" : "StandUp");
    } else {
        snprintf(name, sizeof name, "WalkSounds\\%s\\%sFootsSCUFFConcrete%d", walker(2), walker(2),
                 (walker(2)[0] == 'A' ? 1 : 3) + (rand() & 1));
    }
    int h = pos_audio_emitter_start(name, pos[0], pos[1], pos[2], 0.0f, 1000.0f, 0.1f, 0, 1);
    if (getenv("HH_FOOTSTEP_LOG")) fprintf(stderr, "[steps] Zusatz %s -> %s\n", name, h >= 0 ? "spielt" : "kein Klang");
}

static int water_fx_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WATER_FX"); on = !(e && e[0] == '0'); }
    return on;
}

/* (1070) 0x8c106cec..0x8c106d54: every hero frame in water (G_8c2e2154 ==
 * 5, and the model has ctx+0x414) FUN_8c0cace2 runs the three
 * Wet_Raindrops emitters (ctx+0x414/+0x418/+0x41c: head, left and right
 * shoulder).  Called once a frame by footsteps_tick_hero. */
static void water_drops_tick(const GameObject *o)
{
    if (!water_fx_on()) return;
    if ((hero_ground_material(o, 0) & 0xfu) != 5u) return;
    static const char *const k_drops[3] = { "Wet_Raindrops_Head", "Wet_Raindrops_Shoulder_Left",
                                            "Wet_Raindrops_Shoulder_Right" };
    int slot = asb_get_player_slot();
    static int last_ok[3] = { -1, -1, -1 };
    for (int i = 0; i < 3; i++) {
        int ok = asb_emitter_named(slot, k_drops[i], 1);
        if (ok != last_ok[i] && getenv("HH_FOOTSTEP_LOG"))   /* (1799) on every change, not only the first three */
            fprintf(stderr, "[steps] Wasser: %s %s (render frame %u)\n", k_drops[i], ok ? "laeuft" : "nicht am Modell",
                    (unsigned)kmyGetFrameCount());
        last_ok[i] = ok;
    }
}

void hero_rustle(const GameObject *o, int stand_up, float gain)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_RUSTLE"); on = !(e && e[0] == '0'); }
    if (!on || !o) return;
    unsigned m = hero_ground_material(o, 0) & 0xfu;
    char name[96];
    snprintf(name, sizeof name, "WalkSounds\\Jack\\Jack%s%s", m == 6 ? "WOOD" : m == 7 ? "METAL" : m == 5 ? "Water" : "Concrete",
             stand_up ? "StandUp" : "CrouchDown");
    int h = pos_audio_emitter_start(name, o->pos[0], o->pos[1] + 80.0f, o->pos[2], 0.0f, 1000.0f, gain, 0, 1);
    if (getenv("HH_FOOTSTEP_LOG")) fprintf(stderr, "[steps] %s gain %.2f -> %s\n", name, gain, h >= 0 ? "spielt" : "kein Klang");
}

/* (1976) Group 0x19 (0x8c2400e8) is ALWAYS the concrete pair, whatever the
 * ground (docs/formats.md): slot 0 CrouchDown at the crate grab (0x8c10bee2),
 * slot 1 StandUp when he lets go (0x8c10925e) and on the ladder (0x8c10b564,
 * 0x8c1089a4, 0x8c108a4e); all 0.2, hip + 0, ref 0, reach 1000.  The two ladder
 * steps (0x8c108966, 0x8c1089de) roll one of the METAL walk bank (0x8c2400c0,
 * FUN_8c0d6228), gain 1.  HH_BODY_SOUNDS_OLD=1 = alt (silent). */
static int body_sounds_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BODY_SOUNDS_OLD"); old = e && e[0] == '1'; }
    return old;
}
void hero_cloth(const GameObject *o, int stand_up)
{
    if (!o || body_sounds_old()) return;
    const char *n = stand_up ? "WalkSounds\\Jack\\JackConcreteStandUp" : "WalkSounds\\Jack\\JackConcreteCrouchDown";
    int h = pos_audio_emitter_start(n, o->pos[0], o->pos[1] + 80.0f, o->pos[2], 0.0f, 1000.0f, 0.2f, 0, 1);
    if (getenv("HH_FOOTSTEP_LOG")) fprintf(stderr, "[steps] %s gain 0.20 -> %s\n", n, h >= 0 ? "spielt" : "kein Klang");
}
void hero_ladder_step(const GameObject *o)
{
    if (!o || body_sounds_old()) return;
    static const int full[7] = { 1, 2, 3, 5, 6, 7, 8 };
    const char *who = walker(7u);
    int all = s_tier[7] == 1;
    if (s_tier_set && s_tier[7] == 0) return;                   /* no metal bank registered: group -1 */
    if (!s_tier_set) {
        char probe[96];
        snprintf(probe, sizeof probe, "HEADHUNTER\\SAMPLES\\WALKSOUNDS\\%s\\%sFOOTSWALKMETAL3.ADP", who, who);
        for (char *p = probe; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
        all = game_ahf_find_entry(probe) != 0;
    }
    int k = dc_rand_range(0, all ? 6 : 1);
    char name[96];
    snprintf(name, sizeof name, "Hero\\%sFootsWalkMetal%d", who, all ? full[k] : 1 + k);
    int h = pos_audio_emitter_start(name, o->pos[0], o->pos[1] + 80.0f, o->pos[2], 0.0f, 1000.0f, 1.0f, 0, 1);
    if (getenv("HH_FOOTSTEP_LOG")) fprintf(stderr, "[steps] Leiter %s -> %s\n", name, h >= 0 ? "spielt" : "kein Klang");
}

/* (1874) the step code (0x8c1068a2..0x8c106b24) does not ask for the crouch:
 * CROUCH_WALK / CROUCH_WALL step at the same phases, as loud as their pace
 * makes them.  The port fell back to the stride with a fixed 0.8, louder than
 * the run.  HH_STEP_CROUCH_OLD=1 = alt. */
static int crouch_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_STEP_CROUCH_OLD"); old = e && e[0] == '1'; }
    return old;
}
int footsteps_tick_hero(const GameObject *o, int moving, unsigned material)
{
    if (o) water_drops_tick(o);
    static int alt = -1;
    if (alt < 0) { const char *e = getenv("HH_FOOTSTEP_STRIDE"); alt = (e && e[0] == '1'); }
    static float last_p = -1.0f; static int last_clip = -1;
    if (alt || !o || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) { last_p = -1.0f; return 0; }
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    if (!(strncasecmp(c->name, "WALK", 4) == 0 || strncasecmp(c->name, "RUN", 3) == 0 ||
          strncasecmp(c->name, "STRAFE", 6) == 0 || (!crouch_old() && strncasecmp(c->name, "CROUCH_WAL", 10) == 0)) || c->frame_count < 2 || c->fps <= 0) {
        last_p = -1.0f; last_clip = -1; return 0;
    }
    float n = (float)c->frame_count;
    float p = fmodf(o->anim_time * (float)c->fps, n) / n;
    if (p < 0.0f) p += 1.0f;
    if (hero_gait_on()) p = hero_gait_phase(o);                /* (1850) ctx+0x2c, not the clip's own time */
    if (o->anim_clip != last_clip || last_p < 0.0f || !moving) {
        last_clip = o->anim_clip; last_p = p; return 1;
    }
    /* crossing test as 0x8c1068be..0x8c1068ee, with the wrap: a step at t
     * when last_p < t <= p, or (p < last_p, wrapped) t > last_p or t <= p */
    int step = 0;
    static const float k_at[2] = { 0.1f, 0.6f };
    for (int i = 0; i < 2; i++) {
        float t = k_at[i];
        if (p >= last_p ? (last_p < t && t <= p) : (t > last_p || t <= p)) step = 1;
    }
    last_p = p;
    if (step) {
        /* (1068) the material is the GBSP ground's, not _col's: the hero
         * tick probes FUN_8c077d9c at his position (0x8c103316) and switches
         * on G_8c240300 (0x8c10336e..0x8c10337c), which that probe writes
         * from the triangle's +0x08 (0x8c077f86 / 0x8c0783d0) and clears to
         * 0 with no triangle under him.  HH_STEP_MATERIAL_COL=1 = alt. */
        if (getenv("HH_FOOTSTEP_LOG")) fprintf(stderr, "[steps] Ausloeser %s Phase %.3f\n", c->name, p);
        material = hero_ground_material(o, material);
        float rate = (float)c->fps / 30.0f / (n - 1.0f);      /* one pass per cycle, in 1/30 s */
        if (o->anim_rate > 0.0f && hero_gait_on())            /* (1849) the real step a tick, S[0x4ac] */
            rate = o->anim_rate * (float)c->fps / n / 30.0f;
        float gain = rate * (30.0f * 120.0f / 190.0f) * 0.5f; /* 0x8c106940, fps>>1 = 30 */
        if (gain > 1.0f) gain = 1.0f;
        {   /* (1993) ctx+0x50 is the hip: 624 over the road's 527 in the savestates */
            float at[3] = { o->pos[0], o->pos[1] + hero_hip_height(), o->pos[2] };
            play_step(material, at, gain);
        }
        extra_step(material, o->pos);
        /* (1070) in water (G_8c2e2154 == 5) each footfall also starts a
         * splash on the hero model (0x8c106b46/0x8c106c2c): ctx+0x3fc
         * All_Water_Splash_Left when rate * 3600/190 * 0.4 >= 0.5, else
         * ctx+0x404 ..._Left_Low -- both footfalls the LEFT one, as in the
         * ROM.  HH_WATER_FX=0 = alt. */
        if ((material & 0xfu) == 5u && water_fx_on()) {
            const char *fx = rate * (30.0f * 120.0f / 190.0f) * 0.4f >= 0.5f
                           ? "All_Water_Splash_Left" : "All_Water_Splash_Left_Low";
            int ok = asb_emitter_named(asb_get_player_slot(), fx, 1);
            if (getenv("HH_FOOTSTEP_LOG")) fprintf(stderr, "[steps] Wasser: %s %s\n", fx, ok ? "gestartet" : "nicht am Modell");
        }
    }
    return 1;
}

/* (1066) The enemies' own trigger, FUN_8c0fb6f0 (the AI-object controller,
 * called from the enemy manager with enemy+0x20; todo (1060)/(1065)):
 * gait phase ai+0x30 against last frame's, steps at 0.1 and 0.6, the
 * group G_8c2400b8 = sound-group key 0x0d (Jack's concrete walk bank, for
 * every enemy), volume rate * (fps*120 / 212.5) * 0.5 (0x8c0fc616), a
 * reach of 1200 (0x8c0fc68e).  The rate is the gait clip's 1/(frames-1),
 * as measured for the hero (1065), so the port again takes the enemy's own
 * playing gait clip.  Not modelled: ai+0x28 == 4 (silent) / == 3 (variant
 * 10..11).  `slot` keeps one phase per enemy.  HH_ENEMY_STEPS=0 = alt. */
#define ENEMY_STEP_SLOTS 64
/* (1074) The material branches (G_8c240300 == 2 / 8, 0x8c0fc656) are
 * byte-identical to the default bar the reach store: an enemy steps on
 * concrete everywhere.  The class branches (aiobj+0x28: 4 Adam1 silent at
 * 0.1, 3 the Gladiator's AQFOOT1..3 from group 0x30) are built since (1691). */
void footsteps_tick_enemy(int slot, const GameObject *o, int behaviour)
{
    /* (1691) Klassenzweige 0x8c0fc61e..0x8c0fc64a (Phase 0,1) und
     * 0x8c0fc7b6/0x8c0fc884 (Phase 0,6): Klasse 4 (Adam 1) bei 0,1 stumm;
     * Klasse 3 (Gladiator) FUN_8c0d686c(Gruppe 48, FUN_8c0b6cc4(10, 11))
     * bei 0,1 und (9, 11) bei 0,6 -- AQFOOT1..3, ohne Ort, Lautstaerke 1.0.
     * Die Gladiatorclips heissen WALK/RUN ohne Typvorsilbe.
     * HH_ENEMY_STEP_CLASS_OLD=1 = alt (Gladiator ohne Schritte). */
    static int cls_old = -1;
    if (cls_old < 0) { const char *e = getenv("HH_ENEMY_STEP_CLASS_OLD"); cls_old = (e && e[0] == '1'); }
    if (cls_old) behaviour = -1;
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_ENEMY_STEPS"); on = !(e && e[0] == '0'); }
    static float last_p[ENEMY_STEP_SLOTS]; static int last_clip[ENEMY_STEP_SLOTS], init = 0;
    if (!init) { init = 1; for (int i = 0; i < ENEMY_STEP_SLOTS; i++) { last_p[i] = -1.0f; last_clip[i] = -1; } }
    if (!on || slot < 0 || slot >= ENEMY_STEP_SLOTS) return;
    if (!o || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count || o->anim_frozen) {
        last_p[slot] = -1.0f; return;
    }
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    {   /* HH_FOOTSTEP_LOG: each enemy's clip, on change */
        static int lg0 = -1; static int seen[ENEMY_STEP_SLOTS];
        if (lg0 < 0) { lg0 = getenv("HH_FOOTSTEP_LOG") ? 1 : 0; for (int i = 0; i < ENEMY_STEP_SLOTS; i++) seen[i] = -1; }
        static int listed = 0;
        if (lg0 && !listed) { listed = 1;
            for (int k = 0; k < o->anim->clip_count; k++)
                fprintf(stderr, "[steps] Gegnerclip %d %s (%d Bilder)\n", k, o->anim->clips[k].name, o->anim->clips[k].frame_count); }
        if (lg0 && seen[slot] != o->anim_clip) { seen[slot] = o->anim_clip;
            fprintf(stderr, "[steps] Gegner %d Clip %s (%d Bilder) bei (%.0f, %.0f, %.0f)\n", slot, c->name, c->frame_count, o->pos[0], o->pos[1], o->pos[2]); }
    }
    /* enemy gait clips carry their type prefix: FODDER_WALK, .._WALK_WEAPON,
     * .._RUN (the port picks them so, asb_api.c's enemy animation) */
    int glad_gait = behaviour == 3 && (strncmp(c->name, "WALK", 4) == 0 || strncmp(c->name, "RUN", 3) == 0);
    if (!(glad_gait || strstr(c->name, "_WALK") || strstr(c->name, "_RUN") || strstr(c->name, "_STRAFE")) ||
        c->frame_count < 2 || c->fps <= 0) {
        last_p[slot] = -1.0f; return;
    }
    float n = (float)c->frame_count;
    float p = fmodf(o->anim_time * (float)c->fps, n) / n;
    if (p < 0.0f) p += 1.0f;
    if (o->anim_clip != last_clip[slot] || last_p[slot] < 0.0f) {
        last_clip[slot] = o->anim_clip; last_p[slot] = p; return;
    }
    float lp = last_p[slot]; int step = 0, which = -1;
    static const float k_at[2] = { 0.1f, 0.6f };
    for (int i = 0; i < 2; i++) {
        float t = k_at[i];
        if (p >= lp ? (lp < t && t <= p) : (t > lp || t <= p)) { step = 1; which = i; }
    }
    last_p[slot] = p;
    if (!step) return;
    if (behaviour == 4 && which == 0) return;                /* Adam 1: 0x8c0fc61e */
    if (behaviour == 3) {                                    /* Gladiator */
        aquadome_snd(which == 0 ? dc_rand_range(10, 11) : dc_rand_range(9, 11));
        return;
    }
    /* (1993) the 120 is multiplied by the game ticks a second (0x8c0fc616: fps
     * flag >> 1), 25 at 50 Hz with the 25-fps takes: 0.144 for a walk, as in the
     * savestates (0.13..0.14); the fixed 30 gave 0.173.  The sound sits at
     * enemy+0x5c, the hip, not on the floor.  HH_ENEMY_STEP_30=1 = alt. */
    static int s30 = -1;
    if (s30 < 0) { const char *e = getenv("HH_ENEMY_STEP_30"); s30 = e && e[0] == '1'; }
    float gain = (1.0f / (n - 1.0f)) * ((s30 ? 30.0f : (float)video_tick_rate()) * 120.0f / 212.5f) * 0.5f;
    if (gain > 1.0f) gain = 1.0f;
    static const int full[7] = { 1, 2, 3, 5, 6, 7, 8 };
    char name[96];
    /* (1582) FUN_8c0d5640(emitter, group, vol) wuerfelt die Variante mit dem
     * DC-LCG, FUN_8c0b6cc4(0, Anzahl - 1) @0x8c0d568c, sofern die Sperrliste
     * FUN_8c0d1cc8 (Tabelle 0x8c296280/0x8c297280) den Emitter nicht fuehrt.
     * HH_STEP_RNG_OLD=1 = alt (libc rand). */
    static int rng_old = -1;
    if (rng_old < 0) { const char *e = getenv("HH_STEP_RNG_OLD"); rng_old = (e && e[0] == '1'); }
    if (bank_old()) snprintf(name, sizeof(name), "Hero\\JackFootsWalkConcrete%d", full[rng_old ? rand() % 7 : dc_rand_range(0, 6)]);
    else {          /* (1736) the enemies read the hero's own concrete bank S[0x8c2400b8] (0x8c0fc748) */
        int v = pick_variant("Concrete", 2);
        if (v == 0) return;
        snprintf(name, sizeof(name), "Hero\\%sFootsWalkConcrete%d", walker(2), v);
    }
    int h = pos_audio_emitter_start(name, o->pos[0], o->pos[1] + (s30 ? 0.0f : 98.0f), o->pos[2],
                                    step_range_old() ? 150.0f : 300.0f, step_range_old() ? 1200.0f : 1000.0f, gain, 0, 1);
    static int lg = -1;
    if (lg < 0) lg = getenv("HH_FOOTSTEP_LOG") ? 1 : 0;
    if (lg) fprintf(stderr, "[steps] Gegner %d Schritt %s gain %.2f clip %s -> %s\n", slot, name, gain,
                    c->name, h >= 0 ? "playing" : "no sample");
}

void footsteps_tick(float moved, unsigned material, const float pos[3])
{
    if (moved <= 0.0f) { if (s_walked > FOOTSTEP_STRIDE * 0.5f) s_walked = FOOTSTEP_STRIDE * 0.5f; return; }
    s_walked += moved;
    /* HH_FOOTSTEP_TRACE=1: the distance counter and the material, every 30th moving frame */
    static int tr = -1, trn = 0;
    if (tr < 0) tr = getenv("HH_FOOTSTEP_TRACE") ? 1 : 0;
    if (tr && (trn++ % 30) == 0)
        fprintf(stderr, "[footsteps] moved %.1f walked %.1f material %u tier %d\n",
                moved, s_walked, material & 0xfu, s_tier_set ? s_tier[material & 0xfu] : -1);
    if (s_walked < FOOTSTEP_STRIDE) return;
    s_walked -= FOOTSTEP_STRIDE;

    play_step(material, pos, 0.8f);
}

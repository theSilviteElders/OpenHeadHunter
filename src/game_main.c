#include "hero_roll.h"
#include "hero_mine.h"
#include "hero_grenade.h"
#include "hero_crouch.h"
#include "asb_fire.h"
#include "end_credits.h"
#include "inventory.h"
#include "hit_record.h"
#include "game.h"
#include "map_hud.h"
#include "player_fire.h"
#include "footsteps.h"
#include "hero_stairs.h"
#include "crate_push.h"
#include "bike.h"
#include "hero_body.h"
#include "traffic.h"
#include "game_mode.h"
#include "camera_script.h"
#include "tracer.h"
#include "skidmark.h"
#include "race_track.h"
#include "hero_input.h"
#include "hero_target.h"
#include "hero_weapon.h"
#include "hero_aim_pose.h"
#include "hero_wall.h"

/* (792) ctx+0x290 != 0 -> ctx+0x240, the yaw to the locked object
 * (hero_turn.h); hero_target.c keeps the lock */

/* (1715) 0x8c106f10..0x8c106f24 is the only way into the turn block
 * (0x8c107064), and it needs ctx+0x328 == 0: with wall contact he never
 * turns to the target, he keeps his back to the wall.
 * HH_WALL_LOCK_TURN_OLD=1 = old: the trigger turned him to the wall. */
static int hero_wall_holds_yaw(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_WALL_LOCK_TURN_OLD"); old = (e && e[0] == '1'); }
    return !old && hero_wall_contact() > 0.0f;
}

static float lock_yaw;
static int hero_lock_yaw(const GameObject *pl, float *out)
{
    /* (1704) 0x8c1071a8: only with S[0x74] -- the gun up (ctx+0xfc > 0.5,
     * 0x8c103770; (1872) the port had 0.1) and X not held (0x8c103818).  A wall end gives a target
     * WITHOUT aiming; he must stay with his back to the wall then.
     * HH_LOCK_TURN_OLD=1 = any target turns him. */
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_LOCK_TURN_OLD"); old = (e && e[0] == '1'); }
    static int low = -1;                                   /* (1872) */
    if (low < 0) { const char *e = getenv("HH_AIM_TURN_OLD"); low = e && e[0] == '1'; }
    if (!old && (!(hero_run_factor() > (low ? 0.1f : 0.5f)) || hero_target_x_held())) return 0;
    if (hero_wall_holds_yaw()) return 0;
    int o = hero_target_locked();
    ObjectManager *mgr = objman_get_global();
    GameObject *t = (mgr && o >= 0 && o < mgr->count) ? mgr->slots[o] : NULL;
    if (!t || !pl) return 0;
    float dx = t->pos[0] - pl->pos[0], dz = t->pos[2] - pl->pos[2];
    if (dx * dx + dz * dz < 1.0f) return 0;
    if (hero_target_aim_angles(NULL, out, NULL)) return 1;   /* (1820) ctx+0x240 */
    *out = obj_yaw_for_direction(dx, dz);
    return 1;
}
#include "weapon_table.h"
#include "hero_input.h"
#include "glow_draw.h"
#include "head_look.h"
#include "hero_fall.h"
#include "hero_fuzz.h"
#include "hero_gait.h"
#include "root_motion.h"
#include "hero_turn.h"
#include "hero_wall.h"
#include "hero_action.h"
#include "adam3_finale.h"
#include "hero_stealth.h"
#include "obj_use.h"
#include "hero_trace.h"
#include "hero_hit.h"
#include "player_death.h"
#include "title_screen.h"
#include "vr_menu.h"
#include "licence_test.h"
#include "save_game.h"
#include "player_hp.h"
#include "object_type.h"
#include "ui_marker.h"
#include "pause_menu.h"
#include "objectives.h"
#include "document_db.h"
#include "document_screen.h"
#include "menu_options.h"
#include "anim_slot_check.h"
#include "obj_by_name.h"
#include "config.h"
#include <math.h>
#include "kamui2.h"
#include "shinobi.h"
#include "ahf_manager.h"
#include "ahf_fileio.h"
#include "aob_loader.h"
#include "paths.h"
#include "sh4math.h"
#include "camera.h"
#include "scene_manager.h"
#include "memory.h"
#include "object.h"
#include "asw_loader.h"
#include "agd_loader.h"
#include "enemy_nav.h"
#include "audio64.h"
#include "positional_audio.h"
#include "asb_vm.h"
#include "aquadome_fight.h"
#include "asb_level.h"
#include "spider_pool.h"
#include "spider_view.h"
#include "searchlight.h"
#include "glow_pool.h"
#include "decal.h"
#include "vr_status.h"
#include "shadow_volume.h"
#include "race_gate.h"
#include "avt_loader.h"
#include "ama_loader.h"
#include "morph_anim.h"
#include "follow_job.h"
#include "fmv_player.h"
#include "asset_index.h"
#include "fake_soldier.h"
#include "video_mode.h"
#include "hud_radar.h"
#include "debug_overlay.h"
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <string.h>
#include <strings.h>
#include <stddef.h>
#include <stdio.h>
#include <signal.h>

/* HH_AIM_TEST=1: hold the trigger throughout; "<from>:<to>": only in that
 * frame window (the lock is taken when the gun COMES UP, hero_target.h --
 * a trigger held through an opening cutscene never locks). */
static int hh_aim_test_now(void)
{
    static int mode = -1, from = 0, to = 0; static long fr = 0;
    if (mode < 0) { const char *e = getenv("HH_AIM_TEST"); mode = e ? 1 : 0;
                    if (e && strchr(e, ':') && sscanf(e, "%d:%d", &from, &to) == 2) mode = 2; }
    fr++;
    return mode == 1 || (mode == 2 && fr >= from && fr < to);
}

/* (1133) THE STRAFE MODE.  FUN_8c103172 0x8c103770..0x8c10384c: with the
 * gun up (ctx+0xfc > 0.5) the controller sets S[0x74] / ctx+0xb0 = 1 --
 * the stick in the body's axes, the body yaw held (or on the lock) -- and
 * the hero mixer FUN_8c10c266 0x8c10d0d6..0x8c10d290 plays the strafe rows
 * by the signs of the side share e8 (>= 0 right) and the forward share e4:
 *   right-forward 15 STRAFE_RIGHT_FORWARD    right-back 17 STRAFE_RIGHT_BACKWARD
 *   left-forward  14 STRAFE_LEFT_FORWARD     left-back  15 reversed
 * (the ctx+0xf0 crossfades to 14r / 17r and the 4/pi fold are not built;
 * the port picks by sector and crossfades).  Pure side (67.5..112.5 deg):
 * 16 STRAFE_RIGHT, reversed for the left -- JACK.AAD has no STRAFE_LEFT;
 * straight back WALK reversed.  HH_JACK_STRAFE=0 = alt. */
static float jack_strafe_dir[2];
static unsigned s_level_serial;      /* (1897) +1 with every level that ends */
static void hero_level_reset(void);
#include "acm_play.h"
static int g_level_main_script = -1;   /* (1880) the level's own .ASB among g_level_scripts, -1 = the only one */
/* (1947) X held: the second control scheme (hero_turn_tank_tick()).  Side turns
 * him on the spot, forward/back walks along his facing (0x8c103954..0x8c103980:
 * the raw stick, not the camera-relative one; ctx+0x224 = its forward value). */
static int   s_tank;
static float s_tank_side, s_tank_fwd;
static int jack_strafe_mode(void)
{
    if (hero_gait_on() && hero_gait_sign() < 0) return 1;                  /* (2049) */
    if (s_tank) return s_tank_fwd < 0.0f;      /* backwards = the strafe path at 180 degrees */
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_JACK_STRAFE"); on = !(e && e[0] == '0'); }
    /* 0x8c103798..0x8c10384c: X held (virtual key 4, S[0x6c]) lifts the mode
     * -- S[0x78], ctx+0xb0 = 0 -- unless the crouch key (key 1, S[0x70]) is
     * held too, which grants 5/G ticks of grace (ctx+0x218).  (1899) built and
     * measured: no effect, the crouch key stops him at once; left out. */
    return on && hero_run_factor() > 0.5f && !hero_crouch_active() && !hero_target_x_held();
}
/* (1868) crouched with the gun up he stays where he is: ctx+0x224 *= 1 -
 * ctx+0xfc (0x8c1046a4) and ctx+0xe8 = 0 (0x8c104642), and the stick does not
 * turn him either (S[0x74], 0x8c107110); a full push gets him up (1842).
 * Crouched on a wall he slides only where it ends (0x8c104634..0x8c104640).
 * HH_CROUCH_MOVE_OLD=1 = alt. */
static int crouch_move_old(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_CROUCH_MOVE_OLD"); old = e && e[0] == '1'; }
    return old;
}
static int jack_crouch_aim(void)
{
    return !crouch_move_old() && hero_crouch_active() && hero_run_factor() > 0.5f && !hero_target_x_held();
}
static const char *jack_strafe_clip(const GameObject *pl, int *rev)
{
    *rev = 0;
    float dx = jack_strafe_dir[0], dz = jack_strafe_dir[1];
    float m = sqrtf(dx * dx + dz * dz);
    if (m < 0.01f) return NULL;
    float y = pl->rot[1];
    float f = (dx * -sinf(y) + dz * -cosf(y)) / m;         /* forward share */
    float s = (dx * -cosf(y) + dz *  sinf(y)) / m;         /* side, > 0 = right (left = (cos y, -sin y), (1011)) */
    float a = atan2f(s, f) * 57.29578f;                    /* 0 ahead, + right */
    float aa = fabsf(a);
    if (aa <= 22.5f) return NULL;                          /* the walk */
    if (aa >= 157.5f) { *rev = 1; return "WALK"; }
    if (aa > 67.5f && aa < 112.5f) { *rev = a < 0.0f; return "STRAFE_RIGHT"; }
    if (a > 0.0f) return f >= 0.0f ? "STRAFE_RIGHT_FORWARD" : "STRAFE_RIGHT_BACKWARD";
    if (f >= 0.0f) return "STRAFE_LEFT_FORWARD";
    *rev = 1; return "STRAFE_RIGHT_FORWARD";
}

/* (1136) the hero's clip slot for a base name.  FUN_8c102100 (732) rewrites
 * the 16 stand/walk/cover slots with their _HW twins whenever the weapon
 * changes to type 4/5/6 (Mp5, Spas, MissileLauncher), so the mixer plays
 * WALK_HW where it reads "WALK".  weapon_clip_variant() had that since
 * (732); the clip choice never asked it.  HH_JACK_HW=0 = alt. */
/* (1385) THE SHARED GAIT PHASE.  The DC drives every gait clip (WALK, RUN
 * and their blend) from ONE phase, ctx+0x2c ((1065): frame = phase *
 * (count - 1)), so a WALK <-> RUN switch keeps its place in the stride.
 * While the hero stands -- stick 0 (S[0x25fc]), ctx+0xe8 = 0, steer
 * ctx+0xe0 = 0, ctx+0x37c = 0 (0x8c1051d0..0x8c105208) -- FUN_8c100bb4
 * presets it (ctx+0x2c and the previous value +0x30):
 *   ctx+0xe4 >= 0 -> 0.85, < 0 (backwards) -> 0.25;
 *   crouched (ctx+0x1fc): aim factor ctx+0xfc != 0 -> 0.6, else 0.3;
 *   wall contact (ctx+0x328): crouched 0.75, else 0.3.
 * So a walk starts at 85 % of the clip and the first step (at 0.1,
 * (1065)) falls a quarter cycle later.  The port started every gait clip
 * at frame 0.  Not built: the wall case (the port's wall walk is its own
 * clip branch).  HH_GAIT_PHASE_OLD=1 = alt. */
static int gait_clip_name(const GameObject *o, int ci)
{
    if (!o->anim || ci < 0 || ci >= o->anim->clip_count) return 0;
    const char *n = o->anim->clips[ci].name;
    return strncmp(n, "RUN", 3) == 0 || strstr(n, "WALK") != NULL || strncmp(n, "STRAFE", 6) == 0
        || strcmp(n, "CROUCH_WALL") == 0;            /* (1401) der geduckte Wandgang */
}
/* (1401) wall = ctx+0x328 (Wandkontakt): FUN_8c100bb4 prueft ihn ZULETZT
 * (0x8c100c0a..0x8c100c54) und ueberschreibt Richtung und Ducken --
 * geduckt 0.75 (0x8c100c48), sonst 0.3 (0x8c100c78).  HH_GAIT_WALL_OLD=1 = alt. */
static void gait_phase_apply_w(GameObject *o, int prev, float prev_t, int was_moving, int crouched, int wall);
static void gait_phase_apply(GameObject *o, int prev, float prev_t, int was_moving, int crouched)
{
    gait_phase_apply_w(o, prev, prev_t, was_moving, crouched, 0);
}
static void gait_phase_apply_w(GameObject *o, int prev, float prev_t, int was_moving, int crouched, int wall)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_GAIT_PHASE_OLD"); old = (e && e[0] == '1'); }
    if (getenv("HH_GAIT_PHASE_TRACE") && o->anim && o->anim_clip >= 0 && o->anim_clip < o->anim->clip_count) {
        static int n = 0; if (n++ < 6) fprintf(stderr, "[gait] Wechsel auf '%s'\n", o->anim->clips[o->anim_clip].name); }
    if (old || !gait_clip_name(o, o->anim_clip)) return;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    if (c->frame_count < 2 || c->fps <= 0) return;
    float p;
    const char *why;
    if (was_moving && prev != o->anim_clip && gait_clip_name(o, prev)) {
        const AoaClip *q = &o->anim->clips[prev];
        if (q->frame_count < 2 || q->fps <= 0) return;
        p = fmodf(prev_t * (float)q->fps, (float)q->frame_count) / (float)q->frame_count;
        if (p < 0.0f) p += 1.0f;
        if (hero_gait_on()) p = hero_gait_last_phase();       /* (1850) */
        why = "weiter";
    } else if (wall) {
        p = crouched ? 0.75f : 0.3f;                  why = crouched ? "Wand geduckt" : "Wand";
    } else if (crouched) {
        p = hero_run_factor() != 0.0f ? 0.6f : 0.3f;  why = "geduckt";
    } else {
        p = o->anim_reverse ? 0.25f : 0.85f;          why = o->anim_reverse ? "rueckwaerts" : "vorwaerts";
    }
    o->anim_time = (hero_gait_on() ? hero_gait_frac(c->name, c->frame_count, p, o->anim_reverse) : p) * (float)c->frame_count / (float)c->fps;   /* (1850) */
    static int said = 0;
    if (said < 12 && getenv("HH_GAIT_PHASE_TRACE")) {
        said++;
        fprintf(stderr, "[gait] %s: Phase %.3f (%s, Bild %.1f von %d)\n", c->name, p, why, p * c->frame_count, c->frame_count);
    }
}

static int jack_clip_index(const GameObject *pl, const char *base)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_JACK_HW"); on = !(e && e[0] == '0'); }
    char b[48];
    const char *name = on ? weapon_clip_variant(base, hero_weapon_current(), b, sizeof b) : base;
    for (int k = 0; pl->anim && k < pl->anim->clip_count; k++)
        if (strcasecmp(pl->anim->clips[k].name, name) == 0) return k;
    if (name != base)
        for (int k = 0; pl->anim && k < pl->anim->clip_count; k++)
            if (strcasecmp(pl->anim->clips[k].name, base) == 0) return k;
    return 0;
}

/* (1849) the way one cycle of a clip covers (POS2 slot 0), 0 = none */
static float jack_cycle_len(const GameObject *pl, const char *base)
{
    if (!pl || !pl->anim || pl->anim->clip_count <= 0) return 0.0f;
    float t[3];
    if (root_motion_clip_total(&pl->anim->clips[jack_clip_index(pl, base)], t) <= 0) return 0.0f;
    return sqrtf(t[0] * t[0] + t[2] * t[2]);
}

static volatile int g_save_screenshot_flag = 0;
static void sig_usr1(int s) { (void)s; g_save_screenshot_flag = 1; }
/* SIGUSR2 mirrors the T key, so an A/B series can be captured in ONE run.
 * That matters: the level scene's camera and spawn vary between runs, so
 * comparing screenshots from separate processes measures that variance, not
 * the filter (measured: the two extremes differed LESS than adjacent modes). */
static volatile int g_filter_toggle_flag = 0;
static void sig_usr2(int s) { (void)s; g_filter_toggle_flag = 1; }

// Scene context — mirrors the `param_1` layout in FUN_8c11eca4
typedef struct {
    uint32_t flags[0x100];
} SceneContext;

static SceneContext g_scene;

static int g_scene_inited = 0;
static int g_running = 0;

// AHF archives to cycle through.
//
// This is only the *seed* now: ahf_catalog_build() keeps these at their
// original indices (index 5 = HERO.AHF is hardcoded below, and
// headhunter.cfg persists an ahf_index) and appends every other .AHF it
// finds on disk. The hand-maintained list covered 31 of the 81 shipped
// archives, which is why the LICENCE_* scripts -- the only callers of
// API[287]/create_screen_text -- could never run.
static const char *g_ahf_seed[] = {
    "HEADHUNTER.AHF",
    "MAINMENU.AHF",
    "VRMENU.AHF",
    "HIGHPOLY.AHF",
    "INTERMISSION.AHF",
    "HERO.AHF",
    "ENEMIES.AHF",
    "BEACHAREA.AHF",
    "FACTORYAREA.AHF",
    "RACE.AHF",
    "ANGELA_F1.AHF",
    // Level-specific archives (ASW + textures bundled together)
    "S05_LAB.AHF",
    "S22_GS.AHF",
    "S27_HQ_1.AHF",
    "S27_HQ_2.AHF",
    "S27_HQ_3.AHF",
    "S28_30_HQ_4.AHF",
    "S37_39_MALL_MF.AHF",
    "S37_39_MALL_BAS.AHF",
    "S37_39_MALL_GAR.AHF",
    "S37_39_MALL_SEWER.AHF",
    "S37_39_MALL_SF.AHF",
    "S37_39_MALL_SHOP.AHF",
    "S37_39_MALL_STAIRS.AHF",
    "S41_46_BANK.AHF",
    "S47_FA.AHF",
    "S48_HQ_1.AHF",
    "S48_HQ_2.AHF",
    "S48_HQ_3.AHF",
    "S48_HQ_4.AHF",
    "S52_BOMB_SEWER_1.AHF",
};
static const char **g_ahf_list  = g_ahf_seed;
static int          g_ahf_count = sizeof(g_ahf_seed) / sizeof(g_ahf_seed[0]);
static int g_current_ahf = 0;

// Swap the seed for the on-disk catalog. Called from both init paths; the
// seed stays in effect if nothing is found, so a missing dump still browses.
static void ensure_ahf_catalog(void)
{
    static int done = 0;
    if (done) return;
    done = 1;

    int n = ahf_catalog_build(g_ahf_seed, (int)(sizeof(g_ahf_seed) / sizeof(g_ahf_seed[0])));
    if (n <= 0) return;

    g_ahf_list  = ahf_catalog_entries();
    g_ahf_count = n;
    printf("[ahf] catalog: %d archives (%d seeded, %d discovered)\n",
           n, (int)(sizeof(g_ahf_seed) / sizeof(g_ahf_seed[0])),
           n - (int)(sizeof(g_ahf_seed) / sizeof(g_ahf_seed[0])));
}

/* (1796) is there an archive for this level name ("S27_HQ_1")? */
int game_level_exists(const char *name)
{
    size_t dl = strlen(name);
    for (int i = 0; i < g_ahf_count; i++) {
        const char *n = g_ahf_list[i];
        if (strncasecmp(n, name, dl) == 0 && (n[dl] == 0 || strcasecmp(n + dl, ".AHF") == 0)) return 1;
    }
    return 0;
}

// Render modes
enum { RENDER_PVR_GRID = 0, RENDER_AOB, RENDER_COMBINED };

static Camera g_cam;

// --- Combined browser entry list ---
#define MAX_SCENE_BROWSER 2048
typedef enum { ENTRY_PVR, ENTRY_AOB } BrowserEntryType;
typedef struct {
    BrowserEntryType type;
    char name[64];
    char path[256];          // AHF path (for AOB)
    uint32_t vram;           // VRAM handle (for PVR)
} BrowserEntry;

static BrowserEntry g_entries[MAX_SCENE_BROWSER];
static int g_entry_count = 0;
static int g_page = 0;
static int g_cursor = 0;     // cursor within current page
static int g_grid_cols = 6;
static int g_grid_rows = 5;
static int g_tiles_per_page = 0;

static int g_render_mode = RENDER_PVR_GRID;
static int g_jack_view = 0; // J loaded JACK.AOB — render cached model directly
static int g_show_bones = 0; // B toggles bone hierarchy overlay

// Used by post-render hook to draw bones after context flush, before swap
static const AOBModel *g_bone_draw_model = NULL;

// Browser scene animation state (for single AOB viewer mode)
static AoaAnim *g_browser_anim = NULL;
static float g_browser_anim_time = 0;
static int g_browser_anim_playing = 0;
static char g_browser_anim_path[256] = "";

// Cached AOB model for the browser viewer (avoid reloading every frame)
// Multi-slot AOB model cache for browser viewer (avoids reloading every frame)
#define AOB_CACHE_SIZE 48
static struct {
    char path[256];
    AOBModel *model;
} g_aob_cache[AOB_CACHE_SIZE];

// Quaternion SLERP and keyframe-to-matrix (local copies of object.c statics)
static void browser_slerp_q(float *qx, float *qy, float *qz, float *qw,
                             float ax, float ay, float az, float aw,
                             float bx, float by, float bz, float bw, float t)
{
    float dot = ax*bx + ay*by + az*bz + aw*bw;
    float cx = bx, cy = by, cz = bz, cw = bw;
    if (dot < 0) { dot = -dot; cx = -cx; cy = -cy; cz = -cz; cw = -cw; }
    if (dot > 0.9999f) {
        *qx = ax + t*(cx - ax);
        *qy = ay + t*(cy - ay);
        *qz = az + t*(cz - az);
        *qw = aw + t*(cw - aw);
        float inv = 1.0f / sqrtf((*qx)*(*qx) + (*qy)*(*qy) + (*qz)*(*qz) + (*qw)*(*qw));
        *qx *= inv; *qy *= inv; *qz *= inv; *qw *= inv;
        return;
    }
    float theta = acosf(dot);
    float sin_t = sinf(theta);
    float s0 = sinf((1-t)*theta) / sin_t;
    float s1 = sinf(t*theta) / sin_t;
    *qx = ax*s0 + cx*s1;
    *qy = ay*s0 + cy*s1;
    *qz = az*s0 + cz*s1;
    *qw = aw*s0 + cw*s1;
}

static void browser_kf_to_matrix(float *m, const AoaBoneKeyframe *kf)
{
    float x = kf->qx, y = kf->qy, z = kf->qz, w = kf->qw;
    float xx = x*x, yy = y*y, zz = z*z;
    float xy = x*y, xz = x*z, yz = y*z;
    float wx = w*x, wy = w*y, wz = w*z;
    m[0] = 1 - 2*(yy + zz);
    m[1] = 2*(xy - wz);
    m[2] = 2*(xz + wy);
    m[3] = kf->tx;
    m[4] = 2*(xy + wz);
    m[5] = 1 - 2*(xx + zz);
    m[6] = 2*(yz - wx);
    m[7] = kf->ty;
    m[8] = 2*(xz - wy);
    m[9] = 2*(yz + wx);
    m[10] = 1 - 2*(xx + yy);
    m[11] = kf->tz;
}

// browser_mul_3x4: compose in ROW-VECTOR order -- `a` applied first, `b`
// second, so v' = (v x a) x b.  Must stay identical to aob_loader.c's
// mul_3x4 (and object.c's copy); see aob_loader.c for the derivation of why
// this is row-vector and not the transposed form that used to be here.
static void browser_mul_3x4(float out[12], const float a[12], const float b[12])
{
    out[0]  = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1]  = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2]  = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[4]  = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5]  = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6]  = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    out[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    out[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    out[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
}

// Apply browser animation state to an AOBModel (bone matrices only, no object wrapper)
static void browser_update_anim_model(AOBModel *model, float dt)
{
    if (!g_browser_anim_playing || !g_browser_anim || !model)
        return;
    if (g_browser_anim->clip_count <= 0) return;
    AoaClip *clip = &g_browser_anim->clips[0];
    if (!clip->keyframes || clip->frame_count <= 0 || clip->bone_count <= 0) return;

    g_browser_anim_time += dt;
    float frame_float = g_browser_anim_time * clip->fps;
    int frame_a = (int)frame_float;
    int frame_b = frame_a + 1;
    float frac = frame_float - frame_a;

    if (frame_a >= clip->frame_count) {
        frame_a = 0;
        frame_b = 1;
        g_browser_anim_time = 0;
    }
    if (frame_b >= clip->frame_count) frame_b = frame_a;

    int bone_count = clip->bone_count;
    if (bone_count > model->node_count) bone_count = model->node_count;

    for (int bi = 0; bi < bone_count; bi++) {
        int idx_a = bi * clip->frame_count + frame_a;
        int idx_b = bi * clip->frame_count + frame_b;
        AoaBoneKeyframe *ka = &clip->keyframes[idx_a];
        AoaBoneKeyframe *kb = &clip->keyframes[idx_b];

        float len = ka->qx*ka->qx + ka->qy*ka->qy + ka->qz*ka->qz + ka->qw*ka->qw;
        if (len < 0.001f) continue;

        AoaBoneKeyframe interp;
        if (frame_a == frame_b || frac < 0.001f) {
            interp = *ka;
        } else {
            interp.tx = ka->tx + frac * (kb->tx - ka->tx);
            interp.ty = ka->ty + frac * (kb->ty - ka->ty);
            interp.tz = ka->tz + frac * (kb->tz - ka->tz);
            browser_slerp_q(&interp.qx, &interp.qy, &interp.qz, &interp.qw,
                    ka->qx, ka->qy, ka->qz, ka->qw,
                    kb->qx, kb->qy, kb->qz, kb->qw, frac);
        }

        browser_kf_to_matrix(model->nodes[bi].local_matrix, &interp);
    }
}

// Recompute world transforms for a model's bone hierarchy (standalone, no GameObject)
static void browser_update_bone_world(AOBModel *model)
{
    if (!model) return;
    for (int ni = 0; ni < model->node_count; ni++) {
        AOBNode *n = &model->nodes[ni];
        if (n->parent < 0) {
            memcpy(n->world_matrix, n->local_matrix, sizeof(float) * 12);
        } else {
            AOBNode *parent = &model->nodes[n->parent];
            browser_mul_3x4(n->world_matrix, n->local_matrix, parent->world_matrix);
        }
    }
    aob_bone_table_sync(model);
}

static void browser_clear_aob_cache(void)
{
    for (int i = 0; i < AOB_CACHE_SIZE; i++) {
        if (g_aob_cache[i].model) {
            free(g_aob_cache[i].model);
            g_aob_cache[i].model = NULL;
        }
        g_aob_cache[i].path[0] = '\0';
    }
}

static AOBModel *browser_get_aob(const char *path)
{
    if (!path) return NULL;
    // Search existing slots
    for (int i = 0; i < AOB_CACHE_SIZE; i++) {
        if (g_aob_cache[i].model && strcmp(g_aob_cache[i].path, path) == 0)
            return g_aob_cache[i].model;
    }
    // Load into first free slot
    for (int i = 0; i < AOB_CACHE_SIZE; i++) {
        if (!g_aob_cache[i].model) {
            AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
            if (m && aob_load(path, m)) {
                aob_bind_textures(m);
                strncpy(g_aob_cache[i].path, path, sizeof(g_aob_cache[i].path) - 1);
                g_aob_cache[i].model = m;
                return m;
            }
            aob_morph_free(m); free(m);
            return NULL;
        }
    }
    // All slots full — replace slot 0 (oldest)
    if (g_aob_cache[0].model) {
        free(g_aob_cache[0].model);
        g_aob_cache[0].model = NULL;
    }
    g_aob_cache[0].path[0] = '\0';
    AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
    if (m && aob_load(path, m)) {
        aob_bind_textures(m);
        strncpy(g_aob_cache[0].path, path, sizeof(g_aob_cache[0].path) - 1);
        g_aob_cache[0].model = m;
        return m;
    }
    aob_morph_free(m); free(m);
    return NULL;
}

static void cache_browser_list(void)
{
    int ahf_count = game_ahf_entry_count();
    int pvr_idx = 0;
    g_entry_count = 0;

    for (int i = 0; i < ahf_count && g_entry_count < MAX_SCENE_BROWSER; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int len = strlen(path);
        if (len < 5) continue;

        if (strcasecmp(path + len - 4, ".PVR") == 0) {
            kmyTextureLoadFromAhf(path);
            uint32_t vram = kmyGetCachedTextureVRAM(pvr_idx);
            if (vram) {
                BrowserEntry *e = &g_entries[g_entry_count++];
                e->type = ENTRY_PVR;
                e->vram = vram;
                const char *slash = strrchr(path, '\\');
                const char *base = slash ? slash + 1 : path;
                strncpy(e->name, base, sizeof(e->name) - 1);
            }
            pvr_idx++;
        } else if (strcasecmp(path + len - 4, ".AOB") == 0) {
            BrowserEntry *e = &g_entries[g_entry_count++];
            e->type = ENTRY_AOB;
            e->vram = 0;
            strncpy(e->path, path, sizeof(e->path) - 1);
            const char *slash = strrchr(path, '\\');
            const char *base = slash ? slash + 1 : path;
            strncpy(e->name, base, sizeof(e->name) - 1);
        }
    }

    g_tiles_per_page = g_grid_cols * g_grid_rows;
    fprintf(stderr, "[scene] Cached %d browser entries (%d per page)\n",
            g_entry_count, g_tiles_per_page);
}

static int browser_entry_count(BrowserEntryType type)
{
    if (type < 0) return g_entry_count;
    int count = 0;
    for (int i = 0; i < g_entry_count; i++)
        if (g_entries[i].type == type) count++;
    return count;
}

static int browser_entry_index(BrowserEntryType type, int nth)
{
    int found = 0;
    for (int i = 0; i < g_entry_count; i++) {
        if (g_entries[i].type == type) {
            if (found == nth) return i;
            found++;
        }
    }
    return -1;
}

static void reload_ahf(int index)
{
    if (index < 0 || index >= g_ahf_count) return;
    game_ahf_close();
    kmyTextureCacheClear();
    browser_clear_aob_cache();
    g_entry_count = 0;
    g_page = 0;
    g_cursor = 0;
    char buf[256];
    snprintf(buf, sizeof(buf), "Headhunter PC [%s]", g_ahf_list[index]);
    kmySetWindowTitle(buf);
    char load_name[256];
    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[index]);
    if (!game_ahf_load(load_name)) {
        fprintf(stderr, "[scene] Failed to load %s\n", g_ahf_list[index]);
        kmySetWindowTitle("Headhunter PC");
        return;
    }
    cache_browser_list();
}

// --- Stub implementations (declarations from game.h) ---

int FUN_8c11fdda(void *a, int b, int c, int d, int e, int f, int g, void *h, int i)
{
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;
    return 1;
}
void FUN_8c159fc0(void *a) { (void)a; }
void FUN_8c159e20(void *a) { (void)a; }
void FUN_8c11ff4c(void *a, float *b) { (void)a;(void)b; }
void FUN_8c0e4006(void) {}
void FUN_8c15a220(void *a) { (void)a; }
void FUN_8c15a3c0(void *a) { (void)a; }
void FUN_8c016df8(void)
{
    // Set projection FOV based on TV region flag.
    // Original Dreamcast code: DAT_8c149f5c == 0 → 50° (PAL), else → 60° (NTSC).
    // Also wrote to DAT_8c147b28-44 globals used by the PVR hardware renderer.
    // On PC we update the active camera instead.
    static int prev_flag = -1;
    if (DAT_8c149f5c != prev_flag) {
        Camera *cam = camera_get_active();
        if (cam) {
            float fov_deg = DAT_8c149f5c ? 60.0f : 50.0f;
            camera_set_perspective(cam, fov_deg * 3.14159f / 180.0f,
                                   cam->aspect, cam->near_clip, cam->far_clip);
        }
        prev_flag = DAT_8c149f5c;
    }
}
int  FUN_8c11ec78(void *a, int i) { (void)a;(void)i; return 0; }
int  FUN_8c11fe12(void *a, int i) { (void)a;(void)i; return 0; }
void FUN_8c11fe2e(void *a, int i, void *b, int s, int x, int y)
    { (void)a;(void)i;(void)b;(void)s;(void)x;(void)y; }
void FUN_8c15f1a6(void *b, int s) { (void)b;(void)s; }
void FUN_8c122784(void *a, void *b, int s) { (void)a;(void)b;(void)s; }
void FUN_8c11e482(void *a) { (void)a; }
int  FUN_8c11fef2(void *a) { (void)a; return 1; }
int  FUN_8c11fed4(void *a) { (void)a; return 1; }
void FUN_8c11ec14(void *a, int i) { (void)a;(void)i; }

void FUN_8c11eca4(uint32_t *ctx, void (*callback)(uint32_t*))
{
    // --- Audio buffer computation (original Ghidra lines 74-310) ---
    int w   = (int)ctx[3];
    int h   = (int)ctx[4];
    int st  = (w + 15) & ~15;       // 16-byte aligned stride
    float r = w >= h ? (float)w / (float)h : (float)h / (float)w;

    _DAT_8c30f724 = (uint32_t)((float)st * r * 0.5f + 0.5f);
    _DAT_8c30f728 = (uint32_t)((float)st * r * 0.5f + 0.5f);
    _DAT_8c30f72c = (uint32_t)((float)st * r * 0.5f + 0.5f);
    _DAT_8c30f730 = (uint32_t)((float)st * (float)h * 0.125f + 0.5f);
    // --- end audio buf section ---

    void *scene_ctx = (void*)(intptr_t)ctx[2];
    ctx[0xcf] = 1;  // running flag

    // Main render loop — delegates to our existing scene system.
    // On Dreamcast this loop constructed TA command buffers, issued QACR
    // store-queue burst writes, and drove AICA audio DMA from circular
    // buffers; all of that is handled by kamui2/audio64/SDL on PC.
    do {
        if (ctx[0xcf] == 0) break;

        int ready = FUN_8c11fdda(scene_ctx, 0, 0, 0, w, h, 0x280,
                                 &ctx[ctx[0x3c] * 8 + 0x49], 2);
        ctx[0x3c] = (ctx[0x3c] + 1) & 1;

        if (ready) {
            game_main_loop();
            FUN_8c016df8();
        }

        // Scene object processing (audio DMA on DC — stubbed for now)
        for (uint32_t i = 0; i < ctx[7]; i++) {
            if (!FUN_8c11ec78(ctx, (int)i)) continue;
            FUN_8c11fe12(scene_ctx, (int)i);
            // original body: AICA circular-buffer DMA via FUN_8c122784
        }

        FUN_8c11e482(ctx);
        if (callback) callback(ctx);
        while (!FUN_8c11fef2(scene_ctx)) {}
    } while (FUN_8c11fed4(scene_ctx));

    // Cleanup all objects
    for (uint32_t i = 0; i < ctx[7]; i++) {
        if (FUN_8c11ec78(ctx, (int)i))
            FUN_8c11ec14(ctx, (int)i);
    }
}

// ================================================================
// Browser Scene — wraps the original texture/AHF/AOB browser
// ================================================================

static int browser_prev_tab = 0, browser_prev_left = 0, browser_prev_right = 0;
static int browser_prev_space = 0, browser_prev_r = 0, browser_prev_l = 0, browser_prev_j = 0, browser_prev_b = 0;
static int browser_prev_p = 0;
static int browser_prev_f1 = 0;
static uint32_t browser_gp_prev_buttons = 0;
static int browser_cam_inited = 0;

static void browser_post_render_hook(void); // forward decl

static int browser_scene_init(void)
{
    memset(&g_scene, 0, sizeof(g_scene));
    g_scene.flags[7] = 64;
    g_scene.flags[3] = 640;
    g_scene.flags[4] = 480;
    g_scene.flags[0xcf] = 1;
    g_scene.flags[0x7d + 1] = 0x00008000;

    // Compute audio buffer sizes from display dims (mirrors FUN_8c11eca4 init)
    {
        int w = (int)g_scene.flags[3], h = (int)g_scene.flags[4];
        int st = (w + 15) & ~15;
        float r = w >= h ? (float)w / (float)h : (float)h / (float)w;
        _DAT_8c30f724 = (uint32_t)((float)st * r * 0.5f + 0.5f);
        _DAT_8c30f728 = (uint32_t)((float)st * r * 0.5f + 0.5f);
        _DAT_8c30f72c = (uint32_t)((float)st * r * 0.5f + 0.5f);
        _DAT_8c30f730 = (uint32_t)((float)st * (float)h * 0.125f + 0.5f);
    }

    ensure_ahf_catalog();
    g_current_ahf = g_config.ahf_index;
    if (g_current_ahf < 0 || g_current_ahf >= g_ahf_count) g_current_ahf = 0;
    reload_ahf(g_current_ahf);

    camera_init(&g_cam);
    camera_set_active(&g_cam);
    camera_set_type(&g_cam, CAMERA_FOLLOW);
    {
        float fov = g_config.fov_degrees * 3.14159f / 180.0f;
        camera_set_perspective(&g_cam, fov, 640.0f/480.0f, 1.0f, 1000.0f);
    }
    browser_cam_inited = 1;

    kmySetPostRenderHook(browser_post_render_hook);

    return 1;
}

// Track dt for browser animation (render doesn't get dt, but update does)
static float g_last_browser_dt = 0;

// Load matching AOA animation for a browser AOB path
static void browser_load_aoa_for_path(const char *aob_path)
{
    if (!aob_path) return;
    // Build AOA path from AOB path (replace extension)
    char aoa_path[256];
    strncpy(aoa_path, aob_path, sizeof(aoa_path) - 1);
    char *dot = strrchr(aoa_path, '.');
    if (!dot) return;

    // Skip if already loaded
    if (strcmp(g_browser_anim_path, aoa_path) == 0) return;

    // Free old animation
    if (g_browser_anim) {
        aoa_anim_free(g_browser_anim);
        free(g_browser_anim);
        g_browser_anim = NULL;
    }
    g_browser_anim_path[0] = '\0';

    // Try .AOA first, then .AIA
    strcpy(dot, ".AOA");
    g_browser_anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
    if (g_browser_anim && aoa_parse(aoa_path, g_browser_anim) != 0) {
        aoa_anim_free(g_browser_anim);
        free(g_browser_anim);
        g_browser_anim = NULL;
        strcpy(dot, ".AIA");
        g_browser_anim = (AoaAnim *)calloc(1, sizeof(AoaAnim));
        if (g_browser_anim && aoa_parse(aoa_path, g_browser_anim) != 0) {
            aoa_anim_free(g_browser_anim);
            free(g_browser_anim);
            g_browser_anim = NULL;
        }
    }

    if (g_browser_anim) {
        strncpy(g_browser_anim_path, aoa_path, sizeof(g_browser_anim_path) - 1);
        g_browser_anim_time = 0;
        g_browser_anim_playing = 1;
        fprintf(stderr, "[browser] Loaded anim: %s (%d clips)\n",
                aoa_path, g_browser_anim->clip_count);
    }
}

/* (2055) The list widget FUN_8c11dca0 takes the stick and the cross: up =
 * inputs 9 / 13, down = 10 / 14 (0x8c11de60..0x8c11df3a).  Game Over and the
 * licence lists only had the stick.  HH_LIST_CROSS_OLD=1 = old. */
static int list_cross(int button)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_LIST_CROSS_OLD"); old = e && e[0] == '1'; }
    return !old && (g_input.gp_buttons & ((uint32_t)1u << button)) != 0;
}

static int browser_scene_update(float dt)
{
    g_last_browser_dt = dt;

    /* Gamepad button edge detection */
    uint32_t gp_pressed = g_input.gp_buttons & ~browser_gp_prev_buttons;
    browser_gp_prev_buttons = g_input.gp_buttons;
#define GP_BTN(b) ((uint32_t)1u << (b))

    if (g_input.keys[SDL_SCANCODE_L] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_START))) {
        if (!browser_prev_l) {
            int cur = scene_get_current();
            int next = (cur == SCENE_BROWSER) ? SCENE_LEVEL : SCENE_BROWSER;
            scene_set(next);
            fprintf(stderr, "[scene] Switched to %s\n", scene_get_name(next));
        }
        browser_prev_l = 1;
    } else {
        browser_prev_l = 0;
    }

    if (g_input.keys[SDL_SCANCODE_R]) {
        if (!browser_prev_r) {
            g_render_mode = (g_render_mode + 1) % 3;
            g_cursor = 0;
            g_jack_view = 0;
            g_browser_anim_path[0] = '\0';
            const char *names[] = {"PVR Grid", "AOB Viewer", "Combined"};
            fprintf(stderr, "[scene] Mode: %s\n", names[g_render_mode]);
        }
        browser_prev_r = 1;
    } else {
        browser_prev_r = 0;
    }

    if (g_input.keys[SDL_SCANCODE_SPACE] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_LEFTSHOULDER))) {
        if (!browser_prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[scene] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            reload_ahf(g_current_ahf);
            g_render_mode = RENDER_PVR_GRID;
            g_jack_view = 0;
            g_browser_anim_path[0] = '\0';

        }
        browser_prev_space = 1;
    } else {
        browser_prev_space = 0;
    }

    // J — load JACK.AOB from HERO.AHF for bone hierarchy inspection
    if (g_input.keys[SDL_SCANCODE_J]) {
        if (!browser_prev_j) {
            int saved_ahf = g_current_ahf;
            char load_name[256];
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[5]); // HERO.AHF
            if (game_ahf_load(load_name)) {
                g_current_ahf = 5;
                AOBModel *jack_model = browser_get_aob("OBJECT\\JACK\\JACKHALFACTION.AOB");
                if (jack_model) {
                    /* JACKHALFACTION.AOB bundles every weapon Jack can ever carry as
                     * submeshes (see AGENTS.md); the real game hides them all via an
                     * ASB script call this raw inspection path never runs, so without
                     * this they'd all render at once (the "starburst" look). Name list
                     * ground-truthed from API[613] (FUN_8c02ad24, see todo.md) -- not
                     * all weapon submeshes use a Wp_/WP_ prefix. */
                    aob_set_surfaces_visible_by_prefix(jack_model, "Wp_", 0);
                    aob_set_surfaces_visible_by_prefix(jack_model, "WP_", 0);
                    aob_set_surfaces_visible_by_prefix(jack_model, "DesertEagle01", 0);
                    aob_set_surfaces_visible_by_prefix(jack_model, "MainWeapon", 0);
                    aob_set_surfaces_visible_by_prefix(jack_model, "Black_Guardian", 0);
                    aob_set_surfaces_visible_by_prefix(jack_model, "Flame", 0);
                    hero_weapon_reset();   /* (795) */
                }
                snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[saved_ahf]);
                game_ahf_load(load_name);
                g_current_ahf = saved_ahf;
                g_render_mode = RENDER_AOB;
                g_jack_view = 1;
                g_browser_anim_path[0] = '\0';
                fprintf(stderr, "[browser] JACKHALFACTION.AOB loaded for inspection\n");
            }
        }
        browser_prev_j = 1;
    } else {
        browser_prev_j = 0;
    }

    // B — toggle bone hierarchy overlay (AOB viewer only)
    if (g_input.keys[SDL_SCANCODE_B]) {
        if (!browser_prev_b) {
            g_show_bones = !g_show_bones;
            fprintf(stderr, "[browser] Bones %s\n", g_show_bones ? "ON" : "OFF");
        }
        browser_prev_b = 1;
    } else {
        browser_prev_b = 0;
    }

    // P — save screenshot (also SIGUSR1, for scripted testing)
    if (g_filter_toggle_flag) {
        g_filter_toggle_flag = 0;
        kmySetFilterOverride((kmyGetFilterOverride() + 1) % 3);
    }
    if (g_save_screenshot_flag) {
        g_save_screenshot_flag = 0;
        /* Fixed name so scripted captures stay predictable; the directory
         * comes from headhunter.cfg's screenshot_dir (default /tmp). */
        char shot[512];
        paths_output_file("screenshot", "hh_shot.ppm", shot, sizeof(shot));
        kmySaveScreenshot(shot);
    }
    if (g_input.keys[SDL_SCANCODE_P]) {
        if (!browser_prev_p) {
            kmySaveScreenshotNumbered();
        }
        browser_prev_p = 1;
    } else {
        browser_prev_p = 0;
    }

    // F1 — toggle debug overlay (entity inspector, script trace, draw-call stats)
    if (g_input.keys[SDL_SCANCODE_F1]) {
        if (!browser_prev_f1) {
            debug_overlay_toggle();
            fprintf(stderr, "[browser] Debug overlay %s\n", debug_overlay_enabled() ? "ON" : "OFF");
        }
        browser_prev_f1 = 1;
    } else {
        browser_prev_f1 = 0;
    }

    int display_count;
    switch (g_render_mode) {
    case RENDER_PVR_GRID: display_count = browser_entry_count(ENTRY_PVR); break;
    case RENDER_AOB:      display_count = browser_entry_count(ENTRY_AOB); break;
    default:              display_count = g_entry_count; break;
    }

    if (g_render_mode == RENDER_AOB) {
        if (g_input.mouse_buttons & (1 << SDL_BUTTON_LEFT)) {
            camera_orbit(&g_cam, g_input.mouse_dx * 0.005f, g_input.mouse_dy * 0.005f);
        }
        if (g_input.mouse_dy != 0 && !(g_input.mouse_buttons & (1 << SDL_BUTTON_LEFT))) {
            camera_dolly(&g_cam, -g_input.mouse_dy * 0.1f);
        }
        /* Right stick — orbit */
        if (g_input.gp_right_x != 0.0f || g_input.gp_right_y != 0.0f)
            camera_orbit(&g_cam, g_input.gp_right_x * 2.0f * dt, g_input.gp_right_y * 2.0f * dt);
        /* Triggers — zoom */
        {
            float trig = g_input.gp_trigger_r - g_input.gp_trigger_l;
            if (trig != 0.0f)
                camera_dolly(&g_cam, trig * g_cam.distance * 3.0f * dt);
        }

        if (g_input.keys[SDL_SCANCODE_RIGHT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))) {
            if (!browser_prev_right && display_count > 0) {
                g_cursor = (g_cursor + 1) % display_count;
                g_jack_view = 0;
                g_browser_anim_path[0] = '\0';
            }
            browser_prev_right = 1;
        } else if (g_input.keys[SDL_SCANCODE_LEFT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_LEFT))) {
            if (!browser_prev_left && display_count > 0) {
                g_cursor = (g_cursor - 1 + display_count) % display_count;
                g_jack_view = 0;
                g_browser_anim_path[0] = '\0';
            }
            browser_prev_left = 1;
        } else {
            browser_prev_right = 0;
            browser_prev_left = 0;
        }

        // Advance animation in AOB viewer mode
        if (!g_jack_view && g_render_mode == RENDER_AOB) {
            int aob_count = browser_entry_count(ENTRY_AOB);
            if (aob_count > 0 && g_cursor < aob_count) {
                int ai = browser_entry_index(ENTRY_AOB, g_cursor);
                if (ai >= 0) {
                    browser_load_aoa_for_path(g_entries[ai].path);
                    AOBModel *model = browser_get_aob(g_entries[ai].path);
                    if (model) {
                        browser_update_anim_model(model, g_last_browser_dt);
                        browser_update_bone_world(model);
                    }
                }
            }
        }
    } else {
        int pages = (display_count + g_tiles_per_page - 1) / g_tiles_per_page;
        if (g_input.keys[SDL_SCANCODE_TAB] || g_input.keys[SDL_SCANCODE_RIGHT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))) {
            if (!browser_prev_tab && !browser_prev_right && pages > 0) {
                g_page = (g_page + 1) % pages;
                fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
            }
            browser_prev_tab = g_input.keys[SDL_SCANCODE_TAB];
            browser_prev_right = g_input.keys[SDL_SCANCODE_RIGHT];
        } else if (g_input.keys[SDL_SCANCODE_LEFT]
                || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_LEFT))) {
            if (!browser_prev_left && pages > 0) {
                g_page = (g_page - 1 + pages) % pages;
                fprintf(stderr, "[scene] Page %d/%d\n", g_page + 1, pages);
            }
            browser_prev_left = 1;
        } else {
            browser_prev_tab = 0; browser_prev_left = 0; browser_prev_right = 0;
        }
    }

#undef GP_BTN
    return 1;
}

static void browser_draw_placeholder(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t header[8] = {0};
    header[0] = (1 << 3);
    kmStartStrip(NULL, header);
    kmySubmitVertex((float)x,    (float)y,    0, 0, 0, r, g, b, 255);
    kmySubmitVertex((float)(x+w),(float)y,    0, 1, 0, r, g, b, 255);
    kmySubmitVertex((float)x,    (float)(y+h),0, 0, 1, r, g, b, 255);
    kmySubmitVertex((float)(x+w),(float)(y+h),0, 1, 1, r, g, b, 255);
    uint32_t sd[8];
    memset(sd, 0, sizeof(sd));
    sd[2] = 0x00200000;
    sd[6] = 0x00000000;
    sd[7] = 0;
    kmChangeStripTextureSurface(g_scene.flags + 0x7d, 0, sd);
    kmContinuePass((int*)(g_scene.flags + 1));
}

// Post-render hook — bone overlay + AOB thumbnails after context flush, before swap
static void browser_post_render_hook(void)
{
    // --- Bone hierarchy overlay ---
    if (g_show_bones && g_bone_draw_model)
        aob_draw_bones(g_bone_draw_model);

    debug_overlay_draw();

    // --- AOB thumbnails in combined-mode grid ---
    if (g_render_mode != RENDER_COMBINED) return;

    int tile_w = 80, tile_h = 60, gap_x = 16, gap_y = 24;
    int grid_w = g_grid_cols * (tile_w + gap_x) - gap_x;
    int grid_h = g_grid_rows * (tile_h + gap_y) - gap_y;
    int ox = (640 - grid_w) / 2;
    int oy = (480 - grid_h) / 2 + 20;

    int pages = (g_entry_count + g_tiles_per_page - 1) / g_tiles_per_page;
    if (pages == 0) return;
    if (g_page >= pages) return;
    int start = g_page * g_tiles_per_page;

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    // Save viewport, we'll restore at end
    GLint old_vp[4];
    glGetIntegerv(GL_VIEWPORT, old_vp);

    for (int i = 0; i < g_tiles_per_page && (start + i) < g_entry_count; i++) {
        int entry_idx = start + i;
        if (entry_idx < 0) continue;
        BrowserEntry *e = &g_entries[entry_idx];
        if (e->type != ENTRY_AOB) continue;

        int col = i % g_grid_cols;
        int row = i / g_grid_cols;
        int tx = ox + col * (tile_w + gap_x);
        int ty = oy + row * (tile_h + gap_y);

        AOBModel *model = browser_get_aob(e->path);
        if (!model || model->vertex_count == 0) continue;

        // Per-tile viewport (OpenGL Y=0 at BOTTOM, grid uses Y=0 at TOP)
        glViewport(tx, old_vp[3] - ty - tile_h, tile_w, tile_h);

        // Orthographic projection centered on model, scaled to fit
        float extent = model->bbox_extent;
        float half = extent * 0.6f;
        float aspect = (float)tile_w / (float)tile_h;
        float left = -half * aspect, right = half * aspect;
        float bottom = -half, top = half;
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(left, right, bottom, top, -extent * 2, extent * 2);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        // Center model in view
        glTranslatef(-model->center[0], -model->center[1], -model->center[2]);

        // Rotate for a 3/4 view
        glRotatef(-30.0f, 1.0f, 0.0f, 0.0f);
        glRotatef(45.0f, 0.0f, 1.0f, 0.0f);

        aob_render_wireframe_gl(model);
    }

    // Restore state
    glViewport(old_vp[0], old_vp[1], old_vp[2], old_vp[3]);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

static void browser_scene_render(void)
{
    g_bone_draw_model = NULL;

    if (g_render_mode == RENDER_AOB) {
        camera_update(&g_cam, kmyGetDeltaTime());
        camera_apply(&g_cam);

        kmySetRenderContext(HH_CTX_OPAQUE0);

        if (g_jack_view) {
            AOBModel *m = browser_get_aob("OBJECT\\JACK\\JACKHALFACTION.AOB");
            if (m) {
                aob_render_skinned(m);
                g_bone_draw_model = m;
            }
        } else {
            int aob_count = browser_entry_count(ENTRY_AOB);
            if (aob_count > 0 && g_cursor < aob_count) {
                int ai = browser_entry_index(ENTRY_AOB, g_cursor);
                if (ai >= 0) {
                    AOBModel *model = browser_get_aob(g_entries[ai].path);
                    if (model) {
                        aob_render_skinned(model);
                        g_bone_draw_model = model;
                    }
                }
            }
        }

        kmySetRenderContext(HH_CTX_LIST);
        return;
    }

    // Grid render (PVR_GRID or COMBINED)
    int pvr_count = browser_entry_count(ENTRY_PVR);
    int total_count = (g_render_mode == RENDER_PVR_GRID) ? pvr_count : g_entry_count;
    int pages = (total_count + g_tiles_per_page - 1) / g_tiles_per_page;
    if (pages == 0) return;
    if (g_page >= pages) g_page = pages - 1;

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    int tile_w = 80, tile_h = 60, gap_x = 16, gap_y = 24;
    int grid_w = g_grid_cols * (tile_w + gap_x) - gap_x;
    int grid_h = g_grid_rows * (tile_h + gap_y) - gap_y;
    int ox = (640 - grid_w) / 2;
    int oy = (480 - grid_h) / 2 + 20;
    int start = g_page * g_tiles_per_page;

    for (int i = 0; i < g_tiles_per_page && (start + i) < total_count; i++) {
        int entry_idx;
        if (g_render_mode == RENDER_PVR_GRID) {
            entry_idx = browser_entry_index(ENTRY_PVR, start + i);
        } else {
            entry_idx = start + i;
        }

        if (entry_idx < 0) continue;
        BrowserEntry *e = &g_entries[entry_idx];

        int col = i % g_grid_cols;
        int row = i / g_grid_cols;
        int x = ox + col * (tile_w + gap_x);
        int y = oy + row * (tile_h + gap_y);

        if (e->type == ENTRY_PVR) {
            uint32_t sd[8];
            memset(sd, 0, sizeof(sd));
            sd[2] = 0x00200000;
            sd[6] = 0x00000000;
            sd[7] = e->vram;

            uint32_t header[8] = {0};
            header[0] = (1 << 3);
            kmStartStrip(NULL, header);
            kmySubmitVertex((float)x,          (float)y,        0, 0, 0, 255,255,255,255);
            kmySubmitVertex((float)(x+tile_w), (float)y,        0, 1, 0, 255,255,255,255);
            kmySubmitVertex((float)x,          (float)(y+tile_h),0, 0, 1, 255,255,255,255);
            kmySubmitVertex((float)(x+tile_w), (float)(y+tile_h),0, 1, 1, 255,255,255,255);
            kmChangeStripTextureSurface(g_scene.flags + 0x7d, 0, sd);
            kmContinuePass((int*)(g_scene.flags + 1));
        } else {
            browser_draw_placeholder(x, y, tile_w, tile_h, 64, 96, 160);
        }
    }
}

static void browser_scene_shutdown(void)
{
    game_ahf_close();
    kmyTextureCacheClear();
    browser_clear_aob_cache();
    if (g_browser_anim) {
        aoa_anim_free(g_browser_anim);
        free(g_browser_anim);
        g_browser_anim = NULL;
    }
    g_browser_anim_path[0] = '\0';
    fprintf(stderr, "[browser] Scene shutdown\n");
}

// ================================================================
// Level Scene — demonstrates object system + ASW loading
// ================================================================

static int level_inited = 0;
static asb_manager_t g_level_scripts;

/* Screen flash: set by API[143]/API[144] on state transitions */
static float g_flash_r = 1.0f, g_flash_g = 1.0f, g_flash_b = 1.0f;
static float g_flash_alpha = 0.0f;   /* current alpha (decays each frame) */
static float g_flash_decay = 4.0f;   /* alpha units per second */

void level_trigger_flash(float r, float g, float b, float peak, float decay)
{
    g_flash_r = r; g_flash_g = g; g_flash_b = b;
    g_flash_alpha = peak;
    g_flash_decay = (decay > 0.0f) ? decay : 4.0f;
}
static uint32_t level_gp_prev_buttons = 0;
static int level_prev_space = 0;
static int level_prev_a = 0;
static int level_prev_c = 0;
static int level_prev_f = 0;
static int level_prev_h = 0;
static int level_prev_j = 0;
static int level_prev_m = 0;
static int level_prev_n = 0;
static int level_prev_o = 0;
static int level_prev_t = 0;
static int level_prev_s = 0;
static int level_prev_p = 0;
static int level_prev_5 = 0;
static int level_prev_f1 = 0;
static int g_show_markers = 0;
static AgdFile g_level_agd = {0};
/* (648) The level's parsed .AGD for consumers outside this file (enemy patrols). */
const AgdFile *level_agd_file(void) { return &g_level_agd; }
static int level_sound_ch = -1;
static int level_sound_index = 0;

#define MAX_AMBIENT_CHANNELS 4
static int g_ambient_chs[MAX_AMBIENT_CHANNELS] = {-1, -1, -1, -1};

static void stop_ambient_loops(void)
{
    for (int i = 0; i < MAX_AMBIENT_CHANNELS; i++) {
        if (g_ambient_chs[i] >= 0) {
            acDigiClose(g_ambient_chs[i]);
            g_ambient_chs[i] = -1;
        }
    }
}

static void start_ambient_loops(void)
{
    stop_ambient_loops();
    /* (1141) OFF by default.  This port heuristic started the first four
     * *_LOOP.ADP of the archive as endless 2D loops -- in Stern Mansion the
     * Neurostunner charge, a missile jet and a wooden crate, in the bank
     * Ramirez's spider legs, in every bike level the menu atmosphere.  The
     * ROM has no such scan: its loops are named in their own code
     * (Weapons\NeuroStunner_Charged_Loop in the weapon, Menu\OptionAtmos_Loop
     * in the menu, Bike\..._Loop in the drivetrain), and a level's ambience
     * is started by its script through the sound-source APIs 366..377
     * (positional_audio.c: 'Environment\Atmos_Loop', 'Leila\LOATMOS1_Loop', ...).
     * HH_AMBIENT_SCAN=1 = alt. */
    {   const char *e = getenv("HH_AMBIENT_SCAN");
        if (!(e && e[0] == '1')) return; }
    int slot = 0;
    int count = game_ahf_entry_count();
    for (int i = 0; i < count && slot < MAX_AMBIENT_CHANNELS; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = strlen(p);
        if (len < 9) continue;
        /* match *_LOOP.ADP (case-insensitive) */
        if (strcasecmp(p + len - 9, "_LOOP.ADP") != 0) continue;
        /* (701) the bike's engine/skid/scrape loops are the vehicle's, not
         * the level's ambience -- bike.c plays them by RPM */
        if (strcasestr(p, "\\BIKE\\") || strcasestr(p, "BIKE_ENGINE")) continue;
        int ch = a64LoadSound(p);
        if (ch < 0) continue;
        acDigiRequestEvent(ch, 4); /* CH_LOOPING */
        fprintf(stderr, "[audio] Ambient loop: %s (ch=%d)\n", p, ch);
        g_ambient_chs[slot++] = ch;
    }
    if (slot == 0)
        fprintf(stderr, "[audio] No *_LOOP.ADP found in current archive\n");
}

static void level_spawn_aobs(const char *filter)
{
    ObjectManager *mgr = objman_get_global();
    int count = game_ahf_entry_count();
    int spawned = 0;
    float grid_x = 0, grid_z = 0;
    int per_row = 5;
    float spacing = 3.0f;

    for (int i = 0; i < count && spawned < MAX_OBJECTS; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int len = strlen(path);
        if (len < 5) continue;
        if (strcasecmp(path + len - 4, ".AOB") != 0) continue;
        if (filter && strcasestr(path, filter) == NULL) continue;

        // Position in a grid
        float x = (grid_x - (per_row-1) * spacing * 0.5f);
        float z = grid_z;
        GameObject *obj = objman_create_from_aob(mgr, path, x, 0, z, 1.0f);
        if (obj) {
            spawned++;
            const char *base = strrchr(path, '\\');
            if (base) base++; else base = path;
            strncpy(obj->name, base, sizeof(obj->name)-1);
        }
        grid_x += spacing;
        if (++grid_x >= per_row) { grid_x = 0; grid_z += spacing; }
    }
    fprintf(stderr, "[level] Spawned %d AOB objects\n", spawned);
}

/* (656) The on-foot chase camera.  The DC's main camera (FUN_8c037f24,
 * 1830 FPU-garbled lines, game mode 5: yaw register _DAT_8c205970 around
 * the hero _DAT_8c2e1a38+8, position DAT_8c20595c, `_cam` tree queries
 * through FUN_8c0470da) is NOT transcribed; what stands here is the
 * port's own: a boom behind Jack that follows his facing with a lag,
 * shortened by the `_cam` collision layer API[221] loads -- the layer
 * that existed for exactly this and that nothing queried until now.
 * The 2000-unit orbit from level_frame_camera() looked at interiors from
 * outside the building (S27_HQ_3: the roof from above).  A mouse or
 * right-stick orbit holds the user's yaw for three seconds. */
/* (665) FUN_8c037e54, the DC's camera-register init, on foot (game mode
 * != 6): radius 0x8c20596c = 200, elevation 0x8c205970 = 0.17453 rad
 * (10 deg), height offset 0x8c205978 = 72, azimuth 0x8c205974 = 0; the
 * bike gets 300 / 30 deg / 100.  FUN_8c037f24 then places the camera at
 * target + R * (cos el cos az, sin el, cos el sin az) -- a low, close
 * camera 197 behind and 35 above a point 72 up the hero.  The 450 / 0.3
 * / 150 that stood here were guesses. */
#define CHASE_BOOM      200.0f    /* 0x8c20596c */
#define CHASE_PITCH       0.17453f /* 0x8c205970 */
/* 72 (0x8c205978) is added to the vec3 at 0x8c2e1a70 = hero context
 * 0x8c2e1a14 + 0x5c.  (666) Its initialisers: FUN_8c10bf4c (hero reset)
 * writes (pos.x, ground(pos) + 80 [0x8c10bff4], pos.z), FUN_8c100c7c
 * (possess) writes pos + (0, 180, 0); ctx+0x68 and ctx+0x74 are plain
 * position copies.  So the camera anchor sits 80 above the feet and the
 * DC target is feet + 152.  FUN_8c037f24 lags it: T += (P - T) * 0.05
 * per frame (0x8c038144), hard on the first frame (0x8c205994). */
#define CHASE_ANCHOR_Y   80.0f    /* 0x8c10bff4 */
#define CHASE_TARGET_Y  (CHASE_ANCHOR_Y + 72.0f)
#define CHASE_TARGET_LAG  0.05f   /* per 60 Hz frame, 0x8c038144 */
#define CHASE_YAW_RATE    3.0f    /* 1/s */
static double g_chase_user_yaw_until = 0.0;
static int    g_chase_off = -1;

/* (2013) On the motorbike the DC's weapon ctx+0x1ac is 0 ((2004), both bike
 * savestates): no aim, no shot, no reload.  The port keeps the weapon for the
 * next level, so the pad has to be cut -- RT is throttle AND aim, and every
 * press of A while he accelerated fired the pistol.  HH_BIKE_FIRE=1 = alt. */
static int rider_unarmed(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BIKE_FIRE"); old = e && e[0] == '1'; }
    return !old && bike_vehicle_handle() >= 0;
}

static void level_chase_camera(GameObject *player, float dt)
{
    if (g_chase_off < 0) g_chase_off = getenv("HH_NO_CHASE") ? 1 : 0;
    if (g_chase_off) return;
    double now = (double)SDL_GetTicks() / 1000.0;
    if ((g_input.mouse_buttons & (1u << SDL_BUTTON_LEFT)) && (g_input.mouse_dx || g_input.mouse_dy))
        g_chase_user_yaw_until = now + 3.0;
    if (g_input.gp_right_x != 0.0f || g_input.gp_right_y != 0.0f)
        g_chase_user_yaw_until = now + 3.0;

    /* (1437) Die Motorradkamera des ROM (FUN_8c037f24, Spielmodus 6,
     * 0x8c0381ce..0x8c03877c), roh gelesen:
     *   rate = 0,1 * clamp(10 v / (vmax - 50), 0,2, 2) * 0,9   (v satz+0x18,
     *          vmax 0x8c2e1500 = 274; 0x8c0382c0 = 0,9 gegen 0,001 geklemmt)
     *   rs  += 0,05 (rate - rs)                                  (0x8c205984)
     *   Soll = Motorrad + Kurs(satz+0x114) x R (cos el sin az, sin el, cos el cos az),
     *          R = 300, el = 30 Grad, az = 0 (FUN_8c037e54, Modus 6)
     *   Auge += (Soll - Auge) * (2,6 rs, 2 rs, 2,6 rs);  Blick = Motorrad + 100.
     * Der Port nahm einen geratenen Ausleger 450 bei 10 Grad und Blick +152
     * mit eigener Nachlaufrate: das Motorrad wirkte im Bild etwa halb so gross
     * wie im Originalvideo.  Takt = 60-Hz-Bild wie CHASE_TARGET_LAG.
     * HH_BIKE_CAM_OLD=1 = alt. */
    static int bco = -1;
    if (bco < 0) { const char *e = getenv("HH_BIKE_CAM_OLD"); bco = (e && e[0] == '1'); }
    static float bc_eye[3], bc_rs; static int bc_valid = 0;
    if (!bco && bike_active()) {
        float yaw = player->rot[1];
        float R, el, bh;
        bike_cam_params(&R, &el, &bh);                           /* (2020) */
        float want[3] = { player->pos[0] + R * cosf(el) * sinf(yaw),
                          player->pos[1] + R * sinf(el),
                          player->pos[2] + R * cosf(el) * cosf(yaw) };
        if (!bike_cam_zoom_old()) {                              /* (2020) 0x8c038550: at least 10 above the ground */
            float gy = want[1];
            if (asw_ground_probe(want[0], want[1] + 50.0f, want[2], &gy, NULL) && gy + 10.0f > want[1]) want[1] = gy + 10.0f;
        }
        float v = (float)bike_kmh();
        float r = 10.0f * v / (274.0f - 50.0f);
        if (r > 2.0f) r = 2.0f;
        if (r < 0.2f) r = 0.2f;
        r *= 0.1f * 0.9f;
        /* (1986) FUN_8c037f24 runs once a GAME tick and its factors carry no dt
         * (0x8c0382e6, 0x8c038180): 25 or 30 a second, not 60.  t / (t + (1-k)/k)
         * is the factor for t ticks with the same trailing distance at any
         * picture rate; at t = 1 it is k.  HH_BIKE_CAM_60=1 = alt. */
        static int c60 = -1;
        if (c60 < 0) { const char *e = getenv("HH_BIKE_CAM_60"); c60 = e && e[0] == '1'; }
        float ticks = dt * (c60 ? 60.0f : (float)video_tick_rate());
        static float bc_h;                                       /* 0x8c20597c, a tenth a tick (0x8c0388b2) */
        if (!bc_valid) bc_h = bh;
        else bc_h += (bh - bc_h) * (1.0f - powf(0.9f, ticks));
        float look[3] = { player->pos[0], player->pos[1] + bc_h, player->pos[2] };
        float jx = want[0] - bc_eye[0], jz = want[2] - bc_eye[2];
        if (!bc_valid || jx * jx + jz * jz > 2000.0f * 2000.0f) {
            memcpy(bc_eye, want, sizeof bc_eye); bc_rs = r; bc_valid = 1;
        } else {
            bc_rs += (r - bc_rs) * (1.0f - powf(1.0f - 0.05f, ticks));
            float fxz = fminf(2.6f * bc_rs, 1.0f), fy = fminf(2.0f * bc_rs, 1.0f);
            float kxz = c60 ? 1.0f - powf(1.0f - fxz, ticks) : ticks / (ticks + (1.0f - fxz) / fxz);
            float ky  = c60 ? 1.0f - powf(1.0f - fy, ticks)  : ticks / (ticks + (1.0f - fy) / fy);
            bc_eye[0] += (want[0] - bc_eye[0]) * kxz;
            bc_eye[1] += (want[1] - bc_eye[1]) * ky;
            bc_eye[2] += (want[2] - bc_eye[2]) * kxz;
            /* (2020) 0x8c03862c..0x8c038692: nearer than 300 on the flat, the
             * eye is drawn toward 200 above the vehicle */
            float nx = bc_eye[0] - player->pos[0], nz = bc_eye[2] - player->pos[2];
            float gap = 300.0f - sqrtf(nx * nx + nz * nz);
            if (gap > 0.0f && !bike_cam_zoom_old())
                bc_eye[1] += (player->pos[1] + 200.0f - bc_eye[1]) * (1.0f - powf(1.0f - gap / 6000.0f, ticks));
        }
        float dx = bc_eye[0] - look[0], dy = bc_eye[1] - look[1], dz = bc_eye[2] - look[2];
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist < 1.0f) dist = 1.0f;
        g_cam.target[0] = look[0]; g_cam.target[1] = look[1]; g_cam.target[2] = look[2];
        g_cam.yaw = atan2f(dx, dz);
        g_cam.pitch = asinf(dy / dist);
        /* the _cam layer still shortens the line like on foot (port) */
        float b[3] = { bc_eye[0], bc_eye[1], bc_eye[2] };
        ActHit hit;
        float d = dist;
        if (asb_camera_query_segment(look, b, &hit)) { d = hit.t * dist - 20.0f; if (d < 60.0f) d = 60.0f; }
        g_cam.distance = d;
        return;
    }
    bc_valid = 0;

    /* The lagged target, DC style: per 60 Hz frame 5 % of the way. */
    static float tgt[3]; static int tgt_valid = 0;
    float want_t[3] = { player->pos[0], player->pos[1] + CHASE_TARGET_Y - 80.0f + hero_crouch_head_height(), player->pos[2] };   /* (1718) ctx+0x60 */
    if (!tgt_valid || getenv("HH_CAM_NO_LAG")) {
        tgt[0] = want_t[0]; tgt[1] = want_t[1]; tgt[2] = want_t[2]; tgt_valid = 1;
    } else {
        /* (699) on the bike the 5 % lag would trail 1400 units at 4200 u/s:
         * a tighter follow there (no DC value read for the bike camera) */
        float k = 1.0f - powf(1.0f - (bike_active() ? 0.35f : CHASE_TARGET_LAG), dt * 60.0f);
        for (int i = 0; i < 3; i++) tgt[i] += (want_t[i] - tgt[i]) * k;
        /* a teleport (level start, API[234]) must not be chased across the map */
        float dx = want_t[0] - tgt[0], dz = want_t[2] - tgt[2];
        if (dx * dx + dz * dz > 2000.0f * 2000.0f) { tgt[0] = want_t[0]; tgt[1] = want_t[1]; tgt[2] = want_t[2]; }
    }
    g_cam.target[0] = tgt[0]; g_cam.target[1] = tgt[1]; g_cam.target[2] = tgt[2];
    if (now >= g_chase_user_yaw_until) {
        /* behind Jack: the FOLLOW camera sits at target + d*(sin yaw, ., cos yaw),
         * and Jack's forward is (-sin rot, ., -cos rot) -- so yaw = rot. */
        float want = player->rot[1];
        float diff = want - g_cam.yaw;
        while (diff >  3.14159265f) diff -= 6.2831853f;
        while (diff < -3.14159265f) diff += 6.2831853f;
        float k = 1.0f - expf(-CHASE_YAW_RATE * dt);
        g_cam.yaw += diff * k;
        g_cam.pitch = CHASE_PITCH;
    }
    /* The boom against the `_cam` layer. */
    float sp = sinf(g_cam.pitch), cp = cosf(g_cam.pitch);
    float dir[3] = { cp * sinf(g_cam.yaw), sp, cp * cosf(g_cam.yaw) };
    float boom_len = bike_active() ? 450.0f : CHASE_BOOM;      /* (699) a longer boom on the bike */
    float a[3] = { g_cam.target[0], g_cam.target[1], g_cam.target[2] };
    float b[3] = { a[0] + dir[0] * boom_len, a[1] + dir[1] * boom_len, a[2] + dir[2] * boom_len };
    float boom = boom_len;
    ActHit hit;
    if (asb_camera_query_segment(a, b, &hit)) {
        boom = hit.t * boom_len - 20.0f;
        if (boom < 60.0f) boom = 60.0f;
        static int htr = -1, hn = 0;
        if (htr < 0) htr = getenv("HH_CAM_TRACE") ? 1 : 0;
        if (htr && (++hn % 60) == 0)
            fprintf(stderr, "[cam] boom hit t %.3f poly %d at (%.0f,%.0f,%.0f) n (%.2f,%.2f,%.2f) from (%.0f,%.0f,%.0f) dir (%.2f,%.2f,%.2f)\n",
                    hit.t, hit.poly_index, hit.point[0], hit.point[1], hit.point[2], hit.normal[0], hit.normal[1], hit.normal[2],
                    a[0], a[1], a[2], dir[0], dir[1], dir[2]);
    }
    /* Ease the boom out again so a passing pillar does not snap the view. */
    static float boom_now = CHASE_BOOM;
    if (boom < boom_now) boom_now = boom;
    else boom_now += (boom - boom_now) * (1.0f - expf(-4.0f * dt));
    g_cam.distance = boom_now;
    static int trace = -1, n = 0;
    if (trace < 0) trace = getenv("HH_CAM_TRACE") ? 1 : 0;
    if (trace && (++n % 60) == 0)
        fprintf(stderr, "[cam] jack rot %.2f yaw %.2f pitch %.2f boom %.0f fov_y %.1f deg aspect %.2f user-hold %s target (%.0f,%.0f,%.0f)\n",
                player->rot[1], g_cam.yaw, g_cam.pitch, boom_now,
                g_cam.fov_y * 180.0f / 3.14159f, g_cam.aspect,
                now < g_chase_user_yaw_until ? "yes" : "no",
                g_cam.target[0], g_cam.target[1], g_cam.target[2]);
}

static void level_frame_camera(Camera *cam)
{
    // Frame exactly like aob_viewer's camera_init(): find the first geo object,
    // compute its world-space vertex bbox, dist = diagonal * 1.5, pitch = +0.3.
    // This gives a tight, predictable view of the first loaded building/mesh,
    // from which the user can orbit to explore the rest of the level.
    ObjectManager *mgr = objman_get_global();
    int oc = objman_count(mgr);

    float minx = 1e30f, miny = 1e30f, minz = 1e30f;
    float maxx = -1e30f, maxy = -1e30f, maxz = -1e30f;
    int geo_seen = 0;

    for (int oi = 0; oi < oc; oi++) {
        GameObject *obj = objman_get(mgr, oi);
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        const AOBModel *m = obj->aob_model;
        if (!m || m->vertex_count == 0) continue;

        // World-space vertex bbox for THIS object
        for (int vi = 0; vi < m->vertex_count; vi++) {
            float wx = m->vertices[vi].x + obj->pos[0];
            float wy = m->vertices[vi].y + obj->pos[1];
            float wz = m->vertices[vi].z + obj->pos[2];
            if (wx < minx) minx = wx;
            if (wx > maxx) maxx = wx;
            if (wy < miny) miny = wy;
            if (wy > maxy) maxy = wy;
            if (wz < minz) minz = wz;
            if (wz > maxz) maxz = wz;
        }
        geo_seen++;
    }

    float cx = 0, cz = 0, dist = 200.0f;
    float top_y = 10.0f;
    if (geo_seen > 0) {
        cx = (minx + maxx) * 0.5f;
        cz = (minz + maxz) * 0.5f;
        float dx = maxx - minx, dy = maxy - miny, dz = maxz - minz;
        float size = sqrtf(dx*dx + dy*dy + dz*dz);
        dist = (size < 1e-3f) ? 200.0f : size * 1.5f;
        top_y = maxy;
    }

    float far_plane = dist * 50.0f;
    if (far_plane < 2000.0f) far_plane = 2000.0f;

    camera_set_type(cam, CAMERA_FOLLOW);
    /* (1517) The DC clips each strip at the 1/w plane 1.0 (FUN_8c010744,
     * fcmp/gt fr0,fr8).  The port used 0.1: with far planes up to 8.5e6
     * (S14_FA) that cost a factor 10 of 24-bit depth precision and showed
     * as z-fighting on the bike's tail light.  HH_NEAR_CLIP=0.1 = alt. */
    float near_plane = 1.0f;
    { const char *nc = getenv("HH_NEAR_CLIP"); if (nc && atof(nc) > 0.0) near_plane = (float)atof(nc); }
    camera_set_perspective(cam, 60.0f * 3.14159f / 180.0f, 640.0f/480.0f, near_plane, far_plane);
    if (getenv("HH_DEPTH_INFO")) {
        int db = 0; SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &db);
        fprintf(stderr, "[render] Tiefenpuffer %d Bit, Nah %.2f, Fern %.0f (Verhaeltnis %.0f)\n", db, near_plane, far_plane, far_plane / near_plane);
    }

    int player_slot = asb_get_player_slot();
    if (player_slot >= 0) {
        /* Third-person: pitch ~45°, target at player's feet, distance ≈ 1500 units */
        GameObject *player = objman_get(objman_get_global(), player_slot);
        cam->pitch    = 0.65f;  /* ~37° — slightly above horizon for third-person */
        cam->yaw      = 0.0f;
        cam->distance = 2000.0f;
        cam->target[0] = player ? player->pos[0] : cx;
        cam->target[1] = player ? player->pos[1] : miny;
        cam->target[2] = player ? player->pos[2] : cz;
    } else {
        /* No player — near-top-down exploration camera */
        cam->pitch    = 1.48f;
        cam->yaw      = 0.0f;
        cam->distance = dist;
        cam->target[0] = cx;
        cam->target[1] = top_y;
        cam->target[2] = cz;
    }
}

static void level_reload_scripts(void)
{
    asb_manager_clear(&g_level_scripts);
    asb_manager_init(&g_level_scripts);
    asb_set_manager(&g_level_scripts);
    asb_trigger_zones_reset();
    asb_entity_registry_clear();
    asb_flags_reset();
    g_asb_script_spawns = 0;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < 5 || strcasecmp(p + plen - 4, ".ASB") != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        asb_script_t *sc = asb_manager_load(&g_level_scripts,
                                             (const uint8_t *)game_ahf_entry_data(),
                                             (size_t)game_ahf_entry_size(), p);
        /* DSO scripts (script_class==36) are per-object templates: they are
           instantiated by API[88] per game entity, NOT run by the global scheduler.
           Remove them from g_level_scripts immediately after loading. */
        if (sc && sc->script_class == 36) {
            asb_script_destroy(sc);
            g_level_scripts.scripts[--g_level_scripts.count] = NULL;
        }
    }
    /* (637) The DC's level loader runs ONE script -- the level's own,
     * <archive>.ASB (every cd1 archive with a SCRIPT dir has one, 75/75) --
     * and that script loads its helpers by name (API[160]) and fires event
     * 1 at each (50 of 51 corpus sites).  Loading every .ASB of the archive
     * up front is this port's shortcut, and it is harmless only as long as
     * the extra copies do not RUN on their own: with events delivered
     * inline, the main script's fire_event(helper, 1) ran S22_GS_AS's init
     * and the loop then ran it a second time.  So the helpers start
     * parked, exactly like an instance FUN_8c0ceab8 just registered. */
    {
        const char *ahf = game_ahf_get_name();
        char level[128] = "";
        if (ahf) {
            const char *b = ahf;
            if (strncasecmp(b, "AHFDATA_", 8) == 0) b += 8;
            snprintf(level, sizeof(level), "%s", b);
            size_t ll = strlen(level);
            if (ll > 4 && strcasecmp(level + ll - 4, ".AHF") == 0) level[ll - 4] = '\0';
        }
        int parked = 0, main_found = 0;
        g_level_main_script = -1;
        for (int i = 0; i < g_level_scripts.count; i++) {
            asb_script_t *sc = g_level_scripts.scripts[i];
            if (!sc || !sc->name) continue;
            const char *nb = strrchr(sc->name, '\\');
            nb = nb ? nb + 1 : sc->name;
            size_t nl = strlen(nb), ll = strlen(level);
            int is_main = level[0] && nl == ll + 4 && strncasecmp(nb, level, ll) == 0 &&
                          strcasecmp(nb + ll, ".ASB") == 0;
            if (is_main) main_found = 1;
        }
        if (main_found) {
            for (int i = 0; i < g_level_scripts.count; i++) {
                asb_script_t *sc = g_level_scripts.scripts[i];
                if (!sc || !sc->name) continue;
                const char *nb = strrchr(sc->name, '\\');
                nb = nb ? nb + 1 : sc->name;
                size_t nl = strlen(nb), ll = strlen(level);
                int is_main = nl == ll + 4 && strncasecmp(nb, level, ll) == 0 &&
                              strcasecmp(nb + ll, ".ASB") == 0;
                if (is_main) g_level_main_script = i;            /* (1880) G_8c151de8 */
                if (!is_main) { sc->yielded = 1; parked++; }
            }
        }
        if (parked)
            fprintf(stderr, "[level] %d helper script(s) parked until load_script + event 1 "
                            "(main: %s.ASB)\n", parked, level);
        else if (!main_found && g_level_scripts.count > 0)
            fprintf(stderr, "[level] no %s.ASB in the archive -- every script starts on its own\n",
                    level);
    }
    if (g_level_scripts.count > 0) {
        fprintf(stderr, "[level] %d ASB script(s) loaded\n", g_level_scripts.count);
        asb_ui_level_begin();   /* (1913) */
        {   /* event 7 after init (635), declared here: asb_vm.h is not edited */
            extern void asb_manager_request_level_start(asb_manager_t *m);
            asb_manager_request_level_start(&g_level_scripts);
        }

        /* (637) There used to be a "pre-push" here: a 0 for a level script
         * whose FIRST instruction was CALL_API 224, a float 0 for an action
         * script opening with PUSH; CALL_API 386.  Both patterns were
         * artefacts of the old header model that skipped instruction 0
         * (633): with it read, every level script opens `PUSH_INT 5;
         * CALL_API 224` and pushes its own argument.  A corpus scan today
         * matches neither pattern in any of the 456 scripts, and the boot
         * script's own start of a level script (HEADHUNTER.ASB 179..187:
         * load_script, fire_event(h, 1, 0, 0)) pushes nothing either. */

        /* DC scripts run from instr 0 on load (startup / global init code). */
        extern void asb_manager_execute_loading(asb_manager_t *m);
        asb_manager_execute_loading(&g_level_scripts);
    }
}

/* Spawn or re-spawn Jack (player character) from HERO.AHF at the scene center.
   Returns 1 on success; restores previously loaded AHF on both success and failure. */
static int level_spawn_jack(void)
{
    int saved_ahf = g_current_ahf;
    char load_name[256];
    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[5]); /* HERO.AHF */
    if (!game_ahf_load(load_name)) return 0;
    g_current_ahf = 5;

    ObjectManager *mgr = objman_get_global();
    /* Compute spawn point: XZ centroid of non-Jack active objects,
     * Y = minimum object Y (floor level) rather than centroid (which overshoots). */
    float cx = 0, cy = 1e30f, cz = 0;
    int valid = 0;
    int cnt = objman_count(mgr);
    for (int i = 0; i < MAX_OBJECTS && i < cnt; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
        if (strcasecmp(o->name, "JackHalfAction") == 0) continue;
        cx += o->pos[0]; cz += o->pos[2];
        if (o->pos[1] < cy) cy = o->pos[1];
        valid++;
    }
    if (valid > 0) { cx /= valid; cz /= valid; }
    if (cy > 1e29f) cy = 0.0f;

    /* Remove old Jack if present */
    for (int i = 0; i < MAX_OBJECTS && i < cnt; i++) {
        GameObject *o = objman_get(mgr, i);
        if (o && strcasecmp(o->name, "JackHalfAction") == 0) {
            objman_free(mgr, o);
            break;
        }
    }

    GameObject *jack = objman_create_from_aob(mgr,
        "OBJECT\\JACK\\JACKHALFACTION.AOB", cx, cy, cz - 3.0f, 1.0f);
    int ok = 0;
    if (jack) {
        jack->flags &= ~OBJ_FLAG_STATIC;
        strncpy(jack->name, "JackHalfAction", sizeof(jack->name)-1);
        if (jack->aob_model) {
            /* Same fix as the browser scene's inspection path: JACKHALFACTION.AOB
             * bundles every weapon Jack can ever carry as submeshes (see AGENTS.md).
             * The real game hides them via an ASB script call this port doesn't
             * model, so without this they'd all render at once (the "starburst"
             * look) instead of only the currently-equipped weapon. Name list
             * ground-truthed from API[613] (FUN_8c02ad24, see todo.md) -- not
             * all weapon submeshes use a Wp_/WP_ prefix. */
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "Wp_", 0);
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "WP_", 0);
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "DesertEagle01", 0);
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "MainWeapon", 0);
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "Black_Guardian", 0);
            aob_set_surfaces_visible_by_prefix(jack->aob_model, "Flame", 0);
            hero_weapon_reset();   /* (795) FUN_8c1022c8 re-shows the carried weapon */
            {   /* (1411) FUN_8c094e6c (Levelaufbau): _DAT_8c235598 = 0 (Alarm-
                 * Untergrenze, API[59]) und _DAT_8c235594 = 0.  Ohne das blieb
                 * S05_LABs Fluchtalarm (API[59](3)) stehen, und das Radar zeigte in
                 * ANGELA_F1 DANGER.  HH_ALERT_FLOOR_KEEP=1 = alt. */
                const char *ke = getenv("HH_ALERT_FLOOR_KEEP");
                if (!(ke && ke[0] == '1')) { hud_radar_set_alert_floor(0); hud_radar_clear_enemy_alerts(); }
            }
        }
        obj_play_anim(jack, "OBJECT\\JACK\\STAND.AOA", 0);
        /* Append all remaining OBJECT\JACK\*.AOA from HERO.AHF as named clips.
         * Entry paths are stored with a leading "HEADHUNTER\" archive-root
         * prefix (game_ahf_entry_path() returns the raw stored path) -- the
         * prefix filter below has to strip that first, the same
         * normalization game_ahf_find_entry()/ahf_find_in() already do
         * internally for single-file lookups like obj_play_anim() above.
         * Without this, every entry failed the "OBJECT\JACK\" prefix check
         * and Jack was silently left with only the one STAND.AOA clip. */
        {
            int nhero = game_ahf_entry_count();
            for (int hi = 0; hi < nhero; hi++) {
                const char *hp = game_ahf_entry_path(hi);
                if (!hp) continue;
                if (strncasecmp(hp, "HEADHUNTER\\", 11) == 0) hp += 11;
                int hplen = (int)strlen(hp);
                if (hplen < 5 || strcasecmp(hp + hplen - 4, ".AOA") != 0) continue;
                if (strncasecmp(hp, "OBJECT\\JACK\\", 12) != 0) continue;
                const char *hfn = strrchr(hp, '\\');
                if (!hfn) hfn = hp; else hfn++;
                if (strcasecmp(hfn, "STAND.AOA") == 0) continue;
                obj_append_anim_clip(jack, hp);
            }
            fprintf(stderr, "[level] Jack clips=%d\n",
                    jack->anim ? jack->anim->clip_count : 0);
        }
        for (int si = 0; si < MAX_OBJECTS; si++) {
            if (objman_get(objman_get_global(), si) == jack) {
                asb_set_player_slot(si);
                break;
            }
        }
        fprintf(stderr, "[level] Jack slot=%d at (%.1f,%.1f,%.1f)\n",
                asb_get_player_slot(), cx, cy, cz - 3.0f);
        ok = 1;
    }

    /* Scan ENEMIES.AHF to populate the API[368] enemy model registry */
    asb_clear_enemy_models();
    if (game_ahf_load("AHFDATA_ENEMIES.AHF")) {
        int ne = game_ahf_entry_count();
        for (int ei = 0; ei < ne; ei++) {
            const char *ep = game_ahf_entry_path(ei);
            if (!ep) continue;
            int eplen = (int)strlen(ep);
            if (eplen < 5 || strcasecmp(ep + eplen - 4, ".AOB") != 0) continue;
            if (strncasecmp(ep, "OBJECT\\ENEMIES\\", 15) != 0) continue;
            asb_register_enemy_model(ep);
        }
        fprintf(stderr, "[level] Scanned ENEMIES.AHF for enemy models\n");
    }

    /* Restore level archive */
    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[saved_ahf]);
    game_ahf_load(load_name);
    g_current_ahf = saved_ahf;
    return ok;
}

/* Spawn NPC enemies by parsing ENEMYPROFILES PPF files in the current AHF.
   Called after level_reload_scripts() as a PC-side fallback for the DC action
   script NPC placement (API[368]/[371]) that can't run without DC runtime ptrs. */
static void level_spawn_enemies(void)
{
    /* (654) RETIRED.  This pre-dates the enemy roster: it placed a
     * PUBERTBIKER placeholder wherever a .PPF's first `8 1` row named a
     * position, guarded by a counter API[368] was supposed to bump --
     * and API[368] turned out to be a sound emitter, so the guard never
     * fired.  Since (642) API[173] spawns the real roster from the same
     * profiles; the placeholders stood INSIDE those enemies ('PubertBiker0'
     * at S22_GS's target-practice spot) and soaked up their shots. */
    return;
    /* Skip if the action script already spawned enemies via API[368] */
    if (g_asb_script_spawns > 0) return;

    /* First pass: find character model + animation paths in current AHF */
    char aob_path[256] = {0};
    char aoa_path[256] = {0};
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        const char *fn = strrchr(p, '\\');
        if (!fn) fn = p; else fn++;
        if (!aob_path[0] && strcasecmp(fn, "PUBERTBIKER.AOB") == 0)
            strncpy(aob_path, p, sizeof(aob_path)-1);
        if (!aoa_path[0] && strcasecmp(fn, "FAT_STAND.AOA") == 0)
            strncpy(aoa_path, p, sizeof(aoa_path)-1);
    }
    if (!aob_path[0]) return;  /* No PUBERTBIKER in this AHF — skip */

    ObjectManager *mgr = objman_get_global();
    int spawned = 0;

    /* Second pass: parse PPF enemy profiles for spawn positions */
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        const char *fn = strrchr(p, '\\');
        if (!fn) fn = p; else fn++;
        int flen = (int)strlen(fn);
        if (flen < 5 || strcasecmp(fn + flen - 4, ".PPF") != 0) continue;
        /* Only use level-specific profiles (skip DEFAULTBIKER.PPF template) */
        if (strncasecmp(fn, "DEFAULT", 7) == 0) continue;
        if (!game_ahf_find_entry(p)) continue;

        const char *data = (const char *)game_ahf_entry_data();
        int size = game_ahf_entry_size();
        if (!data || size < 20) continue;

        /* Parse: find first "8 1 , 0 , X , 0 , Z" movement command */
        float sx = 0.0f, sz = 0.0f;
        int got = 0;
        for (int j = 0; j < size - 20 && !got; j++) {
            if (data[j] != '8' || data[j+1] != ' ') continue;
            int a, b, x, c, z;
            if (sscanf(data + j, "8 %d , %d , %d , %d , %d",
                       &a, &b, &x, &c, &z) == 5 && x > 1000) {
                sx = (float)x;
                sz = (float)z;
                got = 1;
            }
        }
        if (!got) continue;

        float sy = 624.0f;  /* S22_GS floor height from GASSTATION.APT */
        GameObject *enemy = objman_create_from_aob(mgr, aob_path, sx, sy, sz, 1.0f);
        if (!enemy) continue;
        enemy->flags &= ~OBJ_FLAG_STATIC;
        snprintf(enemy->name, sizeof(enemy->name), "PubertBiker%d", spawned);
        if (aoa_path[0])
            obj_play_anim(enemy, aoa_path, 0);
        fprintf(stderr, "[level] spawn enemy[%d] '%.14s' at (%.0f,%.0f,%.0f) anim=%s\n",
                spawned, fn, sx, sy, sz, enemy->anim ? "OK" : "NONE");
        spawned++;
    }
    if (spawned)
        fprintf(stderr, "[level] %d NPC(s) placed from PPF profiles\n", spawned);
}
/* Der Schluss von FUN_8c0e4584: alle Flaechen des Scheinwerfermodells
 * unsichtbar setzen (`obj+0x1a4[i] = 0`) und `obj+3 = 1`. Der zweite
 * Schreibvorgang hat auf diesem Port kein Gegenstueck -- was obj+3
 * bedeutet, ist NICHT gemessen; hier steht nur, was belegt ist. */
/* FUN_8c0470da(_DAT_8c148ce0, von, richtung, 3, &treffer). Dieser Port
 * hat den Baum, aber nur eine STRECKEN-Abfrage; die Richtung wird deshalb
 * auf eine feste Laenge gestreckt. SEARCHLIGHT_RAY_LEN ist gewaehlt, nicht
 * gemessen -- der DC wirft einen echten Strahl. */
#define SEARCHLIGHT_RAY_LEN 20000.0f
/* (1257) Beide Abfragen in FUN_8c0e4aca (0x8c0e52fa, 0x8c0e5408) sind
 * FUN_8c0470da(*0x8c148ce0 = _dec, Lichtpunkt +0x38, ENDE, 3, rec) mit
 * rec+0x28 = 0x1000 (Schuss); Modus 3 = der zweiseitige Lauf.  Das Ende
 * ist bei der Erfassung der Held selbst, bei der Reichweite Lichtpunkt +
 * Blick * (+0x68 * 1300) (Matrix 0x8c2d39b4, Versatz bei 0x8c0e5188).
 * HH_SEARCHLIGHT_ROM=0 = alt (_col, alle Kategorien, Laenge 20000). */
static float searchlight_ray(const float from[3], const float dir[3], float len)
{
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_SEARCHLIGHT_ROM"); rom = !(e && e[0] == '0'); }
    if (!rom) len = SEARCHLIGHT_RAY_LEN;
    float to[3] = { from[0] + dir[0] * len,
                    from[1] + dir[1] * len,
                    from[2] + dir[2] * len };
    ActHit hit;
    /* (2098) mode 3 is the tree AND the level's ground list: in SXX_LAB_CORRIDOR
     * _dec has no floor, so the beam ran to its full 4500 and the light spot,
     * far below the floor and 7762 wide, lit the ceilings instead of a patch. */
    static int nog = -1;
    if (nog < 0) { const char *e = getenv("HH_SEARCHLIGHT_GROUND_OLD"); nog = e && e[0] == '1'; }
    if (rom ? !(nog ? asb_dec_query_segment_rom(from, to, 1, 0x1000u, &hit)
                    : asb_dec_query_segment_mode3(from, to, 0x1000u, &hit))
            : !asb_collision_query_segment(from, to, &hit)) return -1.0f;
    float dx = hit.point[0] - from[0];
    float dy = hit.point[1] - from[1];
    float dz = hit.point[2] - from[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* FUN_8c0c292c("LightMaps\\", name) -- der Texturaufloeser nach Namen.
 * Der DC-Praefix ist "LightMaps\\"; auf der Platte liegen alle 39
 * Lightmaps des cd1-Korpus unter HEADHUNTER\\TEXTURE\\LIGHTMAPS\\<name>.PVR
 * (gemessen, nicht geraten -- der Praefix selbst kommt in keinem Archiv
 * als Zeichenkette vor). Rueckgabe: Archiveintrag + 1, damit 0 "nicht
 * gefunden" heissen kann; der DC gibt dort ein echtes Texturhandle. */
static int glow_lightmap_texture(const char *full_path)
{
    if (!full_path) return 0;
    const char *name = strrchr(full_path, '\\');
    name = name ? name + 1 : full_path;

    char ahf[256];
    snprintf(ahf, sizeof(ahf), "HEADHUNTER\\TEXTURE\\LIGHTMAPS\\%s.PVR", name);
    /* game_ahf_find_entry() gibt 1/0 zurueck, KEINEN Index -- ein `>= 0`
     * hier machte jeden Fehlschlag zum Treffer (todo.md 536). */
    if (game_ahf_find_entry(ahf)) {
        fprintf(stderr, "[glow] Lightmap '%s' im gemounteten Archiv\n", name);
        return 1;
    }
    char disk[1024];
    if (asset_index_find(ahf, disk, sizeof(disk))) {
        fprintf(stderr, "[glow] Lightmap '%s' -> %s\n", name, disk);
        return 2;
    }
    fprintf(stderr, "[glow] Lightmap '%s' nicht gefunden (%s)\n", name, ahf);
    return 0;
}

/* FUN_8c095b08 liest die Position aus obj[0x0c]/[0x1c]/[0x2c] -- der
 * Translationsspalte der 3x4-Matrix bei obj+0. Dieser Port fuehrt sie in
 * `pos`, also von dort. */
static int glow_object_pos(int obj, float out[3])
{
    ObjectManager *mgr = objman_get_global();
    GameObject *o = (mgr && obj >= 0 && obj < mgr->count) ? mgr->slots[obj] : NULL;
    if (!o) return 0;
    out[0] = o->pos[0]; out[1] = o->pos[1]; out[2] = o->pos[2];
    return 1;
}

/* Der Erfassungszweig: FUN_8c05da66() (Gegneralarm mit der
 * Heldenposition) und FUN_8c0dc7e4(-2, 30, -1, -1), also
 * FUN_8c0dc278(_DAT_8c151de8, 0x1e, -1, -1) -- Ereignis 0x1e ans
 * Levelskript. Der DC nimmt DAS EINE laufende Skript; dieser Port hat
 * dafuer nur die levelweite Form, siehe asb_level.h. */
static void searchlight_caught(int slot, const float hero[3])
{
    asb_alert_enemies_at(hero, 1.0e9f, 0, 1);
    asb_dispatch_level_event(0x1e, (uint32_t)-1, (uint32_t)-1);
    fprintf(stderr, "[searchlight] Platz %d hat den Helden erfasst bei "
                    "(%.0f, %.0f, %.0f) -- Alarm + Ereignis 0x1e\n",
            slot, hero[0], hero[1], hero[2]);
}

/* Die Schleife von FUN_8c0e4ac6 ueber die zehn Plaetze. Die
 * Objektaufloesung haengt am Archiv, deshalb steht sie hier; searchlight.c
 * bekommt nur Positionen. */
static void searchlight_tick_all(const float hero[3])
{
    int n = searchlight_count();
    if (n <= 0) return;
    float now = video_clock();
    ObjectManager *mgr = objman_get_global();
    /* FUN_8c05da66 und der Erfassungstest lesen beide 0x8c2e1a64. Dieser
     * Port hat kein solches Global; hier steht dasselbe Kameraziel, das
     * spider_pool_tick() und fake_soldier_set_hero_pos() bekommen -- eine
     * benannte ABWEICHUNG, keine Uebersetzung. */
    if (!hero) return;

    for (int i = 0; i < n; i++) {
        if (!searchlight_alive(i)) continue;

        float bpos[3], tpos[3];
        const float *bp = NULL, *tp = NULL;
        int has_clip = 0;

        int bo = searchlight_beam_obj(i);
        GameObject *b = (mgr && bo >= 0 && bo < mgr->count) ? mgr->slots[bo] : NULL;
        if (b) { bpos[0] = b->pos[0]; bpos[1] = b->pos[1]; bpos[2] = b->pos[2]; bp = bpos; }

        int to = searchlight_target(i);
        GameObject *t = (mgr && to >= 0 && to < mgr->count) ? mgr->slots[to] : NULL;
        if (t) {
            tpos[0] = t->pos[0]; tpos[1] = t->pos[1]; tpos[2] = t->pos[2]; tp = tpos;
            /* obj->[4]->[0x18 + obj[0x1e7]*4]->[8][obj[0x1d8]] -- auf
             * diesem Port: hat das Zielobjekt den gewaehlten Clip? */
            has_clip = (t->anim && t->anim_clip >= 0 &&
                        t->anim_clip < t->anim->clip_count);
        }
        searchlight_aim_tick(i, now, bp, tp, has_clip);

        /* Der Strahl: vom Lichtfleck in die Blickrichtung, auf den ersten
         * Treffer gekuerzt -- daraus die Reichweite, und mit ihr das Tor
         * fuer die Erfassung. */
        const float *lp = searchlight_point(i);
        if (!lp) continue;
        float dir[3];
        searchlight_aim_direction(i, dir);
        static int rom_len = -1;
        if (rom_len < 0) { const char *e = getenv("HH_SEARCHLIGHT_ROM"); rom_len = !(e && e[0] == '0'); }
        float L = rom_len ? searchlight_reach_max(i) * SEARCHLIGHT_REACH_SCALE : SEARCHLIGHT_RAY_LEN;
        float hit = searchlight_ray(lp, dir, L);
        searchlight_update_reach(i, hit < 0.0f ? L : hit);
        {   static int ev = -2; static long nfr = 0;   /* HH_SEARCHLIGHT_REACH=<n>: every n-th call */
            if (ev == -2) { const char *e = getenv("HH_SEARCHLIGHT_REACH"); ev = e ? atoi(e) : -1; }
            if (ev > 0 && (nfr++ % ev) == 0)
                fprintf(stderr, "[searchlight] Platz %d: Strecke %.0f, Treffer %.0f, Reichweite %.3f / max %.2f, "
                                "Blick %.3f / %.3f, Modus %d, seit Erfassung %.2f s\n",
                        i, L, hit, searchlight_reach(i), searchlight_reach_max(i),
                        searchlight_aim_yaw(i), searchlight_aim_pitch(i), searchlight_mode(i), now - searchlight_trigger(i));
        }

        if (searchlight_detect(i, hero, dir))
            searchlight_capture(i, now, hero, 1);

        /* Der Leuchtvorrat-Eintrag, je Bild neu -- der DC schreibt ihn
         * ohne Erzeugeraufruf Feld fuer Feld (todo.md 532). Zeichnen
         * kann dieser Port ihn noch nicht; der Eintrag steht trotzdem,
         * damit die Werte messbar sind. */
        searchlight_build_glow(i);
        searchlight_place_fx(i);                 /* (1760) */
        if (!has_clip) searchlight_turn_lamp(i); /* (2098) */
    }
}

static void searchlight_hide_surfaces(int obj)
{
    ObjectManager *mgr = objman_get_global();
    GameObject *o = (mgr && obj >= 0 && obj < mgr->count) ? mgr->slots[obj] : NULL;
    if (!o || !o->aob_model) return;
    AOBModel *m = o->aob_model;
    int n = m->surface_count < AOB_MAX_SURFACES ? m->surface_count : AOB_MAX_SURFACES;
    for (int i = 0; i < n; i++) m->surf_visible[i] = 0;
    fprintf(stderr, "[searchlight] Objekt %d: %d Flaechen verborgen "
                    "(der Strahl zeichnet selbst)\n", obj, n);
}


static void level_scene_shutdown(void);
static void level_send_shutdown_event(void);

static Uint32 g_level_init_t0;   /* (775) how long a level load keeps the screen black */
static int level_scene_init(void)
{
    g_level_init_t0 = SDL_GetTicks();
    asb_entry_transform_clear();        /* (1790) */
    fprintf(stderr, "[level_scene] init\n");
    kmySetWindowTitle("Headhunter PC [Level Browser]");
    player_death_init();        /* (667) overlay hook, once */
    player_death_reset();
    title_screen_init();        /* (670) overlay hook, once */
    licence_test_init();        /* (677) overlay hook, once */
    licence_test_reset();

    // Search all archives for one that contains a real ASW level file
    int found_asw = 0;
    int script_only = 0;        /* (676) VRMENU: a script, no .ASW at all */
    char load_name[256];
    int saved_ahf = g_current_ahf;
    /* (634) The requested archive's own DUMMY.ASW beats roaming to another
     * archive. The movie "levels" (S01_04_MOVIE, S06_13_MOVIE, S23_MOVIE ...)
     * ship nothing but Dummy\DUMMY.ASW and a script that plays the story
     * films and moves on -- the DC loads exactly that. Roaming (the browser
     * convenience below) used to land them in S14_AP_OUT's F_HILLS instead,
     * with the wrong script. Asset-only archives (HERO, ENEMIES, HIGHPOLY)
     * still roam, since they have no .ASW at all. */
    {
        asset_index_set_level(g_ahf_list[saved_ahf]);        /* (2062) */
        snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[saved_ahf]);
        game_ahf_load(load_name);
        int ec0 = game_ahf_entry_count();
        for (int i = 0; i < ec0 && !found_asw; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            int len = strlen(p);
            if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
            found_asw = 1;
            if (strstr(p, "DUMMY.ASW"))
                fprintf(stderr, "[level] archive '%s' has only %s -- a script-only scene, loaded as is\n",
                        g_ahf_list[saved_ahf], p);
        }
        /* (676) An archive with its own SCRIPT\<name>.ASB and no .ASW at
         * all (VRMENU) is a scene the DC runs without a world: nothing to
         * roam for, and no grid of its .AOBs either. */
        if (!found_asw) {
            char want[128];
            snprintf(want, sizeof(want), "%s", g_ahf_list[saved_ahf]);
            char *dot = strrchr(want, '.'); if (dot) *dot = 0;
            for (int i = 0; i < ec0 && !script_only; i++) {
                const char *p = game_ahf_entry_path(i);
                const char *leaf = p ? strrchr(p, '\\') : NULL;
                leaf = leaf ? leaf + 1 : p;
                if (!leaf) continue;
                size_t wl = strlen(want);
                if (strncasecmp(leaf, want, wl) == 0 && strcasecmp(leaf + wl, ".ASB") == 0) script_only = 1;
            }
            if (script_only) {
                found_asw = 1;
                fprintf(stderr, "[level] archive '%s' has no .ASW -- a script-only scene\n", g_ahf_list[saved_ahf]);
            }
        }
    }
    for (int try = 0; try < g_ahf_count && !found_asw; try++) {
        int idx = (saved_ahf + try) % g_ahf_count;
        snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[idx]);
        game_ahf_load(load_name);
        int ec = game_ahf_entry_count();
        for (int i = 0; i < ec && !found_asw; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            int len = strlen(p);
            if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
            // Prefer real levels over DUMMY.ASW
            if (strstr(p, "DUMMY.ASW")) continue;
            g_current_ahf = idx;
            found_asw = 1;
        }
    }
    // Fallback: accept DUMMY.ASW
    if (!found_asw) {
        for (int try = 0; try < g_ahf_count; try++) {
            int idx = (saved_ahf + try) % g_ahf_count;
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[idx]);
            game_ahf_load(load_name);
            int ec = game_ahf_entry_count();
            for (int i = 0; i < ec && !found_asw; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
                g_current_ahf = idx;
                found_asw = 1;
            }
        }
    }

    // Clear old objects and try to load an ASW level file from archive
    pos_audio_clear_sources();
    objman_clear(objman_get_global()); asb_set_player_slot(-1);
    int asw_loaded = 0;
    int ec = game_ahf_entry_count();
    for (int i = 0; i < ec && !asw_loaded; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = strlen(p);
        if (len < 5 || strcasecmp(p + len - 4, ".ASW") != 0) continue;
        int n = asw_load_to_global(p);
        if (n > 0) {
            fprintf(stderr, "[level] Loaded ASW: %s (%d objects)\n", p, n);
    bspg_vcol_selftest();
            asw_loaded = 1;
        }
    }
    if (!asw_loaded && !script_only) level_spawn_aobs(NULL);

    // Load this level's .AGD (GameData: patrol paths, doors, items, dyno
    // props, LOAT points) from the same archive, if present. Not every AHF
    // has one (see docs/formats.md's AGD section). Debug-visualized only
    // (O key, see render_agd_markers()) -- no gameplay consumer wired up
    // yet (no native enemy-AI/pathfinding system exists on this port; AI
    // here is ASB-script-driven).
    agd_free(&g_level_agd);
    enemy_nav_broken_reset();   /* (771) FUN_8c094e6c zeroes DAT_8c147c44 with the level */
    ec = game_ahf_entry_count();
    for (int i = 0; i < ec; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = strlen(p);
        if (len < 5 || strcasecmp(p + len - 4, ".AGD") != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        int agd_size = game_ahf_entry_size();
        const uint8_t *agd_data = (const uint8_t *)game_ahf_entry_data();
        if (agd_data && agd_size > 0 && agd_load(&g_level_agd, agd_data, (size_t)agd_size)) {
            fprintf(stderr, "[level] Loaded AGD: %s (%d paths, %d doors, %d items, %d loat, %d dyno)\n",
                    p, g_level_agd.path_count, g_level_agd.door_count, g_level_agd.item_count,
                    g_level_agd.loat_count, g_level_agd.dyno_count);
        }
        break;
    }

    /* todo.md (502): FUN_8c0b5380 merkt sich den benannten Pfad
     * `Spiders_Path` einmal beim Anlegen des Vorrats, und FUN_8c0b630e
     * sucht beim Spawn dessen naechstgelegenen Punkt. Die Punkte stehen im
     * .AGD des Levels, dessen Datei hier liegt -- also wird der Pfad von
     * hier gereicht. Ohne Treffer bleibt der Vorrat ohne Pfad, und der
     * Index ist dann -1. */
    spider_pool_set_ground_fn(getenv("HH_SPIDER_GROUND_OLD") ? asb_spider_ground_old : asb_ground_height_dc);
    {   /* (1268) 0x8c0b56d6/0x8c0b57f2: FUN_8c0476e0(_dec, ...) with rec+0x28 =
         * 0x400 -- the enemy sight line.  HH_SPIDER_ROM=0 = the old _col test. */
        const char *e = getenv("HH_SPIDER_ROM");
        spider_pool_set_los_fn((e && e[0] == '0') ? asb_line_of_sight : asb_enemy_sight_line);
    }
    spider_pool_set_killed_fn(asb_spider_killed);
    spider_pool_set_event_fn(asb_spider_event);     /* (1783) */
    spider_pool_set_hit_fn(asb_spider_hit);
    searchlight_set_hide_fn(searchlight_hide_surfaces);
    searchlight_set_ray_fn(searchlight_ray);
    searchlight_set_caught_fn(searchlight_caught);
    glow_pool_set_pos_fn(glow_object_pos);
    glow_set_texture_fn(glow_lightmap_texture);
    glow_pool_selftest();
    vr_status_selftest();
    shadow_volume_selftest();
    race_gate_selftest();
    camera_slot_switch_selftest();
    avt_selftest();
    ama_selftest();
    aob_morph_selftest();
    aob_uvan_selftest();   /* (868) */
    aob_texa_count_selftest();   /* (878) HH_TEXA_COUNT_TEST=1 */
    morph_anim_selftest();
    follow_job_selftest();
    map_hud_reset_selftest();
    objtype_clip_slot_selftest();
    ui_marker_selftest();
    pause_menu_selftest();
    objectives_selftest();
    document_layout_selftest();
    document_screen_selftest();
    menu_options_selftest();
    document_screen_install();
    /* Der Scheinwerfer-Selbsttest haengt NICHT an API[553]: dessen
     * Aufrufstellen liegen alle im Ereignis-0x1e-Zweig ihrer Skripte und
     * werden passiv nie erreicht (todo.md 512). Ein Selbsttest, den man
     * nicht ausloesen kann, misst nichts. */
    searchlight_selftest();
    video_mode_selftest();
    hud_radar_alert_selftest();
    /* HH_CALL_API=<n> ruft EINEN Handler direkt auf. Kein erfundener
     * Aufrufort: manche APIs haben ihre einzige Aufrufstelle in
     * `HEADHUNTER.ASB`, dem Bootskript, das dieser Port nie laedt (todo.md
     * 493) -- und ein Handler, den man nicht ausloesen kann, laesst sich
     * nicht messen. Die Sonde ist ausdruecklich eine Sonde. */
    {
        extern const asb_api_fn g_asb_api_table[619];
        const char *ca = getenv("HH_CALL_API");
        if (ca) {
            int idx = (int)strtol(ca, NULL, 0);
            if (idx >= 0 && idx < 619 && g_asb_api_table[idx]) {
                fprintf(stderr, "[probe] rufe API[%d] direkt\n", idx);
                g_asb_api_table[idx](NULL);
            }
        }
    }
    spider_pool_set_path(NULL, 0);
    for (int i = 0; i < g_level_agd.path_count; i++) {
        const AgdPath *ap = &g_level_agd.paths[i];
        if (!ap->name || ap->is_search_points) continue;
        if (strcasecmp(ap->name, "Spiders_Path") != 0) continue;
        int n = ap->point_count;
        if (n > SPIDER_PATH_MAX) n = SPIDER_PATH_MAX;
        SpiderPathPoint *pts = (SpiderPathPoint *)calloc((size_t)(n > 0 ? n : 1),
                                                         sizeof(SpiderPathPoint));
        if (!pts) break;
        for (int k = 0; k < n; k++) {
            pts[k].pos[0] = ap->points[k].pos[0];
            pts[k].pos[1] = ap->points[k].pos[1];
            pts[k].pos[2] = ap->points[k].pos[2];
            /* todo.md (507): FUN_8c0b55b2 laeuft ueber genau diese
             * Nachbarliste -- der DC liest sie bei +0x10/+0x14 des
             * Pfadpunkts, also demselben Feldpaar, das AgdPathPoint fuehrt. */
            int lc = ap->points[k].link_count;
            if (lc > SPIDER_PATH_LINKS_MAX) lc = SPIDER_PATH_LINKS_MAX;
            for (int j = 0; j < lc; j++) pts[k].links[j] = ap->points[k].links[j];
            pts[k].link_count = lc;
        }
        spider_pool_set_path(pts, n);
        free(pts);
        break;
    }

    start_ambient_loops();

    /* Spawn Jack first so API[14] returns a valid slot in the single script run,
     * and so level_spawn_jack() populates the ENEMIES.AHF model registry before
     * API[368] NPC spawning executes. */
    level_spawn_jack();
    level_reload_scripts();
    /* todo.md (494): levels whose script never calls API[226] never reach
     * asb_apply_level_spawn(). The engine's own scene registry has an entry
     * transform for them -- the sixteen LICENCE_* races have one ONLY there.
     * No-op when a script already staged an anchor. */
    asb_apply_registry_spawn(game_ahf_get_name());
    level_spawn_enemies();  /* PPF fallback — skipped when scripts already spawned NPCs */

    // Compute bounding box and frame camera on loaded objects
    camera_init(&g_cam);
    camera_set_active(&g_cam);
    g_cam.fov_y = g_config.fov_degrees * 3.14159f / 180.0f;
    g_cam.target_fov = g_cam.fov_y;
    camera_set_base_fov(&g_cam, g_cam.fov_y);                /* (2019) */
    level_frame_camera(&g_cam);

    signal(SIGUSR1, sig_usr1);
    signal(SIGUSR2, sig_usr2);
    level_inited = 1;
    asb_checkpoint_save();      /* (668) FUN_8c0954b4: the checkpoint on the way in */
    fprintf(stderr, "[level] level load took %u ms\n", (unsigned)(SDL_GetTicks() - g_level_init_t0));
    return 1;
}

/* Heuristic forward-locomotion speed for a clip name, or 0 if the clip
 * isn't a forward-walking/running cycle. Ground-truthed as necessary: a
 * Ghidra trace of the real per-frame root-motion consumer chain
 * (FUN_8c020296 -> FUN_8c07eb2c -> FUN_8c07f286/FUN_8c07e924) found POSI/
 * POS2 is read, blended and even overridden by gameplay state every frame,
 * but never accumulated into a persistent world position anywhere in that
 * chain -- consistent with the live-tested raw values (periodic per gait
 * cycle, net displacement ~0, amplitude just scales with gait intensity).
 * So the retail engine most likely does NOT derive walking distance from
 * the animation data either; it uses a fixed gameplay speed instead (same
 * as this port's own WASD movement, which is already fully decoupled from
 * clip data). This mirrors that: a name-classified constant speed, not
 * data-driven. Speeds aren't ground-truthed (no real distance source
 * exists to derive them from) -- 500u/s for RUN matches the existing WASD
 * speed constant below; WALK is an approximation at half that. */
static float locomotion_clip_speed(const char *name)
{
    /* (703) Now ground-truthed after all, from the clips' own POS2 tracks
     * (root_motion.h): RUN covers 358.5 units in 20 frames = 538 u/s,
     * WALK 159.9 in 40 = 120 u/s. */
    if (!name) return 0.0f;
    if (strncasecmp(name, "RUN", 3) == 0) return 538.0f;
    if (strncasecmp(name, "CROUCH_WALK", 11) == 0) return 120.0f;
    if (strncasecmp(name, "WALK", 4) == 0 && strstr(name, "STAIRS") == NULL) return 120.0f;
    return 0.0f;
}

/* (1959) THE PAD LAYOUT OF THE MODE.  Every mode change re-registers the pad
 * keys (FUN_8c073870 -> FUN_8c08e704 -> FUN_8c08dce8): mode 10, the text box,
 * gets keys 2 and 3 (A, B) only, mode 0xf key 2, mode 0x11 nothing.  The hero
 * tick goes on in all three but the stick (keys 7..10), the triggers and the
 * rest read 0: Jack stands until the text is dismissed.  Rolling and using ask
 * for mode 5 on top (0x8c1039f6, 0x8c105688).
 * A key still down when the layout returns is no new press -- the DC takes the
 * edge from the hardware word (+0x10) -- so it stays hidden until released.
 * HH_MODE_PAD_OLD=1 = alt. */
static int s_mode_pad_off;               /* this tick runs without the hero's pad */

static void mode_pad_filter(void)
{
    static const int gone[] = { SDL_SCANCODE_W, SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D,
        SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
        SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL,
        SDL_SCANCODE_LALT, SDL_SCANCODE_RALT, SDL_SCANCODE_X };
    static const int edge[] = { SDL_SCANCODE_E, SDL_SCANCODE_Q, SDL_SCANCODE_Z, SDL_SCANCODE_G,
        SDL_SCANCODE_V, SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3 };
    enum { N_GONE = sizeof gone / sizeof gone[0], N_EDGE = sizeof edge / sizeof edge[0] };
    static int old = -1, last = 0;
    static unsigned char wait_key[N_EDGE];
    static uint32_t wait_btn;
    if (old < 0) { const char *e = getenv("HH_MODE_PAD_OLD"); old = e && e[0] == '1'; }
    int m = game_mode_get();
    s_mode_pad_off = !old && asb_get_player_slot() >= 0 && (m == 10 || m == 0xf || m == 0x11);
    int back = last && !s_mode_pad_off;
    if (s_mode_pad_off != last) {
        static int tr = -1;
        if (tr < 0) tr = getenv("HH_MODE_PAD_TRACE") != NULL;
        if (tr) fprintf(stderr, "[modepad] Modus %d: Heldeneingabe %s (Bild %u, Tasten %x)\n", m,
                        s_mode_pad_off ? "ab" : "an", (unsigned)kmyGetFrameCount(), (unsigned)g_input.gp_buttons);
        last = s_mode_pad_off;
    }
    const uint32_t a = 1u << SDL_CONTROLLER_BUTTON_A, start = 1u << SDL_CONTROLLER_BUTTON_START;
    const uint32_t y = 1u << SDL_CONTROLLER_BUTTON_Y;
    if (s_mode_pad_off) {
        wait_btn = g_input.gp_buttons & ~(start | y);
        for (int i = 0; i < N_EDGE; i++) wait_key[i] = g_input.keys[edge[i]] != 0;
        g_input.gp_left_x = g_input.gp_left_y = 0.0f;
        g_input.gp_trigger_l = g_input.gp_trigger_r = 0.0f;
        g_input.gp_buttons &= start | (m == 0xf ? a : 0u);      /* 0xf: A cuts the close-up short */
        for (int i = 0; i < N_GONE; i++) g_input.keys[gone[i]] = 0;
        for (int i = 0; i < N_EDGE; i++) if (!(m == 0xf && edge[i] == SDL_SCANCODE_E)) g_input.keys[edge[i]] = 0;
        return;
    }
    if (back) {     /* the press that closed the box came in after the last masked tick */
        wait_btn = g_input.gp_buttons & ~(start | y);
        for (int i = 0; i < N_EDGE; i++) wait_key[i] = g_input.keys[edge[i]] != 0;
    }
    wait_btn &= g_input.gp_buttons;                             /* released = armed again */
    g_input.gp_buttons &= ~wait_btn;
    for (int i = 0; i < N_EDGE; i++) {
        if (!g_input.keys[edge[i]]) wait_key[i] = 0;
        else if (wait_key[i]) g_input.keys[edge[i]] = 0;
    }
}

static int level_scene_tick(float dt);

static int level_scene_update(float dt)
{
    const InputState real = g_input;
    mode_pad_filter();
    int rc = level_scene_tick(dt);
    memcpy(g_input.keys, real.keys, sizeof g_input.keys);
    g_input.gp_buttons   = real.gp_buttons;
    g_input.gp_left_x    = real.gp_left_x;    g_input.gp_left_y    = real.gp_left_y;
    g_input.gp_trigger_l = real.gp_trigger_l; g_input.gp_trigger_r = real.gp_trigger_r;
    return rc;
}

/* (2067) HH_FLOAT_AUDIT: lower edge of every placed model (name with a path)
 * against the highest level triangle under it.  gap > 0 floats, < 0 is sunk.
 * A probe, not ROM. */
static float audit_support(const ObjectManager *mgr, int self, float x, float z, float top)
{
    float best = -1e9f;
    for (int i = 0; i < mgr->count; i++) {
        const GameObject *o = mgr->slots[i];
        if (i == self || !o || !o->aob_model || !(o->flags & OBJ_FLAG_VISIBLE)) continue;
        const AOBModel *m = o->aob_model;
        if (m->node_count >= 20) continue;
        int p = 0;
        for (int f = 0; f < m->surface_count; f++)
            for (int t = 0; t < m->surf_strip_count[f]; t++) {
                int n = m->surf_strip_lens[f][t];
                float w[3][3];
                for (int c = 0; c < n && p + c < m->index_count; c++) {
                    const AOBVertex *v = &m->vertices[m->indices[p + c]];
                    float l[3] = { v->x, v->y, v->z };
                    memcpy(w[0], w[1], sizeof(w[0])); memcpy(w[1], w[2], sizeof(w[0]));
                    obj_local_to_world(o, l, w[2]);
                    if (c < 2) continue;
                    float d = (w[1][2]-w[2][2])*(w[0][0]-w[2][0]) + (w[2][0]-w[1][0])*(w[0][2]-w[2][2]);
                    if (fabsf(d) < 1e-3f) continue;
                    float a = ((w[1][2]-w[2][2])*(x-w[2][0]) + (w[2][0]-w[1][0])*(z-w[2][2])) / d;
                    float b = ((w[2][2]-w[0][2])*(x-w[2][0]) + (w[0][0]-w[2][0])*(z-w[2][2])) / d;
                    if (a < 0 || b < 0 || a + b > 1) continue;
                    float y = a*w[0][1] + b*w[1][1] + (1-a-b)*w[2][1];
                    if (y <= top && y > best) best = y;
                }
                p += n;
            }
    }
    return best;
}
static void float_audit(void)
{
    const ObjectManager *mgr = objman_get_global();
    for (int i = 0; mgr && i < mgr->count; i++) {
        const GameObject *o = mgr->slots[i];
        if (!o || !o->aob_model || !strchr(o->name, '\\') || !(o->flags & OBJ_FLAG_VISIBLE)) continue;
        const AOBModel *m = o->aob_model;
        float lo = 1e9f, hi = -1e9f, cx = 0, cz = 0, px[8], pz[8]; int nv = 0, np = 0;
        for (int v = 0; v < m->vertex_count; v++) {
            float l[3] = { m->vertices[v].x, m->vertices[v].y, m->vertices[v].z }, w[3];
            obj_local_to_world(o, l, w);
            if (w[1] < lo) lo = w[1];
            if (w[1] > hi) hi = w[1];
            cx += w[0]; cz += w[2]; nv++;
        }
        if (!nv) continue;
        cx /= nv; cz /= nv; px[np] = cx; pz[np++] = cz;
        for (int v = 0; v < m->vertex_count && np < 8; v++) {
            float l[3] = { m->vertices[v].x, m->vertices[v].y, m->vertices[v].z }, w[3];
            obj_local_to_world(o, l, w);
            if (w[1] < lo + 2.0f) { px[np] = cx + 0.8f*(w[0]-cx); pz[np++] = cz + 0.8f*(w[2]-cz); }
        }
        float gap = 1e9f;
        for (int q = 0; q < np; q++) {
            float g = lo - audit_support(mgr, i, px[q], pz[q], 0.5f*(lo+hi));
            if (fabsf(g) < fabsf(gap)) gap = g;
        }
        fprintf(stderr, "[float] %d '%s' Mitte (%.0f %.0f) y %.1f..%.1f Abstand %.1f Knoten %d rot (%.2f %.2f %.2f)\n",
                i, o->name, cx, cz, lo, hi, gap, m->node_count, o->rot[0], o->rot[1], o->rot[2]);
    }
}

static int level_scene_tick(float dt)
{
    /* (2029) A film stops the game: FUN_8c09e904 comes back when it is over.
     * The port let the level run on under it -- enemies walked and shot, Jack
     * obeyed the pad, scripts and timers went on. */
    if (fmv_player_freezes()) { fmv_player_tick(); return 0; }
    camera_slot_driven(CAMERA_DRIVE_BEGIN);                     /* (1961) */
    /* (706) FUN_8c04d830, the level simulation, runs only with bit 0x2 of
     * the mode's tick flags: objects freeze and the hero takes no
     * movement under the pause menu, the result screen and the VR menu. */
    int sim = (game_mode_tick_flags(game_mode_get()) & GM_TICK_LEVEL) != 0;
    /* (809) ...and inside it the object tick skips the HERO tick FUN_8c103168
     * in modes 0/18/23/29 (0x8c0f1dfc): during a cutscene (0x17, (808)) Jack
     * neither moves nor fires, while the world keeps running. */
    int hero_sim = sim && game_mode_runs_hero(game_mode_get());
    {   /* (1783) mode 29: the pad steers the spider, Jack stands */
        float st = g_input.gp_left_x;
        if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT])  st = -1.0f;
        if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT]) st =  1.0f;
        int a = g_input.keys[SDL_SCANCODE_E] || g_input.keys[SDL_SCANCODE_RETURN] ||
                (g_input.gp_buttons & (1u << SDL_CONTROLLER_BUTTON_A));
        {   /* HH_SPIDER_PAD="<f>:<steer>,..." with steer 9 = A on that frame */
            static const char *e = NULL; static int init = 0; static float held = 0.0f;
            if (!init) { init = 1; e = getenv("HH_SPIDER_PAD"); }
            for (const char *p = e; p && *p; ) {
                int f = 0; float v = 0.0f, pressed = 0.0f;
                if (sscanf(p, "%d:%f", &f, &v) == 2 && f == (int)kmyGetFrameCount()) { if (v == 9.0f) pressed = 1.0f; else held = v; }
                if (pressed > 0.0f) a = 1;
                p = strchr(p, ','); if (p) p++;
            }
            if (e) st = held;
        }
        if (sim) spider_view_input(st, a != 0);
        if (spider_view_active()) hero_sim = 0;
    }
    /* (707) objman_update_all() used to be called HERE as well as after
     * the movement block below -- every clip advanced 2/60 s per 60-Hz
     * frame, i.e. 60 clip frames a second against the DC's 30 (one tick
     * per 30-Hz frame, the same rate the timer service (677) counts in).
     * Measured with HH_ROOT_TRACE: anim_time +0.033 per frame at
     * HH_FIXED_DT=60.  One update per frame now, the one below. */
    anim_slot_check();   /* (602) misst je Bild, siehe src/anim_slot_check.c */
    obj_by_name_check(); /* (619) HH_OBJNAME_TEST, siehe src/obj_by_name.c */
    {   /* (605) Hoechststand des Allokators einmal melden -- die Groessen
         * in memory.h und game_init.c sind damit gemessen, nicht geraten. */
        static int said;
        if (!said && getenv("HH_MEM_PEAK")) {
            said = 1;
            fprintf(stderr, "[mem] Hoechststand: %d Eintraege von %d, %d von %d Bytes\n",
                    mem_peak_entries(), MEM_MAX_ENTRIES,
                    mem_peak_bytes(), 16 * 1024 * 1024);
        }
    }

    /* Gamepad button edge detection (pressed this frame, not last) */
    uint32_t gp_pressed = g_input.gp_buttons & ~level_gp_prev_buttons;
    level_gp_prev_buttons = g_input.gp_buttons;


#define GP_BTN(b) ((uint32_t)1u << (b))
    /* (643) Fire: E or the right-stick click (the DC's A button is taken by
     * the ASW reload above).  Edge only -- FUN_8c10ee2c's hold counter. */
    {
        static int prev_fire = 0;
        /* (1411) Pad A schiesst wie auf der DC (Taste 2, (711)); frei geworden,
         * seit Pad A mit Held nicht mehr das Level neu laedt. */
        int fire_now = g_input.keys[SDL_SCANCODE_E] ||
                       (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_RIGHTSTICK)) ||
                       (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A));
        {   /* (946) HH_FIRE_TEST=1 with the NeuroStunner: hold 70 frames, let go 20 */
            static int ft = -1, ff = 0;
            if (ft < 0) { const char *fe = getenv("HH_FIRE_TEST"); ft = (fe && fe[0] == '1'); }
            if (ft && (hero_weapon_current() == 3 || hero_weapon_current() == 6)) {   /* (966) auch die Rakete */
                fire_now = (ff++ % 90) < 70;
                if (hero_weapon_magazine() <= 0) hero_weapon_refill_all();
            }
        }
        {   /* (1415) HH_FIRE_MASH=N: Feuertaste N Bilder an, N aus (Dauerhaemmern) */
            static int fm = -1, mf = 0;
            if (fm < 0) { const char *me = getenv("HH_FIRE_MASH"); fm = me ? atoi(me) : 0; }
            static int nr = -1;   /* (1540) HH_FIRE_MASH_NOREFILL=1: das leere Magazin stehen lassen */
            if (nr < 0) { const char *ne = getenv("HH_FIRE_MASH_NOREFILL"); nr = (ne && ne[0] == '1'); }
            if (fm > 0) { fire_now = ((mf++ / fm) & 1) == 0; if (!nr && hero_weapon_magazine() <= 0) hero_weapon_refill_all(); }
        }
        if (rider_unarmed()) fire_now = 0;
        if (hero_sim) {   /* (809) aim, fire, weapon, armour: all hero tick */
            hero_weapon_note_fire_held(fire_now && !player_death_active());     /* (804) */
            {   /* (1415) Zeilenbyte +2 == 1 (MP5, NeuroStunner): HALTEN parkt den
                 * Schuss (0x8c105bd8), sonst nur der Druck (Riegel ctx+0x12c).
                 * HH_AUTOFIRE_OLD=1 = immer nur die Flanke. */
                static int af_old = -1;
                if (af_old < 0) { const char *e = getenv("HH_AUTOFIRE_OLD"); af_old = (e && e[0] == '1'); }
                const WeaponClips *wc = weapon_clips(hero_weapon_current());
                int autow = !af_old && wc && ((wc->flags >> 16) & 0xffu) != 0 && hero_weapon_current() != 3;
                player_fire_tick((autow ? fire_now : (fire_now && !prev_fire)) && !player_death_active());   /* (667) */
            }
        }
        prev_fire = fire_now;
    }
    /* Gamepad mapping:
       LB  → cycle archive (SPACE)   RB  → cycle anim clip (N)
       A   → load ASW                B   → toggle animation (M)
       Y   → toggle fog (F)          X   → toggle markers (O)
       Start → switch scene (L) */

    /* (1411) Die Entwicklertasten dieses Blocks wirkten auch mit Held -- im
     * Spiel und im Hauptmenue (das einen unsichtbaren Helden hat): Pad A bzw.
     * Taste A (= WASD links!) lud das Level neu, LB/Leertaste wechselte das
     * Archiv, RB blaetterte Clips, X schaltete Marker. Wie schon F/M: nur
     * ohne Helden. HH_DEV_PAD=1 = alt. */
    static int dev_old = -1;
    if (dev_old < 0) { const char *e = getenv("HH_DEV_PAD"); dev_old = (e && e[0] == '1'); }
    int dev_ok = dev_old || asb_get_player_slot() < 0;
    if (dev_ok && (g_input.keys[SDL_SCANCODE_SPACE] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_LEFTSHOULDER)))) {
        if (!level_prev_space) {
            g_current_ahf = (g_current_ahf + 1) % g_ahf_count;
            fprintf(stderr, "[level] Loading AHF[%d/%d]: %s\n",
                    g_current_ahf + 1, g_ahf_count, g_ahf_list[g_current_ahf]);
            char load_name[256];
            snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[g_current_ahf]);
            if (game_ahf_load(load_name)) {
                objman_clear(objman_get_global()); asb_set_player_slot(-1);
                level_spawn_aobs(NULL);
                level_reload_scripts();
            }
        }
        level_prev_space = 1;
    } else {
        level_prev_space = 0;
    }

    // A / gp-A — load ASW level file from current archive
    if (dev_ok && (g_input.keys[SDL_SCANCODE_A] || (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_A)))) {
        if (!level_prev_a) {
            int count = game_ahf_entry_count();
            for (int i = 0; i < count; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5) continue;
                if (strcasecmp(p + len - 4, ".ASW") != 0) continue;
                pos_audio_clear_sources();
                objman_clear(objman_get_global()); asb_set_player_slot(-1);
                int n = asw_load_to_global(p);
                if (n <= 0) continue;
                fprintf(stderr, "[level] Loaded ASW: %s (%d objects)\n", p, n);
                start_ambient_loops();
                level_spawn_jack();
                level_reload_scripts();
                level_spawn_enemies();
                level_frame_camera(&g_cam);
                break;
            }
        }
        level_prev_a = 1;
    } else {
        level_prev_a = 0;
    }

    // C — toggle collision mesh wireframe overlay
    if (g_input.keys[SDL_SCANCODE_C]) {
        if (!level_prev_c) {
            asw_toggle_collision_render();
            fprintf(stderr, "[level] Collision mesh toggled\n");
        }
        level_prev_c = 1;
    } else {
        level_prev_c = 0;
    }

    // H — toggle directional lighting (flat per-strip shading)
    if (g_input.keys[SDL_SCANCODE_H]) {
        if (!level_prev_h) {
            static int lighting_on = 0;
            lighting_on ^= 1;
            kmySetLighting(lighting_on);
            fprintf(stderr, "[level] Lighting %s\n", lighting_on ? "ON" : "OFF");
        }
        level_prev_h = 1;
    } else {
        level_prev_h = 0;
    }

    // F / gp-Y — toggle depth fog
    /* (1025) with a hero, pad Y is the wall cover -- fog stays on F */
    if (g_input.keys[SDL_SCANCODE_F] || (asb_get_player_slot() < 0 && (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_Y)))) {
        if (!level_prev_f) {
            static int fog_on = 0;
            fog_on ^= 1;
            if (fog_on)
                kmySetFog(1, 0.005f, 0.03f, 0.04f, 0.07f);
            else
                kmySetFog(0, 0.005f, 0.0f, 0.0f, 0.0f);
            fprintf(stderr, "[level] Fog %s\n", fog_on ? "ON" : "OFF");
        }
        level_prev_f = 1;
    } else {
        level_prev_f = 0;
    }

    // J — re-spawn Jack from HERO.AHF at scene center, re-run scripts
    if (g_input.keys[SDL_SCANCODE_J]) {
        if (!level_prev_j) {
            if (level_spawn_jack() && asb_get_player_slot() >= 0)
                level_reload_scripts();
        }
        level_prev_j = 1;
    } else {
        level_prev_j = 0;
    }

    // M / gp-B — toggle animation pause on all animated objects
    /* (1007) with a hero, pad B is his roll -- the pause stays on M */
    if (g_input.keys[SDL_SCANCODE_M] || (asb_get_player_slot() < 0 && (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_B)))) {
        if (!level_prev_m) {
            ObjectManager *mgr = objman_get_global();
            int count = objman_count(mgr);
            int toggled = 0;
            for (int oi = 0; oi < count; oi++) {
                GameObject *o = objman_get(mgr, oi);
                if (!o || !o->anim) continue;
                o->anim_playing = !o->anim_playing;
                toggled++;
            }
            fprintf(stderr, "[level] Toggled animation on %d object(s)\n", toggled);
        }
        level_prev_m = 1;
    } else {
        level_prev_m = 0;
    }

    // N / gp-RB — cycle animation clip on the first animated object
    if (g_input.keys[SDL_SCANCODE_N] || (dev_ok && (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)))) {
        if (!level_prev_n) {
            ObjectManager *mgr = objman_get_global();
            int count = objman_count(mgr);
            for (int oi = 0; oi < count; oi++) {
                GameObject *o = objman_get(mgr, oi);
                if (!o || !o->anim || o->anim->clip_count < 2) continue;
                obj_blend_to_clip(o, (o->anim_clip + 1) % o->anim->clip_count);
                fprintf(stderr, "[level] Blend to clip %d/%d on '%s'\n",
                        o->anim_clip + 1, o->anim->clip_count, o->name);
                break;
            }
        }
        level_prev_n = 1;
    } else {
        level_prev_n = 0;
    }

    /* T — A/B the per-surface texture filter (todo.md (51)/(53)).
     * Cycles per-surface (correct, honours FILT/BILI) -> force bilinear
     * (what the port did before) -> force point sampling (exaggerated, makes
     * the difference obvious). The filter is a SAMPLING property, so unlike
     * texture content it cannot be checked against a Flycast dump -- flipping
     * it live in one scene is the only way to judge it. The active override
     * is shown in the debug status line so it can't be left on unnoticed. */
    if (g_input.keys[SDL_SCANCODE_T]) {
        if (!level_prev_t) {
            static const char *names[3] = { "PER-SURFACE (correct)",
                                            "FORCE BILINEAR (pre-fix)",
                                            "FORCE POINT" };
            int m = (kmyGetFilterOverride() + 1) % 3;
            kmySetFilterOverride(m);
            fprintf(stderr, "[level] Texture filter: %s\n", names[m]);
        }
        level_prev_t = 1;
    } else {
        level_prev_t = 0;
    }

    // O / gp-X — toggle position markers for non-geometry objects
    if (g_input.keys[SDL_SCANCODE_O] || (dev_ok && (gp_pressed & GP_BTN(SDL_CONTROLLER_BUTTON_X)))) {
        if (!level_prev_o) {
            g_show_markers = !g_show_markers;
            fprintf(stderr, "[level] Object markers %s\n", g_show_markers ? "ON" : "OFF");
        }
        level_prev_o = 1;
    } else {
        level_prev_o = 0;
    }

    // F1 — toggle debug overlay (entity inspector, script trace, draw-call stats)
    if (g_input.keys[SDL_SCANCODE_F1]) {
        if (!level_prev_f1) {
            debug_overlay_toggle();
            fprintf(stderr, "[level] Debug overlay %s\n", debug_overlay_enabled() ? "ON" : "OFF");
        }
        level_prev_f1 = 1;
    } else {
        level_prev_f1 = 0;
    }

    // S — play first ADP in current archive (or cycle archives to find one)
    if (g_input.keys[SDL_SCANCODE_S]) {
        if (!level_prev_s) {
            if (level_sound_ch >= 0) {
                acDigiClose(level_sound_ch);
                level_sound_ch = -1;
            }
            level_sound_index = 0;
            // Find first ADP file — scan current archive, then cycle through
            // all archives until we find one with ADP files
            int count = game_ahf_entry_count();
            const char *found_adp = NULL;
            int found_archive = g_current_ahf;
            for (int i = 0; i < count; i++) {
                const char *p = game_ahf_entry_path(i);
                if (!p) continue;
                int len = strlen(p);
                if (len < 5) continue;
                if (strcasecmp(p + len - 4, ".ADP") != 0) continue;
                found_adp = p;
                break;
            }

            if (!found_adp) {
                int saved_idx = g_current_ahf;
                for (int a = 1; a <= g_ahf_count; a++) {
                    int try_idx = (saved_idx + a) % g_ahf_count;
                    char load_name[256];
                    snprintf(load_name, sizeof(load_name), "AHFDATA_%s", g_ahf_list[try_idx]);
                    if (game_ahf_load(load_name)) {
                        int ec = game_ahf_entry_count();
                        for (int i = 0; i < ec; i++) {
                            const char *p = game_ahf_entry_path(i);
                            if (!p) continue;
                            int len = strlen(p);
                            if (len < 5) continue;
                            if (strcasecmp(p + len - 4, ".ADP") != 0) continue;
                            found_adp = p;
                            found_archive = try_idx;
                            break;
                        }
                    }
                    if (found_adp) {
                        g_current_ahf = found_archive;
                        break;
                    }
                }
            }

            if (found_adp) {
                level_sound_ch = a64LoadSound(found_adp);
                if (level_sound_ch >= 0) {
                    fprintf(stderr, "[audio] Playing: %s (ch=%d)\n", found_adp, level_sound_ch);
                    acDigiRequestEvent(level_sound_ch, 0);
                    char title[128];
                    const char *base = strrchr(found_adp, '\\');
                    base = base ? base + 1 : found_adp;
                    snprintf(title, sizeof(title), "%s [%s]", g_ahf_list[found_archive], base);
                    kmySetWindowTitle(title);
                }
            } else {
                fprintf(stderr, "[audio] No ADP file found in any archive\n");
            }
        }
        level_prev_s = 1;
    } else {
        level_prev_s = 0;
    }

    // 5 — dispatch test event=9 (state 8) to all level scripts
    if (g_input.keys[SDL_SCANCODE_5]) {
        if (!level_prev_5) {
            fprintf(stderr, "[level] test: dispatch event=9 arg0=8 (cur state=%d)\n",
                    asb_get_game_state());
            asb_manager_dispatch_all(&g_level_scripts, 9, 8, 0);
        }
        level_prev_5 = 1;
    } else {
        level_prev_5 = 0;
    }

    // P — save screenshot (also SIGUSR1)
    if (g_filter_toggle_flag) {
        g_filter_toggle_flag = 0;
        kmySetFilterOverride((kmyGetFilterOverride() + 1) % 3);
    }
    {   /* (1393) HH_SHOT_AT="<frame>:<path>": one screenshot at that frame */
        static int at = -2; static char path[400];
        if (at == -2) { const char *e = getenv("HH_SHOT_AT"); at = -1;
                        if (e && sscanf(e, "%d:%399[^\n]", &at, path) != 2) at = -1; }
        if (at >= 0 && (int)kmyGetFrameCount() == at) { kmySaveScreenshot(path); fprintf(stderr, "[shot] Bild %d -> %s\n", at, path); }
    }
    {   /* HH_SHOT_SERIES="<start>:<n>:<prefix>": n Bilder hintereinander (Flackern) */
        static int st = -2, n = 0; static char pre[380];
        if (st == -2) { const char *e = getenv("HH_SHOT_SERIES"); st = -1;
                        if (e && sscanf(e, "%d:%d:%379[^\n]", &st, &n, pre) != 3) st = -1; }
        int f = (int)kmyGetFrameCount();
        static int step = 0;                         /* HH_SHOT_STEP=<k>: every k-th frame */
        if (!step) { const char *e = getenv("HH_SHOT_STEP"); step = e ? atoi(e) : 1; if (step < 1) step = 1; }
        if (st >= 0 && f >= st && f < st + n && (f - st) % step == 0) { char p2[400]; snprintf(p2, sizeof p2, "%s%03d.ppm", pre, f - st); kmySaveScreenshot(p2); }
    }
    if (g_save_screenshot_flag) {
        g_save_screenshot_flag = 0;
        /* Fixed name so scripted captures stay predictable; the directory
         * comes from headhunter.cfg's screenshot_dir (default /tmp). */
        char shot[512];
        paths_output_file("screenshot", "hh_shot.ppm", shot, sizeof(shot));
        kmySaveScreenshot(shot);
    }
    if (g_input.keys[SDL_SCANCODE_P]) {
        if (!level_prev_p) {
            kmySaveScreenshotNumbered();
        }
        level_prev_p = 1;
    } else {
        level_prev_p = 0;
    }

    /* Arrow keys / WASD + left stick — move player or pan camera.
     * If a player object is spawned (Jack), move Jack in XZ and lock the
     * camera target to follow him.  Without Jack, fall back to camera pan. */
    {
        static int jack_was_moving = 0;
        int    player_slot = asb_get_player_slot();
        GameObject *player = (player_slot >= 0)
                             ? objman_get(objman_get_global(), player_slot) : NULL;

        float sy = sinf(g_cam.yaw), cy_yaw = cosf(g_cam.yaw);
        float fwd_x = -sy, fwd_z = -cy_yaw;
        float rgt_x =  cy_yaw, rgt_z = -sy;
        /* (661) Screen-right in the left-handed world is the other way. */
        if (kmyWorldMirrored()) { rgt_x = -rgt_x; rgt_z = -rgt_z; }

        if (player) {
            /* Player mode: move Jack in the camera-forward/right direction --
             * (703) at RUN's 538 u/s, or WALK's 120 u/s on a light stick
             * (magnitude below 0.5) or with SHIFT held. */
            float speed = 538.0f * dt;
            int walking = 0;
            float dx = 0.0f, dz = 0.0f;

            /* HH_HERO_GOTO="<frame>:<x>:<y>:<z>[:yaw]" -- put the hero
             * down there (708: a zone's camera, headless). */
            {
                static const char *e = NULL; static int parsed = 0, done = 0, fr = 0;
                if (!parsed) { parsed = 1; e = getenv("HH_HERO_GOTO"); }
                fr++;
                int f; float gx, gy, gz, gyaw = 0.0f;
                if (e && !done && sscanf(e, "%d:%f:%f:%f:%f", &f, &gx, &gy, &gz, &gyaw) >= 4 && fr >= f) {
                    e = strchr(e, ';'); if (e) e++; else done = 1;      /* several: "<frame>:...;<frame>:..." */
                    obj_set_pos(player, gx, gy, gz);
                    player->rot[1] = gyaw;
                    hero_turn_reset();                  /* (792) a teleport: forget the turn target */
                    player->phys_last_safe_valid = 0;
                    fprintf(stderr, "[test] hero to (%.0f, %.0f, %.0f) yaw %.2f at frame %d (Bildzaehler %u)\n", gx, gy, gz, gyaw, fr, (unsigned)kmyGetFrameCount());
                }
            }
            /* HH_WALK_TEST=1: hold W from frame 150 to 450 (headless
             * check of footsteps, run clip and facing). */
            static int walk_test = -1, walk_frames = 0, walk_from = 150, walk_to = 450;
            static char walk_side = 0;
            if (walk_test < 0) {
                const char *e = getenv("HH_WALK_TEST");
                walk_test = e ? 1 : 0;
                /* (710) "<from>:<to>[:a|d]" -- a window and, for a curved
                 * walk round a corner, a held strafe key */
                if (e && strchr(e, ':')) { char sd[2] = {0, 0}; sscanf(e, "%d:%d:%1s", &walk_from, &walk_to, sd); walk_side = sd[0]; }
            }
            int test_w = walk_test && (++walk_frames >= walk_from && walk_frames < walk_to) && !s_mode_pad_off;
            int test_only = test_w ? walk_side : 0;      /* (1947) l / r / s = only left, right, back */
            if (test_only != 'l' && test_only != 'r' && test_only != 's') test_only = 0;
            if (test_only) {
                test_w = 0;
                if (test_only == 's') { dx -= fwd_x; dz -= fwd_z; }
                else { float sg = test_only == 'r' ? 1.0f : -1.0f; dx += rgt_x * sg; dz += rgt_z * sg; }
            }
            {   /* (1052) HH_HERO_POS_EVERY=<n>: Jacks Ort alle n Bilder */
                static int every = -1; static long fr = 0;
                if (every < 0) { const char *e = getenv("HH_HERO_POS_EVERY"); every = e ? atoi(e) : 0; }
                if (every > 0 && (++fr % every) == 0)
                    fprintf(stderr, "[hero] Bild %ld: (%.0f, %.0f, %.0f) Gier %.0f\n", fr,
                            player->pos[0], player->pos[1], player->pos[2], player->rot[1] * 57.29578f);
            }
            /* WASD */
            if (g_input.keys[SDL_SCANCODE_W] || g_input.keys[SDL_SCANCODE_UP] || test_w) { dx += fwd_x; dz += fwd_z; }
            {   /* (1055) HH_WALK_DIR="<von>:<bis>:<dx>:<dz>" -- gehen in eine feste
                 * WELTrichtung, unabhaengig von der Kamera */
                static int wd = -1, wd_from = 0, wd_to = 0, wd_n = 0; static float wdx = 0, wdz = 0;
                if (wd < 0) { const char *e = getenv("HH_WALK_DIR");
                              wd = (e && sscanf(e, "%d:%d:%f:%f", &wd_from, &wd_to, &wdx, &wdz) == 4) ? 1 : 0; }
                if (wd && ++wd_n >= wd_from && wd_n < wd_to) { dx += wdx; dz += wdz; }
            }
            if (g_input.keys[SDL_SCANCODE_S] || g_input.keys[SDL_SCANCODE_DOWN])  { dx -= fwd_x; dz -= fwd_z; }
            if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT] || (test_w && walk_side == 'a'))  { dx -= rgt_x; dz -= rgt_z; }
            if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT] || (test_w && walk_side == 'd')) { dx += rgt_x; dz += rgt_z; }
            /* (716) The DC's stick shaping (hero_input.c): y dead zone
             * of 1/6, octagon correction, magnitude under 0.1 = nothing,
             * walk tempo = magnitude / 0.95.  The keyboard is a full
             * stick. */
            int kb_move = (dx != 0.0f || dz != 0.0f);
            float tempo = kb_move ? 1.0f : 0.0f;
            {
                HeroStick st;
                hero_stick_shape(g_input.gp_left_x, -g_input.gp_left_y, &st);
                if (st.tempo > 0.0f) {
                    dx += rgt_x*st.x + fwd_x*st.y; dz += rgt_z*st.x + fwd_z*st.y;
                    if (st.tempo > tempo) tempo = st.tempo;
                }
                {   /* (1838) a camera cut keeps his heading (hero_input.h) */
                    float cam = obj_yaw_for_direction(fwd_x, fwd_z), len = sqrtf(dx * dx + dz * dz);
                    float want = len > 0.0f ? obj_yaw_for_direction(dx, dz) : cam;
                    float h = hero_cut_heading(want, want - cam, tempo > 1.0f ? 1.0f : tempo, dt * 30.0f);
                    if (h != want && len > 0.0f && hero_run_factor() <= 0.1f) { dx = -sinf(h) * len; dz = -cosf(h) * len; }
                }
            }
            {   /* (1947) HH_XHOLD_TURN_OLD=1 = alt: X held only lifted the strafe mode */
                static int old = -1;
                if (old < 0) { const char *e = getenv("HH_XHOLD_TURN_OLD"); old = (e && e[0] == '1'); }
                s_tank = !old && hero_sim && hero_target_x_held() && !bike_active() && !player_death_active() &&
                         !hero_wall_cover_active() && hero_wall_contact() <= 0.0f && !hero_roll_active();
                s_tank_side = s_tank_fwd = 0.0f;
                if (s_tank) {
                    HeroStick st;
                    hero_stick_shape(g_input.gp_left_x, -g_input.gp_left_y, &st);
                    if (st.tempo > 0.0f) { s_tank_side = st.x; s_tank_fwd = st.y; }
                    if (kb_move) {
                        s_tank_side = (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT] || test_only == 'r' ? 1.0f : 0.0f) -
                                      (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT] || test_only == 'l' ? 1.0f : 0.0f);
                        s_tank_fwd  = (g_input.keys[SDL_SCANCODE_W] || g_input.keys[SDL_SCANCODE_UP] || test_w ? 1.0f : 0.0f) -
                                      (g_input.keys[SDL_SCANCODE_S] || g_input.keys[SDL_SCANCODE_DOWN] || test_only == 's' ? 1.0f : 0.0f);
                    }
                    obj_forward_from_yaw(player->rot[1], &dx, &dz);
                    dx *= s_tank_fwd; dz *= s_tank_fwd;
                    tempo = fabsf(s_tank_fwd);
                    if (s_tank_fwd == 0.0f) { kb_move = 0; dx = dz = 0.0f; }
                }
            }
            /* (792) CORRECTED: the RIGHT TRIGGER is AIMING on the DC, not
             * running.  ctx+0xfc -- the factor hero_input.c ramps -- is the
             * weapon being raised: crossing 0.2 plays WalkSounds\Jack\
             * ArmWoosh and, with a firearm, Weapons\CockHammer (0x8c103f7e),
             * the pose mixer slows the walk to (1.5 - 0.5 * factor)
             * (0x8c10c88c), the player camera goes over the shoulder (788),
             * and only then does the hero lock a target (789).  Pad: R
             * trigger; keyboard: CTRL.  Running stays this port's own: a
             * movement key runs unless SHIFT is held or the gun is up -- the
             * DC's run is not read yet. */
            {
                static int fire_test = -1;
                if (fire_test < 0) { const char *e = getenv("HH_FIRE_TEST"); fire_test = (e && e[0] == '1') ? 1 : 0; }
                int aim_held = g_input.gp_trigger_r >= 0.1f ||
                               g_input.keys[SDL_SCANCODE_LCTRL] || g_input.keys[SDL_SCANCODE_RCTRL] ||
                               fire_test || hh_aim_test_now();   /* the probes aim */
                if (rider_unarmed()) aim_held = 0;                       /* (2013) RT is the throttle there */
                hero_aim_trigger_note(hero_sim && aim_held);             /* (1872) */
                /* (1870) 0x8c1065ac..0x8c1065d6: while he reloads (ctx+0x130) or a
                 * shot is parked (ctx+0x128) the gun goes up / stays up without
                 * the trigger.  HH_AIM_HOLD_OLD=1 = alt. */
                static int ah_old = -1;
                if (ah_old < 0) { const char *e = getenv("HH_AIM_HOLD_OLD"); ah_old = e && e[0] == '1'; }
                if (!ah_old && !player_death_active() && !bike_active() && (hero_weapon_reloading() || hero_aim_pose_pending())) aim_held = 1;
                float f = hero_run_factor_tick(hero_sim ? aim_held : 0, hero_sim ? dt * 30.0f : 0.0f);
                int shift = g_input.keys[SDL_SCANCODE_LSHIFT] || g_input.keys[SDL_SCANCODE_RSHIFT];
                int run_in = (kb_move && !shift) || tempo >= 1.0f;
                static float port_run = 0.0f;           /* this port's walk -> run ramp */
                float tgt = (hero_sim && run_in && f <= 0.2f && !hero_crouch_active()) ? 1.0f : 0.0f;   /* (1006) no run crouched */
                float step = 0.2f * dt * 30.0f;
                if (port_run < tgt) { port_run += step; if (port_run > tgt) port_run = tgt; }
                else                { port_run -= step; if (port_run < tgt) port_run = tgt; }
                walking = !(port_run > 0.2f);
                /* WALK's 120 u/s at the stick's tempo, blended towards
                 * RUN's 538 by the port's run ramp; with the gun up the
                 * DC's walk runs at (1.5 - 0.5 f) / 1.5 of its pace */
                speed = (120.0f * tempo * (1.0f - port_run) + 538.0f * port_run) *
                        ((1.5f - 0.5f * f) / 1.5f) * dt;
                if (hero_gait_on()) {                   /* (1849) hero_gait.h */
                    int cr = hero_crouch_active();
                    /* (1951) 0x8c104c58..0x8c104cbc, 0x8c104dc2..0x8c104dfe: he may run
                     * unless S[0x74] (ctx+0xfc > 0.5, 0x8c10376e); "factor == 0" is asked
                     * with X held only.  The port asked it always: a second of walking
                     * after every aim.  HH_AIM_RUN_OLD=1 = alt. */
                    static int ar_old = -1;
                    if (ar_old < 0) { const char *e = getenv("HH_AIM_RUN_OLD"); ar_old = e && e[0] == '1'; }
                    float gait_aim = (ar_old || hero_target_x_held() || f > 0.5f) ? f : 0.0f;
                    float x = kb_move ? (shift ? 0.5f : 1.0f) : tempo;
                    if (cr && !crouch_move_old()) x *= 1.0f - f;            /* (1868) */
                    if (!hero_sim || bike_active() || player_death_active() || hero_wall_cover_active() ||
                        ((hero_aim_pose_body_busy() || hero_roll_active()) && !hero_roll_keeps_gait())) hero_gait_reset();
                    else if (hero_roll_active()) ;                          /* (1953) state 3 leaves ctx+0xe4/+0xec alone */
                    else {
                        /* (2049) HH_BACK_RUN_OLD=1 = alt: X held and the stick back, he RAN backwards */
                        static int bk_old = -1;
                        if (bk_old < 0) { const char *e = getenv("HH_BACK_RUN_OLD"); bk_old = e && e[0] == '1'; }
                        if (!bk_old) hero_gait_back(s_tank && s_tank_fwd < 0.0f);
                        hero_gait_tick(x, gait_aim, cr, dt * 30.0f);
                        if (!bk_old && s_tank && s_tank_fwd < 0.0f && hero_gait_sign() > 0) {
                            /* still slowing down from going forwards */
                            s_tank_fwd = -s_tank_fwd; dx = -dx; dz = -dz;
                        }
                        if (hero_gait_sign() < 0) {
                            obj_forward_from_yaw(player->rot[1], &dx, &dz); dx = -dx; dz = -dz;
                        }
                    }
                    float wl = jack_cycle_len(player, cr ? "CROUCH_WALK" : "WALK"), rl = jack_cycle_len(player, "RUN");
                    if (wl <= 0.0f) wl = 159.9f;
                    if (rl <= 0.0f) rl = 358.5f;
                    hero_gait_set_clips(jack_clip_index(player, "WALK"), jack_clip_index(player, "STAND"));
                    walking = !hero_gait_wants_run_clip();
                    speed = hero_gait_speed(wl, rl) * hero_roll_way() * dt;   /* (1955) */
                    port_run = hero_gait_run();
                    if (dx == 0.0f && dz == 0.0f && gait_aim <= 0.0f && hero_gait_walk() > 0.1f)
                        obj_forward_from_yaw(player->rot[1], &dx, &dz);      /* he runs out */
                }
                /* HH_HERO_INPUT_TRACE=1: tempo, factors and speed every 15th frame while moving */
                static int tr = -1, trn = 0;
                if (tr < 0) tr = getenv("HH_HERO_INPUT_TRACE") ? 1 : 0;
                if (tr && (dx != 0.0f || dz != 0.0f) && (trn++ % 15) == 0)
                    fprintf(stderr, "[hero_input] tempo %.2f aim %.2f run %.2f (%s) speed %.0f u/s trigger %.2f\n",
                            tempo, f, port_run, walking ? "walk" : "run", speed / (dt > 0.0f ? dt : 1.0f), g_input.gp_trigger_r);
            }
            /* (706) the simulation is frozen: no movement input, the
             * menus below (result list, save, soft reset) still read keys */
            if (!hero_sim) { dx = dz = 0.0f; }

            /* (1006) the crouch, hero state 1 / ctx+0x1fc: L trigger or X */
            int crouch_busy = 0;
            if (hero_sim && !player_death_active()) {
                int ch = g_input.keys[SDL_SCANCODE_X] || g_input.gp_trigger_l >= 0.5f;
                {   /* (1842) a full stick gets him up while he aims or leans on a wall */
                    float m = sqrtf(dx * dx + dz * dz), y = player->rot[1], sd = 0.0f;
                    if (m > 0.0f) {                      /* right share, inflated like FUN_8c08da70 */
                        float a = fabsf((dx * -cosf(y) + dz * sinf(y)) / m), o = sqrtf(a < 1.0f ? 1.0f - a * a : 0.0f);
                        float fold = atan2f(a < o ? a : o, a < o ? o : a) * 1.2732395f;
                        sd = a * (1.0f + 0.41421f * fold) * (dx * -cosf(y) + dz * sinf(y) < 0.0f ? -1.0f : 1.0f);
                    }
                    ch = hero_crouch_key(ch, m > 0.0f ? tempo * 0.95f : 0.0f, sd, hero_run_factor(), hero_wall_contact(),
                                         hero_wall_side(), hero_wall_peek_dir() != 0, dt);
                }
                crouch_busy = hero_crouch_tick(player, ch, dt);
                /* (1007) the roll, hero state 3: pad B or Z, the stick's direction */
                int b = g_input.keys[SDL_SCANCODE_Z] || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_B));
                float sx = g_input.gp_left_x, sy = -g_input.gp_left_y;
                if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT])  sx = -1.0f;
                if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT]) sx =  1.0f;
                if (g_input.keys[SDL_SCANCODE_W] || g_input.keys[SDL_SCANCODE_UP])    sy =  1.0f;
                if (g_input.keys[SDL_SCANCODE_S] || g_input.keys[SDL_SCANCODE_DOWN])  sy = -1.0f;
                if (hero_roll_tick(player, b, sx, sy, ch, dt)) crouch_busy = 1;
                if (!hero_roll_active() && !crouch_busy && !bike_active() && !hero_action_active() &&
                    hero_fall_tick(player, dt)) { crouch_busy = 1; hero_gait_reset(); }      /* (1855) */
            }
            if (crouch_busy || jack_crouch_aim() || hero_hit_owns(player) || hero_grenade_busy() || hero_mine_busy()) { dx = dz = 0.0f; }   /* (1926) */

            int moving = (dx != 0.0f || dz != 0.0f);

            /* (699) Mode 6, the motorbike (a stand-in, bike.c): throttle
             * W/up/RT, brake S/down/LT, steer A/D/left stick. */
            int bike_owned = 0;
            if (hero_sim && bike_active() && !player_death_active()) {
                bike_cam_button(g_input.keys[SDL_SCANCODE_X] || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_X)));   /* (2020) */
                float thr = (g_input.keys[SDL_SCANCODE_W] || g_input.keys[SDL_SCANCODE_UP]) ? 1.0f : g_input.gp_trigger_r;
                float brk = (g_input.keys[SDL_SCANCODE_S] || g_input.keys[SDL_SCANCODE_DOWN]) ? 1.0f : g_input.gp_trigger_l;
                float str = g_input.gp_left_x;
                if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT])  str = -1.0f;
                if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT]) str =  1.0f;
                if (g_input.gp_left_y < -0.5f) thr = 1.0f;
                bike_owned = bike_tick(player, dt, thr, brk, str);
                if (bike_owned) { moving = 0; dx = dz = 0.0f; }
            }

            /* (693) Crate pushing, player state 8: the module takes the
             * hero over from the grab (RETURN / (A) before a crate on an
             * active push grid) until he lets go. */
            int crate_owned = 0;
            {
                static int prev_act = 0;
                int act = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER] ||
                          (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A));
                if (hero_sim && !player_death_active() && !title_screen_active() && !bike_owned) {
                    float m = sqrtf(dx*dx + dz*dz);
                    crate_owned = crate_push_tick(player, dt, m > 0.0f ? dx / m : 0.0f,
                                                  m > 0.0f ? dz / m : 0.0f, act && !prev_act);
                }
                prev_act = act;
                if (crate_owned) moving = 0;
            }
            /* (1042) a scripted hero action (hero state 6/7, hero_action.c)
             * owns him: approach, clip, report -- no stick movement */
            if (hero_sim && !player_death_active() && hero_action_tick(player, dt)) {
                moving = 0; dx = dz = 0.0f; crate_owned = 1;
            }
            if (hero_sim && hero_stealth_owns()) { moving = 0; dx = dz = 0.0f; }   /* (1832) states 4/5 */
            if (hero_sim && a3f_hero_tick(player, dt)) {    /* (1725) Adam's gun */
                obj_use_tick(NULL);                         /* no target, no hint */
                moving = 0; dx = dz = 0.0f; crate_owned = 1;
            }
            /* (658) Footsteps by distance walked, on the material under him. */
            {
                float mag0 = sqrtf(dx*dx + dz*dz);
                if (mag0 > 1.0f) mag0 = 1.0f;
                /* (718) the distance actually covered: during a pivot the
                 * forward cap is 0, so no step must be counted */
                /* (1065) the DC's own trigger first: 10 %/60 % of the gait clip */
                if (!footsteps_tick_hero(player, moving && mag0 > 0.0f, player->phys_ground_material))
                    footsteps_tick(moving ? mag0 * speed * hero_turn_forward_cap() : 0.0f,
                                   hero_ground_material(player, player->phys_ground_material),
                                   player->pos);   /* (1072) GBSP material, as (1068) */
            }
            /* (1025) the wall cover (hero_wall.c, todo (1024)): back to the
             * wall, the forward value replaced by the ROM's push
             * (ctx+0xe4), only the body-relative side component moves him --
             * at STRAFE_*_WALL's own root-motion pace -- and the stick does
             * not turn him (0x8c106f0a: target = current yaw). */
            static const char *wall_clip = NULL;
            wall_clip = NULL;
            /* (1026) peeking round the wall's end: the module owns position
             * and yaw (0x8c109acc); aim = the trigger / CTRL as above */
            int peeking = 0;
            if (hero_sim && hero_wall_cover_enabled() && !crate_owned && !bike_owned) {
                int aimh = g_input.gp_trigger_r >= 0.1f || g_input.keys[SDL_SCANCODE_LCTRL] || g_input.keys[SDL_SCANCODE_RCTRL];
                float sx = g_input.gp_left_x;
                if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT])  sx = -1.0f;
                if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT]) sx =  1.0f;
                peeking = hero_wall_peek_tick(player, aimh, hero_weapon_current() != 0, sx,
                                              hero_crouch_active(), dt * 30.0f);
                if (peeking) { moving = 0; dx = dz = 0.0f; }
            }
            if (!peeking && hero_sim && hero_wall_cover_enabled() && hero_wall_cover_active() && !crate_owned && !bike_owned) {
                float y = player->rot[1];
                float lx = cosf(y), lz = -sinf(y);          /* local +x = his LEFT, (1011) */
                float mag = sqrtf(dx*dx + dz*dz);
                float side = 0.0f;
                if (mag > 0.0f) { float m = mag > 1.0f ? 1.0f : mag; side = (dx * lx + dz * lz) / mag * m; }
                {   /* HH_COVER_SLIDE="<nach>:<dauer>:<l|r>" -- Bilder ab Deckungsbeginn */
                    static int parsed = 0, after = 0, dur = 0, n = 0; static char lr = 'l';
                    if (!parsed) { parsed = 1; const char *e = getenv("HH_COVER_SLIDE");
                                   if (e) { char c2[2] = {0, 0}; sscanf(e, "%d:%d:%1s", &after, &dur, c2); if (c2[0]) lr = c2[0]; } else dur = 0; }
                    n++;
                    if (dur > 0 && n >= after && n < after + dur) side = (lr == 'r') ? -1.0f : 1.0f;
                }
                float fx, fz;
                obj_forward_from_yaw(y, &fx, &fz);
                float fwd = hero_wall_cover_forward();
                float sv = side > 0.0f ? 151.0f : 145.0f;    /* STRAFE_LEFT/RIGHT_WALL, 161.5/155.1 in 32 frames */
                if (hero_gait_on()) sv = HERO_GAIT_WALK_CPS * (side > 0.0f ? 161.5f : 155.1f);   /* (1849) */
                if (fabsf(side) < 0.1f) side = 0.0f;
                /* (1844) 0x8c103b5a..0x8c103bce: crouched where the wall ends
                 * (ctx+0x338), less than a full push away from the end is
                 * dropped -- the full one gets him up (1842) */
                if (hero_crouch_active() && !getenv("HH_CROUCH_RISE_OLD") &&
                    ((hero_wall_side() == 1 && side > 0.0f && side < 0.95f) || (hero_wall_side() == -1 && side < 0.0f && side > -0.95f))) side = 0.0f;
                if (hero_crouch_active() && !crouch_move_old() && hero_wall_side() == 0) side = 0.0f;   /* (1868) */
                if (hero_gait_on()) sv *= fabsf(side);           /* (1851) */
                player->pos[0] += (lx * side * sv + fx * fwd * 120.0f) * dt;
                player->pos[2] += (lz * side * sv + fz * fwd * 120.0f) * dt;
                player->rot[1] = hero_turn_tick(player->rot[1], 0, 0.0f, 0, 0.0f, 0.0f, dt * 30.0f);
                int cr = hero_crouch_active();
                /* (1029) FUN_8c10c266: pushing towards the side where the
                 * wall ENDS (ctx+0x338 = -1 his left, +1 his right) lays the
                 * StandWall pose over the strafe with ease(|ctx+0x33c|) -- he
                 * stops and leans out instead of sliding off the wall */
                static int edge_on = -1;
                if (edge_on < 0) { const char *ee = getenv("HH_WALL_EDGE_POSE"); edge_on = !(ee && ee[0] == '0'); }
                int ws = hero_wall_side();
                const char *edge = NULL;
                if (edge_on && ((side > 0.0f && ws == -1) || (side < 0.0f && ws == 1))) {
                    static const char *const k_wall_poses[4] = { "STANDWALLLEFT", "STANDWALLRIGHT",
                                                                 "CROUCHSTANDWALLLEFT", "CROUCHSTANDWALLRIGHT" };
                    static const void *loaded = NULL;   /* (1736) je Figur, nicht je Programmlauf */
                    static unsigned loaded_in = ~0u;    /* (1897) the next level's clips may lie at the same address */
                    if (loaded != (const void *)player->anim || loaded_in != s_level_serial) { loaded = player->anim; loaded_in = s_level_serial;
                        fprintf(stderr, "[hero_wall] Wandposen aus HERO: %d von 4\n", hero_poses_from_hero(player, k_wall_poses, 4)); }
                    edge = k_wall_poses[(ws == -1 ? 0 : 1) + (cr ? 2 : 0)];
                }
                if (edge) {
                    player->pos[0] -= lx * side * sv * dt;   /* no strafe off the end */
                    player->pos[2] -= lz * side * sv * dt;
                    wall_clip = edge;
                    side = 0.0f;
                }
                else if (side != 0.0f) wall_clip = cr ? "CROUCH_WALL" : (side > 0.0f ? "STRAFE_LEFT_WALL" : "STRAFE_RIGHT_WALL");
                else {
                    /* (1738) FUN_8c10c266, 0x8c10c420..0x8c10c492: standing, the
                     * clip table's [2] STAND_WALL lies over [0] STAND with
                     * weight ctx+0x328 (the wall contact) -- the port kept the
                     * plain STAND.  HH_STAND_WALL_OLD=1 = alt. */
                    static int sw_old = -1;
                    if (sw_old < 0) { const char *e = getenv("HH_STAND_WALL_OLD"); sw_old = (e && e[0] == '1'); }
                    wall_clip = cr ? "CROUCH_STAND_WALL" : sw_old ? NULL : "STAND_WALL";
                }
                moving = (side != 0.0f);
                dx = dz = 0.0f;
            } else
            if (moving) {
                /* Normalize diagonal movement */
                float mag = sqrtf(dx*dx + dz*dz);
                if (mag > 1.0f) { dx /= mag; dz /= mag; }
                /* (718) The DC does NOT move along the stick: the body
                 * yaw turns towards the stick direction at 0.16 * err a
                 * frame (at most 15 degrees), the forward speed is capped
                 * by how far off that direction still is -- 0 at 180
                 * degrees, so a reversal is a pivot -- and the hero runs
                 * along his FACING.  hero_turn.c has the addresses. */
                float fx, fz;
                obj_forward_from_yaw(player->rot[1], &fx, &fz);
                float cap = hero_turn_forward_cap();
                if (jack_strafe_mode()) {
                    /* (1133) the gun up (ctx+0xfc > 0.5, 0x8c103770): ctx+0xb0
                     * = 1, the stick is taken in the body's axes (0x8c103a48..
                     * 0x8c103b4e: side -> ctx+0xe8, forward -> ctx+0x224 ->
                     * ctx+0xe4) and the body keeps its yaw -- or turns to
                     * the lock (0x8c107180..0x8c1071be); he walks where the
                     * stick points.  The port ran him along his facing,
                     * i.e. INTO the locked enemy whatever the stick said. */
                    /* (1134) the strafe clips' own pace: POS2 slot 0 is the
                     * velocity per frame in the body's axes -- WALK (0, -4)
                     * = 120 u/s, the port's walk; STRAFE_RIGHT (-5, 0) and the
                     * diagonals |(3.6, 3.5)|, |(3.8, 3.3)| = 5.0 = 150 u/s.
                     * A strafe sector walks 150/120 of the walk.
                     * HH_JACK_STRAFE_PACE=0 = alt. */
                    static int pace_on = -1;
                    if (pace_on < 0) { const char *pe = getenv("HH_JACK_STRAFE_PACE"); pace_on = !(pe && pe[0] == '0'); }
                    int rv = 0;
                    const char *scl = jack_strafe_clip(player, &rv);
                    float k = (pace_on && scl && strcmp(scl, "WALK") != 0) ? 1.25f : 1.0f;
                    if (hero_gait_on() && k != 1.0f) {               /* (1849) the clip's own way a cycle */
                        float wl = jack_cycle_len(player, "WALK"), sl = jack_cycle_len(player, scl);
                        if (wl > 0.0f && sl > 0.0f) k = sl / wl;
                    }
                    {   /* (1850) any angle, not eight sectors */
                        static const char *const kc[5] = { "WALK", "STRAFE_RIGHT", "STRAFE_RIGHT_FORWARD", "STRAFE_RIGHT_BACKWARD", "STRAFE_LEFT_FORWARD" };
                        int ci[5]; for (int q = 0; q < 5; q++) ci[q] = jack_clip_index(player, kc[q]);
                        float y = player->rot[1], sf = dx * -sinf(y) + dz * -cosf(y), ss = dx * -cosf(y) + dz * sinf(y);
                        float w = hero_gait_strafe(1, atan2f(ss, sf), ci, player, dt * 30.0f);
                        float wl = jack_cycle_len(player, "WALK");
                        if (w > 0.0f && wl > 0.0f)
                            k = (jack_cycle_len(player, kc[hero_gait_strafe_ground()]) * (1.0f - w) + jack_cycle_len(player, kc[hero_gait_strafe_diag()]) * w) / wl;
                    }
                    if (hero_gait_on()) {                       /* (1851) the stick's size is in the speed already */
                        float dl = sqrtf(dx * dx + dz * dz);
                        if (dl > 0.01f) k /= dl;
                    }
                    player->pos[0] += dx * speed * k;
                    player->pos[2] += dz * speed * k;
                } else {
                player->pos[0] += fx * speed * cap;
                player->pos[2] += fz * speed * cap;
                }

                /* Face the direction of movement -- see
                 * obj_yaw_for_direction() in object.h for the derivation
                 * and for why the `atan2f(dx, dz)` that used to be here was
                 * wrong (a character's forward axis is -Z, and the old
                 * formula also had the X sign backwards, so it mirrored the
                 * facing through the X axis: correct for A/D, exactly
                 * reversed for W/S). That was the user's "läuft rückwärts,
                 * bewegt sich aber vorwärts". */
                if (s_tank) player->rot[1] = hero_turn_tank_tick(player->rot[1], s_tank_side, dt * 30.0f);   /* (1947) */
                else
                player->rot[1] = hero_turn_tick(player->rot[1], !jack_strafe_mode() && !jack_crouch_aim(), obj_yaw_for_direction(dx, dz),
                                                hero_lock_yaw(player, &lock_yaw), lock_yaw,
                                                hero_run_factor(), dt * 30.0f);   /* (1133) strafing: no turn to the stick */
                jack_strafe_dir[0] = dx; jack_strafe_dir[1] = dz;
            } else if (!crate_owned && !bike_owned && player->anim && player->anim_playing &&
                       player->anim_clip >= 0 && player->anim_clip < player->anim->clip_count) {
                /* Not under WASD control this frame (e.g. previewing a clip
                 * via M/N with no movement keys held) but a WALK/RUN-classed
                 * clip is actively playing -- nudge forward along the
                 * player's current facing so the clip doesn't visibly "walk
                 * in place". See locomotion_clip_speed()'s comment for why
                 * this is a name heuristic rather than data-driven root
                 * motion. Only reached when moving==false, so this never
                 * stacks with the WASD position update above. */
                float loco_speed = locomotion_clip_speed(player->anim->clips[player->anim_clip].name);
                {   /* (738) HH_LOCO_TRACE=1: wer schiebt den Helden ohne
                     * Eingabe? Der Nudge laeuft still und traegt ihn weit. */
                    static int tr = -1, n = 0;
                    if (tr < 0) tr = getenv("HH_LOCO_TRACE") ? 1 : 0;
                    if (tr && loco_speed > 0.0f && (n++ % 60) == 0)
                        fprintf(stderr, "[loco] Clip '%s' schiebt mit %.0f u/s, Held (%.0f, %.0f, %.0f)\n",
                                player->anim->clips[player->anim_clip].name, loco_speed,
                                player->pos[0], player->pos[1], player->pos[2]);
                }
                if (loco_speed > 0.0f) {
                    /* Along the facing direction, which is (sin, -cos) and
                     * not (sin, cos) -- same -Z-forward correction as the
                     * yaw above, see obj_forward_from_yaw() in object.h.
                     * Getting this wrong made the clip drift backwards. */
                    float fx, fz;
                    obj_forward_from_yaw(player->rot[1], &fx, &fz);
                    player->pos[0] += fx * loco_speed * dt;
                    player->pos[2] += fz * loco_speed * dt;
                }
            }

            {   /* (1278) HH_MOVE_LOG=<file>: what the walk code did this frame */
                static FILE *mf = NULL; static int mtried = 0; static long mfr = 0;
                if (!mtried) { mtried = 1; const char *e = getenv("HH_MOVE_LOG"); if (e) mf = fopen(e, "w"); }
                if (mf && player) {
                    fprintf(mf, "%ld bewegt %d dx %.2f dz %.2f spaeht %d kiste %d deckung %d/%d aktion %d pos %.1f %.1f gier %.1f sim %d\n",
                            mfr++, moving, dx, dz, peeking, crate_owned, hero_wall_cover_enabled(), hero_wall_cover_active(),
                            hero_action_active(), player->pos[0], player->pos[2], player->rot[1] * 57.29578f, hero_sim);
                    fflush(mf);
                }
            }
            /* (727) The DC's wall guide (hero_wall.c): a 70-unit probe
             * along the facing, and a wall slides the body yaw a tenth of
             * the way onto the wall direction each frame -- unless the
             * pad's Y is held (LALT here), which is what switches it OFF
             * on the DC.  Runs in the controller's tail (FUN_8c111862),
             * so after the turn and before the head. */
            if (hero_sim && !crate_owned && !bike_owned) {
                int hold = g_input.keys[SDL_SCANCODE_LALT] || g_input.keys[SDL_SCANCODE_RALT] ||
                           (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_Y));
                {   /* HH_COVER_TEST="<von>:<bis>" -- Y in diesem Bildfenster */
                    static int f0 = -2, f1 = 0, fr = 0;
                    if (f0 == -2) { const char *e = getenv("HH_COVER_TEST"); f0 = -1; if (e) sscanf(e, "%d:%d", &f0, &f1); }
                    fr++;
                    if (f0 >= 0 && fr >= f0 && fr < f1) hold = 1;
                }
                if (hero_wall_cover_enabled()) {  /* (1025) Y toggles the cover */
                    /* (1873) FUN_8c111862 runs in hero state 0 only (0x8c105212): a
                     * roll, the crouch clip or a stumble swallows the press */
                    static int ws_old = -1, busy = 0;
                    if (ws_old < 0) { const char *e = getenv("HH_WALL_SEED_OLD"); ws_old = e && e[0] == '1'; }
                    if (!ws_old && !hero_wall_cover_active() && (hero_roll_active() || hero_crouch_busy() || hero_aim_pose_body_busy())) busy = 1;
                    else if (!hold) busy = 0;
                    if (busy) hold = 0;
                    if (!hero_wall_peek_active())
                        player->rot[1] = hero_wall_cover_tick(player->pos, player->rot[1], hold, dt * 30.0f);
                }
                else
                    player->rot[1] = hero_wall_tick(player->pos, player->rot[1], hold, dt * 30.0f);
            }
            if (hero_sim) hero_wall_cover_tick_end();   /* (1924) */

            enemy_watch_tick(hero_sim);
            obj_dump_tick();
            hero_watch_tick(player, hero_sim);  /* (1876) HH_FUZZ / HH_HERO_WATCH */
            hero_trace_tick(player, hero_sim);   /* (738) wer versetzt den Helden? */

            /* (728) The silent takedown (hero_stealth.c): Q behind an
             * enemy kills him -- the DC's A, 90 units forward, both facing
             * within 60 degrees.  Edge-triggered. */
            if (hero_sim && !crate_owned && !bike_owned) {
                static int q_prev = 0;
                int q_now = g_input.keys[SDL_SCANCODE_Q] ? 1 : 0;
                hero_stealth_tick(player, q_now && !q_prev);
                q_prev = q_now;
                hero_stealth_anim_tick(player, dt);
            }

            /* (743) Die Benutzungsgeste (obj_use.c): FUN_8c09ddfc sucht in
             * jedem Bild das naechste Objekt, dessen angehaengtes Skript
             * einen Ereignis-6-Handler traegt, und Padtaste 2 meldet es
             * ueber FUN_8c09e114.  Auf der DC ist das DIESELBE Taste wie
             * der lautlose Angriff; dieser Port legt sie auf E und laesst
             * dem Angriff (Q) den Vortritt. */
            if (hero_sim && !crate_owned && !bike_owned) {
                static int e_prev = 0;
                int e_now = (g_input.keys[SDL_SCANCODE_E] ||
                             (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A))) ? 1 : 0;   /* (1411) Pad A */
                {   /* HH_USE_AT=<Bild>: E in diesem Bild druecken (kopflos) */
                    static int ua_done = 0;
                    const char *ua = getenv("HH_USE_AT");
                    if (ua && !ua_done && (long)kmyGetFrameCount() >= atol(ua)) {
                        ua_done = 1;
                        e_now = 1; e_prev = 0;
                        fprintf(stderr, "[test] E bei Bild %u (ab %ld verlangt)\n", (unsigned)kmyGetFrameCount(), atol(ua));
                    }
                }
                obj_use_tick(player);
                if (e_now && !e_prev) obj_use_press();
                e_prev = e_now;
            }

            /* (717) The head look (head_look.c): LOAT points, the idle
             * glance and the walking pitch.  The port turns the body at
             * once, so the side/steer values that lean the DC's head into
             * a turn are 0 here. */
            if (hero_sim) {
                int any_input = moving || g_input.gp_trigger_r >= 0.1f;
                for (int k = 0; k < SDL_NUM_SCANCODES && !any_input; k++) if (g_input.keys[k]) any_input = 1;
                if (g_input.gp_buttons) any_input = 1;
                /* (718) standing still the turn still has to run, so the
                 * target snaps to the facing and the steer value decays */
                /* (1419) nicht auf dem Motorrad: bike_owned setzt moving = 0, und
                 * diese Drehregelung des GEHENDEN Helden zog den Kurs dann jedes
                 * Bild ~8 % zum alten Ziel zurueck -- Lenken wirkte kaum, der Kurs
                 * sprang nach Wandkontakt zurueck.  HH_BIKE_TURN_OLD=1 = alt. */
                static int bto = -1;
                if (bto < 0) { const char *e = getenv("HH_BIKE_TURN_OLD"); bto = (e && e[0] == '1'); }
                if (hero_turn_action_on() && !bike_active() && hero_wall_contact() <= 0.0f && (hero_roll_active() || hero_crouch_busy()))
                    player->rot[1] = hero_turn_action_tick(player->rot[1], hero_lock_yaw(player, &lock_yaw), lock_yaw, dt * 30.0f);   /* (1854) */
                else
                if (!moving && s_tank && !crate_owned && !hero_stealth_owns() && !hero_hit_owns(player) && !hero_action_active())
                    player->rot[1] = hero_turn_tank_tick(player->rot[1], s_tank_side, dt * 30.0f);   /* (1947) */
                else
                if (!moving && (bto || !bike_active()))
                    player->rot[1] = hero_turn_tick(player->rot[1], 0, 0.0f,
                                                    hero_lock_yaw(player, &lock_yaw) && !hero_stealth_owns(), lock_yaw,   /* (1832) */
                                                    /* (1715) 0x8c10703a: on the wall the target IS his
                                                     * yaw; run > 0.1 would keep the old stick direction */
                                                    hero_wall_holds_yaw() || hero_stealth_owns() ? 0.0f : hero_run_factor(), dt * 30.0f);
                /* (718) the steer value now exists: it leans the head into
                 * the turn (ctx+0xe0 / ctx+0xe8 on the DC) */
                float steer = hero_turn_steer();
                if (!bike_active() && !bike_owned)       /* (1848) he leans into the bend (ctx+0x90) */
                    player->rot[2] = hero_turn_lean_tick(peeking || wall_clip ? 0.0f : hero_aim_pose_forward(), hero_aim_pose_run(),
                                                         hero_aim_pose_body_weight(), dt * 30.0f);
                if (!head_look_body_action(player, player_death_active() || hero_action_active() || hero_roll_active() ||
                                           player->phys_falling, dt * 30.0f))
                head_look_tick(player->pos, player->rot[1], moving ? tempo : 0.0f, steer, steer,
                               hero_run_factor(), dt * 30.0f, any_input);
            }

            /* (667) The hero's death: HP 0 -> DIE clip, HeroDied to the
             * enemies, then the Game Over screen (mode 0x1c) with
             * Continue / EXIT.  Movement is suppressed through
             * kmySetPlayerInputSuppressed() from the first frame. */
            {
                static int prev_nav = 0, prev_ok = 0;
                int nav = 0;
                if (g_input.keys[SDL_SCANCODE_UP]   || g_input.keys[SDL_SCANCODE_W] || g_input.gp_left_y < -0.5f || list_cross(SDL_CONTROLLER_BUTTON_DPAD_UP)) nav = -1;
                if (g_input.keys[SDL_SCANCODE_DOWN] || g_input.keys[SDL_SCANCODE_S] || g_input.gp_left_y >  0.5f || list_cross(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) nav = 1;
                int ok = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_E] ||
                         (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A));
                /* (722) the hit reaction gives the walk clip back when it is over */
                hero_hit_tick(player, dt);
                asb_world_sensors_tick(player);      /* (1739) FUN_8c03fb08, FUN_8c0988c0 */
                int r = player_death_tick(player, dt, nav != prev_nav ? nav : 0, ok && !prev_ok);
                prev_nav = nav; prev_ok = ok;
                if (r == PLAYER_DEATH_CONTINUE || r == PLAYER_DEATH_EXIT) {
                    /* Continue = FUN_8c0dcc50: the checkpoint back IN PLACE
                     * (flags, inventory, HP full, enemies reset, entry
                     * transform, event 7) -- (668).  EXIT = "MainMenu", a
                     * scene this port does not have: logged, and the level
                     * rebuilt instead so the game stays playable. */
                    int bomb = r == PLAYER_DEATH_CONTINUE && asb_checkpoint_bomb_continue();   /* (1775) */
                    if (bomb) player_death_reset();   /* the change is applied at the end of this frame */
                    if (!bomb && r == PLAYER_DEATH_CONTINUE && asb_checkpoint_restore()) {
                        player_death_revive(player);
                        /* (1893) FUN_8c09568c -> FUN_8c0ff994 -> FUN_8c10bf4c: the
                         * arrival clears the hero's whole context */
                        if (!getenv("HH_CK_HERO_OLD")) { hero_level_reset(); hero_weapon_reload_done(); player->rot[0] = player->rot[2] = 0.0f; player->anim_frozen = 0; player->anim_reverse = 0; }
                        jack_was_moving = 0;
                        return 1;
                    }
                    if (r == PLAYER_DEATH_EXIT) {
                        /* FUN_8c095444("MainMenu") -- (670) the title screen
                         * is a scene now; the change is applied at the end
                         * of this frame like any API[229] request (no early
                         * return: that block sits after the script pass). */
                        asb_request_level_change("MainMenu");
                        player_death_reset();
                    } else if (!bomb) {
                        level_scene_shutdown();
                        level_scene_init();
                        player_hp_fill();
                        return 1;
                    }
                }
            }

            /* (677) The licence test's result list (API[536] modes 0/1):
             * PLAY AGAIN / Retry = the level rebuilt from its archive (the
             * DC restores the checkpoint and re-fires event 1 at the
             * script; the rebuild is that from the top); EXIT = the level
             * change to VRMenu, staged inside licence_test.c. */
            if (licence_test_active()) {
                static int prev_nav = 0, prev_ok = 0, prev_b = 0;
                int nav = 0;
                if (g_input.keys[SDL_SCANCODE_UP]   || g_input.keys[SDL_SCANCODE_W] || g_input.gp_left_y < -0.5f || list_cross(SDL_CONTROLLER_BUTTON_DPAD_UP)) nav = -1;
                if (g_input.keys[SDL_SCANCODE_DOWN] || g_input.keys[SDL_SCANCODE_S] || g_input.gp_left_y >  0.5f || list_cross(SDL_CONTROLLER_BUTTON_DPAD_DOWN)) nav = 1;
                int ok = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_E] ||
                         (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A));
                int bb = g_input.keys[SDL_SCANCODE_BACKSPACE] || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_B));
                int r = licence_test_tick(dt, nav != prev_nav ? nav : 0, ok && !prev_ok, bb && !prev_b);
                prev_nav = nav; prev_ok = ok; prev_b = bb;
                {   /* HH_LICENCE_RESTART=<frame>: Retry from the outside */
                    static int at = -2;
                    if (at == -2) { const char *e = getenv("HH_LICENCE_RESTART"); at = e ? atoi(e) : -1; }
                    if (at >= 0 && (int)kmyGetFrameCount() >= at) { at = -1; r = LICENCE_TEST_RESTART; }
                }
                /* (1880) 0x8c094116..0x8c094134 / 0x8c0931b6: FUN_8c0dcc50 (the
                 * checkpoint in place, event 7), FUN_8c09568c (the entry), then
                 * event 1 at the level script.  Nothing is rebuilt: the script
                 * remembers that it has loaded, so after the port's rebuild
                 * there was no collision, no entry place and no enemy.
                 * HH_LICENCE_REBUILD=1 = alt. */
                if (r == LICENCE_TEST_RESTART && !getenv("HH_LICENCE_REBUILD") && asb_checkpoint_restore()) {
                    int n = 0;
                    for (int i = 0; i < g_level_scripts.count; i++)
                        if (g_level_scripts.scripts[i] && (g_level_main_script < 0 || i == g_level_main_script) &&
                            asb_script_fire(g_level_scripts.scripts[i], 1, 0, 0)) n++;
                    fprintf(stderr, "[licence] restart in place: event 1 to %d script(s)\n", n);
                    hero_roll_abort(player); hero_wall_cover_leave();
                    hero_level_reset(); player->rot[0] = player->rot[2] = 0.0f;       /* (1893) */
                    player->anim_frozen = 0; player->anim_reverse = 0; player->anim_once = 0;
                    if (!bike_active()) obj_blend_to_clip(player, jack_clip_index(player, "STAND"));
                    jack_was_moving = 0;
                    return 1;
                }
                if (r == LICENCE_TEST_RESTART) {
                    level_scene_shutdown();
                    level_scene_init();
                    return 1;
                }
            }

            /* (678) A save from the outside: F5 writes slot 1 (the pause
             * menu's DATA/SAVE page is the DC's way; this is the control),
             * HH_SAVE_AT=<display frame> does the same headless. */
            {
                static int prev_f5 = 0, save_at = -2;
                if (save_at == -2) { const char *e = getenv("HH_SAVE_AT"); save_at = e ? atoi(e) : -1; }
                {   /* HH_LOAD_AT=<display frame>: slot 1 back, as the title's LOAD GAME does;
                     * HH_SAVE_AT2 = a second save (slot 2) for the round trip */
                    static int load_at = -2, save2 = -2;
                    if (load_at == -2) { const char *e = getenv("HH_LOAD_AT"); load_at = e ? atoi(e) : -1;
                                         e = getenv("HH_SAVE_AT2"); save2 = e ? atoi(e) : -1; }
                    if (load_at >= 0 && (int)kmyGetFrameCount() >= load_at) {
                        load_at = -1;
                        fprintf(stderr, "[save] HH_LOAD_AT: %s\n", save_game_load(0) ? "loaded" : "refused");
                    }
                    if (save2 >= 0 && (int)kmyGetFrameCount() >= save2) { save2 = -1; save_game_write(1); }
                }
                int f5 = g_input.keys[SDL_SCANCODE_F5];
                if ((f5 && !prev_f5) || (save_at >= 0 && (int)kmyGetFrameCount() == save_at))
                    save_game_write(0);
                prev_f5 = f5;
            }

            /* (674) The soft reset, FUN_8c0d1230 (from FUN_8c04ceac every
             * frame): A+B+X+Y+Start held together -- DAT_8c151d64 = 1 so
             * the title starts at PRESS START, then _syBtExit().  Here:
             * the same title, through the level change.  F9 on the
             * keyboard, since a five-key chord has no keyboard shape. */
            {
                static int prev_reset = 0;
                unsigned gb = g_input.gp_buttons;
                int combo = (gb & GP_BTN(SDL_CONTROLLER_BUTTON_A)) && (gb & GP_BTN(SDL_CONTROLLER_BUTTON_B)) &&
                            (gb & GP_BTN(SDL_CONTROLLER_BUTTON_X)) && (gb & GP_BTN(SDL_CONTROLLER_BUTTON_Y)) &&
                            (gb & GP_BTN(SDL_CONTROLLER_BUTTON_START));
                int want = combo || g_input.keys[SDL_SCANCODE_F9];
                {   /* HH_SOFT_RESET=<frame>: the chord from the outside */
                    static int at = -2, fr = 0;
                    if (at == -2) { const char *e = getenv("HH_SOFT_RESET"); at = e ? atoi(e) : -1; }
                    if (at >= 0 && ++fr == at) want = 1;
                }
                if (want && !prev_reset && !title_screen_active()) {
                    fprintf(stderr, "[level] soft reset (FUN_8c0d1230): back to the title at PRESS START\n");
                    title_screen_set_start_state(5);
                    asb_request_level_change("MainMenu");
                }
                prev_reset = want;
            }

            /* (670) The title screen (mode 1): its own camera and cursor,
             * the hero hidden.  Cursor keys / WASD / left stick, RETURN or
             * E or (A) confirm, BACKSPACE or (B) back, RETURN / START. */
            if (title_screen_active()) {
                TitleInput ti = { 0, 0, 0, 0, 0 };
                if (g_input.keys[SDL_SCANCODE_LEFT]  || g_input.keys[SDL_SCANCODE_A] || g_input.gp_left_x < -0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_LEFT))) ti.nav_x = -1;
                if (g_input.keys[SDL_SCANCODE_RIGHT] || g_input.keys[SDL_SCANCODE_D] || g_input.gp_left_x >  0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))) ti.nav_x =  1;
                if (g_input.keys[SDL_SCANCODE_UP]    || g_input.keys[SDL_SCANCODE_W] || g_input.gp_left_y < -0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_UP))) ti.nav_y = -1;
                if (g_input.keys[SDL_SCANCODE_DOWN]  || g_input.keys[SDL_SCANCODE_S] || g_input.gp_left_y >  0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_DOWN))) ti.nav_y =  1;
                ti.a     = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_E] ||
                           (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A)) ? 1 : 0;
                ti.b     = g_input.keys[SDL_SCANCODE_BACKSPACE] ||
                           (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_B)) ? 1 : 0;
                ti.start = g_input.keys[SDL_SCANCODE_RETURN] ||
                           (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_START)) ? 1 : 0;
                title_screen_tick(&g_cam, player, dt, &ti);
            } else if (vr_menu_active()) {
                TitleInput ti = { 0, 0, 0, 0, 0 };
                if (g_input.keys[SDL_SCANCODE_LEFT]  || g_input.keys[SDL_SCANCODE_A] || g_input.gp_left_x < -0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_LEFT))) ti.nav_x = -1;
                if (g_input.keys[SDL_SCANCODE_RIGHT] || g_input.keys[SDL_SCANCODE_D] || g_input.gp_left_x >  0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_RIGHT))) ti.nav_x =  1;
                if (g_input.keys[SDL_SCANCODE_UP]    || g_input.keys[SDL_SCANCODE_W] || g_input.gp_left_y < -0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_UP))) ti.nav_y = -1;
                if (g_input.keys[SDL_SCANCODE_DOWN]  || g_input.keys[SDL_SCANCODE_S] || g_input.gp_left_y >  0.5f || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_DPAD_DOWN))) ti.nav_y =  1;
                ti.a = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_E] ||
                       (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_A)) ? 1 : 0;
                ti.b = g_input.keys[SDL_SCANCODE_BACKSPACE] ||
                       (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_B)) ? 1 : 0;
                vr_menu_tick(&g_cam, player, dt, &ti);
            }

            /* Lock camera target to Jack's XYZ */
            g_cam.target[0] = player->pos[0];
            g_cam.target[1] = player->pos[1];
            g_cam.target[2] = player->pos[2];
            level_chase_camera(player, dt);
            /* (708) a CAMS camera selected by API[143] overrides the chase
             * camera: the DC's eye + Euler, mapped onto the orbit camera
             * (pos = target + D * (cp sin yaw, sp, cp cos yaw), so the
             * port's yaw is the DC yaw + pi and the pitch is the same). */
            {
                static float fov_y_saved = -1.0f;
                float eye[3], rot[3], fov_h;
                camera_script_note_hero_yaw(player->rot[1]);
                /* (711) the DC's camera button (X, FUN_8c0345c4(0)): V or
                 * the left stick's click puts the band camera behind Jack;
                 * with the stick pushed sideways, 110 deg to that side */
                {
                    static int prev = 0;
                    /* (1411) Pad X = DC-Taste X (711): frei, seit Pad X mit Held keine Marker mehr schaltet */
                    int now = g_input.keys[SDL_SCANCODE_V] || (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_LEFTSTICK)) ||
                              (g_input.gp_buttons & GP_BTN(SDL_CONTROLLER_BUTTON_X));
                    {   /* (1032) HH_CAMBTN_TEST=<n>[:l|r] -- V in Deckungstakt n, Pfeil seitwaerts (A laedt die .ASW neu) */
                        static int at = -2, n = 0; static char lr = 0;
                        if (at == -2) { const char *e = getenv("HH_CAMBTN_TEST"); at = -1;
                                        if (e) { at = atoi(e); const char *c = strchr(e, ':'); if (c) lr = c[1]; } }
                        if (at >= 0) { if (hero_wall_cover_active()) n++; else n = 0;
                                       if (n == at) { now = 1; if (lr == 'l') g_input.keys[SDL_SCANCODE_LEFT] = 1;
                                                                if (lr == 'r') g_input.keys[SDL_SCANCODE_RIGHT] = 1; } }
                        if (at >= 0 && n == at + 2 && lr) {   /* Stick wieder los */
                            g_input.keys[SDL_SCANCODE_LEFT] = 0; g_input.keys[SDL_SCANCODE_RIGHT] = 0;
                        }
                        /* HH_CAMBTN_SHOT=<datei>: ein Bild 30 Deckungstakte nach dem Druck */
                        if (at >= 0 && n == at + 30 && getenv("HH_CAMBTN_SHOT")) {
                            void kmySaveScreenshot(const char *path);
                            kmySaveScreenshot(getenv("HH_CAMBTN_SHOT"));
                        }
                    }
                    {   /* (1482) HH_XHOLD_AT=<von>:<bis>: X gehalten in diesen Bildern (kopflos) */
                        static int a = -2, b = 0;
                        if (a == -2) { const char *e = getenv("HH_XHOLD_AT"); a = -1; if (e) sscanf(e, "%d:%d", &a, &b); }
                        long f = (long)kmyGetFrameCount();
                        if (a >= 0 && f >= a && f < b) now = 1;
                    }
                    hero_target_note_x(now);   /* (792) the same X: a tap cycles the target */
                    /* (797) reload: virtual key 13 alone (0x8c103886), G on the keyboard.
                     * (1411) KORREKTUR: FUN_8c08dce8 bindet 11=0x8e links, 12=0x8f rechts,
                     * 13=0x8c OBEN, 14=0x8d unten -- (711) las 11..14 als oben/unten/
                     * links/rechts. Nachladen ist das Kreuz OBEN. HH_PAD_CROSS_OLD=1 = alt. */
                    {
                        static int cold = -1;
                        if (cold < 0) { const char *e = getenv("HH_PAD_CROSS_OLD"); cold = (e && e[0] == '1'); }
                        hero_weapon_note_reload_key(!rider_unarmed() && (g_input.keys[SDL_SCANCODE_G] ||
                                                    (g_input.gp_buttons & GP_BTN(cold ? SDL_CONTROLLER_BUTTON_DPAD_LEFT
                                                                                      : SDL_CONTROLLER_BUTTON_DPAD_UP))),
                                                    hero_aim_pose_pending());
                    }
                    if (now && !prev) {
                        /* (1027) 0x8c10351e: +-110 deg ONLY at the wall (ctx+0x328 == 1),
                         * by the body-relative side value ctx+0xe8 (> 0.1 -> +, < -0.1 -> -),
                         * neither -> alternating (G_8c152464); off the wall 0.  The port
                         * used to swing 110 deg whenever the stick was sideways.
                         * HH_CAM110_ANYWHERE=1 = alt. */
                        float ang = 0.0f;
                        static int alt = 0;
                        int any = getenv("HH_CAM110_ANYWHERE") != NULL;
                        if (any) {
                            float lx = g_input.gp_left_x;
                            if (lx > 0.1f) ang = 1.9198622f; else if (lx < -0.1f) ang = -1.9198622f;
                        } else if (hero_wall_contact() >= 1.0f) {
                            float y = player->rot[1], lx2 = cosf(y), lz2 = -sinf(y);   /* his left, (1011) */
                            float sx = g_input.gp_left_x, sy = -g_input.gp_left_y;
                            if (g_input.keys[SDL_SCANCODE_A] || g_input.keys[SDL_SCANCODE_LEFT])  sx = -1.0f;
                            if (g_input.keys[SDL_SCANCODE_D] || g_input.keys[SDL_SCANCODE_RIGHT]) sx =  1.0f;
                            float wx = rgt_x * sx + fwd_x * sy, wz = rgt_z * sx + fwd_z * sy;
                            float e8 = -(wx * lx2 + wz * lz2);           /* ctx+0xe8: < 0 = left */
                            if (e8 > 0.1f) ang = 1.9198622f;
                            else if (e8 < -0.1f) ang = -1.9198622f;
                            else { ang = alt ? 1.9198622f : -1.9198622f; alt ^= 1; }
                        }
                        if (getenv("HH_CAMSCRIPT_TRACE"))
                            fprintf(stderr, "[camscript] Kameraknopf: Wandkontakt %.2f -> Winkel %.0f Grad\n",
                                    hero_wall_contact(), ang * 57.29578f);
                        camera_script_recenter(player->pos, player->rot[1], ang);
                    }
                    prev = now;
                }
                float sv_yaw;
                int sv = spider_view_camera(dt, eye, &sv_yaw);      /* (1783) */
                if (sv) { rot[0] = 0.0f; rot[1] = sv_yaw; rot[2] = 0.0f; fov_h = SPIDER_VIEW_FOV_H; }
                float cam_hero[3] = { player->pos[0], player->pos[1], player->pos[2] };
                if (hero_sim && !bike_active() && !crate_push_climbing() && !hero_action_no_collision())
                    hero_walk_preview(player, cam_hero);             /* (2016) */
                if (sv || camera_script_frame(dt, cam_hero, eye, rot, &fov_h)) {
                    camera_slot_driven(CAMERA_DRIVE_DONE);      /* (1961) */
                    float d[3]; camera_script_forward(rot, d);
                    const float D = 200.0f;
                    g_cam.target[0] = eye[0] + d[0] * D; g_cam.target[1] = eye[1] + d[1] * D; g_cam.target[2] = eye[2] + d[2] * D;
                    g_cam.distance = D;
                    g_cam.yaw = rot[1] + 3.14159265f;
                    g_cam.pitch = rot[0];
                    camera_set_roll(&g_cam, rot[0], rot[1], rot[2]);      /* (2001) */
                    if (fov_y_saved < 0.0f) fov_y_saved = g_cam.fov_y;
                    /* (1706) as in the cutscenes (1699): the angle is for the middle
                     * 4:3 area, a wider window sees more at the sides.
                     * HH_CAM_FOV80=1 = old, across the whole width. */
                    float fa = g_cam.aspect > 0.0f ? g_cam.aspect : 4.0f / 3.0f;
                    static int fold = -1;
                    if (fold < 0) { const char *e = getenv("HH_CAM_FOV80"); fold = (e && e[0] == '1'); }
                    if (!fold && fa > 4.0f / 3.0f) fa = 4.0f / 3.0f;
                    float fy = 2.0f * atanf(tanf(fov_h * 0.5f) / fa);
                    if (fabsf(fy - g_cam.fov_y) > 0.001f) {
                        g_cam.fov_y = fy; g_cam.target_fov = fy;
                        camera_set_perspective(&g_cam, fy, g_cam.aspect, g_cam.near_clip, g_cam.far_clip);
                        /* (2042) camera_set_perspective() puts the LEVEL camera's
                         * angle back as the target (2019), and camera_update()
                         * pulled every fixed camera a tenth of the way there each
                         * picture: 24 degrees were drawn as 28.  HH_CAM_FOV_PULL=1 = alt. */
                        static int pull = -1;
                        if (pull < 0) { const char *e = getenv("HH_CAM_FOV_PULL"); pull = (e && e[0] == '1'); }
                        if (!pull) g_cam.target_fov = fy;
                    }
                } else {
                    camera_set_roll(&g_cam, 0.0f, 0.0f, 0.0f);
                    camera_script_note_eye(g_cam.pos);       /* the chase eye: a glide starts here */
                }
                if (!sv && !camera_script_active() && fov_y_saved > 0.0f) {
                    g_cam.fov_y = fov_y_saved; g_cam.target_fov = fov_y_saved;
                    camera_set_perspective(&g_cam, fov_y_saved, g_cam.aspect, g_cam.near_clip, g_cam.far_clip);
                    fov_y_saved = -1.0f;
                }
            }

            /* Animation: switch between STAND (clip 0) and RUN when movement changes */
            static int jack_was_walking = 0, jack_was_crouched = 0;
            static const char *jack_was_wall = NULL;
            int crouched = hero_crouch_active();   /* (1006) CROUCH_STAND / CROUCH_WALK */
            /* (1067) the slope of the GBSP ground picks the stair clips */
            static const char *jack_was_stairs = NULL;
            const char *stairs = hero_stairs_tick(player, dt);
            if (hero_gait_stairs_on()) {                   /* (1852) a layer, not a clip of its own */
                int up = hero_stairs_dir() < 0.0f, ci = -1;
                const char *sn = NULL;
                if (stairs && moving) {
                    float ddx = jack_strafe_dir[0], ddz = jack_strafe_dir[1], yy = player->rot[1];
                    int back = jack_strafe_mode() && ddx * -sinf(yy) + ddz * -cosf(yy) < 0.0f;
                    sn = up ? (back ? "WALK_STAIRS_UP_AIR" : "WALK_STAIRS_UP") : (back ? "WALK_STAIRS_DOWN_AIR" : "WALK_STAIRS_DOWN");
                    ci = jack_clip_index(player, sn);
                }
                hero_gait_stairs(ci, sn ? jack_cycle_len(player, sn) : 0.0f, fabsf(hero_stairs_dir()) * hero_stairs_steep(), up, crouched);
                stairs = NULL;
            }
            int stairs_changed = moving && !crouched && stairs != jack_was_stairs;
            {   /* (1133) a new strafe sector re-picks the clip too */
                static const char *was_sc = NULL; int rv = 0;
                const char *now_sc = (moving && !crouched && jack_strafe_mode()) ? jack_strafe_clip(player, &rv) : NULL;
                if (now_sc != was_sc) stairs_changed = 1;
                was_sc = now_sc;
            }
            int wall_changed = (wall_clip != jack_was_wall);
            {   /* (1136) a weapon change (FUN_8c1022c8's ctx+0x1b0) swaps the slots */
                static int was_heavy = -1;
                int hv = weapon_is_heavy(hero_weapon_current());
                if (was_heavy >= 0 && hv != was_heavy) wall_changed = 1;
                was_heavy = hv;
            }
            {   /* (1866) L let go before he is down: he gets up again and nothing
                 * else has changed, so no one took CROUCH off him and it ran as a
                 * loop.  CROUCH belongs to hero_crouch.c's state 1 alone. */
                static int cl_old = -1;
                if (cl_old < 0) { const char *e = getenv("HH_CROUCH_LOOP_OLD"); cl_old = e && e[0] == '1'; }
                if (!cl_old && !hero_crouch_busy() && player->anim && player->anim_clip >= 0 && player->anim_clip < player->anim->clip_count &&
                    strncasecmp(player->anim->clips[player->anim_clip].name, "CROUCH", 7) == 0) wall_changed = 1;
            }
            /* (1926) the heavy hit keeps its clip; afterwards the gait clip is picked afresh */
            static int hit_had = 0;
            int hit_owns = hero_hit_owns(player) || hero_grenade_busy() || hero_mine_busy()   /* (1927) states 12, 9/10, 2 */
                           || (hero_stealth_owns() && !getenv("HH_STEALTH_CLIP_OLD"));   /* (1950) 4/5: begun while walking, the stop put STAND over the clip */
            if (!hit_owns && hit_had) wall_changed = 1;
            hit_had = hit_owns;
            /* (1858) dying (state 0xd) keeps DIE: a stop in the same frame put STAND over it */
            if (!hit_owns && !crate_owned && !bike_owned && !crouch_busy && !player_death_active() && player->anim &&
                (wall_changed || stairs_changed || moving != jack_was_moving || (moving && walking != jack_was_walking) || crouched != jack_was_crouched)) {
                if (wall_clip) {                   /* (1025) FUN_8c10c266: clips 18/20/32/34 */
                    int w_prev = player->anim_clip;
                    float w_prev_t = player->anim_time;
                    obj_blend_to_clip(player, jack_clip_index(player, wall_clip));
                    {   /* (1401) */
                        static int wo = -1;
                        if (wo < 0) { const char *e = getenv("HH_GAIT_WALL_OLD"); wo = (e && e[0] == '1'); }
                        if (!wo && moving) gait_phase_apply_w(player, w_prev, w_prev_t, jack_was_moving, hero_crouch_active(), 1);
                    }
                } else if (crouched && !moving) {
                    obj_blend_to_clip(player, jack_clip_index(player, "CROUCH_STAND"));
                } else if (moving) {
                    /* Find the RUN (or WALK) clip */
                    const char *want = crouched ? "CROUCH_WALK" : stairs ? stairs : walking ? "WALK" : "RUN";
                    int strafe_rev = 0;
                    const char *sc = (!crouched && jack_strafe_mode()) ? jack_strafe_clip(player, &strafe_rev) : NULL;
                    if (sc) want = sc;
                    /* (1135) backwards on a slope (ctx+0xe4 < 0, FUN_8c10c266
                     * 0x8c10d590..0x8c10d5e4): the _AIR rows, reversed --
                     * table [0x20] WALK_STAIRS_UP_AIR while ctx+0xd8 < 0 (the
                     * facing uphill: hero_stairs.c's UP), else [0x30]
                     * WALK_STAIRS_DOWN_AIR.  HH_HERO_STAIRS_AIR=0 = alt. */
                    if (sc && strafe_rev && strcmp(sc, "WALK") == 0 && stairs) {
                        static int air_on = -1;
                        if (air_on < 0) { const char *ae = getenv("HH_HERO_STAIRS_AIR"); air_on = !(ae && ae[0] == '0'); }
                        if (air_on) want = strcmp(stairs, "WALK_STAIRS_UP") == 0 ? "WALK_STAIRS_UP_AIR" : "WALK_STAIRS_DOWN_AIR";
                    }
                    int g_prev = player->anim_clip;
                    float g_prev_t = player->anim_time;
                    obj_blend_to_clip(player, jack_clip_index(player, want));
                    if (sc) player->anim_reverse = (uint8_t)strafe_rev;   /* (1133) */
                    gait_phase_apply(player, g_prev, g_prev_t, jack_was_moving, crouched);
                } else {
                    obj_blend_to_clip(player, jack_clip_index(player, "STAND"));
                }
            }
            /* (1929) a standing or walking clip is never a one-shot.  A scene that broke
             * into an action gave the mark back afterwards, on STAND: he stopped
             * breathing, or slid along in the last picture of WALK. */
            if (player->anim_once && !hit_owns && !crate_owned && !bike_owned && !crouch_busy && !acm_play_active() && !player_death_active() &&
                player->anim && player->anim_clip >= 0 && player->anim_clip < player->anim->clip_count &&
                (gait_clip_name(player, player->anim_clip) || !strcasecmp(player->anim->clips[player->anim_clip].name, "STAND") ||
                 !strcasecmp(player->anim->clips[player->anim_clip].name, "CROUCH_STAND"))) player->anim_once = 0;
            if (hero_gait_on() && player->anim && !crate_owned && !bike_owned && !player->anim_once) {   /* (1849) */
                float cps = 0.0f;
                if (moving && player->anim_clip >= 0 && player->anim_clip < player->anim->clip_count &&
                    gait_clip_name(player, player->anim_clip)) {
                    const AoaClip *gc = &player->anim->clips[player->anim_clip];
                    cps = wall_clip ? HERO_GAIT_WALK_CPS : hero_gait_cycles();
                    if (cps < 0.05f) cps = 0.05f;
                    player->anim_rate = gc->fps > 0 ? cps * (float)gc->frame_count / (float)gc->fps : 0.0f;
                } else player->anim_rate = 0.0f;
            } else if (hero_gait_on()) player->anim_rate = 0.0f;
            if (hero_gait_on()) {                                   /* (1850) */
                static const int none[5] = { -1, -1, -1, -1, -1 };
                if (!moving || !jack_strafe_mode() || wall_clip) hero_gait_strafe(0, 0.0f, none, player, dt * 30.0f);
                if (gait_clip_name(player, player->anim_clip)) hero_gait_note(player);
            }
            jack_was_moving = moving;
            jack_was_walking = walking;
            jack_was_stairs = stairs;
            if (!crouch_busy) jack_was_crouched = crouched;
            jack_was_wall = wall_clip;
        } else {
            /* No player object — fall back to camera pan */
            float pan_speed = g_cam.distance * 1.5f * dt;
            if (g_input.keys[SDL_SCANCODE_UP])    camera_pan(&g_cam,  fwd_x * pan_speed,  fwd_z * pan_speed);
            if (g_input.keys[SDL_SCANCODE_DOWN])  camera_pan(&g_cam, -fwd_x * pan_speed, -fwd_z * pan_speed);
            if (g_input.keys[SDL_SCANCODE_LEFT])  camera_pan(&g_cam, -rgt_x * pan_speed, -rgt_z * pan_speed);
            if (g_input.keys[SDL_SCANCODE_RIGHT]) camera_pan(&g_cam,  rgt_x * pan_speed,  rgt_z * pan_speed);
            float lx = g_input.gp_left_x, ly = -g_input.gp_left_y;
            if (lx != 0.0f || ly != 0.0f)
                camera_pan(&g_cam, (rgt_x*lx + fwd_x*ly) * pan_speed,
                                   (rgt_z*lx + fwd_z*ly) * pan_speed);
        }
    }

    // Left mouse drag + right stick — orbit (yaw + pitch around target)
    {
        float orbit_sign = kmyWorldMirrored() ? -1.0f : 1.0f;   /* (661) drag right = look right */
        if ((g_input.mouse_buttons & (1u << SDL_BUTTON_LEFT)) &&
            (g_input.mouse_dx != 0 || g_input.mouse_dy != 0)) {
            camera_orbit(&g_cam, orbit_sign * g_input.mouse_dx * 0.005f, -g_input.mouse_dy * 0.005f);
        }
        if (g_input.gp_right_x != 0.0f || g_input.gp_right_y != 0.0f)
            camera_orbit(&g_cam, orbit_sign * g_input.gp_right_x * 2.0f * dt, g_input.gp_right_y * 2.0f * dt);
    }

    if (asb_get_player_slot() >= 0) {
        /* Third-person player camera: keep pitch above a minimum elevation.
         * Below roughly this angle the view looks nearly along the
         * character's own body axis, which foreshortens even a correctly
         * posed/animated character into looking folded/broken -- confirmed
         * 2026-07-16 by rendering the same already-validated WALK.AOA clip
         * at multiple pitches: it reproduces the identical "folded" illusion
         * at pitch<=0 and looks like a normal person by pitch>=0.85 (see
         * AGENTS.md's camera-angle-illusion section). 0.5 is a compromise
         * between staying clear of the worst illusion zone and not overly
         * restricting the free third-person camera; it doesn't fully clear
         * up the most extreme clips (e.g. WALK_STAIRS_UP_HW) but the
         * default third-person pitch (0.65, level_frame_camera()) is
         * already comfortably above it. Doesn't apply when no player is
         * spawned -- low angles are legitimate there for inspecting level
         * geometry. */
        if (g_cam.pitch < 0.15f && !camera_script_active()) g_cam.pitch = 0.15f;   /* (665) the DC's own 10 deg sits here; (708) a scripted camera keeps its own */
    }

    // Mouse wheel + triggers — zoom in/out
    {
        float zoom_delta = 0.0f;
        if (g_input.mouse_wheel != 0)
            zoom_delta -= g_input.mouse_wheel * (g_cam.distance * 0.15f);
        /* (716) with a hero the right trigger is the run button */
        float trig = asb_get_player_slot() >= 0 ? 0.0f : g_input.gp_trigger_r - g_input.gp_trigger_l;
        if (trig != 0.0f)
            zoom_delta += trig * g_cam.distance * 3.0f * dt;
        if (zoom_delta != 0.0f) {
            camera_dolly(&g_cam, zoom_delta);
            float near = g_cam.distance * 0.01f;
            {   /* (1517) not below the DC's strip clip 1.0 */
                const char *nc = getenv("HH_NEAR_CLIP");
                float lo = (nc && atof(nc) > 0.0) ? (float)atof(nc) : 1.0f;
                if (near < lo) near = lo;
            }
            float far = g_cam.distance * 50.0f;
            if (far < 1000.0f) far = 1000.0f;
            camera_set_perspective(&g_cam, g_cam.fov_y, g_cam.aspect, near, far);
        }
    }

#undef GP_BTN
    /* (1628) Verkehr VOR der Knotenrechnung: traffic_tick lief in
     * asb_manager_execute_all, also NACH objman_update_all -- gezeichnet
     * wurde jedes Verkehrsauto an seiner Lage des VORIGEN Bildes (26..45
     * Einheiten hinter pos), waehrend Huelle und Motorradkollision die neue
     * Lage nahmen: der Fahrer prallte gegen einen unsichtbaren Klotz vor
     * dem Auto.  HH_TRAFFIC_EARLY=0 = alt. */
    {
        extern int g_traffic_ticked_early;
        static int early = -1;
        if (early < 0) { const char *e = getenv("HH_TRAFFIC_EARLY"); early = !(e && e[0] == '0'); }
        g_traffic_ticked_early = 0;
        if (early) {
            float fdt = kmyGetDeltaTime();
            if (fdt > 1.0f / 15.0f) fdt = 1.0f / 15.0f;
            traffic_tick(fdt);
            g_traffic_ticked_early = 1;
        }
    }
    asb_enemy_bodies_hold(1);
    objman_update_all(objman_get_global(), sim ? dt : 0.0f);
    asb_enemy_bodies_hold(0);
    {   /* (2067) HH_FLOAT_AUDIT=<Bild>: Messsonde, float_audit() */
        static int at = -2, n = 0;
        if (at == -2) { const char *e = getenv("HH_FLOAT_AUDIT"); at = e ? atoi(e) : -1; }
        if (at >= 0 && n++ == at) float_audit();
    }
    {   /* (1580) HH_OBJ_POS_EVERY=<n>: Messsonde, alle n Bilder jedes Objekt
         * mit Lage, Drehung, Animationszeit und Flaggen -- zwei Laeufe
         * vergleichen, um Nichtdeterminismus einem Objekt zuzuordnen. */
        static int every = -1;
        if (every < 0) { const char *e = getenv("HH_OBJ_POS_EVERY"); every = e ? atoi(e) : 0; }
        unsigned fr = (unsigned)kmyGetFrameCount();
        if (every > 0 && fr % (unsigned)every == 0) {
            ObjectManager *om = objman_get_global();
            for (int i = 0; om && i < MAX_OBJECTS; i++) {
                GameObject *o = om->slots[i];
                if (!o) continue;
                fprintf(stderr, "[objpos] %u %d '%s' f%08x p(%.3f %.3f %.3f) r(%.4f %.4f %.4f) t%.4f c%d b%.4f\n", fr, i, o->name,
                        (unsigned)o->flags, o->pos[0], o->pos[1], o->pos[2], o->rot[0], o->rot[1], o->rot[2], o->anim_time,
                        o->anim_clip, o->blend_alpha);
            }
        }
    }

    /* Automatic room-trigger detection (API[565] connected to the grid) --
     * classify the camera target against every registered room-trigger
     * point's grid each frame; transitions the current room via the same
     * core enter_room() uses on a match. See asb_room_check_triggers(). */
    {
        float room_check_pos[3] = { g_cam.target[0], g_cam.target[1], g_cam.target[2] };
        /* (705) FUN_8c04ec14 classifies the POSSESSED object's own world
         * position (_DAT_8c25abac + 8), not the camera's: under a fixed
         * camera (the VR ranges, API[143] slots) the target never reaches
         * the finish zone, so event 9 never came. */
        int have_player = 0;
        {
            int zs = asb_get_player_slot();
            GameObject *zp = zs >= 0 ? objman_get(objman_get_global(), zs) : NULL;
            have_player = zp != NULL;
            if (zp) { room_check_pos[0] = zp->pos[0]; room_check_pos[1] = zp->pos[1]; room_check_pos[2] = zp->pos[2]; }
        }
        /* (1841) _DAT_8c25abac + 8 is the OBJECT MATRIX, on foot his pelvis
         * (feet + 97.6, crouched 40.6).  The zones end just under the floor,
         * so the feet stood on their very edge.  HH_ZONE_FEET_OLD=1 = alt. */
        float zone_pos[3] = { room_check_pos[0], room_check_pos[1], room_check_pos[2] };
        {
            static int feet = -1;
            if (feet < 0) { const char *v = getenv("HH_ZONE_FEET_OLD"); feet = v && v[0] == '1'; }
            if (have_player && !feet && !bike_active()) zone_pos[1] += hero_hip_height();
            if (have_player && getenv("HH_ZONE_HIP_TRACE")) {
                static int last = -99;
                int a = asb_ambience_zone_classify(room_check_pos), b = asb_ambience_zone_classify(zone_pos);
                if (a != b && a * 1000 + b != last) { last = a * 1000 + b;
                    fprintf(stderr, "[zone] Bild %u (%.0f %.0f %.0f): Fuesse %d, Becken %d\n", (unsigned)kmyGetFrameCount(),
                            room_check_pos[0], room_check_pos[1], room_check_pos[2], a, b); }
            }
        }
        asb_room_check_triggers(zone_pos);
        /* (706) FUN_8c04efe0 runs the zone pass only with bit 0x10 of the
         * mode's tick flags -- the result screen (0x1a), the VR menu (3)
         * and the cutscene modes have it clear */
        if (game_mode_tick_flags(game_mode_get()) & GM_TICK_ZONES) {
            /* (1332) FUN_8c08d180, first block.  (2047) It asks FUN_8c09aeb2
             * for the position as the zones do: the PELVIS, not the feet.
             * HH_MAP_FLOOR_FEET=1 = alt. */
            static int ffeet = -1;
            if (ffeet < 0) { const char *v = getenv("HH_MAP_FLOOR_FEET"); ffeet = v && v[0] == '1'; }
            if (have_player) map_hud_floor_tick(ffeet ? room_check_pos : zone_pos);
            asb_ambience_zone_dispatch_events(zone_pos);
            map_hud_region_tick(zone_pos);   /* (638) event 0x23 + map fog of war */
            asb_actionpoint_zone_dispatch_events(zone_pos);
        }

        /* todo.md (501): FUN_8c0b65d0 laeuft je Bild aus FUN_8c04d830 und
         * schickt alle 150 Ticks die naechste Spinnenwelle -- aber nur,
         * solange keine aktiv ist. Ohne angelegten Vorrat ein No-Op, also
         * kostet es ausserhalb der Bank nichts. Die Spielerposition:
         * FUN_8c0b63fc misst gegen &DAT_8c2e1a64, den Helden; hier steht
         * das Kameraziel, das ihm in dieser Szene folgt. */
        /* DAT_8c147b28: FUN_8c016df8 stellt sie je Bild. Sie MUSS vor
         * den Ticks stehen, weil searchlight_tick_all() sie liest. */
        /* (827) both count DC frames (30 Hz): once per logic tick, not
         * once per drawn frame -- the seconds clock ran twice as fast */
        /* (828) and the three after it: FUN_8c0705a0 (fake soldiers), the
         * searchlights and the glow pool FUN_8c095b08 step per DC frame
         * too -- per drawn frame their sweeps, fades and ages ran 2x */
        fake_soldier_set_hero_pos(room_check_pos);
        asb_spider_ride_test((int)kmyGetFrameCount(), room_check_pos);
        for (int st = 0; st < asb_logic_steps(); st++) {
            video_clock_advance();
            if (game_mode_sim_runs())      /* (2065) 0x8c04d8da */
            spider_pool_tick(room_check_pos);
            /* FUN_8c0705a0 laeuft im DC aus demselben Tick wie der
             * Spinnenzaehler (FUN_8c04d830). Die Heldenposition wird
             * hereingereicht, weil FUN_8c05da66 sie aus 0x8c2e1a64 liest. */
            if (game_mode_sim_runs()) {    /* (2065) 0x8c04d8d4, 0x8c04d94a */
            fake_soldier_tick();
            /* 0x8c2e1a64 = ctx+0x50, the hip (1705) */
                float hip[3] = { room_check_pos[0], room_check_pos[1], room_check_pos[2] };
                if (have_player) hip[1] += hero_hip_height();
                searchlight_tick_all(hip);
            }
            /* FUN_8c095b08; der Scheinwerfer schreibt seinen Platz direkt
             * davor neu, deshalb steht der Takt danach. */
            if (game_mode_render_runs())   /* (2065) FUN_8c0c3b20 in the render list */
            glow_pool_tick();
        }
    }

    /* Fire trigger zone events when camera target enters a zone.
     * Zones registered by the DC engine may be plane/line zones (zero width in one
     * dimension).  Expand degenerate dimensions so they can actually be entered.
     * DC always fires event=9; the arg selects the transition (zone 13=outside,
     * zone 14=inside for the gas-station door). */
    {
        static int in_zone[ASB_MAX_TRIGGER_ZONES] = {0};
        static float prev_cx = 0.0f;
        float cx = g_cam.target[0], cy = g_cam.target[1], cz = g_cam.target[2];
        for (int zi = 0; zi < g_asb_trigger_zone_count; zi++) {
            AsbTriggerZone *z = &g_asb_trigger_zones[zi];
            /* Expand zero-width dimensions; treat y=0 zones as ground-plane (ignore Y) */
            float xmin = z->min_x, xmax = z->max_x;
            float ymin = z->min_y, ymax = z->max_y;
            float zmin = z->min_z, zmax = z->max_z;
            if (xmax - xmin < 1.0f) { xmin -= 200.0f; xmax += 200.0f; }
            if (ymax - ymin < 1.0f) { ymin = -1e6f;   ymax = 1e6f; }
            if (zmax - zmin < 1.0f) { zmin -= 200.0f; zmax += 200.0f; }
            int inside = (cx >= xmin && cx <= xmax &&
                          cy >= ymin && cy <= ymax &&
                          cz >= zmin && cz <= zmax);
            /* (2052) The boxes are the port's own (API[480] repairs an edge of the
             * enemies' path graph, FUN_8c028afc): in S27_HQ_3 the box round the
             * path at door 04 sent "zone 14", and the camera flew off into the
             * crate room.  A level with a trigger tree gets event 9 from there
             * (FUN_8c04ec14), so the box stays silent.  HH_PATH_ZONE_EVENT=1 = alt. */
            static int pze = -1;
            if (pze < 0) { const char *e = getenv("HH_PATH_ZONE_EVENT"); pze = e && e[0] == '1'; }
            if (inside && !in_zone[zi] && (pze || !asb_ambience_zone_present())) {
                /* Determine zone arg from crossing direction:
                 * For a plane-zone at x=thresh (min_x==max_x), crossing from
                 * high x to low x enters the interior (arg0=14); the reverse exits (arg0=13). */
                int arg0 = 14;
                if (z->max_x - z->min_x < 1.0f) {
                    float thresh = z->min_x;
                    if (prev_cx > thresh && cx <= thresh) arg0 = 14;
                    else if (prev_cx < thresh && cx >= thresh) arg0 = 13;
                }
                fprintf(stderr, "[level] entered zone[%d] '%s' → event=9/arg0=%d\n", zi,
                        (z->label && *z->label) ? z->label : "(null)", arg0);
                asb_manager_dispatch_all(&g_level_scripts, 9, arg0, 0);
            }
            in_zone[zi] = inside;
        }
        prev_cx = cx;
    }

    /* zone_state=1 once trigger zones are registered: activates NPC animation block */
    int zone_state = (g_asb_trigger_zone_count > 0) ? 1 : 0;
    /* todo.md (512): `API[553]`/[554]/[555] stehen im Korpus ausschliesslich
     * im Ereignis-0x1e-Zweig ihrer vier Skripte (`LICENCE_A04.ASB` Instr.
     * 587, hinter Sprungtabelleneintrag 0x1e -> 511). Passiv wird der Zweig
     * also nie erreicht. HH_SEARCHLIGHT_EVENT=1 feuert 0x1e EINMAL an den
     * Levelskripten -- nicht, um eine Aufrufstelle zu erfinden, sondern um
     * die vorhandene ueber den eigenen Verteiler des Spiels zu erreichen. */
    /* (633): event 0 is the scheduled-timer expiry (FUN_8c0cef40, API[0]..[3]),
     * delivered by asb_manager_tick_timers() with the queued arguments. The
     * per-frame broadcast below was an early-port invention; with scripts now
     * parked on YIELD (asb_vm.c) it would re-enter every event-0 handler each
     * frame. Off by default, HH_EVENT0_EVERY_FRAME=1 restores it. */
    {
        static int every = -1;
        if (every < 0) { const char *e = getenv("HH_EVENT0_EVERY_FRAME"); every = (e && e[0] == '1'); }
        if (every)
            asb_manager_dispatch_all(&g_level_scripts, 0 /* EVENT_UPDATE */, zone_state, 0);
        else
            (void)zone_state;
    }
    /* NACH dem Ereignis-0-Verteiler, und das ist kein Stilfrage: beide setzen
     * nur `pc`, ausgefuehrt wird erst unten. Wer zuerst verteilt, verliert --
     * beim ersten Versuch stand die Sonde davor, und Ereignis 0 hat den
     * Einsprungpunkt sofort ueberschrieben. */
    {   /* (1777) HH_HP_SET="<frame>:<value>": the hero's health, once */
        static int hfr = 0, hdone = 0;
        const char *hs = getenv("HH_HP_SET");
        if (hs && !hdone && strchr(hs, ':') && ++hfr >= atoi(hs)) { hdone = 1; float hv = (float)atof(strchr(hs, ':') + 1);
            if (hv < 0.0f) player_hp_damage(-hv); else player_hp_set(hv); }   /* negative: a hit */
    }
    {   /* (1761) HH_LEVEL_CHANGE="<frame>:<name>": API[229] by hand, once;
         * (1881) several with ';' between them, each frame counted from the last change */
        static int done = 0, fr = 0;
        static const char *lc = NULL; static int lc_init = 0;
        if (!lc_init) { lc_init = 1; lc = getenv("HH_LEVEL_CHANGE"); }
        if (lc && !done && strchr(lc, ':') && ++fr >= atoi(lc)) {
            /* (1776) "<frame>:<name>@x,y,z,yaw_deg,camera": with API[234]'s entry */
            char nm[128]; done = 1;
            snprintf(nm, sizeof nm, "%s", strchr(lc, ':') + 1);
            char *next = strchr(nm, ';'); if (next) *next = 0;
            lc = strchr(lc, ';');
            if (lc) { lc++; done = 0; fr = 0; }
            char *at = strchr(nm, '@');
            if (at) {
                float p[3] = { 0, 0, 0 }, yw = 0.0f; int cam = 8;
                *at = 0;
                if (sscanf(at + 1, "%f,%f,%f,%f,%d", &p[0], &p[1], &p[2], &yw, &cam) >= 4) asb_stage_entry_transform(p, yw, cam);
            }
            asb_request_level_change(nm);
        }
    }
    /* HH_FIRE_EVENT="0x1e" oder "0x18,7" -- feuert die genannten Ereignisse
     * EINMAL an die Levelskripte, je eines pro Bild in der angegebenen
     * Reihenfolge. Kein erfundener Aufrufort: mehrere Systeme (Scheinwerfer
     * 553-556, die "fake soldiers" 584-587) haben ihre einzigen
     * Aufrufstellen in Ereigniszweigen, die passiv nie laufen. Eines pro
     * Bild, weil zwei Verteiler sich denselben Programmzaehler teilen. */
    {
        const char *fe = getenv("HH_FIRE_EVENT");
        if (fe) {
            static int idx = 0;
            static int delay = 0;
            if (delay++ >= 30) {          /* dem Level Zeit zum Laden geben */
                const char *p2 = fe;
                for (int k = 0; k < idx && p2; k++) {
                    p2 = strchr(p2, ',');
                    if (p2) p2++;
                }
                if (p2 && *p2) {
                    /* (859) "ereignis[:arg0[:arg1]]" -- 0x13:23 erreicht den
                     * Zweig "Fortschrittsmeldung 23" von S48_HQ_1 */
                    char *q = NULL;
                    long ev = strtol(p2, &q, 0), a0 = 0, a1 = 0;
                    if (q && *q == ':') { a0 = strtol(q + 1, &q, 0);
                        if (q && *q == ':') a1 = strtol(q + 1, &q, 0); }
                    fprintf(stderr, "[probe] Ereignis 0x%lx (%ld, %ld) an die Levelskripte\n", ev, a0, a1);
                    asb_manager_dispatch_all(&g_level_scripts, (uint32_t)ev, (uint32_t)a0, (uint32_t)a1);
                    idx++;
                }
            }
        }
    }
    /* (891) HH_NUMFLAG="<id>:<wert>[,...]" -- setzt nummerierte Flaggen
     * (API[274]/[275]-Raum) einmal nach 30 Bildern, z. B. 12 = Fortschritts-
     * stufe fuer das Starttor (race_gate.h). Nach 20 Bildern, also VOR
     * HH_FIRE_EVENT (30). Sonde, kein Spielverhalten. */
    {
        static int done = 0, wait = 0, at = -1;
        const char *nf = getenv("HH_NUMFLAG");
        /* (1444) HH_NUMFLAG_AT=<bild>: frueher setzen, z. B. 0 -- API[459]
         * liest den Bombenzeitgeber (Werte 4/5) schon im Levelstart */
        if (at < 0) { const char *e = getenv("HH_NUMFLAG_AT"); at = e ? atoi(e) : 20; }
        if (nf && !done && wait++ >= at) {
            done = 1;
            const char *p = nf;
            while (p && *p) {
                char *q = NULL;
                long id = strtol(p, &q, 0), v = 1;
                if (q && *q == ':') v = strtol(q + 1, &q, 0);
                asb_numbered_flag_write((int)id, (int)v);
                fprintf(stderr, "[probe] Flagge %ld = %ld\n", id, v);
                p = q ? strchr(q, ',') : NULL;
                if (p) p++;
            }
        }
    }
    /* (880) HH_OBJ_EVENT="<namensteil>:<ereignis>[:arg0[:arg1]]" -- dieselbe
     * Sonde fuer OBJEKTskripte (DSO_*): einmal nach 60 Bildern an jedes
     * Objekt, dessen Name den Teil enthaelt (Gross/Klein egal), ueber
     * asb_broadcast_event_to_object() -- den Weg von API[44]. Damit laufen
     * Zweige wie DSO_BARRELs Treffer (0x1d), die kopflos nie feuern. */
    {
        static int done = 0, wait = 0;
        const char *oe = getenv("HH_OBJ_EVENT");
        static long at = -1;
        if (at < 0) { const char *ea = getenv("HH_OBJ_EVENT_AT"); at = ea ? atol(ea) : 60; }
        if (oe && !done && wait++ >= at) {
            done = 1;
            char part[64] = {0}; long ev = 0, a0 = 0, a1 = 0;
            const char *c = strchr(oe, ':');
            if (c && c - oe < (long)sizeof(part)) {
                memcpy(part, oe, (size_t)(c - oe));
                char *q = NULL;
                ev = strtol(c + 1, &q, 0);
                int have_a1 = 0;
                if (q && *q == ':') { a0 = strtol(q + 1, &q, 0);
                    if (q && *q == ':') { a1 = strtol(q + 1, &q, 0); have_a1 = 1; } }
                /* 0x1d = TREFFER: Argument 1 ist der Trefferdatensatz, den
                 * API[527] liest. Ohne eigenes Argument einer mit Schaden 1000. */
                if (ev == 0x1d && !have_a1) a1 = (long)hit_record_make(0, 1000.0f, -1);
                ObjectManager *om = objman_get_global();
                int hits = 0;
                for (int k = 0; om && k < om->count; k++) {
                    GameObject *go = objman_get(om, k);
                    if (!go || !strcasestr(go->name, part)) continue;
                    fprintf(stderr, "[probe]   -> Objekt %d '%s' bei (%.0f,%.0f,%.0f) modell=%d sichtbar=%d\n", k, go->name,
                            (double)go->pos[0], (double)go->pos[1], (double)go->pos[2],
                            go->aob_model != NULL, (go->flags & OBJ_FLAG_VISIBLE) != 0);
                    asb_broadcast_event_to_object(k, (uint32_t)ev, (uint32_t)a0, (uint32_t)a1);
                    hits++;
                }
                fprintf(stderr, "[probe] Ereignis 0x%lx (%ld, %ld) an %d Objekt(e) '*%s*'\n",
                        ev, a0, a1, hits, part);
            }
        }
    }
    asb_manager_execute_all(&g_level_scripts);
    { extern int g_traffic_ticked_early; g_traffic_ticked_early = 0; }   /* (1628) */

    /* (646) The level change.  FUN_8c0954b4 runs once per frame from the
     * top-level loop and, with DAT_8c150e64 raised by API[229]/[232]/[234]
     * (FUN_8c095444), tears the level down, loads "AHFDATA\<name>.AHF" and
     * hands event 0xe to the boot script, which loads and starts the
     * level's own script.  Here: the same after the script pass, through
     * the scene's own shutdown/init pair, with the staged entry transform
     * applied on top.  MainMenu/ContinueMenu are scenes this port does not
     * have; they are logged and left. */
    {
        char dest[128];
        float spos[3]; float syaw = 0.0f; int scam = -1;
        int r = asb_take_pending_level(dest, sizeof(dest), spos, &syaw, &scam);
        if (r) {
            int idx = -1;
            size_t dl = strlen(dest);
            for (int i = 0; i < g_ahf_count; i++) {
                const char *n = g_ahf_list[i];          /* "S27_HQ_1.AHF" */
                size_t nl = strlen(n);
                if ((nl == dl && strcasecmp(n, dest) == 0) ||
                    (nl == dl + 4 && strncasecmp(n, dest, dl) == 0 && strcasecmp(n + dl, ".AHF") == 0)) {
                    idx = i; break;
                }
            }
            if (idx < 0) {
                fprintf(stderr, "[level] level change to '%s': no such archive -- "
                                "%s\n", dest,
                        (strcasecmp(dest, "MainMenu") == 0 || strcasecmp(dest, "ContinueMenu") == 0)
                            ? "a menu scene this port does not have" : "ignored");
            } else {
                fprintf(stderr, "[level] level change: '%s' -> '%s' (archive %d)%s\n",
                        g_ahf_list[g_current_ahf], dest, idx,
                        r == 2 ? ", with entry transform" : "");
                asb_disc_end_clear();   /* (1672) FUN_8c0954b4 -> FUN_8c0dc9a8: neue Momentaufnahme */
                /* (1899) FUN_8c095444: memset(0x8c24766c, 0, 0x40) -- the place name goes
                 * with its level.  HH_PLACE_OLD=1 = alt. */
                if (!getenv("HH_PLACE_OLD")) { void ui_text_set_subtitle(const char *key); ui_text_set_subtitle(NULL); }
                aquadome_fight_reset();   /* (1674) Waffenschaden zurueck, Zustand weg */
                level_send_shutdown_event();      /* (1761) */
                level_scene_shutdown();
                g_current_ahf = idx;
                level_scene_init();
                /* (1776) API[234] keeps DEGREES (FUN_8c026048 multiplies by
                 * 0x8c0260ac = pi/180); they went in here as radians, so the
                 * hero faced 117 instead of 90 after every level change.
                 * HH_ENTRY_YAW_OLD=1 = old. */
                if (r == 2) {
                    asb_set_entry_transform(spos, getenv("HH_ENTRY_YAW_OLD") ? syaw : syaw * 0.01745329f);
                    asb_checkpoint_save();
                }
                /* (1777) WITHDRAWN: "a fresh entry comes back full".  The
                 * level change (FUN_8c0954b4) does not touch 0x8c2e1ab0; only
                 * Continue (FUN_8c0dcc50) sets it to the maximum.  What heals
                 * on the way are items and API[267] -- S52_FA calls it with
                 * 100 at its first entry, pointless if entering healed.  Only
                 * a dead hero (Game Over -> MainMenu) is filled up, for the
                 * starts that skip NEWGAME's API[307].
                 * HH_LEVEL_HEAL_OLD=1 = old. */
                if (player_hp_get() <= 0.0f || getenv("HH_LEVEL_HEAL_OLD")) player_hp_fill();
                if (getenv("HH_HP_TRACE")) fprintf(stderr, "[hp] after the level change: %.2f of %.2f\n",
                                                   (double)player_hp_get(), (double)player_hp_max());
                return 1;
            }
        }
    }
    return 1;
}

static void render_object_markers(void)
{
    if (!g_show_markers) return;
    ObjectManager *mgr = objman_get_global();
    int count = objman_count(mgr);
    if (count <= 0) return;

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glPointSize(5.0f);

    glBegin(GL_POINTS);
    for (int i = 0; i < count; i++) {
        GameObject *obj = objman_get(mgr, i);
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;
        if (obj->aob_model) continue; /* skip — already has visible geometry */
        glColor4f(0.0f, 1.0f, 0.8f, 1.0f);
        glVertex3fv(obj->pos);
    }
    glEnd();

    glPointSize(1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
}

static void render_agd_markers(void)
{
    if (!g_show_markers) return;

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);

    /* PATH graphs: yellow points + lines along each point's confirmed
       bidirectional link list (see agd_loader.h's AgdPathPoint). */
    glPointSize(4.0f);
    glColor4f(1.0f, 1.0f, 0.0f, 1.0f);
    glBegin(GL_POINTS);
    for (int p = 0; p < g_level_agd.path_count; p++) {
        AgdPath *path = &g_level_agd.paths[p];
        if (path->is_search_points) continue;
        for (int i = 0; i < path->point_count; i++)
            glVertex3fv(path->points[i].pos);
    }
    glEnd();

    glColor4f(0.8f, 0.8f, 0.0f, 1.0f);
    for (int p = 0; p < g_level_agd.path_count; p++) {
        AgdPath *path = &g_level_agd.paths[p];
        if (path->is_search_points) continue;
        glBegin(GL_LINES);
        for (int i = 0; i < path->point_count; i++) {
            AgdPathPoint *pt = &path->points[i];
            for (int l = 0; l < pt->link_count; l++) {
                uint16_t other = pt->links[l];
                if (other <= (uint16_t)i) continue; /* draw each edge once */
                if (other >= path->point_count) continue;
                glVertex3fv(pt->pos);
                glVertex3fv(path->points[other].pos);
            }
        }
        glEnd();
    }

    /* DOOR — orange, ITEM — cyan, DYNO — magenta, LOAT — white */
    glPointSize(6.0f);
    glBegin(GL_POINTS);
    glColor4f(1.0f, 0.5f, 0.0f, 1.0f);
    for (int i = 0; i < g_level_agd.door_count; i++)
        glVertex3fv(g_level_agd.doors[i].pos);
    glColor4f(0.0f, 1.0f, 1.0f, 1.0f);
    for (int i = 0; i < g_level_agd.item_count; i++)
        glVertex3fv(g_level_agd.items[i].pos);
    glColor4f(1.0f, 0.0f, 1.0f, 1.0f);
    for (int i = 0; i < g_level_agd.dyno_count; i++)
        glVertex3fv(g_level_agd.dyno_instances[i].pos);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    for (int i = 0; i < g_level_agd.loat_count; i++)
        glVertex3fv(g_level_agd.loat_points[i].pos);
    glEnd();

    glPointSize(1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_TEXTURE_2D);
}

/* (1449) the sky between the opaque and the translucent lists */
static void level_pre_trans_hook(void)
{
    skidmark_draw();          /* (1321) FUN_8c0d0c12; (2007) before the translucent list, so the smoke lies over it */
    if (asw_backdrop_late()) return;
    if (kmyNightVision()) glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);   /* (1137) */
    render_backdrop_sky();
    if (kmyNightVision()) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

static void level_post_render_hook(void)
{
    if (kmyNightVision()) glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);   /* (1137) */
    render_bspg_geometry();   /* backdrop; the grey GBSP collision mesh only with HH_BSPG_SOLID=1 (1140) */
    render_bspg_collision();  /* wireframe overlay — toggle with C key */
    render_object_markers();  /* position dots for non-geometry objects — O key */
    render_agd_markers();     /* .AGD paths/doors/items/dyno/loat — O key */
    asb_laser_render();       /* (903) FUN_8c092d38, Laservisiere */
    tracer_draw();            /* (1317) FUN_8c0f19a8, Leuchtspuren */
    decal_draw();             /* (1089) 0x8c054a04, Einschussloecher */
    glow_draw();              /* (1144) FUN_8c095ba8: the glow pool on its LMAP receivers */
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    /* Full-screen flash overlay for state transitions (API[143]/[144]) */
    if (g_flash_alpha > 0.01f) {
        float a = g_flash_alpha < 1.0f ? g_flash_alpha : 1.0f;
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_LIGHTING);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
        glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
        glDisable(GL_TEXTURE_2D);
        glBegin(GL_QUADS);
            glColor4f(g_flash_r, g_flash_g, g_flash_b, a);
            glVertex2f(-1.0f, -1.0f); glVertex2f(1.0f, -1.0f);
            glVertex2f( 1.0f,  1.0f); glVertex2f(-1.0f, 1.0f);
        glEnd();
        glMatrixMode(GL_PROJECTION); glPopMatrix();
        glMatrixMode(GL_MODELVIEW);  glPopMatrix();
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
    }

    debug_overlay_draw();
}

static void level_scene_render(void)
{
    float dt = kmyGetDeltaTime();
    if (g_flash_alpha > 0.0f) {
        g_flash_alpha -= g_flash_decay * dt;
        if (g_flash_alpha < 0.0f) g_flash_alpha = 0.0f;
    }

    /* (881) HH_CAM_AT -- Sonde fuer Bildbelege an Stellen, die die
     * Startkamera nicht zeigt. Zwei Formen:
     *   "ex,ey,ez:tx,ty,tz"          feste Kamera
     *   "obj:<namensteil>[:abstand[:winkel]]" auf das erste Objekt, dessen Name den
     *                                Teil enthaelt (Ziel = Position + 80 in y,
     *                                Auge schraeg darueber)
     * Ab HH_CAM_AT_FROM (Bild, Vorgabe 0). Nur Bild, keine Spielwirkung
     * ausser dass Systeme, die g_cam lesen, die Sondenkamera sehen. */
    {
        static int parsed = 0, mode = 0; static float e3[3], t3[3], dist = 500.0f, yaw_deg = 45.0f;
        static char part[64]; static long from = 0;
        if (!parsed) {
            parsed = 1;
            const char *c = getenv("HH_CAM_AT");
            const char *f = getenv("HH_CAM_AT_FROM");
            if (f) from = atol(f);
            if (c && !strncmp(c, "obj:", 4)) {
                const char *q = c + 4, *k = strchr(q, ':');
                size_t n = k ? (size_t)(k - q) : strlen(q);
                if (n >= sizeof(part)) n = sizeof(part) - 1;
                memcpy(part, q, n); part[n] = 0;
                if (k) { dist = (float)atof(k + 1);
                    const char *k2 = strchr(k + 1, ':');
                    if (k2) yaw_deg = (float)atof(k2 + 1); }
                mode = 2;
            } else if (c && sscanf(c, "%f,%f,%f:%f,%f,%f", &e3[0], &e3[1], &e3[2],
                                   &t3[0], &t3[1], &t3[2]) == 6) mode = 1;
        }
        if (mode && (long)kmyGetFrameCount() >= from) {
            int ok = 1;
            if (mode == 2) {
                ok = 0;
                ObjectManager *om = objman_get_global();
                for (int k = 0; om && k < om->count; k++) {
                    GameObject *go = objman_get(om, k);
                    if (!go || !go->name[0] || !strcasestr(go->name, part)) continue;
                    t3[0] = go->pos[0]; t3[1] = go->pos[1] + 80.0f; t3[2] = go->pos[2];
                    float yr = yaw_deg * 3.14159265f / 180.0f;
                    e3[0] = t3[0] + dist * 0.85f * cosf(yr); e3[1] = t3[1] + dist * 0.5f;
                    e3[2] = t3[2] + dist * 0.85f * sinf(yr);
                    static int said = 0;
                    if (!said++) fprintf(stderr, "[probe] HH_CAM_AT: Objekt %d '%s' bei (%.0f,%.0f,%.0f)\n",
                                         k, go->name, (double)go->pos[0], (double)go->pos[1], (double)go->pos[2]);
                    ok = 1; break;
                }
            }
            if (ok) {
                g_cam.type = CAMERA_FIXED;
                memcpy(g_cam.pos, e3, sizeof(e3));
                memcpy(g_cam.target, t3, sizeof(t3));
            }
        }
    }
    camera_slot_driven(CAMERA_DRIVE_DRAW);                      /* (1961) */
    camera_update(&g_cam, dt);
    { static int tr = -1, n = 0; if (tr < 0) tr = getenv("HH_CAMSCRIPT_TRACE") ? 1 : 0;
      static int ev = -1; if (ev < 0) { const char *e = getenv("HH_CAMSCRIPT_EVERY"); ev = e ? atoi(e) : 60; if (ev < 1) ev = 1; }
      if (tr && (++n % ev) == 0) fprintf(stderr, "[cam] render pos (%.0f, %.0f, %.0f) target (%.0f, %.0f, %.0f) yaw %.2f pitch %.2f dist %.0f type %d\n",
          g_cam.pos[0], g_cam.pos[1], g_cam.pos[2], g_cam.target[0], g_cam.target[1], g_cam.target[2], g_cam.yaw, g_cam.pitch, g_cam.distance, g_cam.type); }
    camera_apply(&g_cam);
    if (!follow_job_early()) follow_job_tick();                /* (2025) FUN_8c0a1340, head of the draw pass */
    camera_view_axis_set(g_cam.pos, g_cam.target);             /* (1311) */
    camera_view_up_set(g_cam.up);                              /* (1318) */
    {   float fw[3], ey[3], up[3];                             /* (1318) FUN_8c0b02bc */
        if (camera_view_axis(fw) && camera_view_eye_up(ey, up)) race_track_arrow_tick(ey, fw, up, race_clock_running() || race_clock_held()); }

    /* Update OpenAL listener — follows the camera by default, or a
     * script-driven override (API[381]-[384]: player / fixed pos / object). */
    if (pos_audio_enabled()) {
        float ovr_pos[3], ovr_fwd[3], ovr_up[3];
        if (asb_get_audio_listener_override(ovr_pos, ovr_fwd, ovr_up)) {
            pos_audio_update_listener(ovr_pos[0], ovr_pos[1], ovr_pos[2],
                                       ovr_fwd[0], ovr_fwd[1], ovr_fwd[2],
                                       ovr_up[0], ovr_up[1], ovr_up[2]);
            asb_listener_zone_dispatch_events(ovr_pos);     /* (640) events 0xb/0xc */
        } else {
            float *cp = g_cam.pos;
            float *ct = g_cam.target;
            float *cu = g_cam.up;
            float fx = ct[0]-cp[0], fy = ct[1]-cp[1], fz = ct[2]-cp[2];
            float flen = sqrtf(fx*fx + fy*fy + fz*fz);
            if (flen > 0.0001f) { fx /= flen; fy /= flen; fz /= flen; }
            pos_audio_update_listener(cp[0], cp[1], cp[2], fx, fy, fz, cu[0], cu[1], cu[2]);
            asb_listener_zone_dispatch_events(cp);
        }
    }

    kmySetPostRenderHook(level_post_render_hook);
    kmySetPreTranslucentHook(level_pre_trans_hook);   /* (1449) */
    /* (558) Der Sichtkegel wird EINMAL je Bild aus der frisch angewandten
     * Kameramatrix gebildet; `objman_render_all()` fragt ihn je Objekt. */
    camera_frustum_update();
    {   float vd[3] = { g_cam.target[0] - g_cam.pos[0], g_cam.target[1] - g_cam.pos[1], g_cam.target[2] - g_cam.pos[2] };
        asw_visibility_update(objman_get_global(), g_cam.pos, vd); }   /* (2008) */
    camera_frustum_selftest();
    asw_cola_tick();            /* (1357) FUN_8c113f14: COLA-Farbbaenke ueber die Zeit */
    { extern void hud_sprite_cola_tick(void); hud_sprite_cola_tick(); }   /* (1903) */
    light_anim_tick();          /* (1750) FUN_8c05617c: LGAN-Lichter */
    objman_render_all(objman_get_global());
    asb_emitters_render();      /* (763) die laufenden Partikelemitter */
}

/* (1761) Event 0x0d, "shut down, you are being replaced": FUN_8c0954b4 fires
 * 0x0e at HEADHUNTER.ASB, whose handler (instr 165) passes 0x0d to the level
 * script it loaded before; that one hands it on to its own child scripts.
 * 107 scripts clean up there: the licence tests clear (132,255) and the VR
 * flag (189,1), S05_LAB takes an item back.  The port runs no boot script, so
 * the level's own script gets it here.  HH_EVENT13=0 = alt (never sent). */
static void level_send_shutdown_event(void)
{
    const char *v = getenv("HH_EVENT13");
    if (v && v[0] == '0') return;
    const char *lv = (g_current_ahf >= 0 && g_current_ahf < g_ahf_count) ? g_ahf_list[g_current_ahf] : "";
    size_t ll = strlen(lv);
    if (ll > 4 && strcasecmp(lv + ll - 4, ".AHF") == 0) ll -= 4;
    for (int i = 0; i < g_level_scripts.count; i++) {
        asb_script_t *sc = g_level_scripts.scripts[i];
        if (!sc || !sc->name) continue;
        const char *nb = strrchr(sc->name, '\\');
        nb = nb ? nb + 1 : sc->name;
        if (strlen(nb) != ll + 4 || strncasecmp(nb, lv, ll) != 0) continue;
        int r = asb_script_fire(sc, 0x0d, 0, 0);
        fprintf(stderr, "[level] event 0x0d an '%s'%s; Flaggen (132,255)=%d (189,1)=%d\n", nb,
                r ? "" : " (kein Handler)", asb_cond_flag_query(0x84, 0xff), asb_cond_flag_query(0xbd, 1));
        return;
    }
}

/* (1883) Nothing the hero was in the middle of outlives his level.  These sat in
 * agd_loat_register_all(), so a level without an .AGD (the bike licences) kept
 * a running roll and stepped it through the freed clip; the lower ones had no
 * caller at all.  HH_HERO_LEVEL_RESET=0 = alt. */
static void hero_level_reset(void)
{
    extern void head_look_reset(void), hero_turn_reset(void), hero_crouch_reset(void), hero_roll_reset(void),
                hero_wall_reset(void), hero_stealth_reset(void), hero_hit_reset(void), hero_aim_pose_reset(void),
                hero_grenade_reset(void), hero_mine_reset(void), hero_run_factor_reset(void), hero_stairs_reset(void),
                hero_trace_reset(void), hero_action_reset(void), hero_gait_reset(void);
    const char *e = getenv("HH_HERO_LEVEL_RESET");
    if (e && e[0] == '0') return;
    head_look_reset(); hero_turn_reset(); hero_mine_reset(); hero_grenade_reset();
    hero_crouch_reset(); hero_roll_reset(); hero_wall_reset(); hero_stealth_reset(); hero_hit_reset();
    hero_aim_pose_reset(); hero_run_factor_reset(); hero_stairs_reset(); hero_trace_reset();
    hero_action_reset(); hero_gait_reset(); enemy_watch_reset();
}

static void level_scene_shutdown(void)
{
    hero_level_reset();
    kmySetPostRenderHook(NULL);
    kmySetPreTranslucentHook(NULL);   /* (1449) */
    title_screen_stop();        /* (670) before the objects go */
    end_credits_close();        /* (1763) */
    vr_menu_stop();             /* (676) */
    licence_test_reset();       /* (677) */
    if (!getenv("HH_FIRE_WAIT_OLD")) acm_play_stop();       /* (1882) no scene survives its level */
    camera_set_path_hook(NULL);
    objman_clear(objman_get_global()); asb_set_player_slot(-1);
    asb_manager_clear(&g_level_scripts);
    s_level_serial++;
    if (!getenv("HH_BACKDROP_KEEP")) asw_clear_backdrop();   /* (1916) API[57]'s sky stood behind the menus after a level */
    if (!getenv("HH_ASW_NAME_KEEP")) asw_forget_current();   /* (1920) */
    asw_ground_tris_reset();    /* (1914) a level without an .ASW (the menus) kept the last one's floor */
    { extern void leila_help_dismiss(void); leila_help_dismiss(); }   /* (1909) the help window ends with its level */
    if (!getenv("HH_MODE_LEAK_OLD")) { extern int game_mode_stack_clear(void); game_mode_stack_clear(); }   /* (1897) */
    level_inited = 0;
}

// ================================================================
// Game loop — dispatches to scene manager
// ================================================================

int game_main_loop_tick(void)
{
    // One-time init
    if (!g_scene_inited) {
        /* Was only registered in level_scene_init(), so SIGUSR1 (the P-key
         * screenshot's scripted-testing equivalent) fell back to its default
         * disposition (terminate the process) whenever the browser scene was
         * active instead of the level scene. Register it once here instead. */
        signal(SIGUSR1, sig_usr1);
    signal(SIGUSR2, sig_usr2);
        ensure_ahf_catalog();
        g_current_ahf = g_config.ahf_index;
        if (g_current_ahf < 0 || g_current_ahf >= g_ahf_count) g_current_ahf = 0;
        /* (1543) The DC's boot: FUN_8c04e7de sets the PAL flag DAT_8c147b40
         * and, on a PAL console, the 60-Hz flag to 0; then HEADHUNTER.ASB
         * (instr 161) requests the level "5060hz" before anything else.
         * 5060HZ.ASB asks API[534] and on NTSC goes straight on to
         * "MainMenu" -- so here a GAME start (the MAINMENU archive) on a PAL
         * console goes through 5060HZ first, at 50 Hz until the choice;
         * NTSC starts the title directly, as before.  Level starts (any
         * other archive) keep video_hz.  HH_BOOT_5060_OLD=1 = never. */
        if (g_config.starting_scene == 1 && g_current_ahf < g_ahf_count &&
            strcasecmp(g_ahf_list[g_current_ahf], "MAINMENU.AHF") == 0) {
            const char *bo = getenv("HH_BOOT_5060_OLD");
            const char *pr = getenv("HH_PAL_REGION");
            int pal = (pr && pr[0]) ? (pr[0] == '1') : g_config.pal_console;
            if (pal && !(bo && bo[0] == '1')) {
                for (int i = 0; i < g_ahf_count; i++)
                    if (strcasecmp(g_ahf_list[i], "5060HZ.AHF") == 0) {
                        g_current_ahf = i;
                        video_set_60hz(0);
                        fprintf(stderr, "[boot] PAL console: 50/60-Hz choice (5060HZ) before the title\n");
                        break;
                    }
            }
        }

        /* (1695) A level started directly (--ahf-index) never runs
         * NEWGAME.ASB, so Jack had no pistol ammo item 79 -- and FUN_8c102ef8
         * refuses a reload when magazine == reserve, i.e. exactly when the
         * pistol was EMPTY (0 == 0).  The same grants as NEWGAME.ASB
         * (instr 23..47, also 0x8c072f44): 2, 79 x 1000, 90, Angela's 12.
         * HH_START_KIT=0 = empty pockets as before. */
        if (g_config.starting_scene == 1 && g_current_ahf < g_ahf_count &&
            strcasecmp(g_ahf_list[g_current_ahf], "MAINMENU.AHF") != 0 &&
            strcasecmp(g_ahf_list[g_current_ahf], "5060HZ.AHF") != 0 && inventory_slot_count() == 0) {
            const char *sk = getenv("HH_START_KIT");
            if (!(sk && sk[0] == '0')) {
                /* (1795) as NEWGAME.ASB does: each character's own bank */
                inventory_set_character(0); inventory_add(2, 1); inventory_add(79, 1000); inventory_add(90, 1);
                inventory_set_character(1); inventory_add(12, 1); inventory_add(90, 1);
                inventory_set_character(asb_get_active_character());
                fprintf(stderr, "[boot] direct level start: NEWGAME.ASB's equipment granted (pistol, ammo, shades, Wp_Gun)\n");
            }
        }

        object_system_init();
        scene_manager_init();
        scene_register(SCENE_BROWSER, &(SceneDescriptor){
            .name = "browser",
            .init = browser_scene_init,
            .update = browser_scene_update,
            .render = browser_scene_render,
            .shutdown = browser_scene_shutdown,
        });
        scene_register(SCENE_LEVEL, &(SceneDescriptor){
            .name = "level",
            .init = level_scene_init,
            .update = level_scene_update,
            .render = level_scene_render,
            .shutdown = level_scene_shutdown,
        });
        scene_set(g_config.starting_scene == 0 ? SCENE_BROWSER : SCENE_LEVEL);
        g_scene_inited = 1;
        g_running = 1;

    }

    if (!g_running) return 0;

    scene_update(kmyGetDeltaTime());
    scene_render();

    kmRender(0);

    // Signal FUN_8c11eca4 loop to exit on quit request
    if (g_input.quit_requested)
        g_scene.flags[0xcf] = 0;

    g_state.frame_count++;
    return 1;
}

int game_main_loop(void)
{
    // First call: bootstrap scene context, then hand off to FUN_8c11eca4
    // which drives the main render loop on the Dreamcast's original model.
    static int entered_primary = 0;
    if (!entered_primary) {
        entered_primary = 1;
        // Init scene system first so g_scene context is valid
        game_main_loop_tick();
        // FUN_8c11eca4 enters its own do-while loop calling
        // game_main_loop() per frame (second+ calls → game_main_loop_tick).
        FUN_8c11eca4(g_scene.flags, NULL);
        return 0;
    }
    return game_main_loop_tick();
}

int game_get_current_ahf(void)
{
    return g_current_ahf;
}

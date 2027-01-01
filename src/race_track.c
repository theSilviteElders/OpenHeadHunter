/* race_track.c -- checkpoints, start and finish of the bike licences (694).
 * The ROM sources are listed in race_track.h. */
#include "race_track.h"
#include "race_gate.h"
#include "bike.h"
#include "object.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "ahf_manager.h"
#include "act_loader.h"
#include "asw_loader.h"
#include "hud_radar.h"
#include "hud_sprite.h"
#include "pause_menu.h"
#include "ui_text.h"
#include "kamui2.h"
#include <GL/gl.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"

/* FUN_8c0afc80, the five definitions.  x/z are the 16-bit immediates
 * (sign-extended by mov.w), y is always 400 (FUN_8c0afc4c's constant). */
#define P(x, z) { (float)(x), 400.0f, (float)(z) }
static const RaceTrackDef k_defs[RACE_TRACK_RACES] = {
    { 4, { P(-18320, -36150), P(-3200, -35500), P(900, -26000), P(-12730, -14630) },
      P(-35660, -36000), P(-25730, -8960), 4.7123890f, 4.7123890f },
    { 8, { P(6915, -64430), P(13125, -55000), P(24250, -52390), P(27480, -23465),
           P(5400, -10780), P(-10700, 24316), P(-44150, 3165), P(-49000, -34915) },
      P(10240, -96970), P(20900, -34950), 3.1415927f, 4.7123890f },
    { 7, { P(9750, 10750), P(3900, 1140), P(-7670, -7530), P(-20450, -1430),
           P(-26120, 6700), P(-41820, 18300), P(-11270, 24220) },
      P(22000, 12120), P(21760, 15040), 1.5707964f, 3.1415927f },
    { 8, { P(-29425, -36115), P(-18440, -36030), P(-18950, -21245), P(-29595, 21415),
           P(-29680, -9160), P(-20000, -8400), P(-20980, 8580), P(-29760, 5200) },
      P(1660, -7000), P(-53760, -13900), 1.5707964f, 3.1415927f },
    { 6, { P(-49700, -34000), P(-52140, 1590), P(-1445, 9245), P(7440, -18630),
           P(28270, -49720), P(10500, -94300) },
      P(32250, -34865), P(-25335, -79900), 1.5707964f, 3.1415927f },
};
#undef P

#define CP_BOX      250.0f     /* 0x8c0af6c0 */
#define FINISH_BOX  500.0f     /* 0x8c0af60c */
#define MARKER_LIFT  50.0f     /* DAT_8c0b0910 */
#define FINISH_IDX   0xf

static struct {
    int race;                            /* DAT_8c151b44 */
    GameObject *marker[RACE_TRACK_MAX_CP];   /* 0x8c25b0dc[16] */
    GameObject *start, *finish;          /* DAT_8c25b11c / DAT_8c25b120 */
    int hit_ms[RACE_TRACK_MAX_CP];       /* slot +0x2c.. : 0 = unhit */
    int finish_ms;                       /* slot +0x2c + 0xf*4 */
    int hits;                            /* slot +0x1e */
    int missed_said;
    int blip[RACE_TRACK_MAX_CP + 1];     /* radar blip index per point, finish last; -1 = none */
    int icon_on, icon_off;               /* DAT_8c151b78 / DAT_8c151b7c */
    HudSprite sp_on, sp_off;
    int sp_state;                        /* 0 not loaded, 1 loaded, -1 failed */
    GameObject *arrow;                   /* (1318) DAT_8c151b84 */
    int settle;                          /* (2039) frames until the markers are static again */
} g = { -1, {0}, NULL, NULL, {0}, 0, 0, 0, {0}, 0, 0, {0}, {0}, 0, NULL };

__attribute__((weak)) const char *asb_named_res_model_path(int handle) { (void)handle; return NULL; }
__attribute__((weak)) int asb_named_res_swap_in(int handle) { (void)handle; return 0; }

const RaceTrackDef *race_track_def(int race)
{
    return (race >= 0 && race < RACE_TRACK_RACES) ? &k_defs[race] : NULL;
}

int race_track_race(void)     { return g.race; }
int race_track_hits(void)     { return g.hits; }
int race_track_finished(void) { return g.finish_ms != 0; }

static void set_visible(GameObject *o, int on)
{
    if (!o) return;
    if (on) o->flags |= OBJ_FLAG_VISIBLE; else o->flags &= ~OBJ_FLAG_VISIBLE;
}

/* FUN_8c09934a(type) for a marker: the model from the type's archive. */
static GameObject *spawn_type(int type, const char *what)
{
    const char *path = asb_named_res_model_path(type);
    if (!path) { fprintf(stderr, "[race] %s: type %d has no model\n", what, type); return NULL; }
    int swapped = asb_named_res_swap_in(type);
    GameObject *o = objman_create_from_aob(objman_get_global(), path, 0.0f, 0.0f, 0.0f, 1.0f);
    if (swapped) game_ahf_swap_restore();
    if (!o) { fprintf(stderr, "[race] %s: '%s' did not load\n", what, path); return NULL; }
    o->anim_playing = 0;
    o->flags |= OBJ_FLAG_STATIC;       /* scenery: no ground snap, no "watching you" turn */
    set_visible(o, 0);
    return o;
}

void race_track_spawn_markers(int cp_type, int start_type, int finish_type)
{
    for (int i = 0; i < RACE_TRACK_MAX_CP; i++)
        if (!g.marker[i]) g.marker[i] = spawn_type(cp_type, "checkpoint");
    if (!g.start)  g.start  = spawn_type(start_type,  "start banner");
    if (!g.finish) g.finish = spawn_type(finish_type, "finish banner");
    int n = 0;
    for (int i = 0; i < RACE_TRACK_MAX_CP; i++) n += g.marker[i] != NULL;
    fprintf(stderr, "[race] markers: %d checkpoint objects, start %s, finish %s (hidden)\n",
            n, g.start ? "yes" : "no", g.finish ? "yes" : "no");
}

/* FUN_8c077d9c: the ground under a point, from the level's GBSP ground
 * list (asw_ground_probe, (695)); then the .ACT surface straight below,
 * then the nearest walkable .ACT polygon.  The point's own y when there
 * is none of these.  The race world needs the first: its .ACT covers the
 * spawn area only, the road is GBSP ground. */
static float ground_under(const float p[3])
{
    float y = p[1];
    if (asw_ground_probe(p[0], p[1], p[2], &y, NULL)) return y;
    float a[3] = { p[0], p[1], p[2] }, b[3] = { p[0], p[1] - 6000.0f, p[2] };
    ActHit hit;
    if (asb_collision_query_segment(a, b, &hit)) return hit.point[1];
    asb_ground_height(p[0], p[2], &y);
    return y;
}

static void settle_markers(void)
{
    if (g.settle <= 0 || --g.settle) return;
    for (int i = 0; i < RACE_TRACK_MAX_CP; i++) if (g.marker[i]) g.marker[i]->flags |= OBJ_FLAG_STATIC;
    if (g.start)  g.start->flags  |= OBJ_FLAG_STATIC;
    if (g.finish) g.finish->flags |= OBJ_FLAG_STATIC;
}

static void place(GameObject *o, const float p[3], float heading)
{
    float y = ground_under(p);
    int ground = (y != p[1]);
    if (ground) y += MARKER_LIFT;                              /* FUN_8c077d9c + 50 */
    if (getenv("HH_RACE_TEST"))
        fprintf(stderr, "[race]   marker at (%.0f, %.0f, %.0f)%s\n", p[0], y, p[2], ground ? "" : " (no ground)");
    if (!o) return;
    obj_set_pos(o, p[0], y, p[2]);
    obj_set_rot(o, 0.0f, heading, 0.0f);
    set_visible(o, 1);
    /* (2039) a static object keeps the nodes it was created with -- at the
     * origin: neither the start grid nor a checkpoint was ever seen.  Two
     * ticks as a moving one put them here (settle_markers). */
    if (!race_start_old()) { o->flags &= ~OBJ_FLAG_STATIC; g.settle = 3; }
}

int race_track_setup(int race)
{
    const RaceTrackDef *d = race_track_def(race);
    if (!d) { fprintf(stderr, "[race] Race Setup... called with unknown %d\n", race); return 0; }
    g.race = race;
    race_track_clear_hits();
    for (int i = 0; i < RACE_TRACK_MAX_CP; i++) set_visible(g.marker[i], 0);
    hud_radar_blips_reset();                                    /* FUN_8c0b1424 */
    for (int i = 0; i <= RACE_TRACK_MAX_CP; i++) g.blip[i] = -1;
    for (int i = 0; i < d->count; i++) {
        place(g.marker[i], d->cp[i], 0.0f);
        g.blip[i] = hud_radar_blip_add_point(d->cp[i][0], d->cp[i][2], (int)0xe0e02020, 1);   /* FUN_8c0b12e8 */
    }
    /* (2077) 0x8c0b0936..0x8c0b094c and 0x8c0b0970..0x8c0b0986: both banners
     * stand with rotation (0, 0, 0); def+0xd8 turns only the racer.  The walls
     * of the box are one-sided, facing walls the same way round, so which of
     * them are seen depends on the course: C-1 starts behind a green wall,
     * AAA-1 does not.  HH_RACE_BANNER_TURN=1 = alt. */
    const char *bt = getenv("HH_RACE_BANNER_TURN");
    int turn = bt && bt[0] == '1';
    place(g.start,  d->start,  turn ? d->start_heading  : 0.0f);
    place(g.finish, d->finish, turn ? d->finish_heading : 0.0f);
    g.blip[RACE_TRACK_MAX_CP] = hud_radar_blip_add_point(d->finish[0], d->finish[2], (int)0xe020e020, 1);
    fprintf(stderr, "[race] setup race %d: %d checkpoints, start (%.0f, %.0f) finish (%.0f, %.0f)\n",
            race, d->count, d->start[0], d->start[2], d->finish[0], d->finish[2]);
    return 1;
}

/* (1363) FUN_8c0b0d28, the racer onto the grid -- from FUN_8c0afa84 when
 * the tracker's +0x14 deadline passes, which FUN_8c0b06e0 (the clock arm,
 * API[490]) sets to "now": the very next tick.  Raw:
 *   p   = start point (def+0xcc; its y = ground + 50, FUN_8c0b07b8)
 *   off = (n + 1) * 1000 / 5 - 500,  n = DAT_8c25b124 = 0 -> -300
 *   p.x += off * cos(-h) (FUN_8c1243b8 -> 0x8c2e1574),
 *   p.z += off * sin(-h) (FUN_8c1246f8 -> 0x8c2e157c),  h = def+0xd8
 *   (2077) CORRECTED: this read sin/cos, because in C1 (h = 3pi/2) the
 *   live offset lies in x.  The ROM's library is the reason: run as machine
 *   code, cosf(+-3pi/2) is 1 and sinf 0, for that one float only (both are
 *   exact within 1e-3 on 400001 other angles in -20..20).  So C1 stands
 *   300 behind the banner and the others 300 to its side.
 *   vehicle (0x8c2e1570+8) and camera (0x8c148cf8) to p, vehicle course h
 * Live 2026-11-21 (C1): the bike stood at (-35960, 47 -> 0, -36000), the
 * banner at (-35660, -36000) -- exactly -300.  The port left it at the
 * scene registry's shared anchor (18656, -353, -44795).
 * HH_RACE_PLACE_OLD=1 = alt (stays at the anchor). */
void race_track_place_racer(int n)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_RACE_PLACE_OLD"); old = (e && e[0] == '1'); }
    const RaceTrackDef *d = race_track_def(g.race);
    if (old || !d) return;
    int slot = asb_get_player_slot();
    GameObject *racer = slot >= 0 ? objman_get(objman_get_global(), slot) : NULL;
    if (!racer) return;
    float p[3] = { d->start[0], d->start[1], d->start[2] };
    float y = ground_under(p);
    p[1] = (y != d->start[1]) ? y + MARKER_LIFT : d->start[1];
    float off = (float)(n + 1) * 1000.0f / 5.0f - 500.0f;
    float h = d->start_heading;
    static int plold = -1;                                   /* (2077) HH_RACE_PLACE_SIN=1 = alt */
    if (plold < 0) { const char *e = getenv("HH_RACE_PLACE_SIN"); plold = e && e[0] == '1'; }
    int quirk = h == 4.7123890f;
    float dx = off * (plold ? sinf(-h) : quirk ? 1.0f : cosf(-h));
    float dz = off * (plold ? cosf(-h) : quirk ? 0.0f : sinf(-h));
    p[0] += dx; p[2] += dz;
    {   /* HH_RACE_NUDGE="dx:dz": probe, the racer that much off his place */
        const char *e = getenv("HH_RACE_NUDGE"); float nx = 0.0f, nz = 0.0f;
        if (e && sscanf(e, "%f:%f", &nx, &nz) == 2) { p[0] += nx; p[2] += nz; }
    }
    obj_set_pos(racer, p[0], p[1], p[2]);
    float yaw = plold ? obj_yaw_for_direction(-dx, -dz) : h;  /* 0x8c2e1680 = def+0xd8 */
    bike_set_orientation(0.0f, yaw, 0.0f);
    bike_set_speed(0.0f);
    bike_cam_race_start();                                   /* (2020) 0x8c0b0f08 */
    fprintf(stderr, "[race] Startplatz (FUN_8c0b0d28): (%.0f, %.0f, %.0f), Abstand %.0f, Richtung %.3f rad -> Kurs %.3f\n",
            p[0], p[1], p[2], off, h, yaw);
}

void race_track_clear_hits(void)
{
    memset(g.hit_ms, 0, sizeof g.hit_ms);
    g.finish_ms = 0; g.hits = 0; g.missed_said = 0;
}

void race_track_reset(void)
{
    /* The objects belong to the level and go with it (objman_clear). */
    if (g.sp_state == 1) { hud_sprite_free(&g.sp_on); hud_sprite_free(&g.sp_off); }
    memset(&g, 0, sizeof g);
    g.race = -1;
    for (int i = 0; i <= RACE_TRACK_MAX_CP; i++) g.blip[i] = -1;
}

void race_track_set_icons(int on_type, int off_type)
{
    if (g.sp_state == 1) { hud_sprite_free(&g.sp_on); hud_sprite_free(&g.sp_off); }
    g.icon_on = on_type; g.icon_off = off_type; g.sp_state = 0;
}

static int load_icon(HudSprite *sp, int type)
{
    const char *path = asb_named_res_model_path(type);
    if (!path) return 0;
    const char *bn = strrchr(path, '\\'); bn = bn ? bn + 1 : path;
    char base[64]; snprintf(base, sizeof base, "%s", bn);
    char *dot = strrchr(base, '.'); if (dot) *dot = 0;
    int swapped = asb_named_res_swap_in(type);
    int ok = hud_sprite_load(sp, base);
    if (swapped) game_ahf_swap_restore();
    if (!ok) fprintf(stderr, "[race] icon '%s' NOT FOUND\n", path);
    return ok;
}

void race_track_draw_strip(void)
{
    const RaceTrackDef *d = race_track_def(g.race);
    if (!d) return;
    if (g.sp_state == 0) {
        g.sp_state = (g.icon_on && g.icon_off && load_icon(&g.sp_on, g.icon_on) && load_icon(&g.sp_off, g.icon_off)) ? 1 : -1;
        if (g.sp_state == 1)
            fprintf(stderr, "[race] CHECKPOINTS icons loaded (%.0fx%.0f), Textur an/aus %u/%u\n",
                    g.sp_on.hw * 2, g.sp_on.hh * 2,
                    (unsigned)g.sp_on.tex, (unsigned)g.sp_off.tex);
        if (g.sp_state == 1)
            fprintf(stderr, "[race] CHECKPOINTS: additiv %d/%d, Filter %d/%d (0 = Punkt)\n",
                    g.sp_on.additive, g.sp_off.additive, g.sp_on.filter, g.sp_off.filter);
    }
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float px, py, sc;
    pause_menu_place_text(vw, vh, 40.0f, 120.0f, PM_ALIGN_L, 0.0f, &px, &py, &sc);
    ui_text_draw_scaled("font_estilesmall", px, py, sc, 0xffffffffu, "CHECKPOINTS");
    if (g.sp_state != 1) return;
    float sx, sy, hox, hoy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (int i = 0; i < d->count; i++) {
        /* FUN_8c0c57ec's position is centre-relative, y DOWN (0x8c0c58a6:
         * the model's own y is negated, the position's is added). */
        float x = (float)((i & 7) * 20 - 272), y = (float)((i >> 3) * 20 - 98);
        hud_sprite_draw(g.hit_ms[i] ? &g.sp_on : &g.sp_off, hox + (320.0f + x) * sx, hoy + (240.0f + y) * sy, sy, 0xffffffffu);
    }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* FUN_8c0af4c0: 0xf inside the finish box, else the nearest unhit
 * checkpoint if inside its box, else -1. */
static int crossing(const RaceTrackDef *d, const float pos[3])
{
    if (fabsf(pos[0] - d->finish[0]) < FINISH_BOX && fabsf(pos[2] - d->finish[2]) < FINISH_BOX)
        return FINISH_IDX;
    int best = -1; float best_d2 = 1e12f;
    for (int i = 0; i < d->count; i++) {
        if (g.hit_ms[i]) continue;
        float dx = pos[0] - d->cp[i][0], dy = pos[1] - d->cp[i][1], dz = pos[2] - d->cp[i][2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best_d2) { best_d2 = d2; best = i; }
    }
    if (best < 0) return -1;
    if (fabsf(pos[0] - d->cp[best][0]) < CP_BOX && fabsf(pos[2] - d->cp[best][2]) < CP_BOX)
        return best;
    return -1;
}

/* HH_RACE_TEST=1: the racer set into each checkpoint box in turn, then
 * the finish -- one every 45 ticks.  =2: once, 400 units short of the

 * first checkpoint, 1200 units short of it, facing it (a look at the marker). */
static void test_drive(GameObject *racer, const RaceTrackDef *d)
{
    static int test = -1, ticks = 0;
    if (test < 0) { const char *e = getenv("HH_RACE_TEST"); test = e ? atoi(e) : 0; }
    if (!test || !racer) return;
    if (++ticks % 45) return;
    if (test == 2 && ticks > 45) return;
    int next = -1;
    for (int i = 0; i < d->count; i++) if (!g.hit_ms[i]) { next = i; break; }
    const float *p = next >= 0 ? d->cp[next] : d->finish;
    if (next < 0 && g.finish_ms) return;
    float px = p[0] - (test == 2 ? 1200.0f : 0.0f), pz = p[2];
    float q[3] = { px, 400.0f, pz };
    float y = ground_under(q);
    obj_set_pos(racer, px, y + 5.0f, pz);
    if (test == 2) racer->rot[1] = obj_yaw_for_direction(1.0f, 0.0f);
    racer->phys_last_safe_valid = 0;
    fprintf(stderr, "[race] test: racer to %s (%.0f, %.0f, %.0f)\n", next >= 0 ? "checkpoint" : "finish", p[0], y, p[2]);
}

int race_track_next_target(float out[3])
{
    const RaceTrackDef *d = race_track_def(g.race);
    if (!d || g.finish_ms) return 0;
    const float *p = d->finish;
    for (int i = 0; i < d->count; i++) if (!g.hit_ms[i]) { p = d->cp[i]; break; }
    out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
    return 1;
}

void race_track_tick(int clock_ms)
{
    const RaceTrackDef *d = race_track_def(g.race);
    if (!d || g.finish_ms) return;
    int slot = asb_get_player_slot();
    GameObject *racer = slot >= 0 ? objman_get(objman_get_global(), slot) : NULL;
    if (!racer) return;
    test_drive(racer, d);

    int idx = crossing(d, racer->pos);                       /* FUN_8c0af6dc */
    if (idx < 0) return;
    if (idx == FINISH_IDX) {
        for (int i = 0; i < d->count; i++)
            if (!g.hit_ms[i]) {
                if (!g.missed_said) { g.missed_said = 1;
                    fprintf(stderr, "[race] finish crossed with checkpoint %d unhit -> event 5 (-1)\n", i); }
                asb_event_to_level_script(5, 0xffffffffu, 0);
                return;
            }
        g.finish_ms = clock_ms ? clock_ms : 1;
        g.hits++;
        fprintf(stderr, "[race] FINISH at %d.%03d s -> event 5 (0xf)\n", clock_ms / 1000, clock_ms % 1000);
        asb_event_to_level_script(5, FINISH_IDX, 0);
        return;
    }
    if (g.hit_ms[idx]) return;
    g.hit_ms[idx] = clock_ms ? clock_ms : 1;
    g.hits++;
    set_visible(g.marker[idx], 0);
    hud_radar_blip_set_active(g.blip[idx], 0);                /* FUN_8c0b1208(idx)+0x1c = 0 */
    int h = -1;
    if (g.marker[idx]) {
        ObjectManager *m = objman_get_global();
        for (int i = 0; i < m->count; i++) if (m->slots[i] == g.marker[idx]) { h = i; break; }
    }
    fprintf(stderr, "[race] checkpoint %d at %d.%03d s (%d of %d) -> event 5\n",
            idx, clock_ms / 1000, clock_ms % 1000, g.hits, d->count);
    asb_event_to_level_script(5, (uint32_t)idx, (uint32_t)h);
}

/* (1318) The direction arrow of the licence race.  API[488]'s third value
 * (the scripts pass checkpoint_on, checkpoint_off, ARROW, 0) is an object
 * type: FUN_8c0b09e0 builds it (FUN_8c09934a, DAT_8c151b84) and lights it
 * with "Sunlight" (FUN_8c0c69dc, not ported).  FUN_8c0b02bc, every frame
 * from FUN_8c04dc12, while the tracker state (DAT_8c151b34+0x28) is 1 or 3
 * (3 = the race runs, FUN_8c0afa84), raw 0x8c0b0396..0x8c0b054a:
 *   P = eye (camera+0x9c) + 100 * up (row 1, FUN_8c09ae56, FUN_8c0114e0
 *       to length 100) + 300 * forward (row 2, FUN_8c09ae84, length 1)
 *   target = the racer's +0x24 -- the NEAREST unhit checkpoint, written
 *       by FUN_8c0af4c0 every tick, 0xf = the finish (race+0xdc)
 *   d = target - P, d.y = 0, unit; a = acos(d.z), -a when d.x < 0, + pi
 *   FUN_8c01143a(pi/2, a, 0) on the arrow's matrix, FUN_8c011130 = P,
 *   FUN_8c0c3c04 draws it (render list mode 0xe0000000 around the HUD).
 * a = atan2(d.x, d.z) + pi is numerically the port's
 * obj_yaw_for_direction (1213).  HH_RACE_ARROW=0 = none (the old port). */
static int arrow_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_RACE_ARROW"); on = !(e && e[0] == '0'); }
    return on;
}

void race_track_set_arrow(int type)
{
    if (!arrow_on() || g.arrow || type <= 0) return;
    g.arrow = spawn_type(type, "arrow");
    /* it moves every frame: without the per-frame node update of a dynamic
     * object its geometry would stay where it was created */
    if (g.arrow) g.arrow->flags &= ~OBJ_FLAG_STATIC;
    if (g.arrow) g.arrow->depth_always = 1;              /* ISP word 0xe0000000 around FUN_8c0c3c04 */
    if (g.arrow) fprintf(stderr, "[race] arrow: type %d -> '%s'\n", type, g.arrow->name);
}

void race_track_arrow_tick(const float eye[3], const float fwd[3], const float up[3], int running)
{
    settle_markers();
    if (!g.arrow) return;
    const RaceTrackDef *d = race_track_def(g.race);
    if (!running || !d || g.finish_ms) { set_visible(g.arrow, 0); return; }
    float P[3];
    static float upk = 0.0f;
    if (upk == 0.0f) { const char *e = getenv("HH_RACE_ARROW_UP"); upk = e ? (float)atof(e) : 100.0f; }
    for (int k = 0; k < 3; k++) P[k] = eye[k] + upk * up[k] + 300.0f * fwd[k];
    const float *t = d->finish;                              /* 0xf */
    int slot = asb_get_player_slot();
    GameObject *racer = slot >= 0 ? objman_get(objman_get_global(), slot) : NULL;
    const float *rp = racer ? racer->pos : P;
    float best = 1e30f;
    for (int i = 0; i < d->count; i++) {                     /* FUN_8c0af4c0: the nearest unhit, from the racer */
        if (g.hit_ms[i]) continue;
        float ex = rp[0] - d->cp[i][0], ey = rp[1] - d->cp[i][1], ez = rp[2] - d->cp[i][2];
        float d2 = ex * ex + ey * ey + ez * ez;
        if (d2 < best) { best = d2; t = d->cp[i]; }
    }
    /* (2077) the racer's +0x24 is only searched while the race runs (state 3,
     * 0x8c0afbe6); on the grid it is still 0, the first checkpoint */
    if (d->count > 0 && race_clock_held() && !getenv("HH_RACE_PLACE_SIN")) t = d->cp[0];
    float dx = t[0] - P[0], dz = t[2] - P[2];
    if (dx * dx + dz * dz < 1e-6f) return;
    /* (2039) the nodes of this picture are built already: with obj_set_pos the
     * arrow trailed the camera and climbed out of the picture with the speed */
    if (race_start_old()) obj_set_pos(g.arrow, P[0], P[1], P[2]);
    else                  obj_move_late(g.arrow, P[0], P[1], P[2]);
    obj_set_rot(g.arrow, 1.5707964f, obj_yaw_for_direction(dx, dz), 0.0f);
    set_visible(g.arrow, 1);
    static int tr = -1, n = 0;
    if (tr < 0) tr = getenv("HH_RACE_ARROW_TRACE") ? 1 : 0;
    if (tr && (n++ % 60) == 0)
        fprintf(stderr, "[race] Pfeil bei (%.0f, %.0f, %.0f) auf (%.0f, %.0f), Kurs %.2f\n", P[0], P[1], P[2], t[0], t[2],
                (double)obj_yaw_for_direction(dx, dz));
}

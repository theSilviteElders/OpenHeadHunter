/* hero_stairs.c -- see hero_stairs.h; the numbers are todo.md (1067)'s. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "hero_stairs.h"
#include "object.h"
#include "asw_loader.h"
#include "aoa_loader.h"

static float g_steep;   /* ctx+0xdc */
static float g_dir;     /* ctx+0xd8 */

void hero_stairs_reset(void) { g_steep = 0.0f; g_dir = 0.0f; }

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_STAIRS"); on = !(e && e[0] == '0'); }
    return on;
}

/* the two values for any figure: the hero's ctx+0xdc / +0xd8 and, with the
 * same constants, an enemy's ai+0x94 / +0x90 (0x8c0fd386..0x8c0fd5da) */
static int slope_follow(const struct GameObject *o, float k, float *steep, float *dir, float n[3])
{
    float gy, g_steep = *steep, g_dir = *dir;
    n[0] = 0.0f; n[1] = 1.0f; n[2] = 0.0f;
    int surf = -1;
    float t_steep = 0.0f, t_dir = 0.0f;
    if (asw_ground_probe_normal(o->pos[0], o->pos[1], o->pos[2], &gy, &surf, n)) {
        /* 0x8c10a36e..0x8c10a3d8: acos(n.y), at most 30 degrees, over 30 */
        float ny = n[1] > 1.0f ? 1.0f : n[1];
        float a = acosf(ny);
        if (a > 0.5235988f) a = 0.5235988f;
        t_steep = a / 0.5235988f;
        /* 0x8c10a478..0x8c10a532: the horizontal normal against his facing */
        float hl = sqrtf(n[0] * n[0] + n[2] * n[2]);
        if (hl >= 0.01f) {
            float fx = -sinf(o->rot[1]), fz = -cosf(o->rot[1]);   /* he faces -z at yaw 0 */
            float d = (n[0] * fx + n[2] * fz) / hl;
            if (d > 1.0f) d = 1.0f;
            if (d < -1.0f) d = -1.0f;
            t_dir = asinf(d) / 1.5707963f;
        }
    }
    /* 0x8c10a3e4..0x8c10a46c / 0x8c10a550..0x8c10a5e4: 0.3 towards a larger
     * target, 0.1 towards a smaller, G_8c147b44 = 1 per 30-Hz frame */
    g_steep += (t_steep > g_steep ? 0.3f : 0.1f) * k * (t_steep - g_steep);
    if (g_steep < 0.01f) g_steep = 0.0f;
    g_dir += (fabsf(t_dir) > fabsf(g_dir) ? 0.3f : 0.1f) * k * (t_dir - g_dir);
    if (fabsf(g_dir) < 0.01f) g_dir = 0.0f;
    *steep = g_steep; *dir = g_dir;
    return surf;
}
void stairs_slope_follow(const struct GameObject *o, float ticks, float *steep, float *dir)
{
    float n[3];
    if (o) slope_follow(o, ticks, steep, dir, n);
}

const char *hero_stairs_tick(const struct GameObject *o, float dt)
{
    if (!enabled() || !o) return NULL;
    float n[3];
    int surf = slope_follow(o, dt * 30.0f, &g_steep, &g_dir, n);

    static int tr = -1;
    if (tr < 0) tr = getenv("HH_HERO_STAIRS_TRACE") ? 1 : 0;
    if (tr) {
        static int n_tr = 0;
        if ((n_tr++ % 15) == 0)
            fprintf(stderr, "[stairs] (%.0f, %.0f, %.0f) Normale (%.2f, %.2f, %.2f) Steil %.2f Richtung %.2f GBSP-Grund %d _col %u Clip %s\n",
                    o->pos[0], o->pos[1], o->pos[2], n[0], n[1], n[2], g_steep, g_dir, surf, (unsigned)o->phys_ground_material,
                    (o->anim && o->anim_clip >= 0 && o->anim_clip < o->anim->clip_count)
                        ? o->anim->clips[o->anim_clip].name : "-");
    }
    /* 0x8c10d472: no stair clip on level ground; 0x8c10d616: ctx+0xd8 < 0
     * (rising ahead) = WALK_STAIRS_UP, else WALK_STAIRS_DOWN */
    if (g_steep == 0.0f) return NULL;
    return g_dir < 0.0f ? "WALK_STAIRS_UP" : "WALK_STAIRS_DOWN";
}

float hero_stairs_steep(void) { return g_steep; }
float hero_stairs_dir(void)   { return g_dir; }

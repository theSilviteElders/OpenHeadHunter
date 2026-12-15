/* loat_marker.c -- see loat_marker.h for the ground truth this reproduces. */

#include "loat_marker.h"
#include "agd_loader.h"
#include "object.h"
#include "asb_vm.h"
#include "camera.h"
#include "kamui2.h"
#include "hud_sprite.h"
#include "game_mode.h"
#include "hero_input.h"
#include "hero_crouch.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* FUN_8c082f60: the cull is on the SQUARED distance, so this is 500 units. */
#define LOAT_CULL_DIST_SQ   250000.0f
/* FUN_8c082ffc: how far the point is pulled toward the viewer before it is
 * projected, so the marker does not sink into the surface it sits on. */
#define LOAT_NUDGE_TOWARD_VIEW 10.0f
/* The DC's own screen space; the on-screen test at 0x8c082fba..0x8c082fd8 is
 * against these two literals and nothing else. */
#define DC_SCREEN_W  640.0f
#define DC_SCREEN_H  480.0f
/* Only used by the fallback bracket shape now that the real widget is
 * loaded -- see draw_marker_fallback(). */
#define LOAT_MARKER_WORLD_SIZE 15.0f

/* The blink oscillator, DC 0x8c14b728 / 0x8c14b72c. Its initial values are
 * whatever the .bss holds at boot, i.e. zero -- which the first frame's
 * `0.09 > phase` branch immediately turns into a rising step, so starting
 * both at zero here matches. */
static float g_phase = 0.0f;
static float g_step  = 0.0f;

static int   g_suppressed = 0;
static int   g_installed  = 0;
static int   g_drawn      = 0;

void loat_marker_set_suppressed(int on) { g_suppressed = on ? 1 : 0; }
int  loat_marker_drawn_count(void)      { return g_drawn; }

/* FUN_8c082ca0: 0.5 * (1 - cos(pi*x)). Drives both the alpha ramp and the
 * size wobble. */
static float ease_pulse(float x)
{
    return 0.5f * (1.0f - cosf((float)M_PI * x));
}

/* FUN_8c082cce: 1 - cos(pi/2 * x). Drives the fade-out divisor only. */
static float ease_fade(float x)
{
    return 1.0f - cosf((float)M_PI * 0.5f * x);
}

/* (1714) 0x8c083032: the gate word 0x8c2e1b10 is the hero context's +0xfc,
 * the aim factor (0x8c2e1a14 + 0xfc) -- the markers fade out while Jack has
 * his weapon up.  The flag existed here but nothing ever raised it.
 * HH_LOAT_AIM_OLD=1 = old: markers stay. */
static int aim_old(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_LOAT_AIM_OLD"); on = (e && e[0] == '1'); }
    return on;
}
static int markers_suppressed(void)
{
    return g_suppressed || (!aim_old() && hero_run_factor() > 0.0f);
}
int loat_marker_suppressed(void) { return markers_suppressed(); }

/* Where the marker distance is measured FROM. The DC reads the hero position
 * global 0x8c2e1a64 directly (copied at 0x8c082f0e). This port uses the
 * player object when one is spawned; the camera target is a port-only
 * fallback so the markers still work in the level viewer, where Jack is not
 * always placed. */
static int reference_point(float out[3])
{
    ObjectManager *mgr = objman_get_global();
    int ps = asb_get_player_slot();
    if (mgr && ps >= 0 && ps < mgr->count && mgr->slots[ps]) {
        const GameObject *p = mgr->slots[ps];
        out[0] = p->pos[0]; out[1] = p->pos[1]; out[2] = p->pos[2];
        if (!aim_old()) out[1] += hero_hip_height();     /* (1714) ctx+0x50 = the hip, see (1705) */
        return 1;
    }
    Camera *cam = camera_get_active();
    if (!cam) return 0;
    out[0] = cam->target[0]; out[1] = cam->target[1]; out[2] = cam->target[2];
    return 1;
}

/* World -> DC 640x480 screen space, plus the clip-space w the DC's `K/z`
 * perspective factor is derived from. Returns 0 for anything behind the eye,
 * which the DC gets for free from its own divide blowing the 640x480 test. */
static int project(const Camera *cam, const float p[3],
                   float *out_x, float *out_y, float *out_w)
{
    const float *v = cam->view;
    const float *m = cam->proj;

    /* GL column-major: column j starts at index 4*j. */
    float cx = v[0]*p[0] + v[4]*p[1] + v[8] *p[2] + v[12];
    float cy = v[1]*p[0] + v[5]*p[1] + v[9] *p[2] + v[13];
    float cz = v[2]*p[0] + v[6]*p[1] + v[10]*p[2] + v[14];

    float clip_x = m[0]*cx + m[4]*cy + m[8] *cz + m[12];
    float clip_y = m[1]*cx + m[5]*cy + m[9] *cz + m[13];
    float clip_w = m[3]*cx + m[7]*cy + m[11]*cz + m[15];

    if (clip_w <= 0.0001f) return 0;

    /* (1171) The world is left-handed and the drawn projection mirrors X
     * (661, kmySetContextProjection negates the X row) -- cam->proj itself
     * does not. Without this the markers landed mirrored about the screen
     * centre: Stern Mansion's marker on the mantel picture frame floated at
     * the opposite wall. HH_LOAT_MIRROR_OLD=1 = the old way. */
    {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_LOAT_MIRROR_OLD"); old = (e && e[0] == '1'); }
        if (!old && kmyWorldMirrored()) clip_x = -clip_x;
    }

    *out_x = (clip_x / clip_w * 0.5f + 0.5f) * DC_SCREEN_W;
    *out_y = (0.5f - clip_y / clip_w * 0.5f) * DC_SCREEN_H;
    *out_w = clip_w;
    return 1;
}

/* (1714) The marker is NOT an overlay on the DC: 0x8c082e0c puts the view
 * depth into pos[2], and FUN_8c0c57ec hands the TA 1 / pos[2] as the vertex
 * depth -- so walls hide it.  That is what the 10-unit nudge is for.
 * FUN_8c0c57ec does ask for depth compare ALWAYS (0x8c0c593e, 0xe0000000),
 * but FUN_8c04dc12 draws the marker in pass 0, before the switch to the HUD
 * pass, and that pass is AUTOSORT (docs/render_plan.md): the PVR ignores the
 * mode for translucent polygons there.  Seen in the original
 * (todos/sewer.webm): 0:31 an item on the floor shows only the top arrow,
 * 2:03 a wire fence cuts through the arrows.
 * window_depth(): a point's depth in whatever convention the scene used.
 * HH_LOAT_DEPTH_OLD=1 = old: markers shine through everything. */
static int depth_old(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_LOAT_DEPTH_OLD"); on = (e && e[0] == '1'); }
    return on;
}
static double window_depth(const Camera *cam, const float p[3], float w)
{
    const float *v = cam->view, *m = cam->proj;
    float cz = v[2]*p[0] + v[6]*p[1] + v[10]*p[2] + v[14];
    double d = (m[10]*cz + m[14]) / w;
    if (!kmyReversedZ()) d = d * 0.5 + 0.5;
    return d < 0.0 ? 0.0 : d > 1.0 ? 1.0 : d;
}

/* RESOLVED 2026-08-22 -- this is no longer a stand-in.
 *
 * The sprite `FUN_8c0c57ec` draws comes from `_DAT_8c2443f4`, and the writer
 * of that pointer is at 0x8c081a48, inside the indicator system's own init
 * `FUN_8c08188c`:
 *
 *     w = FUN_8c0a1914("Hud\\", "Interact");
 *     _DAT_8c2443f4 = FUN_8c09934a(0,0,0,0,0,0, w, 0,0, 0xffffffff, 0,...);
 *
 * i.e. the same 2D widget constructor the radar's six sprites go through, fed
 * the model `Hud\Interact` -- which ships as a real asset,
 * `HEADHUNTER/OBJECT/HUD/INTERACT.AOB`, a `2DOB` model with per-vertex ARGB
 * and no texture. So the marker is drawn from that model now, not from
 * brackets. `Hud\Use_bg` is built alongside it in the same loop and is the
 * indicator system's backing plate, not part of this marker.
 *
 * The name also settles what these points ARE: "Interact". A LOAT point is
 * the prompt that says a thing here can be used, which is exactly consistent
 * with API[269] switching it off once the item standing there is gone. */
static HudSprite g_sprite;
static int       g_sprite_tried = 0;

static void draw_marker_fallback(float x, float y, float r, float a)
{
    /* Only reached when the asset is missing: four corner brackets. */
    const float arm = r * 0.45f;
    glColor4f(1.0f, 1.0f, 1.0f, a);
    glBegin(GL_LINES);
        glVertex2f(x - r, y - r); glVertex2f(x - r + arm, y - r);
        glVertex2f(x - r, y - r); glVertex2f(x - r, y - r + arm);
        glVertex2f(x + r, y - r); glVertex2f(x + r - arm, y - r);
        glVertex2f(x + r, y - r); glVertex2f(x + r, y - r + arm);
        glVertex2f(x - r, y + r); glVertex2f(x - r + arm, y + r);
        glVertex2f(x - r, y + r); glVertex2f(x - r, y + r - arm);
        glVertex2f(x + r, y + r); glVertex2f(x + r - arm, y + r);
        glVertex2f(x + r, y + r); glVertex2f(x + r, y + r - arm);
    glEnd();
    float d = r * 0.12f;
    if (d < 1.0f) d = 1.0f;
    glBegin(GL_QUADS);
        glVertex2f(x - d, y - d); glVertex2f(x + d, y - d);
        glVertex2f(x + d, y + d); glVertex2f(x - d, y + d);
    glEnd();
}

/* HH_LOAT_TEST=<frame> prints, once, what every point resolved to. Values,
 * not a verdict -- a pass/fail line here would hide exactly the numbers that
 * say whether the cull, the projection or the fade is the thing misbehaving. */
static void loat_marker_selftest(int fired, float ref[3], int have_ref)
{
    static int off = 0, done = 0;
    static long want = -1;
    if (off || done) return;
    if (want < 0) {
        const char *e = getenv("HH_LOAT_TEST");
        if (!e || !e[0]) { off = 1; return; }
        want = strtol(e, NULL, 0);
        if (want <= 0) want = 120;
    }
    if ((long)kmyGetFrameCount() < want) return;
    done = 1;

    fprintf(stderr, "[loat-test] frame %lu: %d point(s), phase=%.3f step=%.3f "
                    "suppressed=%d drawn=%d ref=%s(%.1f %.1f %.1f)\n",
            (unsigned long)kmyGetFrameCount(), agd_loat_count(),
            g_phase, g_step, markers_suppressed(), fired,
            have_ref ? "yes" : "NONE", ref[0], ref[1], ref[2]);

    Camera *cam = camera_get_active();
    for (int i = 0; i < agd_loat_count(); i++) {
        const float *p = agd_loat_pos(i);
        if (!p) continue;
        float d2 = -1.0f, sx = 0.0f, sy = 0.0f, w = 0.0f;
        if (have_ref) {
            float dx = ref[0]-p[0], dy = ref[1]-p[1], dz = ref[2]-p[2];
            d2 = dx*dx + dy*dy + dz*dz;
        }
        int on = cam ? project(cam, p, &sx, &sy, &w) : 0;
        fprintf(stderr, "[loat-test]   %2d: enabled=%d pos=(%.1f %.1f %.1f) "
                        "dist2=%.0f (cull %.0f) runtime=%.3f screen=%s(%.1f %.1f) w=%.1f\n",
                i, agd_loat_enabled(i), p[0], p[1], p[2],
                d2, LOAT_CULL_DIST_SQ, agd_loat_runtime(i),
                on ? "" : "BEHIND", sx, sy, w);
    }
}

static void loat_marker_overlay(void)
{
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    /* (850) Der einzige Aufrufer von FUN_8c082e68 ist FUN_8c07c896, und den
     * ruft FUN_8c04dc12 (Modusflagge 0x1) nur, wenn
     * `FUN_8c073980() in {5, 14, 7} && _DAT_8c2e1a34 != 0` -- also zu Fuss,
     * Modus 14 oder 7, und mit Heldenobjekt (Kontext 0x8c2e1a14 + 0x20, das
     * prueft reference_point()). In Pause (2), Raetsel/Aufzug (9) und allen
     * anderen Modi steht die ganze Funktion -- Oszillator eingeschlossen
     * -- still; vorher lagen die Marker ueber dem Pausenmenue und dem
     * Stanzraetsel. */
    {
        int gm = game_mode_get();
        if (gm != 5 && gm != 14 && gm != 7) { g_drawn = 0; return; }
    }
    int n = agd_loat_count();
    g_drawn = 0;

    /* The oscillator runs whether or not anything draws -- it is a global on
     * the DC, advanced once at the top of FUN_8c082e68 before the loop. */
    float dtf = kmyGetDeltaTime() * 30.0f;   /* the DC ran this at 30 fps */
    g_phase += g_step * dtf;
    if (g_phase > 0.9f)       g_step = -0.1f;
    else if (0.09f > g_phase) g_step =  0.09f;

    float ref[3] = { 0.0f, 0.0f, 0.0f };
    int have_ref = reference_point(ref);
    Camera *cam = camera_get_active();

    if (n <= 0 || !have_ref || !cam) { loat_marker_selftest(0, ref, have_ref); return; }

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    float wave  = ease_pulse(g_phase);
    float alpha = (95.0f * wave + 160.0f) / 255.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    for (int i = 0; i < n; i++) {
        const float *p = agd_loat_pos(i);
        if (!p) continue;

        if (!agd_loat_enabled(i)) { agd_loat_set_runtime(i, 1.0f); continue; }

        float dx = ref[0]-p[0], dy = ref[1]-p[1], dz = ref[2]-p[2];
        if (dx*dx + dy*dy + dz*dz > LOAT_CULL_DIST_SQ) {
            agd_loat_set_runtime(i, 1.0f);
            continue;
        }

        /* Nudge toward the eye by exactly 10 units, as the DC does. */
        float ex = cam->pos[0]-p[0], ey = cam->pos[1]-p[1], ez = cam->pos[2]-p[2];
        float el = sqrtf(ex*ex + ey*ey + ez*ez);
        float wp[3] = { p[0], p[1], p[2] };
        if (el > 0.0001f) {
            float k = LOAT_NUDGE_TOWARD_VIEW / el;
            wp[0] += ex*k; wp[1] += ey*k; wp[2] += ez*k;
        }

        float sx, sy, w;
        if (!project(cam, wp, &sx, &sy, &w) ||
            sx < 0.0f || sx >= DC_SCREEN_W || sy < 0.0f || sy >= DC_SCREEN_H) {
            agd_loat_set_runtime(i, 1.0f);
            continue;
        }

        /* The suppression gate. Note the asymmetry: the suppressed branch
         * applies the fade divisor unconditionally and stops drawing at 1.0,
         * the other only applies it while runtime is still above 0. */
        float rt = agd_loat_runtime(i);
        int apply_fade;
        if (markers_suppressed()) {
            if (!(rt < 1.0f)) { agd_loat_set_runtime(i, 1.0f); continue; }
            rt += 0.05f * dtf;
            if (rt > 1.0f) rt = 1.0f;
            apply_fade = 1;
        } else {
            if (rt > 0.0f) {
                rt -= 0.05f * dtf;
                if (rt < 0.0f) rt = 0.0f;
            }
            apply_fade = (rt > 0.0f);
        }
        agd_loat_set_runtime(i, rt);

        /* Perspective size. The DC computes K/z once and reuses it for both
         * the screen mapping and the sprite scale; here the screen mapping is
         * the port camera's, so the scale is re-derived from the same clip w. */
        float ppu   = 0.5f * (float)vh * cam->proj[5] / w;
        float scale = (0.1f * wave + 0.7f) * ppu;
        if (apply_fade) scale /= (4.0f * ease_fade(rt) + 1.0f);

        float px = sx * (float)vw / DC_SCREEN_W;
        float py = sy * (float)vh / DC_SCREEN_H;
        if (!g_sprite_tried) {
            g_sprite_tried = 1;
            if (hud_sprite_load(&g_sprite, "INTERACT"))
                fprintf(stderr, "[loat] Hud\\Interact loaded: %d tri-verts, "
                                "half extents %.2f x %.2f, tex=%u\n",
                        g_sprite.count, g_sprite.hw, g_sprite.hh, g_sprite.tex);
            else
                fprintf(stderr, "[loat] Hud\\Interact not found; drawing the "
                                "fallback bracket marker\n");
        }
        unsigned int mod = ((unsigned int)(alpha * 255.0f) << 24) | 0x00FFFFFFu;
        /* The DC's factor scales the widget's own model units, so with the
         * real model in hand there is nothing left to invent -- the extent
         * constant survives only for the fallback shape below. */
        if (!depth_old()) {
            double d = window_depth(cam, wp, w);
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(kmyDepthFn(GL_LEQUAL));
            glDepthMask(GL_FALSE);
            glDepthRange(d, d);
        }
        if (!hud_sprite_draw(&g_sprite, px, py, scale, mod)) {
            float r = scale * LOAT_MARKER_WORLD_SIZE;
            if (r < 2.0f) r = 2.0f;
            draw_marker_fallback(px, py, r, alpha);
        }
        if (!depth_old()) {
            glDepthRange(0.0, 1.0);
            glDepthMask(GL_TRUE);
            glDisable(GL_DEPTH_TEST);
        }
        g_drawn++;
        {   /* HH_LOAT_TRACE=<frame>: every drawn marker of that frame */
            static long at = -2;
            if (at == -2) { const char *e = getenv("HH_LOAT_TRACE"); at = e ? atol(e) : -1; }
            if (at >= 0 && (long)kmyGetFrameCount() == at)
                fprintf(stderr, "[loat] Marke %d bei (%.0f,%.0f,%.0f) Abstand %.0f Bild (%.0f,%.0f) rt %.2f\n",
                        i, p[0], p[1], p[2], sqrtf(dx*dx + dy*dy + dz*dz), sx, sy, rt);
        }
    }

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    loat_marker_selftest(g_drawn, ref, have_ref);
}

void loat_marker_init(void)
{
    if (g_installed) return;
    /* (1714) the gate follows the aim factor; this forces it for a test */
    const char *e = getenv("HH_LOAT_SUPPRESS");
    if (e && e[0] && e[0] != '0') g_suppressed = 1;
    kmyAddOverlayHook(loat_marker_overlay);
    g_installed = 1;
}

void loat_marker_shutdown(void)
{
    hud_sprite_free(&g_sprite);
    g_sprite_tried = 0;
    /* kamui2 has no remove-hook call; the hook is harmless with an empty
     * table, which is what agd_loat_reset() leaves behind. */
    g_drawn = 0;
}

/* (1320) the same projection for the lock-on reticle: world -> DC 640x480
 * through the active camera; 0 behind the eye. */
int loat_project_dc(const float p[3], float *sx, float *sy)
{
    Camera *cam = camera_get_active();
    float w;
    return cam ? project(cam, p, sx, sy, &w) : 0;
}

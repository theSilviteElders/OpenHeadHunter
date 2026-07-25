/* hud_radar.c — see hud_radar.h. */

#include "hud_radar.h"
#include "ahf_manager.h"
#include "object.h"
#include "asb_vm.h"
#include "kamui2.h"
#include "pvr_texture.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* The six sprites FUN_8c0b2310 builds, in its own order. */
enum {
    SPR_JACK = 0,       /* the player blip                     */
    SPR_JAM,            /* jamming / interference overlay      */
    SPR_SCAN,           /* the sweep / background disc         */
    SPR_TEXT,           /* frame + labels                      */
    SPR_TARGET,         /* one per plotted contact             */
    SPR_LOCATION,       /* location marker                     */
    SPR_COUNT
};

static const char *SPRITE_NAMES[SPR_COUNT] = {
    "RADAR_JACK", "HUD_RADAR_JAM", "RADAR_SCAN",
    "HUD_RADAR_TEXT", "RADAR_TARGET", "RADAR_LOCATION"
};

static unsigned int g_tex[SPR_COUNT];
/* Sprites without an alpha channel are RGB555 art on a black field --
 * RADAR_SCAN's noise, RADAR_TARGET's glow and HUD_RADAR_TEXT's lettering
 * are all drawn that way -- so they need additive blending for the black
 * to read as transparent. RADAR_JACK is ARGB4444 and blends normally. */
static int          g_additive[SPR_COUNT];
static int          g_loaded  = 0;
static int          g_hooked  = 0;

/* API[421] parameters, in DC 640x480 screen space. Defaults match
 * ANGELA_F1.ASB's own call so the radar is sane even if a level never
 * sets them. */
static float g_x = 462.0f, g_y = 35.0f, g_w = 128.0f, g_h = 128.0f;
static float g_scale = 0.05f;

static unsigned int g_colors[5];
static int          g_mode  = 1;
static int          g_state = 0;

static float g_sweep = 0.0f;   /* radar_scan rotation, radians */

/* ------------------------------------------------------------------ */
/* Asset loading                                                       */
/* ------------------------------------------------------------------ */

/* HUD sprites are per-level: `<something>\TEXTURE\HUD\<NAME>.PVR` inside
 * the archive that is open. Match on the basename so the level prefix
 * does not matter. */
static unsigned int load_sprite(const char *basename, int *out_additive)
{
    char want[128];
    snprintf(want, sizeof(want), "%s.pvr", basename);
    int wlen = (int)strlen(want);

    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < wlen) continue;
        if (strcasecmp(p + plen - wlen, want) != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        const void *data = game_ahf_entry_data();
        int          len = game_ahf_entry_size();
        if (!data || len <= 0) continue;
        unsigned int t = pvr_upload_texture((const unsigned char *)data, len);
        if (t) {
            if (out_additive)
                *out_additive = !pvr_has_alpha((const unsigned char *)data, len);
            return t;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

static void unpack_color(unsigned int c, float rgba[4])
{
    rgba[0] = (float)((c >> 16) & 0xff) / 255.0f;
    rgba[1] = (float)((c >>  8) & 0xff) / 255.0f;
    rgba[2] = (float)( c        & 0xff) / 255.0f;
    rgba[3] = (float)((c >> 24) & 0xff) / 255.0f;
}

/* One textured quad, centred on (cx,cy), rotated by `rot` radians. */
static void quad(int spr, float cx, float cy, float half_w, float half_h,
                 float rot, const float rgba[4])
{
    unsigned int tex = g_tex[spr];
    if (!tex) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    glBlendFunc(GL_SRC_ALPHA, g_additive[spr] ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(rgba[0], rgba[1], rgba[2], rgba[3]);

    float c = cosf(rot), s = sinf(rot);
    const float ox[4] = { -half_w,  half_w, half_w, -half_w };
    const float oy[4] = { -half_h, -half_h, half_h,  half_h };
    /* U runs right-to-left: the shared PVR decoder applies the twiddle/
     * rotation 3D sampling expects, which leaves a 2D sprite mirrored
     * horizontally. src/font2d.c undoes this by flipping the decoded
     * pixels; doing it in the texture coordinates is equivalent and
     * avoids a second copy of every sprite. Confirmed visually --
     * HUD_RADAR_TEXT read as "REGNAD GNINRAW" before this. */
    const float u [4] = { 1.0f, 0.0f, 0.0f, 1.0f };
    const float v [4] = { 0.0f, 0.0f, 1.0f, 1.0f };

    glBegin(GL_QUADS);
    for (int i = 0; i < 4; i++) {
        glTexCoord2f(u[i], v[i]);
        glVertex2f(cx + ox[i] * c - oy[i] * s,
                   cy + ox[i] * s + oy[i] * c);
    }
    glEnd();
}

static void hud_radar_draw(void)
{
    if (!g_loaded || g_mode == 0) return;

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    GameObject *player = NULL;
    int ps = asb_get_player_slot();
    if (ps >= 0 && ps < mgr->count) player = mgr->slots[ps];
    if (!player) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    /* The script's rect is in the DC's 640x480 space; scale it to whatever
     * the window actually is rather than pinning it to 640x480. */
    float sx = (float)vw / 640.0f, sy = (float)vh / 480.0f;
    float rx = g_x * sx, ry = g_y * sy;
    float rw = g_w * sx, rh = g_h * sy;
    float cx = rx + rw * 0.5f, cy = ry + rh * 0.5f;
    float radius = (rw < rh ? rw : rh) * 0.5f;

    g_sweep += 0.03f;
    if (g_sweep > 6.2831853f) g_sweep -= 6.2831853f;

    /* Radar is heading-up: rotate the world into the player's frame. */
    float yaw = player->rot[1];
    float cy_ = cosf(-yaw), sy_ = sinf(-yaw);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    float col[4];

    /* Backing panel, then the scan grain, then contacts, then the player.
     *
     * Colour 0's DC default is 0x6030a030 -- alpha 0x60 over a dark green.
     * FUN_8c0b1434 (the radar's own per-level reset) hardcodes that plus
     * 0xc0ff9000 and 0xc0a0e8a0 for colours 1 and 2, which is what
     * establishes these as ARGB and the first as a translucent backdrop.
     * RADAR_SCAN is an RGB555 noise field with no alpha of its own, so
     * without a panel underneath it just brightens whatever the camera
     * happens to be looking at. */
    unpack_color(g_colors[0] ? g_colors[0] : 0x6030a030u, col);
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(col[0] * 0.25f, col[1] * 0.25f, col[2] * 0.25f,
              col[3] > 0.0f ? col[3] : 0.6f);
    glBegin(GL_QUADS);
        glVertex2f(rx,      ry);
        glVertex2f(rx + rw, ry);
        glVertex2f(rx + rw, ry + rh);
        glVertex2f(rx,      ry + rh);
    glEnd();
    glEnable(GL_TEXTURE_2D);

    col[3] = 0.35f;   /* the grain is texture, not signal -- keep it faint */
    quad(SPR_SCAN, cx, cy, radius, radius, g_sweep, col);

    unpack_color(g_colors[2] ? g_colors[2] : 0xffff4040u, col);
    if (col[3] <= 0.0f) col[3] = 1.0f;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = mgr->slots[i];
        if (!o || o == player) continue;
        if (o->flags & OBJ_FLAG_STATIC) continue;   /* scenery is not a contact */

        float dx = o->pos[0] - player->pos[0];
        float dz = o->pos[2] - player->pos[2];
        float mx = (dx * cy_ - dz * sy_) * g_scale * sx;
        float mz = (dx * sy_ + dz * cy_) * g_scale * sy;
        if (mx * mx + mz * mz > radius * radius) continue;   /* out of range */

        quad(SPR_TARGET, cx + mx, cy + mz, 5.0f * sx, 5.0f * sy, 0.0f, col);
    }

    unpack_color(g_colors[3] ? g_colors[3] : 0xff40ff40u, col);
    if (col[3] <= 0.0f) col[3] = 1.0f;
    quad(SPR_JACK, cx, cy, 8.0f * sx, 8.0f * sy, 0.0f, col);

    /* HUD_RADAR_TEXT is not a frame -- decoding it shows the words
     * "DANGER" and "WARNING" stacked, i.e. a state overlay. It and the
     * jam sprite are therefore drawn only when the script has set a
     * non-zero state, under the radar rather than across it. Which of the
     * two belongs to which state value is NOT ground-truthed; both are
     * shown together, which is honest about that gap and still surfaces
     * real shipped art the port has never displayed. */
    if (g_state) {
        unpack_color(g_colors[4] ? g_colors[4] : 0xffffffffu, col);
        if (col[3] <= 0.0f) col[3] = 1.0f;
        quad(SPR_TEXT, cx, ry + rh + radius * 0.45f, radius * 0.8f, radius * 0.4f, 0.0f, col);
        quad(SPR_JAM,  cx, cy, radius, radius, 0.0f, col);
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    glColor4f(1, 1, 1, 1);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_DEPTH_TEST);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void hud_radar_init(void)
{
    int found = 0;
    for (int i = 0; i < SPR_COUNT; i++) {
        if (g_tex[i]) { found++; continue; }
        g_tex[i] = load_sprite(SPRITE_NAMES[i], &g_additive[i]);
        if (g_tex[i]) found++;
    }
    g_loaded = (found > 0);

    if (!g_hooked) {
        kmyAddOverlayHook(hud_radar_draw);
        g_hooked = 1;
    }
    fprintf(stderr, "[radar] init_hud_radar: %d/%d sprites in '%s'\n",
            found, SPR_COUNT, game_ahf_get_name());
}

void hud_radar_shutdown(void)
{
    for (int i = 0; i < SPR_COUNT; i++) g_tex[i] = 0;
    g_loaded = 0;
}

void hud_radar_set_params(float x, float y, float w, float h, float scale)
{
    g_x = x; g_y = y;
    if (w > 0.0f) g_w = w;
    if (h > 0.0f) g_h = h;
    if (scale > 0.0f) g_scale = scale;
}

void hud_radar_set_colors(unsigned int c0, unsigned int c1, unsigned int c2,
                          unsigned int c3, unsigned int c4)
{
    g_colors[0] = c0; g_colors[1] = c1; g_colors[2] = c2;
    g_colors[3] = c3; g_colors[4] = c4;
}

void hud_radar_set_mode(int mode)   { g_mode  = mode;  }
void hud_radar_set_state(int state) { g_state = state; }
int  hud_radar_active(void)         { return g_loaded; }

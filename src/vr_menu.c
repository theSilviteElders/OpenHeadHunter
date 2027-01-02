/* vr_menu.c -- (676) Leila's VR menu, see vr_menu.h. */

#include "video_mode.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
#include "vr_menu.h"
#include "kamui2.h"
#include "sh4math.h"
#include "locale.h"
#include "ui_text.h"
#include "screen_fade.h"
#include "asb_level.h"
#include "licence.h"
#include "positional_audio.h"
#include "pause_menu.h"
#include "config.h"
#include "ahf_manager.h"
#include "list_widget.h"

enum {
    W_BG_LOGO = 0, W_BG_LINES, W_BG01, W_BG02, W_BG03, W_BG04, W_BG05, W_BG06,
    W_NOT_ACC, W_ACC, W_COMPL, W_RECORD, W_FRAME01, W_GLOW, W_AB_BUTTONS,
    W_ABUTTON, W_INFO_FRAME, W_INFO_LEVEL, W_COUNT
};

/* FUN_8c1190d8's list; z is this port's draw order at the title camera
 * (smaller = nearer), the DC draws them in this order on its 2D stack. */
static const struct { const char *dir, *name; float z; } k_w[W_COUNT] = {
    [W_BG_LOGO]    = { "VRMENU", "LEILA_BACK_BG_LOGO",              0.30f },
    [W_BG_LINES]   = { "VRMENU", "LEILA_BACK_BG_LINES",             0.29f },
    [W_BG01]       = { "VRMENU", "LEILA_BACK_BG01",                 0.28f },
    [W_BG02]       = { "VRMENU", "LEILA_BACK_BG02",                 0.27f },
    [W_BG03]       = { "VRMENU", "LEILA_BACK_BG03",                 0.26f },
    [W_BG04]       = { "VRMENU", "LEILA_BACK_BG04",                 0.25f },
    [W_BG05]       = { "VRMENU", "LEILA_BACK_BG05",                 0.24f },
    [W_BG06]       = { "VRMENU", "LEILA_BACK_BG06",                 0.23f },
    [W_NOT_ACC]    = { "VRMENU", "LEILA_LICENCE_NOT_ACCESSIBLE",   -0.02f },
    [W_ACC]        = { "VRMENU", "LEILA_LICENCE_ACCESSIBLE",       -0.02f },
    [W_COMPL]      = { "VRMENU", "LEILA_LICENCE_COMPLETED",        -0.02f },
    [W_RECORD]     = { "VRMENU", "LEILA_LICENCE_RECORD",           -0.02f },
    [W_FRAME01]    = { "VRMENU", "LEILA_LICENCE_FRAME01",           0.00f },
    [W_GLOW]       = { "VRMENU", "LEILA_LICENCE_GLOW",             -0.04f },
    [W_AB_BUTTONS] = { "VRMENU", "LEILA_LICENCE_AB_BUTTONS",       -0.05f },
    [W_ABUTTON]    = { "MENU",   "BGLAYER_5_ABUTTON",              -0.06f },
    [W_INFO_FRAME] = { "VRMENU", "LEILA_LICENCE_INFO_FRAME",       -0.01f },
    [W_INFO_LEVEL] = { "VRMENU", "LEILA_LICENCE_INFO_LEVEL",       -0.03f },
};

/* DAT_8c152684: the TARGET TIME per licence in seconds, drawn on the info
 * page (TAKE TEST hands it to FUN_8c093080, which is `rts` -- empty). */
static const int k_par[LICENCE_COUNT] = {
    32, 105, 45, 125, 80, 95, 55, 125, 110, 120, 90, 150, 155, 162, 90, 175
};

#define CAM_Z    -500.0f
#define FOCAL_PX  500.0f
#define MSG_FRAMES 0x14

static struct {
    int active;             /* DAT_8c152618 */
    int page;               /* DAT_8c15262c - 1: 0 = the grid, 1 = the info page + list */
    int sel;                /* DAT_8c152630, 0..15 */
    int glow;               /* _DAT_8c30ea00[5] +3 */
    int list_cur;
    int from_title;         /* DAT_8c152620 */
    int leaving;
    char msg[96];           /* 0x8c30f370 */
    int msg_frames;         /* _DAT_8c30f36c */
    float frame_acc;
    int repeat, accel;
    int pulse, pulse_step;  /* _DAT_8c30f3cc / _DAT_8c30f3d0: EXIT caption */
    int player_hidden;
    char caption[LICENCE_COUNT][64];    /* _DAT_8c30f3c4[]: LICENCECAPTIONS.TXT */
    char brief[LICENCE_COUNT][320];     /* _DAT_8c30f3c8[]: LICENCEBRIEFINGS.TXT */
    GameObject *w[W_COUNT];
    int loaded;
    int chair;              /* _DAT_8c30f368 + 1: Leila\LECHAIR_Loop */
} g;

static ObjectManager *g_mgr;
static int g_from_title;

int  vr_menu_active(void) { return g.active; }
void vr_menu_set_from_title(int on) { g_from_title = on ? 1 : 0; }
int  vr_menu_from_title(void)      { return g_from_title; }

static int vr_camera_hook(Camera *cam, float dt)
{
    (void)dt;
    if (!g.active) return 0;
    cam->pos[0] = 0; cam->pos[1] = 0; cam->pos[2] = CAM_Z;
    cam->target[0] = 0; cam->target[1] = 0; cam->target[2] = 0;
    cam->up[0] = 0; cam->up[1] = 1; cam->up[2] = 0;
    float fov_y = 2.0f * atanf(240.0f / FOCAL_PX);
    if (fabsf(cam->fov_y - fov_y) > 1e-4f) {
        cam->fov_y = fov_y; cam->target_fov = fov_y;
        cam->near_clip = 10.0f; cam->far_clip = 100000.0f;
        mat4_perspective(cam->proj, fov_y, cam->aspect, cam->near_clip, cam->far_clip);
    }
    mat4_look_at(cam->view, cam->pos, cam->target, cam->up);
    return 1;
}

static void menu_sound(int n)
{
    static const char *k[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical",
                                "Menu\\InputOK", "Menu\\InputCancel" };
    if (n < 0 || n > 3) return;
    pos_audio_emitter_start(k[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
}

/* FUN_8c11addc */
static void licence_name(int n, char out[8])
{
    int g4 = n / 4, k = 0;
    for (int i = g4; i > 2; i--) out[k++] = 'A';
    out[k++] = (char)('C' - g4);
    out[k++] = '0';
    out[k++] = (char)('1' + n % 4);
    out[k] = 0;
}

static void bake_world(GameObject *o);

static void show(int i, int on)
{
    /* HH_VRMENU_MASK=<bits>: only these widgets, whatever the page */
    static int force = -2;
    if (force == -2) { const char *e = getenv("HH_VRMENU_MASK"); force = e ? (int)strtol(e, NULL, 0) : -1; }
    if (force >= 0) on = (force >> i) & 1;
    if (!g.w[i]) return;
    if (on) g.w[i]->flags |= OBJ_FLAG_VISIBLE;
    else    g.w[i]->flags &= ~OBJ_FLAG_VISIBLE;
}

/* The centre of a named cell in a widget's mesh, raw XZ -> world XY. */
static int cell_centre(int wi, const char *name, float *cx, float *cy)
{
    GameObject *o = g.w[wi];
    if (!o || !o->aob_model) return 0;
    const AOBModel *m = o->aob_model;
    double sx = 0, sz = 0; int n = 0;
    for (int si = 0; si < m->surface_count; si++) {
        int ni = m->surf_obj_node[si];
        if (ni < 0 || ni >= m->node_count || strcasecmp(m->nodes[ni].name, name) != 0) continue;
        int end = m->surf_idx_start[si] + m->surf_idx_count[si];
        for (int k = m->surf_idx_start[si]; k < end && k < m->index_count; k++) {
            int vi = m->indices[k];
            if (vi < 0 || vi >= m->vertex_count) continue;
            sx += m->vertices[vi].x; sz += m->vertices[vi].z; n++;
        }
    }
    if (!n) return 0;
    *cx = (float)(sx / n); *cy = (float)(sz / n);
    return 1;
}

/* FUN_8c119734: the drawer picks the widget set by sub-page -- the grid
 * (FUN_8c119b72: icons, FRAME01, bglayer_5_abutton, GLOW) or the info page
 * (FUN_8c119f6c: INFO_FRAME, INFO_LEVEL, AB_BUTTONS). */
static void show_page(void)
{
    for (int i = W_NOT_ACC; i < W_COUNT; i++) {
        int on;
        switch (i) {
        case W_INFO_FRAME: case W_INFO_LEVEL: case W_AB_BUTTONS: on = g.page == 1; break;
        case W_GLOW: on = g.page == 0 && g.glow; break;
        default: on = g.page == 0; break;
        }
        show(i, on);
    }
}

/* LOCALE\<LANG>\LICENCECAPTIONS.TXT / LICENCEBRIEFINGS.TXT: one line per
 * licence in name order (C.1 .. AAA.4), read from the open VRMENU.AHF. */
static void parse_lines(const char *d, int len, char *out, int n, int cap)
{
    int line = 0, col = 0;
    for (int b = 0; b < len && line < n; b++) {
        char c = d[b];
        if (c == '\r') continue;
        if (c == '\n') { out[line * cap + col] = 0; line++; col = 0; continue; }
        if (col + 1 < cap) out[line * cap + col++] = c;
    }
    if (line < n) out[line * cap + col] = 0;
}

static void load_lines(const char *file, char *out, int n, int cap)
{
    static const char *dir[5] = { "ENGLISH", "GERMAN", "FRENCH", "SPANISH", "ITALIAN" };
    int lang = g_config.language;
    if (lang < 0 || lang > 4) lang = 0;
    for (int k = 0; k < n; k++) out[k * cap] = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        char want[96];
        snprintf(want, sizeof(want), "\\%s\\%s", dir[attempt == 0 ? lang : 0], file);
        int wlen = (int)strlen(want), cnt = game_ahf_entry_count();
        for (int i = 0; i < cnt; i++) {
            const char *p = game_ahf_entry_path(i);
            int plen = p ? (int)strlen(p) : 0;
            if (plen < wlen || strcasecmp(p + plen - wlen, want) != 0) continue;
            if (!game_ahf_find_entry(p)) continue;
            parse_lines((const char *)game_ahf_entry_data(), game_ahf_entry_size(), out, n, cap);
            return;
        }
        /* (2056) API[230] = FUN_8c095274 opens AHFDATA\HighPoly.ahf after
         * every level load, VRMENU.ASB before API[529](5,1): VRMENU.AHF has
         * the briefings in English only, the other languages lie there.
         * HH_BRIEFING_OLD=1 = English as before. */
        if (!getenv("HH_BRIEFING_OLD")) {
            static ahf_archive_t *hp; static int tried;
            if (!tried) { tried = 1; hp = game_ahf_open_file("HIGHPOLY.AHF"); }
            char full[128];
            snprintf(full, sizeof(full), "HEADHUNTER\\LOCALE%s", want);
            ahf_entry_t *e = hp ? ahf_find(hp, full) : NULL;
            if (e && e->data) { parse_lines((const char *)e->data, (int)e->stored_size, out, n, cap); return; }
        }
    }
    fprintf(stderr, "[vrmenu] %s not found in the archive\n", file);
}

/* Which icon model shows each cell, from the licence's state bits. */
static void apply_cells(void)
{
    static const int icon[4] = { W_NOT_ACC, W_ACC, W_COMPL, W_RECORD };
    for (int n = 0; n < LICENCE_COUNT; n++) {
        int st = licence_state(n);
        int which = !(st & LIC_AVAILABLE) ? 0 : !(st & LIC_COMPLETED) ? 1 : !(st & LIC_TARGET_MET) ? 2 : 3;
        char cell[16];
        snprintf(cell, sizeof(cell), "x%02dy%02d", n / 4, n % 4);
        for (int i = 0; i < 4; i++)
            if (g.w[icon[i]] && g.w[icon[i]]->aob_model)
                aob_set_surface_visible_by_name(g.w[icon[i]]->aob_model, cell, i == which);
    }
    /* the level picture of the selected licence */
    if (g.w[W_INFO_LEVEL] && g.w[W_INFO_LEVEL]->aob_model) {
        AOBModel *m = g.w[W_INFO_LEVEL]->aob_model;
        for (int n = 0; n < LICENCE_COUNT; n++) {
            char nm[8]; licence_name(n, nm);
            aob_set_surface_visible_by_name(m, nm, n == g.sel);
        }
    }
    /* the glow on the selected cell */
    if (g.w[W_GLOW]) {
        char cell[16]; float cx, cy;
        snprintf(cell, sizeof(cell), "x%02dy%02d", g.sel / 4, g.sel % 4);
        if (cell_centre(W_ACC, cell, &cx, &cy)) {
            obj_set_pos(g.w[W_GLOW], cx, cy, k_w[W_GLOW].z);
            bake_world(g.w[W_GLOW]);
        }
    }
    show_page();
}

/* The widgets are STATIC objects: objman_update_all()'s "no animation"
 * fallback wobbles the first child of a root node with children
 * (object.c's idle oscillation), and the icon models are 16 such
 * children -- cell x00y00 hung tilted over the page.  Static objects skip
 * that update, so the world matrices are baked here: pos, no rotation. */
static void mul_3x4(float out[12], const float a[12], const float b[12])
{
    /* object.c's row-vector form (v' = v x M): a first, then b */
    float t[12];
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            t[r*4 + c] = a[r*4 + 0]*b[c] + a[r*4 + 1]*b[4 + c] + a[r*4 + 2]*b[8 + c];
    t[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    t[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    t[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
    memcpy(out, t, sizeof(t));
}

static void bake_world(GameObject *o)
{
    AOBModel *m = o ? o->aob_model : NULL;
    if (!m) return;
    float root[12] = { 1, 0, 0, o->pos[0], 0, 1, 0, o->pos[1], 0, 0, 1, o->pos[2] };
    for (int ni = 0; ni < m->node_count; ni++) {
        AOBNode *n = &m->nodes[ni];
        if (n->parent < 0) mul_3x4(n->world_matrix, n->local_matrix, root);
        else               mul_3x4(n->world_matrix, n->local_matrix, m->nodes[n->parent].world_matrix);
    }
    aob_bone_table_sync(m);
}

/* (2056) All widgets share one depth on the DC, so its list order decides:
 * the opaque ones first, the additive backdrop over them.  That is why the
 * black field round A and B is not seen there.  The z ladder put them in
 * front instead; now they lie behind the backdrop, in the drawer's order.
 * HH_VRMENU_STACK_OLD=1 = old (also the glow without its pulse). */
#define OPAQUE_Z  0.50f
static int stack_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_VRMENU_STACK_OLD"); v = e && e[0] == '1'; }
    return v;
}
static int widget_opaque(const GameObject *o)
{
    const AOBModel *m = o->aob_model;
    for (int si = 0; si < m->surface_count; si++)
        if (m->surf_additive[si] || m->surf_has_alpha[si]) return 0;
    return 1;
}

static GameObject *make_widget(int i)
{
    char path[256];
    snprintf(path, sizeof(path), "OBJECT\\%s\\%s.AOB", k_w[i].dir, k_w[i].name);
    GameObject *o = objman_create_from_aob(g_mgr, path, 0, 0, k_w[i].z, 1.0f);
    if (!o) return NULL;
    if (!o->aob_model) { objman_free(g_mgr, o); return NULL; }
    snprintf(o->name, sizeof(o->name), "vrmenu:%s", k_w[i].name);
    o->flags |= OBJ_FLAG_NO_SHADOW | OBJ_FLAG_STATIC;
    bake_world(o);
    if (!stack_old() && widget_opaque(o)) { o->pos[2] = OPAQUE_Z - 0.005f * (float)i; bake_world(o); }
    g.loaded++;
    return o;
}

void vr_menu_page(int page, int arg)
{
    vr_menu_init();
    switch (page) {
    case 0:     /* FUN_8c1190d8 */
        if (!g.active) {
            memset(&g, 0, sizeof(g));
            g_mgr = objman_get_global();
            g.active = 1; g.glow = 1;
            /* (1765) FUN_8c0d44c0(0.2, flat, loop) + FUN_8c0d4a32 */
            g.chair = pos_audio_emitter_start("Leila\\LECHAIR_Loop", 0, 0, 0, 0, 0, 0.2f, 1, 0) + 1;
            fprintf(stderr, "[vrmenu] LECHAIR_Loop: Platz %d\n", g.chair - 1);
            g.from_title = g_from_title;    /* DAT_8c152620 lives on across a test run */
        }
        for (int i = 0; i < W_COUNT; i++) {
            if (g.w[i]) continue;
            if (i >= W_NOT_ACC && arg == 0) continue;
            g.w[i] = make_widget(i);
        }
        for (int i = 0; i < W_COUNT; i++) show(i, i <= W_BG06);
        /* (683) the score bytes: FUN_8c09c322 reads the system file when
         * no record is pending, then the loop over the 16 licences */
        if (arg) licence_sync_scores(g.from_title);
        fprintf(stderr, "[vrmenu] page 0: %d widgets%s\n", g.loaded, g.from_title ? " (from the title)" : "");
        if (getenv("HH_VRMENU_DUMP")) {
            for (int i = W_NOT_ACC; i < W_COUNT; i++) {
                const AOBModel *m = g.w[i] ? g.w[i]->aob_model : NULL;
                if (!m) continue;
                fprintf(stderr, "  %s: %d nodes, %d surfaces\n", k_w[i].name, m->node_count, m->surface_count);
                for (int si = 0; si < m->surface_count; si++) {
                    int ni = m->surf_obj_node[si];
                    const float *lm = ni >= 0 ? m->nodes[ni].local_matrix : NULL;
                    fprintf(stderr, "    surf %2d node %2d '%s' idx %d+%d%s\n", si, ni,
                            ni >= 0 ? m->nodes[ni].name : "-", m->surf_idx_start[si], m->surf_idx_count[si],
                            lm ? "" : " (no node)");
                    if (lm && (fabsf(lm[1]) > 1e-3f || fabsf(lm[2]) > 1e-3f || fabsf(lm[4]) > 1e-3f))
                        fprintf(stderr, "      local [%g %g %g %g | %g %g %g %g | %g %g %g %g]\n",
                                lm[0], lm[1], lm[2], lm[3], lm[4], lm[5], lm[6], lm[7], lm[8], lm[9], lm[10], lm[11]);
                }
            }
        }
        break;
    case 1:     /* FUN_8c118dcc: the licence page */
        if (!g.active) vr_menu_page(0, 1);
        licence_commit_record();            /* a pending record -> H_HUNTER_SYS */
        g.page = 0;
        {   /* (2091) FUN_8c11b44e, run when the page opens (0x8c118ed8): the cursor
             * to the group of the licence tier (0x8c11b494), then FUN_8c11aeda --
             * three training runs done opens the exam, a passed exam raises the
             * tier and hands out its documents.  Before, only the self-test
             * called it: no exam ever opened.  HH_VR_PROGRESS_OLD=1 = alt. */
            static int old = -1;
            if (old < 0) { const char *e = getenv("HH_VR_PROGRESS_OLD"); old = e && e[0] == '1'; }
            if (!old) {
                int t = (signed char)asb_numbered_flag_query(12);
                g.sel = t == 0 ? 4 : t == 1 ? 8 : t == 2 ? 12 : (t == 3 || t == -1) ? 0 : g.sel;
                int after = licence_progress_evaluate();
                fprintf(stderr, "[vrmenu] licence tier %d -> %d, cursor on %d\n", t, after, g.sel);
            }
        }
        apply_cells();
        screen_fade_start(0, 0x14, 0);
        fprintf(stderr, "[vrmenu] page 1: the licence page, %d licences available\n",
                (int)({ int c = 0; for (int n = 0; n < LICENCE_COUNT; n++) c += (licence_state(n) & LIC_AVAILABLE) ? 1 : 0; c; }));
        break;
    case 2:     /* FUN_8c118ef2: closed */
        for (int i = 0; i < W_COUNT; i++) show(i, 0);
        break;
    case 5:     /* FUN_8c1194a8: Locale\<lang>\LicenceCaptions.txt + LicenceBriefings.txt,
                 * 16 lines each into _DAT_8c30f3c4 / _DAT_8c30f3c8 */
        load_lines("LICENCECAPTIONS.TXT", &g.caption[0][0], LICENCE_COUNT, (int)sizeof(g.caption[0]));
        load_lines("LICENCEBRIEFINGS.TXT", &g.brief[0][0], LICENCE_COUNT, (int)sizeof(g.brief[0]));
        break;
    default:
        break;
    }
}

void vr_menu_stop(void)
{
    if (!g.active) return;
    if (g.player_hidden) kmySetPlayerInputSuppressed(0);
    for (int i = 0; i < W_COUNT; i++) {
        if (g.w[i] && g_mgr) objman_free(g_mgr, g.w[i]);
        g.w[i] = NULL;
    }
    if (g.chair > 0) pos_audio_emitter_free(g.chair - 1);
    g.chair = 0;
    g.active = 0;
    fprintf(stderr, "[vrmenu] stop\n");
}

static void leave(void)
{
    if (g.leaving) return;
    g.leaving = 1;
    vr_menu_page(2, 1);
    g_from_title = 0;                       /* FUN_8c11a6f0: DAT_8c152620 = 0 */
    if (g.from_title) {
        title_screen_set_start_state(5);
        asb_request_level_change("MainMenu");
    } else {
        asb_request_level_change("LEILA_OFFICE");
    }
}

static void read_input(const TitleInput *in, int *nx, int *ny, int *a, int *b)
{
    static int prev_a, prev_b;
    *nx = *ny = 0;
    *a = in->a && !prev_a; *b = in->b && !prev_b;
    prev_a = in->a; prev_b = in->b;
    {   /* HH_VRMENU_TEST="<frame>:<key>,..." as HH_TITLE_TEST */
        static const char *script = NULL; static int parsed = 0; static int fr = 0;
        if (!parsed) { parsed = 1; script = getenv("HH_VRMENU_TEST"); }
        fr++;
        const char *c = script;
        while (c && *c) {
            long f = strtol(c, (char **)&c, 10);
            if (*c != ':') break;
            char key = c[1];
            if (f == fr) {
                switch (key) {
                case 'a': *a = 1; break;   case 'b': *b = 1; break;
                case 'u': *ny = -1; g.repeat = 0; break;  case 'd': *ny = 1; g.repeat = 0; break;
                case 'l': *nx = -1; g.repeat = 0; break;  case 'r': *nx = 1; g.repeat = 0; break;
                case 'g': licence_make_group_available(0); apply_cells(); break;   /* test aid */
                }
                fprintf(stderr, "[vrmenu] test key '%c' at frame %ld = display frame %u (sel %d, page %d)\n",
                        key, f, (unsigned)kmyGetFrameCount(), g.sel, g.page);
            }
            c += 2;
            if (*c == ',') c++;
        }
        if (*nx || *ny) return;
    }
    if (g.repeat > 0) { g.repeat--; return; }
    if (in->nav_x == 0 && in->nav_y == 0) { g.accel = 0; return; }
    *nx = in->nav_x; *ny = in->nav_y;
    g.repeat = 10 - g.accel;
    if (g.accel < 9) g.accel++;
}

/* FUN_8c11a6f0 (page 0) and FUN_8c11b66c's list (page 1). */
static void step(int nx, int ny, int a, int b)
{
    if (g.leaving) return;
    if (g.msg_frames > 0) g.msg_frames--;
    if (g.page == 1) {
        if (ny < 0 && g.list_cur > 0) { g.list_cur--; menu_sound(1); }
        if (ny > 0 && g.list_cur < 1) { g.list_cur++; menu_sound(1); }
        if (b) { menu_sound(3); g.page = 0; show_page(); }
        else if (a) {
            menu_sound(2);
            if (g.list_cur == 0) {          /* FUN_8c11b78e case 0 */
                char nm[8], level[32];
                licence_name(g.sel, nm);
                snprintf(level, sizeof(level), "LICENCE_%s", nm);
                fprintf(stderr, "[vrmenu] TAKE TEST: %s (target time %d s; FUN_8c093080 is an empty function)\n", level, k_par[g.sel]);
                vr_menu_page(2, 1);
                g.leaving = 1;
                asb_request_level_change(level);
            } else { g.page = 0; show_page(); }     /* FUN_8c11b44e */
        }
        return;
    }
    int changed = 0;
    if (nx < 0 && g.glow) { if (g.sel - 4 >= 0)  { g.sel -= 4; menu_sound(0); changed = 1; } }
    if (nx > 0 && g.glow) { if (g.sel + 4 < 16)  { g.sel += 4; menu_sound(0); changed = 1; } }
    if (ny < 0) {
        if (!g.glow) { g.glow = 1; menu_sound(1); changed = 1; }
        else if (g.sel % 4 > 0) { g.sel--; menu_sound(1); changed = 1; }
    }
    if (ny > 0) {
        if (g.sel % 4 < 3) { g.sel++; menu_sound(1); changed = 1; }
        else if (g.glow) { g.glow = 0; g.pulse = 0x80; g.pulse_step = 0x10; menu_sound(1); changed = 1; }
    }
    if (b) { menu_sound(3); leave(); return; }
    if (a) {
        if (!g.glow) { leave(); return; }
        menu_sound(2);
        int st = licence_state(g.sel);
        if (!(st & LIC_AVAILABLE)) {
            static const int need[4] = { 250, 500, 800, 1300 };   /* DAT_8c149f40 */
            const char *r1 = locale_table_row("STRING_COLLECTION", 131);
            const char *r2 = locale_table_row("STRING_COLLECTION", 132);
            snprintf(g.msg, sizeof(g.msg), "%s %d %s", r1 ? r1 : "Skill level", need[g.sel / 4], r2 ? r2 : "required");
            g.msg_frames = MSG_FRAMES;
        } else {                                    /* FUN_8c11b66c */
            g.page = 1; g.list_cur = 0; list_widget_reset(); show_page();
        }
    }
    if (changed) apply_cells();
}

void vr_menu_tick(Camera *cam, GameObject *player, float dt, const TitleInput *in)
{
    if (!g.active) return;
    if (player && !g.player_hidden) {
        player->flags &= ~OBJ_FLAG_VISIBLE;
        kmySetPlayerInputSuppressed(1);
        g.player_hidden = 1;
    }
    if (cam) { camera_set_type(cam, CAMERA_CINEMATIC); camera_set_path_hook(vr_camera_hook); }

    g.frame_acc += dt * video_step_rate();   /* (1984) */
    int steps = (int)g.frame_acc;
    if (steps > 4) steps = 4;
    g.frame_acc -= (float)steps;
    if (steps <= 0) return;
    /* (2056) 0x8c119e04..0x8c119ec2: the glow's alpha 150 + 105 * tri(n % 30) / 15 */
    if (g.w[W_GLOW] && g.w[W_GLOW]->aob_model && g.page == 0 && g.glow && !stack_old()) {
        static unsigned n = 0;
        float t = (float)((n += (unsigned)steps) % 30u);
        if (t > 15.0f) t = 30.0f - t;
        g.w[W_GLOW]->aob_model->model_alpha = (int)(150.0f + 105.0f * t / 15.0f);
    }
    int nx, ny, a, b;
    read_input(in, &nx, &ny, &a, &b);
    step(nx, ny, a, b);
}

/* ---- text ---- */
static void fold_upper(char *dst, size_t cap, const char *src)
{
    size_t k = 0;
    for (const unsigned char *c = (const unsigned char *)src; *c && k + 1 < cap; c++) {
        unsigned char u = *c;
        if (u >= 0xe0 && u <= 0xfe && u != 0xf7) u = (unsigned char)(u - 0x20);
        else u = (unsigned char)toupper(u);
        dst[k++] = (char)u;
    }
    dst[k] = 0;
}

static void text(const char *font, int x, int y, int align, uint32_t argb, const char *s)
{
    if (!s) return;
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    char up[96];
    /* font_menu / font_small carry both cases; the options font does not */
    if (strncasecmp(font, "font_options", 12) == 0 || strncasecmp(font, "Font_Estile", 11) == 0) fold_upper(up, sizeof(up), s);
    else snprintf(up, sizeof(up), "%s", s);
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, up);
    pause_menu_place_text(vw, vh, (float)x, (float)y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, up);
}

/* FUN_8c0e8854's rule (txt_layout.h): a word plus its separator must fit
 * the box, no break inside a word, left-aligned at x. */
static void draw_wrapped(const char *font, int x, int y, int box_w, uint32_t argb, const char *s)
{
    if (!s || !*s) return;
    float lh = ui_text_line_height(font);
    if (lh <= 0.0f) lh = 18.0f;
    int line = 0; float run = 0.0f;
    const char *c = s;
    while (*c) {
        const char *w = c;
        while (*c && *c != ' ' && *c != '\n') c++;
        char word[128];
        int len = (int)(c - w); if (len > 126) len = 126;
        memcpy(word, w, (size_t)len); word[len] = 0;
        int sep = *c ? 1 : 0;
        if (sep) { word[len] = *c == '\n' ? ' ' : *c; word[len + 1] = 0; }
        float ww = ui_text_measure(font, word);
        if (run > 0.0f && (float)box_w < ww + run) { line++; run = 0.0f; }
        text(font, x + (int)run, y + (int)(lh * (float)line), PM_ALIGN_L, argb, word);
        run += ww;
        if (*c == '\n') { line++; run = 0.0f; }
        if (*c) c++;
    }
}

/* " m:ss" as FUN_8c119f6c formats it: tens of minutes blank when 0. */
static void fmt_time(char out[8], int t)
{
    if (t < 0) t = 0;
    int m = t / 60, sec = t % 60;
    snprintf(out, 8, "%c%d:%02d", m / 10 > 0 ? (char)('0' + m / 10) : ' ', m % 10, sec);
}

static void draw_overlay(void)
{
    if (!g.active || g.leaving) return;
    const char *ok = locale_table_row("STRING_COLLECTION", 47);
    const char *cancel = locale_table_row("STRING_COLLECTION", 41);
    if (g.page == 0) {
        /* FUN_8c119b72 */
        int tier = asb_numbered_flag_query(12);                     /* FUN_8c093048 */
        text("font_options_small", 0x13f, 0x68, PM_ALIGN_C, 0xffffffffu, locale_table_row("STRING_COLLECTION", 48));
        text("font_small", 0x68, 0x93, PM_ALIGN_L, 0xff78c8beu, locale_table_row("STRING_COLLECTION", 44));
        static const char *heads[4] = { "C", "B", "A", "AAA" };
        static const int   headx[4] = { 0xbe, 0x11d, 0x17d, 0x1ce };
        for (int i = 0; i < 4; i++)
            text("font_menu", headx[i], 0x93, PM_ALIGN_L, i <= tier ? 0xffff6e00u : 0xff404040u, heads[i]);
        static const char *rows[4] = { "1", "2", "3", "4" };
        for (int i = 0; i < 4; i++) text("font_menu", 0x73, 0xc4 + 0x26 * i, PM_ALIGN_L, 0xffff6e00u, rows[i]);
        text("Font_EstileSmall", 0x1ce, 0x1b4, PM_ALIGN_L, 0xffffffffu, ok);
        text("Font_EstileSmall", 0x1ed, 0x1b4, PM_ALIGN_L, 0x80ffffffu, cancel);
        /* row 74 "EXIT" under the grid: pulses while the glow is hidden */
        uint32_t exit_argb = 0x80ffffffu;
        if (!g.glow) {
            g.pulse += g.pulse_step;
            if (g.pulse > 0xff || g.pulse < 0) { g.pulse -= 2 * g.pulse_step; g.pulse_step = -g.pulse_step; }
            exit_argb = ((uint32_t)g.pulse << 24) | 0xffffffu;
        }
        text("font_options_small", 320, 0x158, PM_ALIGN_C, exit_argb, locale_table_row("STRING_COLLECTION", 74));
    } else {
        /* FUN_8c119f6c: the info page of licence g.sel */
        int st = licence_state(g.sel);
        char t[8];
        text("font_options_small", 0x13f, 0x68, PM_ALIGN_C, 0xffffffffu, locale_table_row("STRING_COLLECTION", 45));
        text("font_small", 0x79, 0x8a, PM_ALIGN_L, 0xff78c8beu, locale_table_row("STRING_COLLECTION", 44));
        text("font_menu", 0x104, 0x93, PM_ALIGN_L, 0xffff6e00u, g.caption[g.sel]);
        draw_wrapped("font_menu", 0x104, 0xab, 0x230 - 0x104, 0xffffffffu, g.brief[g.sel]);
        text("font_menu", 0x104, 0x107, PM_ALIGN_L, 0xff32aaffu, locale_table_row("STRING_COLLECTION", 108));
        fmt_time(t, k_par[g.sel]);
        text("font_menu", 0x21c, 0x107, PM_ALIGN_R, 0xff32aaffu, t);
        text("font_menu", 0x104, 0x119, PM_ALIGN_L, 0xff32aaffu, locale_table_row("STRING_COLLECTION", 46));
        /* the holder: the player's stored run (byte 0x8c30f3a3 + 2n) or Hank's */
        int own = (st & LIC_TARGET_MET) != 0;   /* licence_record_run stores both */
        text("font_menu", 0x104, 299, PM_ALIGN_L, 0xff32aaffu, own ? "Jack Wade" : "Hank Redwood");
        fmt_time(t, licence_score(g.sel));
        text("font_menu", 0x21c, 299, PM_ALIGN_R, 0xff32aaffu, t);
        text("Font_EstileSmall", 0x1ce, 0x1b4, PM_ALIGN_L, 0xffffffffu, ok);
        text("Font_EstileSmall", 0x1ed, 0x1b4, PM_ALIGN_L, 0xffffffffu, cancel);
        /* FUN_8c11b66c's two-row list at 350,325 (100x40), rows centred,
         * font_options_small, mode 0 (FUN_8c11d708) -- drawer FUN_8c11d814 */
        ListWidget l = { "font_options_small", 0x15e, 0x145, 100, 0x28, 2, g.list_cur, 1, 0, { 0 } };
        l.rows[0] = locale_table_row("STRING_COLLECTION", 155);
        l.rows[1] = cancel;
        list_widget_draw(&l);
    }
    if (g.msg_frames > 0)       /* counted down per 30 Hz step, as FUN_8c119734 */
        text("Font_Menu", 0xdc, 400, PM_ALIGN_C, 0xffffffffu, g.msg);
}

void vr_menu_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(draw_overlay);
}

/* radio_screen.c -- siehe radio_screen.h. */

#include "radio_screen.h"
#include "hud_sprite.h"
#include "ui_text.h"
#include "kamui2.h"
#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hud_space.h"

#define RS_W 640.0f
#define RS_H 480.0f

static HudSpriteGroups g_face[2];     /* VM_TEMP_ANGELA, VM_TEMP_HAWKE */
static int g_tried[2];
static int g_speaker = -1;
static float g_frame;                 /* (865) UVAN clock, frames at 30/s */

/* (865) this frame's animated UVs, keyed by global UV index */
#define RS_MAX_ANIM 128
static int   g_anim_n;
static int   g_anim_idx[RS_MAX_ANIM];
static float g_anim_uv[RS_MAX_ANIM][2];

static void eval_uvan(const HudSpriteGroups *f)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_RADIO_UVAN_OFF"); off = (e && e[0] == '1'); }
    g_anim_n = 0;
    if (off) return;
    for (int a = 0; a < f->uvan_count; a++) {
        float uv[2 * 64]; int idx[64];
        int n = aob_uvan_eval_raw(&f->uvan[a], f->uvan_blob, g_frame, uv, idx, 64);
        for (int k = 0; k < n && g_anim_n < RS_MAX_ANIM; k++) {
            g_anim_idx[g_anim_n] = idx[k];
            g_anim_uv[g_anim_n][0] = uv[2 * k];
            g_anim_uv[g_anim_n][1] = uv[2 * k + 1];
            g_anim_n++;
        }
    }
}

static float s_hox, s_hoy;   /* (1174) */
static void draw_group(const HudSpriteGroup *g, float sx, float sy)
{
    if (!g || g->count < 3) return;
    if (g->tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g->tex);
        hud_sprite_bind_filter(g->filter);   /* (1464) */
        glBlendFunc(GL_SRC_ALPHA, g->additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < g->count; i++) {
        const HudSpriteGVert *v = &g->verts[i];
        glColor4f(v->r / 255.0f, v->g / 255.0f, v->b / 255.0f, v->a / 255.0f);
        float tu = v->u, tv = v->v;
        int gi = g->uv_base + v->uvslot;
        for (int a = 0; a < g_anim_n; a++)
            if (g_anim_idx[a] == gi) { tu = g_anim_uv[a][0]; tv = g_anim_uv[a][1]; break; }
        glTexCoord2f(tu, tv);
        /* Das Modell liegt in der XZ-Ebene (y = Ebenentiefe 0..2,5; der
         * Lader dreht die Knoten nicht ein): z waechst nach oben,
         * Bildschirm-y nach unten. */
        glVertex2f(s_hox + (RS_W * 0.5f + v->x) * sx, s_hoy + (RS_H * 0.5f - v->z) * sy);
    }
    glEnd();
}

/* Die Ziffer vor dem Namen des Unterobjekts ("1_bg_black", "4_face_angela"). */
static int group_layer(const HudSpriteGroup *g)
{
    char c = g->objname[0];
    return (c >= '0' && c <= '9') ? c - '0' : 0;
}

static void radio_screen_underlay(void)
{
    if (g_speaker < 0) return;
    HudSpriteGroups *f = &g_face[g_speaker];
    if (!f->ok) return;
    g_frame += kmyGetDeltaTime() * 30.0f;
    eval_uvan(f);

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);
    float sx, sy;   /* (1174) the centred 4:3 core */
    hud_space2(vw, vh, &sx, &sy, &s_hox, &s_hoy);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    /* Die Gruppen kommen in Dateireihenfolge; die Namen tragen die Ebene
     * als Ziffer (1_bg_black .. 6_scanline), und bei HAWKE steht
     * 6_scanline VOR 2_shadow -- also nach der Ziffer sortiert zeichnen. */
    /* (1680) 1_bg_black deckt im Modell genau den 4:3-Schirm ab; auf der
     * DC ist das der ganze Bildschirm.  Der Port zeichnet in den mittigen
     * 4:3-Kern (hud_space2), bei anderem Fensterformat schien die Welt in
     * den Randstreifen durch (Nutzer: "der Funkspruch geht ueber den ganzen
     * Screen").  Also die ungetexturierte Grundflaeche in ihrer Farbe ueber
     * das GANZE Fenster ziehen.  HH_RADIO_FULLBG=0 = alt (nur der Kern). */
    static int fullbg = -1;
    if (fullbg < 0) { const char *e = getenv("HH_RADIO_FULLBG"); fullbg = !(e && e[0] == '0'); }
    for (int i = 0; fullbg && i < f->ngroups; i++) {
        const HudSpriteGroup *g = &f->group[i];
        if (g->tex || g->count < 3 || strncmp(g->objname, "1_bg_black", 10) != 0) continue;
        const HudSpriteGVert *v = &g->verts[0];
        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(v->r / 255.0f, v->g / 255.0f, v->b / 255.0f, v->a / 255.0f);
        glBegin(GL_TRIANGLES);
        glVertex2f(0, 0); glVertex2f((float)vw, 0); glVertex2f((float)vw, (float)vh);
        glVertex2f(0, 0); glVertex2f((float)vw, (float)vh); glVertex2f(0, (float)vh);
        glEnd();
        break;
    }
    for (int layer = 0; layer <= 9; layer++)
        for (int i = 0; i < f->ngroups; i++) {
            if (group_layer(&f->group[i]) != layer) continue;
            draw_group(&f->group[i], sx, sy);
        }
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glEnable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void radio_screen_show(int speaker)
{
    if (speaker != 0) speaker = 1;
    if (!g_tried[speaker]) {
        g_tried[speaker] = 1;
        const char *name = speaker ? "VM_TEMP_HAWKE" : "VM_TEMP_ANGELA";
        int ok = hud_sprite_load_groups(&g_face[speaker], name);
        fprintf(stderr, "[radio] %s: %s, %d Flaechen, %d UVAN\n", name, ok ? "geladen" : "FEHLT",
                g_face[speaker].ngroups, g_face[speaker].uvan_count);
        for (int i = 0; ok && i < g_face[speaker].ngroups; i++) {
            const HudSpriteGroup *g = &g_face[speaker].group[i];
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            for (int k = 0; k < g->count; k++) {
                if (g->verts[k].x < x0) x0 = g->verts[k].x;
                if (g->verts[k].x > x1) x1 = g->verts[k].x;
                if (g->verts[k].z < y0) y0 = g->verts[k].z;
                if (g->verts[k].z > y1) y1 = g->verts[k].z;
            }
            fprintf(stderr, "[radio]   %d %s '%s' Ebene %d: x %.0f..%.0f z %.0f..%.0f\n",
                    i, g->objname, g->texname, group_layer(g), x0, x1, y0, y1);
        }
    }
    g_speaker = speaker;
    g_frame = 0.0f;
    ui_text_set_underlay(radio_screen_underlay);
}

void radio_screen_hide(void) { g_speaker = -1; }

int radio_screen_shown(void) { return g_speaker; }

/* decal.c -- see decal.h; the numbers are todo.md (1089)'s. */
#include "decal.h"
#include "ahf_manager.h"
#include "pvr_texture.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define DECAL_POOL 60

typedef struct { float w, h, u, v, uv; } DecalTemplate;
/* 0x8c0d7dd2..0x8c0d7e90: FUN_8c054058("decals_1", w, h, u, v) */
static const DecalTemplate k_glass    = { 20.0f, 20.0f, 0.5f,  0.5f, 0.5f  };   /* G_8c2ce99c */
static const DecalTemplate k_wood     = { 10.0f, 10.0f, 0.0f,  0.5f, 0.5f  };   /* G_8c2ce9a8 */
static const DecalTemplate k_concrete = { 10.0f, 10.0f, 0.5f,  0.0f, 0.5f  };   /* G_8c2ce9a4 */
static const DecalTemplate k_metal    = {  6.0f,  6.0f, 0.25f, 0.0f, 0.25f };   /* G_8c2ce9a0 */
static const DecalTemplate k_hole     = {  6.0f,  6.0f, 0.0f,  0.0f, 0.25f };   /* G_8c2ce9ac */

typedef struct {
    int   active;              /* +0x40 */
    float centre[3];
    float r2;                  /* the template's radius^2, for the stacking test */
    float corner[4][3];        /* +0x0c.. */
    float u0, v0, uv;
} Decal;

static Decal s_pool[DECAL_POOL];
static int   s_next;           /* G_8c14b08c */
static unsigned int s_tex;
static char  s_level[160];     /* the archive the holes belong to */

static int enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_DECALS"); on = !(e && e[0] == '0'); }
    return on;
}

/* holes belong to a level: a different first archive entry clears them
 * (the texture is the same file in every archive and stays) */
static void level_check(void)
{
    const char *p = game_ahf_entry_count() > 0 ? game_ahf_entry_path(0) : "";
    if (!p) p = "";
    if (strcmp(p, s_level) != 0) {
        snprintf(s_level, sizeof s_level, "%s", p);
        memset(s_pool, 0, sizeof s_pool);
        s_next = 0;
    }
}

static unsigned int texture(void)
{
    static int tried = 0;
    if (s_tex || tried) return s_tex;
    tried = 1;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        size_t l = strlen(p);
        if (l < 12 || strcasecmp(p + l - 12, "decals_1.pvr") != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        s_tex = pvr_upload_texture((const unsigned char *)game_ahf_entry_data(), game_ahf_entry_size());
        fprintf(stderr, "[decal] Textur %s -> %u\n", p, s_tex);
        break;
    }
    if (!s_tex) { tried = 0; }     /* not in this archive: try again later */
    return s_tex;
}

void decal_add(unsigned material, const float p[3], const float n_in[3])
{
    if (!enabled()) return;
    level_check();
    const DecalTemplate *t;
    switch (material & 0x3fu) {                              /* 0x8c0d8c22..0x8c0d8c9e */
    case 2: case 12: t = &k_concrete; break;
    case 9:          t = &k_glass;    break;
    case 7: case 11: t = &k_metal;    break;
    case 6:          t = &k_wood;     break;
    case 8:          t = &k_hole;     break;
    default: return;
    }
    float r2 = (t->w * 0.5f) * (t->w * 0.5f) + (t->h * 0.5f) * (t->h * 0.5f);
    /* 0x8c0542ce..0x8c054302: inside an active hole's radius -> none */
    for (int i = 0; i < DECAL_POOL; i++) {
        if (!s_pool[i].active) continue;
        float dx = p[0] - s_pool[i].centre[0], dy = p[1] - s_pool[i].centre[1], dz = p[2] - s_pool[i].centre[2];
        if (s_pool[i].r2 > dx*dx + dy*dy + dz*dz) return;
    }
    int slot = -1;
    for (int i = 0; i < DECAL_POOL; i++) if (!s_pool[i].active) { slot = i; break; }
    if (slot < 0) { slot = s_next; s_next = (s_next + 1) % DECAL_POOL; }

    /* the plane basis (FUN_8c098b88) and a random turn (FUN_8c09ab4a) */
    float nl = sqrtf(n_in[0]*n_in[0] + n_in[1]*n_in[1] + n_in[2]*n_in[2]);
    if (nl < 1e-6f) return;
    float n[3] = { n_in[0] / nl, n_in[1] / nl, n_in[2] / nl };
    float a[3] = { 0.0f, 1.0f, 0.0f };
    if (fabsf(n[1]) > 0.9f) { a[0] = 1.0f; a[1] = 0.0f; }
    float u[3] = { a[1]*n[2] - a[2]*n[1], a[2]*n[0] - a[0]*n[2], a[0]*n[1] - a[1]*n[0] };
    float ul = sqrtf(u[0]*u[0] + u[1]*u[1] + u[2]*u[2]);
    for (int k = 0; k < 3; k++) u[k] /= ul;
    float v[3] = { n[1]*u[2] - n[2]*u[1], n[2]*u[0] - n[0]*u[2], n[0]*u[1] - n[1]*u[0] };
    float ang = (float)rand() / (float)RAND_MAX * 6.2831853f, c = cosf(ang), s = sinf(ang);
    float ru[3], rv[3];
    for (int k = 0; k < 3; k++) { ru[k] = u[k] * c + v[k] * s; rv[k] = v[k] * c - u[k] * s; }

    Decal *d = &s_pool[slot];
    static const float k_sign[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };   /* 0x8c0543ac.. */
    for (int q = 0; q < 4; q++)
        for (int k = 0; k < 3; k++)
            d->corner[q][k] = p[k] + n[k] * 0.3f
                            + ru[k] * k_sign[q][0] * t->w * 0.5f + rv[k] * k_sign[q][1] * t->h * 0.5f;
    memcpy(d->centre, p, sizeof d->centre);
    d->r2 = r2;
    d->u0 = t->u; d->v0 = t->v; d->uv = t->uv;
    d->active = 1;                                             /* +0x40 = 1, +0x41 = 255 */
    if (getenv("HH_DECAL_TRACE"))
        fprintf(stderr, "[decal] #%d Material %u bei (%.0f, %.0f, %.0f), %.0fx%.0f, UV (%.2f, %.2f)\n",
                slot, material & 0x3fu, p[0], p[1], p[2], t->w, t->h, t->u, t->v);
}

int decal_count(void)
{
    int n = 0;
    for (int i = 0; i < DECAL_POOL; i++) n += s_pool[i].active;
    return n;
}

void decal_draw(void)
{
    if (!enabled()) return;
    level_check();
    if (!decal_count()) return;
    unsigned int tex = texture();
    if (!tex) return;
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_CURRENT_BIT | GL_POLYGON_BIT);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -2.0f);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);                         /* 0xffffffff, opacity 255 */
    glBegin(GL_QUADS);
    for (int i = 0; i < DECAL_POOL; i++) {
        const Decal *d = &s_pool[i];
        if (!d->active) continue;
        glTexCoord2f(d->u0,         d->v0);         glVertex3fv(d->corner[0]);
        glTexCoord2f(d->u0 + d->uv, d->v0);         glVertex3fv(d->corner[1]);
        glTexCoord2f(d->u0 + d->uv, d->v0 + d->uv); glVertex3fv(d->corner[2]);
        glTexCoord2f(d->u0,         d->v0 + d->uv); glVertex3fv(d->corner[3]);
    }
    glEnd();
    glPopAttrib();
}

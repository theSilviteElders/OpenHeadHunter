/* decal.c -- see decal.h; the numbers are todo.md (1089)'s. */
#include "decal.h"
#include "ahf_manager.h"
#include "object.h"
#include "pvr_texture.h"

#include <GL/gl.h>
#include "kamui2.h"   /* (1632) kmyPolygonOffset */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define DECAL_POOL 60
#define DECAL_OBJ_POOL 40      /* (1100) 0x8c2326fc, 72 bytes each */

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

/* (1100) the object pool: corners in the object's own frame, +0x40 the
 * object -- the hole moves with it (a door, a can) */
typedef struct {
    int   active;              /* +0x44 */
    int   slot;                /* +0x40, as an object slot + the pointer */
    const GameObject *obj;
    float centre[3];           /* local */
    float r2;
    float corner[4][3];        /* local */
    float u0, v0, uv;
} ObjDecal;
static ObjDecal s_opool[DECAL_OBJ_POOL];
static int      s_onext;       /* G_8c14b090 */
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
        memset(s_opool, 0, sizeof s_opool);
        s_onext = 0;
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

static const DecalTemplate *template_for(unsigned material)
{
    switch (material & 0x3fu) {                              /* 0x8c0d8c22..0x8c0d8c9e */
    case 2: case 12: return &k_concrete;
    case 9:          return &k_glass;
    case 7: case 11: return &k_metal;
    case 6:          return &k_wood;
    case 8:          return &k_hole;
    default:         return NULL;
    }
}

/* the quad in the surface plane; 0 for a degenerate normal.
 * (1100) CORRECTED: no random turn.  FUN_8c098b88(&G_8c23fc74, zero,
 * normal) takes the normal's yaw atan2(nx, nz) (dz == 0: +-pi/2) and pitch
 * (roll 0), FUN_8c09ab4a builds the matrix from them, and the corners
 * (+-w/2, +-h/2, 0) go through it (FUN_8c09b3de): local x stays
 * horizontal, u = (nz, 0, -nx) / h, and v = n x u (up on a wall).
 * HH_DECAL_RANDOM_TURN=1 = the (1089) random turn. */
static int quad_corners(const DecalTemplate *t, const float p[3], const float n_in[3], float corner[4][3])
{
    float nl = sqrtf(n_in[0]*n_in[0] + n_in[1]*n_in[1] + n_in[2]*n_in[2]);
    if (nl < 1e-6f) return 0;
    float n[3] = { n_in[0] / nl, n_in[1] / nl, n_in[2] / nl };
    float u[3], h = sqrtf(n[0]*n[0] + n[2]*n[2]);
    if (h > 1e-6f) { u[0] = n[2] / h; u[1] = 0.0f; u[2] = -n[0] / h; }
    else           { u[0] = 0.0f;     u[1] = 0.0f; u[2] = 1.0f; }   /* yaw -pi/2 (dx == 0 is not > 0) */
    float v[3] = { n[1]*u[2] - n[2]*u[1], n[2]*u[0] - n[0]*u[2], n[0]*u[1] - n[1]*u[0] };
    static int rnd = -1;
    if (rnd < 0) { const char *e = getenv("HH_DECAL_RANDOM_TURN"); rnd = (e && e[0] == '1'); }
    float ang = rnd ? (float)rand() / (float)RAND_MAX * 6.2831853f : 0.0f, c = cosf(ang), s = sinf(ang);
    float ru[3], rv[3];
    for (int k = 0; k < 3; k++) { ru[k] = u[k] * c + v[k] * s; rv[k] = v[k] * c - u[k] * s; }
    static const float k_sign[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };   /* 0x8c0543ac.. */
    for (int q = 0; q < 4; q++)
        for (int k = 0; k < 3; k++)
            corner[q][k] = p[k] + n[k] * 0.3f
                         + ru[k] * k_sign[q][0] * t->w * 0.5f + rv[k] * k_sign[q][1] * t->h * 0.5f;
    return 1;
}

/* (1100) both pools place the hole at the ring pointer ALWAYS -- their loop
 * (0x8c0542c4..0x8c054328 / 0x8c0546b2..0x8c054718) only runs the stacking
 * test and ends at N, so the "== N" branch is taken every time -- advance
 * it, then empty the 6 slots from the new pointer (0x8c05451a.. /
 * 0x8c05490e..): at most N - 6 holes show, the oldest go first.  For a
 * pointer >= N - 10 the DC clears linearly without wrapping and runs past
 * the pool's end; only the slots inside it are cleared here.
 * HH_DECAL_RING=0 = the (1089) first-free search. */
static int ring_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_DECAL_RING"); on = !(e && e[0] == '0'); }
    return on;
}
static void ring_clear(int *active0, size_t stride, int n, int next)
{
    for (int k = 0; k < 6; k++) {
        int i = next + 10 >= n ? next + k : (next + k) % n;
        if (i >= n) break;
        *(int *)((char *)active0 + (size_t)i * stride) = 0;
    }
}

void decal_add(unsigned material, const float p[3], const float n_in[3])
{
    if (!enabled()) return;
    level_check();
    const DecalTemplate *t = template_for(material);
    if (!t) return;
    float r2 = (t->w * 0.5f) * (t->w * 0.5f) + (t->h * 0.5f) * (t->h * 0.5f);
    /* 0x8c0542ce..0x8c054302: inside an active hole's radius -> none */
    for (int i = 0; i < DECAL_POOL; i++) {
        if (!s_pool[i].active) continue;
        float dx = p[0] - s_pool[i].centre[0], dy = p[1] - s_pool[i].centre[1], dz = p[2] - s_pool[i].centre[2];
        if (s_pool[i].r2 > dx*dx + dy*dy + dz*dz) return;
    }
    float corner[4][3];
    if (!quad_corners(t, p, n_in, corner)) return;
    int slot = -1;
    if (!ring_on()) for (int i = 0; i < DECAL_POOL; i++) if (!s_pool[i].active) { slot = i; break; }
    if (slot < 0) { slot = s_next; s_next = (s_next + 1) % DECAL_POOL; }

    Decal *d = &s_pool[slot];
    memcpy(d->corner, corner, sizeof d->corner);
    memcpy(d->centre, p, sizeof d->centre);
    d->r2 = r2;
    d->u0 = t->u; d->v0 = t->v; d->uv = t->uv;
    d->active = 1;                                             /* +0x40 = 1, +0x41 = 255 */
    if (ring_on()) ring_clear(&s_pool[0].active, sizeof(Decal), DECAL_POOL, s_next);
    if (getenv("HH_DECAL_TRACE"))
        fprintf(stderr, "[decal] #%d Material %u bei (%.0f, %.0f, %.0f), %.0fx%.0f, UV (%.2f, %.2f)\n",
                slot, material & 0x3fu, p[0], p[1], p[2], t->w, t->h, t->u, t->v);
}

/* world -> the object's frame: obj_local_to_world sampled at the origin
 * and the three axes, the 3x3 inverted (whatever path the object takes) */
static int world_to_local(const GameObject *o, const float w[3], float out[3])
{
    static const float e0[3] = { 0, 0, 0 }, ex[3] = { 1, 0, 0 }, ey[3] = { 0, 1, 0 }, ez[3] = { 0, 0, 1 };
    float t[3], a[3], b[3], c[3];
    obj_local_to_world(o, e0, t); obj_local_to_world(o, ex, a); obj_local_to_world(o, ey, b); obj_local_to_world(o, ez, c);
    float m[3][3];                       /* columns = images of the axes */
    for (int k = 0; k < 3; k++) { m[k][0] = a[k] - t[k]; m[k][1] = b[k] - t[k]; m[k][2] = c[k] - t[k]; }
    float det = m[0][0]*(m[1][1]*m[2][2] - m[1][2]*m[2][1]) - m[0][1]*(m[1][0]*m[2][2] - m[1][2]*m[2][0])
              + m[0][2]*(m[1][0]*m[2][1] - m[1][1]*m[2][0]);
    if (fabsf(det) < 1e-9f) return 0;
    float d[3] = { w[0] - t[0], w[1] - t[1], w[2] - t[2] };
    float inv[3][3] = {
        { m[1][1]*m[2][2] - m[1][2]*m[2][1], m[0][2]*m[2][1] - m[0][1]*m[2][2], m[0][1]*m[1][2] - m[0][2]*m[1][1] },
        { m[1][2]*m[2][0] - m[1][0]*m[2][2], m[0][0]*m[2][2] - m[0][2]*m[2][0], m[0][2]*m[1][0] - m[0][0]*m[1][2] },
        { m[1][0]*m[2][1] - m[1][1]*m[2][0], m[0][1]*m[2][0] - m[0][0]*m[2][1], m[0][0]*m[1][1] - m[0][1]*m[1][0] } };
    for (int r = 0; r < 3; r++) out[r] = (inv[r][0]*d[0] + inv[r][1]*d[1] + inv[r][2]*d[2]) / det;
    return 1;
}

void decal_add_object(int obj_slot, unsigned material, const float p[3], const float n_in[3])
{
    if (!enabled()) return;
    level_check();
    ObjectManager *mgr = objman_get_global();
    const GameObject *o = mgr ? objman_get(mgr, obj_slot) : NULL;
    if (!o) return;
    const DecalTemplate *t = template_for(material);
    if (!t) return;
    float lp[3];
    if (!world_to_local(o, p, lp)) return;
    float r2 = (t->w * 0.5f) * (t->w * 0.5f) + (t->h * 0.5f) * (t->h * 0.5f);
    /* 0x8c0546bc..0x8c0546ee: the local point against EVERY active object
     * hole, whose object it is not asked -- kept */
    for (int i = 0; i < DECAL_OBJ_POOL; i++) {
        if (!s_opool[i].active) continue;
        float dx = lp[0] - s_opool[i].centre[0], dy = lp[1] - s_opool[i].centre[1], dz = lp[2] - s_opool[i].centre[2];
        if (s_opool[i].r2 > dx*dx + dy*dy + dz*dz) return;
    }
    float corner[4][3];
    if (!quad_corners(t, p, n_in, corner)) return;
    ObjDecal *d = &s_opool[s_onext];
    int slot = s_onext;
    s_onext = (s_onext + 1) % DECAL_OBJ_POOL;                  /* G_8c14b090 */
    for (int q = 0; q < 4; q++) if (!world_to_local(o, corner[q], d->corner[q])) return;
    memcpy(d->centre, lp, sizeof d->centre);
    d->r2 = r2;
    d->slot = obj_slot; d->obj = o;
    d->u0 = t->u; d->v0 = t->v; d->uv = t->uv;
    d->active = 1;                                             /* +0x44 = 1, +0x45 = 255 */
    ring_clear(&s_opool[0].active, sizeof(ObjDecal), DECAL_OBJ_POOL, s_onext);
    if (getenv("HH_DECAL_TRACE"))
        fprintf(stderr, "[decal] Objekt-#%d auf '%s' Material %u bei (%.0f, %.0f, %.0f), lokal (%.0f, %.0f, %.0f)\n",
                slot, o->name, material & 0x3fu, p[0], p[1], p[2], lp[0], lp[1], lp[2]);
}

int decal_count(void)
{
    int n = 0;
    for (int i = 0; i < DECAL_POOL; i++) n += s_pool[i].active;
    for (int i = 0; i < DECAL_OBJ_POOL; i++) n += s_opool[i].active;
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
    {   /* (1465) FUN_8c0549d4 hands the header builder the surface word 0x40
         * (`auStack_1c[0] = 0x40`, like the font drawers (1463)): filter
         * bits clear = POINT sampling, bit 0x40 = NFOG.  HH_DECAL_FILTER_OLD=1
         * = old (texture default bilinear, fog state as left). */
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_DECAL_FILTER_OLD"); old = (e && e[0] == '1'); }
        if (!old) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glDisable(GL_FOG);
        }
    }
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    kmyPolygonOffset(-1.0f, -2.0f);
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
    /* (1100) the object holes, carried by their object's current frame;
     * a hidden object hides them, a freed or reused slot drops them */
    ObjectManager *mgr = objman_get_global();
    for (int i = 0; i < DECAL_OBJ_POOL; i++) {
        ObjDecal *d = &s_opool[i];
        if (!d->active) continue;
        const GameObject *o = mgr ? objman_get(mgr, d->slot) : NULL;
        if (o != d->obj) { d->active = 0; continue; }
        if (!(o->flags & OBJ_FLAG_VISIBLE)) continue;
        float w[4][3];
        for (int q = 0; q < 4; q++) obj_local_to_world(o, d->corner[q], w[q]);
        glTexCoord2f(d->u0,         d->v0);         glVertex3fv(w[0]);
        glTexCoord2f(d->u0 + d->uv, d->v0);         glVertex3fv(w[1]);
        glTexCoord2f(d->u0 + d->uv, d->v0 + d->uv); glVertex3fv(w[2]);
        glTexCoord2f(d->u0,         d->v0 + d->uv); glVertex3fv(w[3]);
    }
    glEnd();
    glPopAttrib();
}

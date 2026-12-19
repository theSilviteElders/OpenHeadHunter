/* glow_draw.c -- see glow_draw.h; the numbers are todo.md (1143)/(1144). */
#include "glow_draw.h"
#include "vfs.h"
#include "glow_pool.h"
#include "ahf_manager.h"
#include "pvr_texture.h"
#include "asset_index.h"

#include <GL/gl.h>
#include "kamui2.h"   /* (1632) kmyPolygonOffset */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    float plane[4];          /* n.P + D */
    float u[3], v[3];        /* the record's two UV axes */
    float c[3], r;           /* bounding sphere of the face's vertices */
    int   v0, nv;            /* into s_pos, strip order */
    int   s0, ns;            /* into s_strip */
} RecvFace;

static RecvFace *s_face;  static int s_nface, s_capface;
static float    *s_pos;   static int s_npos,  s_cappos;     /* 3 floats each */
static uint8_t  *s_strip; static int s_nstrip, s_capstrip;

void glow_recv_reset(void) { s_nface = s_npos = s_nstrip = 0; }
int  glow_recv_count(void) { return s_nface; }

static int grow(void **p, int *cap, int need, size_t sz)
{
    if (need <= *cap) return 1;
    int nc = *cap ? *cap * 2 : 256;
    while (nc < need) nc *= 2;
    void *q = realloc(*p, (size_t)nc * sz);
    if (!q) return 0;
    *p = q; *cap = nc;
    return 1;
}

/* The block as FUN_8c0b9790 reads it (asw_loader.c's asw_skip_lmap has the
 * byte-exact check): u16 n; per entry f32 plane[4], f32 U[3], f32 V[3],
 * u16 strips, u8 len[strips], u16 (vertex, uv, colour)[sum len],
 * u16 nidx, u16 idx[nidx].  The triples' first member is the object-local
 * POIN index of the strip corner -- the same convention as SIND. */
int glow_recv_add(const uint8_t *b, int len, const float *raw, int nraw)
{
    if (!b || len < 2 || !raw || nraw <= 0) return 0;
    int o = 0, kept = 0;
    uint16_t n; memcpy(&n, b, 2); o = 2;
    for (int e = 0; e < n; e++) {
        if (o + 42 > len) break;
        RecvFace f;
        memcpy(f.plane, b + o, 16); memcpy(f.u, b + o + 16, 12); memcpy(f.v, b + o + 28, 12);
        o += 40;
        uint16_t ns; memcpy(&ns, b + o, 2); o += 2;
        if (o + ns > len) break;
        const uint8_t *lens = b + o; o += ns;
        int nv = 0; for (int k = 0; k < ns; k++) nv += lens[k];
        if (o + nv * 6 + 2 > len) break;
        const uint8_t *tri = b + o; o += nv * 6;
        uint16_t ni; memcpy(&ni, b + o, 2); o += 2 + ni * 2;
        if (o > len) break;
        if (!grow((void **)&s_pos, &s_cappos, s_npos + nv, 3 * sizeof(float)) ||
            !grow((void **)&s_strip, &s_capstrip, s_nstrip + ns, 1) ||
            !grow((void **)&s_face, &s_capface, s_nface + 1, sizeof(RecvFace))) break;
        int ok = 1;
        f.v0 = s_npos; f.nv = nv; f.s0 = s_nstrip; f.ns = ns;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int k = 0; k < nv; k++) {
            uint16_t vi; memcpy(&vi, tri + 6 * k, 2);
            if (vi >= nraw) { ok = 0; break; }
            float *p = s_pos + 3 * (s_npos + k);
            memcpy(p, raw + 3 * vi, 3 * sizeof(float));
            for (int j = 0; j < 3; j++) { if (p[j] < lo[j]) lo[j] = p[j]; if (p[j] > hi[j]) hi[j] = p[j]; }
        }
        if (!ok || nv < 3) continue;
        f.r = 0.0f;
        for (int j = 0; j < 3; j++) { f.c[j] = 0.5f * (lo[j] + hi[j]); float h = 0.5f * (hi[j] - lo[j]); f.r += h * h; }
        f.r = sqrtf(f.r);
        memcpy(s_strip + s_nstrip, lens, ns);
        s_npos += nv; s_nstrip += ns;
        s_face[s_nface++] = f;
        kept++;
    }
    return kept;
}

/* The slot's texture: API[238] registered "LightMaps\<name>"; the file is
 * HEADHUNTER\TEXTURE\LIGHTMAPS\<name>.PVR in the mounted archive. */
static unsigned int lightmap_tex(int idx)
{
    static unsigned int tex[GLOW_LIGHTMAP_MAX];
    static char name[GLOW_LIGHTMAP_MAX][64];
    if (idx < 0 || idx >= GLOW_LIGHTMAP_MAX) return 0;
    const GlowLightmap *lm = glow_lightmap(idx);
    if (!lm || !lm->name[0]) return 0;
    if (tex[idx] && strcmp(name[idx], lm->name) == 0) return tex[idx];
    const char *nm = strrchr(lm->name, '\\'); nm = nm ? nm + 1 : lm->name;
    char path[256];
    snprintf(path, sizeof path, "HEADHUNTER\\TEXTURE\\LIGHTMAPS\\%s.PVR", nm);
    tex[idx] = 0;
    snprintf(name[idx], sizeof name[idx], "%s", lm->name);
    if (game_ahf_find_entry(path))
        tex[idx] = pvr_upload_texture((const unsigned char *)game_ahf_entry_data(), game_ahf_entry_size());
    else {
        /* the lightmaps live in HERO.AHF, not in the level's archive */
        char disk[1024];
        if (asset_index_find(path, disk, sizeof disk)) {
            FILE *fp = hh_fopen(disk, "rb");
            if (fp) {
                fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
                unsigned char *buf = (sz > 0) ? (unsigned char *)malloc((size_t)sz) : NULL;
                if (buf && fread(buf, 1, (size_t)sz, fp) == (size_t)sz)
                    tex[idx] = pvr_upload_texture(buf, (int)sz);
                free(buf);
                fclose(fp);
            }
        }
    }
    fprintf(stderr, "[glow] Lightmap %d '%s' -> Textur %u\n", idx, nm, tex[idx]);
    return tex[idx];
}

void glow_draw(void)
{
    static int on = -1, tr = -1;
    if (on < 0) { const char *e = getenv("HH_GLOW_DRAW"); on = !(e && e[0] == '0'); }
    if (tr < 0) tr = getenv("HH_GLOW_TRACE") ? 1 : 0;
    {   /* HH_GLOW_AT="<frame>:x:y:z": a glow slot at a fixed point from that
         * frame on, with the explosive props' API[239] values (radius 900,
         * uv 0.00075, value 255) -- a test, rewritten every frame */
        static int at = -2; static float ax, ay, az; static long fr = 0;
        if (at == -2) { const char *e = getenv("HH_GLOW_AT");
                        at = (e && sscanf(e, "%d:%f:%f:%f", &at, &ax, &ay, &az) == 4) ? at : -1; }
        if (at >= 0 && ++fr >= at) {
            static int lm = -1;
            if (lm < 0) lm = glow_lightmap_load("lightmap");
            GlowSlot g; memset(&g, 0, sizeof g);
            g.active = 1; g.lightmap = lm; g.obj = -1;
            g.pos[0] = ax; g.pos[1] = ay; g.pos[2] = az;
            g.radius = 900.0f; g.uv_scale = 0.00075f; g.value = 255.0f; g.life = 3;
            {   const char *e2 = getenv("HH_GLOW_SIZE");          /* "<radius>:<uv>" */
                float r2, u2; if (e2 && sscanf(e2, "%f:%f", &r2, &u2) == 2) { g.radius = r2; g.uv_scale = u2; } }
            glow_pool_write(GLOW_POOL_MAX - 1, &g);
            if (fr == at) fprintf(stderr, "[glow] HH_GLOW_AT: Platz %d bei (%.0f, %.0f, %.0f), Lightmap %d, %d Empfaenger\n",
                                  GLOW_POOL_MAX - 1, ax, ay, az, lm, s_nface);
        }
    }
    if (!on || s_nface == 0 || glow_pool_active_count() == 0) return;

    /* (1145) The polygon header FUN_8c095ba8 builds, from the lightmap
     * record's u16 at 0x8c248564 + i*16 (always 0x54, GLOW_LIGHTMAP_TYPE):
     *   TSP SRC = 4 (SRC_ALPHA); DST = (~f & 0x10) ? INV_SRC_ALPHA : ONE
     *       -> 0x54 has 0x10: DST = ONE, additive;
     *   fog bit 23 from f & 0x40 -> "no fog";  clamp UV = ~f & 3 -> both;
     *   filter = f & 0xc -> bilinear;  use alpha, shading MODULATE_ALPHA. */
    glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_CURRENT_BIT | GL_POLYGON_BIT);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);                            /* fog control 2 */
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);            /* DST = ONE, see above */
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    kmyPolygonOffset(-1.0f, -2.0f);

    unsigned col = glow_pool_color();             /* 0x80ffffff, goggles 0x8000ff00 */
    float cr = ((col >> 16) & 0xff) / 255.0f, cg = ((col >> 8) & 0xff) / 255.0f, cb = (col & 0xff) / 255.0f;
    int faces = 0;
    for (int i = 0; i < GLOW_POOL_MAX; i++) {
        const GlowSlot *s = glow_pool_slot(i);
        if (!s || !s->active || s->value <= 0.0f) continue;
        unsigned int tex = lightmap_tex(s->lightmap);
        if (!tex) continue;
        glBindTexture(GL_TEXTURE_2D, tex);
        /* the lightmap is one radial falloff, black at its rim: clamped, the
         * glow ends at uv 0/1 instead of tiling over the room */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        for (int fi = 0; fi < s_nface; fi++) {
            const RecvFace *f = &s_face[fi];
            float dx = s->pos[0] - f->c[0], dy = s->pos[1] - f->c[1], dz = s->pos[2] - f->c[2];
            float reach = s->radius + f->r;                     /* FUN_8c095ba8's sphere test */
            if (dx * dx + dy * dy + dz * dz > reach * reach) continue;
            GlowProjection pr;
            if (!glow_project(s, f->plane, &pr)) continue;
            glColor4f(cr, cg, cb, pr.alpha / 255.0f);
            int v = f->v0;
            for (int k = 0; k < f->ns; k++) {
                int n = s_strip[f->s0 + k];
                glBegin(GL_TRIANGLE_STRIP);
                for (int j = 0; j < n; j++, v++) {
                    float uv[2];
                    glow_project_uv(s, &pr, f->u, f->v, s_pos + 3 * v, uv);
                    glTexCoord2f(uv[0], uv[1]);
                    glVertex3fv(s_pos + 3 * v);
                }
                glEnd();
            }
            faces++;
        }
    }
    glPopAttrib();
    if (tr && faces) {
        static int n = 0;
        if (n++ % 15 == 0) fprintf(stderr, "[glow] %d Flaechen beleuchtet (von %d Empfaengern)\n", faces, s_nface);
    }
}

/* hud_sprite.c -- see hud_sprite.h. */

#include "hud_sprite.h"
#include "vfs.h"
#include "aob_loader.h"
#include "ahf_manager.h"
#include "pvr_texture.h"
#include "asset_index.h"

#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *find_entry_by_basename(const char *want)
{
    int wlen = (int)strlen(want);
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < wlen) continue;
        if (strcasecmp(p + plen - wlen, want) == 0) return p;
    }
    return NULL;
}

static unsigned int upload_bytes(const unsigned char *data, int len, int *additive)
{
    if (!data || len <= 0) return 0;
    unsigned int t = pvr_upload_texture(data, len);
    if (t && additive) *additive = !pvr_has_alpha(data, len);
    return t;
}

static unsigned int upload_named_texture(const char *texname, int *additive)
{
    if (!texname || !texname[0]) return 0;
    char want[160];
    snprintf(want, sizeof(want), "%s.pvr", texname);

    const char *p = find_entry_by_basename(want);
    if (p && game_ahf_find_entry(p)) {
        unsigned int t = upload_bytes((const unsigned char *)game_ahf_entry_data(),
                                      game_ahf_entry_size(), additive);
        if (t) return t;
    }

    /* Same reason as the model lookup above: IndicatorItem's TEXA frames are
     * the inventory icons under HEADHUNTER/TEXTURE/INGAMEMENU, which are not
     * in whatever level archive happens to be open. */
    char disk[1024];
    if (!asset_index_find(want, disk, sizeof(disk))) return 0;
    FILE *f = hh_fopen(disk, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (16 << 20)) { fclose(f); return 0; }
    unsigned char *buf = (unsigned char *)malloc((size_t)n);
    if (!buf) { fclose(f); return 0; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    unsigned int t = (got == (size_t)n) ? upload_bytes(buf, (int)n, additive) : 0;
    free(buf);
    return t;
}

void hud_sprite_free(HudSprite *sp)
{
    if (!sp) return;
    free(sp->verts);
    memset(sp, 0, sizeof(*sp));
}

int hud_sprite_load(HudSprite *sp, const char *basename)
{
    if (!sp || !basename) return 0;
    hud_sprite_free(sp);
    snprintf(sp->name, sizeof(sp->name), "%s", basename);

    char want[160];
    snprintf(want, sizeof(want), "%s.aob", basename);

    AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
    if (!m) return 0;

    /* The archive that is open first -- level-local widgets live there. The
     * shared ones (Hud\Interact, IngameMenu\Indicator*) sit in HEADHUNTER.AHF
     * and are needed while a LEVEL archive is loaded, so fall through to the
     * on-disk index rather than reporting them missing. Same class of problem
     * as the cross-archive texture lookup in sdk/impl/kamui2.c. */
    int loaded = 0;
    const char *found = find_entry_by_basename(want);
    /* (405) "geladen" heisst hier weiterhin "mit Geometrie" -- sonst
     * uebersprungen wir den Plattenrueckfall darunter fuer eine Datei, aus
     * der ohnehin kein Sprite wird. */
    if (found) loaded = aob_load(found, m) && m->vertex_count > 0;
    if (!loaded) {
        char disk[1024];
        if (asset_index_find(want, disk, sizeof(disk)))
            loaded = aob_load_disk(disk, m) && m->vertex_count > 0;
    }
    if (!loaded) { aob_morph_free(m); free(m); return 0; }

    /* Worst case: every strip corner becomes its own triangle fan step. */
    int cap = 0;
    for (int si = 0; si < m->surface_count; si++) cap += m->surf_idx_count[si] * 3;
    if (cap <= 0) { aob_morph_free(m); free(m); return 0; }

    sp->verts = (HudSpriteVert *)calloc((size_t)cap, sizeof(HudSpriteVert));
    if (!sp->verts) { aob_morph_free(m); free(m); return 0; }

    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;

    /* (1543) more than one distinct texture name -> one segment per surface */
    static int mt_old = -1;
    if (mt_old < 0) { const char *e = getenv("HH_HUD_MULTITEX_OLD"); mt_old = (e && e[0] == '1'); }
    int multi = 0;
    if (!mt_old) {
        const char *first = NULL;
        for (int si = 0; si < m->surface_count; si++) {
            const char *tn = m->surf_texture[si];
            if (m->surf_idx_count[si] <= 0 || !tn[0]) continue;
            if (!first) first = tn;
            else if (strcasecmp(first, tn) != 0) { multi = 1; break; }
        }
    }

    for (int si = 0; si < m->surface_count; si++) {
        int base    = m->surf_idx_start[si];
        int corners = m->surf_idx_count[si];
        if (corners <= 0) continue;
        int seg_start = sp->count;
        if (!sp->tex) {
            sp->tex = upload_named_texture(m->surf_texture[si], &sp->additive);
            /* (735) Die Mischart steht im MODELL, nicht in der Textur:
             * `ADDI` ist die Grundwahrheit (aob_loader.h, `surf_additive`,
             * aus dem echten Tag; 4118 der 10443 Dateien tragen es). Die
             * Vorgabe von `upload_named_texture` -- "die Textur hat keinen
             * Alphakanal, also additiv" -- ist nur eine Heuristik, und sie
             * hat die CHECKPOINTS-Leiste rosa gemacht: `CHECKPOINT.PVR` ist
             * ein deckend ROTES 16x16-Feld ohne Alpha, additiv ueber den
             * blauen Hintergrund gibt das Magenta. Weder `CHECKPOINT_ON`
             * noch `_OFF` tragen `ADDI`. */
            sp->additive = m->surf_additive[si] ? 1 : 0;
            sp->filter   = m->surf_filter[si] ? 1 : 0;    /* (737) FILT/BILI */
        }
        if (sp->frame_count == 0) {
            int ti = m->surf_texa[si];
            if (ti >= 0 && ti < m->texa_anim_count) {
                const AOBTexAnim *a = &m->texa_anims[ti];
                snprintf(sp->anim_name, sizeof(sp->anim_name), "%s", a->name);
                sp->frame_count = a->frame_count;
                if (sp->frame_count > HUD_SPRITE_MAX_FRAMES)
                    sp->frame_count = HUD_SPRITE_MAX_FRAMES;
                for (int k = 0; k < sp->frame_count; k++)
                    snprintf(sp->frame_names[k], sizeof(sp->frame_names[k]),
                             "%s", a->frames[k]);
                sp->seq_len = a->seq_len;
                if (sp->seq_len > HUD_SPRITE_MAX_SEQ) sp->seq_len = HUD_SPRITE_MAX_SEQ;
                for (int k = 0; k < sp->seq_len; k++) sp->seq[k] = a->seq[k];
            }
        }

        /* Walk the surface's own strips. A surface with no recorded strip
         * split is one strip covering all its corners -- the same reading
         * aob_loader's renderer uses. */
        int nstrips = m->surf_strip_count[si];
        int off = 0;
        for (int k = 0; k < (nstrips > 0 ? nstrips : 1); k++) {
            int slen = (nstrips > 0) ? m->surf_strip_lens[si][k] : corners;
            if (slen <= 0 || off + slen > corners) break;

            for (int t = 0; t + 2 < slen; t++) {
                /* PowerVR strips: odd triangles are wound the other way. */
                int order[3] = { t, t + 1, t + 2 };
                if (t & 1) { order[1] = t + 2; order[2] = t + 1; }
                int bad = 0;
                HudSpriteVert tri[3];
                for (int c = 0; c < 3; c++) {
                    int idx = base + off + order[c];
                    int vi  = m->indices[idx];
                    if (vi < 0 || vi >= m->vertex_count) { bad = 1; break; }
                    tri[c].x = m->vertices[vi].x;
                    tri[c].y = m->vertices[vi].y;
                    tri[c].u = tri[c].v = 0.0f;
                    int ui = m->uv_indices[idx];
                    if (ui >= 0 && ui < m->uv_count) {
                        tri[c].u = m->uvs[ui].u;
                        tri[c].v = m->uvs[ui].v;
                    }
                    int ai = m->argb_indices[idx];
                    uint32_t col = (m->has_explicit_argb && ai >= 0 && ai < m->argb_count)
                                 ? m->argb_table[ai] : m->surf_argb[si];
                    tri[c].a = (unsigned char)((col >> 24) & 0xFF);
                    tri[c].al = (unsigned char)AOB_SURF_ALPHA(m, si);   /* (926) ALPA */
                    tri[c].r = (unsigned char)((col >> 16) & 0xFF);
                    tri[c].g = (unsigned char)((col >>  8) & 0xFF);
                    tri[c].b = (unsigned char)( col        & 0xFF);
                }
                if (bad) continue;
                for (int c = 0; c < 3; c++) {
                    if (sp->count >= cap) break;
                    sp->verts[sp->count++] = tri[c];
                    if (tri[c].x < minx) minx = tri[c].x;
                    if (tri[c].x > maxx) maxx = tri[c].x;
                    if (tri[c].y < miny) miny = tri[c].y;
                    if (tri[c].y > maxy) maxy = tri[c].y;
                }
            }
            off += slen;
        }
        if (multi && sp->nseg < HUD_SPRITE_MAX_SEGS && sp->count > seg_start) {
            int k = sp->nseg++;
            sp->seg[k].start = seg_start;
            sp->seg[k].count = sp->count - seg_start;
            sp->seg[k].tex = 0;
            /* a texture already uploaded under the same name is reused */
            for (int j = 0; j < k; j++)
                if (sp->seg[j].tex && strcasecmp(m->surf_texture[sp->seg[j].filter >> 8], m->surf_texture[si]) == 0) {
                    sp->seg[k].tex = sp->seg[j].tex; break; }
            if (!sp->seg[k].tex && m->surf_texture[si][0]) {
                int add = 0;
                sp->seg[k].tex = upload_named_texture(m->surf_texture[si], &add);
            }
            if (!sp->seg[k].tex) sp->seg[k].tex = sp->tex;   /* old fallback */
            sp->seg[k].additive = m->surf_additive[si] ? 1 : 0;
            /* low bit: FILT; bits 8+: the surface index, for the name reuse above */
            sp->seg[k].filter = (m->surf_filter[si] ? 1 : 0) | (si << 8);
        }
    }
    aob_morph_free(m); free(m);

    if (sp->count < 3) { hud_sprite_free(sp); return 0; }

    sp->hw = (maxx - minx) * 0.5f;
    sp->hh = (maxy - miny) * 0.5f;
    /* Re-centre on the model's own bounding box so a widget authored off the
     * origin still lands where the caller asks for it. */
    float cx = (maxx + minx) * 0.5f, cy = (maxy + miny) * 0.5f;
    for (int i = 0; i < sp->count; i++) { sp->verts[i].x -= cx; sp->verts[i].y -= cy; }
    sp->ox = cx; sp->oy = cy;

    sp->ok = 1;
    return 1;
}

static int draw_geometry(const HudSprite *sp, float cx, float cy, float scale,
                         unsigned int argb, unsigned int tex, int additive);

int hud_sprite_draw_frame(HudSprite *sp, float cx, float cy, float scale,
                          unsigned int argb, int idx, const char **out_name)
{
    if (out_name) *out_name = NULL;
    if (!sp || !sp->ok) return 0;
    if (sp->frame_count <= 0) return hud_sprite_draw(sp, cx, cy, scale, argb);

    /* The DC writes a raw index; the sequence list is the indirection when the
     * block has one (AOBTexAnim.flag 1 = index-selected, see aob_loader.h). */
    int f;
    if (sp->seq_len > 0) {
        int si = idx % sp->seq_len; if (si < 0) si += sp->seq_len;
        f = sp->seq[si];
    } else {
        f = idx % sp->frame_count; if (f < 0) f += sp->frame_count;
    }
    if (f < 0 || f >= sp->frame_count) f = 0;

    if (!sp->frame_tried[f]) {
        sp->frame_tried[f] = 1;
        int add = 0;
        sp->frame_tex[f] = upload_named_texture(sp->frame_names[f], &add);
    }
    if (out_name) *out_name = sp->frame_names[f];
    return draw_geometry(sp, cx, cy, scale, argb, sp->frame_tex[f], 0);
}

int hud_sprite_draw(const HudSprite *sp, float cx, float cy, float scale,
                    unsigned int argb)
{
    if (sp && sp->ok && sp->nseg > 1) {   /* (1543) one texture per surface */
        HudSprite part = *sp;
        GLint src = GL_SRC_ALPHA, dst = GL_ONE_MINUS_SRC_ALPHA;
        glGetIntegerv(GL_BLEND_SRC, &src); glGetIntegerv(GL_BLEND_DST, &dst);
        int any = 0;
        part.nseg = 0;
        for (int k = 0; k < sp->nseg; k++) {
            part.verts  = sp->verts + sp->seg[k].start;
            part.count  = sp->seg[k].count;
            part.filter = sp->seg[k].filter & 1;
            if (part.count < 3) continue;
            any |= draw_geometry(&part, cx, cy, scale, argb, sp->seg[k].tex, sp->seg[k].additive);
            glBlendFunc((GLenum)src, (GLenum)dst);   /* additive must not leak */
        }
        return any;
    }
    return draw_geometry(sp, cx, cy, scale, argb, sp->tex, sp->additive);
}

void hud_sprite_bind_filter(int bilinear)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_HUD_FILTER_OLD"); old = (e && e[0] == '1'); }
    if (old) return;
    GLint f = bilinear ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
}

static int draw_geometry(const HudSprite *sp, float cx, float cy, float scale,
                         unsigned int argb, unsigned int tex, int additive)
{
    if (!sp || !sp->ok || sp->count < 3) return 0;

    float ma = (float)((argb >> 24) & 0xFF) / 255.0f;
    float mr = (float)((argb >> 16) & 0xFF) / 255.0f;
    float mg = (float)((argb >>  8) & 0xFF) / 255.0f;
    float mb = (float)( argb        & 0xFF) / 255.0f;

    if (tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        /* (737) Die Abtastung steht im FILT-Tag; ohne Tag ist Punkt die
         * Vorgabe (aob_loader.h).  Die Parameter haengen am Texturobjekt,
         * das Setzen beim Binden ist also idempotent. */
        {   GLint f = sp->filter ? GL_LINEAR : GL_NEAREST;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        }
        if (additive) glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }

    /* (1577) Kantengleichstand: Der Port vergroessert das DC-Bild 1,5-fach,
     * eine Kante auf einer DC-Pixelgrenze (ganzzahlig) landet dann genau auf
     * einer Pixelmitte (n + 0,5).  GL zeichnet diese Zeile mit dem
     * KANTENwert der UV -- bei 5060HZ' TESTPIC v = 208/256, mit GL_NEAREST
     * Texel 208 = die weisse Zeile unter dem Bild (weisser Strich).  Auf der
     * DC (1:1) liegt die Kante ZWISCHEN zwei Pixeln.  1/64 Pixel nach oben
     * links laesst untere/rechte Gleichstaende draussen, obere/linke drin.
     * HH_HUD_EDGE_OLD=1 = alt. */
    static float edge_eps = -1.0f;
    if (edge_eps < 0.0f) { const char *e = getenv("HH_HUD_EDGE_OLD"); edge_eps = (e && e[0] == '1') ? 0.0f : 1.0f / 64.0f; }
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < sp->count; i++) {
        const HudSpriteVert *v = &sp->verts[i];
        float al = (float)(sp->alpa_set ? sp->alpa_value : v->al) / 255.0f;   /* (926) */
        glColor4f((float)v->r / 255.0f * mr, (float)v->g / 255.0f * mg,
                  (float)v->b / 255.0f * mb, (float)v->a / 255.0f * ma * al);
        glTexCoord2f(v->u, v->v);
        /* Model Y is up, screen Y is down. */
        glVertex2f(cx + v->x * scale - edge_eps, cy - v->y * scale - edge_eps);
    }
    glEnd();

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Grouped load -- see hud_sprite.h.                                    */

unsigned int hud_sprite_named_texture(const char *texname)
{
    int add = 0;
    return upload_named_texture(texname, &add);
}

void hud_sprite_free_groups(HudSpriteGroups *g)
{
    if (!g) return;
    for (int i = 0; i < g->ngroups; i++) free(g->group[i].verts);
    free(g->uv);
    free(g->uvan_blob);   /* (865) */
    memset(g, 0, sizeof(*g));
}

int hud_sprite_load_groups(HudSpriteGroups *g, const char *basename)
{
    if (!g || !basename) return 0;
    hud_sprite_free_groups(g);
    snprintf(g->name, sizeof(g->name), "%s", basename);

    char want[160];
    snprintf(want, sizeof(want), "%s.aob", basename);

    AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
    if (!m) return 0;

    int loaded = 0;
    const char *found = find_entry_by_basename(want);
    if (found) loaded = aob_load(found, m) && m->vertex_count > 0;
    if (!loaded) {
        char disk[1024];
        if (asset_index_find(want, disk, sizeof(disk)))
            loaded = aob_load_disk(disk, m) && m->vertex_count > 0;
    }
    if (!loaded) { aob_morph_free(m); free(m); return 0; }

    if (m->uv_count > 0) {
        g->uv = (float *)calloc((size_t)m->uv_count * 2, sizeof(float));
        if (g->uv) {
            for (int i = 0; i < m->uv_count; i++) {
                g->uv[i * 2 + 0] = m->uvs[i].u;
                g->uv[i * 2 + 1] = m->uvs[i].v;
            }
            g->uv_count = m->uv_count;
        }
    }

    for (int si = 0; si < m->surface_count && g->ngroups < HUD_SPRITE_MAX_GROUPS; si++) {
        int base    = m->surf_idx_start[si];
        int corners = m->surf_idx_count[si];
        if (corners <= 0) continue;

        /* The surface's own UV window. SIND carries a global UV index per
         * corner; the DC's sub-object arrays are local, so subtracting the
         * window's start recovers the local slot. */
        int uvmin = -1, uvmax = -1;
        for (int c = 0; c < corners; c++) {
            int ui = m->uv_indices[base + c];
            if (ui < 0 || ui >= m->uv_count) continue;
            if (uvmin < 0 || ui < uvmin) uvmin = ui;
            if (uvmax < 0 || ui > uvmax) uvmax = ui;
        }

        HudSpriteGroup *grp = &g->group[g->ngroups];
        grp->uv_base = (uvmin < 0) ? 0 : uvmin;
        grp->uv_span = (uvmax < 0) ? 0 : (uvmax - uvmin + 1);
        snprintf(grp->texname, sizeof(grp->texname), "%s", m->surf_texture[si]);
        {   /* (864) the sub-object that owns the surface */
            int on = m->surf_obj_node[si];
            snprintf(grp->objname, sizeof(grp->objname), "%s",
                     (on >= 0 && on < m->node_count) ? m->nodes[on].name : "");
        }
        grp->tex = upload_named_texture(m->surf_texture[si], &grp->additive);
        grp->additive = m->surf_additive[si] ? 1 : 0;   /* (735) ADDI entscheidet */
        grp->filter   = m->surf_filter[si] ? 1 : 0;     /* (1464) FILT/BILI */

        int cap = corners * 3;
        grp->verts = (HudSpriteGVert *)calloc((size_t)cap, sizeof(HudSpriteGVert));
        if (!grp->verts) continue;

        int nstrips = m->surf_strip_count[si];
        int off = 0;
        for (int k = 0; k < (nstrips > 0 ? nstrips : 1); k++) {
            int slen = (nstrips > 0) ? m->surf_strip_lens[si][k] : corners;
            if (slen <= 0 || off + slen > corners) break;

            for (int t = 0; t + 2 < slen; t++) {
                int order[3] = { t, t + 1, t + 2 };
                if (t & 1) { order[1] = t + 2; order[2] = t + 1; }
                HudSpriteGVert tri[3];
                int bad = 0;
                for (int c = 0; c < 3; c++) {
                    int idx = base + off + order[c];
                    int vi  = m->indices[idx];
                    if (vi < 0 || vi >= m->vertex_count) { bad = 1; break; }
                    tri[c].x = m->vertices[vi].x;
                    tri[c].y = m->vertices[vi].y;
                    tri[c].z = m->vertices[vi].z;
                    tri[c].u = tri[c].v = 0.0f;
                    tri[c].uvslot = -1;
                    int ui = m->uv_indices[idx];
                    if (ui >= 0 && ui < m->uv_count) {
                        tri[c].u = m->uvs[ui].u;
                        tri[c].v = m->uvs[ui].v;
                        tri[c].uvslot = ui - grp->uv_base;
                    }
                    int ai = m->argb_indices[idx];
                    uint32_t col = (m->has_explicit_argb && ai >= 0 && ai < m->argb_count)
                                 ? m->argb_table[ai] : m->surf_argb[si];
                    tri[c].a = (unsigned char)((((col >> 24) & 0xFF) * AOB_SURF_ALPHA(m, si)) / 255u);   /* (926) ALPA, eingebacken */
                    tri[c].r = (unsigned char)((col >> 16) & 0xFF);
                    tri[c].g = (unsigned char)((col >>  8) & 0xFF);
                    tri[c].b = (unsigned char)( col        & 0xFF);
                }
                if (bad) continue;
                for (int c = 0; c < 3; c++) {
                    if (grp->count >= cap) break;
                    grp->verts[grp->count++] = tri[c];
                }
            }
            off += slen;
        }

        if (grp->count < 3) { free(grp->verts); memset(grp, 0, sizeof(*grp)); continue; }
        g->ngroups++;
    }
    /* (865) take the UVAN blocks along before the model goes */
    g->uvan_count = m->uvan_count;
    memcpy(g->uvan, m->uvan, sizeof(g->uvan));
    g->uvan_blob = m->uvan_blob; m->uvan_blob = NULL;
    aob_morph_free(m); free(m);

    if (g->ngroups == 0) { hud_sprite_free_groups(g); return 0; }
    g->ok = 1;
    return 1;
}

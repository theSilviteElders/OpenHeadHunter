/* hud_sprite.h -- one 2D HUD widget loaded from its own `.AOB`.
 *
 * The DC builds every 2D HUD element through a single shared constructor,
 * `FUN_8c09934a`, fed by `FUN_8c0a1914(<folder>, <name>)`: the radar's six
 * sprites, the eight indicator slots (`IngameMenu\IndicatorItem`,
 * `IngameMenu\IndicatorBG`) and the look-at marker (`Hud\Interact`,
 * `Hud\Use_bg`) all come out of the same call, and all of them ship as real
 * `.AOB` models carrying a `2DOB` tag -- geometry plus per-vertex ARGB, no
 * texture in the cases used here. This module is that shared piece for the
 * port: load one such model by basename out of the archive that is open, and
 * draw it at a screen position with a scale and a colour.
 *
 * `src/hud_radar.c` predates this and keeps its own private copy of the same
 * loading logic. That duplication is deliberate for now: the radar's version
 * is visually validated and the regression sweep is not something to start
 * unasked, so it is left alone rather than refactored underneath it. Folding
 * it onto this module is a follow-up, noted in todo.md.
 */

#ifndef HH_HUD_SPRITE_H
#define HH_HUD_SPRITE_H

typedef struct {
    float         x, y;      /* model units, origin-centred */
    float         u, v;
    unsigned char r, g, b, a;
    unsigned char al;        /* (926) ALPA des Unterobjekts, getrennt gehalten */
} HudSpriteVert;

#define HUD_SPRITE_MAX_FRAMES 72
#define HUD_SPRITE_MAX_SEQ    256

typedef struct {
    HudSpriteVert *verts;    /* flattened triangles */
    int            count;
    unsigned int   tex;      /* 0 when the model names no plain texture */
    int            additive; /* (735) aus dem ADDI-Tag des Modells */
    /* (737) Die Abtastung, aus dem `FILT`-Tag (aob_loader.h, `surf_filter`):
     * 1 = BILI (bilinear), 0 = NONE/kein Tag (Punktabtastung).  Die
     * Weltrenderer geben sie seit (51) ueber `kmySetTextureFilter()`
     * weiter; die HUD-Sprites binden ihre Textur selbst und haben sie
     * bisher ignoriert. */
    int            filter;
    float          hw, hh;   /* half extents in model units */
    /* (848) Der beim Laden abgezogene Huellenmittelpunkt. Wer die
     * eingebaute Lage braucht (die Stanzteile liegen alle auf (0, 0) und
     * tragen ihren Platz selbst), zeichnet um (ox, oy) versetzt. */
    float          ox, oy;
    int            ok;
    /* (926) alpa_set != 0: alpa_value ersetzt das ALPA aller Unterobjekte
     * beim Zeichnen -- so wie der Starttor-Takt (918) das Byte im Modell
     * UEBERSCHREIBT. Genullt = kein Ersatz, also auch fuer HudSprites, die
     * nicht durch hud_sprite_load() gehen. */
    int            alpa_set, alpa_value;
    char           name[64];

    /* (1543) Models whose surfaces name DIFFERENT textures (5060HZ's option
     * screens: hz_bg1 + hz_txt1 + hz_txt_<lang>) used to draw every triangle
     * with the first surface's texture, so the text quads sampled the
     * background and came out black.  nseg > 1: one run of `verts` per
     * surface with its own texture; hud_sprite_draw() binds each.  Surfaces
     * without a texture name keep the old fallback (the sprite's `tex`).
     * HH_HUD_MULTITEX_OLD=1 = the old single-texture way. */
#define HUD_SPRITE_MAX_SEGS 8
    int            nseg;
    struct { int start, count; unsigned int tex; int additive, filter; } seg[HUD_SPRITE_MAX_SEGS];

    /* The model's first TEXA block, when it has one.  `IngameMenu\IndicatorItem`
     * carries one named `InvItems` whose frames are every inventory icon --
     * which is what makes an "indicator" an item icon rather than a shape.
     * Uploaded lazily, one texture per frame actually asked for. */
    char           anim_name[64];
    int            frame_count;
    char           frame_names[HUD_SPRITE_MAX_FRAMES][64];
    unsigned int   frame_tex[HUD_SPRITE_MAX_FRAMES];
    unsigned char  frame_tried[HUD_SPRITE_MAX_FRAMES];
    int            seq_len;
    unsigned short seq[HUD_SPRITE_MAX_SEQ];
} HudSprite;

/* Looks for `<basename>.aob` by basename inside the currently open archive,
 * so the per-level folder prefix does not matter -- the same match rule
 * hud_radar.c uses. Returns 1 on success. Safe to call on an already-loaded
 * sprite (it frees first). */
int  hud_sprite_load(HudSprite *sp, const char *basename);
void hud_sprite_cola_tick(void);   /* (1903) once a picture: the models' colour animation */
void hud_sprite_free(HudSprite *sp);

/* Draws centred on (cx, cy) in whatever 2D pixel space the caller has set up,
 * with `scale` mapping model units to pixels. `argb` modulates the model's own
 * per-vertex colour; pass 0xFFFFFFFF for none. Blending and GL state are the
 * caller's to set. Returns 0 if the sprite has no geometry, so a caller can
 * fall back. */
int  hud_sprite_draw(const HudSprite *sp, float cx, float cy, float scale,
                     unsigned int argb);

/* Same, but picking frame `idx` out of the model's TEXA animation instead of
 * its plain texture -- the DC selects the frame by writing the index into the
 * widget (`FUN_8c0822cc`, 0x8c082494). Falls back to hud_sprite_draw() when
 * the model has no animation. `out_name`, if given, receives the resolved
 * frame's texture name so a measurement can print WHICH icon was chosen. */
int  hud_sprite_draw_frame(HudSprite *sp, float cx, float cy, float scale,
                           unsigned int argb, int idx,
                           const char **out_name);

/* ------------------------------------------------------------------ */
/* Grouped load -- one entry per SURFACE, coordinates left ALONE        */
/*                                                                      */
/* hud_sprite_load() above flattens every surface into one triangle     */
/* soup and re-centres it on its bounding box. That is right for a      */
/* single icon and wrong for a widget whose surfaces are laid out       */
/* RELATIVE TO EACH OTHER and driven independently: the skill-point     */
/* odometer (`Hud\counter_skillpoint`) is eight digit quads sitting    */
/* 17 model units apart, each of which gets its own UV offset every     */
/* frame. Re-centring would collapse them onto one spot; a single       */
/* vertex list would lose which corner belongs to which digit.          */
/*                                                                      */
/* So this variant keeps the surfaces apart, keeps the model's own      */
/* coordinates, and records for every corner which of its surface's own */
/* UV entries it came from (`uvslot`) -- exactly the index the DC's     */
/* FUN_8c048fc8 uses when it rewrites `subobj[slot].uv[i] = base[i] +   */
/* delta`. */

#include "aob_loader.h"   /* (865) AobUvAnim */

#define HUD_SPRITE_MAX_GROUPS 24

typedef struct {
    float         x, y, u, v;
    float         z;         /* (864) raw model z, for models laid out in XZ */
    unsigned char r, g, b, a;
    int           uvslot;    /* corner's UV index within its own surface */
} HudSpriteGVert;

typedef struct {
    HudSpriteGVert *verts;
    int             count;
    unsigned int    tex;
    int             additive;
    int             filter;      /* (1464) FILT/BILI of the surface: 1 = bilinear, 0 = point */
    int             uv_base;     /* lowest UV index this surface references */
    int             uv_span;     /* how many distinct UV entries it uses */
    char            texname[64];
    char            objname[64];  /* (864) owning OBJS sub-object, "" if none */
} HudSpriteGroup;

typedef struct {
    HudSpriteGroup group[HUD_SPRITE_MAX_GROUPS];
    int            ngroups;
    int            ok;
    /* The model's raw UV table, kept because a caller that re-drives UVs
     * needs the untouched originals to add its delta to. */
    float         *uv;           /* uv[2*i], uv[2*i+1] */
    int            uv_count;
    char           name[64];
    /* (865) the model's UVAN blocks, blob moved out of the AOBModel before
     * it is freed. A corner's global UV index is uv_base + uvslot. */
    int            uvan_count;
    AobUvAnim      uvan[AOB_MAX_UVAN];
    uint8_t       *uvan_blob;
} HudSpriteGroups;

int  hud_sprite_load_groups(HudSpriteGroups *g, const char *basename);
void hud_sprite_free_groups(HudSpriteGroups *g);
/* (1746) a texture by name, for a caller that swaps group[].tex itself */
unsigned int hud_sprite_named_texture(const char *texname);

/* FUN_8c0c57ec: a model as a screen figure at (320, 240) + (px, py), model
 * y up (697); `skip` draws nothing.  Lives in bankhack_ui.c; (1323) the bomb
 * timer uses it too.  Only from inside an overlay hook. */
void hud_model_2d(const HudSpriteGroups *m, float px, float py, unsigned argb, int skip);
void hud_model_2d_scaled(const HudSpriteGroups *m, float px, float py, float k, unsigned argb);

/* (1464) Set the sampling of the texture bound right now from a surface's
 * FILT tag (1 = BILI, 0 = point, the default without a tag -- (737)).  The
 * grouped HUD drawers and the map/pause-menu surfaces bind uploaded textures
 * whose own default is bilinear (pvr_texture.c).  HH_HUD_FILTER_OLD=1 = old
 * (leave the texture as it is). */
void hud_sprite_bind_filter(int bilinear);

#endif /* HH_HUD_SPRITE_H */

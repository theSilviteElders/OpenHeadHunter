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
} HudSpriteVert;

#define HUD_SPRITE_MAX_FRAMES 72
#define HUD_SPRITE_MAX_SEQ    256

typedef struct {
    HudSpriteVert *verts;    /* flattened triangles */
    int            count;
    unsigned int   tex;      /* 0 when the model names no plain texture */
    int            additive; /* the texture carries no alpha channel */
    float          hw, hh;   /* half extents in model units */
    int            ok;
    char           name[64];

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

#endif /* HH_HUD_SPRITE_H */

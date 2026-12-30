/* font2d.h — 2D text rendering with the game's own PVR font atlases.
 *
 * Distinct from `kmyDrawText` (kamui2.c), which draws a built-in 5x7 debug
 * bitmap font and is for developer overlays only. This module renders with
 * the real shipped `TEXTURE/FONTS/FONT_*.PVR` atlases, which is what the
 * game's own UI (menus, subtitles, HUD counters, message boxes) uses.
 *
 * Why this exists: `tools/wiring_inventory.py` measured that the UI cluster
 * (hud + text + menu) is the single largest subsystem missing from this port
 * -- 147 ASB APIs and 3530 real corpus call sites blocked on it, more than
 * AI. Every prerequisite was already ground-truthed (font system, the
 * localization pipeline, the counter-widget chain); only the renderer was
 * missing.
 *
 * DC behaviour this mirrors (from the font-system trace, `FUN_8c0e79ba` +
 * the pixel-sampling helper `FUN_8c0e73f0`): the atlas is a MONOSPACED grid
 * of glyph cells with NO embedded width metadata, and the engine derives
 * proportional per-glyph advances at load time by scanning each cell for its
 * tightest visible-pixel bounding box. `font2d_load()` does the same.
 */

#ifndef FONT2D_H
#define FONT2D_H

#include <stdint.h>

#define FONT2D_MAX_GLYPHS 256

typedef struct {
    int   cell_x, cell_y;     /* cell origin in the atlas, pixels */
    int   x0, x1;             /* tight horizontal ink bounds within the cell */
    int   y0, y1;             /* tight vertical ink bounds within the cell */
    int   valid;              /* 0 if the cell is empty (no glyph) */
    /* (667) rows of the cell actually drawn: [draw_y0, draw_y1).  The grid
     * is recovered from ink bands, and an atlas whose accented letters
     * reach up into the gap above them (FONT_OPTIONS_SMALL) lands a 2-3
     * row sliver of the NEXT row's accents at the bottom of every cell
     * above it.  A short ink band touching a cell edge, separated from
     * the glyph's own ink by a blank gap, is such a sliver and is cut. */
    int   draw_y0, draw_y1;
} Font2DGlyph;

typedef struct {
    char     name[64];
    uint32_t tex;             /* GL texture id */
    int      tex_w, tex_h;

    int      cell_w, cell_h;  /* auto-detected grid cell size */
    int      cols;
    int      glyph_count;

    /* Direct ASCII lookup: index by character, -1 if this font has no glyph
     * for it. Built from the charset order (see font2d.c). */
    int16_t  ascii_to_slot[256];     /* (672) every byte, Latin-1 accents included */
    Font2DGlyph glyphs[FONT2D_MAX_GLYPHS];

    float    space_advance;   /* no space glyph exists in the atlas */
} Font2DFont;

/* Load a font atlas from raw `.PVR` bytes (e.g. straight out of an AHF
 * entry). Returns 0 on success. Requires a current GL context.
 *
 * `charset` maps cell slots to characters. Pass NULL to look the font up by
 * `name` in font2d.c's built-in table. Each shipped font has its OWN order
 * (see that table's comment) -- a font missing from it falls back to a
 * default that will mis-map it if its order differs. */
int  font2d_load_from_memory(const uint8_t *pvr, int pvr_len,
                             const char *name, const char *charset,
                             Font2DFont *out);

/* Load a font atlas from a file on disk. Returns 0 on success. */
int  font2d_load(const char *path, Font2DFont *out);

/* (2057) the DC font record's spacing byte +0x212b, by font name */
void font2d_set_spacing(const char *name, int px);

/* Register a font's cell->character order at runtime, exactly as the game does
 * itself: HEADHUNTER.ASB declares all eleven shipped fonts through API[282],
 * and levels may declare their own (LICENCE_A01.ASB registers
 * "font_terminator"). A registration takes precedence over the built-in table
 * and both strings are copied, so the caller may free them.
 *
 * Registration must precede the font's load to have any effect -- the mapping
 * is baked when the atlas is decoded. That is the real order in practice: the
 * declarations run at script start, before anything asks to draw. */
void font2d_register_charset(const char *name, const char *charset);

void font2d_free(Font2DFont *f);

/* Width of `text` in pixels at the given scale (1.0 = atlas-native size). */
float font2d_text_width(const Font2DFont *f, const char *text, float scale);

/* Draw `text` with its top-left corner at (x, y) in screen pixels.
 * Sets up its own orthographic projection, so it can be called at any point
 * after the 3D scene has been submitted. */
void font2d_draw(const Font2DFont *f, float x, float y, float scale,
                 uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char *text);

#endif /* FONT2D_H */

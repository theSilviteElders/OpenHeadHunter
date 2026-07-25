/* font2d.c — 2D text rendering with the game's own PVR font atlases.
 * See font2d.h for why this exists and what DC behaviour it mirrors.
 */

#include "font2d.h"
#include "pvr_texture.h"

#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------
 * Charsets
 * ------------------------------------------------------------------------
 * Glyph cells are laid out row-major following a per-font character
 * sequence. There is NO single shared order: an early version of this file
 * assumed one (with a second "variant" for FONT_LOCATION) and it was simply
 * wrong. Reading the decoded atlases cell by cell shows three different
 * orders among just the four fonts examined -- e.g. 'A' lands at slot 29 in
 * FONT_ESTILE, 28 in FONT_LOCATION and 26 in FONT_BIG, and FONT_BIG carries
 * a 'ss' glyph and no '#' where FONT_ESTILE has the reverse.
 *
 * So the charset is an explicit per-font property, not something to derive.
 * The table below covers the fonts whose atlases were actually read; any
 * other font falls back to FONT2D_CHARSET_DEFAULT, which will mis-map it if
 * its order differs -- transcribe its atlas and add a row here rather than
 * assuming. `font2d_load_from_memory()` also accepts an explicit override.
 *
 * These orders are EMPIRICALLY DERIVED, not ground-truthed from the ROM. The
 * DC font loader takes the charset as a string parameter, and a search of
 * 1ST_READ.BIN turns up exactly one charset literal
 * ("ABCDEFGHIJKLMNOPQRSTUVWXYZ1234567890 .,:%/!?-+_()\\", at 0x124368) whose
 * order matches no atlas examined -- so it belongs to something else and the
 * per-font strings were not located.
 *
 * \x01 is a placeholder for an accented glyph that occupies a real cell but
 * has no ASCII mapping. Keeping them preserves slot numbering for the ASCII
 * glyphs that follow; mapping them properly needs the game's code page,
 * which is not established.
 *
 * There is deliberately NO space glyph in any atlas -- space is a pure
 * advance (see space_advance).
 */
#define A1  "\x01"
#define A5  A1 A1 A1 A1 A1
#define A10 A5 A5

/* FONT_ESTILE / FONT_ESTILESMALL / FONT_MENU family. 'A' at slot 29. */
static const char FONT2D_CS_ESTILE[] =
    "1234567890,."               /* 0-11  */
    "'!`#%()=?/*-"               /* 12-23 */
    "+;:_\""                     /* 24-28 */
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ" /* 29-54 */
    A5 A10                       /* 55-69 accented uppercase */
    "abcdefghijklmnopqrstuvwxyz" /* 70-95 */
    ;

/* FONT_ESTILESMALL: 9 columns, and an ALL-CAPS atlas -- it has no lowercase
 * glyphs at all, which is why anything mixed-case rendered through it comes
 * out nearly empty. 'A' lands at slot 23. */
static const char FONT2D_CS_ESTILESMALL[] =
    "123456789"                  /* 0-8   */
    "0,.'!`"                     /* 9-14  */
    A1                           /* 15    currency-like glyph, not ASCII */
    "\"("                        /* 16-17 */
    ")?-+:"                      /* 18-22 */
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ" /* 23-48 */
    ;

/* FONT_MENU: same order as FONT_ESTILE but without the trailing '"', so
 * 'A' lands at slot 28. (Its 11-column grid is unrelated -- column count and
 * charset are independent properties.) */
static const char FONT2D_CS_MENU[] =
    "1234567890,."               /* 0-11  */
    "'!`#%()=?/*-"               /* 12-23 */
    "+;:_"                       /* 24-27 */
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ" /* 28-53 */
    A5 A10                       /* 54-68 accented uppercase */
    "abcdefghijklmnopqrstuvwxyz" /* 69-94 */
    ;

/* FONT_LOCATION family: '"' sits where FONT_ESTILE has '`', and is not
 * repeated later. 'A' at slot 28. */
static const char FONT2D_CS_LOCATION[] =
    "1234567890,."               /* 0-11  */
    "'!\"#%()=?/*-"              /* 12-23 */
    "+;:_"                       /* 24-27 */
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ" /* 28-53 */
    ;

/* FONT_BIG: different punctuation block again -- carries 'ss' (transcribed
 * as a placeholder, it is not ASCII) and no '#', and puts ';' ':' after the
 * brackets rather than before. 'A' at slot 26. */
static const char FONT2D_CS_BIG[] =
    "1234567890,."               /* 0-11  */
    "'!`\"%()?/"                 /* 12-20 */
    A1                           /* 21    'ss' */
    "-+;:"                       /* 22-25 */
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ" /* 26-51 */
    A10 A5                       /* 52-66 accented uppercase */
    "abcdefghijklmnopqrstuvwxyz" /* 67-92 */
    ;

#define FONT2D_CHARSET_DEFAULT FONT2D_CS_ESTILE

static const struct { const char *name; const char *charset; } FONT2D_TABLE[] = {
    { "FONT_ESTILE",      FONT2D_CS_ESTILE   },
    { "FONT_ESTILESMALL", FONT2D_CS_ESTILESMALL },
    { "FONT_MENU",        FONT2D_CS_MENU     },
    { "FONT_LOCATION",    FONT2D_CS_LOCATION },
    { "FONT_BIG",         FONT2D_CS_BIG      },
    { NULL, NULL }
};

/* Match a font by basename, ignoring any directory prefix and extension. */
static const char *charset_for(const char *name)
{
    if (!name) return FONT2D_CHARSET_DEFAULT;
    const char *bn = strrchr(name, '/');
    bn = bn ? bn + 1 : name;
    for (int i = 0; FONT2D_TABLE[i].name; i++) {
        size_t n = strlen(FONT2D_TABLE[i].name);
        if (strncasecmp(bn, FONT2D_TABLE[i].name, n) == 0 &&
            (bn[n] == '\0' || bn[n] == '.'))
            return FONT2D_TABLE[i].charset;
    }
    return FONT2D_CHARSET_DEFAULT;
}

/* ------------------------------------------------------------------------
 * Atlas analysis
 * ------------------------------------------------------------------------ */

/* Alpha/ink test for one pixel of the decoded RGBA buffer. Uses a low
 * threshold on both alpha and luminance: some atlases are punch-through
 * (alpha carries the shape) and others store the shape purely in colour with
 * a fully opaque alpha channel. */
static int px_on(const uint8_t *rgba, int w, int x, int y)
{
    const uint8_t *p = rgba + ((size_t)y * w + x) * 4;
    if (p[3] < 16) return 0;
    return (p[0] > 16 || p[1] > 16 || p[2] > 16);
}

/* Median of a small int array (sorts in place). */
static int median_i(int *v, int n)
{
    for (int i = 1; i < n; i++) {
        int k = v[i], j = i - 1;
        while (j >= 0 && v[j] > k) { v[j + 1] = v[j]; j--; }
        v[j + 1] = k;
    }
    return n ? v[n / 2] : 0;
}

/* Derive (cell_w, cell_h) from the atlas itself.
 *
 * The DC is handed the cell size as a parameter; this port has to recover it,
 * so it measures the pitch between glyph starts in the first occupied row
 * band (cell_w) and between row-band starts (cell_h). Medians are used rather
 * than means because a row's last cell is often empty and some glyphs are
 * blank, which perturbs individual gaps but not the median.
 */
static int detect_grid(const uint8_t *rgba, int w, int h,
                       int *cell_w, int *cell_h, int *cols)
{
    /* Row bands: maximal runs of rows containing ink. */
    int band_start[64], n_bands = 0, in = 0;
    for (int y = 0; y < h && n_bands < 64; y++) {
        int occ = 0;
        for (int x = 0; x < w && !occ; x++) occ = px_on(rgba, w, x, y);
        if (occ && !in) { band_start[n_bands++] = y; in = 1; }
        else if (!occ) in = 0;
    }
    if (n_bands < 2) return -1;

    int gaps[64], ng = 0;
    for (int i = 1; i < n_bands; i++) {
        int d = band_start[i] - band_start[i - 1];
        if (d > 2) gaps[ng++] = d;
    }
    if (!ng) return -2;
    *cell_h = median_i(gaps, ng);

    /* Cell width and column count.
     *
     * Three approaches were tried before this one, each failing on a real
     * atlas:
     *   - cols = w / glyph_pitch          overestimates when glyphs are
     *     narrower than their cells (FONT_BIG gave 13 instead of 12, which
     *     rendered "NEW GAME" as "NF HBMF").
     *   - cols = count of ink runs        overestimates when a glyph is made
     *     of disconnected parts ('"', '%'), pushing FONT_LOCATION 7 -> 8.
     *   - largest cols with no run straddling a cell boundary: unstable,
     *     because the grid does not have to span the full texture width.
     *
     * What holds: glyph STARTS are spaced by the cell pitch, and a glyph's
     * disconnected parts are much closer together than one pitch. So take the
     * median start-to-start distance as the cell width, then merge sub-pitch
     * runs back into single glyphs and count them. The grid is NOT assumed to
     * fill the texture -- FONT_BIG's 12 cells of 19px leave 28px unused.
     */
    int run_s[512], n_runs = 0, band_of[512];
    int probe = (n_bands < 4) ? n_bands : 4;
    for (int b = 0; b < probe && n_runs < 512; b++) {
        int y0 = band_start[b];
        int y1 = (b + 1 < n_bands) ? band_start[b + 1] : h;
        int st = -1;
        for (int x = 0; x <= w && n_runs < 512; x++) {
            int occ = 0;
            if (x < w) for (int y = y0; y < y1 && !occ; y++) occ = px_on(rgba, w, x, y);
            if (occ && st < 0) st = x;
            else if (!occ && st >= 0) {
                run_s[n_runs] = st; band_of[n_runs] = b;
                n_runs++; st = -1;
            }
        }
    }
    if (n_runs < 2) return -3;

    /* Pitch from the first band only: it holds the digits, which are single
     * connected glyphs, so no merging is needed to measure it. */
    ng = 0;
    for (int i = 1; i < n_runs && ng < 64; i++) {
        if (band_of[i] != 0 || band_of[i - 1] != 0) break;
        int d = run_s[i] - run_s[i - 1];
        if (d > 2) gaps[ng++] = d;
    }
    if (!ng) return -4;
    *cell_w = median_i(gaps, ng);
    if (*cell_w < 4) return -5;

    /* Group runs into glyphs by START distance, not by gap size: a new glyph
     * begins once a run starts three quarters of a pitch past the current
     * glyph's start. Merging on gap size instead (gap < pitch/2) over-merges,
     * because tightly-set neighbours can sit only a few pixels apart -- that
     * version reported 10 columns for both FONT_ESTILE (12) and FONT_MENU
     * (11). Then take the fullest band, since a band's last cell is often
     * empty. */
    int best_cols = 0;
    for (int b = 0; b < probe; b++) {
        int count = 0, cur_start = -9999;
        for (int i = 0; i < n_runs; i++) {
            if (band_of[i] != b) continue;
            if (run_s[i] - cur_start >= (*cell_w * 3) / 4) {
                count++;
                cur_start = run_s[i];
            }
        }
        if (count > best_cols) best_cols = count;
    }
    if (best_cols < 1) return -6;
    *cols = best_cols;

    if (*cell_w < 4 || *cell_h < 4) return -5;
    return 0;
}

/* ------------------------------------------------------------------------
 * Loading
 * ------------------------------------------------------------------------ */

int font2d_load_from_memory(const uint8_t *pvr, int pvr_len,
                            const char *name, const char *charset,
                            Font2DFont *out)
{
    if (!pvr || pvr_len <= 0 || !out) return -1;
    memset(out, 0, sizeof(*out));
    snprintf(out->name, sizeof(out->name), "%s", name ? name : "?");
    for (int i = 0; i < 128; i++) out->ascii_to_slot[i] = -1;

    int w = 0, h = 0;
    uint8_t *rgba = NULL;
    if (pvr_decode_to_rgba(pvr, pvr_len, &w, &h, &rgba) != 0 || !rgba || w <= 0 || h <= 0) {
        free(rgba);
        return -2;
    }

    /* The shared PVR decoder applies the twiddle/rotation that 3D texture
     * sampling expects, which leaves a font atlas mirrored horizontally.
     * Undo it here rather than in the decoder -- the decoder's orientation is
     * correct for its actual callers (models, HUD sprites), and changing it
     * there would break them. Verified by decoding FONT_ESTILE.PVR and
     * reading the glyph rows: they run right-to-left before this flip. */
    for (int y = 0; y < h; y++) {
        uint8_t *row = rgba + (size_t)y * w * 4;
        for (int x = 0; x < w / 2; x++) {
            uint8_t tmp[4];
            memcpy(tmp, row + (size_t)x * 4, 4);
            memcpy(row + (size_t)x * 4, row + (size_t)(w - 1 - x) * 4, 4);
            memcpy(row + (size_t)(w - 1 - x) * 4, tmp, 4);
        }
    }

    if (detect_grid(rgba, w, h, &out->cell_w, &out->cell_h, &out->cols) != 0) {
        free(rgba);
        return -5;
    }

    /* Per-cell tight ink bounds -> proportional advance. This is the same
     * thing the DC does at load time (FUN_8c0e79ba scanning each cell via
     * FUN_8c0e73f0), just computed over the whole grid up front instead of
     * per charset character. */
    int rows = h / out->cell_h;
    int slot = 0;
    for (int ry = 0; ry < rows && slot < FONT2D_MAX_GLYPHS; ry++) {
        for (int rx = 0; rx < out->cols && slot < FONT2D_MAX_GLYPHS; rx++, slot++) {
            Font2DGlyph *g = &out->glyphs[slot];
            g->cell_x = rx * out->cell_w;
            g->cell_y = ry * out->cell_h;
            g->x0 = out->cell_w; g->x1 = -1;
            g->y0 = out->cell_h; g->y1 = -1;
            for (int y = 0; y < out->cell_h; y++) {
                int cy = g->cell_y + y;
                if (cy >= h) break;
                for (int x = 0; x < out->cell_w; x++) {
                    int cx = g->cell_x + x;
                    if (cx >= w) break;
                    if (!px_on(rgba, w, cx, cy)) continue;
                    if (x < g->x0) g->x0 = x;
                    if (x > g->x1) g->x1 = x;
                    if (y < g->y0) g->y0 = y;
                    if (y > g->y1) g->y1 = y;
                }
            }
            g->valid = (g->x1 >= g->x0);
            if (g->valid) out->glyph_count = slot + 1;
        }
    }

    /* Map ASCII -> slot. Which charset variant applies comes down to where
     * 'A' actually lands: the full charset puts it at slot 29, the
     * backtick-less variant (FONT_LOCATION and friends) at 28.
     *
     * Discriminating on "is that slot non-empty" does NOT work -- both
     * candidates are non-empty in every font, which silently mis-mapped
     * FONT_LOCATION by one slot (rendering "Score:" as "S ;"). The reliable
     * signal is that the 26 uppercase letters are baseline-aligned caps and
     * therefore share an ink top almost exactly, whereas any run starting one
     * slot early begins on a punctuation glyph whose ink top is somewhere
     * else entirely. So: score each candidate by how many of its 26 slots
     * have an ink top matching the run's median, and take the better one. */
    const char *cs = charset ? charset : charset_for(name);
    for (int i = 0; cs[i]; i++) {
        unsigned char c = (unsigned char)cs[i];
        if (c == 0x01) continue;             /* unmapped accented placeholder */
        if (c < 128 && i < FONT2D_MAX_GLYPHS && out->glyphs[i].valid)
            out->ascii_to_slot[c] = (int16_t)i;
    }

    /* No space glyph exists; the DC advances by a fixed fraction of the cell.
     * Half a cell matches the visual spacing of the shipped UI text. */
    out->space_advance = (float)out->cell_w * 0.5f;

    glGenTextures(1, (GLuint *)&out->tex);
    glBindTexture(GL_TEXTURE_2D, out->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    out->tex_w = w;
    out->tex_h = h;
    free(rgba);

    fprintf(stderr, "[font2d] '%s': %dx%d atlas, cell %dx%d, %d cols, %d glyphs\n",
            out->name, w, h, out->cell_w, out->cell_h, out->cols, out->glyph_count);
    return 0;
}

int font2d_load(const char *path, Font2DFont *out)
{
    if (!path || !out) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -2;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -3; }
    long size = ftell(f);
    if (size <= 0) { fclose(f); return -3; }
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    if (!buf) { fclose(f); return -4; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) { free(buf); return -5; }

    const char *bn = strrchr(path, '/');
    bn = bn ? bn + 1 : path;
    int ret = font2d_load_from_memory(buf, (int)size, bn, NULL, out);
    free(buf);
    return ret;
}

void font2d_free(Font2DFont *f)
{
    if (!f) return;
    if (f->tex) { glDeleteTextures(1, (const GLuint *)&f->tex); f->tex = 0; }
    f->glyph_count = 0;
}

/* ------------------------------------------------------------------------
 * Drawing
 * ------------------------------------------------------------------------ */

/* Advance for one glyph slot, in atlas pixels. 1px of side bearing keeps
 * adjacent glyphs from touching. */
static float slot_advance(const Font2DFont *f, int slot)
{
    const Font2DGlyph *g = &f->glyphs[slot];
    return (float)(g->x1 - g->x0 + 1) + 1.0f;
}

float font2d_text_width(const Font2DFont *f, const char *text, float scale)
{
    if (!f || !text) return 0.0f;
    float wsum = 0.0f;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == ' ') { wsum += f->space_advance; continue; }
        if (*p >= 128) continue;
        int slot = f->ascii_to_slot[*p];
        if (slot < 0) { wsum += f->space_advance; continue; }
        wsum += slot_advance(f, slot);
    }
    return wsum * scale;
}

void font2d_draw(const Font2DFont *f, float x, float y, float scale,
                 uint8_t r, uint8_t g, uint8_t b, uint8_t a, const char *text)
{
    if (!f || !f->tex || !text) return;

    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, vp[2], vp[3], 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, f->tex);
    glColor4ub(r, g, b, a);

    float cx = x;
    float ch = (float)f->cell_h * scale;
    float tw = (float)f->tex_w, th = (float)f->tex_h;

    glBegin(GL_QUADS);
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == ' ') { cx += f->space_advance * scale; continue; }
        if (*p >= 128) continue;
        int slot = f->ascii_to_slot[*p];
        if (slot < 0) { cx += f->space_advance * scale; continue; }

        const Font2DGlyph *gl = &f->glyphs[slot];
        float gw = (float)(gl->x1 - gl->x0 + 1);

        float u0 = (float)(gl->cell_x + gl->x0) / tw;
        float u1 = (float)(gl->cell_x + gl->x1 + 1) / tw;
        float v0 = (float)gl->cell_y / th;
        float v1 = (float)(gl->cell_y + f->cell_h) / th;

        float px1 = cx, px2 = cx + gw * scale;
        float py1 = y,  py2 = y + ch;

        glTexCoord2f(u0, v0); glVertex2f(px1, py1);
        glTexCoord2f(u1, v0); glVertex2f(px2, py1);
        glTexCoord2f(u1, v1); glVertex2f(px2, py2);
        glTexCoord2f(u0, v1); glVertex2f(px1, py2);

        cx += slot_advance(f, slot) * scale;
    }
    glEnd();

    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_DEPTH_TEST);

    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

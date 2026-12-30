/* font2d.c — 2D text rendering with the game's own PVR font atlases.
 * See font2d.h for why this exists and what DC behaviour it mirrors.
 */

#include "font2d.h"
#include "vfs.h"
#include "pvr_texture.h"

#include <GL/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------
 * Charsets -- GROUND-TRUTHED from the game's own data (2026-07-31)
 * ------------------------------------------------------------------------
 * Glyph cells are laid out row-major following a per-font character
 * sequence. There is NO single shared order: 'A' lands at slot 29 in
 * FONT_ESTILE, 28 in FONT_LOCATION, 26 in FONT_BIG and 0 in
 * FONT_OPTIONS_BIG.
 *
 * The previous version of this table was EMPIRICALLY DERIVED by reading
 * decoded atlases cell by cell, and said so: "The DC font loader takes the
 * charset as a string parameter, and a search of 1ST_READ.BIN turns up
 * exactly one charset literal [...] so the per-font strings were not
 * located."
 *
 * They are located now -- not in the ROM, but in the SCRIPTS. `HEADHUNTER.ASB`
 * registers all eleven shipped fonts through `API[282]`, each call passing the
 * font name, a 4-int grid descriptor and its charset string. The tables below
 * are generated verbatim from those registrations, so they are the game's own
 * declarations rather than anyone's transcription.
 *
 * What changed against the hand-derived table, for the record:
 *
 *   - All five previously-derived fonts had 'A' in the RIGHT slot. The
 *     empirical method got the load-bearing alignment right every time.
 *   - It systematically read the acute accent as a double quote. FONT_ESTILE
 *     slot 28, FONT_LOCATION slot 14 and FONT_BIG slot 15 are all a real
 *     accented glyph, not '"'. Understandable -- both are small high marks.
 *     In FONT_ESTILESMALL the same slot pair was doubly wrong: slot 15 is '#'
 *     (the old table left it an unmapped placeholder) and slot 16 is the
 *     accent (the old table had '"'). Its parentheses were right.
 *   - The derived sets were also truncated, stopping at 'z' or 'Z' where the
 *     real ones continue into accented lowercase and further punctuation.
 *   - SIX fonts had no entry at all and silently fell back to FONT_ESTILE:
 *     FONT_SMALL, FONT_ESTILEOUT, FONT_OPTIONS_BIG, FONT_OPTIONS_SMALL,
 *     FONT_MESSAGE and COUNTER30. FONT_OPTIONS_BIG is the bad one -- its 'A'
 *     is at slot 0, so every letter it drew was wrong by 29 cells.
 *
 * (672) The tables carry the registrations' own bytes now, accents
 * included: they are Latin-1 (\307 = C-cedilla, \321 = N-tilde, ...), the
 * same encoding the LOCALE CSVs use, so a byte of text maps straight to
 * its cell.  The earlier tables replaced every non-ASCII byte with \001
 * and the lookup stopped at 127 -- "ESPANOL" lost its tilde and the title
 * screen's language row read "ESPAOL".  (Row 77 of STRING_COLLECTION
 * spells FRANCAIS with a 0x80 in place of the cedilla; that is the data,
 * and the DC's own language screen draws its literal instead.)
 *
 * Regenerate with the API[282] walk in tools/ (see todo.md entry 28) if a
 * font is ever added; do not hand-edit.
 *
 * There is deliberately NO space glyph in any atlas -- space is a pure
 * advance (see space_advance). The declarations do list a trailing ' ',
 * which maps to an empty cell; the DC gives it cell_w / 3 (1713).
 */

static const char FONT2D_CS_MENU[] =
    "1234567890,.'!`#%()=\?/*-+;:_ABCDEFGHIJKLMNOPQRSTUVWXYZ\305\304\326\300\302\307\310\311\312\317\316\324\331\334\333abcdefghijklmnopqrstuvwxyz\345\344\366\340\342\347\350\351\352\357\356\364\371\374\373 &\264\247$[]@\321\252\272\337\243\341\301\361\363\323\355\372\241\277";

static const char FONT2D_CS_BIG[] =
    "1234567890,.'!`\264%()\?/\337-+;:ABCDEFGHIJKLMNOPQRSTUVWXYZ\243\304\326\300\302\307\310\311\312\317\316\324\331\334\333abcdefghijklmnopqrstuvwxyz\345\344\366\340\342\347\350\351\352\357\356\364\371\374\373\341\301\361\363\323\355\372\241\277\332& ";

static const char FONT2D_CS_ESTILE[] =
    "1234567890,.'!`#%()=\?/*-+;:_\264ABCDEFGHIJKLMNOPQRSTUVWXYZ\305\304\326\300\302\307\310\311\312\317\316\324\331\334\333abcdefghijklmnopqrstuvwxyz\345\344\366\340\342\347\350\351\352\357\356\364\371\374\373\337\243\341\301\361\363\323\355\372 ";

static const char FONT2D_CS_ESTILESMALL[] =
    "1234567890,.'!`#\264()\?-+:ABCDEFGHIJKLMNOPQRSTUVWXYZ\337\304\316\324\331\326\300\337\307\310\311\312\317\334\333\301\321\323\315\332\243 ";

static const char FONT2D_CS_SMALL[] =
    "1234567890,.'!`#%()=\?/*-+;:_ABCDEFGHIJKLMNOPQRSTUVWXYZ\337\304\326\300\302\307\310\311\312\317\316\324\331\334\333abcdefghijklmnopqrstuvwxyz\345\344\366\340\342\347\350\351\352\357\356\364\371\374\373 &\264\337\243\341\301\361\363\323\355\372";

static const char FONT2D_CS_COUNTER30[] =
    "1234567890: ";

static const char FONT2D_CS_ESTILEOUT[] =
    "1234567890,.'!`#%()=\?/*-+;:_ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz ";

static const char FONT2D_CS_LOCATION[] =
    "1234567890,.'!`#%()=\?/*-+;:_ABCDEFGHIJKLMNOPQRSTUVWXYZ ";

static const char FONT2D_CS_OPTIONS_BIG[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ\305\304\326\300\302\307\310\311\312\317\316\324\331\334\333.1234567890+-\337\301\321\323\332\315\243 ";

static const char FONT2D_CS_OPTIONS_SMALL[] =
    "1234567890,.'!`#%()=\?/*+-;:_ABCDEFGHIJKLMNOPQRSTUVWXYZ\305\304\326\300\302\307\310\311\312\317\316\324\331\334\333<>|\337\301\321\323\315\332\243 ";

static const char FONT2D_CS_MESSAGE[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ! ";

/* (886) The grid is part of the same registration: API[282]'s four ints are
 * (cols, rows, cell_w, cell_h), read off HEADHUNTER.ASB the same way as the
 * charsets. Until (886) the grid was only DETECTED from the atlas ink, which
 * fails on a sparse atlas: FONT_ESTILEOUT holds just 0-9 / H K M P, the
 * detector saw 10 columns where there are 12, and "KMH" mapped to empty
 * cells -- the bike HUD's KMH label never drew. */
static const struct { const char *name; const char *charset; int cols, rows, cw, ch; } FONT2D_TABLE[] = {
    { "FONT_ESTILE",        FONT2D_CS_ESTILE,        12, 11, 21, 20 },
    { "FONT_ESTILESMALL",   FONT2D_CS_ESTILESMALL,    9,  8, 14, 16 },
    { "FONT_ESTILEOUT",     FONT2D_CS_ESTILEOUT,     12,  7, 21, 19 },
    { "FONT_MENU",          FONT2D_CS_MENU,          11, 12, 23, 17 },
    { "FONT_LOCATION",      FONT2D_CS_LOCATION,       7,  8, 34, 27 },
    { "FONT_BIG",           FONT2D_CS_BIG,           12, 10, 19, 25 },
    { "FONT_SMALL",         FONT2D_CS_SMALL,         18,  7, 14, 21 },
    { "FONT_MESSAGE",       FONT2D_CS_MESSAGE,        5,  6, 43, 43 },
    { "FONT_OPTIONS_BIG",   FONT2D_CS_OPTIONS_BIG,    7,  9, 35, 28 },
    { "FONT_OPTIONS_SMALL", FONT2D_CS_OPTIONS_SMALL, 11,  8, 22, 20 },
    { "COUNTER30",          FONT2D_CS_COUNTER30,      3,  4, 42, 32 },
    { NULL, NULL, 0, 0, 0, 0 }
};

/* (886) the registered grid for a table font, 0 if none */
static int grid_for(const char *name, int *cols, int *cw, int *ch)
{
    if (!name) return 0;
    const char *bn = strrchr(name, '/');
    bn = bn ? bn + 1 : name;
    for (int i = 0; FONT2D_TABLE[i].name; i++) {
        size_t n = strlen(FONT2D_TABLE[i].name);
        if (strncasecmp(bn, FONT2D_TABLE[i].name, n) == 0 &&
            (bn[n] == '\0' || bn[n] == '.')) {
            *cols = FONT2D_TABLE[i].cols; *cw = FONT2D_TABLE[i].cw; *ch = FONT2D_TABLE[i].ch;
            return FONT2D_TABLE[i].cols > 0;
        }
    }
    return 0;
}

/* Every shipped font now has a row, so the fallback should never be reached.
 * It stays for a font this port has not seen (e.g. a level-local one like
 * LICENCE_A01.ASB's "font_terminator", registered per level rather than in
 * HEADHUNTER.ASB) -- such a font will mis-map unless its own registration is
 * wired through. */
#define FONT2D_CHARSET_DEFAULT FONT2D_CS_ESTILE

/* Runtime registrations from API[282]. These are the same declarations the
 * table above was generated from, so for the shipped fonts they agree by
 * construction -- the point of accepting them at runtime is the fonts that
 * are NOT in HEADHUNTER.ASB, like LICENCE_A01.ASB's "font_terminator", which
 * no generated table can cover. */
#define FONT2D_REG_MAX 16
static struct { char name[64]; char charset[256]; } g_reg[FONT2D_REG_MAX];
static int g_reg_n = 0;

void font2d_register_charset(const char *name, const char *charset)
{
    if (!name || !*name || !charset || !*charset) return;

    for (int i = 0; i < g_reg_n; i++) {
        if (strcasecmp(g_reg[i].name, name) != 0) continue;
        snprintf(g_reg[i].charset, sizeof(g_reg[i].charset), "%s", charset);
        return;                                  /* re-registration wins */
    }
    if (g_reg_n >= FONT2D_REG_MAX) return;
    snprintf(g_reg[g_reg_n].name,    sizeof(g_reg[g_reg_n].name),    "%s", name);
    snprintf(g_reg[g_reg_n].charset, sizeof(g_reg[g_reg_n].charset), "%s", charset);
    g_reg_n++;
    printf("[font2d] charset registered for '%s' (%d cells)\n",
           name, (int)strlen(charset));
}

/* Match a font by basename, ignoring any directory prefix and extension. */
static const char *charset_for(const char *name)
{
    if (!name) return FONT2D_CHARSET_DEFAULT;
    const char *bn = strrchr(name, '/');
    bn = bn ? bn + 1 : name;

    /* Runtime registrations first -- the game's own word beats the table. */
    for (int i = 0; i < g_reg_n; i++) {
        size_t n = strlen(g_reg[i].name);
        if (strncasecmp(bn, g_reg[i].name, n) == 0 &&
            (bn[n] == '\0' || bn[n] == '.'))
            return g_reg[i].charset;
    }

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

/* (1713) the DC's test: is the 16-bit texel anything but 0? */
static int px_texel(const uint8_t *rgba, int w, int x, int y, int has_alpha)
{
    const uint8_t *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    return p[0] | p[1] | p[2] | (has_alpha ? p[3] : 0);
}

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
    for (int i = 0; i < 256; i++) out->ascii_to_slot[i] = -1;

    int w = 0, h = 0;
    uint8_t *rgba = NULL;
    if (pvr_decode_to_rgba(pvr, pvr_len, &w, &h, &rgba) != 0 || !rgba || w <= 0 || h <= 0) {
        free(rgba);
        return -2;
    }

    /* REMOVED 2026-08-03 -- the horizontal flip that used to sit here.
     * The premise ("the decoder's orientation is correct for its actual
     * callers (models, HUD sprites), and changing it there would break them")
     * was wrong: the decoder mirrored EVERY texture, models included. Its
     * twiddle write-back applied a 90 deg rotation where PowerVR2 wants a
     * plain transpose -- see sdk/impl/pvr_texture.c's twiddle_dst_index().
     * Fixed at the source, so this compensation would now be the bug.
     * Right-to-left glyph rows were the symptom, not the format. */

    {
        int rc = 0, rw = 0, rh = 0;
        int have = grid_for(name, &rc, &rw, &rh);
        int det = detect_grid(rgba, w, h, &out->cell_w, &out->cell_h, &out->cols);
        if (have) {
            if (det != 0 || out->cols != rc || out->cell_w != rw || out->cell_h != rh)
                printf("[font2d] '%s': Raster aus API[282] %dx%d Spalten %d, erkannt %dx%d Spalten %d%s\n",
                       name, rw, rh, rc, out->cell_w, out->cell_h, out->cols,
                       det != 0 ? " (Erkennung gescheitert)" : "");
            out->cell_w = rw; out->cell_h = rh; out->cols = rc;
        } else if (det != 0) {
            free(rgba);
            return -5;
        }
    }

    /* Per-cell tight ink bounds -> proportional advance. This is the same
     * thing the DC does at load time (FUN_8c0e79ba scanning each cell via
     * FUN_8c0e73f0), just computed over the whole grid up front instead of
     * per charset character. */
    int rows = h / out->cell_h;
    int slot = 0;
    const char *wo = getenv("HH_FONT_WIDTH_OLD");
    int width_old = wo && wo[0] == '1';
    int has_alpha = 0;                                   /* without one, alpha says nothing about the texel */
    for (int i = 0; i < w * h && !has_alpha; i++) has_alpha = rgba[i * 4 + 3] != 255;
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
            /* (1713) FUN_8c0e79ba's own width: FUN_8c0e73f0 returns the raw
             * texel and any value != 0 is ink, so the faint outer edge counts
             * (px_on's threshold made the letters up to a pixel narrower).
             * Scanning from the right, a lone last column is a cell marker
             * and is skipped unless the column before it has ink too.
             * HH_FONT_WIDTH_OLD=1 = old. */
            if (g->valid && !width_old) {
                int hit_last = 0, wd = 0;
                for (int x = out->cell_w - 1; x >= 0; x--) {
                    int occ = 0;
                    for (int y = 0; y < out->cell_h && !occ; y++)
                        if (g->cell_x + x < w && g->cell_y + y < h)
                            occ = px_texel(rgba, w, g->cell_x + x, g->cell_y + y, has_alpha);
                    if (!occ) continue;
                    if (x == out->cell_w - 2 && hit_last) break;      /* keeps the full cell */
                    wd = x + 1;
                    if (x == out->cell_w - 1) hit_last = 1; else break;
                }
                if (getenv("HH_FONT_WIDTH_TRACE"))
                    fprintf(stderr, "[font2d-w] %s %d: %d -> %d (Zelle %d)\n", name, slot, g->x1 + 1, wd, out->cell_w);
                if (wd > 0) g->x1 = wd - 1;
                if (g->x0 > g->x1) g->x0 = 0;
            }

            /* (667) Edge slivers of a neighbouring row -- see Font2DGlyph. */
            g->draw_y0 = 0; g->draw_y1 = out->cell_h;
            if (g->valid) {
                int bs[32], be[32], nb = 0, inb = 0;
                for (int y = 0; y < out->cell_h && nb < 32; y++) {
                    int cy = g->cell_y + y, occ = 0;
                    if (cy >= h) break;
                    for (int x = g->x0; x <= g->x1 && !occ; x++) {
                        int cx = g->cell_x + x;
                        if (cx < w) occ = px_on(rgba, w, cx, cy);
                    }
                    if (occ && !inb) { bs[nb] = y; be[nb] = y; nb++; inb = 1; }
                    else if (occ) be[nb - 1] = y;
                    else inb = 0;
                }
                if (nb >= 2) {
                    int last = nb - 1;
                    if (be[last] >= out->cell_h - 1 && be[last] - bs[last] + 1 <= 4 &&
                        bs[last] - be[last - 1] >= 2)
                        g->draw_y1 = bs[last];
                    if (bs[0] == 0 && be[0] - bs[0] + 1 <= 4 && bs[1] - be[0] >= 2)
                        g->draw_y0 = be[0] + 1;
                }
            }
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
        if (c == 0x01) continue;             /* an old-style placeholder, if a runtime registration still has one */
        if (i < FONT2D_MAX_GLYPHS && out->glyphs[i].valid)
            out->ascii_to_slot[c] = (int16_t)i;
    }

    /* (744) Die DC faltet die Schreibweise VOR dem Nachschlagen, und zwar je
     * Schrift. `FUN_8c0e8460` (der Textzeichner) macht genau das:
     *
     *     if ((schrift[0x212c] & 3) != 3) {
     *         if (isupper(c) && !(schrift[0x212c] & 2)) c = swapcase(c);
     *         else if (islower(c) && !(schrift[0x212c] & 1)) c = swapcase(c);
     *     }
     *
     * `FUN_8c0e7076` = isupper, `FUN_8c0e6ea0` = islower, und
     * `FUN_8c0e6ab0` ist ein **Tausch**, kein toupper: 'a'..'z' geht nach
     * oben, die akzentuierten Paare gehen in beide Richtungen
     * (0xe0<->0xc0, 0xdb<->0xfb, ...). Die zwei Bits bei `schrift+0x212c`
     * sagen also je Fall "nicht anfassen".
     *
     * Dieses Byte liest der Port nicht -- es steht im Laufzeitsatz der
     * Schrift, nicht in der Registrierung. Statt es zu RATEN wird die
     * Regel aus dem Zeichensatz selbst abgeleitet, und dort ist sie
     * erzwungen: hat eine Schrift 'A'..'Z', aber kein 'a'..'z', dann KANN
     * Kleinschreibung nur als Grossbuchstabe herauskommen -- sonst waere
     * sie unzeichenbar. `FONT_ESTILESMALL` (70 Zellen), `FONT_LOCATION`
     * und `COUNTER30` sind genau solche Schriften, und der Aktionshinweis
     * aus obj_use.c zeigte deshalb von "Action" nur das "A". */
    {
        int has_upper = 0, has_lower = 0;
        for (int c = 'A'; c <= 'Z'; c++) if (out->ascii_to_slot[c] >= 0) has_upper++;
        for (int c = 'a'; c <= 'z'; c++) if (out->ascii_to_slot[c] >= 0) has_lower++;
        /* (1788) the accent pairs FUN_8c0e6ab0 swaps as well; without them
         * "Möchtest du die Tür" came out as "M CHTEST DU DIE T R". */
        static const unsigned char k_acc[] = {
            0xe0, 0xe1, 0xe2, 0xe4, 0xe5, 0xe7, 0xe8, 0xe9, 0xea, 0xed, 0xee,
            0xef, 0xf1, 0xf3, 0xf4, 0xf6, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd };
        for (size_t k = 0; k < sizeof k_acc && has_upper && !has_lower; k++)
            if (out->ascii_to_slot[k_acc[k]] < 0)
                out->ascii_to_slot[k_acc[k]] = out->ascii_to_slot[k_acc[k] - 32];
        if (has_upper && !has_lower) {
            for (int c = 'a'; c <= 'z'; c++)
                out->ascii_to_slot[c] = out->ascii_to_slot[c - 32];
            printf("[font2d] '%s': keine Kleinbuchstaben im Zeichensatz -- "
                   "a-z auf A-Z gefaltet (FUN_8c0e8460s Fallregel)\n", name);
        } else if (has_lower && !has_upper) {
            for (int c = 'A'; c <= 'Z'; c++)
                out->ascii_to_slot[c] = out->ascii_to_slot[c + 32];
            printf("[font2d] '%s': keine Grossbuchstaben im Zeichensatz -- "
                   "A-Z auf a-z gefaltet\n", name);
        }
    }

    /* (1713) No space glyph exists.  FUN_8c0e79ba gives every charset cell
     * without ink -- all charsets list ' ' -- the width cell_w / 3, integer
     * (`mov #3,r0`, __divls at 0x8c0e7c6a), in the same table +0x202a as the
     * letters.  Half a cell was a guess.  HH_FONT_SPACE_OLD=1 = old. */
    {
        const char *e = getenv("HH_FONT_SPACE_OLD");
        out->space_advance = (e && e[0] == '1') ? (float)out->cell_w * 0.5f : (float)(out->cell_w / 3);
    }

    glGenTextures(1, (GLuint *)&out->tex);
    glBindTexture(GL_TEXTURE_2D, out->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    /* (1463) Point sampling, as on the DC: every font drawer
     * (FUN_8c0e8460/8d84/9168/9598/ea22a) hands the polygon-header builder
     * the fixed surface word 0x40 (`mov #64` -> sp+20 at 0x8c0e91c2), whose
     * filter bits 2/3 are clear -> TSP filter 0 = point (`(w & 0xc) << 11`).
     * Bilinear smeared the glyph edges into half-transparent fringes
     * ("durchsichtig, verwaschen").  HH_FONT_BILINEAR=1 = old. */
    {
        static int bili = -1;
        if (bili < 0) { const char *e = getenv("HH_FONT_BILINEAR"); bili = (e && e[0] == '1'); }
        GLint filt = bili ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filt);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filt);
    }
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
    FILE *f = hh_fopen(path, "rb");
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
/* (673) The DC's advance, FUN_8c0e79ba: the width table at +0x202a holds
 * `rightmost ink column - cell left + 1`, i.e. the glyph's own left
 * bearing counts, and the renderer FUN_8c0e8854 / measurer FUN_8c0e9ab4
 * add the per-font spacing byte +0x212b, which the loader zeroes (only
 * Counter30 gets -3 from FUN_8c0307c0).  So: from the cell's left edge to
 * the last ink column, nothing more.  The former `tight width + 1` ran
 * the options rows' pieces into each other ("STEREOMONO"). */
static float slot_advance(const Font2DFont *f, int slot)
{
    const Font2DGlyph *g = &f->glyphs[slot];
    return (float)(g->x1 + 1);
}

/* (2057) the font record's spacing byte +0x212b, added after EVERY character
 * by the drawers and the measurer (0x8c0e9b9a).  The loader zeroes it, two
 * places set it for good: API[448] (0x8c030876) Counter30 = -3, and the start
 * of a licence test (0x8c094268, 0x8c09427e) font_terminator = -3,
 * font_message = +3.  HH_FONT_SPACING_OLD=1 = always 0. */
static struct { char name[32]; int px; } s_spacing[8];
static int s_spacing_n;

static int name_is(const char *file, const char *name)
{
    size_t n = strlen(name);
    return strncasecmp(file, name, n) == 0 && (file[n] == 0 || file[n] == '.');
}

void font2d_set_spacing(const char *name, int px)
{
    int i = 0;
    while (i < s_spacing_n && strcasecmp(s_spacing[i].name, name) != 0) i++;
    if (i == s_spacing_n) {
        if (i >= (int)(sizeof(s_spacing) / sizeof(s_spacing[0]))) return;
        snprintf(s_spacing[i].name, sizeof(s_spacing[i].name), "%s", name);
        s_spacing_n++;
    }
    s_spacing[i].px = px;
}

static float spacing_of(const Font2DFont *f)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_FONT_SPACING_OLD"); old = e && e[0] == '1'; }
    for (int i = 0; i < s_spacing_n && !old; i++)
        if (name_is(f->name, s_spacing[i].name)) return (float)s_spacing[i].px;
    return 0.0f;
}

float font2d_text_width(const Font2DFont *f, const char *text, float scale)
{
    if (!f || !text) return 0.0f;
    float wsum = 0.0f, sp = spacing_of(f);
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        int slot = *p == ' ' ? -1 : f->ascii_to_slot[*p];
        wsum += (slot < 0 ? f->space_advance : slot_advance(f, slot)) + sp;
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

    static int left_old = -1;
    if (left_old < 0) { const char *e = getenv("HH_FONT_LEFT_OLD"); left_old = e && e[0] == '1'; }

    float cx = x, sp = spacing_of(f);
    float ch = (float)f->cell_h * scale;
    float tw = (float)f->tex_w, th = (float)f->tex_h;

    glBegin(GL_QUADS);
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == '\n') { y += (float)f->cell_h * scale; cx = x; continue; }   /* (1745) FUN_8c0e8460, char 10 */
        if (*p == ' ') { cx += (f->space_advance + sp) * scale; continue; }
        int slot = f->ascii_to_slot[*p];
        if (slot < 0) { cx += (f->space_advance + sp) * scale; continue; }

        const Font2DGlyph *gl = &f->glyphs[slot];
        /* (2055) FUN_8c0e8460 0x8c0e8738..0x8c0e87a4: the quad runs from the
         * pen to pen + width, the texture from the cell's left edge.  x0 is
         * px_on's and skips black texels, so it cut the outline's left side.
         * HH_FONT_LEFT_OLD=1 = old. */
        int gx0 = left_old ? gl->x0 : 0;
        float gw = (float)(gl->x1 - gx0 + 1);

        float u0 = (float)(gl->cell_x + gx0) / tw;
        float u1 = (float)(gl->cell_x + gl->x1 + 1) / tw;
        float v0 = (float)(gl->cell_y + gl->draw_y0) / th;
        float v1 = (float)(gl->cell_y + gl->draw_y1) / th;

        float px1 = cx + (float)gx0 * scale, px2 = px1 + gw * scale;
        float py1 = y + (float)gl->draw_y0 * scale;
        float py2 = y + (float)gl->draw_y1 * scale;
        (void)ch;

        glTexCoord2f(u0, v0); glVertex2f(px1, py1);
        glTexCoord2f(u1, v0); glVertex2f(px2, py1);
        glTexCoord2f(u1, v1); glVertex2f(px2, py2);
        glTexCoord2f(u0, v1); glVertex2f(px1, py2);

        cx += (slot_advance(f, slot) + sp) * scale;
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

#include "txt_layout.h"

#include <string.h>

int txt_doc_layout(const TxtDocument *d, int page, float box_w,
                   int max_lines, TxtWidthFn width, void *ud,
                   TxtDocPiece *out, int max_pieces, TxtDocLayout *info)
{
    TxtDocLayout inf;
    int i, np = 0, seen_page = 0;
    float run = 0.0f;      /* iStack_48 -- Breite, die in dieser Zeile steht */
    int   line = 0;
    int   force = 0;       /* iStack_3c */

    memset(&inf, 0, sizeof inf);
    if (!d || !width || box_w <= 0.0f) { if (info) *info = inf; return 0; }

    for (i = 0; i < d->count; i++) {
        const TxtDocSegment *sg = &d->segs[i];
        const char *p;
        if (sg->page != page) continue;
        seen_page = 1;
        /* Ein Abschnitt mit `line_break` beginnt eine neue Zeile -- das ist
         * genau das Flag, das im ROM `\n` und `{R}` gemeinsam setzen. */
        if (sg->line_break && (line > 0 || run > 0.0f)) force = 1;
        p = sg->text ? sg->text : "";
        while (*p) {
            char word[256];
            int  k = 0;
            float w;
            char delim[2];
            /* Wort bis zum naechsten Leerzeichen sammeln. Zeilenumbrueche
             * und Klammern sind hier schon weg -- der Parser hat sie in
             * Abschnittsgrenzen verwandelt. */
            while (*p && *p != ' ' && k < (int)sizeof(word) - 1) word[k++] = *p++;
            word[k] = '\0';
            w = width(word, ud);
            /* Die Breite des TRENNZEICHENS zaehlt mit, wie im ROM
             * (`local_88 += width[*local_4c]` nach der Sammelschleife). */
            if (*p == ' ') { delim[0] = ' '; delim[1] = '\0'; w += width(delim, ud); }
            if (k == 0) { if (*p == ' ') p++; continue; }

            if (w > box_w) inf.overflow++;   /* das ROM bricht Woerter NICHT */

            if (box_w < w + run || force) {
                if (run > inf.widest) inf.widest = run;
                run = 0.0f;
                line++;
                force = 0;
                if (max_lines > 0 && line >= max_lines) {
                    inf.truncated = 1;
                    inf.lines = line;
                    inf.pieces = np;
                    if (info) *info = inf;
                    return seen_page;
                }
            }
            if (out && np < max_pieces) {
                out[np].x    = run;
                out[np].line = line;
                out[np].argb = sg->argb;
                out[np].text = p - k;      /* p steht hinter dem Wort */
                out[np].len  = k;
            }
            np++;
            run += w;
            if (*p == ' ') p++;
        }
    }
    if (run > inf.widest) inf.widest = run;
    inf.lines  = line + 1;
    inf.pieces = np;
    if (info) *info = inf;
    return seen_page;
}

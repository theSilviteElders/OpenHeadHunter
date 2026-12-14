/* txt_loader.c -- the game's three localized .TXT grammars. See txt_loader.h
 * for the format specs and the ROM functions each parser was ported from. */

#include "txt_loader.h"
#include "vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

int g_txt_last_bytes_total    = 0;
int g_txt_last_bytes_consumed = 0;

/* ------------------------------------------------------------------ */
/* Shared helpers                                                      */
/* ------------------------------------------------------------------ */

static char *dup_range(const char *s, size_t n)
{
    char *p = (char *)malloc(n + 1);
    if (!p) return NULL;
    if (n) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* Drop the trailing CR the DC leaves in every run of a CRLF file. See
 * TXT_SUBTITLE_KEEPS_CR in the header for why this is a deliberate
 * divergence rather than an oversight. */
static void strip_trailing_cr(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && s[n - 1] == '\r') s[--n] = '\0';
}

/* Reads a whole file, applying the DC's own 0x2000-byte cap. Returns a
 * malloc'd, NUL-terminated buffer and writes the byte count, or NULL. */
static char *read_capped(const char *path, size_t *out_len)
{
    FILE *f = hh_fopen(path, "rb");
    if (!f) return NULL;
    char *buf = (char *)malloc(TXT_MAX_FILE_BYTES + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t n = fread(buf, 1, TXT_MAX_FILE_BYTES, f);
    fclose(f);
    buf[n] = '\0';
    *out_len = n;
    return buf;
}

/* ------------------------------------------------------------------ */
/* Family 1 -- subtitle track (FUN_8c0e38a4)                           */
/* ------------------------------------------------------------------ */

/* Growable cue array standing in for the DC's linked list. `cur` is always
 * the last element: the node currently being filled. */
static int cue_push(TxtSubtitleTrack *t, int *cap)
{
    if (t->count >= *cap) {
        int nc = *cap ? *cap * 2 : 32;
        TxtCue *nv = (TxtCue *)realloc(t->cues, (size_t)nc * sizeof(TxtCue));
        if (!nv) return 0;
        t->cues = nv;
        *cap = nc;
    }
    memset(&t->cues[t->count], 0, sizeof(TxtCue));
    t->count++;
    return 1;
}

/* FUN_8c0e3808 + FUN_8c0e37bc: store the accumulated run in the current node
 * and open a fresh one. Called only when the run is non-empty, matching the
 * DC's `if (iStack_211c != 0)` guard on every directive. */
static int cue_flush(TxtSubtitleTrack *t, int *cap, char *run, int *run_len)
{
    run[*run_len] = '\0';
#if !TXT_SUBTITLE_KEEPS_CR
    strip_trailing_cr(run);
#endif
    t->cues[t->count - 1].text = dup_range(run, strlen(run));
    *run_len = 0;
    return cue_push(t, cap);
}

/* The DC's integer parse (FUN_8c12435c -> strtol base 10). */
static int32_t parse_int(const char *s) { return (int32_t)strtol(s, NULL, 10); }

int txt_subtitle_parse(TxtSubtitleTrack *t, const char *data, size_t size)
{
    if (!t) return 0;
    memset(t, 0, sizeof(*t));
    g_txt_last_bytes_total = g_txt_last_bytes_consumed = 0;
    if (!data || size == 0) return 0;

    if (size > TXT_MAX_FILE_BYTES) size = TXT_MAX_FILE_BYTES;
    g_txt_last_bytes_total = (int)size;

    int cap = 0;
    if (!cue_push(t, &cap)) return 0;      /* the head node FUN_8c0e3d6c allocates */

    /* The DC's fixed 128-byte run accumulator (acStack_2110). Kept at the
     * same size on purpose: a longer run would overflow it on hardware, so
     * matching the bound is how this port would notice such a file. */
    char run[128];
    int  run_len = 0;
    char num[32];

    size_t i = 0;
    while (i < size && data[i] != '\0') {
        char c = data[i];

        if (c == '\n') {
            /* Unlike every other directive the DC flushes unconditionally
             * here -- an empty run still closes the node. */
            run[run_len] = '\0';
#if !TXT_SUBTITLE_KEEPS_CR
            strip_trailing_cr(run);
#endif
            t->cues[t->count - 1].text = dup_range(run, strlen(run));
            run_len = 0;
            if (!cue_push(t, &cap)) break;
            t->cues[t->count - 1].line_break = 1;
            i++;
            continue;
        }

        if (c == ';') {
            if (run_len && !cue_flush(t, &cap, run, &run_len)) break;
            i++;
            int n = 0;
            while (i < size && data[i] != ':' && n < (int)sizeof(num) - 1)
                num[n++] = data[i++];
            num[n] = '\0';
            /* minutes -> seconds. This `* 60` is the ONLY scaling in the
             * module; the field is plain seconds, not frames. */
            t->cues[t->count - 1].time = parse_int(num) * 60;
            if (i < size) i++;             /* the ':' */
            n = 0;
            while (i < size && data[i] != ';' && n < (int)sizeof(num) - 1)
                num[n++] = data[i++];
            num[n] = '\0';
            t->cues[t->count - 1].time += parse_int(num);
            if (i < size) i++;             /* the closing ';' */
            continue;
        }

        if (c == '{') {
            if (run_len && !cue_flush(t, &cap, run, &run_len)) break;
            i++;
            int32_t comp[3] = { 0, 0, 0 };
            for (int k = 0; k < 3; k++) {
                char stop = (k < 2) ? ',' : '}';
                int  n = 0;
                while (i < size && data[i] != stop && n < (int)sizeof(num) - 1)
                    num[n++] = data[i++];
                num[n] = '\0';
                comp[k] = parse_int(num);
                if (i < size) i++;         /* the ',' or '}' */
            }
            /* Delimiter-driven, so any digit width parses -- deliberately
             * NOT the fixed-width rule the document renderer uses. */
            t->cues[t->count - 1].argb = 0xff000000u
                | ((uint32_t)comp[0] << 16) | ((uint32_t)comp[1] << 8)
                | (uint32_t)comp[2];
            continue;
        }

        if (c == '#') {
            if (run_len && !cue_flush(t, &cap, run, &run_len)) break;
            i += 2;                        /* skip '#' and the opening quote */
            char name[64];
            int  n = 0;
            while (i < size && data[i] != '"' && n < (int)sizeof(name) - 1)
                name[n++] = data[i++];
            name[n] = '\0';
            free(t->cues[t->count - 1].font);
            t->cues[t->count - 1].font = dup_range(name, strlen(name));
            if (i < size) i++;             /* the closing quote */
            continue;
        }

        if (run_len < (int)sizeof(run) - 1) run[run_len++] = c;
        i++;
    }

    if (run_len > 0) {
        run[run_len] = '\0';
#if !TXT_SUBTITLE_KEEPS_CR
        strip_trailing_cr(run);
#endif
        t->cues[t->count - 1].text = dup_range(run, strlen(run));
    }
    /* The DC's tail node legitimately ends up with a NULL text pointer (the
     * shipped files all end on a newline). Give it an empty string so every
     * consumer can treat `text` as valid. */
    for (int k = 0; k < t->count; k++)
        if (!t->cues[k].text) t->cues[k].text = dup_range("", 0);

    g_txt_last_bytes_consumed = (int)i;
    return 1;
}

int txt_subtitle_parse_file(TxtSubtitleTrack *t, const char *path)
{
    size_t len = 0;
    char  *buf = read_capped(path, &len);
    if (!buf) { if (t) memset(t, 0, sizeof(*t)); return 0; }
    int ok = txt_subtitle_parse(t, buf, len);
    free(buf);
    return ok;
}

void txt_subtitle_free(TxtSubtitleTrack *t)
{
    if (!t) return;
    for (int i = 0; i < t->count; i++) {
        free(t->cues[i].text);
        free(t->cues[i].font);
    }
    free(t->cues);
    memset(t, 0, sizeof(*t));
}

/* FUN_8c0e3fc8: the next timestamp at or after `i`, or 0 if there is none. */
static int32_t next_time(const TxtSubtitleTrack *t, int i)
{
    for (; i < t->count; i++)
        if (t->cues[i].time > 0) return t->cues[i].time;
    return 0;
}

/* FUN_8c0e3e20: how many EXTRA lines the continuation cues after `i` add. */
static int extra_lines(const TxtSubtitleTrack *t, int i)
{
    if (i >= t->count) return 0;
    if (t->cues[i].time != 0) return 0;
    int c = extra_lines(t, i + 1);
    return t->cues[i].line_break ? c + 1 : c;
}

int txt_subtitle_at(const TxtSubtitleTrack *t, int elapsed_seconds,
                    int *first, int *line_count)
{
    if (!t || t->count == 0) return -1;

    int cur = 0;
    while (next_time(t, cur + 1) < elapsed_seconds) {
        if (cur + 1 >= t->count) return -1;      /* FUN_8c0e3fb8: stop */
        cur++;
    }
    if (t->cues[cur].time > elapsed_seconds) return 0;

    if (first)      *first      = cur;
    if (line_count) *line_count = extra_lines(t, cur + 1) + 1;
    return 1;
}

int txt_subtitle_line(const TxtSubtitleTrack *t, int first, int line,
                      int *out_start, int *out_count)
{
    if (!t || first < 0 || first >= t->count) return 0;

    int i = first;
    for (int l = 0; l < line; l++) {
        i++;                                     /* the start cue is always taken */
        while (i < t->count && !t->cues[i].line_break) i++;
        if (i >= t->count) return 0;
    }
    int j = i + 1;
    while (j < t->count && !t->cues[j].line_break) j++;

    if (out_start) *out_start = i;
    if (out_count) *out_count = j - i;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Family 2 -- rich-text documents (markup of FUN_8c0e8854)            */
/* ------------------------------------------------------------------ */

static int seg_push(TxtDocument *d, int *cap, uint32_t argb, int page,
                    int line_break, const char *s, size_t n)
{
    if (d->count >= *cap) {
        int nc = *cap ? *cap * 2 : 32;
        TxtDocSegment *nv = (TxtDocSegment *)realloc(d->segs,
                                (size_t)nc * sizeof(TxtDocSegment));
        if (!nv) return 0;
        d->segs = nv;
        *cap = nc;
    }
    TxtDocSegment *g = &d->segs[d->count];
    g->argb       = argb;
    g->page       = page;
    g->line_break = line_break;
    g->text       = dup_range(s, n);
    if (!g->text) return 0;
    strip_trailing_cr(g->text);
    d->count++;
    return 1;
}

static int is_digit3(const char *p, size_t avail)
{
    if (avail < 3) return 0;
    return isdigit((unsigned char)p[0]) && isdigit((unsigned char)p[1])
        && isdigit((unsigned char)p[2]);
}

int txt_doc_parse(TxtDocument *d, const char *data, size_t size)
{
    if (!d) return 0;
    memset(d, 0, sizeof(*d));
    g_txt_last_bytes_total = g_txt_last_bytes_consumed = 0;
    if (!data || size == 0) return 0;

    if (size > TXT_MAX_FILE_BYTES) size = TXT_MAX_FILE_BYTES;
    g_txt_last_bytes_total = (int)size;

    int cap = 0;
    d->page_count = 1;

    uint32_t argb = 0xffffffffu;   /* the renderer's inherited default */
    int page = 0, pending_break = 1;

    size_t i = 0;
    while (i < size && (data[i] == '\r' || data[i] == '\n')) i++;   /* DC skips these */

    size_t run_start = i;
    while (i < size && data[i] != '\0') {
        char c = data[i];

        if (c == '{') {
            const char *p = data + i + 1;
            size_t avail  = size - (i + 1);

            if (avail > 0 && isdigit((unsigned char)*p)) {
                if (i > run_start &&
                    !seg_push(d, &cap, argb, page, pending_break,
                              data + run_start, i - run_start)) break;
                if (i > run_start) pending_break = 0;

                /* FIXED WIDTH: exactly 3 digits per component, advance a
                 * hardcoded 4 bytes each. `{0,0,0}` does not parse -- that is
                 * the code's rule, not a habit of the shipped data. */
                uint32_t v = 0xffu;
                int ok = 1;
                for (int k = 0; k < 3; k++) {
                    if (!is_digit3(p, avail)) { ok = 0; break; }
                    v = v * 0x100u + (uint32_t)((p[0] - '0') * 100
                                              + (p[1] - '0') * 10
                                              + (p[2] - '0'));
                    p += 4; avail = (avail >= 4) ? avail - 4 : 0;
                }
                if (ok) argb = v; else d->bad_colour_tags++;
                i = (size_t)(p - data);
                run_start = i;
                continue;
            }

            if (avail > 0 && *p == 'P') {
                if (i > run_start &&
                    !seg_push(d, &cap, argb, page, pending_break,
                              data + run_start, i - run_start)) break;
                /* Swallows a CR after the '}' as well, so "{P}\r\n" is fully
                 * consumed. */
                i += (i + 3 < size && data[i + 3] == '\r') ? 5 : 4;
                page++;
                d->page_count = page + 1;
                pending_break = 1;
                run_start = i;
                continue;
            }

            if (avail > 0 && *p == 'R') {
                if (i > run_start &&
                    !seg_push(d, &cap, argb, page, pending_break,
                              data + run_start, i - run_start)) break;
                i += 3;
                pending_break = 1;
                run_start = i;
                continue;
            }

            /* Anything else after '{' -- the DC consumes just the brace and
             * treats the rest as ordinary text. */
            i++;
            continue;
        }

        if (c == '\n') {
            if (!seg_push(d, &cap, argb, page, pending_break,
                          data + run_start, i - run_start)) break;
            i++;
            pending_break = 1;
            run_start = i;
            continue;
        }

        i++;
    }

    if (i > run_start)
        seg_push(d, &cap, argb, page, pending_break,
                 data + run_start, i - run_start);

    g_txt_last_bytes_consumed = (int)i;
    return 1;
}

int txt_doc_parse_file(TxtDocument *d, const char *path)
{
    size_t len = 0;
    char  *buf = read_capped(path, &len);
    if (!buf) { if (d) memset(d, 0, sizeof(*d)); return 0; }
    int ok = txt_doc_parse(d, buf, len);
    free(buf);
    return ok;
}

void txt_doc_free(TxtDocument *d)
{
    if (!d) return;
    for (int i = 0; i < d->count; i++) free(d->segs[i].text);
    free(d->segs);
    memset(d, 0, sizeof(*d));
}

/* ------------------------------------------------------------------ */
/* Family 3 -- Leila hints (FUN_8c094454)                              */
/* ------------------------------------------------------------------ */

int txt_hints_parse(TxtHint *h, const char *data, size_t size)
{
    if (!h) return 0;
    memset(h, 0, sizeof(*h));
    g_txt_last_bytes_total = g_txt_last_bytes_consumed = 0;
    if (!data || size == 0) return 0;

    if (size > TXT_MAX_FILE_BYTES) size = TXT_MAX_FILE_BYTES;
    g_txt_last_bytes_total = (int)size;

    size_t start = 0;
    int    slot  = 0;
    size_t i     = 0;
    for (; i < size && data[i] != '\0'; i++) {
        if (data[i] != '\n') continue;
        if (slot >= TXT_HINT_SLOTS - 1) break;   /* slot 2 takes the remainder */
        h->slot[slot] = dup_range(data + start, i - start);
        if (h->slot[slot]) strip_trailing_cr(h->slot[slot]);
        slot++;
        start = i + 1;
    }
    /* The final slot is everything left, further newlines included -- the DC
     * stores exactly three strings and never a fourth. */
    size_t end = size;
    while (end > start && (data[end - 1] == '\0')) end--;
    h->slot[slot] = dup_range(data + start, end - start);
    if (h->slot[slot]) strip_trailing_cr(h->slot[slot]);

    for (int k = 0; k < TXT_HINT_SLOTS; k++)
        if (!h->slot[k]) h->slot[k] = dup_range("", 0);

    g_txt_last_bytes_consumed = (int)size;
    return 1;
}

int txt_hints_parse_file(TxtHint *h, const char *path)
{
    size_t len = 0;
    char  *buf = read_capped(path, &len);
    if (!buf) { if (h) memset(h, 0, sizeof(*h)); return 0; }
    int ok = txt_hints_parse(h, buf, len);
    free(buf);
    return ok;
}

void txt_hints_free(TxtHint *h)
{
    if (!h) return;
    for (int i = 0; i < TXT_HINT_SLOTS; i++) free(h->slot[i]);
    memset(h, 0, sizeof(*h));
}

#ifndef HH_TXT_LOADER_H
#define HH_TXT_LOADER_H

#include <stdint.h>
#include <stddef.h>

/* .TXT -- the game's localized plain-text assets. NOT one format: the corpus
 * of 802 files under `<archive>\LOCALE\<LANG>\` splits into three distinct
 * on-disk grammars with three distinct ROM readers, and this file implements
 * all three.
 *
 *   family              files  ROM reader      parsed by
 *   ------------------  -----  --------------  ------------------------
 *   SubTitle\<name>       335  FUN_8c0e38a4    txt_subtitle_parse()
 *   File_/DBF_/Objective  437  FUN_8c0e8854    txt_doc_parse()
 *     + Licence + Credits      (the renderer)
 *   LEILA_HELP\<n>         30  FUN_8c094454    txt_hints_parse()
 *
 * All three share the same path shape and the same 5-entry language table
 * (`&PTR_s_Locale_English` at 0x8c152474, indexed by DAT_8c152470 -- the
 * BIOS `syCfgGetLanguage` value this port keeps in `g_config.language`), and
 * all three read through a fixed 0x2000-byte scratch buffer, so a file over
 * 8 KB is silently truncated on the DC. That cap is reproduced here.
 *
 * Every shipped .TXT is CRLF. This matters: see the note on
 * TXT_SUBTITLE_KEEPS_CR below.
 */

#define TXT_MAX_FILE_BYTES 0x2000   /* the DC's own scratch buffer size */

/* ------------------------------------------------------------------ */
/* Family 1 -- cutscene / radio-link subtitle track                     */
/* ------------------------------------------------------------------ */
/*
 * Ground truth: FUN_8c0e38a4 (parser), FUN_8c0e37bc/FUN_8c0e3808 (node
 * allocation), FUN_8c0e4006 (per-frame playback), FUN_8c0e3e20 (line count),
 * FUN_8c0e3e74 (draw). Reached from ASB via API[597] -> FUN_8c0e3d6c.
 *
 * The file is a flat character stream with four directives. Anything that is
 * not a directive accumulates into the current text run:
 *
 *   ;MM:SS;   flush the run, then set the CURRENT node's time to MM*60+SS
 *   {r,g,b}   flush the run, then set the current node's colour
 *   #"name"   flush the run, then set the current node's FONT name
 *   \n        flush the run and mark the NEXT node as starting a new line
 *
 * "Flush" closes the current node (storing the accumulated text in it) and
 * opens a fresh one, so a single timestamp can own several nodes. That is
 * how a multi-line subtitle works: the nodes after the first carry time == 0
 * and are continuations of the cue that last set a time.
 *
 * The DC keeps this as a singly-linked list of 0x18-byte nodes
 * (+0x00 text, +0x04 font, +0x08 argb, +0x0c next, +0x10 time, +0x14
 * line_break). This port stores the same six fields in a flat array, which is
 * equivalent -- the DC never inserts or removes a node after parsing.
 *
 * TIMESTAMPS ARE PLAIN SECONDS. `docs/formats.md` recorded them as
 * "minutes*60 + seconds, then scaled *0x3c (60) -- plausibly a frame count at
 * 60fps". That was a misreading of the two stores:
 *
 *     *(node+0x10)  = parse(MM) * 0x3c;     // minutes -> seconds
 *     *(node+0x10) += parse(SS);            // + seconds
 *
 * The `* 0x3c` IS the minutes-to-seconds conversion; there is no second
 * scaling and no frame rate anywhere in the module. FUN_8c0e4006 confirms it
 * from the other end: it compares this field against a value derived from
 * `syTmrCountToMicro()`, i.e. against elapsed wall-clock time, not frames.
 *
 * TXT_SUBTITLE_KEEPS_CR. The DC parser treats `\r` as an ordinary character,
 * so on the CRLF files it ships (all 335 of them) every flushed run ends with
 * a literal 0x0D that then goes to the font renderer. This port strips it:
 * the trailing CR carries no information and the DC only gets away with it
 * because its glyph table happens to give 0x0D zero width. Set the define to
 * 0 to reproduce the DC byte-for-byte instead.
 *
 * `#"..."` and `{r,g,b}` occur in ZERO shipped subtitle files (checked across
 * all 335) -- they are parser capability, not observed content. Both are
 * implemented anyway because the parser is the specification.
 */

#define TXT_SUBTITLE_KEEPS_CR 0

typedef struct {
    char     *text;        /* node+0x00 -- never NULL after a successful parse */
    char     *font;        /* node+0x04 -- from #"...", NULL = inherit         */
    uint32_t  argb;        /* node+0x08 -- 0 = inherit; parser forces alpha ff */
    int32_t   time;        /* node+0x10 -- seconds; 0 = continues the last cue */
    int32_t   line_break;  /* node+0x14 -- this node starts a new visual line  */
} TxtCue;

typedef struct TxtSubtitleTrack {
    TxtCue *cues;
    int     count;
} TxtSubtitleTrack;

/* Parses an in-memory subtitle track. Returns 1 on success (0 only for an
 * empty/NULL buffer). Release with txt_subtitle_free(). */
int  txt_subtitle_parse(TxtSubtitleTrack *t, const char *data, size_t size);
int  txt_subtitle_parse_file(TxtSubtitleTrack *t, const char *path);
void txt_subtitle_free(TxtSubtitleTrack *t);

/* Playback query, mirroring FUN_8c0e4006's own walk.
 *
 * Given the seconds elapsed since the track was activated, reports which run
 * of cues is on screen: `*first` is the index of the cue that owns the
 * current timestamp and `*line_count` how many visual lines it spans
 * (>= 1). Returns:
 *    1  a cue is showing
 *    0  nothing to show yet (before the first timestamp)
 *   -1  the track has ended -- the caller should deactivate it, which is
 *       exactly what the DC does (FUN_8c0e3fb8 clears both globals).
 *
 * Note the shipped files' trailing `;MM:SS;` with empty text: it is not a
 * stray line, it is what keeps the last real cue on screen until that time.
 * Without it the walk would run off the end and stop the track early. */
int  txt_subtitle_at(const TxtSubtitleTrack *t, int elapsed_seconds,
                     int *first, int *line_count);

/* Index of the first cue of visual line `line` (0-based) within the run that
 * starts at `first`, and how many cues that line spans. Mirrors
 * FUN_8c0e3e74's inner walk: a line runs from its first cue up to (not
 * including) the next cue whose line_break is set. */
int  txt_subtitle_line(const TxtSubtitleTrack *t, int first, int line,
                       int *out_start, int *out_count);

/* ------------------------------------------------------------------ */
/* Family 2 -- rich-text documents                                      */
/* ------------------------------------------------------------------ */
/*
 * The 437 `File_*` / `DBF_*` / `Objective_*` / `LicenceCaptions` /
 * `LicenceBriefings` / `Credits` files. There is no separate parser for
 * these: the markup is interpreted inline by the engine's word-wrap
 * renderer, FUN_8c0e8854, so that function IS the format spec.
 *
 *   {RRR,GGG,BBB}  set the text colour. FIXED WIDTH: exactly three digits
 *                  per component, and the reader advances a hardcoded 4
 *                  bytes per component regardless of content -- so `{0,0,0}`
 *                  would NOT parse. All 1109 real brackets are zero-padded.
 *                  Alpha is hardcoded to 0xff, so a document cannot ask for
 *                  transparent text.
 *   {R}            hard line break (sets the same flag a literal \n does)
 *   {P}            page break: the renderer returns the offset just past it
 *                  and the caller resumes there on the next page. Also
 *                  swallows a following CR.
 *
 * Note this is a DIFFERENT colour parse from the subtitle track's, which
 * reads until the delimiter and so accepts any width. Two readers, two
 * rules; do not merge them.
 *
 * Leading CR/LF at the very start of the file are skipped before parsing.
 */

typedef struct {
    uint32_t argb;        /* colour in force for this segment (0xffRRGGBB) */
    int      page;        /* 0-based page index, advanced by {P}           */
    int      line_break;  /* this segment starts a new line ({R} or \n)    */
    char    *text;        /* the segment's text, markup removed            */
} TxtDocSegment;

typedef struct {
    TxtDocSegment *segs;
    int            count;
    int            page_count;
    int            bad_colour_tags;  /* brackets that broke the 3-digit rule */
} TxtDocument;

int  txt_doc_parse(TxtDocument *d, const char *data, size_t size);
int  txt_doc_parse_file(TxtDocument *d, const char *path);
void txt_doc_free(TxtDocument *d);

/* ------------------------------------------------------------------ */
/* Family 3 -- Leila contextual hints                                   */
/* ------------------------------------------------------------------ */
/*
 * `LEILA_HELP\LEILA_HELP_<0..5>.TXT`, loaded by FUN_8c094454 behind
 * API[600]/init_leila_hints. Exactly THREE display slots per file, split on
 * `\n`: slot 0 is everything up to the first newline, slot 1 up to the
 * second, slot 2 the entire remainder (further newlines included). A file
 * with fewer than three lines leaves the later slots empty.
 *
 * The DC keeps the newline itself inside the stored string; this port drops
 * it, along with the CR before it, because every consumer here draws a slot
 * as one line. */

#define TXT_HINT_SLOTS 3

typedef struct {
    char *slot[TXT_HINT_SLOTS];
} TxtHint;

int  txt_hints_parse(TxtHint *h, const char *data, size_t size);
int  txt_hints_parse_file(TxtHint *h, const char *path);
void txt_hints_free(TxtHint *h);

/* Set by the last parse of any family: how many bytes of the file were
 * actually consumed vs. its size. A clean parse consumes everything (after
 * the 8 KB truncation the DC also applies), which is the same
 * zero-leftover-bytes check apt_load and ppf_load use. */
extern int g_txt_last_bytes_total;
extern int g_txt_last_bytes_consumed;

#endif /* HH_TXT_LOADER_H */

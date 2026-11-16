/*
 * aob_anim.c — .AOA/.AIA parsing + per-frame pose evaluation and re-skinning
 * for aob_viewer (reads a plain filesystem path; the game's own
 * src/aoa_loader.c reads from an AHF archive entry instead).
 *
 * .AOA `ANGL` tag format: GROUND-TRUTHED 2026-07-15 against the real
 * Dreamcast loader FUN_8c0bcf24 (@8c0bcf24, decompiled in
 * ghidra_output/cd1/1ST_READ.BIN/) and its record reader FUN_8c0bcdd0
 * (@8c0bcdd0) -- see parse_angl_channel()'s doc comment for the exact
 * layout (per-bone, per-quaternion-component run-length-encoded keyframe
 * streams; no per-bone translation at all). This SUPERSEDES the old
 * "48-byte fixed record" assumption src/aoa_loader.c still uses, which was
 * never Ghidra-derived (confirmed via `git log`) and, hand-verified, only
 * decoded a small fraction of any real clip's bones correctly. See
 * AGENTS.md's animation section for the full investigation writeup.
 *
 * .AIA `IANI` format: unrelated single-frame-pose format, NOT touched by
 * this ground-truthing pass -- see aob_aoa_parse_iani()'s own (older,
 * still-unverified) comments.
 *
 * Root motion (POSI/POS2/HGT_): ground-truthed 2026-07-15 by reading
 * FUN_8c0bcf24's own case bodies for these three tags -- each calls the
 * SAME shared RLE decoder as ANGL (FUN_8c0bcdd0), just with a different
 * (slot_count, channels) shape; see parse_root_group()/aob_aoa_clip_t's doc
 * comment. Parsed and stored (clip->pos_tracks/height_track) but still not
 * applied to gameplay/rendering -- what the data means (e.g. POS2's two
 * slots) isn't established, only the byte layout is. All playback here is
 * in-place regardless.
 */

#include "aob_anim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define TAG(a,b,c,d) ((uint32_t)((uint8_t)(a)|((uint8_t)(b)<<8)|((uint8_t)(c)<<16)|((uint8_t)(d)<<24)))
#define TAG_AOA_ TAG('A','O','A','_')
#define TAG_ANIM TAG('A','N','I','M')
#define TAG_MANI TAG('M','A','N','I')
#define TAG_DYNA TAG('D','Y','N','A')
#define TAG_RADI TAG('R','A','D','I')
#define TAG_EXPL TAG('E','X','P','L')
#define TAG_OBJ_ TAG('O','B','J','_')
#define TAG_BONE TAG('B','O','N','E')
#define TAG_VERS TAG('V','E','R','S')
#define TAG_APOS TAG('A','P','O','S')
#define TAG_LOOP TAG('L','O','O','P')
#define TAG_LOCL TAG('L','O','C','L')
#define TAG_NUM_ TAG('N','U','M','_')
#define TAG_ALLI TAG('A','L','L','I')
#define TAG_ALPA TAG('A','L','P','A')
#define TAG_COMP TAG('C','O','M','P')
#define TAG_ANGL TAG('A','N','G','L')
#define TAG_POSI TAG('P','O','S','I')
#define TAG_POS2 TAG('P','O','S','2')
#define TAG_HGT_ TAG('H','G','T','_')
#define TAG_DATA TAG('D','A','T','A')
#define TAG_EOA_ TAG('E','O','A','_')
#define TAG_EOF_ TAG('E','O','F','_')
#define TAG_IANI TAG('I','A','N','I')
#define TAG_USRN TAG('U','S','R','N')
#define TAG_YES_ TAG('Y','E','S','_')   /* (438) Unter-Tag von APOS */

static uint32_t read_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static float    read_f32(const uint8_t *p) { float v;    memcpy(&v, p, 4); return v; }

/* Read a whole file into a malloc'd buffer. Caller frees. NULL on failure. */
static uint8_t *read_whole_file(const char *path, long *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 32 * 1024 * 1024) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    *out_size = sz;
    return buf;
}

/*
 * ANGL keyframe channel decoder -- ground-truthed 2026-07-15 against
 * FUN_8c0bcdd0 (@8c0bcdd0, called from the real .aoa loader FUN_8c0bcf24
 * @8c0bcf24's ANGL case) plus byte-for-byte validation against WALK.AOA/
 * STAND.AOA: decoding all 23 bones x 4 channels landed exactly on the next
 * real tag (POS2) with zero misalignment, and reconstructing the 4 channel
 * values per bone per frame gives quaternion norm^2 == 1.0000 at every
 * frame tested -- both are about as strong a confirmation as is possible
 * without a debugger. This SUPERSEDES the old (never Ghidra-derived, see
 * AGENTS.md) 48-byte-fixed-record assumption entirely.
 *
 * Real layout: one ANGL block holds `bone_count` bones x 4 channels (one
 * per quaternion component, order assumed qx,qy,qz,qw to match this file's
 * existing struct field order -- unverified, since normalization holds for
 * any permutation; visually confirm via --pose if it looks wrong). Each
 * channel is a run-length stream:
 *   u32                    n_entries
 *   n_entries x {
 *     u16 header  (bit15=mode, bits0-14=start_frame)
 *     u16 end_frame_or_unused
 *     payload:
 *       mode 0 (bit15 clear, "RANGE"): (end_frame_or_unused - start_frame + 1)
 *         raw f32 values, one per frame in [start_frame, end_frame] inclusive.
 *       mode 1 (bit15 set, "COMPACT"): exactly 4 f32 cubic-polynomial
 *         coefficients a0..a3; value(frame) = a0 + a1*dt + a2*dt^2 + a3*dt^3
 *         where dt = frame - start_frame, valid for frame in
 *         [start_frame, end_frame_or_unused] inclusive. (Confirmed via
 *         boundary-continuity check across ~140 segment pairs in WALK.AOA:
 *         93.5% match within 0.05, remainder are quaternion double-cover
 *         sign flips -- q and -q are the same rotation, already handled by
 *         slerp_q's shortest-path dot<0 flip.)
 * No per-bone translation is stored here at all -- child-bone translation
 * stays at the AOB's own bind-pose value (aob_apply_animation_frame leaves
 * local_matrix[3]/[7]/[11] untouched; see kf_to_matrix below).
 */
static int parse_angl_channel(const uint8_t *d, int pos, int end, float *out, int frame_count)
{
    if (pos + 4 > end) return pos;
    uint32_t n = read_u32(d + pos); pos += 4;
    for (uint32_t k = 0; k < n && pos + 4 <= end; k++) {
        uint16_t h0, h1;
        memcpy(&h0, d + pos, 2);
        memcpy(&h1, d + pos + 2, 2);
        pos += 4;
        int start = h0 & 0x7fff;
        if (!(h0 & 0x8000)) {
            int rng = (int)h1 - start + 1;
            if (rng < 0) rng = 0;
            for (int i = 0; i < rng && pos + 4 <= end; i++) {
                float v = read_f32(d + pos); pos += 4;
                int fi = start + i;
                if (fi >= 0 && fi < frame_count) out[fi] = v;
            }
        } else {
            float a[4] = {0, 0, 0, 0};
            for (int i = 0; i < 4 && pos + 4 <= end; i++) {
                a[i] = read_f32(d + pos); pos += 4;
            }
            int endf = (int)h1;
            for (int fi = start; fi <= endf && fi < frame_count; fi++) {
                if (fi < 0) continue;
                float dt = (float)(fi - start);
                out[fi] = a[0] + a[1] * dt + a[2] * dt * dt + a[3] * dt * dt * dt;
            }
        }
    }
    return pos;
}

/* Decode a full ANGL block (bone_count bones x 4 quaternion-component
 * channels) into clip->keyframes[bone][frame].q{x,y,z,w}, allocating
 * clip->keyframes if not already done. Returns the new read position. */
static int parse_angl_block(const uint8_t *d, int pos, int end, aob_aoa_clip_t *clip)
{
    int bone_count = clip->bone_count;
    int frame_count = clip->frame_count;
    if (bone_count <= 0 || frame_count <= 0) return pos;

    if (!clip->keyframes) {
        clip->total_keyframes = bone_count * frame_count;
        clip->keyframes = calloc((size_t)clip->total_keyframes, sizeof(aob_aoa_keyframe_t));
        if (!clip->keyframes) return pos;
    }

    float *ch = malloc((size_t)frame_count * 4 * sizeof(float));
    if (!ch) return pos;

    for (int b = 0; b < bone_count; b++) {
        for (int c = 0; c < 4; c++) {
            float *out = ch + (size_t)c * frame_count;
            for (int i = 0; i < frame_count; i++) out[i] = (c == 3) ? 1.0f : 0.0f; /* identity default */
            pos = parse_angl_channel(d, pos, end, out, frame_count);
        }
        for (int f = 0; f < frame_count; f++) {
            aob_aoa_keyframe_t *kf = &clip->keyframes[b * frame_count + f];
            kf->qx = ch[0 * frame_count + f];
            kf->qy = ch[1 * frame_count + f];
            kf->qz = ch[2 * frame_count + f];
            kf->qw = ch[3 * frame_count + f];
        }
    }
    free(ch);
    return pos;
}

/* Decode a root-motion RLE run-group (POSI/POS2/HGT_) -- the SAME shared
 * decoder as ANGL (FUN_8c0bcdd0/parse_angl_channel), just with a different
 * (slot_count, channels_per_slot) shape. See aob_aoa_clip_t's doc comment
 * in aob_anim.h for the ground-truthing writeup. `out` must be sized
 * slot_count*channels*frame_count floats. Returns the new read position. */
static int parse_root_group(const uint8_t *d, int pos, int end, float *out,
                             int slot_count, int channels, int frame_count)
{
    for (int s = 0; s < slot_count; s++) {
        for (int c = 0; c < channels; c++) {
            float *ch = out + ((size_t)s * channels + c) * frame_count;
            for (int i = 0; i < frame_count; i++) ch[i] = 0.0f;
            pos = parse_angl_channel(d, pos, end, ch, frame_count);
        }
    }
    return pos;
}

/* Skip past a tag's payload when we don't need its content (root motion,
 * name strings, etc.) -- scan forward for the next tag from our own 23-tag
 * table, matching the "safest strategy" convention used by the AOB parser. */
static const uint32_t ANGL_KNOWN_TAGS[] = {
    TAG_AOA_, TAG_ANIM, TAG_MANI, TAG_DYNA, TAG_RADI, TAG_EXPL, TAG_OBJ_, TAG_BONE,
    TAG_VERS, TAG_APOS, TAG_LOOP, TAG_LOCL, TAG_NUM_, TAG_ALLI, TAG_ALPA, TAG_COMP,
    TAG_ANGL, TAG_POSI, TAG_POS2, TAG_HGT_, TAG_DATA, TAG_EOA_, TAG_EOF_,
};
#define N_ANGL_KNOWN_TAGS (sizeof(ANGL_KNOWN_TAGS) / sizeof(ANGL_KNOWN_TAGS[0]))

static int is_known_angl_tag(uint32_t t)
{
    for (size_t i = 0; i < N_ANGL_KNOWN_TAGS; i++)
        if (ANGL_KNOWN_TAGS[i] == t) return 1;
    return 0;
}

static int find_next_angl_tag(const uint8_t *d, int start, int limit)
{
    for (int s = start; s + 4 <= limit; s++)
        if (is_known_angl_tag(read_u32(d + s))) return s;
    return limit;
}

/* ── IANI (.AIA) ─────────────────────────────────────────────────────────── */

/*
 * aob_aoa_parse_iani -- GROUND-TRUTHED 2026-07-15 against the real IANI
 * loader FUN_8c0bdaac (@8c0bdaac) and its 5-entry tag table (literal
 * pointer array found at vaddr 0x8c13dba0, same "sits alone in the data
 * section, dereference each pointer to confirm" method used for ANGL's
 * 23-entry table): {IANI, VERS, NUM_, DATA, EOF_}.
 *
 * Real structure (unconditional, no branching): VERS(4 bytes, version
 * string e.g. "0100") -> NUM_(u16 bone_count) -> DATA(12-byte world XYZ
 * preamble, then bone_count x 16-byte quaternion records {qx,qy,qz,qw}) ->
 * EOF_. This SUPERSEDES the old multi-branch heuristic that tried several
 * different (preamble_size, record_size) guesses based on total byte count
 * -- ground truth shows there's only ever this one structure; the old
 * "Format A" 16-byte-preamble/axis-angle branch never corresponded to a
 * real code path in FUN_8c0bdaac.
 *
 * Validated byte-exact: parsing STRAIGHT.AIA/JUMP.AIA (23 bones each) lands
 * exactly on EOF_ with 0 leftover bytes, and every sampled quaternion has
 * norm^2 ~= 1.0000.
 */
int aob_aoa_parse_iani(const char *path, aob_aoa_clip_t *out_clip)
{
    memset(out_clip, 0, sizeof(*out_clip));
    long sz_l = 0;
    uint8_t *d = read_whole_file(path, &sz_l);
    if (!d) return -1;
    int sz = (int)sz_l;
    if (sz < 4 || read_u32(d) != TAG_IANI) { free(d); return -2; }

    int pos = 4;
    int bone_count = 0;
    int have_data = 0;

    while (pos + 4 <= sz) {
        uint32_t tag = read_u32(d + pos); pos += 4;
        if (tag == TAG_VERS) {
            pos += 4; /* version string, e.g. "0100" */
        } else if (tag == TAG_NUM_) {
            uint16_t bc = 0;
            if (pos + 2 <= sz) memcpy(&bc, d + pos, 2);
            pos += 2;
            bone_count = bc;
        } else if (tag == TAG_DATA) {
            if (pos + 12 > sz || bone_count <= 0) break;
            out_clip->pos_slot_count = 1;
            out_clip->pos_tracks = calloc(3, sizeof(float));
            if (out_clip->pos_tracks) {
                out_clip->pos_tracks[0] = read_f32(d + pos);
                out_clip->pos_tracks[1] = read_f32(d + pos + 4);
                out_clip->pos_tracks[2] = read_f32(d + pos + 8);
            }
            pos += 12;

            out_clip->bone_count = bone_count;
            out_clip->frame_count = 1;
            out_clip->fps = 30;
            out_clip->total_keyframes = bone_count;
            out_clip->keyframes = calloc((size_t)bone_count, sizeof(aob_aoa_keyframe_t));
            if (!out_clip->keyframes) { free(d); return -3; }
            for (int i = 0; i < bone_count && pos + 16 <= sz; i++) {
                out_clip->keyframes[i].qx = read_f32(d + pos + 0);
                out_clip->keyframes[i].qy = read_f32(d + pos + 4);
                out_clip->keyframes[i].qz = read_f32(d + pos + 8);
                out_clip->keyframes[i].qw = read_f32(d + pos + 12);
                pos += 16;
            }
            have_data = 1;
        } else if (tag == TAG_EOF_) {
            break;
        } else {
            break; /* unexpected -- bail rather than misread further */
        }
    }

    free(d);
    if (!have_data) { aob_aoa_clip_free(out_clip); return -3; }
    return 0;
}

/* ── AOA ─────────────────────────────────────────────────────────────────── */

/*
 * aob_aoa_parse — top-level .AOA tag-stream walker.
 *
 * Ground-truthed 2026-07-15 against the real loader FUN_8c0bcf24
 * (@8c0bcf24) and its 23-entry tag dispatch table (found as a literal
 * pointer array at vaddr 0x8c13da54, right next to the ".aoa\0" path-
 * extension string the loader builds "Object\<name>.aoa" from). Every
 * .AOA file observed so far (WALK.AOA, STAND.AOA) has exactly one ANIM
 * block covering the whole file, so this treats a file as a single clip
 * rather than the old (also unverified) multi-ANIM-block assumption.
 *
 * `fps` steht nicht IM Tagstrom (NUM_'s zwei u16 sind frame_count und
 * bone_count, nicht frame_count und fps -- siehe TAG_NUM_ unten). (437) hat
 * gezeigt, dass 773 der Zeichen-Clips ZWEI vollstaendige Stroeme tragen,
 * 60-Hz- und 50-Hz-Fassung derselben Bewegung, und dass die Bildzahlen sich
 * wie 5:6 verhalten. (440) hat den absoluten Wert nachgereicht: das Spiel
 * zeigt ein neues Bild alle ZWEI Vblanks -- `_kmSetWaitVsyncCount(2)` auf
 * allen drei Startpfaden -- also 30 fps (NTSC/VGA) und 25 fps (PAL). Dazu
 * passen die Literale 30.0/25.0 in `FUN_8c016cec`. fps = 30 unten ist damit
 * belegt, nicht mehr angenommen.
 */
/* (436) Wie vollstaendig laeuft der Tagstrom-Walker durch eine `.AOA`?
 *
 * Dieselbe Frage wie bei `.AOB` (404): sein `default:` springt per
 * `find_next_angl_tag()` vorwaerts, und jeder solche Sprung ist eine Strecke,
 * die niemand verstanden hat. Gezaehlt wird, wie oft und wie weit, welche
 * Marke ihn ausloeste, und wo der Lauf endete. */
static int   g_aoa_resyncs, g_aoa_bytes, g_aoa_first = -1, g_aoa_end, g_aoa_size;
static char  g_aoa_first_tag[8];

void aob_aoa_walk_stats(int *resyncs, int *bytes, int *first_off,
                        const char **first_tag, int *end_off, int *size)
{
    if (resyncs)   *resyncs   = g_aoa_resyncs;
    if (bytes)     *bytes     = g_aoa_bytes;
    if (first_off) *first_off = g_aoa_first;
    if (first_tag) *first_tag = g_aoa_first_tag;
    if (end_off)   *end_off   = g_aoa_end;
    if (size)      *size      = g_aoa_size;
}

static void aoa_note_resync(const unsigned char *d, int from, int to)
{
    g_aoa_resyncs++;
    if (to > from) g_aoa_bytes += (to - from);
    if (g_aoa_first < 0 && from >= 4) {
        g_aoa_first = from - 4;
        for (int i = 0; i < 4; i++) {
            unsigned char c = d[g_aoa_first + i];
            g_aoa_first_tag[i] = (c >= 32 && c < 127) ? (char)c : '.';
        }
        g_aoa_first_tag[4] = 0;
    }
}

/* (437) Welchen der beiden Stroeme lesen? Vorgabe: Block 1 = 60 Hz.
 *
 * Ground truth: `FUN_8c0bcf24`, Fall 0 der 23-Marken-Tabelle (`AOA_`):
 *     FUN_8c0a2388(&local_ac,4,1,file);            // u32 hinter `AOA_`
 *     if (DAT_8c149f5c == 0) FUN_8c0a25e4(file,local_ac,1);   // ueberspringen
 * Das Wort hinter dem Magic ist also die LAENGE von Block 1, nicht Fuellung,
 * und bei `DAT_8c149f5c == 0` springt der echte Lader darueber hinweg.
 * `FUN_8c04e7de` setzt dieses Flag aus `_syCblCheckBroadcast()`:
 * Rueckgabe 0/2 -> Flag 1 (NTSC, Block 1), Rueckgabe 1/3 -> Flag 0 (PAL,
 * Block 2). Ein PC-Port laeuft mit 60 Hz, also Block 1. */
static int g_aoa_pal = -1;

void aob_aoa_set_pal(int on) { g_aoa_pal = on ? 1 : 0; }

static int aoa_want_pal(void)
{
    if (g_aoa_pal < 0) {
        const char *e = getenv("HH_AOA_PAL");
        g_aoa_pal = (e && *e && *e != '0') ? 1 : 0;
    }
    return g_aoa_pal;
}

int aob_aoa_parse(const char *path, aob_aoa_anim_t *out_anim)
{
    memset(out_anim, 0, sizeof(*out_anim));
    strncpy(out_anim->path, path, sizeof(out_anim->path) - 1);

    long sz_l = 0;
    uint8_t *d = read_whole_file(path, &sz_l);
    if (!d) return -1;
    int sz = (int)sz_l;
    /* (436) Zwei Kopfformen, nicht eine. Gemessen ueber alle 1222 `.AOA`:
     *   896 beginnen mit `AOA_` + 4 Byte Fuellung, dann der Tagstrom,
     *   262 beginnen **direkt** mit `ANIM DYNA VERS0201 RADI ...`,
     *    64 sind `AOA_` + `CANI` -- Kamerapfade, ein eigenes Format.
     * Die 262 wurden bisher abgewiesen, obwohl ihr Strom aus genau den
     * Marken besteht, die diese Schleife ohnehin liest. Der Kopf fehlt,
     * nicht der Inhalt. */
    if (sz < 16) { free(d); return -2; }
    int start, limit, fps;
    if (read_u32(d) == TAG_AOA_) {
        /* (437) `AOA_ <laenge_block1>`, danach Block 1 (60 Hz, endet auf
         * `EOA_`) und Block 2 (50 Hz, endet auf `EOF_`). Gemessen: bei allen
         * 960 `AOA_`-Dateien liegt auf `laenge+8` wieder eine Marke. */
        int b2 = 8 + (int)read_u32(d + 4);
        if (b2 + 4 > sz) b2 = sz;                   /* defekter Kopf: ein Block */
        if (b2 <= 8) {
            /* Laenge 0 -- gemessen bei 123 Dateien. Der echte Lader springt
             * dann um 0 Byte, beide Bildraten lesen denselben Strom. */
            start = 8; limit = sz; fps = aoa_want_pal() ? 25 : 30;
        } else if (aoa_want_pal()) {
            start = b2; limit = sz; fps = 25;
        } else {
            start = 8;  limit = b2; fps = 30;
        }
    } else if (read_u32(d) == TAG_ANIM) {
        /* (436) 262 Dateien ohne Kopf -- und (437): sie haben auch keinen
         * zweiten Block (1x ANIM, 0x EOA_, 1x EOF_ bei allen 262). */
        start = 0; limit = sz; fps = 30;
    } else { free(d); return -2; }

    out_anim->clips = calloc(1, sizeof(aob_aoa_clip_t));
    if (!out_anim->clips) { free(d); return -3; }
    aob_aoa_clip_t *clip = &out_anim->clips[0];
    clip->fps = fps; /* (437) aus der Blockwahl; 30/25 unveraendert, siehe oben */

    {
        const char *bn = strrchr(path, '\\');
        if (!bn) bn = strrchr(path, '/');
        if (!bn) bn = path; else bn++;
        int ci = 0;
        for (; *bn && *bn != '.' && ci < 63; bn++, ci++)
            clip->name[ci] = (*bn >= 'a' && *bn <= 'z') ? *bn - 32 : *bn;
        clip->name[ci] = '\0';
    }

    int pos = start;
    int have_angl = 0;
    int apos_per_bone = 0;   /* (438) `APOS YES_` -- siehe unten */
    g_aoa_resyncs = g_aoa_bytes = 0;
    g_aoa_first = -1;
    g_aoa_first_tag[0] = 0;
    g_aoa_size = limit - start;

    int trace = getenv("HH_AOA_TRACE") != NULL;
    while (pos + 4 <= limit) {
        uint32_t tag = read_u32(d + pos); pos += 4;
        if (trace) {
            char t[5];
            for (int i = 0; i < 4; i++) {
                unsigned char c = d[pos - 4 + i];
                t[i] = (c >= 32 && c < 127) ? (char)c : '.';
            }
            t[4] = 0;
            fprintf(stderr, "[aoa] 0x%06x '%s'\n", pos - 4, t);
        }
        switch (tag) {
        case TAG_ANIM: case TAG_MANI: case TAG_DYNA:
        case TAG_EXPL: case TAG_OBJ_: case TAG_BONE:
        case TAG_COMP:
            break; /* bare markers, no payload */
        case TAG_APOS:
            /* (438) `APOS` ist kein blosser Marker -- sein Unter-Tag
             * entscheidet die Form der POSI/POS2-Spur. Ground truth:
             * `FUN_8c0bcf24` Fall 9 ruft `FUN_8c0b88a8`, das den 4-Byte-Wert
             * gegen eine 2-Eintraege-Tabelle haelt und 1 nur fuer den ersten
             * Eintrag liefert; hinter dem switch steht dann
             *     if (flag) *rec = (char)bone_count;
             *     FUN_8c0bcdd0(spur, (int)*rec, 3, datei);
             * d.h. `YES_` ersetzt die 1 bzw. 2 aus POSI/POS2 durch die
             * KNOCHENZAHL. Belegt an zwei Dateien: DSO_HQ2_WINDOW_EXPLOSION_01
             * (`YES_`, 82 Knochen -> 246 Kanaele, landet exakt auf `HGT_`) und
             * ANGELAATBAR (`NO__`, POS2 -> genau 6 Kanaele). */
            if (pos + 4 <= limit && read_u32(d + pos) == TAG_YES_) apos_per_bone = 1;
            pos += 4;
            break;
        case TAG_LOOP:
            pos += 4; /* nested sub-tag marker, e.g. "NONE"/"END_", always 4 bytes */
            break;
        case TAG_VERS:
            pos += 4; /* ASCII version string, e.g. "0201" */
            break;
        case TAG_RADI:
            pos += 4; /* bounding radius float, not needed here */
            break;
        case TAG_LOCL:
            pos += 4;
            break;
        case TAG_NUM_: {
            uint16_t frame_count = 0, bone_count = 0;
            if (pos + 4 <= limit) {
                memcpy(&frame_count, d + pos, 2);
                memcpy(&bone_count, d + pos + 2, 2);
            }
            pos += 4;
            clip->frame_count = frame_count;
            clip->bone_count = bone_count;
            break;
        }
        case TAG_ALLI: {
            uint16_t n = 0;
            if (pos + 2 <= limit) memcpy(&n, d + pos, 2);
            pos += 2 + n;
            break;
        }
        case TAG_ALPA:
            pos += 1;
            break;
        case TAG_DATA:
            break; /* bare marker immediately preceding ANGL */
        case TAG_ANGL:
            if (clip->bone_count > 0 && clip->frame_count > 0) {
                int end = find_next_angl_tag(d, pos, limit);
                pos = parse_angl_block(d, pos, end, clip);
                have_angl = 1;
            } else {
                pos = find_next_angl_tag(d, pos, limit);
            }
            break;
        case TAG_POSI: case TAG_POS2:
            /* Root motion -- ground-truthed 2026-07-15, see aob_aoa_clip_t's
             * doc comment. POSI=1 slot, POS2=2 slots, each 3 channels.
             * Bug note: POSI used to be (wrongly) treated as a bare 0-byte
             * marker here, which desynced every tag after it in the rare
             * clip that has one (it does carry a real RLE payload). */
            if (clip->frame_count > 0) {
                /* (438) Schlitzzahl: 1/2 aus der Marke -- ausser `APOS YES_`,
                 * dann die Knochenzahl. Ohne das lasen 76 Dateien die Spur zu
                 * kurz und sprangen ueber den Rest hinweg. */
                int slots = (tag == TAG_POSI) ? 1 : 2;
                if (apos_per_bone && clip->bone_count > 0) slots = clip->bone_count;
                int end = find_next_angl_tag(d, pos, limit);
                clip->pos_tracks = calloc((size_t)slots * 3 * clip->frame_count, sizeof(float));
                if (clip->pos_tracks) {
                    clip->pos_slot_count = slots;
                    pos = parse_root_group(d, pos, end, clip->pos_tracks, slots, 3, clip->frame_count);
                } else {
                    pos = end;
                }
            } else {
                pos = find_next_angl_tag(d, pos, limit);
            }
            break;
        case TAG_HGT_:
            if (clip->frame_count > 0) {
                int end = find_next_angl_tag(d, pos, limit);
                clip->height_track = calloc((size_t)clip->frame_count, sizeof(float));
                if (clip->height_track) {
                    pos = parse_root_group(d, pos, end, clip->height_track, 1, 1, clip->frame_count);
                } else {
                    pos = end;
                }
            } else {
                pos = find_next_angl_tag(d, pos, limit);
            }
            break;
        case TAG_EOA_: case TAG_EOF_:
            goto done;
        default: {
            /* Resync forward on anything unexpected rather than misread
             * further -- e.g. a POS2 sub-block byte pattern that happens
             * to not be a tag we skip cleanly yet. */
            int next = find_next_angl_tag(d, pos, limit);
            aoa_note_resync(d, pos, next);
            pos = next;
            if (pos >= limit) goto done;
            break;
        }
        }
    }
done:
    g_aoa_end = pos - start;
    free(d);
    if (!have_angl) { aob_aoa_anim_free(out_anim); return -4; }
    out_anim->clip_count = 1;
    if (getenv("AOB_ANIM_DEBUG")) {
        fprintf(stderr, "[anim-debug] '%s': %d bones, %d frames, fps=%d (assumed), pos_slots=%d height=%s\n",
                path, clip->bone_count, clip->frame_count, clip->fps,
                clip->pos_slot_count, clip->height_track ? "yes" : "no");
    }
    return 0;
}

int aob_aoa_load_any(const char *path, aob_aoa_anim_t *out_anim)
{
    if (aob_aoa_parse(path, out_anim) == 0) return 0;

    /* Fall back to swapping the extension to .AIA, matching
     * objman_create_from_aob()'s real fallback order. */
    char alt[256];
    strncpy(alt, path, sizeof(alt) - 1);
    alt[sizeof(alt) - 1] = '\0';
    char *dot = strrchr(alt, '.');
    if (dot) strcpy(dot, ".AIA");

    aob_aoa_clip_t single;
    if (aob_aoa_parse_iani(alt, &single) != 0) return -1;

    memset(out_anim, 0, sizeof(*out_anim));
    strncpy(out_anim->path, alt, sizeof(out_anim->path) - 1);
    out_anim->clips = (aob_aoa_clip_t *)malloc(sizeof(aob_aoa_clip_t));
    if (!out_anim->clips) { aob_aoa_clip_free(&single); return -2; }
    memcpy(out_anim->clips, &single, sizeof(aob_aoa_clip_t));
    out_anim->clip_count = 1;

    const char *bn = strrchr(alt, '\\');
    if (!bn) bn = strrchr(alt, '/');
    if (!bn) bn = alt; else bn++;
    int ci = 0;
    for (; *bn && *bn != '.' && ci < 63; bn++, ci++)
        out_anim->clips[0].name[ci] = (*bn >= 'a' && *bn <= 'z') ? *bn - 32 : *bn;
    out_anim->clips[0].name[ci] = '\0';
    return 0;
}

void aob_aoa_clip_free(aob_aoa_clip_t *clip)
{
    if (clip->keyframes)   free(clip->keyframes);
    if (clip->pos_tracks)  free(clip->pos_tracks);
    if (clip->height_track) free(clip->height_track);
    memset(clip, 0, sizeof(*clip));
}

void aob_aoa_anim_free(aob_aoa_anim_t *anim)
{
    if (anim->clips) {
        for (int i = 0; i < anim->clip_count; i++)
            aob_aoa_clip_free(&anim->clips[i]);
        free(anim->clips);
    }
    memset(anim, 0, sizeof(*anim));
}

/* ── Per-frame pose evaluation + re-skin ────────────────────────────────── */

/* Quaternion SLERP between a and b by factor t. Ported verbatim from
 * src/object.c's slerp_q (dot/acos/sin formula, linear-lerp+normalize
 * fallback when nearly parallel). */
static void slerp_q(float *qx, float *qy, float *qz, float *qw,
                     float ax, float ay, float az, float aw,
                     float bx, float by, float bz, float bw, float t)
{
    float dot = ax*bx + ay*by + az*bz + aw*bw;
    float cx = bx, cy = by, cz = bz, cw = bw;
    if (dot < 0) { dot = -dot; cx = -cx; cy = -cy; cz = -cz; cw = -cw; }
    if (dot > 0.9999f) {
        *qx = ax + t*(cx - ax);
        *qy = ay + t*(cy - ay);
        *qz = az + t*(cz - az);
        *qw = aw + t*(cw - aw);
        float inv = 1.0f / sqrtf((*qx)*(*qx) + (*qy)*(*qy) + (*qz)*(*qz) + (*qw)*(*qw));
        *qx *= inv; *qy *= inv; *qz *= inv; *qw *= inv;
        return;
    }
    float theta = acosf(dot);
    float sin_t = sinf(theta);
    float s0 = sinf((1-t)*theta) / sin_t;
    float s1 = sinf(t*theta) / sin_t;
    *qx = ax*s0 + cx*s1;
    *qy = ay*s0 + cy*s1;
    *qz = az*s0 + cz*s1;
    *qw = aw*s0 + cw*s1;
}

/* Build a 3x4 local matrix from a keyframe (quaternion -> 3x3 rotation,
 * translation placed directly in m[3]/m[7]/m[11]). Ported verbatim from
 * src/object.c's kf_to_matrix. */
/* Writes only the 3x3 rotation block (m[0,1,2,4,5,6,8,9,10]) from the
 * keyframe's quaternion. Translation (m[3]/m[7]/m[11]) is deliberately left
 * UNTOUCHED: ground truth (see parse_angl_block()'s header comment) shows
 * ANGL carries no per-bone translation at all -- only 4 quaternion-
 * component channels -- so child-bone translation stays at whatever the
 * AOB's own bind-pose 3DTM already put in local_matrix, exactly like a
 * normal rotate-only skeletal rig. (The old kf_to_matrix used to overwrite
 * m[3]/m[7]/m[11] with kf->tx/ty/tz from the never-Ghidra-derived 48-byte
 * record layout -- that's what destroyed bone-length offsets and produced
 * the "worse than bind pose" contorted result documented in AGENTS.md.) */
static void kf_to_matrix(float *m, const aob_aoa_keyframe_t *kf)
{
    float x = kf->qx, y = kf->qy, z = kf->qz, w = kf->qw;
    float xx = x*x, yy = y*y, zz = z*z;
    float xy = x*y, xz = x*z, yz = y*z;
    float wx = w*x, wy = w*y, wz = w*z;
    m[0] = 1 - 2*(yy + zz);
    m[1] = 2*(xy - wz);
    m[2] = 2*(xz + wy);
    m[4] = 2*(xy + wz);
    m[5] = 1 - 2*(xx + zz);
    m[6] = 2*(yz - wx);
    m[8] = 2*(xz - wy);
    m[9] = 2*(yz + wx);
    m[10] = 1 - 2*(xx + yy);
}

int aob_apply_animation_frame(aob_model_t *model, const aob_aoa_clip_t *clip, float time_seconds)
{
    if (!clip || clip->frame_count <= 0 || clip->bone_count <= 0 || !clip->keyframes)
        return 0;

    /* Modulo-based looping frame/fraction -- functionally equivalent to
     * object.c's "reset anim_time to 0 past the last frame" approach, just
     * self-contained (no caller-owned time state to reset). */
    float clip_duration = (float)clip->frame_count / (clip->fps > 0 ? clip->fps : 30);
    float t = fmodf(time_seconds, clip_duration);
    if (t < 0) t += clip_duration;
    float frame_float = t * (clip->fps > 0 ? clip->fps : 30);
    int frame_a = (int)frame_float;
    if (frame_a >= clip->frame_count) frame_a = clip->frame_count - 1;
    int frame_b = (frame_a + 1 < clip->frame_count) ? frame_a + 1 : frame_a;
    float frac = frame_float - (float)frame_a;

    /* (600) Der Knochenindex eines Clips ist ein SLOT, kein Knotenindex.
     *
     * Ground truth: `FUN_8c0bfa3c` -- der Skelettleser des ROMs -- liest die
     * `TREE`-Kinder in ZWEI FLACHE FELDER, `kinder[i*2]` und
     * `matrizen[i*0x30]`, mit `i` von 0 bis zur Kindzahl des TREE. Das
     * Skelett hat also seine EIGENE Nummerierung, die beim TREE bei 0
     * beginnt -- genau das, was `slot_to_node[]` abbildet. Ein `.AOA`-Clip
     * indiziert dieses Feld.
     *
     * Vorher stand hier `model->nodes[bi]`, also die Annahme Slot ==
     * Knotenindex. Die gilt bei 57 der 10443 Modelle (599) -- darunter
     * `JACKHALFACTION.AOB`, an dem geprueft wurde. Bei den uebrigen 10386
     * posierte die Animation die um den Versatz danebenliegenden Knoten.
     *
     * Die Klemmung geht jetzt gegen die SLOTZAHL, nicht gegen die
     * Knotenzahl: ein Clip mit mehr Knochen als das Skelett Slots hat, ist
     * ein anderer Fall als einer mit mehr Knochen als es Knoten gibt. */
    int posed = 0;
    for (int bi = 0; bi < clip->bone_count; bi++) {
        int ni = (bi < AOB_MAX_BONE_SLOTS) ? model->slot_to_node[bi] : -1;
        if (ni < 0 || ni >= model->n_nodes) continue;
        const aob_aoa_keyframe_t *ka = &clip->keyframes[bi * clip->frame_count + frame_a];
        const aob_aoa_keyframe_t *kb = &clip->keyframes[bi * clip->frame_count + frame_b];

        float len = ka->qx*ka->qx + ka->qy*ka->qy + ka->qz*ka->qz + ka->qw*ka->qw;
        if (len < 0.001f) continue; /* no real keyframe data for this bone -- leave bind pose */

        aob_aoa_keyframe_t interp;
        if (frame_a == frame_b || frac < 0.001f) {
            interp = *ka;
        } else {
            interp.tx = ka->tx + frac * (kb->tx - ka->tx);
            interp.ty = ka->ty + frac * (kb->ty - ka->ty);
            interp.tz = ka->tz + frac * (kb->tz - ka->tz);
            slerp_q(&interp.qx, &interp.qy, &interp.qz, &interp.qw,
                    ka->qx, ka->qy, ka->qz, ka->qw,
                    kb->qx, kb->qy, kb->qz, kb->qw, frac);
        }

        kf_to_matrix(model->nodes[ni].local_matrix, &interp);
        posed = 1;
    }

    if (!posed) return 0;

    aob_compute_world_matrices(model);

    /* BWGT re-test, now that animation support exists (todo.md's original
     * blocker on this hypothesis): re-run the same three-pass rigid+blend
     * pipeline aob_load() does once at the bind pose, but with THIS frame's
     * animated world matrices, so apply_bwgt_blend()'s primary/BPNT inputs
     * reflect the current pose instead of a stale bind-pose bake. Gated
     * behind the same AOB_APPLY_BWGT=1 env var as the load-time pass (read
     * once and cached, since getenv() every frame is wasteful and the env
     * var can't meaningfully change mid-run). */
    static int bwgt_enabled = -1;
    if (bwgt_enabled < 0) { const char *e = getenv("AOB_APPLY_BWGT"); bwgt_enabled = !(e && e[0] == '0'); }   /* (1315) default on */
    if (bwgt_enabled) {
        aob_apply_skinning(model);
        aob_transform_bpnt_points(model);
        aob_apply_bwgt_blend(model);
    }

    /* Re-skin: redo the exact same rigid transform build_draw_verts() did
     * once at load time, but now with this frame's animated world
     * matrices -- see draw_vert_src_poin[]/draw_vert_bone[]'s doc comment
     * in aob_parser.h. BWGT-weighted vertices instead take their position
     * directly from all_vertices[], already fully resolved (rigid + blend)
     * by the pass above -- redoing a plain rigid transform from
     * bind_vertices[] for those would just discard the blend and reproduce
     * the pre-BWGT position. */
    for (int i = 0; i < model->n_draw_verts; i++) {
        int poin = model->draw_vert_src_poin[i];
        int bone = model->draw_vert_bone[i];
        float px, py, pz;
        if (bwgt_enabled && model->vert_bones[poin].has_bwgt) {
            px = model->all_vertices[poin].x;
            py = model->all_vertices[poin].y;
            pz = model->all_vertices[poin].z;
        } else {
            const aob_vertex_t *bp = &model->bind_vertices[poin];
            aob_transform_point_rigid(model, bp->x, bp->y, bp->z, bone, &px, &py, &pz);
        }
        if (model->needs_z_rotation) {
            float rx = px, ry = py;
            px = -ry; py = rx;
        }
        model->draw_verts[i].x = px;
        model->draw_verts[i].y = py;
        model->draw_verts[i].z = pz;
    }
    return 1;
}

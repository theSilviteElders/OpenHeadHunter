#include "aoa_loader.h"
#include "ahf_manager.h"
#include "video_mode.h"   /* (1232) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t read_u32(const uint8_t *p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static float read_f32(const uint8_t *p) {
    float v;
    memcpy(&v, p, 4);
    return v;
}

/* 23-entry tag set from the real loader's dispatch table (ground-truthed
 * 2026-07-15 against FUN_8c0bcf24 @8c0bcf24, see aoa_parse()'s header
 * comment). Used both to bound an ANGL block and to resync past tags whose
 * payload we don't parse (POS2/HGT_ root motion, etc.) without risking
 * misreading raw floats as tags. */
static const uint32_t AOA_KNOWN_TAGS[] = {
    TAG_AOA_, TAG_ANIM, TAG_MANI, TAG_DYNA, TAG_RADI, TAG_EXPL, TAG_OBJ_, TAG_BONE,
    TAG_VERS, TAG_APOS, TAG_LOOP, TAG_LOCL, TAG_NUM_, TAG_ALLI, TAG_ALPA, TAG_COMP,
    TAG_ANGL, TAG_POSI, TAG_POS2, TAG_HGT_, TAG_DATA, TAG_EOA_, TAG_EOF_,
};
#define N_AOA_KNOWN_TAGS (sizeof(AOA_KNOWN_TAGS) / sizeof(AOA_KNOWN_TAGS[0]))

static int is_known_aoa_tag(uint32_t t)
{
    for (size_t i = 0; i < N_AOA_KNOWN_TAGS; i++)
        if (AOA_KNOWN_TAGS[i] == t) return 1;
    return 0;
}

// Scan forward for the next tag from AOA_KNOWN_TAGS. Returns `limit` if none found.
static int find_next_aoa_tag(const uint8_t *d, int start, int limit)
{
    for (int s = start; s + 4 <= limit; s++)
        if (is_known_aoa_tag(read_u32(d + s))) return s;
    return limit;
}

/*
 * ANGL keyframe channel decoder -- ground-truthed 2026-07-15 against
 * FUN_8c0bcdd0 (@8c0bcdd0, called from the real .aoa loader FUN_8c0bcf24
 * @8c0bcf24's ANGL case). Independently confirmed twice: once here and once
 * in sdk/external/aob_viewer/aob_anim.c (byte-exact parse termination onto
 * the next real tag across all bones/channels of WALK.AOA/STAND.AOA, plus
 * reconstructed quaternion norm^2 == 1.0000 at every frame tested). This
 * SUPERSEDES the old 48-byte-fixed-record layout entirely -- that layout
 * was never Ghidra-derived (confirmed via `git log`: its origin commit
 * cites no FUN_ addresses) and only decoded a small fraction of any real
 * clip's bones correctly.
 *
 * Real layout: one ANGL block holds `bone_count` bones x 4 channels (one
 * per quaternion component, order qx,qy,qz,qw matching this struct's field
 * order -- unverified since normalization holds for any permutation, but
 * visually confirmed correct via aob_viewer's --pose). Each channel is a
 * run-length stream:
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
 *         [start_frame, end_frame_or_unused] inclusive.
 * No per-bone translation is stored here at all -- see AoaBoneKeyframe's
 * doc comment in aoa_loader.h and kf_to_matrix() in object.c.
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

/* Decode a root-motion RLE run-group (POSI/POS2/HGT_) -- the SAME shared
 * decoder as ANGL (FUN_8c0bcdd0/parse_angl_channel), just with a different
 * (slot_count, channels_per_slot) shape. See AoaClip's doc comment in
 * aoa_loader.h for the ground-truthing writeup. `out` must be sized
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

/* Decode a full ANGL block (bone_count bones x 4 quaternion-component
 * channels) into clip->keyframes[bone][frame].q{x,y,z,w}. Assumes
 * clip->keyframes was already allocated by the caller (aoa_parse) once
 * bone_count/frame_count are known from NUM_. Returns the new read position. */
static int parse_angl_block(const uint8_t *d, int pos, int end, AoaClip *clip)
{
    int bone_count = clip->bone_count;
    int frame_count = clip->frame_count;
    if (bone_count <= 0 || frame_count <= 0 || !clip->keyframes) return pos;

    float *ch = malloc((size_t)frame_count * 4 * sizeof(float));
    if (!ch) return pos;

    for (int b = 0; b < bone_count; b++) {
        for (int c = 0; c < 4; c++) {
            float *out = ch + (size_t)c * frame_count;
            for (int i = 0; i < frame_count; i++) out[i] = (c == 3) ? 1.0f : 0.0f; /* identity default */
            pos = parse_angl_channel(d, pos, end, out, frame_count);
        }
        for (int f = 0; f < frame_count; f++) {
            AoaBoneKeyframe *kf = &clip->keyframes[b * frame_count + f];
            kf->qx = ch[0 * frame_count + f];
            kf->qy = ch[1 * frame_count + f];
            kf->qz = ch[2 * frame_count + f];
            kf->qw = ch[3 * frame_count + f];
        }
    }
    free(ch);
    return pos;
}

// ─── IANI parser (.AIA files) ────────────────────────────────────────────

/*
 * aoa_parse_iani -- GROUND-TRUTHED 2026-07-15 against the real IANI loader
 * FUN_8c0bdaac (@8c0bdaac) and its 5-entry tag table (literal pointer array
 * at vaddr 0x8c13dba0): {IANI, VERS, NUM_, DATA, EOF_}.
 *
 * Real structure (unconditional, no branching): VERS(4 bytes, version
 * string e.g. "0100") -> NUM_(u16 bone_count) -> DATA(12-byte world XYZ
 * preamble, then bone_count x 16-byte quaternion records {qx,qy,qz,qw}) ->
 * EOF_. This SUPERSEDES the old multi-branch heuristic (Format A/B guesses
 * based on total byte count) -- ground truth shows there's only ever this
 * one structure; "Format A" never corresponded to a real code path.
 *
 * Validated byte-exact: parsing STRAIGHT.AIA/JUMP.AIA (23 bones each) lands
 * exactly on EOF_ with 0 leftover bytes, every sampled quaternion has
 * norm^2 ~= 1.0000. See sdk/external/aob_viewer/aob_anim.c's parallel
 * aob_aoa_parse_iani() for the same fix applied there first.
 */
int aoa_parse_iani(const char *path, AoaClip *out_clip)
{
    memset(out_clip, 0, sizeof(*out_clip));
    if (!game_ahf_find_entry(path)) return -1;
    int sz = game_ahf_entry_size();
    const uint8_t *d = (const uint8_t *)game_ahf_entry_data();
    if (!d || sz < 4) return -1;
    if (read_u32(d) != TAG_IANI) return -2;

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
            out_clip->keyframes = calloc(bone_count, sizeof(AoaBoneKeyframe));
            if (!out_clip->keyframes) return -4;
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

    if (!have_data) { aoa_clip_free(out_clip); return -3; }
    return 0;
}

// ─── AOA parser ─────────────────────────────────────────────────────────

int aoa_parse(const char *path, AoaAnim *out_anim)
{
    memset(out_anim, 0, sizeof(*out_anim));
    strncpy(out_anim->path, path, sizeof(out_anim->path) - 1);

    if (!game_ahf_find_entry(path)) return -1;
    int sz = game_ahf_entry_size();
    const uint8_t *d = (const uint8_t *)game_ahf_entry_data();
    if (!d || sz < 16) return -2;

    int off = 0;
    if (read_u32(d) == TAG_AOA_) off = 8;

    int clip_cap = 4;
    out_anim->clips = calloc(clip_cap, sizeof(AoaClip));
    if (!out_anim->clips) return -3;

    while (off + 4 <= sz) {
        uint32_t tag = read_u32(d + off);
        off += 4;
        switch (tag) {
        case TAG_ANIM: {
            /* Ground-truthed 2026-07-15 sequential per-tag dispatch against
             * the real loader FUN_8c0bcf24 (@8c0bcf24) and its 23-entry tag
             * table (literal pointer array at vaddr 0x8c13da54) -- replaces
             * the old two-phase lookahead + 48-byte-fixed-ANGL-record scan.
             * See parse_angl_channel()'s header comment and AGENTS.md for
             * the full writeup; independently confirmed a second time in
             * sdk/external/aob_viewer/aob_anim.c. */
            int frame_count = 0, bone_count = 0;
            int have_angl = 0;
            int alli_off = 0, alli_n = 0;                /* (1722) */
            int hit_eof = 0;
            int apos_yes = 0;   /* (1231) */
            AoaClip *clip = NULL;

            while (off + 4 <= sz) {
                uint32_t tag2 = read_u32(d + off); off += 4;
                switch (tag2) {
                case TAG_MANI: case TAG_DYNA: case TAG_EXPL: case TAG_OBJ_:
                case TAG_BONE: case TAG_COMP:
                    break; /* bare markers, no payload */
                case TAG_APOS: case TAG_LOOP:
                    /* (1231) APOS YES_: FUN_8c0bcf24 sets the flag S[0x91], and
                     * its POS2 case then takes the slot count from the BONE
                     * count instead of 2 (0x8c0bd390..0x8c0bd3a8) -- one
                     * position track per bone, which FUN_8c0ca488 writes into
                     * bone k's translation (k > 0).  112 ANIM blocks: debris
                     * of DSO_BARREL_EXPLOSION, FX_WOODBOX*, FX_*GLASSBREAK ...
                     * HH_AOA_APOS=0 = old fixed 2 slots. */
                    if (tag2 == TAG_APOS && off + 4 <= sz) {
                        static int apos_on = -1;
                        if (apos_on < 0) { const char *e = getenv("HH_AOA_APOS"); apos_on = !(e && e[0] == '0'); }
                        apos_yes = apos_on && memcmp(d + off, "YES_", 4) == 0;
                    }
                    off += 4; /* nested sub-tag marker, e.g. "NO__"/"END_", always 4 bytes */
                    break;
                case TAG_VERS:
                    off += 4; /* ASCII version string, e.g. "0201" */
                    break;
                case TAG_RADI:
                    off += 4; /* bounding radius float, not needed here */
                    break;
                case TAG_LOCL:
                    off += 4;
                    break;
                case TAG_NUM_: {
                    uint16_t fc16 = 0, bc16 = 0;
                    if (off + 4 <= sz) {
                        memcpy(&fc16, d + off, 2);
                        memcpy(&bc16, d + off + 2, 2);
                    }
                    off += 4;
                    /* NUM_'s two u16 fields are frame_count then bone_count
                     * -- NOT frame_count/fps like the pre-ground-truth code
                     * assumed. fps isn't encoded anywhere in this format. */
                    frame_count = fc16;
                    bone_count = bc16;
                    break;
                }
                case TAG_ALLI: {
                    uint16_t n = 0;
                    if (off + 2 <= sz) memcpy(&n, d + off, 2);
                    if (off + 2 + n <= sz) { alli_off = off + 2; alli_n = n; }   /* (1722) before DATA/ANGL */
                    off += 2 + n;
                    break;
                }
                case TAG_ALPA:
                    off += 1;
                    break;
                case TAG_DATA:
                    break; /* bare marker immediately preceding ANGL */
                case TAG_ANGL:
                    if (!clip && frame_count > 0 && bone_count > 0) {
                        if (bone_count > AOA_MAX_BONES) bone_count = AOA_MAX_BONES;
                        if (frame_count > AOA_MAX_FRAMES) frame_count = AOA_MAX_FRAMES;
                        if (out_anim->clip_count >= clip_cap) {
                            clip_cap *= 2;
                            AoaClip *nc = realloc(out_anim->clips, clip_cap * sizeof(AoaClip));
                            if (nc) out_anim->clips = nc;
                        }
                        if (out_anim->clip_count < clip_cap) {
                            clip = &out_anim->clips[out_anim->clip_count];
                            memset(clip, 0, sizeof(*clip));
                            clip->bone_count = bone_count;
                            clip->frame_count = frame_count;
                            clip->fps = 30; /* not encoded in this format */
                            clip->total_keyframes = bone_count * frame_count;
                            clip->keyframes = calloc((size_t)clip->total_keyframes, sizeof(AoaBoneKeyframe));
                            if (alli_n > 0 && alli_n == bone_count * frame_count &&
                                (clip->alli = malloc((size_t)alli_n)) != NULL)
                                memcpy(clip->alli, d + alli_off, (size_t)alli_n);   /* (1722) */
                            /* Clip name: basename of path without extension,
                             * upper-cased. Enables API[25] to find clips by
                             * name ("STAND", "CROUCH_WALK", etc.). */
                            const char *bn = strrchr(path, '\\');
                            if (!bn) bn = strrchr(path, '/');
                            if (!bn) bn = path; else bn++;
                            int ci = 0;
                            for (; *bn && *bn != '.' && ci < 63; bn++, ci++)
                                clip->name[ci] = (*bn >= 'a' && *bn <= 'z') ? *bn - 32 : *bn;
                            clip->name[ci] = '\0';
                            if (out_anim->clip_count > 0) {
                                char suffix[8];
                                snprintf(suffix, sizeof(suffix), "_%d", out_anim->clip_count);
                                strncat(clip->name, suffix, 63 - strlen(clip->name));
                            }
                        }
                    }
                    if (clip && clip->keyframes) {
                        int end = find_next_aoa_tag(d, off, sz);
                        off = parse_angl_block(d, off, end, clip);
                        have_angl = 1;
                    } else {
                        off = find_next_aoa_tag(d, off, sz);
                    }
                    break;
                case TAG_POSI: case TAG_POS2:
                    /* Root motion -- ground-truthed 2026-07-15, see
                     * AoaClip's doc comment in aoa_loader.h. POSI=1 slot,
                     * POS2=2 slots, each 3 channels. Bug note: POSI used to
                     * be (wrongly) treated as a bare 0-byte marker, which
                     * desynced every tag after it in the rare clip that has
                     * one (it does carry a real RLE payload). */
                    if (clip && clip->frame_count > 0) {
                        int slots = (tag2 == TAG_POSI) ? 1 : (apos_yes && clip->bone_count > 0 ? clip->bone_count : 2);   /* (1231) */
                        int end = find_next_aoa_tag(d, off, sz);
                        clip->pos_tracks = calloc((size_t)slots * 3 * clip->frame_count, sizeof(float));
                        if (clip->pos_tracks) {
                            clip->pos_slot_count = slots;
                            off = parse_root_group(d, off, end, clip->pos_tracks, slots, 3, clip->frame_count);
                        } else {
                            off = end;
                        }
                    } else {
                        off = find_next_aoa_tag(d, off, sz);
                    }
                    break;
                case TAG_HGT_:
                    if (clip && clip->frame_count > 0) {
                        int end = find_next_aoa_tag(d, off, sz);
                        clip->height_track = calloc((size_t)clip->frame_count, sizeof(float));
                        if (clip->height_track) {
                            off = parse_root_group(d, off, end, clip->height_track, 1, 1, clip->frame_count);
                        } else {
                            off = end;
                        }
                    } else {
                        off = find_next_aoa_tag(d, off, sz);
                    }
                    break;
                case TAG_EOA_:
                    goto anim_block_done;
                case TAG_EOF_:
                    hit_eof = 1;
                    goto anim_block_done;
                default:
                    /* Resync forward on anything unexpected rather than
                     * misread further. */
                    off = find_next_aoa_tag(d, off, sz);
                    if (off >= sz) { hit_eof = 1; goto anim_block_done; }
                    break;
                }
            }
            hit_eof = 1;
anim_block_done:
            if (clip && have_angl && clip->keyframes) {
                out_anim->clip_count++;
            } else if (clip) {
                /* Allocated but never got usable ANGL data -- discard. */
                aoa_clip_free(clip);
            }
            if (getenv("AOA_DEBUG")) {
                fprintf(stderr, "[aoa-debug] '%s': have_angl=%d bones=%d frames=%d pos_slots=%d height=%s\n",
                        path, have_angl, bone_count, frame_count,
                        clip ? clip->pos_slot_count : 0,
                        (clip && clip->height_track) ? "yes" : "no");
            }
            if (hit_eof) goto done;
            break;
        }

        case TAG_EOF_:
            goto done;

        default:
            break;
        }
    }

done:
    /* (1232) The second ANIM block is the 50-Hz take: FUN_8c0bcf24's AOA_
     * case reads the u32 after the tag and, when the 60-Hz flag
     * DAT_8c149f5c is 0, fseeks past the first block (0x8c0bd1c4..d1da).
     * 465 of 612 non-camera .AOA carry two blocks, frame ratio 1.2 = 30/25.
     * Name lookups take clips[0], so in 50-Hz mode that is the second block,
     * played at 25 clip frames/s.  HH_AOA_PAL=0 = always the first block. */
    if (out_anim->clip_count >= 2 && !video_60hz()) {
        static int pal_on = -1;
        if (pal_on < 0) { const char *e = getenv("HH_AOA_PAL"); pal_on = !(e && e[0] == '0'); }
        if (pal_on) {
            AoaClip t = out_anim->clips[0];
            out_anim->clips[0] = out_anim->clips[1];
            out_anim->clips[1] = t;
            out_anim->clips[0].fps = 25;
        }
    }
    return out_anim->clip_count > 0 ? 0 : -5;
}

/* Append a single AOA (or IANI) file as one new clip into an existing AoaAnim.
 * The clip name is derived from the file basename (uppercase, no extension).
 * Returns 0 on success, negative on failure. */
int aoa_append_clip_from_path(AoaAnim *anim, const char *path)
{
    if (!anim || !path) return -1;

    /* Parse the file into a temporary AoaAnim */
    AoaAnim tmp;
    memset(&tmp, 0, sizeof(tmp));
    int ret = aoa_parse(path, &tmp);
    if (ret != 0) {
        /* Fall back to IANI single-clip format */
        AoaClip single;
        memset(&single, 0, sizeof(single));
        if (aoa_parse_iani(path, &single) != 0)
            return -2;
        tmp.clips = (AoaClip *)malloc(sizeof(AoaClip));
        if (!tmp.clips) {
            aoa_clip_free(&single);
            return -3;
        }
        memcpy(tmp.clips, &single, sizeof(AoaClip));
        tmp.clip_count = 1;
    }
    if (tmp.clip_count == 0) { free(tmp.clips); return -4; }

    /* Derive clip name from the file path basename for the first (and usually
     * only) clip added — subsequent clips in a multi-ANIM AOA already carry
     * their names from aoa_parse(). */
    {
        const char *bn = strrchr(path, '\\');
        if (!bn) bn = strrchr(path, '/');
        if (!bn) bn = path; else bn++;
        int ci = 0;
        for (; *bn && *bn != '.' && ci < 63; bn++, ci++)
            tmp.clips[0].name[ci] = (*bn >= 'a' && *bn <= 'z') ? *bn - 32 : *bn;
        tmp.clips[0].name[ci] = '\0';
    }

    /* Extend anim->clips array and shallow-copy all clips from tmp */
    AoaClip *nc = (AoaClip *)realloc(anim->clips,
                      (anim->clip_count + tmp.clip_count) * sizeof(AoaClip));
    if (!nc) { free(tmp.clips); return -5; }
    anim->clips = nc;
    for (int i = 0; i < tmp.clip_count; i++)
        memcpy(&anim->clips[anim->clip_count + i], &tmp.clips[i], sizeof(AoaClip));
    anim->clip_count += tmp.clip_count;

    /* Free only the array — clip internals (keyframes, pos_tracks, height_track) now owned by anim */
    free(tmp.clips);
    return 0;
}

// ─── cleanup ────────────────────────────────────────────────────────────

void aoa_clip_free(AoaClip *clip)
{
    if (clip->keyframes)    free(clip->keyframes);
    if (clip->pos_tracks)   free(clip->pos_tracks);
    if (clip->height_track) free(clip->height_track);
    free(clip->alli);
    memset(clip, 0, sizeof(*clip));
}

void aoa_anim_free(AoaAnim *anim)
{
    if (anim->clips) {
        for (int i = 0; i < anim->clip_count; i++)
            aoa_clip_free(&anim->clips[i]);
        free(anim->clips);
    }
    memset(anim, 0, sizeof(*anim));
}

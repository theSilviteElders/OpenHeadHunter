#include "aoa_loader.h"
#include "ahf_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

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

#define ANGL_RECORD_SIZE 48

// Search for next DATA sub-tag (POS2, HGT_, EOA_, EOF_) starting from start.
// Returns the tag value and offset just past the tag.
// Returns 0 if none found.
static int find_next_tag(const uint8_t *d, int start, int limit,
                         uint32_t *tag_out, int *tag_start)
{
    for (int s = start; s + 4 <= limit; s++) {
        uint32_t t = read_u32(d + s);
        if (t == TAG_POS2 || t == TAG_HGT_ ||
            t == TAG_EOA_ || t == TAG_EOF_) {
            *tag_out = t;
            *tag_start = s;
            return 1;
        }
    }
    return 0;
}

// Parse raw 48-byte ANGL records from `start` to `end` (exclusive).
static int parse_angl_records(const uint8_t *d, int start, int end,
                              AoaClip *clip)
{
    int bone_count = clip->bone_count;
    int frame_count = clip->frame_count;
    if (bone_count <= 0 || frame_count <= 0) return 0;

    clip->total_keyframes = bone_count * frame_count;
    clip->keyframes = calloc(clip->total_keyframes, sizeof(AoaBoneKeyframe));
    if (!clip->keyframes) {
        fprintf(stderr, "[aoa] calloc failed: %d * %d\n", bone_count, frame_count);
        return 0;
    }

    int count = 0;
    int off = start;
    while (off + ANGL_RECORD_SIZE <= end) {
        uint32_t hdr = read_u32(d + off);
        int bi = hdr & 0xFFFF;
        int fi = 0;
        // frame_index is u16 (1-based) at offset +24
        {
            uint16_t f16;
            memcpy(&f16, d + off + 24, 2);
            if (f16 > 0 && (int)(f16 - 1) < frame_count)
                fi = (int)(f16 - 1);
        }
        float tx = read_f32(d + off + 8);
        float ty = read_f32(d + off + 12);
        float tz = read_f32(d + off + 16);
        float qx = read_f32(d + off + 32);
        float qy = read_f32(d + off + 36);
        float qz = read_f32(d + off + 40);
        float qw = read_f32(d + off + 44);
        // If quaternion is 3-component (qw ≈ 0), compute implied qw
        float qlen2 = qx*qx + qy*qy + qz*qz + qw*qw;
        if (qlen2 < 0.5f || qlen2 > 1.5f) {
            float iqw = 1.0f - (qx*qx + qy*qy + qz*qz);
            if (iqw > 0) qw = sqrtf(iqw); else qw = 0;
        }
        if (bi < bone_count && fi >= 0 && fi < frame_count) {
            int idx = bi * frame_count + fi;
            clip->keyframes[idx].tx = tx;
            clip->keyframes[idx].ty = ty;
            clip->keyframes[idx].tz = tz;
            clip->keyframes[idx].qx = qx;
            clip->keyframes[idx].qy = qy;
            clip->keyframes[idx].qz = qz;
            clip->keyframes[idx].qw = qw;
            count++;
        }
        off += ANGL_RECORD_SIZE;
    }
    return count;
}

// ─── IANI parser (.AIA files) ────────────────────────────────────────────

int aoa_parse_iani(const char *path, AoaClip *out_clip)
{
    memset(out_clip, 0, sizeof(*out_clip));
    if (!game_ahf_find_entry(path)) return -1;
    int sz = game_ahf_entry_size();
    const uint8_t *d = (const uint8_t *)game_ahf_entry_data();
    if (!d || sz < 16) return -1;
    if (read_u32(d) != TAG_IANI) return -2;

    int off = 4;
    int bone_count = 0;
    int data_off = 0, data_end = sz;

    while (off + 4 <= sz) {
        uint32_t tag = read_u32(d + off);
        off += 4;
        switch (tag) {
        case TAG_VERS:
            if (off + 4 <= sz) off += 4;
            break;
        case TAG_NUM_:
            if (off + 2 <= sz) {
                memcpy(&bone_count, d + off, 2);
                off += 2;
            }
            break;
        case TAG_DATA:
            data_off = off;
            break;
        case TAG_EOF_:
            data_end = off - 4;
            goto parse_iani;
        default:
            break;
        }
    }

parse_iani:
    if (!data_off || bone_count <= 0) return -3;

    out_clip->bone_count = bone_count;
    out_clip->frame_count = 1;
    out_clip->fps = 30;
    out_clip->total_keyframes = bone_count;
    out_clip->keyframes = calloc(bone_count, sizeof(AoaBoneKeyframe));
    if (!out_clip->keyframes) return -4;

    int avail = data_end - data_off;
    int rec_size = 0;
    if (avail % bone_count == 0) {
        rec_size = avail / bone_count;
    }

    // Try to parse as per-bone records of various sizes
    if (rec_size == 20) {
        // Layout: u32 flags + 4 × f32 quaternion
        for (int i = 0; i < bone_count && data_off + i * 20 + 20 <= data_end; i++) {
            int p = data_off + i * 20;
            out_clip->keyframes[i].qx = read_f32(d + p + 4);
            out_clip->keyframes[i].qy = read_f32(d + p + 8);
            out_clip->keyframes[i].qz = read_f32(d + p + 12);
            out_clip->keyframes[i].qw = read_f32(d + p + 16);
        }
    } else if (rec_size == 28) {
        // Layout: u32 flags + 3 × f32 translation + 3 × f32 rotation or
        //         u32 flags + 4 × f32 quaternion + u32 pad + 3 × f32 ??? 
        // Use offset +4 for quat start
        for (int i = 0; i < bone_count && data_off + i * 28 + 28 <= data_end; i++) {
            int p = data_off + i * 28;
            out_clip->keyframes[i].tx = read_f32(d + p + 4);
            out_clip->keyframes[i].ty = read_f32(d + p + 8);
            out_clip->keyframes[i].tz = read_f32(d + p + 12);
            out_clip->keyframes[i].qx = read_f32(d + p + 16);
            out_clip->keyframes[i].qy = read_f32(d + p + 20);
            out_clip->keyframes[i].qz = read_f32(d + p + 24);
            out_clip->keyframes[i].qw = 1.0f;
        }
    } else {
        // Fallback: try 16 bytes per bone (just quaternion, no header)
        if (bone_count * 16 <= avail) {
            for (int i = 0; i < bone_count; i++) {
                int p = data_off + i * 16;
                out_clip->keyframes[i].qx = read_f32(d + p);
                out_clip->keyframes[i].qy = read_f32(d + p + 4);
                out_clip->keyframes[i].qz = read_f32(d + p + 8);
                out_clip->keyframes[i].qw = read_f32(d + p + 12);
            }
        }
    }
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
            int look_off = off;
            int frame_count = 0, fps = 0;
            int data_off = 0;

            while (look_off + 8 <= sz) {
                uint32_t lt = read_u32(d + look_off);
                if (lt == TAG_EOA_) break;
                if (lt == TAG_LOOP || lt == TAG_END_ || lt == TAG_COMP) {
                    look_off += 4;
                    continue;
                }
                if (lt == TAG_NUM_) {
                    if (look_off + 8 <= sz) {
                        memcpy(&frame_count, d + look_off + 4, 2);
                        memcpy(&fps, d + look_off + 6, 2);
                    }
                    look_off += 8;
                    continue;
                }
                if (lt == TAG_ALPA) {
                    look_off += 5;
                    continue;
                }
                if (lt == TAG_DATA) {
                    data_off = look_off + 4;
                    look_off += 4;
                    continue;
                }
                look_off += 4;
            }

            if (frame_count <= 0) {
                while (off + 4 <= sz) {
                    if (read_u32(d + off) == TAG_EOA_) break;
                    off += 4;
                }
                if (off + 4 <= sz) off += 4;
                break;
            }

            // Tag-aware parsing of DATA section
            int max_bone = 0;
            int total_angl = 0;
            int angl_start = 0, angl_end = 0;

            if (data_off > 0) {
                int dp = data_off;
                while (dp + 8 <= sz) {
                    uint32_t dt = read_u32(d + dp);
                    dp += 4;
                    if (dt == TAG_EOA_ || dt == TAG_EOF_) break;

                    if (dt == TAG_ANGL) {
                        uint32_t next_tag = 0;
                        int next_start = 0;
                        int found = find_next_tag(d, dp, sz, &next_tag, &next_start);
                        int section_end = found ? next_start : sz;

                        // Count records in this ANGL section
                        int sec_bytes = section_end - dp;
                        int recs = sec_bytes / ANGL_RECORD_SIZE;
                        if (recs > 0) {
                            for (int i = 0; i < recs; i++) {
                                int rp = dp + i * ANGL_RECORD_SIZE;
                                uint32_t hdr = read_u32(d + rp);
                                int bi = hdr & 0xFFFF;
                                // Only accept plausible bone indices
                                if (bi < 64 && bi > max_bone) max_bone = bi;
                            }
                            total_angl += recs;
                            angl_start = dp;
                            angl_end = section_end;
                            dp = section_end;
                        } else {
                            dp = section_end;
                        }
                        continue;
                    }

                    if (dt == TAG_POS2 || dt == TAG_HGT_) {
                        uint32_t nt = 0;
                        int ns = 0;
                        if (find_next_tag(d, dp, sz, &nt, &ns)) {
                            dp = ns;
                        } else {
                            break;
                        }
                        continue;
                    }
                }
            }

            int bone_count = max_bone + 1;
            if (bone_count <= 0) bone_count = 1;

            if (total_angl > 0 && bone_count > 0) {
                if (out_anim->clip_count >= clip_cap) {
                    clip_cap *= 2;
                    AoaClip *nc = realloc(out_anim->clips, clip_cap * sizeof(AoaClip));
                    if (!nc) break;
                    out_anim->clips = nc;
                }
                AoaClip *clip = &out_anim->clips[out_anim->clip_count];
                memset(clip, 0, sizeof(*clip));
                clip->bone_count = bone_count;
                clip->frame_count = frame_count;
                clip->fps = fps;
                if (parse_angl_records(d, angl_start, angl_end, clip) > 0)
                    out_anim->clip_count++;
            }

            while (off + 4 <= sz) {
                if (read_u32(d + off) == TAG_EOA_) { off += 4; break; }
                off += 4;
            }
            break;
        }

        case TAG_EOF_:
            goto done;

        default:
            break;
        }
    }

done:
    return out_anim->clip_count > 0 ? 0 : -5;
}

// ─── cleanup ────────────────────────────────────────────────────────────

void aoa_clip_free(AoaClip *clip)
{
    if (clip->keyframes) free(clip->keyframes);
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

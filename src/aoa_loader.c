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

/* Parse root motion from POS2 and HGT_ sections.
   POS2 layout: one or more sub-blocks of {u32 type, u16 ?, u16 count, float[count+1]}
   where type=1 and flag byte 0x00 at offset+5 indicates raw uncompressed data.
   First type=1/uncompressed block = X positions, second = Z positions.
   HGT_ layout: same sub-block structure; first float of first block = base Y. */
static void parse_root_motion(const uint8_t *d, int p2_start, int p2_end,
                               int hgt_start, int hgt_end, AoaClip *clip)
{
    int fc = clip->frame_count;
    if (fc <= 0) return;

    float *rp = calloc(fc * 3, sizeof(float));
    if (!rp) return;
    clip->root_pos = rp;

    /* POS2: scan sub-blocks at 4-byte aligned positions for type=1 header,
       pick first two uncompressed blocks (flag byte at hdr+5 == 0x00) as X then Z. */
    int xz_found = 0;
    int pos = p2_start;
    while (pos + 8 <= p2_end && xz_found < 2) {
        uint32_t type = 0;
        memcpy(&type, d + pos, 4);
        if (type < 8) {
            uint8_t flag = d[pos + 5];
            uint8_t cnt_byte = d[pos + 6];
            int n_frames = (int)cnt_byte + 1; /* count field is last_frame_index */
            int data_start = pos + 8;
            int available = (p2_end - data_start) / 4;
            int n = n_frames < available ? n_frames : available;
            if (n > fc) n = fc;

            if (flag == 0x00 && n > 0) {
                int axis = (xz_found == 0) ? 0 : 2; /* X first, then Z */
                for (int i = 0; i < n; i++)
                    rp[i * 3 + axis] = read_f32(d + data_start + i * 4);
                xz_found++;
            }
            pos += 8 + n_frames * 4;
        } else {
            pos += 4;
        }
    }

    /* HGT_: first float of the first sub-block = base Y, replicate for all frames. */
    if (hgt_start > 0 && hgt_start + 12 <= hgt_end) {
        float base_y = read_f32(d + hgt_start + 8);
        for (int i = 0; i < fc; i++)
            rp[i * 3 + 1] = base_y;
    }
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
            goto parse_iani;  /* DATA section is raw floats — stop here to avoid false EOF_ inside bone data */
        case TAG_EOF_:
            data_end = off - 4;
            goto parse_iani;
        default:
            break;
        }
    }

parse_iani:
    if (!data_off || bone_count <= 0) return -3;

    /* Determine real data_end: scan for EOF_ immediately followed by USRN.
       If found → real EOF_ (Format B, 12-byte preamble + raw quaternions); data ends there.
       If not  → EOF_ bytes are embedded float in bone 22 (Format A, axis-angle); data goes to sz. */
    for (int scan = data_off; scan + 4 <= sz; scan += 4) {
        if (read_u32(d + scan) == TAG_EOF_) {
            if (scan + 8 <= sz && read_u32(d + scan + 4) == TAG_USRN)
                data_end = scan;
            break;
        }
    }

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

    /* IANI sub-formats (both normalize the final quaternion):
       Format B (real_avail = 12 + bc*16): 12-byte XYZ preamble + bc raw quaternion records.
         Detected when real EOF_ is followed by USRN exporter metadata tag.
       Format A (real_avail = (bc+1)*16): 16-byte XYZ preamble + bc axis-angle records.
         {unit_axis_x, unit_axis_y, unit_axis_z, cos(half_angle)} → reconstruct via sin²+cos²=1.
       Fallback: treat as direct quaternion bytes. */
    if (avail == 12 + bone_count * 16) {
        /* Format B: 12-byte XYZ preamble + bone_count raw quaternion records.
           These are wall-leaning/ready poses with a real EOF_ + USRN trailer. */
        for (int i = 0; i < bone_count; i++) {
            int p = data_off + 12 + i * 16;
            if (p + 16 > data_end) break;
            float qx = read_f32(d + p + 0);
            float qy = read_f32(d + p + 4);
            float qz = read_f32(d + p + 8);
            float qw = read_f32(d + p + 12);
            float ql2 = qx*qx + qy*qy + qz*qz + qw*qw;
            if (ql2 > 1e-10f) {
                float inv = 1.0f / sqrtf(ql2);
                out_clip->keyframes[i].qx = qx * inv;
                out_clip->keyframes[i].qy = qy * inv;
                out_clip->keyframes[i].qz = qz * inv;
                out_clip->keyframes[i].qw = qw * inv;
            } else {
                out_clip->keyframes[i].qw = 1.0f;
            }
        }
    } else if (avail == (bone_count + 1) * 16) {
        /* Skip 16-byte preamble (world XYZ position, applied externally via obj->pos).
           Bone records: {unit_axis_x, unit_axis_y, unit_axis_z, cos(half_angle)}.
           The axis may not be perfectly unit (floating-point from DC exporter), and
           bone 22's cw happens to be 'EOF_' bytes (1.43e19) in all observed files —
           normalize the resulting quaternion to handle both cases. */
        for (int i = 0; i < bone_count; i++) {
            int p = data_off + 16 + i * 16;
            float ax = read_f32(d + p + 0);
            float ay = read_f32(d + p + 4);
            float az = read_f32(d + p + 8);
            float cw = read_f32(d + p + 12);
            float sw2 = 1.0f - cw * cw;
            float s  = (sw2 > 0.0f) ? sqrtf(sw2) : 0.0f;
            float qx = s * ax, qy = s * ay, qz = s * az, qw = cw;
            float ql2 = qx*qx + qy*qy + qz*qz + qw*qw;
            if (ql2 > 1e-10f) {
                float inv = 1.0f / sqrtf(ql2);
                out_clip->keyframes[i].qx = qx * inv;
                out_clip->keyframes[i].qy = qy * inv;
                out_clip->keyframes[i].qz = qz * inv;
                out_clip->keyframes[i].qw = qw * inv;
            } else {
                out_clip->keyframes[i].qw = 1.0f;  /* identity */
            }
        }
    } else if (rec_size == 20) {
        /* u32 flags + 4 × f32 quaternion */
        for (int i = 0; i < bone_count && data_off + i * 20 + 20 <= data_end; i++) {
            int p = data_off + i * 20;
            out_clip->keyframes[i].qx = read_f32(d + p + 4);
            out_clip->keyframes[i].qy = read_f32(d + p + 8);
            out_clip->keyframes[i].qz = read_f32(d + p + 12);
            out_clip->keyframes[i].qw = read_f32(d + p + 16);
        }
    } else if (rec_size == 28) {
        /* u32 flags + tx/ty/tz + qx/qy/qz (qw implied = 1) */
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
    } else if (bone_count * 16 <= avail) {
        /* Last-resort fallback: raw 16-byte quaternion per bone */
        for (int i = 0; i < bone_count; i++) {
            int p = data_off + i * 16;
            out_clip->keyframes[i].qx = read_f32(d + p);
            out_clip->keyframes[i].qy = read_f32(d + p + 4);
            out_clip->keyframes[i].qz = read_f32(d + p + 8);
            out_clip->keyframes[i].qw = read_f32(d + p + 12);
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
            int pos2_start = 0, pos2_end = 0;
            int hgt_start = 0, hgt_end = 0;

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

                    if (dt == TAG_POS2) {
                        uint32_t nt = 0; int ns = 0;
                        int found = find_next_tag(d, dp, sz, &nt, &ns);
                        pos2_start = dp;
                        pos2_end   = found ? ns : sz;
                        dp = pos2_end;
                        continue;
                    }

                    if (dt == TAG_HGT_) {
                        uint32_t nt = 0; int ns = 0;
                        int found = find_next_tag(d, dp, sz, &nt, &ns);
                        hgt_start = dp;
                        hgt_end   = found ? ns : sz;
                        dp = hgt_end;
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
                /* Clip name: basename of path without extension, upper-cased.
                 * Enables API[25] to find clips by name ("STAND", "CROUCH_WALK", etc.). */
                {
                    const char *bn = strrchr(path, '\\');
                    if (!bn) bn = strrchr(path, '/');
                    if (!bn) bn = path; else bn++;
                    int ci = 0;
                    for (; *bn && *bn != '.' && ci < 63; bn++, ci++)
                        clip->name[ci] = (*bn >= 'a' && *bn <= 'z') ? *bn - 32 : *bn;
                    clip->name[ci] = '\0';
                    /* Disambiguate multiple clips in one AOA by appending index */
                    if (out_anim->clip_count > 0) {
                        char suffix[8];
                        snprintf(suffix, sizeof(suffix), "_%d", out_anim->clip_count);
                        strncat(clip->name, suffix, 63 - strlen(clip->name));
                    }
                }
                clip->bone_count = bone_count;
                clip->frame_count = frame_count;
                clip->fps = fps;
                if (parse_angl_records(d, angl_start, angl_end, clip) > 0) {
                    if (pos2_start > 0)
                        parse_root_motion(d, pos2_start, pos2_end,
                                          hgt_start, hgt_end, clip);
                    out_anim->clip_count++;
                }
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

    /* Free only the array — clip internals (keyframes, root_pos) now owned by anim */
    free(tmp.clips);
    return 0;
}

// ─── cleanup ────────────────────────────────────────────────────────────

void aoa_clip_free(AoaClip *clip)
{
    if (clip->keyframes) free(clip->keyframes);
    if (clip->root_pos)  free(clip->root_pos);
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
